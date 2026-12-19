#include "game/foundation/data/TagRegistry.hpp"
#include "game/systems/skill/OrbitingSentinelDeliverySystem.hpp"
#include "core/logging/Logger.hpp"
#include "game/foundation/components/DeliveryArchetypes.hpp"
#include "game/foundation/components/TransformComponents.hpp"
#include "game/foundation/components/EntityLifecycleComponents.hpp"
#include "game/foundation/components/AIComponent.hpp"
#include "game/foundation/components/Projectile.hpp"
#include "game/foundation/components/CombatStats.hpp"
#include "game/systems/physics/SpatialGrid.hpp"
#include "game/systems/skill/SkillSystem.hpp"
#include "game/contracts/DamageResolutionHooks.hpp"
#include "game/contracts/AilmentResolutionHooks.hpp"
#include "raymath.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include "game/foundation/components/skill/DamagePool.hpp"
#include "game/foundation/components/skill/SkillProfileDefs.hpp"

namespace NoMoreDay {

namespace {

// 与技能触发入口统一的深度预算：入口 depth >= 2 立即阻断，子钩子传 parent + 1。
constexpr uint8_t kMaxTriggerDepth = 2;
// 单帧处理的哨兵实体上限、单组哨兵数量上限与待派发钩子上限（定容栈缓冲，零堆分配）。
constexpr size_t kMaxSentinelEntities = 256;
constexpr int kMaxSentinelsPerGroup = 64;
constexpr size_t kMaxPendingHooks = 64;
constexpr size_t kMaxFallbackEnemies = 256;

struct PendingOrbitHook {
  uint32_t skill_id = 0;
  entt::entity caster = entt::null;
  entt::entity target = entt::null;
  Vector2 pos{0.0f, 0.0f};
  uint8_t depth = 0;
};

struct FallbackEnemy {
  entt::entity entity = entt::null;
  float x = 0.0f;
  float y = 0.0f;
};

// 同一施法者 + 同一技能 + 同一 cast_id 的哨兵视为同一组，共享 count 语义。
bool SameSentinelGroup(const OrbitingSentinelComponent &lhs,
                       const OrbitingSentinelComponent &rhs) {
  return lhs.anchor_entity == rhs.anchor_entity &&
         lhs.skill_id == rhs.skill_id && lhs.cast_id == rhs.cast_id;
}

float NormalizeAngle(float angle) {
  angle = std::fmod(angle, 360.0f);
  if (angle < 0.0f) {
    angle += 360.0f;
  }
  return angle;
}

} // namespace

void OrbitingSentinelDeliverySystem::Update(entt::registry &registry,
                                           systems::SpatialHashGrid &grid,
                                           float dt)
{
  // 先快照实体列表，避免回调/补齐/销毁导致视图迭代器与组件引用失效。
  std::array<entt::entity, kMaxSentinelEntities> sentinelEntities{};
  size_t sentinelCount = 0;
  for (auto entity : registry.view<OrbitingSentinelComponent>()) {
    if (sentinelCount >= sentinelEntities.size()) {
      LOG_WARN("OrbitingSentinelDeliverySystem: sentinel batch full ({}), deferred to next frame",
               sentinelEntities.size());
      break;
    }
    sentinelEntities[sentinelCount++] = entity;
  }
  if (sentinelCount == 0) {
    return;
  }

  // 0. 按 count 规范化组内哨兵数量：若生成方只创建了单个实体并写入 count=N，
  // 则补齐 N-1 个哨兵；若生成方已按 N 个实体各自携带 count=N，则组内数量已满足不再生成，
  // 避免 count 个哨兵再各自展开导致平方级实体增长。
  const size_t primaryCount = sentinelCount;
  for (size_t i = 0; i < primaryCount; ++i) {
    const entt::entity entity = sentinelEntities[i];
    if (!registry.valid(entity)) {
      continue;
    }
    const auto *orbPtr = registry.try_get<OrbitingSentinelComponent>(entity);
    if (orbPtr == nullptr) {
      continue;
    }
    const OrbitingSentinelComponent orb = *orbPtr;
    // 旧式附着在施法者本体上的哨兵不扩展为多实体。
    if (entity == orb.anchor_entity) {
      continue;
    }
    // 仅由组内第一个成员负责补齐，避免重复生成。
    bool isFirstMember = true;
    for (size_t j = 0; j < i; ++j) {
      const entt::entity other = sentinelEntities[j];
      if (!registry.valid(other)) {
        continue;
      }
      const auto *otherOrb = registry.try_get<OrbitingSentinelComponent>(other);
      if (otherOrb != nullptr && SameSentinelGroup(orb, *otherOrb)) {
        isFirstMember = false;
        break;
      }
    }
    if (!isFirstMember) {
      continue;
    }
    if (!registry.valid(orb.anchor_entity) ||
        !registry.all_of<Position>(orb.anchor_entity)) {
      continue;
    }

    size_t memberCount = 0;
    for (size_t j = 0; j < primaryCount; ++j) {
      const entt::entity other = sentinelEntities[j];
      if (!registry.valid(other)) {
        continue;
      }
      const auto *otherOrb = registry.try_get<OrbitingSentinelComponent>(other);
      if (otherOrb != nullptr && SameSentinelGroup(orb, *otherOrb)) {
        ++memberCount;
      }
    }
    const int desiredCount =
        std::min(std::max(1, static_cast<int>(orb.count)), kMaxSentinelsPerGroup);
    if (memberCount >= static_cast<size_t>(desiredCount)) {
      continue;
    }

    Position anchorPos{};
    if (const auto *anchorPtr = registry.try_get<Position>(orb.anchor_entity)) {
      anchorPos = *anchorPtr;
    }
    const float angleStep = 360.0f / static_cast<float>(desiredCount);
    const int missing = desiredCount - static_cast<int>(memberCount);
    for (int k = 0; k < missing; ++k) {
      const int angleIndex = static_cast<int>(memberCount) + k;
      OrbitingSentinelComponent spawnedOrb = orb;
      spawnedOrb.current_angle =
          NormalizeAngle(orb.current_angle + angleStep * static_cast<float>(angleIndex));
      spawnedOrb.remaining_duration = -1.0f; // 新哨兵按 duration 重新开始计时
      spawnedOrb.attack_timer = 0.0f;

      const float rad = spawnedOrb.current_angle * DEG2RAD;
      const entt::entity spawned = registry.create();
      registry.emplace<Position>(spawned,
                                 anchorPos.x + cosf(rad) * spawnedOrb.orbit_radius,
                                 anchorPos.y + sinf(rad) * spawnedOrb.orbit_radius);
      if (const auto *stats = registry.try_get<CombatStats>(entity)) {
        registry.emplace<CombatStats>(spawned, *stats);
      }
      if (const auto *skill = registry.try_get<SkillComponent>(entity)) {
        registry.emplace<SkillComponent>(spawned, *skill);
      }
      registry.emplace<OrbitingSentinelComponent>(spawned, spawnedOrb);
      if (sentinelCount < sentinelEntities.size()) {
        sentinelEntities[sentinelCount++] = spawned;
      } else {
        LOG_WARN("OrbitingSentinelDeliverySystem: spawned sentinel exceeds batch capacity");
      }
    }
  }

  std::array<entt::entity, kMaxSentinelEntities> pendingDestroy{};
  size_t destroyCount = 0;
  std::array<PendingOrbitHook, kMaxPendingHooks> pendingHooks{};
  size_t pendingHookCount = 0;
  bool hookBufferWarned = false;

  for (size_t idx = 0; idx < sentinelCount; ++idx) {
    const entt::entity entity = sentinelEntities[idx];
    if (!registry.valid(entity)) {
      continue;
    }
    const auto *orbPtr = registry.try_get<OrbitingSentinelComponent>(entity);
    if (orbPtr == nullptr) {
      continue;
    }
    // 复制为局部状态：后续伤害/异常/触发回调可能创建或销毁实体与组件。
    OrbitingSentinelComponent sentinel = *orbPtr;

    // 持续时间：duration > 0 时初始化倒计时并递减，到期后回收哨兵实体。
    if (sentinel.duration > 0.0f && sentinel.remaining_duration < 0.0f) {
      sentinel.remaining_duration = sentinel.duration;
    }
    if (sentinel.remaining_duration >= 0.0f) {
      sentinel.remaining_duration -= dt;
      if (sentinel.remaining_duration <= 0.0f) {
        if (entity == sentinel.anchor_entity) {
          registry.remove<OrbitingSentinelComponent>(entity);
        } else if (destroyCount < pendingDestroy.size()) {
          pendingDestroy[destroyCount++] = entity;
        }
        continue;
      }
    }

    // 锚点失效（死亡/切场景）时清理离体哨兵，避免成为永不消失的孤儿实体。
    const bool anchorValid = registry.valid(sentinel.anchor_entity) &&
                             registry.all_of<Position>(sentinel.anchor_entity);
    if (!anchorValid) {
      if (entity != sentinel.anchor_entity && destroyCount < pendingDestroy.size()) {
        pendingDestroy[destroyCount++] = entity;
      }
      continue;
    }

    // 1. 更新公转角速度
    sentinel.current_angle =
        NormalizeAngle(sentinel.current_angle + sentinel.angular_velocity * dt);

    // 2. 更新位置 (若锚定实体有效且具有 Position)
    float anchorX = 0.0f;
    float anchorY = 0.0f;
    if (const auto *anchorPos = registry.try_get<Position>(sentinel.anchor_entity)) {
      anchorX = anchorPos->x;
      anchorY = anchorPos->y;
    }
    const float rad = sentinel.current_angle * DEG2RAD;
    const float targetX = anchorX + cosf(rad) * sentinel.orbit_radius;
    const float targetY = anchorY + sinf(rad) * sentinel.orbit_radius;

    // 仅当实体不是锚定实体自身时，更新其实体位置与切线速度（防止污染施法者自身的 Position/Velocity）
    if (entity != sentinel.anchor_entity) {
      if (auto *pos = registry.try_get<Position>(entity)) {
        pos->x = targetX;
        pos->y = targetY;
      }
      if (auto *vel = registry.try_get<Velocity>(entity)) {
        const float angVelRad = sentinel.angular_velocity * DEG2RAD;
        const float tangentSpeed = angVelRad * sentinel.orbit_radius;
        vel->vx = -sinf(rad) * tangentSpeed;
        vel->vy = cosf(rad) * tangentSpeed;
      }
    }

    const float checkX = (entity != sentinel.anchor_entity) ? targetX : anchorX;
    const float checkY = (entity != sentinel.anchor_entity) ? targetY : anchorY;

    // 3. 离体索敌射击 / 周期攻击 (消费 attack_scan_radius / attack_interval / damage_mult)
    if (sentinel.attack_scan_radius > 0.0f && sentinel.attack_interval > 0.0f) {
      sentinel.attack_timer -= dt;
      if (sentinel.attack_timer <= 0.0f) {
        sentinel.attack_timer = sentinel.attack_interval;
        const float scanRadiusSq =
            sentinel.attack_scan_radius * sentinel.attack_scan_radius;

        auto applyAttack = [&](entt::entity enemy_ent, float ex, float ey) {
          if (!registry.valid(enemy_ent) || registry.any_of<KilledTag>(enemy_ent)) return;
          if (!registry.any_of<EnemyTag>(enemy_ent)) return;
          if (Vector2DistanceSqr({checkX, checkY}, {ex, ey}) > scanRadiusSq) return;
          const entt::entity anchor = sentinel.anchor_entity;
          if (!registry.valid(anchor) ||
              !registry.all_of<CombatStats>(anchor) ||
              !registry.all_of<CombatStats>(enemy_ent)) {
            return;
          }
          float baseDmg = 0.0f;
          {
            const auto *attStats = registry.try_get<CombatStats>(anchor);
            if (attStats == nullptr) {
              return;
            }
            baseDmg =
                std::max(20.0f,
                         (attStats->min_weapon_damage + attStats->max_weapon_damage) * 0.5f) *
                sentinel.damage_mult;
          }
          DamagePool pool;
          pool.Add(Tag::Physical, baseDmg);
          DamageRequest req;
          req.origin = DamageOrigin::SecondaryProc;
          req.attacker = anchor;
          req.defender = enemy_ent;
          req.skill_id = sentinel.skill_id;
          req.base_pool = pool;
          req.additional_tags = (sentinel.damage_tags != Tag::None)
                                    ? sentinel.damage_tags
                                    : Tag::Hit;
          req.source_entity = entity;
          if (const auto *proj = registry.try_get<Projectile>(entity)) {
            if (proj->payload_context.has_value()) {
              auto ctx = *proj->payload_context;
              // 清零 payload_context 中的武器点伤，防止 DamagePipeline 为 SecondaryProc 重复追加武器基础点伤
              ctx.base_damage_min = 0.0f;
              ctx.base_damage_max = 0.0f;
              req.payload_context = ctx;
            }
          }
          (void)ResolveDamage(registry, req, anchor);
          if (sentinel.ailment_type != 0 && sentinel.ailment_stacks > 0 &&
              registry.valid(enemy_ent) &&
              !registry.any_of<KilledTag>(enemy_ent)) {
            AilmentApplyRequest applyReq;
            applyReq.ailment = static_cast<AilmentType>(sentinel.ailment_type);
            applyReq.source = anchor;
            applyReq.magnitude = sentinel.ailment_magnitude > 0.0f
                                     ? sentinel.ailment_magnitude
                                     : 1.0f;
            applyReq.duration = sentinel.ailment_duration > 0.0f
                                    ? sentinel.ailment_duration
                                    : 3.0f;
            applyReq.stacks = static_cast<uint8_t>(
                std::min<int>(sentinel.ailment_stacks, 255));
            applyReq.source_skill_id = static_cast<int>(sentinel.skill_id);
            (void)ResolveAilmentApply(registry, enemy_ent, applyReq);
          }
          // 命中即记录 on_hit 子技能派发（父层深度 + 1；入口统一阻断 depth >= 2）。
          if (sentinel.on_hit_skill_id != 0 &&
              sentinel.trigger_depth < kMaxTriggerDepth) {
            const uint8_t childDepth =
                static_cast<uint8_t>(std::min<int>(sentinel.trigger_depth + 1, 255));
            if (pendingHookCount < pendingHooks.size()) {
              PendingOrbitHook &hook = pendingHooks[pendingHookCount++];
              hook.skill_id = sentinel.on_hit_skill_id;
              hook.caster = anchor;
              hook.target = registry.valid(enemy_ent) ? enemy_ent : entt::null;
              hook.pos = {ex, ey};
              hook.depth = childDepth;
            } else if (!hookBufferWarned) {
              hookBufferWarned = true;
              LOG_WARN("OrbitingSentinelDeliverySystem: pending hook buffer full, dropping hooks");
            }
          }
        };

        // 优先通过空间网格查询；网格为空（如轻量级单元测试）时回退全表视图
        if (!grid.empty()) {
          grid.query({checkX, checkY}, sentinel.attack_scan_radius,
                     [&](entt::entity enemy_ent, const Position &epos) {
                       // 回调只传位置值，避免持有引用跨 ResolveDamage
                       applyAttack(enemy_ent, epos.x, epos.y);
                     });
        } else {
          // 先以定容缓冲快照候选敌人及位置，避免伤害结算销毁实体使视图迭代器失效。
          std::array<FallbackEnemy, kMaxFallbackEnemies> fallbackEnemies{};
          size_t fallbackCount = 0;
          for (auto enemy_ent : registry.view<EnemyTag, Position>()) {
            if (fallbackCount >= fallbackEnemies.size()) {
              LOG_WARN("OrbitingSentinelDeliverySystem: reused enemy buffer full ({}), skipping remaining",
                       fallbackEnemies.size());
              break;
            }
            const auto *epos = registry.try_get<Position>(enemy_ent);
            if (epos == nullptr) {
              continue;
            }
            fallbackEnemies[fallbackCount++] = {enemy_ent, epos->x, epos->y};
          }
          for (size_t enemyIdx = 0; enemyIdx < fallbackCount; ++enemyIdx) {
            const FallbackEnemy &enemy = fallbackEnemies[enemyIdx];
            applyAttack(enemy.entity, enemy.x, enemy.y);
          }
        }
      }
    }

    // 写回运行时状态；若回调已销毁实体或组件，这里安全跳过。
    if (auto *live = registry.try_get<OrbitingSentinelComponent>(entity)) {
      live->current_angle = sentinel.current_angle;
      live->attack_timer = sentinel.attack_timer;
      live->remaining_duration = sentinel.remaining_duration;
    }
  }

  // 延迟回收到期/锚点失效的哨兵实体，销毁前再次校验有效性防止悬垂。
  for (size_t i = 0; i < destroyCount; ++i) {
    const entt::entity entity = pendingDestroy[i];
    if (registry.valid(entity)) {
      registry.destroy(entity);
    }
  }

  // 完成所有结构变更后再统一派发 on_hit 子技能，避免在遍历/回调中修改 registry。
  for (size_t hookIdx = 0; hookIdx < pendingHookCount; ++hookIdx) {
    const PendingOrbitHook &hook = pendingHooks[hookIdx];
    if (!registry.valid(hook.caster) || hook.skill_id == 0 ||
        hook.depth == 0 || hook.depth >= kMaxTriggerDepth) {
      continue;
    }
    const entt::entity triggerTarget =
        registry.valid(hook.target) ? hook.target : entt::null;
    (void)SkillSystem::TriggerCast(registry, hook.caster, hook.skill_id,
                                   triggerTarget, hook.pos, hook.depth, 1.0f);
  }
}

} // namespace NoMoreDay
