#include "game/systems/item/ItemCurrencyHelper.hpp"

#include "game/foundation/components/InventoryComponent.hpp"
#include "game/foundation/data/SkillScrollRegistry.hpp"
#include "game/foundation/data/SkillUnlockService.hpp"
#include "game/systems/item/storage/ItemStorageService.hpp"

#include <algorithm>
#include <limits>
#include "game/foundation/components/skill/SkillIds.hpp"

namespace NoMoreDay {

namespace {

const data::SkillScrollData *FindScrollForSkill(std::uint32_t skill_id) {
  if (!IsAuxActiveSkillId(skill_id)) {
    return nullptr;
  }
  return data::SkillScrollRegistry::Get().GetScrollBySkillId(skill_id);
}

} // namespace

void AddInventoryGold(entt::registry &registry, entt::entity player,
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

  // 物品存储里的金币是读档权威来源之一，调整后必须同步，避免读档回滚。
  auto *storage = registry.ctx().find<ItemStorageService *>();
  if (storage != nullptr && *storage != nullptr) {
    (*storage)->setGold(inventory->gold);
  }
}

std::int32_t RefundDuplicateSkillScroll(entt::registry &registry,
                                        entt::entity player,
                                        std::uint32_t skill_id) {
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
  const std::int32_t refund =
      scroll->price * kDuplicateSkillScrollRefundPercent / 100;
  if (refund <= 0) {
    return 0;
  }
  AddInventoryGold(registry, player, refund);
  return refund;
}

} // namespace NoMoreDay
