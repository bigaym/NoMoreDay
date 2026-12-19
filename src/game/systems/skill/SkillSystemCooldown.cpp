#include "game/systems/skill/SkillSystem.hpp"
#include "game/systems/skill/SkillSystemInternal.hpp"
#include "core/logging/Logger.hpp"
#include "core/utils/FrameRateUtils.hpp"
#include "engine/render/RenderParticleTypes.hpp"
#include "engine/render/GPUParticleSystem.hpp"
#include "game/foundation/components/TransformComponents.hpp"
#include "game/foundation/components/CombatStats.hpp"
#include "game/foundation/components/StatModifiers.hpp"
#include "game/foundation/components/DeliveryArchetypes.hpp"
#include "game/foundation/data/TagRegistry.hpp"
#include "game/foundation/data/SkillRegistry.hpp"
#include "game/foundation/components/skill/BladeMasteryComponents.hpp"
#include "game/foundation/components/skill/SkillProfileDefs.hpp"
#include "game/contracts/impl/StatsSystem.hpp"
#include "game/systems/skill/ProcEngine.hpp"
#include "game/systems/skill/BladeResourceService.hpp"


namespace NoMoreDay {
using namespace SkillSystemDetail;

void SkillSystem::UpdateSwordIntent(entt::registry &registry, float dt) {
  systems::BladeResourceService::Update(registry, dt);

  auto view = registry.view<SwordIntentComponent>(entt::exclude<BladeResourceComponent>);
  for (auto entity : view) {
    auto &intent = view.get<SwordIntentComponent>(entity);

    // 1. Passive Gain - REMOVED per design change
    // Previously gained 1 stack/sec. Now only skill hits gain stacks.
    intent.passive_timer = 0.0f;

    // 2. Decay Logic
    if (intent.stacks > 0) {
      intent.time_since_last_gain += dt;

      if (intent.time_since_last_gain >= intent.grace_period) {
        // New Design: Clear ALL stacks after grace period (default 5s)
        intent.stacks = 0;
        intent.time_since_last_gain = 0.0f;
        (void)registry.get_or_emplace<StatsDirty>(entity); // NEW: Notify stats system
        LOG_INFO("Entity {} Sword Intent cleared (Inactive for {:.1f}s)",
                 (uint32_t)entity, intent.grace_period);
      }

      // Visuals
      if (IsWindowReady() && registry.all_of<Position>(entity)) {
        const auto &pos = registry.get<Position>(entity);
        if (utils::FrameRateUtils::ShouldTrigger(
                static_cast<float>(intent.stacks * 3), dt)) {
          components::GPUParticle p;
          p.position = {pos.x + GetRandomValue(-15, 15),
                        pos.y + GetRandomValue(-30, 0)};
          p.velocity = {0, -30.0f};
          p.acceleration = {0, 0};
          p.color = ColorAlpha(WHITE, 0.4f);
          p.lifetime = 0.5f;
          p.maxLifetime = 0.5f;
          p.scale = 1.0f + (intent.stacks * 0.1f);
          p.flags = 2; // Spark
          systems::GPUParticleSystem::Get().Emit(p);
        }
      }
    } else {
      intent.time_since_last_gain = 0.0f;
    }

    // Clean up old hit tracking entries to prevent memory leak
    for (auto it = intent.hit_tracking.begin();
         it != intent.hit_tracking.end();) {
      if (it->second.last_gain_time < (float)GetTime() - 10.0f) {
        it = intent.hit_tracking.erase(it);
      } else {
        ++it;
      }
    }
  }
}

void SkillSystem::UpdateCooldowns(entt::registry &registry, float dt) {
  ProcEngine::UpdateCooldowns(registry, dt);
  auto view = registry.view<ActiveSkillsComponent>();
  for (auto entity : view) {
    auto &active = view.get<ActiveSkillsComponent>(entity);
    if (auto *runtime = registry.try_get<SkillContractRuntimeComponent>(entity)) {
      TickTriggerCooldowns(*runtime, dt);
    }
    for (auto &slot : active.slots) {
      if (slot.id == 0)
        continue;

      const auto *data = SkillRegistry::Get().GetSkill(slot.id);
      if (!data)
        continue;

      const EffectiveSkillProfile effective =
          GetEffectiveSkillProfile(registry, entity, slot.id);
      const int maxCharges = (effective.valid && effective.effective_charges > 0)
                                 ? effective.effective_charges
                                 : data->max_charges;
      const Tag effective_tags =
          effective.valid ? effective.effective_tags : data->tags;

      if (maxCharges > 0 && slot.current_charges < maxCharges) {
        // Paused Cooldown Logic: If channeling THIS skill, do not reduce
        // cooldown. This ensures the cooldown effectively starts AFTER
        // channeling (or duration is added).
        bool isChannelingThis = false;
        if (auto *chan = registry.try_get<BeamChannelComponent>(entity)) {
          if (chan->skill_id == slot.id) {
            isChannelingThis = true;
          }
        }

        if (!isChannelingThis) {
          slot.cooldown -= dt;
          if (slot.cooldown <= 0.0f) {
            slot.current_charges++;
            if (slot.current_charges < maxCharges) {
              auto *stats = registry.try_get<CombatStats>(entity);
              float recovery = stats ? stats->cooldown_recovery_speed : 1.0f;
              float cdr = StatsSystem::GetStatWithTags(
                              registry, entity, StatType::CooldownReduction,
                              effective_tags, slot.id) /
                          100.0f;
              float raw_cooldown = effective.valid ? effective.effective_cooldown
                                                   : data->cooldown;
              slot.cooldown =
                  (raw_cooldown / recovery) * (1.0f - std::min(0.75f, cdr));
            } else {
              slot.cooldown = 0.0f;
            }
          }
        }
      } else if (maxCharges <= 0 && slot.cooldown > 0.0f) {
        slot.cooldown = std::max(0.0f, slot.cooldown - dt);
      }
    }
  }
}

} // namespace NoMoreDay
