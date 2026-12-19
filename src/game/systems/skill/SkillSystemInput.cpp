#include "game/systems/skill/SkillSystem.hpp"
#include "game/systems/skill/SkillSystemInternal.hpp"
#include "core/logging/Logger.hpp"
#include "game/foundation/components/SkillStatusComponent.hpp"
#include "game/foundation/components/DeliveryArchetypes.hpp"
#include "game/foundation/components/skill/SkillProfileDefs.hpp"
#include "game/foundation/components/skill/BladeMasteryComponents.hpp"
#include "game/foundation/data/StatusSkillRegistry.hpp"

namespace NoMoreDay {
using namespace SkillSystemDetail;

void SkillSystem::HandleSkillInput(entt::registry &registry,
                                   entt::entity entity, int slot_index,
                                   Vector2 target_pos) {
  auto *active = registry.try_get<ActiveSkillsComponent>(entity);
  if (!active || slot_index < 0 || slot_index >= (int)active->slots.size())
    return;

  auto &slot = active->slots[slot_index];
  if (slot.id == 0)
    return;

  // 1114 万剑归宗：灵剑决持续形态再次按下即主动关闭。
  if (slot.id == kBladeFormationSkillId) {
    const auto *formation = registry.try_get<BladeFormationComponent>(entity);
    if (formation != nullptr && formation->continuous &&
        !registry.any_of<SkillExecution>(entity)) {
      CloseContinuousBladeFormation(registry, entity);
      return;
    }
  }

  // 1. Maintain Channeling
  if (auto *beam = registry.try_get<BeamChannelComponent>(entity)) {
    if (beam->skill_id == slot.id) {
      // channel_timer 是技能7 专用的输入保活窗口：按住时刷新、松手归零即结束。
      // 技能5（InfiniteBlades）不读取该字段，收尾只由 max_channel_time 决定，
      // 因此仅对技能7 写入，避免技能5 产生无消费点的死写。
      constexpr uint32_t kMindBladeSkillId = 7u;
      if (beam->skill_id == kMindBladeSkillId) {
        beam->channel_timer = 0.25f;
      }
      // 使光束目标跟随输入
      beam->target_pos = target_pos;
      return;
    }
    // 引导其他技能时忽略该输入（或可在此打断）
    return;
  }

  // 2. Start New Cast
  TryCast(registry, entity, slot_index, target_pos);
}

} // namespace NoMoreDay
