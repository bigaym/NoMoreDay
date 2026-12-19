#include "game/systems/skill/SkillSystem.hpp"
#include "game/systems/skill/SkillSystemInternal.hpp"
#include "game/foundation/components/CombatStats.hpp"
#include "game/foundation/components/EntityLifecycleComponents.hpp"
#include "game/foundation/components/TransformComponents.hpp"
#include "game/foundation/components/skill/ShadowComponents.hpp"
#include "game/foundation/components/skill/SkillProfileDefs.hpp"
#include "game/foundation/components/skill/SummonAndFieldComponents.hpp"

namespace NoMoreDay {
namespace SkillSystemDetail {

// 在当前实体之外创建或复用可用于执行影分身施法的主体实体。
entt::entity SpawnShadowAvatar(entt::registry &registry, entt::entity owner,
                               Vector2 position) {
  if (registry.any_of<ShadowComponent>(owner) ||
      registry.any_of<ShadowLifetime>(owner)) {
    return owner;
  }

  const entt::entity shadow = registry.create();
  registry.emplace<LocalLevelTag>(shadow);
  registry.emplace<Position>(shadow, position.x, position.y);
  registry.emplace<Velocity>(shadow, 0.0f, 0.0f);
  registry.emplace<AnimationStateComponent>(shadow);
  registry.emplace<ShadowLifetime>(shadow, 1.0f);
  if (registry.any_of<SpiritSwordTag>(owner)) {
    registry.emplace<SpiritSwordTag>(shadow);
  }
  if (const auto *summon = registry.try_get<SummonComponent>(owner)) {
    SummonAttributionContext context;
    context.owner = summon->owner;
    context.summon = owner;
    context.source_skill_id = summon->skill_id;
    registry.emplace_or_replace<SummonAttributionContext>(shadow, context);
  } else if (const auto *context =
                 registry.try_get<SummonAttributionContext>(owner)) {
    registry.emplace_or_replace<SummonAttributionContext>(shadow, *context);
  }
  return shadow;
}

// 将施法者快照、战斗属性与影分身外观同步到新创建的执行实体。
void PopulateShadowExecutionState(entt::registry &registry, entt::entity owner,
                                  entt::entity shadow, uint32_t skill_id,
                                  float override_damage_scale,
                                  SkillExecution &exec) {
  if (auto *sc = registry.try_get<ShadowComponent>(owner)) {
    exec.has_snapshot = true;
    exec.snapshot = sc->snapshot;
    exec.is_empowered = sc->snapshot.is_empowered;
    exec.active_nodes = sc->snapshot.active_nodes;
  } else if (auto *stats = registry.try_get<CombatStats>(owner)) {
    exec.has_snapshot = true;
    exec.snapshot.stats = *stats;
    exec.snapshot.skill_id = skill_id;
  }

  if (!registry.all_of<ShadowComponent>(shadow)) {
    auto &sc = registry.get_or_emplace<ShadowComponent>(shadow);
    if (override_damage_scale >= 0.0f) {
      sc.damage_scale = override_damage_scale;
    } else {
      sc.damage_scale = registry.any_of<SpiritSwordTag>(owner) ? 1.0f : 0.3f;
    }
    if (!registry.all_of<ShadowVisualComponent>(shadow)) {
      auto &visual = registry.emplace<ShadowVisualComponent>(shadow);
      visual.color_tint = {40, 0, 60, 180};
    }
  }

  registry.emplace_or_replace<CombatStats>(shadow, exec.snapshot.stats);

  if (auto *mods = registry.try_get<SkillModifierComponent>(owner)) {
    registry.emplace_or_replace<SkillModifierComponent>(shadow, *mods);
  } else if (shadow != owner && registry.all_of<SkillModifierComponent>(shadow)) {
    registry.remove<SkillModifierComponent>(shadow);
  }
}

} // namespace SkillSystemDetail
} // namespace NoMoreDay
