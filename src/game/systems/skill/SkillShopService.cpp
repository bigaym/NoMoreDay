#include "game/systems/skill/SkillShopService.hpp"

#include "game/foundation/components/Common.hpp"
#include "game/foundation/components/InventoryComponent.hpp"
#include "game/foundation/components/SkillTrainerComponent.hpp"
#include "game/foundation/data/SkillScrollRegistry.hpp"
#include "game/foundation/data/SkillUnlockService.hpp"
#include "game/systems/item/storage/ItemStorageService.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace NoMoreDay::systems {

namespace {

const NoMoreDay::data::SkillScrollData *
FindScrollForSkill(std::uint32_t skill_id) {
  if (!IsAuxActiveSkillId(skill_id)) {
    return nullptr;
  }
  return NoMoreDay::data::SkillScrollRegistry::Get().GetScrollBySkillId(
      skill_id);
}

} // namespace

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

void SkillShopService::AddGold(entt::registry &registry, entt::entity player,
                               std::int64_t delta) {
  auto *inventory = registry.try_get<InventoryComponent>(player);
  if (inventory == nullptr) {
    return;
  }
  const std::int64_t current = static_cast<std::int64_t>(inventory->gold);
  const std::int64_t next =
      std::clamp<std::int64_t>(current + delta, 0,
                               std::numeric_limits<int>::max());
  inventory->gold = static_cast<int>(next);

  // 物品存储里的金币是读档权威来源之一，购买后必须同步，避免读档回滚。
  auto *storage = registry.ctx().find<ItemStorageService *>();
  if (storage != nullptr && *storage != nullptr) {
    (*storage)->setGold(inventory->gold);
  }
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
      NoMoreDay::data::SkillScrollRegistry::Get().GetScrollById(scroll_id);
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

  AddGold(registry, player, -static_cast<std::int64_t>(scroll->price));
  if (!SkillUnlockService::GrantPersistentAuxSkill(registry, player,
                                                   scroll->skill_id)) {
    // 理论上已被 HasPersistentAuxSkill 拦截；回滚金币保证原子性。
    AddGold(registry, player, static_cast<std::int64_t>(scroll->price));
    result.result = SkillShopResult::AlreadyOwned;
    return result;
  }

  result.result = SkillShopResult::Success;
  result.spent_gold = scroll->price;
  return result;
}

std::int32_t SkillShopService::RefundDuplicateSkillScroll(
    entt::registry &registry, entt::entity player, std::uint32_t skill_id) {
  if (!registry.valid(player)) {
    return 0;
  }
  const auto *scroll = FindScrollForSkill(skill_id);
  if (scroll == nullptr) {
    return 0;
  }
  // 只有已持久解锁的技能再次获得卷轴才折算，未解锁时卷轴本身可用。
  if (!SkillUnlockService::HasPersistentAuxSkill(registry, player, skill_id)) {
    return 0;
  }
  const std::int32_t refund = scroll->price * kDuplicateRefundPercent / 100;
  if (refund <= 0) {
    return 0;
  }
  AddGold(registry, player, refund);
  return refund;
}

} // namespace NoMoreDay::systems