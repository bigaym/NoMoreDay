#include "game/systems/skill/SkillSystem.hpp"
#include "game/systems/skill/SkillSystemInternal.hpp"
#include "game/foundation/components/EntityLifecycleComponents.hpp"
#include "game/foundation/components/EquipmentComponent.hpp"
#include "game/foundation/components/ItemComponent.hpp"
#include "game/foundation/components/skill/BladeMasteryComponents.hpp"
#include "game/foundation/components/skill/SummonAndFieldComponents.hpp"

namespace NoMoreDay {
using namespace SkillSystemDetail;

namespace SkillSystemDetail {

void CloseContinuousBladeFormation(entt::registry &registry,
                                   entt::entity owner) {
  std::vector<entt::entity> summons;
  auto view = registry.view<SpiritSwordTag, SummonComponent>();
  for (auto summonEntity : view) {
    if (view.get<SummonComponent>(summonEntity).owner == owner) {
      summons.push_back(summonEntity);
    }
  }
  for (auto summonEntity : summons) {
    if (registry.valid(summonEntity)) {
      registry.destroy(summonEntity);
    }
  }
  registry.remove<BladeFormationComponent>(owner);
}

bool HasSwordWeaponEquipped(entt::registry &registry, entt::entity entity) {
  const auto *equipment = registry.try_get<EquipmentComponent>(entity);
  if (equipment == nullptr) {
    return false;
  }
  const entt::entity mainHand =
      equipment->get(EquipmentSlot::MainHand);
  if (!registry.valid(mainHand)) {
    return false;
  }
  const auto *item = registry.try_get<ItemComponent>(mainHand);
  if (item == nullptr) {
    return false;
  }
  return item->weaponSubtype == WeaponSubtype::Sword ||
         item->weaponSubtype == WeaponSubtype::Greatsword;
}
} // namespace SkillSystemDetail
} // namespace NoMoreDay
