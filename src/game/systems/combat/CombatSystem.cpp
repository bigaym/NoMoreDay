#include "game/foundation/components/TransformComponents.hpp"
#include "game/foundation/components/RenderCommonComponents.hpp"
#include "game/foundation/components/EntityLifecycleComponents.hpp"
#include "game/foundation/components/GameplayCommonComponents.hpp"
#include "game/foundation/data/TagRegistry.hpp"
#include "game/systems/combat/CombatSystem.hpp"
#include "core/logging/Logger.hpp"
#include "game/systems/physics/PhysicsUtils.hpp"
#include "game/foundation/data/BiomeTypes.hpp"
#include "game/foundation/data/SkillMechanicsRegistry.hpp" // 992 附魔刷新时长
#include "engine/render/CoordSystem.hpp"
#include "engine/render/GPUParticleSystem.hpp"
#include "engine/render/RenderSystem.hpp"
#include "game/foundation/components/AIComponent.hpp"
#include "game/foundation/components/Buff.hpp"
#include "game/foundation/components/Combat.hpp"
#include "game/foundation/components/EffectComponent.hpp"
#include "game/foundation/components/EnemyComponent.hpp"
#include "game/foundation/components/PlayerState.hpp"
#include "game/foundation/components/SceneContext.hpp"
#include "game/foundation/components/WorldState.hpp"
#include "game/foundation/components/CombatStats.hpp"
#include "game/foundation/components/skill/DamagePool.hpp"
#include "game/foundation/components/skill/BladeMasteryComponents.hpp"
#include "game/foundation/components/skill/SummonAndFieldComponents.hpp"
#include "game/foundation/components/SkillStatusComponent.hpp"
#include "game/foundation/components/TriggerRuleComponent.hpp"
#include "game/foundation/contracts/CombatConstants.hpp"
#include "game/contracts/impl/CombatEventDispatcher.hpp"
#include "game/systems/combat/DamagePipeline.hpp"
#include "game/contracts/impl/HealthEdgeEvents.hpp"
#include "game/systems/combat/AilmentEngine.hpp" // AilmentAdapter (992 击杀刷新附魔)
#include "game/systems/combat/EffectSystem.hpp"
#include "game/systems/combat/MonsterAffixSystem.hpp"
#include "game/systems/skill/SkillSystem.hpp"
#include "game/systems/skill/PersistentCooldownService.hpp"
#include "game/systems/combat/MovementStanceSystem.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>

// Bring CombatEvent types into scope
using NoMoreDay::CombatEvent;
using NoMoreDay::CombatEventDispatcher;
using NoMoreDay::CombatEventType;
namespace CombatEventFactory = NoMoreDay::CombatEventFactory;

namespace {

// 3054 法力护盾：30% 伤害转由法力承担，1 点法力抵消 2 点伤害。
constexpr float kManaShieldRedirectRatio = 0.3f;
constexpr float kManaShieldDamagePerMana = 2.0f;

NoMoreDay::DamagePool BuildLegacyAttackBasePool(
    const NoMoreDay::CombatStats *stats, float baseDamage) {
  NoMoreDay::DamagePool basePool;
  // 普攻属于 DirectSkillCast，武器点伤由 DamagePipeline 统一注入（均值）；
  // 此处仅在无武器时提供回退基础值，避免调用点与管线重复累加武器伤害。
  const bool hasWeapon = stats && stats->max_weapon_damage > 0.1f;
  if (!hasWeapon && baseDamage > 0.0f) {
    basePool.Add(NoMoreDay::Tag::Physical, baseDamage);
  }
  return basePool;
}

} // namespace

// Static member initialization
// (Assuming any static members are here or removed if not needed)

void CombatSystem::update(entt::registry &registry,
                          NoMoreDay::systems::SpatialHashGrid &grid,
                          const Camera2D &camera, float dt) {
  // LOG_TRACE("CombatSystem::update: 处理战斗逻辑");

  // 不再强制要求 WeaponComponent
  auto view = registry.view<PlayerTag, InputComponent, Position>();

  // 遍历所有玩家（通常只有一个）
  for (auto entity : view) {
    auto &input = view.get<InputComponent>(entity);
    const auto &pos = view.get<Position>(entity);

    // 获取组件指针
    auto *weapon = registry.try_get<WeaponComponent>(entity);
    auto *attackState = registry.try_get<NoMoreDay::AttackState>(entity);
    const auto *stats = registry.try_get<NoMoreDay::CombatStats>(entity);

    // 确定战斗参数
    using namespace NoMoreDay::Constants::Combat;
    float currentCooldownTimer = 0.0f;
    float maxCooldown = System::DEFAULT_ATTACK_COOLDOWN;
    float range = System::DEFAULT_ATTACK_RANGE;
    float knockback = 0.0f;
    float baseDamage = 0.0f;

    if (attackState) {
      // 新系统路径
      currentCooldownTimer = attackState->cooldownTimer;
      maxCooldown = attackState->baseAttackInterval;
      if (stats) {
        if (stats->attack_speed > 0.01f)
          maxCooldown /= stats->attack_speed;
        range = (stats->cast_range > 0.1f)
                    ? stats->cast_range
                    : System::DEFAULT_ATTACK_RANGE; // 默认范围
        knockback = stats->knockback;
      }
    } else if (weapon) {
      // 遗留系统路径
      currentCooldownTimer = weapon->cooldownTimer;
      maxCooldown = weapon->cooldown;
      if (stats && stats->attack_speed > 0.01f)
        maxCooldown /= stats->attack_speed;
      range = weapon->range;
      knockback = weapon->knockback;
      baseDamage = weapon->damage;
    } else {
      // 无法攻击
      continue;
    }

    // 更新冷却
    if (currentCooldownTimer > 0.0f)
      currentCooldownTimer -= dt;

    // 2. 处理攻击
    if (input.attack && currentCooldownTimer <= 0.0f) {
      // 重置冷却时间（使用计算出的有效冷却时间）
      LOG_TRACE("玩家 {} 发起攻击。有效冷却时间: {:.2f}s", (uint32_t)entity,
                maxCooldown);

      currentCooldownTimer = maxCooldown;

      // 计算瞄准方向（玩家 -> 鼠标）
      Vector2 mouseWorld = NoMoreDay::render::coord::ScenePixelToWorld(
        NoMoreDay::render::coord::Camera2DTransform::From(camera),
        GetMousePosition());
      float dx = mouseWorld.x - pos.x;
      float dy = mouseWorld.y - pos.y;
      float len = std::sqrt(dx * dx + dy * dy);

      // 归一化方向
      float dirX = (len > 0) ? dx / len : 1.0f;
      float dirY = (len > 0) ? dy / len : 0.0f;

      // --- 生成攻击特效 (挥剑轨迹) ---
      auto effectEntity = registry.create();
      registry.emplace<Position>(effectEntity, pos.x,
                                 pos.y); // 特效跟随玩家位置(或固定在挥剑处)
      float angleDeg = std::atan2(dirY, dirX) * (180.0f / PI);

      using namespace NoMoreDay::Constants::Combat;
      AttackEffect effect;
      effect.timer = 0.0f;
      effect.lifeTime = System::ATTACK_EFFECT_LIFETIME; // 持续0.2秒
      effect.rotation = angleDeg;
      effect.range = range;
      effect.arcAngle = System::DEFAULT_ATTACK_ARC;
      effect.color = GOLD; // 剑光颜色
      registry.emplace<AttackEffect>(effectEntity, effect);

      // 3. 查询网格中的目标
      // 以玩家为中心，攻击距离为半径进行查询
      bool hitAny = false;
      // 技能4 节点455：一次普攻挥击分配一个非 0 挥击标识，同一挥击命中的
      // 全部目标共享该标识，使「下一次攻击」加成在整次挥击内持续生效。
      static std::atomic<uint64_t> s_basic_attack_key{1};
      const uint64_t swing_key = s_basic_attack_key.fetch_add(1);
      grid.query(
          {pos.x, pos.y}, range,
          [&](entt::entity target, const Position &tPos) {
            if (target == entity)
              return; // 不要击中自己

            // Validate Target (must be valid)
            if (!registry.valid(target))
              return;

            float dx = tPos.x - pos.x;
            float dy = tPos.y - pos.y;
            float distSq = dx * dx + dy * dy;

            // 1. 距离检查
            if (distSq <= range * range) {
              // 2. 扇形角度检查 (120度)
              float angleToTarget = std::atan2(dy, dx);
              float aimAngle = std::atan2(dirY, dirX);
              float angleDiff = std::abs(angleToTarget - aimAngle);
              if (angleDiff > PI)
                angleDiff = 2.0f * PI - angleDiff;

              using namespace NoMoreDay::Constants::Combat;
              if (angleDiff <=
                  (System::DEFAULT_ATTACK_ARC * 0.5f) * (PI / 180.0f)) {
                // HIT CONFIRMED
                hitAny = true;

                // --- 命中判定 (Accuracy/Miss Check) ---
                // 如果命中率 < 1.0，则有几率未命中
                if (stats && stats->accuracy < 1.0f) {
                  float roll = (float)GetRandomValue(0, 1000) / 1000.0f;
                  if (roll > stats->accuracy) {
                    LOG_DEBUG("Attack missed target {}", (uint32_t)target);
                    return; // 未命中，跳过后续所有判定
                  }
                }

                LOG_DEBUG("Hit confirmed on target {}", (uint32_t)target);

                NoMoreDay::Tag hitTags =
                    NoMoreDay::Tag::Melee | NoMoreDay::Tag::Hit;
                constexpr uint32_t skillId = 0;

                float finalDamage = 0.0f;
                bool isCrit = false;
                bool wasDodged = false;
                bool wasBlocked = false;

                NoMoreDay::DamageRequest damageReq;
                damageReq.attacker = entity;
                damageReq.defender = target;
                damageReq.skill_id = skillId;
                damageReq.base_pool = BuildLegacyAttackBasePool(stats, baseDamage);
                damageReq.additional_tags = hitTags;
                damageReq.attack_key = swing_key;
                auto execution =
                    NoMoreDay::DamagePipeline::Execute(registry, damageReq, entity);
                finalDamage = execution.damage.total_damage;
                isCrit = execution.damage.is_crit;
                wasDodged = execution.damage.was_dodged;
                wasBlocked = execution.damage.was_blocked;
                if (wasDodged) {
                  if (registry.all_of<Position>(target)) {
                    NoMoreDay::systems::EffectSystem::EmitStatusPopup(
                        registry, {tPos.x, tPos.y},
                        NoMoreDay::render::StatusPopupKind::Dodge, WHITE);
                  }
                  return;
                }
                if (wasBlocked && registry.all_of<Position>(target)) {
                  NoMoreDay::systems::EffectSystem::EmitStatusPopup(
                      registry, {tPos.x, tPos.y},
                      NoMoreDay::render::StatusPopupKind::Block, SKYBLUE);
                }
                LOG_TRACE("Combat(Pipeline): BasePhys={:.1f}, FinalDmg={:.1f}, Target={}",
                          damageReq.base_pool.Get(NoMoreDay::Tag::Physical),
                          finalDamage, (uint32_t)target);

                // Apply Knockback after defense order confirms the hit was not
                // dodged.
                NoMoreDay::Utils::ApplyKnockback(registry, target,
                                                 {pos.x, pos.y}, knockback);

                // Apply Damage
                if (registry.all_of<HealthComponent>(target)) {
                  // 应用伤害逻辑（这会处理生命值减少和死亡并生成飘字）
                  bool targetDead = execution.target_killed;
                  LOG_DEBUG("对 {} 造成 {:.1f} 伤害 (暴击: {}, 死亡: {})",
                            (uint32_t)target, finalDamage, isCrit, targetDead);

                  // --- 荆棘伤害 (Thorns) ---
                  if (!targetDead &&
                      registry.all_of<NoMoreDay::CombatStats>(target)) {
                    const auto &tStats =
                        registry.get<NoMoreDay::CombatStats>(target);
                    if (tStats.thorns > 0.0f) {
                      NoMoreDay::DamagePool thornsPool;
                      thornsPool.Add(NoMoreDay::Tag::Physical, tStats.thorns);
                      NoMoreDay::DamageRequest thornsReq;
                      thornsReq.origin = NoMoreDay::DamageOrigin::ThornsReflect;
                      thornsReq.attacker = target;
                      thornsReq.defender = entity;
                      thornsReq.skill_id = 0;
                      thornsReq.base_pool = thornsPool;
                      thornsReq.skip_mitigation = true;
                      thornsReq.thorns_like_damage = true;
                      (void)NoMoreDay::DamagePipeline::Execute(registry, thornsReq,
                                                               target);
                      LOG_TRACE("Thorns: Entity {} took {:.1f} damage",
                                (uint32_t)entity, tStats.thorns);
                    }
                  }

                  // --- 生命偷取 & 击中回复 ---
                  if (stats && registry.all_of<HealthComponent>(entity)) {
                    float healAmount = 0.0f;
                    if (stats->life_steal > 0.0f)
                      healAmount += finalDamage * stats->life_steal;

                    if (healAmount > 0.0f) {
                      // 981 逆脉禁疗：窗口内禁止一切生命回复（含本路径的生命偷取）。
                      const auto *healTrance =
                          registry.try_get<NoMoreDay::PhantomTranceComponent>(entity);
                      if (healTrance == nullptr ||
                          !NoMoreDay::IsDeathSealActive(*healTrance)) {
                        auto &attackerHp = registry.get<HealthComponent>(entity);
                        attackerHp.current += healAmount;
                        if (attackerHp.current > attackerHp.max)
                          attackerHp.current = attackerHp.max;
                        // 吸血是真实治疗出口，统一在此结算满血边沿。
                        NoMoreDay::systems::EmitHealthEdgeEvents(
                            registry, entity, attackerHp.current,
                            attackerHp.max);
                        // 可选：在这里添加治疗飘字或特效
                      }
                    }
                  }
                } else { // 如果目标没有生命值组件
                  LOG_LIMITED_WARN(1.0f,
                                   "Target {} hit but has no HealthComponent",
                                   (uint32_t)target);
                  // For particles/props without health, maybe just destroy or
                  // knockback? For now, let's just knock them back hard.
                }
              }
            } // Close angleDiff
          });

      if (!hitAny) {
        LOG_TRACE("攻击未命中任何目标（查询半径: {:.1f}）", range);
      }
    }

    // 写回冷却时间
    if (attackState)
      attackState->cooldownTimer = currentCooldownTimer;
    if (weapon)
      weapon->cooldownTimer = currentCooldownTimer;
  }

  // --- Enemy Attack Logic ---
  auto enemyView =
      registry.view<EnemyTag, AIComponent, Position, NoMoreDay::AttackState,
                    NoMoreDay::CombatStats>();
  for (auto enemy : enemyView) {
    auto &ai = enemyView.get<AIComponent>(enemy);
    auto &ePos = enemyView.get<Position>(enemy);
    auto &eAttack = enemyView.get<NoMoreDay::AttackState>(enemy);
    const auto &eStats = enemyView.get<NoMoreDay::CombatStats>(enemy);

    // Update Cooldown
    if (eAttack.cooldownTimer > 0.0f) {
      eAttack.cooldownTimer -= dt;
    }

    // Only attack if in ATTACK state and cooldown is ready
    if (ai.aiType == AIType::ATTACK && eAttack.cooldownTimer <= 0.0f) {
      if (registry.valid(ai.target) && registry.all_of<Position>(ai.target)) {
        const auto &tPos = registry.get<Position>(ai.target);
        float dx = tPos.x - ePos.x;
        float dy = tPos.y - ePos.y;
        float distSq = dx * dx + dy * dy;

        // Precision range check
        if (distSq <= ai.attackRange * ai.attackRange) {
          // Start Attack
          float interval = eAttack.baseAttackInterval;
          if (eStats.attack_speed > 0.01f)
            interval /= eStats.attack_speed;
          eAttack.cooldownTimer = interval;

          // Calculate Damage
          float finalDamage = 0.0f;
          bool isCrit = false;
          bool wasDodged = false;
          bool wasBlocked = false;
          // 怪物普攻同样走 DirectSkillCast：武器点伤由管线注入，调用点不预置。
          NoMoreDay::DamageRequest damageReq;
          damageReq.attacker = enemy;
          damageReq.defender = ai.target;
          damageReq.skill_id = 0;
          damageReq.additional_tags = NoMoreDay::Tag::Melee | NoMoreDay::Tag::Hit;
          auto execution =
              NoMoreDay::DamagePipeline::Execute(registry, damageReq, enemy);
          finalDamage = execution.damage.total_damage;
          isCrit = execution.damage.is_crit;
          wasDodged = execution.damage.was_dodged;
          wasBlocked = execution.damage.was_blocked;

          if (wasDodged) {
            if (registry.all_of<Position>(ai.target)) {
              NoMoreDay::systems::EffectSystem::EmitStatusPopup(
                  registry, {tPos.x, tPos.y},
                  NoMoreDay::render::StatusPopupKind::Dodge, WHITE);
            }
            continue;
          }

          if (wasBlocked) {
            if (registry.all_of<Position>(ai.target)) {
              NoMoreDay::systems::EffectSystem::EmitStatusPopup(
                  registry, {tPos.x, tPos.y},
                  NoMoreDay::render::StatusPopupKind::Block, SKYBLUE);
            }
          }

          LOG_TRACE("Monster {} attacked {} for {:.1f} damage",
                    (uint32_t)enemy, (uint32_t)ai.target, finalDamage);
        }
      }
    }
  }
}

// 统一的敌人死亡处理链：正常伤害致死与处决致死 (绝命法场) 共用同一语义。
// 调用方需保证 target 生命值已置 0、且不含 PlayerTag（玩家死亡走 ApplyDamage 内的独立流程）。
void CombatSystem::KillEnemy(entt::registry &registry, entt::entity target,
                             entt::entity attacker, float overkill,
                             float rawDamage, uint32_t skill_id) {
  // --- 技能9 992 灵气反哺: 附魔窗口内以对应元素异常击杀刷新附魔 ---
  // 附魔窗口以 enchant_remaining>0 表示；击杀目标带 Cold 转质的冰冻/冰缓
  // 或 Lightning 转质的感电时，附魔窗口重置为配置时长。
  if (registry.valid(attacker)) {
    if (auto *pt = registry.try_get<NoMoreDay::PhantomTranceComponent>(attacker)) {
      if (pt->enchant_remaining > 0.0f && pt->params.enchant_refresh_on_kill) {
        bool matched = false;
        if (const auto *effects =
                registry.try_get<NoMoreDay::ActiveEffectsComponent>(target)) {
          for (const auto &effect : effects->effects) {
            if (effect.remaining <= 0.0f) continue;
            const auto ailment =
                NoMoreDay::systems::AilmentAdapter::TryMapLegacyBuff(effect);
            if (!ailment) continue;
            if (pt->enchant_tag == NoMoreDay::Tag::Cold &&
                (*ailment == NoMoreDay::AilmentType::Freeze ||
                 *ailment == NoMoreDay::AilmentType::Chill)) {
              matched = true;
              break;
            }
            if (pt->enchant_tag == NoMoreDay::Tag::Lightning &&
                *ailment == NoMoreDay::AilmentType::Shock) {
              matched = true;
              break;
            }
          }
        }
        if (matched) {
          pt->enchant_remaining = NoMoreDay::data::SkillMechanicsRegistry::Get().GetFloat(
              9, 0, "enchant_duration", 4.0f);
        }
      }
    }
  }

  registry.emplace_or_replace<KilledTag>(target, attacker);

  // --- Event System: OnKill ---
  CombatEvent kill_evt =
      CombatEventFactory::CreateOnKill(attacker, target, overkill, skill_id);
  CombatEventDispatcher::Dispatch(registry, kill_evt);

  // --- Monster Affix System: OnDeath ---
  NoMoreDay::MonsterAffixSystem::OnEnemyDeath(registry, target);

  // --- Event System: OnOverkill (if significant overkill damage) ---
  if (overkill > 1.0f) {
    CombatEvent overkill_evt = CombatEventFactory::CreateOnOverkill(
        attacker, target, overkill, rawDamage);
    CombatEventDispatcher::Dispatch(registry, overkill_evt);
  }

  // 处理击杀奖励 (Moved relevant parts to XPAwardingSystem)
  // Note: Actual item dropping is handled by DropSystem
  if (registry.valid(attacker) && registry.all_of<PlayerStats>(attacker)) {
    auto &playerStats = registry.get<PlayerStats>(attacker);
    playerStats.killCount++;
  }
}

bool CombatSystem::EvaluateLethalProtection(entt::registry &registry,
                                            entt::entity target,
                                            entt::entity attacker) {
  if (!registry.valid(target) || !registry.all_of<HealthComponent>(target)) {
    return false;
  }

  // --- 优先级 1：技能9 绝影绝剑 975/977/978 免死 (向死而生) ---
  // 绝影形态内首次致命伤害被挡下：生命保留 1 点，标记免死已消耗。
  // 未点出 977 向死而生时立即结束形态 (remaining=0，下一帧由行为结算)；
  // 点出后维持形态继续战斗。免死仅对玩家的绝影形态生效。
  if (registry.all_of<PlayerTag>(target)) {
    if (auto *pt = registry.try_get<NoMoreDay::PhantomTranceComponent>(target)) {
      if (pt->remaining > 0.0f && !pt->lethal_triggered) {
        pt->lethal_triggered = true;
        if (auto *hp = registry.try_get<HealthComponent>(target)) {
          hp->current = (std::min)(hp->max, 1.0f); // 血量保留 1 点
        }
        if (!pt->params.cheat_death_hold) {
          pt->remaining = 0.0f;
        }
        LOG_INFO("Phantom Trance cheat death prevented lethal damage for entity {}",
                 (uint32_t)target);
        return true;
      }
    }
  }

  // --- 优先级 2：Blade Formation 不灭剑魂 (Node 353) ---
  if (const auto *formation =
          registry.try_get<NoMoreDay::BladeFormationComponent>(target)) {
    if (formation->has_immortality && formation->immortality_ready &&
        formation->immortality_cooldown <= 0.0f) {
      // 先只统计数量，销毁与回调前不持有组件引用/指针。
      uint32_t swordCount = 0;
      {
        auto swordView = registry.view<NoMoreDay::SpiritSwordTag,
                                       NoMoreDay::SummonComponent>();
        for (auto sEnt : swordView) {
          if (swordView.get<NoMoreDay::SummonComponent>(sEnt).owner == target) {
            ++swordCount;
          }
        }
      }
      if (swordCount >= 3) {
        const float maxHp = [&]() {
          const auto *hp = registry.try_get<HealthComponent>(target);
          return hp != nullptr && hp->max > 0.0f ? hp->max : 1.0f;
        }();
        const float totalHeal =
            maxHp * 0.04f * static_cast<float>(swordCount);

        // 分批收集并销毁剑实体，避免持有组件引用跨越结构变更且不堆分配。
        constexpr uint32_t kSwordBatchSize = 64;
        std::array<entt::entity, kSwordBatchSize> swordBatch{};
        for (;;) {
          uint32_t batchCount = 0;
          auto swordView = registry.view<NoMoreDay::SpiritSwordTag,
                                         NoMoreDay::SummonComponent>();
          for (auto sEnt : swordView) {
            if (swordView.get<NoMoreDay::SummonComponent>(sEnt).owner == target) {
              if (batchCount < swordBatch.size()) {
                swordBatch[batchCount++] = sEnt;
              }
            }
          }
          if (batchCount == 0) {
            break;
          }
          for (uint32_t b = 0; b < batchCount; ++b) {
            if (registry.valid(swordBatch[b])) {
              registry.destroy(swordBatch[b]);
            }
          }
        }

        if (auto *hp = registry.try_get<HealthComponent>(target)) {
          hp->current = (std::min)(hp->max, totalHeal);
          // 剑阵不灭回复属于真实治疗点，统一结算满血/低血边沿。
          NoMoreDay::systems::EmitHealthEdgeEvents(registry, target,
                                                  hp->current, hp->max);
        }
        if (auto *updatedFormation =
                registry.try_get<NoMoreDay::BladeFormationComponent>(target)) {
          updatedFormation->immortality_ready = false;
          updatedFormation->immortality_cooldown = 90.0f;
          updatedFormation->current_swords = 0;
        }
        const float healedHp = [&]() {
          const auto *hp = registry.try_get<HealthComponent>(target);
          return hp != nullptr ? hp->current : 0.0f;
        }();
        LOG_INFO("Blade Formation Immortality (353) triggered for entity {}! "
                 "Consumed {} swords, restored {:.1f} HP (CD 90s)",
                 (uint32_t)target, swordCount, healedHp);

        // Visual Effect for Immortality.
        // Legacy text was never atlas-renderable (fell back to "?" glyph);
        // Immune is the nearest status kind and preserves the popup feedback.
        if (registry.all_of<Position>(target)) {
          Position tPos{};
          if (const auto *pos = registry.try_get<Position>(target)) {
            tPos = *pos;
          }
          NoMoreDay::systems::EffectSystem::EmitStatusPopup(
              registry, {tPos.x, tPos.y},
              NoMoreDay::render::StatusPopupKind::Immune, GOLD);
          auto &particleSys = NoMoreDay::systems::GPUParticleSystem::Get();
          auto splash = NoMoreDay::systems::InkEffectHelper::CreateInkSplash(
              {tPos.x, tPos.y}, 20, 15.0f, 200.0f);
          for (auto &p : splash) {
            p.color = GOLD;
            particleSys.Emit(p);
          }
          RenderSystem::AddScreenShake(0.3f);
        }
        return true;
      }
    }
  }

  // --- 优先级 3：InterceptLethal 触发规则 ---
  const auto *triggerComp = registry.try_get<NoMoreDay::TriggerRuleComponent>(target);
  if (triggerComp == nullptr) {
    return false;
  }
  for (uint8_t i = 0; i < triggerComp->rule_count; ++i) {
    // 先拷贝全部字段，后续写回与子技能施放不持有组件引用。
    const NoMoreDay::TriggerRule ruleSnapshot = triggerComp->rules[i];
    if (ruleSnapshot.action_kind != NoMoreDay::TriggerActionKind::InterceptLethal) {
      continue;
    }
    if (ruleSnapshot.current_cooldown > 0.0f) {
      continue;
    }
    // 防御性校验哨值：未归一化规则不得绕过隔离语义，跳过并继续扫描后续槽位。
    if (ruleSnapshot.listen_event != CombatEventType::Count) {
      continue;
    }

    // 持久化长冷却未结束时不得触发，也不得消耗规则/冷却或施放子技能。
    float existingRemaining = 0.0f;
    if (NoMoreDay::PersistentCooldownService::GetRemaining(
            registry, target, ruleSnapshot.source_kind, ruleSnapshot.source_id,
            ruleSnapshot.rule_id, existingRemaining) &&
        existingRemaining > 0.0f) {
      continue;
    }

    // 冷却：当前冷却与持久化条目取较大剩余，避免覆盖已存在的更长长冷却。
    float effectiveCooldown = (std::max)(0.0f, ruleSnapshot.internal_cooldown);
    if (NoMoreDay::PersistentCooldownService::GetRemaining(
            registry, target, ruleSnapshot.source_kind, ruleSnapshot.source_id,
            ruleSnapshot.rule_id, existingRemaining)) {
      effectiveCooldown = (std::max)(effectiveCooldown, existingRemaining);
    }
    if (auto *ruleComp = registry.try_get<NoMoreDay::TriggerRuleComponent>(target);
        ruleComp != nullptr && i < ruleComp->rule_count) {
      auto &rule = ruleComp->rules[i];
      if (rule.source_kind == ruleSnapshot.source_kind &&
          rule.source_id == ruleSnapshot.source_id &&
          rule.rule_id == ruleSnapshot.rule_id) {
        rule.current_cooldown = effectiveCooldown;
      }
    }
    if (effectiveCooldown > 0.0f) {
      NoMoreDay::PersistentCooldownService::SetCooldown(
          registry, target, ruleSnapshot.source_kind, ruleSnapshot.source_id,
          ruleSnapshot.rule_id, effectiveCooldown);
    }

    // 恢复生命：保底 1 点，按最大生命比例回血并钳制到最大生命。
    float maxHp = 1.0f;
    float restoredHp = 1.0f;
    if (auto *hp = registry.try_get<HealthComponent>(target)) {
      maxHp = hp->max > 0.0f ? hp->max : 1.0f;
      hp->current = (std::min)(
          maxHp, (std::max)(1.0f, maxHp * ruleSnapshot.restore_hp_pct));
      restoredHp = hp->current;
      // 触发规则救命回复同样是真实治疗点。
      NoMoreDay::systems::EmitHealthEdgeEvents(registry, target, hp->current,
                                              hp->max);
    }

    float barrierAfter = 0.0f;
    if (auto *stats = registry.try_get<NoMoreDay::CombatStats>(target)) {
      stats->health = stats->max_health > 0.0f
                          ? (std::min)(restoredHp, stats->max_health)
                          : restoredHp;
      if (ruleSnapshot.restore_mana_flat > 0.0f) {
        const float maxMana =
            stats->max_mana > 0.0f
                ? stats->max_mana
                : stats->mana + ruleSnapshot.restore_mana_flat;
        stats->mana = (std::min)(
            maxMana, (std::max)(0.0f, stats->mana + ruleSnapshot.restore_mana_flat));
      }
      if (ruleSnapshot.restore_barrier_flat > 0.0f) {
        const float nextBarrier =
            stats->barrier + ruleSnapshot.restore_barrier_flat;
        stats->barrier =
            stats->max_barrier > 0.0f
                ? (std::clamp)(nextBarrier, 0.0f, stats->max_barrier)
                : (std::max)(0.0f, nextBarrier);
        (void)registry.get_or_emplace<BarrierComponent>(target);
        if (auto *updatedStats = registry.try_get<NoMoreDay::CombatStats>(target)) {
          barrierAfter = updatedStats->barrier;
        }
      } else {
        barrierAfter = stats->barrier;
      }
    }
    (void)registry.get_or_emplace<NoMoreDay::StatsDirty>(target);

    LOG_INFO("InterceptLethal rule {} (source {}, {}) prevented lethal damage "
             "for entity {}: cooldown {:.1f}s, hp {:.1f}/{:.1f}, barrier {:.1f}",
             ruleSnapshot.rule_id,
             static_cast<uint32_t>(ruleSnapshot.source_kind),
             ruleSnapshot.source_id, static_cast<uint32_t>(target),
             effectiveCooldown, restoredHp, maxHp, barrierAfter);

    if (ruleSnapshot.cast_skill_id != 0) {
      const entt::entity castTarget = registry.valid(attacker) ? attacker : target;
      Vector2 targetPos = {0.0f, 0.0f};
      if (registry.valid(attacker) && registry.all_of<Position>(attacker)) {
        const auto pos = registry.get<Position>(attacker);
        targetPos = {pos.x, pos.y};
      } else if (registry.all_of<Position>(target)) {
        const auto pos = registry.get<Position>(target);
        targetPos = {pos.x, pos.y};
      }
      NoMoreDay::SkillSystem::TriggerCast(registry, target,
                                          ruleSnapshot.cast_skill_id,
                                          castTarget, targetPos, 1, 1.0f);
    }
    return true;
  }
  return false;
}

bool CombatSystem::ApplyDamage(entt::registry &registry, entt::entity target,
                               float amount, entt::entity attacker, bool isCrit,
                               bool showVFX,
                               DamageApplyResult *applyResult,
                               uint32_t skill_id) {
  auto commitApplyResult = [&](float healthApplied, float barrierAbsorbed,
                               bool wasPrevented) {
    if (!applyResult) {
      return;
    }
    applyResult->requested_damage = amount;
    applyResult->health_applied = healthApplied;
    applyResult->barrier_absorbed = barrierAbsorbed;
    applyResult->was_prevented = wasPrevented;
  };

  if (!registry.valid(target) || !registry.all_of<HealthComponent>(target)) {
    commitApplyResult(0.0f, 0.0f, true);
    return false;
  }

  // Interrupt movement stance on damage
  NoMoreDay::MovementStanceSystem::OnTakeDamage(registry, target);

  auto &hp = registry.get<HealthComponent>(target);

  // 如果已经打上了死亡标记，直接返回（防止重复结算和回血复活后的逻辑干扰）
  if (registry.all_of<KilledTag>(target)) {
    hp.current = 0.0f; // 强制锁定
    commitApplyResult(0.0f, 0.0f, true);
    return true;
  }

  const float healthBeforeDamage = hp.current;
  float remainingDamage = amount;
  float barrierDamage = 0.0f;

  // --- 3054 法力护盾: 受伤的 30% 转由法力承担 (1 法力 = 2 伤害) ---
  // 在护盾与生命之前结算；法力不足以覆盖时，未覆盖部分回落生命。
  if (remainingDamage > 0.0f) {
    if (const auto *statuses =
            registry.try_get<NoMoreDay::SkillStatusComponent>(target);
        statuses != nullptr &&
        NoMoreDay::HasActiveStatusFlag(*statuses,
                                       NoMoreDay::StatusFlags::ManaShield)) {
      if (auto *stats = registry.try_get<NoMoreDay::CombatStats>(target);
          stats != nullptr && stats->mana > 0.0f) {
        const float redirected = remainingDamage * kManaShieldRedirectRatio;
        const float affordable =
            (std::min)(redirected, stats->mana * kManaShieldDamagePerMana);
        if (affordable > 0.0f) {
          stats->mana = (std::max)(0.0f, stats->mana -
                                            affordable /
                                                kManaShieldDamagePerMana);
          remainingDamage -= affordable;
          LOG_TRACE("ManaShield absorbed {:.1f} damage, mana left: {:.1f}",
                    affordable, stats->mana);
        }
      }
    }
  }

  // --- Hybrid Barrier: Damage Absorption ---
  // Priority: Barrier absorbs damage before Health
  // Note: Chaos/True damage bypass is currently handled at DamagePipeline level
  if (auto *barrier = registry.try_get<BarrierComponent>(target)) {
    auto *stats = registry.try_get<NoMoreDay::CombatStats>(target);
    if (stats && stats->barrier > 0.0f) {
      // Update last_damage_time to reset ES regeneration delay
      barrier->last_damage_time = static_cast<float>(GetTime());

      // Calculate barrier absorption
      if (stats->barrier >= remainingDamage) {
        // Barrier absorbs all damage
        barrierDamage = remainingDamage;
        stats->barrier -= remainingDamage;
        remainingDamage = 0.0f;
      } else {
        // Barrier absorbs partial damage
        barrierDamage = stats->barrier;
        remainingDamage -= stats->barrier;
        stats->barrier = 0.0f;
      }

      LOG_TRACE("Barrier absorbed {:.1f} damage, remaining: {:.1f}, barrier "
                "left: {:.1f}",
                barrierDamage, remainingDamage, stats->barrier);
    }
  }

  // Apply remaining damage to health
  hp.current -= remainingDamage;
  const float healthDamageApplied =
      (healthBeforeDamage > 0.0f)
          ? (std::min)(healthBeforeDamage, (std::max)(0.0f, remainingDamage))
          : 0.0f;

  // 984 嗜血本能: 统计绝影形态期间累计造成的实际生命伤害
  if (healthDamageApplied > 0.0f && registry.valid(attacker)) {
    if (auto *attackerTrance =
            registry.try_get<NoMoreDay::PhantomTranceComponent>(attacker)) {
      if (attackerTrance->remaining > 0.0f) {
        attackerTrance->damage_dealt_accum += healthDamageApplied;
      }
    }
  }

  // --- Unified Damage Popup (Gated by showVFX for performance) ---
  if (showVFX && registry.all_of<Position>(target)) {
    const auto &tPos = registry.get<Position>(target);
    NoMoreDay::systems::EffectSystem::EmitDamagePopup(
        registry, {tPos.x, tPos.y}, amount, isCrit);

    // Screen Shake for heavy damage
    using namespace NoMoreDay::Constants::Combat;
    if (amount > System::SCREEN_SHAKE_THRESHOLD) {
      RenderSystem::AddScreenShake(0.15f);
    }
  }

  if (hp.current <= 0) {
    if (EvaluateLethalProtection(registry, target, attacker)) {
      // 致死保护内部会销毁灵剑、施放子技能等，可能触发组件池扩容或压缩，
      // 使调用前取得的 hp 引用悬垂。返回后必须重新校验实体并取回最新组件，
      // 只按最新真实值结算边沿，不再触碰旧引用。
      if (registry.valid(target) && registry.all_of<HealthComponent>(target)) {
        if (const auto *restoredHp =
                registry.try_get<HealthComponent>(target)) {
          NoMoreDay::systems::EmitHealthEdgeEvents(
              registry, target, restoredHp->current, restoredHp->max);
        }
      }
      commitApplyResult(healthDamageApplied, barrierDamage, true);
      return false; // Death prevented
    }

    // 保护未生效时同样以最新组件为准：若实体已在保护结算中失效，
    // 只提交本次结算结果，不进入死亡流程，也不使用旧引用。
    HealthComponent *hpLatest = nullptr;
    if (registry.valid(target) && registry.all_of<HealthComponent>(target)) {
      hpLatest = registry.try_get<HealthComponent>(target);
    }
    if (hpLatest == nullptr) {
      commitApplyResult(healthDamageApplied, barrierDamage, true);
      return false;
    }

    // Calculate overkill before zeroing HP
    float overkill = (hpLatest->current < 0.0f) ? -hpLatest->current : 0.0f;

    hpLatest->current = 0.0f; // 锁定生命值为0

    // --- OPTIMIZATION: Immediate Logical and Visual Removal ---
    // 立即移除战斗标签，使其无法被后续技能搜寻到
    if (registry.all_of<EnemyTag>(target))
      registry.remove<EnemyTag>(target);
    if (registry.all_of<AIComponent>(target))
      registry.remove<AIComponent>(target);
    if (registry.all_of<SpriteComponent>(target))
      registry.remove<SpriteComponent>(target);

    // Player death flow: recover resources and return to town instead of
    // entering the generic KilledTag GC pipeline.
    if (registry.all_of<PlayerTag>(target)) {
      hpLatest->current = hpLatest->max;

      if (auto *stats = registry.try_get<NoMoreDay::CombatStats>(target)) {
        stats->health = stats->max_health;
        stats->mana = stats->max_mana;
        stats->barrier = stats->max_barrier;
      }

      if (auto *playerStats = registry.try_get<PlayerStats>(target)) {
        playerStats->deathCount++;
      }

      // 仅记录待结算快照，由 GameplayState 在场景切换前统一写入排行榜并重置局内状态。
      if (const auto *nm =
              registry.ctx().find<NoMoreDay::NightmareRuntimeSnapshot>();
          nm && nm->isActive) {
        NoMoreDay::PendingDeathSettlement settlement;
        settlement.floorReached = nm->currentFloor;
        settlement.corruption = nm->corruption;
        settlement.peakDps = nm->peakDps;
        settlement.wasNightmare = true;
        if (auto *existing =
                registry.ctx().find<NoMoreDay::PendingDeathSettlement>()) {
          *existing = settlement;
        } else {
          registry.ctx().emplace<NoMoreDay::PendingDeathSettlement>(settlement);
        }
      }

      // 写入死亡回城请求，由应用层消费场景切换并清除旧返回点
      NoMoreDay::PendingSceneTransition request;
      request.targetBiome = NoMoreDay::BiomeID::Town;
      request.targetLevel = 1;
      request.targetEntranceId = EntranceId::Start;
      request.clearOrigin = true;
      registry.emplace_or_replace<NoMoreDay::PendingSceneTransition>(target, request);

      LOG_INFO("Player {} died and was returned to town with full HP/MP.",
               static_cast<uint32_t>(target));
      // 复活回满属于真实生命值变化，满血边沿在此结算。
      NoMoreDay::systems::EmitHealthEdgeEvents(registry, target,
                                              hpLatest->current,
                                              hpLatest->max);
      commitApplyResult(healthDamageApplied, barrierDamage, false);
      return true;
    }

    CombatSystem::KillEnemy(registry, target, attacker, overkill, amount, skill_id);

    commitApplyResult(healthDamageApplied, barrierDamage, false);
    return true;
  }

  // 伤害结算的唯一存活出口：在此触发低血边沿（迟滞状态保证不重复）。
  NoMoreDay::systems::EmitHealthEdgeEvents(registry, target, hp.current,
                                          hp.max);
  commitApplyResult(healthDamageApplied, barrierDamage, false);
  return false;
}
