#include "game/systems/skill/SkillSystem.hpp"
#include "game/systems/skill/SkillSystemInternal.hpp"
#include "core/logging/Logger.hpp"
#include "game/foundation/data/SkillRegistry.hpp"
#include "game/foundation/components/TransformComponents.hpp"
#include "game/foundation/components/EntityLifecycleComponents.hpp"
#include "game/foundation/components/CombatStats.hpp"
#include "game/foundation/components/skill/ShadowComponents.hpp"
#include "game/foundation/components/skill/SkillProfileDefs.hpp"

namespace NoMoreDay {
using namespace SkillSystemDetail;

entt::entity SkillSystem::SpawnShadowClone(entt::registry &registry,
                                           entt::entity owner,
                                           const Vector2 &position,
                                           float damageScale,
                                           float lifetime) {
  if (!registry.valid(owner)) {
    return entt::null;
  }
  const auto *stats = registry.try_get<CombatStats>(owner);
  if (stats == nullptr) {
    return entt::null;
  }

  // 同一本体最多保留 1 个模仿分身：重复触发时销毁旧分身后重新召唤。
  std::array<entt::entity, 8> stale{};
  std::size_t stale_count = 0;
  auto mimic_view = registry.view<ShadowCloneMimic>();
  for (const auto ent : mimic_view) {
    if (mimic_view.get<ShadowCloneMimic>(ent).owner != owner) {
      continue;
    }
    if (stale_count < stale.size()) {
      stale[stale_count++] = ent;
    } else {
      registry.destroy(ent);
    }
  }
  for (std::size_t i = 0; i < stale_count; ++i) {
    registry.destroy(stale[i]);
  }

  // delay 置为 lifetime + 1，保证分身在绑定复刻技能前不会自行施放。
  const auto shadow = SpawnShadowEcho(
      registry, owner, 0, position, position, stats, damageScale,
      lifetime + 1.0f, lifetime, Color{40, 0, 60, 180}, {});
  if (shadow == entt::null) {
    return entt::null;
  }
  registry.emplace_or_replace<ShadowCloneMimic>(
      shadow, ShadowCloneMimic{.owner = owner, .awaiting_skill = true});
  // 优先复刻本体上一个有效技能；没有历史记录时保留等待下一次施放的回退语义。
  if (const auto *last = registry.try_get<LastCastSkillComponent>(owner)) {
    if (last->skill_id != 0) {
      (void)TryBindShadowCloneMimic(registry, owner, last->skill_id,
                                   last->target_pos);
    }
  }
  return shadow;
}

bool SkillSystem::TryBindShadowCloneMimic(entt::registry &registry,
                                          entt::entity owner, uint32_t skill_id,
                                          const Vector2 &targetPos) {
  if (!registry.valid(owner) || skill_id == 0) {
    return false;
  }
  auto view = registry.view<ShadowCloneMimic, ShadowComponent>();
  for (const auto ent : view) {
    auto &mimic = view.get<ShadowCloneMimic>(ent);
    if (mimic.owner != owner || !mimic.awaiting_skill) {
      continue;
    }
    auto &shadow = view.get<ShadowComponent>(ent);
    const auto *pos = registry.try_get<Position>(ent);
    const Vector2 cast_from =
        (pos != nullptr) ? Vector2{pos->x, pos->y} : shadow.snapshot.position;

    shadow.snapshot.skill_id = skill_id;
    shadow.snapshot.position = cast_from;
    shadow.snapshot.target_pos = targetPos;
    shadow.snapshot.active_nodes.reset();
    // 复刻本体的专精节点，保证分身的技能形态与本体一致。
    if (const auto *active = registry.try_get<ActiveSkillsComponent>(owner)) {
      if (const SpecializedSkill *specialized =
              FindSpecializedSkillContext(active, skill_id)) {
        for (const auto &[node_id, points] : specialized->allocated_points) {
          if (points <= 0) {
            continue;
          }
          const uint32_t bit_idx = node_id % 100;
          if (bit_idx < 128) {
            shadow.snapshot.active_nodes.set(bit_idx);
          }
        }
      }
    }
    shadow.delay = 0.0f;
    shadow.triggered = false;
    mimic.awaiting_skill = false;
    LOG_INFO("ShadowClone: bound skill {} from owner {}", skill_id,
             static_cast<uint32_t>(owner));
    return true;
  }
  return false;
}

bool SkillSystem::TriggerCast(entt::registry &registry, entt::entity caster,
                              uint32_t skill_id, entt::entity target_entity,
                              Vector2 target_pos, uint8_t depth,
                              float effectiveness) {
  // 统一深度门禁：父/当前执行层 trigger_depth >= 2 时阻断派生执行。
  if (depth >= kMaxTriggerDepth) {
    return false;
  }
  if (!registry.valid(caster)) {
    return false;
  }

  const auto *data = SkillRegistry::Get().GetSkill(skill_id);
  if (!data) {
    LOG_WARN("TriggerCast FAILED: Skill ID {} not found", skill_id);
    return false;
  }

  if (target_pos.x == 0.0f && target_pos.y == 0.0f) {
    if (registry.valid(target_entity) && registry.all_of<Position>(target_entity)) {
      const auto &pos = registry.get<Position>(target_entity);
      target_pos = {pos.x, pos.y};
    } else if (registry.all_of<Position>(caster)) {
      const auto &pos = registry.get<Position>(caster);
      target_pos = {pos.x, pos.y};
    }
  }

  auto exec_ent = registry.create();
  registry.emplace<LocalLevelTag>(exec_ent);
  auto &exec = registry.emplace<SkillExecution>(exec_ent);
  exec.skill_id = skill_id;
  exec.owner = caster;
  auto *active = registry.try_get<ActiveSkillsComponent>(caster);
  exec.slot_index = active ? FindSkillSlotById(*active, skill_id) : -1;
  exec.target_pos = target_pos;
  exec.cast_id = SkillSystem::NextCastId();
  exec.state = SkillState::Preparing;
  exec.timer = 0.0f;
  exec.trigger_depth = depth;
  exec.trigger_effectiveness = std::max(0.0f, effectiveness);
  exec.target_entity = target_entity;
  const EffectiveSkillProfile effective =
      GetEffectiveSkillProfile(registry, caster, skill_id);
  exec.cast_tags = effective.valid ? effective.effective_tags : data->tags;
  exec.cast_mana_cost = 0.0f;
  SkillSystem::RememberCastDepth(exec.cast_id, exec.trigger_depth,
                                 exec.trigger_effectiveness);

  if (active) {
    const SpecializedSkill *specialized =
        FindSpecializedSkillContext(active, skill_id);
    if (specialized) {
      for (const auto &[node_id, points] : specialized->allocated_points) {
        if (points <= 0) {
          continue;
        }
        // 与 PopulateActiveNodesFromSpecialized 一致：节点号对 100 取模得到位序号。
        const uint32_t bit_idx = node_id % 100;
        if (bit_idx < 128) {
          exec.active_nodes.set(bit_idx);
        }
      }
    }
  }

  LOG_INFO("TriggerCast dispatched: caster={} skill_id={} depth={} eff={:.2f}",
           static_cast<uint32_t>(caster), skill_id, depth, effectiveness);
  return true;
}

} // namespace NoMoreDay
