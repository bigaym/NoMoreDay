#include "game/foundation/data/TagRegistry.hpp"
#include "game/systems/combat/EffectSystem.hpp"
#include "engine/render/RenderParticleTypes.hpp"
#include "engine/render/GPUParticleSystem.hpp"
#include "game/foundation/components/TransformComponents.hpp"
#include "game/foundation/components/EntityLifecycleComponents.hpp"
#include "game/foundation/components/EffectComponent.hpp"
#include "game/foundation/components/Buff.hpp"
#include "game/foundation/components/skill/BladeMasteryComponents.hpp"
// PhantomTranceComponent (988)
#include "game/foundation/components/SkillStatusComponent.hpp"
#include "game/foundation/components/CombatStats.hpp"
// StatsDirty
#include "game/systems/combat/AilmentEngine.hpp"
#include "game/systems/combat/DamagePopupManager.hpp"
#include "game/systems/combat/MonsterAffixSystem.hpp"
#include "game/systems/skill/SkillStatusService.hpp"
#include "game/foundation/utils/EntityUtils.hpp"
#include "core/math/ThreadSafeRandom.hpp"
#include "raymath.h"
#include <vector>

using namespace NoMoreDay;

namespace NoMoreDay::systems {

void EffectSystem::update(entt::registry &registry, float dt) {
  // 1. 更新遗留的伤害飘字 (如果有)
  auto viewDamage = registry.view<DamagePopup, Position>();
  for (auto entity : viewDamage) {
    auto &popup = viewDamage.get<DamagePopup>(entity);
    popup.timer += dt;
    if (popup.timer >= popup.lifeTime) {
      registry.destroy(entity);
      continue;
    }
    auto &pos = registry.get<Position>(entity);
    pos.x += popup.velX * dt;
    pos.y += popup.velY * dt;
    popup.velY += 200.0f * dt;
    popup.velX *= (1.0f - 3.0f * dt);
  }

  // 2. 更新高性能飘字系统
  DamagePopupManager::Get().Update(dt);

  // 3. 更新攻击特效
  auto viewEffect = registry.view<AttackEffect>();
  for (auto entity : viewEffect) {
    auto &effect = viewEffect.get<AttackEffect>(entity);
    effect.timer += dt;
    if (effect.timer >= effect.lifeTime) {
      registry.destroy(entity);
    }
  }

  // 4. 延迟销毁组件处理
  std::vector<entt::entity> toDestroy;
  auto viewDelayed = registry.view<DelayedDestroyComponent>();
  for (auto entity : viewDelayed) {
    auto &delayed = viewDelayed.get<DelayedDestroyComponent>(entity);
    delayed.timer -= dt;
    if (delayed.timer <= 0.0f) {
      toDestroy.push_back(entity);
    }
  }
  for (auto entity : toDestroy) {
    if (registry.valid(entity)) {
      registry.destroy(entity);
    }
  }

  // 5. 统一异常系统 DoT tick
  // 必须先于 ActiveEffects 生命周期更新执行：异常在持续时间的最后一个 tick 边界
  // 到期，若先清理过期效果，会在 tick 之前移除效果而吞掉最后一跳
  // （如 3.0s / 0.5s 的点燃应为 6 跳，否则只剩 5 跳）。
  AilmentTickDriver::Tick(registry, dt);

  // 6. 更新所有 ActiveEffects 的生命周期 (CRITICAL FIX: Buff System Lifecycle)
  auto buffView = registry.view<ActiveEffectsComponent>();
  for (auto entity : buffView) {
      auto& activeEffects = buffView.get<ActiveEffectsComponent>(entity);
      const std::size_t before = activeEffects.effects.size();
      // 988 御剑化影：绝影形态内御剑步衰减减半。
      float swordStepDrainMult = 1.0f;
      if (const auto* trance = registry.try_get<PhantomTranceComponent>(entity)) {
          if (trance->remaining > 0.0f) {
              swordStepDrainMult = trance->params.sword_step_drain_mult;
          }
      }
      activeEffects.Update(dt, swordStepDrainMult);
      // 到期删除会改变生效集合，需标记 StatsDirty 触发属性重算。本函数是
      // ActiveEffects 生命周期的唯一 owner（StatsSystem::UpdateBuffs 不再衰减），
      // 因此由这里承担集合变化感知。
      if (activeEffects.effects.size() != before) {
          (void)registry.get_or_emplace<StatsDirty>(entity);
      }
  }

  // 更新“无法选中”状态的生命周期：到期移除并恢复 EnemyTag（永久状态不受影响）。
  EntityUtils::UpdateUntargetable(registry, dt);

  // 7. 统一驱动状态技能生命周期：倒计时、失效 caster 清理与到期派生施法。
  // 必须在 Root/Silence 同步到 PlayerStats 之前执行，使同帧属性反映 Tick 后的真实状态；
  // 这里是全项目唯一 Tick 调用入口，避免与直接调用点双重扣减。
  SkillStatusService::Tick(registry, dt);

  // 同步到 PlayerStats：Root/Silence 同时聚合 legacy Buff 与 SkillStatus 状态实例。
  auto playerView = registry.view<PlayerTag, PlayerStats>();
  for (auto entity : playerView) {
      bool hasRoot = false;
      bool hasSilence = false;
      if (const auto* activeEffects =
              registry.try_get<ActiveEffectsComponent>(entity)) {
          for (const auto& effect : activeEffects->effects) {
              if (effect.type == BuffType::Root) hasRoot = true;
              if (effect.type == BuffType::Silence) hasSilence = true;
          }
      }
      if (const auto* status =
              registry.try_get<SkillStatusComponent>(entity)) {
          if (HasActiveStatusFlag(*status, StatusFlags::Root)) hasRoot = true;
          if (HasActiveStatusFlag(*status, StatusFlags::Silence)) hasSilence = true;
      }
      auto& stats = playerView.get<PlayerStats>(entity);
      stats.isRooted = hasRoot;
      stats.isSilenced = hasSilence;
  }

  // 8. 更新通用视觉特效
  auto viewVisual = registry.view<VisualEffect, Position>();
  for (auto entity : viewVisual) {
    auto &effect = viewVisual.get<VisualEffect>(entity);
    auto &pos = viewVisual.get<Position>(entity);

    if (effect.timer == 0.0f) {
      for (int i = 0; i < 15; i++) {
        NoMoreDay::components::GPUParticle p;
        p.position = {pos.x, pos.y};
        float angle = NoMoreDay::utils::ThreadSafeRandom::GetFloat(0.0f, 360.0f) * DEG2RAD;
        float speed = NoMoreDay::utils::ThreadSafeRandom::GetFloat(50.0f, 200.0f);
        p.velocity = {cosf(angle) * speed, sinf(angle) * speed};
        p.color = effect.color;
        p.lifetime = NoMoreDay::utils::ThreadSafeRandom::GetFloat(0.5f, 1.5f);
        p.maxLifetime = p.lifetime;
        p.scale = NoMoreDay::utils::ThreadSafeRandom::GetFloat(2.0f, 6.0f);
        NoMoreDay::systems::GPUParticleSystem::Get().Emit(p);
      }
    }

    effect.timer += dt;
    if (effect.timer >= effect.lifeTime) {
      if (effect.type != VisualEffectType::AoeArray) {
        registry.destroy(entity);
      }
    }
  }
}

void EffectSystem::EmitDamagePopup(entt::registry &registry, Vector2 position,
                                   float amount, bool isCrit,
                                   NoMoreDay::Tag damageType) {
  Color col = WHITE;
  if (isCrit) {
    col = GOLD;
  } else {
    if (HasTag(damageType, Tag::Fire))
      col = ORANGE;
    else if (HasTag(damageType, Tag::Cold))
      col = SKYBLUE;
    else if (HasTag(damageType, Tag::Lightning))
      col = YELLOW;
    else if (HasTag(damageType, Tag::Poison))
      col = LIME;
    else if (HasTag(damageType, Tag::Shadow))
      col = PURPLE;
  }

  DamagePopupManager::Get().Emit(position, amount, isCrit, col);
}

void EffectSystem::EmitStatusPopup(entt::registry &registry, Vector2 position,
                                   NoMoreDay::render::StatusPopupKind kind,
                                   Color color) {
  DamagePopupManager::Get().Emit(position, 0.0f, false, color, kind);
}

} // namespace NoMoreDay::systems
