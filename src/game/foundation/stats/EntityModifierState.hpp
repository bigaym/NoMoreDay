#pragma once
#include "game/foundation/data/TagRegistry.hpp"

#include "game/foundation/components/TransformComponents.hpp"
#include "game/foundation/components/GameplayCommonComponents.hpp"
#include "game/foundation/components/EquipmentComponent.hpp"
#include "game/foundation/components/EntityModifierRuntimeComponent.hpp"
#include "game/foundation/components/ItemComponent.hpp"
#include "game/foundation/components/PlayerState.hpp"
#include "game/foundation/components/Progression.hpp"
#include "game/foundation/components/skill/BladeMasteryComponents.hpp"
#include "game/foundation/components/SkillStatusComponent.hpp"
#include "game/foundation/data/StatusSkillRegistry.hpp"
#include "game/foundation/components/CombatStats.hpp"
#include "game/foundation/stats/AttributePipeline.hpp"
#include "core/logging/Logger.hpp"
#include "game/foundation/components/ModifierContext.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <span>
#include <cstdint>

#include <entt/entity/registry.hpp>

namespace NoMoreDay {
namespace ModifierRuntimeState {

// 实体动态来源快照。条件位阈值与 ModifierEvalContext 的约定一致：
// LowHealth 取 <=35% 生命，FullHealth 取 >=100% 生命。
struct EntityDynamicSnapshot {
  float hp_pct = 100.0f;
  float missing_hp_pct = 0.0f;
  float mana = 0.0f;
  float barrier = 0.0f;
  uint32_t condition_flags = 0;
  uint8_t active_status_count = 0;
  uint8_t active_aura_count = 0;
  // 超出 32 槽未写入快照的激活状态条目数（饱和计数），供调用方观测与告警。
  uint32_t overflow_status_count = 0;
  // 按状态 ID 聚合层数后的激活状态快照（最多 32 项），仅 [0, count) 有效。
  std::array<StatusStackView, 32> active_statuses;
};

inline constexpr float kLowHealthThresholdPct = 35.0f;
inline constexpr float kFullHealthThresholdPct = 100.0f - 0.001f;
inline constexpr float kMovingSpeedThresholdSq = 1.0f;

// 32 槽状态快照溢出限流告警：首次与每累计 1024 条记录一次，避免热路径刷屏。
inline void ReportStatusSnapshotOverflow(const uint32_t dropped) {
  if (dropped == 0u) {
    return;
  }
  static std::atomic<uint32_t> s_dropped_total{0};
  const uint32_t before =
      s_dropped_total.fetch_add(dropped, std::memory_order_relaxed);
  const uint32_t after = before + dropped;
  if (after < before) {
    return;
  }
  if (before == 0u || (before / 1024u) != (after / 1024u)) {
    LOG_WARN("EntityModifierState: active status snapshot full (32), dropped "
             "{} status(es), total dropped {}",
             dropped, after);
  }
}

inline EntityDynamicSnapshot
ReadEntityDynamicSnapshot(const entt::registry &registry,
                          const entt::entity entity) {
  EntityDynamicSnapshot snapshot;

  float hpPct = 100.0f;
  if (const auto *health = registry.try_get<HealthComponent>(entity);
      health != nullptr && health->max > 0.0f) {
    hpPct = std::clamp((health->current / health->max) * 100.0f, 0.0f, 100.0f);
  } else if (const auto *stats = registry.try_get<CombatStats>(entity);
             stats != nullptr && stats->max_health > 0.0f) {
    hpPct = std::clamp((stats->health / stats->max_health) * 100.0f, 0.0f,
                       100.0f);
  }
  snapshot.hp_pct = hpPct;
  snapshot.missing_hp_pct = 100.0f - hpPct;

  if (const auto *stats = registry.try_get<CombatStats>(entity);
      stats != nullptr) {
    snapshot.mana = stats->mana;
    snapshot.barrier = stats->barrier;
  }

  uint32_t flags = 0;
  if (hpPct <= kLowHealthThresholdPct) {
    flags |= static_cast<uint32_t>(ModifierConditionFlags::LowHealth);
  }
  if (hpPct >= kFullHealthThresholdPct) {
    flags |= static_cast<uint32_t>(ModifierConditionFlags::FullHealth);
  }
  if (snapshot.barrier > 0.0f) {
    flags |= static_cast<uint32_t>(ModifierConditionFlags::HasBarrier);
  }

  if (const auto *stance = registry.try_get<MovementStanceComponent>(entity);
      stance != nullptr && stance->stance == MovementStance::SwordRiding) {
    flags |= static_cast<uint32_t>(ModifierConditionFlags::SwordRiding);
  }
  if (const auto *velocity = registry.try_get<Velocity>(entity);
      velocity != nullptr) {
    const float speedSq =
        velocity->vx * velocity->vx + velocity->vy * velocity->vy;
    const bool moving = speedSq > kMovingSpeedThresholdSq;
    flags |= moving ? static_cast<uint32_t>(ModifierConditionFlags::Moving)
                    : static_cast<uint32_t>(ModifierConditionFlags::Stationary);
  }

  snapshot.condition_flags = flags;

  // 读取激活状态：同 ID 多实例层数求和写入状态栈视图；
  // 光环计数按活跃实例数统计（不因同 ID 合并而少计），层数视图仍保留合计。
  uint32_t dropped_statuses = 0;
  if (const auto *statuses = registry.try_get<SkillStatusComponent>(entity);
      statuses != nullptr) {
    for (uint8_t i = 0; i < statuses->ClampedCount(); ++i) {
      const auto &inst = statuses->instances[i];
      if (inst.stacks <= 0) {
        continue;
      }
      if (inst.HasFlag(StatusFlags::IsAuraChild)) {
        const uint32_t next =
            static_cast<uint32_t>(snapshot.active_aura_count) + 1u;
        snapshot.active_aura_count =
            static_cast<uint8_t>(std::min<uint32_t>(next, 255u));
      }
      bool merged = false;
      for (uint8_t j = 0; j < snapshot.active_status_count; ++j) {
        if (snapshot.active_statuses[j].status_skill_id ==
            inst.status_skill_id) {
          // 同 ID 多实例层数求和，并保持首次出现顺序。
          const int32_t sum =
              static_cast<int32_t>(snapshot.active_statuses[j].stacks) +
              inst.stacks;
          snapshot.active_statuses[j].stacks =
              static_cast<int16_t>(std::clamp(sum, 0, 32767));
          merged = true;
          break;
        }
      }
      if (merged) {
        continue;
      }
      if (snapshot.active_status_count < snapshot.active_statuses.size()) {
        snapshot.active_statuses[snapshot.active_status_count].status_skill_id =
            inst.status_skill_id;
        snapshot.active_statuses[snapshot.active_status_count].stacks =
            inst.stacks;
        ++snapshot.active_status_count;
      } else {
        ++dropped_statuses;
      }
    }
  }
  snapshot.overflow_status_count = dropped_statuses;
  ReportStatusSnapshotOverflow(dropped_statuses);
  return snapshot;
}

// 属性管线预取的组件指针：传入后跳过对应类型的 pool 查找（nullptr 表示该组件不存在）。
struct EvalContextPrefetch {
  const CombatStats *combat = nullptr;
  const EquipmentComponent *equipment = nullptr;
  const MovementStanceComponent *stance = nullptr;
  const SkillStatusComponent *statuses = nullptr;
};

// 状态遍历产物：构建状态视图的同一次遍历顺带收集补算记录 ID 与尾段旗标，
// 属性管线据此判断是否需要 UMR 补算，无需再单独完整遍历一遍状态列表。
struct EvalContextScanOut {
  std::array<uint32_t, 64> record_ids{};
  uint32_t record_count = 0;
  bool move_speed_cap_120 = false;
  bool sure_strike_locked = false;
};

// 阶段一：仅扫描活跃状态，填充 active_statuses 与计数，并按需收集补算记录 ID。
inline void FillEvalContextStatuses(const entt::registry &registry,
                                    const entt::entity entity,
                                    ModifierEvalContext &ctx,
                                    const EvalContextPrefetch *prefetch = nullptr,
                                    EvalContextScanOut *scanOut = nullptr);

// 阶段二：填充状态之外的全部动态来源（职业/装备/节点/生命法力护盾/条件旗标）。
inline void FillEvalContextRest(const entt::registry &registry,
                                const entt::entity entity,
                                ModifierEvalContext &ctx,
                                const EvalContextPrefetch *prefetch = nullptr) {
  ctx.profession_id = 0;
  ctx.skill_id = 0;
  ctx.skill_tags = Tag::None;
  ctx.weapon_class_mask = 0xFFFFFFFFu;
  ctx.equip_slot_mask = 0xFFFFFFFFu;
  ctx.active_node_ids.clear();
  ctx.node_points.clear();
  // 剑意层数直接取当前资源值（非状态层），供 ScaleByBladeStacks 实时缩放。
  if (const auto *blade = registry.try_get<BladeResourceComponent>(entity)) {
    ctx.blade_stacks = static_cast<int16_t>(
        std::clamp(blade->current, 0, 32767));
  } else {
    ctx.blade_stacks = 0;
  }

  // 每类组件只解析一次存储指针，避免装备槽位与多组件读取在热路径上
  // 反复按类型查找 pool。
  const auto *astrolabeStorage = registry.storage<AstrolabeComponent>();
  if (astrolabeStorage != nullptr && astrolabeStorage->contains(entity)) {
    const auto &astrolabe = astrolabeStorage->get(entity);
    if (astrolabe.mainProfession >= 0) {
      ctx.profession_id = static_cast<uint32_t>(astrolabe.mainProfession);
    }
    // 星盘节点加点必须进入求值上下文，否则专精/节点白名单修饰符恒按 0 点求值。
    ctx.node_points.reserve(astrolabe.nodePoints.size());
    for (const auto &[nodeId, points] : astrolabe.nodePoints) {
      if (points > 0) {
        ctx.node_points.push_back(
            {static_cast<uint32_t>(nodeId), static_cast<uint16_t>(points)});
      }
    }
    std::sort(ctx.node_points.begin(), ctx.node_points.end(),
              [](const NodePointEntry &a, const NodePointEntry &b) {
                return a.node_id < b.node_id;
              });
    ctx.active_node_ids.reserve(ctx.node_points.size());
    for (const auto &entry : ctx.node_points) {
      ctx.active_node_ids.push_back(entry.node_id);
    }
  }

  // 武器类别与装备槽位同样来自目标实体当前装备，避免过滤器字段被硬编码为
  // 全通配而让限定武器/槽位的记录错误生效。槽位掩码按已佩戴槽位聚合，
  // 戒指三别名槽统一归一为组合掩码，与 EquipmentModifierAdapter 口径一致。
  constexpr uint32_t kRingSlotMask =
      (1u << static_cast<uint32_t>(EquipmentSlot::Ring1)) |
      (1u << static_cast<uint32_t>(EquipmentSlot::Ring2)) |
      (1u << static_cast<uint32_t>(EquipmentSlot::Ring));
  uint32_t weaponMask = 0u;
  uint32_t equipSlotMask = 0u;
  const EquipmentComponent *equipment = nullptr;
  if (prefetch != nullptr) {
    equipment = prefetch->equipment;
  } else {
    const auto *equipmentStorage = registry.storage<EquipmentComponent>();
    if (equipmentStorage != nullptr && equipmentStorage->contains(entity)) {
      equipment = &equipmentStorage->get(entity);
    }
  }
  const auto *itemStorage = registry.storage<ItemComponent>();
  if (equipment != nullptr) {
    const size_t slotCount = equipment->slots.size();
    for (size_t slotIndex = 0; slotIndex < slotCount; ++slotIndex) {
      const entt::entity itemEntity = equipment->slots[slotIndex];
      if (itemStorage == nullptr || !itemStorage->contains(itemEntity)) {
        continue;
      }
      const auto slotEnum = static_cast<EquipmentSlot>(slotIndex);
      uint32_t slotBit = 1u << static_cast<uint32_t>(slotIndex);
      if (slotEnum == EquipmentSlot::Ring1 ||
          slotEnum == EquipmentSlot::Ring2 ||
          slotEnum == EquipmentSlot::Ring) {
        slotBit = kRingSlotMask;
      }
      equipSlotMask |= slotBit;
      if (slotEnum == EquipmentSlot::MainHand ||
          slotEnum == EquipmentSlot::OffHand) {
        const auto &item = itemStorage->get(itemEntity);
        if (item.weaponSubtype != WeaponSubtype::None) {
          weaponMask |= 1u << static_cast<uint32_t>(item.weaponSubtype);
        }
      }
    }
  }
  const uint32_t unarmedMask = 1u << static_cast<uint32_t>(WeaponSubtype::None);
  ctx.weapon_class_mask = (weaponMask != 0u) ? weaponMask : unarmedMask;
  ctx.equip_slot_mask = equipSlotMask;

  // 与 ReadEntityDynamicSnapshot 保持同一语义，但直接写入上下文，
  // 省去 32 项状态数组的整表零初始化与往返拷贝。
  const CombatStats *combat = nullptr;
  if (prefetch != nullptr) {
    combat = prefetch->combat;
  } else {
    const auto *combatStorage = registry.storage<CombatStats>();
    if (combatStorage != nullptr && combatStorage->contains(entity)) {
      combat = &combatStorage->get(entity);
    }
  }
  float hpPct = 100.0f;
  const auto *healthStorage = registry.storage<HealthComponent>();
  if (healthStorage != nullptr && healthStorage->contains(entity) &&
      healthStorage->get(entity).max > 0.0f) {
    const auto &health = healthStorage->get(entity);
    hpPct = std::clamp((health.current / health.max) * 100.0f, 0.0f, 100.0f);
  } else if (combat != nullptr && combat->max_health > 0.0f) {
    hpPct = std::clamp((combat->health / combat->max_health) * 100.0f, 0.0f,
                       100.0f);
  }
  ctx.current_hp_pct = hpPct;
  ctx.missing_hp_pct = 100.0f - hpPct;

  ctx.current_mana = 0.0f;
  ctx.current_barrier = 0.0f;
  if (combat != nullptr) {
    ctx.current_mana = combat->mana;
    ctx.current_barrier = combat->barrier;
  }

  uint32_t flags = 0;
  if (hpPct <= kLowHealthThresholdPct) {
    flags |= static_cast<uint32_t>(ModifierConditionFlags::LowHealth);
  }
  if (hpPct >= kFullHealthThresholdPct) {
    flags |= static_cast<uint32_t>(ModifierConditionFlags::FullHealth);
  }
  if (ctx.current_barrier > 0.0f) {
    flags |= static_cast<uint32_t>(ModifierConditionFlags::HasBarrier);
  }
  const MovementStanceComponent *stance = nullptr;
  if (prefetch != nullptr) {
    stance = prefetch->stance;
  } else {
    const auto *stanceStorage = registry.storage<MovementStanceComponent>();
    if (stanceStorage != nullptr && stanceStorage->contains(entity)) {
      stance = &stanceStorage->get(entity);
    }
  }
  if (stance != nullptr && stance->stance == MovementStance::SwordRiding) {
    flags |= static_cast<uint32_t>(ModifierConditionFlags::SwordRiding);
  }
  const auto *velocityStorage = registry.storage<Velocity>();
  if (velocityStorage != nullptr && velocityStorage->contains(entity)) {
    const auto &velocity = velocityStorage->get(entity);
    const float speedSq =
        velocity.vx * velocity.vx + velocity.vy * velocity.vy;
    const bool moving = speedSq > kMovingSpeedThresholdSq;
    flags |= moving ? static_cast<uint32_t>(ModifierConditionFlags::Moving)
                    : static_cast<uint32_t>(ModifierConditionFlags::Stationary);
  }
  ctx.condition_flags = flags;

}
// 阶段一：状态视图构建。补算记录 ID 与尾段旗标在同一次遍历内顺带收集，
// 属性管线据此判断是否需要 UMR 补算，无需再单独遍历一遍状态列表。
inline void FillEvalContextStatuses(const entt::registry &registry,
                                    const entt::entity entity,
                                    ModifierEvalContext &ctx,
                                    const EvalContextPrefetch *prefetch,
                                    EvalContextScanOut *scanOut) {
  ctx.active_status_count = 0;
  ctx.active_aura_count = 0;
  ctx.overflow_status_count = 0;
  uint32_t dropped_statuses = 0;
  const SkillStatusComponent *statusSource = nullptr;
  if (prefetch != nullptr) {
    statusSource = prefetch->statuses;
  } else {
    const auto *statusStorage = registry.storage<SkillStatusComponent>();
    if (statusStorage != nullptr && statusStorage->contains(entity)) {
      statusSource = &statusStorage->get(entity);
    }
  }
  if (statusSource != nullptr) {
    const auto &statuses = *statusSource;
    const StatusSkillRegistry &statusRegistry = StatusSkillRegistry::Get();
    // 状态 ID 在合法区间内时使用 1000 位位图做首次出现 O(1) 判重，
    // 仅同 ID 重复或越界合成 ID 才回退线性扫描层数槽位。
    std::array<uint64_t, 16> seenStatusBits{};
    for (uint8_t i = 0; i < statuses.ClampedCount(); ++i) {
      const auto &inst = statuses.instances[i];
      if (inst.stacks <= 0) {
        continue;
      }
      const uint32_t statusId = inst.status_skill_id;
      if (scanOut != nullptr) {
        const uint32_t defFlags = statusRegistry.GetStatusFlags(statusId);
        if (HasStatusFlag(defFlags, StatusFlags::MoveSpeedCap120)) {
          scanOut->move_speed_cap_120 = true;
        }
        if (inst.HasFlag(StatusFlags::SureStrike) ||
            HasStatusFlag(defFlags, StatusFlags::SureStrike)) {
          scanOut->sure_strike_locked = true;
        }
        const std::span<const uint32_t> recordIds =
            statusRegistry.GetModifierRecordIds(statusId);
        for (const uint32_t recordId : recordIds) {
          bool duplicateRecord = false;
          for (uint32_t k = 0; k < scanOut->record_count; ++k) {
            if (scanOut->record_ids[k] == recordId) {
              duplicateRecord = true;
              break;
            }
          }
          if (!duplicateRecord &&
              scanOut->record_count < scanOut->record_ids.size()) {
            scanOut->record_ids[scanOut->record_count++] = recordId;
          }
        }
      }
      if (inst.HasFlag(StatusFlags::IsAuraChild)) {
        const uint32_t next =
            static_cast<uint32_t>(ctx.active_aura_count) + 1u;
        ctx.active_aura_count =
            static_cast<uint8_t>(std::min<uint32_t>(next, 255u));
      }
      bool duplicateCandidate = true;
      if (statusId >= SkillStatusComponent::kMinStatusSkillId &&
          statusId <= SkillStatusComponent::kMaxStatusSkillId) {
        const uint32_t offset =
            statusId - SkillStatusComponent::kMinStatusSkillId;
        const uint64_t bit = uint64_t{1} << (offset & 63u);
        const size_t word = offset >> 6;
        if ((seenStatusBits[word] & bit) == 0u) {
          seenStatusBits[word] |= bit;
          duplicateCandidate = false;
        }
      }
      bool merged = false;
      if (duplicateCandidate) {
        for (uint8_t j = 0; j < ctx.active_status_count; ++j) {
          if (ctx.active_statuses[j].status_skill_id == statusId) {
            const int32_t sum =
                static_cast<int32_t>(ctx.active_statuses[j].stacks) +
                inst.stacks;
            ctx.active_statuses[j].stacks =
                static_cast<int16_t>(std::clamp(sum, 0, 32767));
            merged = true;
            break;
          }
        }
      }
      if (merged) {
        continue;
      }
      if (ctx.active_status_count < ctx.active_statuses.size()) {
        ctx.active_statuses[ctx.active_status_count].status_skill_id = statusId;
        ctx.active_statuses[ctx.active_status_count].stacks = inst.stacks;
        ++ctx.active_status_count;
      } else {
        ++dropped_statuses;
      }
    }
  }
  ctx.overflow_status_count = dropped_statuses;
  ReportStatusSnapshotOverflow(dropped_statuses);
}

// 完整快照：阶段二 + 阶段一，语义等同于拆分前的单函数实现。
inline void FillEvalContext(const entt::registry &registry,
                            const entt::entity entity,
                            ModifierEvalContext &ctx,
                            const float *pass1_stats = nullptr,
                            const EvalContextPrefetch *prefetch = nullptr) {
  FillEvalContextRest(registry, entity, ctx, prefetch);
  FillEvalContextStatuses(registry, entity, ctx, prefetch, nullptr);
  ctx.pass1_stats = pass1_stats;
}

inline ModifierEvalContext
BuildEvalContext(const entt::registry &registry, const entt::entity entity,
                 const float *pass1_stats = nullptr) {
  ModifierEvalContext ctx;
  FillEvalContext(registry, entity, ctx, pass1_stats);
  return ctx;
}

// 立即以 source_prebaked 两阶段属性管线烘焙目标实体当前 UMR 请求：
// 属性只通过 AttributePipeline::Calculate 应用一次，随后清除 StatsDirty，
// 使同帧后续 StatsSystem::update 不会再次触发重算而与即时结果冲突。
// 返回是否实际执行了烘焙（无 CombatStats 或无 UMR 组件时返回 false）。
inline bool BakeEntityModifiersImmediately(entt::registry &registry,
                                           const entt::entity entity) {
  if (registry.try_get<CombatStats>(entity) == nullptr) {
    return false;
  }
  const auto *umr = registry.try_get<EntityModifierRuntimeComponent>(entity);
  if (umr == nullptr || umr->Requests().empty()) {
    return false;
  }
  AttributePipeline::Calculate(registry, entity);
  registry.remove<StatsDirty>(entity);
  return true;
}

// 请求-评估-应用贯通入口：把一条 UMR 请求写入目标实体组件后立即烘焙。
// 若目标缺少 CombatStats 则仅登记请求并标记 StatsDirty；组件满时返回 false。
inline bool AddModifierRequestAndBake(entt::registry &registry,
                                      const entt::entity entity,
                                      const ModifierRecordRequest &request) {
  auto &umr = registry.get_or_emplace<EntityModifierRuntimeComponent>(entity);
  if (!umr.Add(request)) {
    return false;
  }
  if (!BakeEntityModifiersImmediately(registry, entity)) {
    registry.get_or_emplace<StatsDirty>(entity);
  }
  return true;
}

} // namespace ModifierRuntimeState
} // namespace NoMoreDay
