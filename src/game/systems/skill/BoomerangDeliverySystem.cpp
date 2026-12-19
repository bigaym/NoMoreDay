#include "game/systems/skill/BoomerangDeliverySystem.hpp"

#include "game/foundation/components/AIComponent.hpp"
#include "game/foundation/components/Buff.hpp"
#include "game/foundation/components/TransformComponents.hpp"
#include "game/foundation/components/EntityLifecycleComponents.hpp"
#include "game/foundation/components/GameplayCommonComponents.hpp"
#include "game/foundation/components/DeliveryArchetypes.hpp"
#include "game/foundation/components/EnemyComponent.hpp"
#include "game/foundation/components/Projectile.hpp"
#include "game/foundation/components/skill/SkillProfileDefs.hpp"
#include "game/foundation/components/skill/BladeMasteryComponents.hpp"
#include "game/foundation/components/SkillStatusComponent.hpp"
#include "game/foundation/components/StatModifiers.hpp"
#include "game/foundation/components/CombatStats.hpp"
#include "game/foundation/data/BuffIds.hpp"
#include "game/foundation/data/StatusSkillRegistry.hpp"
#include "game/foundation/data/TagRegistry.hpp"
#include "game/contracts/AilmentResolutionHooks.hpp"
#include "game/foundation/components/DamageSnapshot.hpp"
#include "game/systems/skill/ElementPathSystem.hpp"
#include "game/systems/skill/SkillSystem.hpp"
#include "game/systems/skill/StunApplication.hpp"
#include "game/systems/skill/SevenStarSlashShared.hpp"
#include "game/systems/skill/SkillBehaviorRegistry.hpp"
#include "core/math/ThreadSafeRandom.hpp"
#include "engine/render/GPUParticleSystem.hpp"
#include "engine/render/GPUSkillEffectSystem.hpp"
#include "engine/render/RenderSystem.hpp"

#include "raymath.h"
#include "core/logging/Logger.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <string>
#include <string_view>
#include "engine/render/RenderAbiAndConstants.hpp"

namespace NoMoreDay {
namespace {

// 单帧回旋体快照上限与延迟销毁队列上限（定容栈缓冲，避免热路径堆分配）。
constexpr size_t kMaxBoomerangsPerFrame = 128;
// 回旋体统一接刃阈值：全工程唯一权威判定，避免双状态机各执一套
constexpr float kReturnCatchThreshold = 32.0f;
// 870/872 元素路径沿轨迹生成的节流间隔
constexpr float kElementPathSpawnInterval = 0.05f;
// 810 滞空切割节拍：每 0.2s 一次
constexpr float kHoverCutInterval = 0.2f;

// 1115 星河回旋：飞刃回旋折返分裂的兜底参数（数据源 status 3059 params）。
constexpr uint32_t kBladeBoomerangSkillId = 8u;
constexpr int kBoomerangSplitCount = 3;
constexpr float kBoomerangSplitDamagePct = 0.35f;
constexpr float kBoomerangSplitRadiusPct = 0.6f;
constexpr float kBoomerangSplitSpeedPct = 0.8f;
constexpr float kBoomerangSplitSpreadDeg = 60.0f;
constexpr float kBoomerangSplitLifeTime = 3.0f;
// 873 接刃电磁爆发的默认半径（未配置牵引半径时）
constexpr float kElectromagneticBurstRadius = 80.0f;

// 轻型/中型敌人筛选：Boss 与重甲(TANK)视为重型，不受 850/851 折返牵引
bool IsHeavyEnemy(entt::registry &registry, entt::entity e) {
  if (registry.any_of<BossBattleComponent>(e)) {
    return true;
  }
  if (const auto *state = registry.try_get<EnemyStateComponent>(e)) {
    return state->archetypeType == EnemyArchetype::TANK;
  }
  return false;
}

// 通用百分比增益/减益附加：刷新叠加交给 AddOrRefresh
void AddPercentBuff(entt::registry &registry, entt::entity owner,
                    std::string_view id, const char *name, BuffType type,
                    StatType stat, float value, float duration, int maxStacks,
                    bool isDebuff) {
  auto &effects = registry.get_or_emplace<ActiveEffectsComponent>(owner);
  BuffEffect buff;
  buff.id.assign(id);
  buff.name = name;
  buff.type = type;
  buff.duration = duration;
  buff.remaining = duration;
  buff.max_stacks = std::max(1, maxStacks);
  buff.is_debuff = isDebuff;
  buff.modifiers.push_back(
      {.value = value, .type = stat, .mode = ModifierMode::PercentAdd});
  effects.AddOrRefresh(buff);
  (void)registry.get_or_emplace<StatsDirty>(owner);
}

// 折返阶段击杀标记：接刃时供 835 判定使用
void MarkReturningKills(entt::registry &registry, entt::entity blade,
                        BoomerangComponent &bc) {
  const auto *proj = registry.try_get<Projectile>(blade);
  if (proj == nullptr) {
    return;
  }
  const auto killed = [&](entt::entity hit) {
    return hit != entt::null && registry.valid(hit) &&
           registry.all_of<KilledTag>(hit);
  };
  // 折返起点已 ClearHits（hit_count 归零），只统计折返阶段新命中
  const uint16_t inlineCount = std::min<uint16_t>(
      proj->hit_count, static_cast<uint16_t>(proj->hit_cache.size()));
  for (uint16_t i = 0; i < inlineCount; ++i) {
    if (killed(proj->hit_cache[i])) {
      bc.returning_kill_occurred = true;
      return;
    }
  }
  for (auto hit : proj->overflow_hits) {
    if (killed(hit)) {
      bc.returning_kill_occurred = true;
      return;
    }
  }
}

// 810 滞空切割：对半径内敌人派发一次技能命中，使 811/813/852 等节点自然生效
void ApplyHoverCut(entt::registry &registry, systems::SpatialHashGrid &grid,
                   entt::entity blade, const BoomerangComponent &bc,
                   const Vector2 &bladePos) {
  if (!registry.valid(bc.owner)) {
    return;
  }
  const auto hit = SkillBehaviorRegistry::GetHit(bc.skill_id);
  if (hit == nullptr) {
    return;
  }
  const auto *proj = registry.try_get<Projectile>(blade);
  const float radius =
      (proj != nullptr && proj->radius > 0.0f) ? proj->radius : 40.0f;
  grid.query({bladePos.x, bladePos.y}, radius,
             [&](entt::entity target, const Position &) {
               if (!registry.valid(target) ||
                   !registry.any_of<EnemyTag>(target) ||
                   registry.any_of<KilledTag>(target)) {
                 return;
               }
               hit(registry, bc.owner, target, Tag::Hit, false);
             });
}

// 850/851 折返路径牵引：沿路径把轻/中型敌人拉向施法者，范围由组件字段共同决定
void ApplyReturnPull(entt::registry &registry, systems::SpatialHashGrid &grid,
                     const BoomerangComponent &bc, const Vector2 &bladePos,
                     const Vector2 &targetPos, float dt) {
  const float radius =
      bc.pull_radius * (bc.pull_radius_mult > 0.0f ? bc.pull_radius_mult : 1.0f);
  if (radius <= 0.0f || bc.pull_strength <= 0.0f) {
    return;
  }
  grid.query({bladePos.x, bladePos.y}, radius,
             [&](entt::entity target, const Position &tpos) {
               if (!registry.valid(target) ||
                   !registry.any_of<EnemyTag>(target) ||
                   registry.any_of<KilledTag>(target)) {
                 return;
               }
               if (IsHeavyEnemy(registry, target)) {
                 return;
               }
               auto *tvel = registry.try_get<Velocity>(target);
               if (tvel == nullptr) {
                 return;
               }
               Vector2 toward = {targetPos.x - tpos.x, targetPos.y - tpos.y};
               const float dist = Vector2Length(toward);
               if (dist <= 1.0f) {
                 return;
               }
               const Vector2 dir = Vector2Scale(toward, 1.0f / dist);
               tvel->vx += dir.x * bc.pull_strength * dt;
               tvel->vy += dir.y * bc.pull_strength * dt;
             });
}

// 870/872 元素路径：按节流沿上一帧到当前帧的飞行线段生成残留
void EmitElementPath(entt::registry &registry, entt::entity blade,
                     BoomerangComponent &bc, const Position &pos,
                     const Velocity &vel, float dt) {
  if (bc.element_path_tag == Tag::None) {
    return;
  }
  bc.path_spawn_timer -= dt;
  if (bc.path_spawn_timer > 0.0f) {
    return;
  }
  bc.path_spawn_timer = kElementPathSpawnInterval;

  const auto *proj = registry.try_get<Projectile>(blade);
  const float baseHalfWidth =
      (proj != nullptr && proj->radius > 0.0f) ? proj->radius * 0.5f : 12.0f;

  element_path::SpawnParams params{};
  params.owner = bc.owner;
  params.cast_id = bc.cast_id;
  params.skill_id = bc.skill_id;
  params.element_tag = bc.element_path_tag;
  params.start = {pos.x - vel.vx * dt, pos.y - vel.vy * dt};
  params.end = {pos.x, pos.y};
  params.half_width = baseHalfWidth * bc.path_width_mult;
  params.duration = 3.0f * bc.path_duration_mult;
  params.amp = bc.path_amp;
  params.penetration = bc.path_pen;
  params.arc_freq_mult = bc.arc_freq_mult;
  element_path::Spawn(registry, params);
}

// 接刃统一结算入口：832/833/834/815/835/873 全部在此处理
void HandleCatch(entt::registry &registry, entt::entity blade,
                 BoomerangComponent &bc) {
  const entt::entity owner = bc.owner;
  if (!registry.valid(owner)) {
    return;
  }

  // 832 接剑：同一 cast 的多把侧刃只结算一次回蓝
  if (bc.catch_mana > 0.0f) {
    if (auto *stats = registry.try_get<CombatStats>(owner)) {
      stats->mana = std::min(stats->max_mana, stats->mana + bc.catch_mana);
      (void)registry.get_or_emplace<StatsDirty>(owner);
    }
    for (auto other : registry.view<BoomerangComponent>()) {
      auto &otherBc = registry.get<BoomerangComponent>(other);
      if (otherBc.owner == owner && otherBc.cast_id == bc.cast_id) {
        otherBc.catch_mana = 0.0f;
      }
    }
  }

  // 833 连环劲：接剑后攻速提升，2s 内无限叠加刷新
  if (bc.combo_attack_speed > 0.0f) {
    AddPercentBuff(registry, owner,
                   BuffIdToString(BuffId::BladeBoomerangCombo),
                   "Blade Boomerang Combo", BuffType::AttackUp,
                   StatType::AttackSpeed, bc.combo_attack_speed, 2.0f, 99,
                   false);
  }

  // 834 御剑接踵：处于剑步时延长剑步，并施加下次投掷免蓝
  if (bc.step_extend_sec > 0.0f) {
    if (auto *step = skills::seven_star_shared::FindBuff(
            registry, owner, BuffIdToString(BuffId::SwordStep))) {
      step->remaining += bc.step_extend_sec;
      step->duration += bc.step_extend_sec;
      (void)registry.get_or_emplace<StatsDirty>(owner);

      auto &effects = registry.get_or_emplace<ActiveEffectsComponent>(owner);
      BuffEffect freeCast;
      freeCast.id.assign(BuffIdToString(BuffId::BladeBoomerangFreeCast));
      freeCast.name = "Blade Boomerang Free Cast";
      freeCast.type = BuffType::PowerBoost;
      freeCast.kind = BuffKind::FreeCast;
      freeCast.source_skill_id = bc.skill_id;
      freeCast.duration = 3.0f;
      freeCast.remaining = 3.0f;
      effects.AddOrRefresh(freeCast);
    }
  }

  // 815 风眼：本次飞行累计流血伤害按比例转化为治疗
  if (bc.heal_bleed_pct > 0.0f && bc.bleed_damage_pool > 0.0f) {
    const float heal = bc.heal_bleed_pct * bc.bleed_damage_pool;
    // 981 逆脉禁疗：窗口内禁止一切生命回复。
    const auto *trance = registry.try_get<PhantomTranceComponent>(owner);
    const bool death_seal_active = trance != nullptr && IsDeathSealActive(*trance);
    if (heal > 0.0f && !death_seal_active) {
      if (auto *hp = registry.try_get<HealthComponent>(owner)) {
        hp->current = std::min(hp->max, hp->current + heal);
      }
    }
  }

  // 835 回旋游步：折返期间有击杀时，接剑净化减速/定身并给予短暂移速
  if (bc.returning_kill_occurred) {
    if (auto *effects = registry.try_get<ActiveEffectsComponent>(owner)) {
      std::erase_if(effects->effects, [](const BuffEffect &b) {
        // 净化范围以 BuffType 整数比较：减速/冻结/定身（含技能5 Chill 的 SpeedDown 载体）
        return b.type == BuffType::SpeedDown || b.type == BuffType::Freeze ||
               b.type == BuffType::Root;
      });
    }
    AddPercentBuff(registry, owner,
                   BuffIdToString(BuffId::BladeBoomerangSwift),
                   "Blade Boomerang Swift", BuffType::SpeedUp,
                   StatType::MoveSpeed, 20.0f, 2.0f, 1, false);
  }

  // 873 接刃电磁爆发：仅闪电路径（872）在接刃时触发
  if (bc.element_path_tag == Tag::Lightning &&
      registry.all_of<Position>(owner)) {
    const auto &ownerPos = registry.get<Position>(owner);
    const float radius =
        bc.pull_radius > 0.0f ? bc.pull_radius : kElectromagneticBurstRadius;
    element_path::Detonate(registry, owner, bc.element_path_tag,
                           {ownerPos.x, ownerPos.y}, radius);
  }
}

} // namespace

void BoomerangDeliverySystem::Update(entt::registry &registry,
                                     systems::SpatialHashGrid &grid, float dt) {
  // 先快照实体列表并在每帧内以值拷贝读写组件，避免回调（命中/眩晕/接刃）
  // 创建或销毁实体、修改组件池后令视图迭代器或引用失效。
  std::array<entt::entity, kMaxBoomerangsPerFrame> boomerangs{};
  size_t boomerangCount = 0;
  for (auto entity : registry.view<BoomerangComponent, Position, Velocity>()) {
    if (boomerangCount >= boomerangs.size()) {
      LOG_WARN("BoomerangDeliverySystem: boomerang batch full ({}), deferred to next frame",
               boomerangs.size());
      break;
    }
    boomerangs[boomerangCount++] = entity;
  }
  if (boomerangCount == 0) {
    return;
  }

  std::array<entt::entity, kMaxBoomerangsPerFrame> toDestroy{};
  size_t destroyCount = 0;
  auto queueDestroy = [&](entt::entity e) {
    if (destroyCount < toDestroy.size()) {
      toDestroy[destroyCount++] = e;
    } else {
      LOG_WARN("BoomerangDeliverySystem: destroy queue full ({}), deferred to next frame",
               toDestroy.size());
    }
  };

  // 统一进入折返：清空命中缓存并一次性应用折返伤害倍率
  const auto enterReturning = [&](entt::entity e, BoomerangComponent &b,
                                  Velocity &v) {
    b.phase = BoomerangPhase::Returning;
    v.vx = 0.0f;
    v.vy = 0.0f;
    if (auto *proj = registry.try_get<Projectile>(e)) {
      proj->ClearHits();
      if (b.returning_damage_mult != 1.0f) {
        // 保持单一口径：若投射物拥有 DamageSnapshotComponent，只缩放快照基础伤害；
        // 仅在无快照时才修改 payload_context->more_damage，杜绝两者同时乘算导致的平方叠加
        if (auto *snap = registry.try_get<damage::DamageSnapshotComponent>(e)) {
          for (auto &dmg : snap->snapshot.base_damage) {
            dmg *= b.returning_damage_mult;
          }
        } else if (proj->payload_context.has_value()) {
          proj->payload_context->more_damage *= b.returning_damage_mult;
        } else {
          for (auto &m : proj->snapshot.damage_multipliers) {
            m *= b.returning_damage_mult;
          }
        }
      }
    }

    // 1115 星河回旋：折返阶段分裂为若干小型飞刃，单发伤害/体积/速度按状态参数缩减。
    const auto spawnSplitBlades = [&]() {
      if (b.skill_id != kBladeBoomerangSkillId || !registry.valid(b.owner)) {
        return;
      }
      const auto *statusComp = registry.try_get<SkillStatusComponent>(b.owner);
      if (statusComp == nullptr ||
          !HasActiveStatusFlag(*statusComp, StatusFlags::BoomerangGalaxy)) {
        return;
      }
      const auto *srcProj = registry.try_get<Projectile>(e);
      const auto *srcPos = registry.try_get<Position>(e);
      const auto *srcStats = registry.try_get<CombatStats>(e);
      const auto *ownerPos = registry.try_get<Position>(b.owner);
      if (srcProj == nullptr || srcPos == nullptr || srcStats == nullptr ||
          ownerPos == nullptr) {
        return;
      }
      const int splitCount = static_cast<int>(GetActiveStatusParam(
          *statusComp, StatusFlags::BoomerangGalaxy, "split_count",
          static_cast<float>(kBoomerangSplitCount)));
      const float splitDamage = GetActiveStatusParam(
          *statusComp, StatusFlags::BoomerangGalaxy, "split_damage_pct",
          kBoomerangSplitDamagePct);
      const float splitRadius = GetActiveStatusParam(
          *statusComp, StatusFlags::BoomerangGalaxy, "split_radius_pct",
          kBoomerangSplitRadiusPct);
      const float splitSpeed = GetActiveStatusParam(
          *statusComp, StatusFlags::BoomerangGalaxy, "split_speed_pct",
          kBoomerangSplitSpeedPct);
      const float spreadDeg = GetActiveStatusParam(
          *statusComp, StatusFlags::BoomerangGalaxy, "split_spread_deg",
          kBoomerangSplitSpreadDeg);
      Vector2 baseDir = Vector2Normalize(
          Vector2Subtract({ownerPos->x, ownerPos->y}, {srcPos->x, srcPos->y}));
      if (Vector2LengthSqr(baseDir) <= 0.0f) {
        baseDir = {1.0f, 0.0f};
      }
      for (int i = 0; i < splitCount; ++i) {
        const float offsetDeg =
            splitCount > 1
                ? -spreadDeg * 0.5f + spreadDeg * static_cast<float>(i) /
                                           static_cast<float>(splitCount - 1)
                : 0.0f;
        const Vector2 dir =
            Vector2Rotate(baseDir, offsetDeg * DEG2RAD);
        const float speed = srcProj->speed * splitSpeed;
        const entt::entity mini = registry.create();
        registry.emplace<LocalLevelTag>(mini);
        registry.emplace<Position>(mini, srcPos->x, srcPos->y);
        registry.emplace<Velocity>(mini, dir.x * speed, dir.y * speed);
        Projectile p = *srcProj;
        p.radius = srcProj->radius * splitRadius;
        p.speed = speed;
        p.lifeTime = kBoomerangSplitLifeTime;
        p.ClearHits();
        p.payload_context.reset();
        for (auto &mult : p.snapshot.damage_multipliers) {
          mult *= splitDamage;
        }
        registry.emplace<Projectile>(mini, p);
        registry.emplace<CombatStats>(mini, p.snapshot);
        registry.emplace<SkillComponent>(mini, kBladeBoomerangSkillId, b.owner);
        if (const auto *srcSnap =
                registry.try_get<damage::DamageSnapshotComponent>(e)) {
          auto &snap = registry.emplace<damage::DamageSnapshotComponent>(mini);
          snap = *srcSnap;
          for (auto &dmg : snap.snapshot.base_damage) {
            dmg *= splitDamage;
          }
        }
        auto &miniBc = registry.emplace<BoomerangComponent>(mini);
        miniBc.owner = b.owner;
        miniBc.cast_id = b.cast_id;
        miniBc.skill_id = kBladeBoomerangSkillId;
        miniBc.phase = BoomerangPhase::Returning;
        miniBc.returnTarget = entt::null;
        miniBc.returnSpeed = speed;
        miniBc.catch_by_owner = false;
        miniBc.returning_damage_mult = 1.0f;
        miniBc.hover_duration = 0.0f;
      }
    };
    spawnSplitBlades();
  };

  for (size_t idx = 0; idx < boomerangCount; ++idx) {
    const entt::entity entity = boomerangs[idx];
    if (!registry.valid(entity)) {
      continue;
    }
    const auto *bcPtr = registry.try_get<BoomerangComponent>(entity);
    const auto *posPtr = registry.try_get<Position>(entity);
    const auto *velPtr = registry.try_get<Velocity>(entity);
    if (bcPtr == nullptr || posPtr == nullptr || velPtr == nullptr) {
      continue;
    }
    BoomerangComponent bc = *bcPtr;
    Position pos = *posPtr;
    Velocity vel = *velPtr;
    const bool isBladeBoomerang = (bc.skill_id == 8u);

    // 870/872：元素路径在飞行各阶段持续沿轨迹生成
    if (isBladeBoomerang) {
      EmitElementPath(registry, entity, bc, pos, vel, dt);
    }

    switch (bc.phase) {
    case BoomerangPhase::Outward: {
      bool reached = false;
      const bool ownerHasPos =
          registry.valid(bc.owner) && registry.all_of<Position>(bc.owner);
      if (isBladeBoomerang && ownerHasPos) {
        // 设计 §3.8：飞出至最大距离立即折返
        Position ownerPos{};
        if (const auto *ownerPosPtr = registry.try_get<Position>(bc.owner)) {
          ownerPos = *ownerPosPtr;
        }
        const float maxDist = bc.max_distance > 0.0f ? bc.max_distance : 300.0f;
        const float dx = pos.x - ownerPos.x;
        const float dy = pos.y - ownerPos.y;
        reached = (dx * dx + dy * dy) >= maxDist * maxDist;
      } else {
        // 技能2等保持回旋计时折返语义（回归不变）
        bc.returnTimer -= dt;
        reached = bc.returnTimer <= 0.0f;
      }

      if (!reached) {
        break;
      }

      bc.apex_position = {pos.x, pos.y};

      // 顶点冲击波粒子：由原 ProjectileSystem 回旋分支迁移而来，技能2/8 共用
      if (const auto *proj = registry.try_get<Projectile>(entity)) {
        const float projRadius = proj->radius;
        components::GPUParticle shockwave;
        shockwave.position = {pos.x, pos.y};
        shockwave.velocity = {0.0f, 0.0f};
        shockwave.color = {180, 240, 255, 200};
        shockwave.lifetime = 0.4f;
        shockwave.maxLifetime = 0.4f;
        shockwave.scale = projRadius;
        shockwave.flags = 2;           // Glow
        shockwave.growthRate = 120.0f; // 快速膨胀
        systems::GPUParticleSystem::Get().Emit(shockwave);
      }

      // 仅配置了 hover_duration 的版本（810=0.8s）在顶点悬停
      if (bc.hover_duration > 0.0f) {
        bc.phase = BoomerangPhase::HoverApex;
        bc.hover_timer = bc.hover_duration;
        bc.returnTimer = 0.0f; // 悬停切割节拍累计器
        vel.vx = 0.0f;
        vel.vy = 0.0f;
      } else {
        enterReturning(entity, bc, vel);
      }
      break;
    }

    case BoomerangPhase::HoverApex: {
      vel.vx = 0.0f;
      vel.vy = 0.0f;
      bc.hover_timer -= dt;

      if (isBladeBoomerang) {
        // 810 滞空切割：每 0.2s 派发一次 AoE 命中
        bc.returnTimer += dt;
        while (bc.returnTimer >= kHoverCutInterval) {
          bc.returnTimer -= kHoverCutInterval;
          ApplyHoverCut(registry, grid, entity, bc, {pos.x, pos.y});
        }
      } else if (bc.pull_radius > 0.0f && bc.pull_strength > 0.0f) {
        // 技能2顶点的引力牵引
        const float pullRadius = bc.pull_radius;
        const float pullStrength = bc.pull_strength;
        grid.query({pos.x, pos.y}, pullRadius,
                   [&](entt::entity target, const Position &tpos) {
                     if (!registry.valid(target) ||
                         !registry.any_of<EnemyTag>(target) ||
                         registry.any_of<KilledTag>(target)) {
                       return;
                     }
                     Vector2 toCenter =
                         Vector2Subtract({pos.x, pos.y}, {tpos.x, tpos.y});
                     const float dist = Vector2Length(toCenter);
                     if (dist > 1.0f) {
                       const Vector2 pullDir =
                           Vector2Scale(toCenter, 1.0f / dist);
                       if (auto *tvel = registry.try_get<Velocity>(target)) {
                         tvel->vx += pullDir.x * pullStrength * dt;
                         tvel->vy += pullDir.y * pullStrength * dt;
                       }
                       // 直接叠加微量位移补偿，克服速度阻尼与 AI 覆盖，增强吸附手感
                       if (auto *tp = registry.try_get<Position>(target)) {
                         tp->x += pullDir.x * (pullStrength * 0.45f) * dt;
                         tp->y += pullDir.y * (pullStrength * 0.45f) * dt;
                       }
                     }
                   });

        // 黑洞视觉表现：
        // 1. 引力透镜空间扭曲
        ::RenderSystem::AddDistortionSource(pos.x, pos.y, pullRadius * 0.75f, 0.28f);

        // 2. 黑洞核心（深黑水墨圆）
        components::GPUSkillEffect holeCore = {};
        holeCore.position = {pos.x, pos.y};
        holeCore.velocity = {0.0f, 0.0f};
        holeCore.coreColor = {0.05f, 0.05f, 0.08f, 0.95f}; // 深黑水墨
        holeCore.glowColor = {0.10f, 0.15f, 0.25f, 0.70f};
        holeCore.radius = pullRadius * 0.35f;
        holeCore.sectorAngle = 360.0f;
        holeCore.type = 1.0f; // 核心圆
        holeCore.flags = NoMoreDay::render::skillfx::PackSkillEffectFlags(0u, bc.skill_id);
        systems::GPUSkillEffectSystem::Get().Submit(holeCore);

        // 3. 黑洞吸附流光环（淡青白水墨流光）
        components::GPUSkillEffect holeRing = {};
        holeRing.position = {pos.x, pos.y};
        holeRing.velocity = {0.0f, 0.0f};
        holeRing.coreColor = {0.40f, 0.85f, 1.00f, 0.90f}; // 淡青
        holeRing.glowColor = {0.75f, 0.95f, 1.00f, 0.80f};
        holeRing.radius = pullRadius * 0.65f;
        holeRing.sectorAngle = 360.0f;
        holeRing.type = 4.0f; // 环形流光
        holeRing.flags = NoMoreDay::render::skillfx::PackSkillEffectFlags(0u, bc.skill_id);
        systems::GPUSkillEffectSystem::Get().Submit(holeRing);

        // 4. 每帧向中心汇聚的水墨吸入粒子
        for (int p_i = 0; p_i < 2; ++p_i) {
          float angle = NoMoreDay::utils::ThreadSafeRandom::GetFloat(0.0f, 360.0f) * DEG2RAD;
          float spawnDist = NoMoreDay::utils::ThreadSafeRandom::GetFloat(pullRadius * 0.4f, pullRadius);
          Vector2 spawnPos = {pos.x + cosf(angle) * spawnDist, pos.y + sinf(angle) * spawnDist};
          Vector2 toHole = Vector2Subtract({pos.x, pos.y}, spawnPos);
          float d = Vector2Length(toHole);
          if (d > 1.0f) {
            Vector2 pDir = Vector2Scale(toHole, 1.0f / d);
            components::GPUParticle p;
            p.position = spawnPos;
            p.velocity = Vector2Scale(pDir, pullStrength * 0.9f);
            p.color = (p_i % 2 == 0) ? Color{195, 248, 245, 220} : Color{26, 26, 26, 200}; // Pale Cyan & Ink Black
            p.lifetime = 0.25f;
            p.maxLifetime = 0.25f;
            p.scale = NoMoreDay::utils::ThreadSafeRandom::GetFloat(2.0f, 4.0f);
            systems::GPUParticleSystem::Get().Emit(p);
          }
        }
      }

      if (bc.hover_timer > 0.0f) {
        break;
      }

      // 技能2：悬停结束时按需眩晕（深渊边缘 233）
      if (!isBladeBoomerang && bc.stun_on_apex_end && bc.pull_radius > 0.0f) {
        const float pullRadius = bc.pull_radius;
        grid.query({pos.x, pos.y}, pullRadius,
                   [&](entt::entity target, const Position &) {
                     if (!registry.valid(target) ||
                         !registry.any_of<EnemyTag>(target) ||
                         registry.any_of<KilledTag>(target)) {
                       return;
                     }
                     (void)ApplyStun(registry, target, bc.owner, 1.0f,
                                     "BladeBoomerangApexStun", bc.skill_id);
                   });
        // 5. 深渊边缘（233）黑洞消散时的爆裂特效
        for (int i = 0; i < 20; ++i) {
          float angle = NoMoreDay::utils::ThreadSafeRandom::GetFloat(0.0f, 360.0f) * DEG2RAD;
          float spd = NoMoreDay::utils::ThreadSafeRandom::GetFloat(150.0f, 350.0f);
          components::GPUParticle burstP;
          burstP.position = {pos.x, pos.y};
          burstP.velocity = {cosf(angle) * spd, sinf(angle) * spd};
          burstP.color = Color{195, 248, 245, 230};
          burstP.lifetime = 0.35f;
          burstP.maxLifetime = 0.35f;
          burstP.scale = NoMoreDay::utils::ThreadSafeRandom::GetFloat(3.0f, 6.0f);
          burstP.flags = 2; // Glow
          systems::GPUParticleSystem::Get().Emit(burstP);
        }
      }
      enterReturning(entity, bc, vel);
      break;
    }

    case BoomerangPhase::Returning: {
      // 非法 returnTarget 统一销毁，避免无限飞行
      if (bc.returnTarget != entt::null && !registry.valid(bc.returnTarget)) {
        queueDestroy(entity);
        break;
      }
      const entt::entity targetEnt =
          registry.valid(bc.returnTarget) ? bc.returnTarget : bc.owner;
      if (!registry.valid(targetEnt) ||
          !registry.all_of<Position>(targetEnt)) {
        queueDestroy(entity);
        break;
      }
      Position targetPos{};
      if (const auto *targetPosPtr = registry.try_get<Position>(targetEnt)) {
        targetPos = *targetPosPtr;
      }

      if (isBladeBoomerang) {
        MarkReturningKills(registry, entity, bc);
        // 850/851：牵引作用于折返路径（不再只在顶点生效）
        if (bc.pull_radius > 0.0f && bc.pull_strength > 0.0f) {
          ApplyReturnPull(registry, grid, bc, {pos.x, pos.y},
                          {targetPos.x, targetPos.y}, dt);
        }
      }

      Vector2 toTarget =
          Vector2Subtract({targetPos.x, targetPos.y}, {pos.x, pos.y});
      const float dist = Vector2Length(toTarget);
      if (dist < kReturnCatchThreshold) {
        // 接刃统一在交付系统结算
        if (bc.catch_by_owner && registry.valid(bc.owner)) {
          HandleCatch(registry, entity, bc);
        }
        queueDestroy(entity);
      } else {
        const float speed = (bc.returnSpeed > 0.1f) ? bc.returnSpeed : 600.0f;
        const Vector2 dir = Vector2Scale(toTarget, 1.0f / dist);
        vel.vx = dir.x * speed;
        vel.vy = dir.y * speed;
      }
      break;
    }
    }

    // 回调可能已销毁当前实体或移除了组件；仅当仍存在时写回局部状态。
    if (registry.valid(entity)) {
      if (auto *liveBc = registry.try_get<BoomerangComponent>(entity)) {
        *liveBc = bc;
      }
      if (auto *livePos = registry.try_get<Position>(entity)) {
        *livePos = pos;
      }
      if (auto *liveVel = registry.try_get<Velocity>(entity)) {
        *liveVel = vel;
      }
    }
  }

  for (size_t i = 0; i < destroyCount; ++i) {
    const entt::entity e = toDestroy[i];
    if (registry.valid(e)) {
      registry.destroy(e);
    }
  }
}

} // namespace NoMoreDay
