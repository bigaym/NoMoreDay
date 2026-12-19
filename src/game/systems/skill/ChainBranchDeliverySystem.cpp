#include "game/foundation/data/TagRegistry.hpp"
#include "game/systems/skill/ChainBranchDeliverySystem.hpp"
#include "game/foundation/contracts/DamagePipelineTypes.hpp"
#include "game/contracts/DamageResolutionHooks.hpp"
#include "game/foundation/components/AIComponent.hpp"
#include "game/foundation/components/TransformComponents.hpp"
#include "game/foundation/components/EntityLifecycleComponents.hpp"
#include "game/foundation/components/DeliveryArchetypes.hpp"
#include "game/foundation/components/CombatStats.hpp"
#include "game/contracts/AilmentResolutionHooks.hpp"
#include "game/systems/skill/SkillSystem.hpp"
#include "engine/render/GPUSkillEffectSystem.hpp"
#include "engine/render/SkillVfxEvent.hpp"
#include "core/logging/Logger.hpp"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

namespace NoMoreDay {

namespace {

// 连锁命中附加感电的基础强度与持续时间；后续如接入技能契约可替换为档案取值。
constexpr float kChainShockMagnitude = 15.0f;
constexpr float kChainShockDuration = 3.0f;

// 与技能触发入口统一的深度预算：入口 depth >= 2 立即阻断，子钩子传 parent + 1。
constexpr uint8_t kMaxTriggerDepth = 2;
// 连锁命中视觉事件的默认强度，与领域脉冲保持一致，不做额外放大。
constexpr float kChainVfxIntensity = 1.0f;
// 单帧处理的链式载体上限与待派发钩子上限；使用定容栈缓冲避免热路径堆分配。
constexpr size_t kMaxChainCarriersPerUpdate = 256;
constexpr size_t kMaxPendingHooksPerChain = 8;

struct PendingChainHook {
  uint32_t skill_id = 0;
  entt::entity target = entt::null;
  Vector2 pos{0.0f, 0.0f};
  uint8_t depth = 0;
  float effectiveness = 1.0f;
};

// 目标是否可作为连锁的敌对命中对象：双方存活、非 owner、未死亡且敌对阵营不同。
bool IsHostileTarget(entt::registry &registry, entt::entity owner,
                     entt::entity target) {
  if (!registry.valid(owner) || !registry.valid(target)) {
    return false;
  }
  if (target == owner) {
    return false;
  }
  if (registry.any_of<KilledTag>(target)) {
    return false;
  }
  const bool ownerIsEnemy = registry.any_of<EnemyTag>(owner);
  const bool targetIsEnemy = registry.any_of<EnemyTag>(target);
  return ownerIsEnemy != targetIsEnemy;
}

// 以 center 为圆心查询半径内最近的未命中敌对目标；平局按实体 ID 升序保证确定性。
entt::entity FindNearestTarget(entt::registry &registry,
                               systems::SpatialHashGrid &grid,
                               entt::entity owner,
                               const CompactEntitySet<8> &visited,
                               const Position &center, float searchRadius,
                               float searchRadiusSq) {
  if (searchRadius < 0.0f) {
    return entt::null;
  }
  entt::entity best = entt::null;
  float bestDistSq = searchRadiusSq;
  grid.query(center, searchRadius,
             [&](entt::entity candidate, const Position &candidatePos) {
               if (!IsHostileTarget(registry, owner, candidate)) {
                 return;
               }
               if (visited.contains(candidate)) {
                 return;
               }
               const float dx = candidatePos.x - center.x;
               const float dy = candidatePos.y - center.y;
               const float distSq = dx * dx + dy * dy;
               if (distSq > searchRadiusSq) {
                 return;
               }
               if (best == entt::null || distSq < bestDistSq ||
                   (distSq == bestDistSq &&
                    entt::to_integral(candidate) < entt::to_integral(best))) {
                 best = candidate;
                 bestDistSq = distSq;
               }
             });
  return best;
}

// 解析无效 current_target 时的搜索锚点：优先连锁载体自身位置，其次当前目标，
// 最后退回最近一次已命中的目标，避免无锚点时产生不确定的跳跃。
bool ResolveAnchorPosition(entt::registry &registry, entt::entity chainEntity,
                           entt::entity currentTarget,
                           const CompactEntitySet<8> &visited,
                           Position &outCenter) {
  if (registry.valid(chainEntity)) {
    if (const auto *pos = registry.try_get<Position>(chainEntity)) {
      outCenter = *pos;
      return true;
    }
  }
  if (registry.valid(currentTarget)) {
    if (const auto *pos = registry.try_get<Position>(currentTarget)) {
      outCenter = *pos;
      return true;
    }
  }
  for (auto it = visited.begin(); it != visited.end(); ++it) {
    const entt::entity candidate = *it;
    if (registry.valid(candidate)) {
      if (const auto *pos = registry.try_get<Position>(candidate)) {
        outCenter = *pos;
        return true;
      }
    }
  }
  return false;
}

} // namespace

void ChainBranchDeliverySystem::Update(entt::registry &registry,
                                       systems::SpatialHashGrid &grid,
                                       float dt) {
  // 当前无逐帧计时字段，连锁在单次 Update 内完成整条跳跃链。
  (void)dt;

  // 定容栈缓冲快照载体，避免伤害结算/组件移除/延迟销毁导致视图迭代器或引用失效。
  std::array<entt::entity, kMaxChainCarriersPerUpdate> chainEntities{};
  size_t chainCount = 0;
  auto chainView = registry.view<ChainBranchComponent>();
  for (auto entity : chainView) {
    if (chainCount >= kMaxChainCarriersPerUpdate) {
      LOG_WARN("ChainBranchDeliverySystem: carrier batch full ({}), deferred to next frame",
               kMaxChainCarriersPerUpdate);
      break;
    }
    chainEntities[chainCount++] = entity;
  }
  if (chainCount == 0) {
    return;
  }

  // 延迟销毁队列：载体结束/打断后统一回收，销毁前再次校验有效性防止悬垂。
  std::array<entt::entity, kMaxChainCarriersPerUpdate> pendingDestroy{};
  size_t destroyCount = 0;

  for (size_t carrierIdx = 0; carrierIdx < chainCount; ++carrierIdx) {
    const entt::entity chainEntity = chainEntities[carrierIdx];
    if (!registry.valid(chainEntity)) {
      continue;
    }
    auto *chainPtr = registry.try_get<ChainBranchComponent>(chainEntity);
    if (chainPtr == nullptr) {
      continue;
    }

    // 复制为局部状态，避免结算期间 registry 结构变化使组件引用失效。
    ChainBranchComponent chain = *chainPtr;
    const entt::entity owner = chain.owner;
    const uint32_t skillId = chain.skill_id;
    const auto *profile =
        SkillSystem::GetValidBakedSkillProfile(registry, owner, skillId);
    // 数据驱动交付档案（如 Nova 派生连锁）没有专精烘焙，回落到组件上的倍率/标签。
    const float profileMult =
        (profile != nullptr && profile->more_damage_mult > 0.0f)
            ? profile->more_damage_mult
            : (chain.more_damage_mult > 0.0f ? chain.more_damage_mult : 1.0f);
    const Tag profileTags =
        (profile != nullptr) ? profile->effective_tags : chain.effective_tags;
    const float falloff = std::clamp(chain.damage_falloff, 0.0f, 1.0f);
    const float searchRadius = chain.search_radius;
    const float searchRadiusSq = searchRadius * searchRadius;

    // 连锁跳跃的视觉起点：优先载体位置，载体无位置时回退到当前目标位置。
    Vector2 chainAnchor{0.0f, 0.0f};
    if (const auto *carrierPos = registry.try_get<Position>(chainEntity)) {
      chainAnchor = {carrierPos->x, carrierPos->y};
    } else if (const auto *targetPos = registry.try_get<Position>(chain.current_target)) {
      chainAnchor = {targetPos->x, targetPos->y};
    }

    // 第 1 跳为 1.0，此后每跳乘 (1 - falloff)。
    float jumpMultiplier = 1.0f;
    bool hasHit = false;
    std::array<PendingChainHook, kMaxPendingHooksPerChain> pendingHooks{};
    size_t pendingHookCount = 0;

    while (chain.remaining_chains > 0 && registry.valid(owner)) {
      entt::entity target = chain.current_target;
      const bool targetValid =
          IsHostileTarget(registry, owner, target) &&
          !chain.visited_targets.contains(target);

      if (!targetValid) {
        // 当前目标无效时不造成伤害，以锚点寻找下一合法目标或结束。
        Position anchor{};
        if (!ResolveAnchorPosition(registry, chainEntity, target,
                                   chain.visited_targets, anchor)) {
          break;
        }
        target = FindNearestTarget(registry, grid, owner,
                                   chain.visited_targets, anchor, searchRadius,
                                   searchRadiusSq);
        if (target == entt::null) {
          chain.current_target = entt::null;
          break;
        }
      }

      // visited_targets 容量已满（8 个）或重复命中时终止。
      if (!chain.visited_targets.insert(target)) {
        break;
      }
      --chain.remaining_chains;
      chain.current_target = target;

      if (hasHit) {
        jumpMultiplier *= (1.0f - falloff);
      }
      hasHit = true;
      const float effectiveness = jumpMultiplier * profileMult;

      // 命中前快照目标位置，供伤害结算后的子技能触发使用，避免回调后读悬垂引用。
      Vector2 hitPos{0.0f, 0.0f};
      bool hasHitPosition = false;
      if (const auto *hitPosPtr = registry.try_get<Position>(target)) {
        hitPos = {hitPosPtr->x, hitPosPtr->y};
        hasHitPosition = true;
      }

      if (registry.valid(target)) {
        DamageRequest req;
        req.attacker = owner;
        req.defender = target;
        req.skill_id = skillId;
        req.source_entity = chainEntity;
        req.added_effectiveness = effectiveness;
        req.trigger_effectiveness = effectiveness;
        if (profileTags != Tag::None) {
          req.additional_tags = profileTags;
        }
        (void)ResolveDamage(registry, req, target);
      }

      // 连锁每跳提交一次视觉事件：连锁本身在单帧内完成，真实生命周期由命中施加的
      // 异常状态承载，因此持续时间按组件配置的异常时长推导（未配置时沿用默认感电时长）；
      // 半径取本次连锁的搜索半径，即相邻两跳之间的实际可达范围。
      if (skillId != 0 && hasHitPosition) {
        const float vfxDuration =
            chain.ailment_duration > 0.0f ? chain.ailment_duration : kChainShockDuration;
        SkillVfxEvent vfx{};
        vfx.skillId = skillId;
        vfx.castId = chain.cast_id;
        vfx.type = SkillVfxEventType::CastImpact;
        vfx.origin = chainAnchor;
        vfx.target = hitPos;
        vfx.intensity = kChainVfxIntensity;
        vfx.radius = searchRadius;
        vfx.duration = vfxDuration;
        systems::GPUSkillEffectSystem::Get().SubmitSkillEvent(vfx);
        chainAnchor = hitPos;
      }

      // 命中时记录 on_hit 子技能派发（深度 = 父层 + 1，深度预算不足或队列满时跳过）。
      if (chain.on_hit_skill_id != 0 && hasHitPosition &&
          chain.trigger_depth < kMaxTriggerDepth) {
        const uint8_t childDepth =
            static_cast<uint8_t>(std::min<int>(chain.trigger_depth + 1, 255));
        if (pendingHookCount < kMaxPendingHooksPerChain) {
          PendingChainHook &hook = pendingHooks[pendingHookCount++];
          hook.skill_id = chain.on_hit_skill_id;
          hook.target = registry.valid(target) ? target : entt::null;
          hook.pos = hitPos;
          hook.depth = childDepth;
          hook.effectiveness = effectiveness;
        } else {
          LOG_WARN("ChainBranchDeliverySystem: pending hook buffer full, dropping skill {}",
                   chain.on_hit_skill_id);
        }
      }

      // 存活目标附加异常；数据驱动档案未显式配置时回落到旧连锁的默认感电。
      if (registry.valid(target) && !registry.any_of<KilledTag>(target)) {
        AilmentApplyRequest applyReq;
        if (chain.ailment_type != 0 && chain.ailment_stacks > 0) {
          applyReq.ailment = static_cast<AilmentType>(chain.ailment_type);
          applyReq.magnitude = chain.ailment_magnitude > 0.0f
                                   ? chain.ailment_magnitude
                                   : kChainShockMagnitude;
          applyReq.duration = chain.ailment_duration > 0.0f
                                  ? chain.ailment_duration
                                  : kChainShockDuration;
          applyReq.stacks =
              static_cast<uint8_t>(std::min<int>(chain.ailment_stacks, 255));
        } else {
          applyReq.ailment = AilmentType::Shock;
          applyReq.magnitude = kChainShockMagnitude;
          applyReq.duration = kChainShockDuration;
          applyReq.stacks = 1;
        }
        applyReq.source = owner;
        applyReq.source_skill_id = static_cast<int>(skillId);
        (void)ResolveAilmentApply(registry, target, applyReq);
      }

      // 以刚命中目标中心寻找下一跳；目标已销毁或缺少位置则结束连锁。
      if (!registry.valid(target)) {
        break;
      }
      const auto *targetPos = registry.try_get<Position>(target);
      if (targetPos == nullptr) {
        break;
      }
      const Position center = *targetPos;
      entt::entity next = FindNearestTarget(
          registry, grid, owner, chain.visited_targets, center, searchRadius,
          searchRadiusSq);
      chain.current_target = next;
      if (next == entt::null) {
        break;
      }
    }

    // 写回连锁进度后移除交付组件；独立链式载体在结束/打断路径延迟销毁防止实体泄漏。
    if (registry.valid(chainEntity)) {
      if (auto *live = registry.try_get<ChainBranchComponent>(chainEntity)) {
        live->current_target = chain.current_target;
        live->visited_targets = chain.visited_targets;
        live->remaining_chains = chain.remaining_chains;
      }
      registry.remove<ChainBranchComponent>(chainEntity);
      // 仅回收纯链式载体；带角色/战斗身份的宿主实体仅移除组件，不得误删。
      const bool isHostActor =
          registry.any_of<PlayerTag, EnemyTag, CombatStats>(chainEntity);
      if (chain.destroy_carrier_on_finish && !isHostActor &&
          destroyCount < pendingDestroy.size()) {
        pendingDestroy[destroyCount++] = chainEntity;
      }
    }

    // 在组件移除/回收之后统一派发钩子：此时不再持有任何 EnTT 组件引用。
    for (size_t hookIdx = 0; hookIdx < pendingHookCount; ++hookIdx) {
      if (!registry.valid(owner)) {
        break;
      }
      const PendingChainHook &hook = pendingHooks[hookIdx];
      if (hook.skill_id == 0 || hook.depth == 0 ||
          hook.depth >= kMaxTriggerDepth) {
        continue;
      }
      const entt::entity triggerTarget =
          registry.valid(hook.target) ? hook.target : entt::null;
      (void)SkillSystem::TriggerCast(registry, owner, hook.skill_id,
                                     triggerTarget, hook.pos, hook.depth,
                                     hook.effectiveness);
    }
  }

  // 延迟销毁链式载体；销毁前再次校验有效性并确认未被重新挂载连锁组件。
  for (size_t i = 0; i < destroyCount; ++i) {
    const entt::entity entity = pendingDestroy[i];
    if (registry.valid(entity) &&
        !registry.any_of<ChainBranchComponent>(entity)) {
      registry.destroy(entity);
    }
  }
}

} // namespace NoMoreDay
