#include "game/systems/skill/SkillSystem.hpp"
#include "game/systems/skill/SkillSystemInternal.hpp"
#include "game/foundation/components/TransformComponents.hpp"
#include "game/foundation/components/EntityLifecycleComponents.hpp"
#include "game/foundation/components/CombatStats.hpp"
#include "game/foundation/components/skill/ShadowComponents.hpp"
#include "game/foundation/components/skill/SummonAndFieldComponents.hpp"
#include "game/contracts/impl/CombatEventDispatcher.hpp"

namespace NoMoreDay {
using namespace SkillSystemDetail;

entt::entity SkillSystem::SpawnShadowEcho(
    entt::registry &registry, entt::entity owner, uint32_t skill_id,
    const Vector2 &startPos, const Vector2 &targetPos, const CombatStats *stats,
    float damageScale, float delay, float lifetime, Color tint,
    const std::bitset<128> &activeNodes)
{
  auto shadow_ent = registry.create();
  registry.emplace<LocalLevelTag>(shadow_ent);
  registry.emplace<Position>(shadow_ent, startPos.x, startPos.y);
  registry.emplace<ShadowVisualComponent>(
      shadow_ent, ShadowVisualComponent{.color_tint = tint, .use_shader = true});
  registry.emplace<DelayedDestroyComponent>(shadow_ent,
                                            DelayedDestroyComponent{lifetime + 0.5f});

  SkillSnapshot snapshot;
  snapshot.skill_id = skill_id;
  snapshot.position = startPos;
  snapshot.target_pos = targetPos;
  snapshot.active_nodes = activeNodes;

  if (stats) {
    snapshot.stats = *stats;
    snapshot.stats.min_weapon_damage *= damageScale;
    snapshot.stats.max_weapon_damage *= damageScale;
    for (auto &val : snapshot.stats.flat_damage) {
      val *= damageScale;
    }
  }

  ShadowComponent shadow_comp;
  shadow_comp.snapshot = snapshot;
  shadow_comp.delay = delay;
  shadow_comp.lifetime = lifetime;
  shadow_comp.damage_scale = damageScale;
  registry.emplace<ShadowComponent>(shadow_ent, shadow_comp);

  auto &summon = registry.emplace<SummonComponent>(shadow_ent);
  summon.owner = owner;
  summon.skill_id = skill_id;
  summon.archetype_id = SummonArchetype::ShadowEcho;
  summon.lifetime = lifetime;
  summon.max_lifetime = lifetime;

  // 影子实体组件就绪后发 OnSummon，供召唤流派监听。
  CombatEvent summonEvent =
      CombatEventFactory::CreateOnSummon(owner, shadow_ent, skill_id);
  CombatEventDispatcher::Dispatch(registry, summonEvent);

  return shadow_ent;
}

} // namespace NoMoreDay
