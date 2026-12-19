#include "game/application/services/SkillShopService.hpp"

#include "game/foundation/components/TransformComponents.hpp"
#include "game/foundation/components/InventoryComponent.hpp"
#include "game/foundation/components/SkillTrainerComponent.hpp"
#include "game/foundation/data/SkillScrollRegistry.hpp"
#include "game/foundation/data/SkillUnlockService.hpp"
#include "game/systems/item/ItemCurrencyHelper.hpp"

#include <cmath>

namespace NoMoreDay::application {

bool SkillShopService::IsPlayerInTrainerRange(entt::registry &registry,
                                             entt::entity player,
                                             entt::entity trainer) {
  if (!registry.valid(player) || !registry.valid(trainer)) {
    return false;
  }
  const auto *playerPos = registry.try_get<Position>(player);
  const auto *trainerPos = registry.try_get<Position>(trainer);
  if (playerPos == nullptr || trainerPos == nullptr) {
    return false;
  }
  const float dx = trainerPos->x - playerPos->x;
  const float dy = trainerPos->y - playerPos->y;
  return dx * dx + dy * dy <= kInteractRange * kInteractRange;
}

SkillShopPurchaseResult SkillShopService::PurchaseSkillScroll(
    entt::registry &registry, entt::entity trainer, entt::entity player,
    std::uint32_t scroll_id) {
  SkillShopPurchaseResult result;
  result.scroll_id = scroll_id;

  if (!registry.valid(player)) {
    result.result = SkillShopResult::NoTrainer;
    return result;
  }

  const auto *scroll =
      data::SkillScrollRegistry::Get().GetScrollById(scroll_id);
  if (scroll == nullptr) {
    result.result = SkillShopResult::InvalidScroll;
    return result;
  }
  result.skill_id = scroll->skill_id;

  // 只能通过真实存在的训练师购买，且玩家必须在交互范围内。
  if (!registry.valid(trainer) ||
      !registry.all_of<SkillTrainerComponent>(trainer)) {
    result.result = SkillShopResult::NoTrainer;
    return result;
  }
  if (!IsPlayerInTrainerRange(registry, player, trainer)) {
    result.result = SkillShopResult::TooFarAway;
    return result;
  }

  // 商店会话必须由该训练师打开（防止 UI 绕过交互直接下单）。
  const auto *session = registry.try_get<SkillShopSessionComponent>(player);
  if (session == nullptr || !session->open || session->trainer != trainer) {
    result.result = SkillShopResult::ShopClosed;
    return result;
  }

  auto *inventory = registry.try_get<InventoryComponent>(player);
  if (inventory == nullptr) {
    result.result = SkillShopResult::NoTrainer;
    return result;
  }

  if (SkillUnlockService::HasPersistentAuxSkill(registry, player,
                                                scroll->skill_id)) {
    result.result = SkillShopResult::AlreadyOwned;
    return result;
  }
  if (inventory->gold < scroll->price) {
    result.result = SkillShopResult::NotEnoughGold;
    return result;
  }

  AddInventoryGold(registry, player, -static_cast<std::int64_t>(scroll->price));
  if (!SkillUnlockService::GrantPersistentAuxSkill(registry, player,
                                                   scroll->skill_id)) {
    // 理论上已被 HasPersistentAuxSkill 拦截；回滚金币保证原子性。
    AddInventoryGold(registry, player, static_cast<std::int64_t>(scroll->price));
    result.result = SkillShopResult::AlreadyOwned;
    return result;
  }

  result.result = SkillShopResult::Success;
  result.spent_gold = scroll->price;
  return result;
}

} // namespace NoMoreDay::application
