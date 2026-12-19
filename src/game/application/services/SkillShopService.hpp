#pragma once

#include <cstdint>
#include <entt/entt.hpp>

namespace NoMoreDay::application {

// 训练师商店的失败原因；UI 只展示数据，不参与判定。
enum class SkillShopResult : std::uint8_t {
  Success = 0,
  InvalidScroll,  // 卷轴 id 不在卷轴表中。
  NoTrainer,      // 目标实体不是训练师。
  ShopClosed,     // 商店会话未打开（未与训练师交互）。
  TooFarAway,     // 玩家离开训练师交互范围。
  AlreadyOwned,   // 该技能已持久解锁，不可重复购买。
  NotEnoughGold,  // 金币不足。
};

struct SkillShopPurchaseResult {
  SkillShopResult result = SkillShopResult::Success;
  std::uint32_t scroll_id = 0;
  std::uint32_t skill_id = 0;
  std::int32_t spent_gold = 0;

  [[nodiscard]] bool Ok() const noexcept {
    return result == SkillShopResult::Success;
  }
};

// 城镇训练师卷轴购买与经济闭环。
// 购买 = 扣金币 + 持久解锁；重复获取的卷轴由 Item 内部 helper 折金返还。
// 金币以 InventoryComponent::gold 为准，并同步镜像到 ItemStorageService，
// 避免读档时被物品存储内的金币覆盖。
class SkillShopService {
public:
  // 与仓库/训练假人一致的交互半径（E 交互判定）。
  static constexpr float kInteractRange = 100.0f;

  [[nodiscard]] static bool IsPlayerInTrainerRange(entt::registry &registry,
                                                 entt::entity player,
                                                 entt::entity trainer);

  // 购买一卷技能卷轴。全部前置条件在写入前校验；失败不扣钱、不改变解锁集合。
  [[nodiscard]] static SkillShopPurchaseResult
  PurchaseSkillScroll(entt::registry &registry, entt::entity trainer,
                      entt::entity player, std::uint32_t scroll_id);
};

} // namespace NoMoreDay::application
