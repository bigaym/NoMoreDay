#include "game/systems/skill/SkillSystem.hpp"
#include "game/systems/skill/SkillSystemInternal.hpp"
#include "core/logging/Logger.hpp"
#include "game/foundation/components/Buff.hpp"
#include "game/foundation/components/CombatStats.hpp"
#include "game/foundation/components/DeliveryArchetypes.hpp"
#include "game/foundation/components/EffectComponent.hpp"
#include "game/foundation/components/EntityLifecycleComponents.hpp"
#include "game/foundation/components/TransformComponents.hpp"
#include "game/foundation/components/skill/BladeWardComponent.hpp"
#include "game/foundation/components/skill/BladeWardRuntime.hpp"
#include "game/foundation/components/skill/PhantomTranceComponents.hpp"
#include "game/foundation/components/skill/SwordArrayComponents.hpp"
#include "game/systems/physics/SpatialGrid.hpp"
#include "game/systems/skill/AreaFieldDeliverySystem.hpp"
#include "game/systems/skill/BeamChannelDeliverySystem.hpp"
#include "game/systems/skill/BoomerangDeliverySystem.hpp"
#include "game/systems/skill/ChainBranchDeliverySystem.hpp"
#include "game/systems/skill/MobilityDeliverySystem.hpp"
#include "game/systems/skill/OrbitingSentinelDeliverySystem.hpp"
#include "game/systems/skill/PersistentFieldSystem.hpp"
#include "game/systems/skill/SkillBehaviorRegistry.hpp"

namespace NoMoreDay {
using namespace SkillSystemDetail;

namespace SkillSystemDetail {

void UpdateDeliveryBehaviorSystems(entt::registry &registry,
                                   systems::SpatialHashGrid &grid, float dt) {
  // Update Sword Array Owner Buff Cooldown (ID 6 multi-array deduplication)
  for (auto ownerEnt : registry.view<SwordArrayOwnerBuffState>()) {
    auto &st = registry.get<SwordArrayOwnerBuffState>(ownerEnt);
    if (st.tick_cooldown > 0.0f) {
      st.tick_cooldown = std::max(0.0f, st.tick_cooldown - dt);
    }
  }

  // Update Sword Array (ID 6)
  auto array_view = registry.view<SwordArrayComponent, Position>();
  for (auto entity : array_view) {
    auto &array = array_view.get<SwordArrayComponent>(entity);
    SkillBehaviorRegistry::UpdateSwordArray(registry, entity, array, dt, grid);
  }

  // 持久场（技能 11/12）统一由 PersistentFieldSystem 调度更新。
  skills::PersistentFieldSystem::Update(registry, grid, dt);

  // Update Flowing Thrust Ember Trails (170 劫火余烬带 / 171 业火焚途站位加成)
  SkillBehaviorRegistry::UpdateFlowingThrustEmbers(registry, grid, dt);
  // Update Flowing Thrust Phantom Shield (135 虚实相生: 离开残影区触发临时护盾)
  SkillBehaviorRegistry::UpdateFlowingThrustPhantomShield(registry, dt);

  // 技能7 已由 BeamChannelDeliverySystem 的 Part1 现代管线独占更新，
  // 旧 MindBladeComponent / MindBladeAI 派发块随 WS3 一并移除。

  // Update Area Fields
  AreaFieldDeliverySystem::Update(registry, grid, dt);

  // Update Channeling (ID 5 & 7)
  BeamChannelDeliverySystem::Update(registry, grid, dt);

  // Update Universal Delivery Systems (Phase 2)
  MobilityDeliverySystem::Update(registry, dt);
  BoomerangDeliverySystem::Update(registry, grid, dt);
  OrbitingSentinelDeliverySystem::Update(registry, grid, dt);
  ChainBranchDeliverySystem::Update(registry, grid, dt);

  // Update Blade Ward
  auto ward_view = registry.view<BladeWardComponent>();
  for (auto entity : ward_view) {
    auto &ward = ward_view.get<BladeWardComponent>(entity);

    const auto *effects = registry.try_get<ActiveEffectsComponent>(entity);
    const BuffEffect *wardBuff =
        effects != nullptr ? effects->Get(BuffId::BladeWard) : nullptr;

    if (wardBuff != nullptr) {
      ward.duration = std::max(0.01f, wardBuff->duration);
      ward.remaining = wardBuff->remaining;
    } else {
      // Fallback path for missing buff entry: decay locally and exit.
      ward.remaining -= dt;
    }

    // 推进专精节点动态效果（410 厚积薄发 / 413 破釜沉舟 / 415 坚韧回生 /
    // 433 鲜血壁垒 / 434 无瑕之御 / 472 雷霆法环）。
    skills::UpdateBladeWardRuntime(registry, grid, entity, ward, dt);

    if (ward.remaining <= 0.0f) {
      SkillExecutionContext wardExitContext = BuildSkillVfxContextFromEvent(
          registry, entity, 4u, 0u, ResolveEntityWorldPosition(registry, entity));
      EmitSkillVfxEvent(wardExitContext, SkillVfxEventType::BuffExit, 0.9f);

      // 解 B2: 彻底清除 OrbitingSentinelComponent 驻留
      if (registry.all_of<OrbitingSentinelComponent>(entity)) {
        const auto &sent = registry.get<OrbitingSentinelComponent>(entity);
        if (sent.skill_id == 4u) {
          registry.remove<OrbitingSentinelComponent>(entity);
        }
      }
      registry.remove<BladeWardComponent>(entity);
      continue;
    }

    // Keep the buff refreshed if we want it to stay for the duration
    // Actually, the buff has its own duration in ActiveEffectsComponent.
    // We just need to sync them or let them be independent.
  }

  // Update Phantom Trance（绝影形态与附魔窗口）
  std::vector<entt::entity> pf_to_remove;
  auto pf_view = registry.view<PhantomTranceComponent>();
  pf_view.each([&](entt::entity entity, PhantomTranceComponent &pt) {
    if (SkillBehaviorRegistry::UpdatePhantomTrance(registry, entity, pt, dt)) {
      pf_to_remove.push_back(entity);
    }
  });

  for (auto e : pf_to_remove) {
    SkillExecutionContext phantomExitContext = BuildSkillVfxContextFromEvent(
        registry, e, 9u, 0u, ResolveEntityWorldPosition(registry, e));
    EmitSkillVfxEvent(phantomExitContext, SkillVfxEventType::BuffExit, 1.0f);
    // 附魔尾附 GainExtra 由行为精确清理，此处不再全局清除。
    registry.remove<PhantomTranceComponent>(e);
  }
}

} // namespace SkillSystemDetail
} // namespace NoMoreDay
