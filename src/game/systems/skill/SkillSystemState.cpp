#include "game/systems/skill/SkillSystem.hpp"
#include "game/systems/skill/SkillSystemInternal.hpp"
#include "core/logging/Logger.hpp"
#include "game/foundation/components/TransformComponents.hpp"
#include "game/foundation/components/CombatStats.hpp"
#include "game/foundation/data/SkillRegistry.hpp"
#include "game/foundation/components/skill/BladeMasteryComponents.hpp"
#include "game/foundation/components/skill/SummonAndFieldComponents.hpp"
#include "game/contracts/impl/CombatEventDispatcher.hpp"
#include "game/systems/skill/SkillBehaviorRegistry.hpp"
#include "game/systems/skill/SummonCombatBridge.hpp"
#include "game/systems/skill/DataDrivenSkillExecutor.hpp"
#include "game/foundation/SkillFrameworkConfig.hpp"

namespace NoMoreDay {
using namespace SkillSystemDetail;

void SkillSystem::UpdateStates(entt::registry &registry, float dt) {
  static thread_local std::vector<entt::entity> s_to_remove;
  static thread_local std::vector<entt::entity> s_entities;
  s_to_remove.clear();
  s_entities.clear();

  auto view = registry.view<SkillExecution>();
  s_entities.assign(view.begin(), view.end());

  for (const entt::entity entity : s_entities) {
    if (!registry.valid(entity) || !registry.all_of<SkillExecution>(entity)) {
      continue;
    }

    SkillState snap_state = SkillState::Ready;
    float snap_timer = 0.0f;
    {
      auto &exec = registry.get<SkillExecution>(entity);
      exec.timer -= dt;
      snap_state = exec.state;
      snap_timer = exec.timer;
    }

    if (snap_timer <= 0.0f) {
      switch (snap_state) {
      case SkillState::Preparing: {
        const uint8_t initial_depth =
            registry.get<SkillExecution>(entity).trigger_depth;
        // 统一深度门禁：当前执行层 trigger_depth >= 2 时阻断技能执行。
        if (initial_depth >= kMaxTriggerDepth) {
          LOG_WARN("UpdateStates: blocked skill execution at trigger depth {}",
                   initial_depth);
          auto &blocked = registry.get<SkillExecution>(entity);
          blocked.state = SkillState::Settle;
          blocked.timer = 0.05f;
          break;
        }

        for (auto &hook : s_pre_cast_hooks) {
          if (!registry.valid(entity) ||
              !registry.all_of<SkillExecution>(entity)) {
            break;
          }
          // 每次回调前重新定位组件，防止钩子增删执行体导致引用失效。
          hook(registry, entity, registry.get<SkillExecution>(entity));
        }
        if (!registry.valid(entity) ||
            !registry.all_of<SkillExecution>(entity)) {
          break;
        }

        uint32_t cast_skill_id = 0;
        entt::entity cast_owner = entt::null;
        uint64_t cast_event_id = 0;
        uint8_t cast_trigger_depth = 0;
        Tag cast_tags = Tag::None;
        float cast_mana_cost = 0.0f;
        entt::entity cast_target = entt::null;
        Vector2 cast_target_pos{0.0f, 0.0f};
        bool cast_empowered = false;
        bool is_data_driven = false;
        SkillExecutionContext vfxContext{};
        {
          auto &current_exec = registry.get<SkillExecution>(entity);
          current_exec.state = SkillState::Casting;
          current_exec.timer = 0.05f;

          vfxContext = BuildSkillVfxContext(registry, current_exec);
          cast_skill_id = current_exec.skill_id;
          cast_owner = current_exec.owner;
          cast_event_id = current_exec.cast_id;
          cast_trigger_depth = current_exec.trigger_depth;
          cast_tags = current_exec.cast_tags;
          cast_mana_cost = current_exec.cast_mana_cost;
          cast_target = current_exec.target_entity;
          cast_target_pos = current_exec.target_pos;
          cast_empowered = current_exec.is_empowered;
          if (const SkillData *skillData =
                  SkillRegistry::Get().GetSkill(cast_skill_id)) {
            is_data_driven =
                skillData->execution_mode == SkillExecutionMode::DataDriven &&
                SkillFrameworkConfig::IsCapabilitySystemEnabled();
          }
        }

        // DataDriven 的 CastImpact/VFX 由执行器统一携带 bake 后的 vfx_id_hash 发出，
        // 此处跳过以免与 Execute 双发。
        if (!is_data_driven) {
          EmitSkillVfxEvent(vfxContext, SkillVfxEventType::CastImpact,
                            cast_empowered ? 1.2f : 1.0f);
        }
        if (cast_skill_id == 3 || cast_skill_id == 4 ||
            cast_skill_id == 6 || cast_skill_id == 9) {
          EmitSkillVfxEvent(vfxContext, SkillVfxEventType::BuffEnter, 1.0f);
        }

        LOG_INFO("UpdateStates: Executing skill ID {} for entity {}",
                 cast_skill_id, (uint32_t)cast_owner);

        if (registry.valid(cast_owner)) {
          CombatEvent cast_evt = CombatEventFactory::CreateSkillCast(
              cast_owner, cast_skill_id, cast_tags, cast_mana_cost);
          cast_evt.castId = cast_event_id;
          cast_evt.trigger_depth = cast_trigger_depth;
          if (registry.valid(cast_target)) {
            cast_evt.target = cast_target;
          }
          CombatEventDispatcher::Dispatch(registry, cast_evt);
        }

        // 3050 影分身：本体真实施放（深度 0）时把技能绑定到存活的模仿分身体，
        // 并记录最近一次有效技能供后续生成的分身立即复刻。
        if (cast_trigger_depth == 0 && registry.valid(cast_owner)) {
          (void)SkillSystem::TryBindShadowCloneMimic(registry, cast_owner,
                                                     cast_skill_id,
                                                     cast_target_pos);
          constexpr Tag kExcludedMimicTags =
              Tag::Movement | Tag::Buff | Tag::Aura | Tag::Channeled;
          if ((cast_tags & kExcludedMimicTags) == Tag::None) {
            registry.emplace_or_replace<LastCastSkillComponent>(
                cast_owner,
                LastCastSkillComponent{.skill_id = cast_skill_id,
                                       .target_pos = cast_target_pos});
          }
        }

        if (!registry.valid(entity) ||
            !registry.all_of<SkillExecution>(entity)) {
          break;
        }

        // 使用本地副本调用行为/执行器，避免回调内新增/移除执行体使组件引用悬垂；
        // 回调完成后仅在实体仍持有执行组件时回收其可变字段。
        SkillExecution exec_copy = registry.get<SkillExecution>(entity);
        bool castHandled = false;
        if (auto castFunc = SkillBehaviorRegistry::GetCast(exec_copy.skill_id)) {
          castFunc(registry, exec_copy.owner, exec_copy);
          castHandled = true;
        } else if (is_data_driven) {
          castHandled = DataDrivenSkillExecutor::Execute(registry, exec_copy);
        }
        if (registry.valid(entity) &&
            registry.all_of<SkillExecution>(entity)) {
          registry.get<SkillExecution>(entity) = exec_copy;
        }
        if (!castHandled) {
          LOG_WARN("UpdateStates: No callback found for skill ID {} on entity {}",
                   exec_copy.skill_id, (uint32_t)entity);
        }

        if (!registry.valid(entity) ||
            !registry.all_of<SkillExecution>(entity)) {
          break;
        }

        // 执行后重新快照施法者信息，避免在遍历/回调期间持有组件引用。
        entt::entity echo_owner = entt::null;
        Vector2 echo_target_pos{0, 0};
        uint32_t echo_skill_id = 0;
        {
          const auto &echo_exec = registry.get<SkillExecution>(entity);
          echo_owner = echo_exec.owner;
          echo_target_pos = echo_exec.target_pos;
          echo_skill_id = echo_exec.skill_id;
        }

        if (echo_skill_id != 3 && registry.valid(echo_owner) &&
            !registry.any_of<ShadowComponent>(echo_owner)) {
          if (const auto *bf =
                  registry.try_get<BladeFormationComponent>(echo_owner)) {
            if (bf->has_spell_echo) {
              auto swordView =
                  registry.view<SpiritSwordTag, SummonComponent, Position>();
              for (auto sEnt : swordView) {
                if (swordView.get<SummonComponent>(sEnt).owner == echo_owner) {
                  const auto &sPos = swordView.get<Position>(sEnt);
                  const Vector2 sword_pos{sPos.x, sPos.y};
                  systems::SummonCombatBridge::CastSpiritSwordEcho(
                      registry, sEnt, echo_target_pos, sword_pos);
                }
              }
            }
          }
        }
        break;
      }

      case SkillState::Casting: {
        auto &exec = registry.get<SkillExecution>(entity);
        exec.state = SkillState::Settle;
        exec.timer = 0.1f;
        break;
      }

      case SkillState::Settle:
        if (auto *anim = registry.try_get<AnimationStateComponent>(entity)) {
          anim->state = EntityAnimState::Idle;
        }
        s_to_remove.push_back(entity);
        continue;

      default:
        s_to_remove.push_back(entity);
        continue;
      }
    }

    if (!registry.valid(entity) || !registry.all_of<SkillExecution>(entity)) {
      continue;
    }
    auto &anim_exec = registry.get<SkillExecution>(entity);
    const SkillState final_state = anim_exec.state;
    const float final_timer = anim_exec.timer;
    if (auto *anim = registry.try_get<AnimationStateComponent>(entity)) {
      switch (final_state) {
      case SkillState::Preparing:
        anim->state = EntityAnimState::SkillWindup;
        break;
      case SkillState::Casting:
        anim->state = EntityAnimState::SkillCasting;
        break;
      case SkillState::Settle:
        anim->state = EntityAnimState::SkillRecovery;
        break;
      default:
        break;
      }
      anim->state_timer = final_timer;
    }
  }

  if (!s_to_remove.empty()) {
    for (const auto ent : s_to_remove) {
      if (registry.valid(ent)) {
        if (const auto *ex = registry.try_get<SkillExecution>(ent)) {
          if (ex->owner != ent) {
            registry.destroy(ent);
            continue;
          }
        }
        registry.remove<SkillExecution>(ent);
      }
    }
  }
}

} // namespace NoMoreDay
