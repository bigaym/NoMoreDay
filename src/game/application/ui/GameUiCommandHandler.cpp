#include "game/foundation/components/GameplayCommonComponents.hpp"
#include "game/application/ui/GameUiCommandHandler.hpp"
#include "game/application/ui/GameUiCommandHandlerInternal.hpp"

#include "game/foundation/components/AIComponent.hpp"    // EnemyTag
#include "game/foundation/components/EnemyComponent.hpp" // TrainingDummyTag
#include "game/foundation/components/UntargetableComponent.hpp"
#include "game/foundation/utils/EntityUtils.hpp"
#include "game/systems/skill/SkillTrialService.hpp"

using namespace NoMoreDay::ui::detail;

namespace NoMoreDay::ui {

template <typename Registry>
GameUiResult GameUiCommandHandler::Execute(Registry& registry,
                                           const GameUiIntent& intent) const {
  switch (intent.kind) {
  case GameUiIntentKind::PickupItem:
    return ExecutePickup(registry, intent.payload);
  case GameUiIntentKind::EquipItem:
    return ExecuteEquip(registry, intent.payload);
  case GameUiIntentKind::UnequipItem:
    return ExecuteUnequip(registry, intent.payload);
  case GameUiIntentKind::UseItem:
    return ExecuteUse(registry, intent.payload);
  case GameUiIntentKind::DropItem:
    return ExecuteDrop(registry, intent.payload);
  case GameUiIntentKind::DestroyItem:
    return ExecuteDestroy(registry, intent.payload);
  case GameUiIntentKind::LockItem:
    return ExecuteLock(registry, intent.payload, true);
  case GameUiIntentKind::UnlockItem:
    return ExecuteLock(registry, intent.payload, false);
  case GameUiIntentKind::OrganizeInventory:
    return ExecuteOrganize(registry, intent.payload);
  case GameUiIntentKind::MoveItem:
    return ExecuteMove(registry, intent.payload);
  case GameUiIntentKind::SwapItems:
    return ExecuteSwap(registry, intent.payload);
  case GameUiIntentKind::BagEquip:
  case GameUiIntentKind::BagUnequip:
    return ExecuteBag(registry, intent.payload);
  case GameUiIntentKind::SocketRune:
    return ExecuteSocket(registry, intent.payload);
  case GameUiIntentKind::UnsocketRune:
    return ExecuteUnsocket(registry, intent.payload);
  case GameUiIntentKind::StashTransfer:
    return ExecuteStashTransfer(registry, intent.payload);
  case GameUiIntentKind::StashDeposit:
    return ExecuteStashDeposit(registry, intent.payload);
  case GameUiIntentKind::StashWithdraw:
    return ExecuteStashWithdraw(registry, intent.payload);
  case GameUiIntentKind::StashUnlockTab:
    return ExecuteStashUnlockTab(registry, intent.payload);
  case GameUiIntentKind::StashSort:
    return ExecuteStashSort(registry, intent.payload);
  case GameUiIntentKind::StashAutoDeposit:
    return ExecuteStashAutoDeposit(registry, intent.payload);
  case GameUiIntentKind::CraftAffixUpgrade:
    return ExecuteCraftAffixUpgrade(registry, intent.payload);
  case GameUiIntentKind::CraftChaos:
    return ExecuteCraftChaos(registry, intent.payload);
  case GameUiIntentKind::CraftRefine:
    return ExecuteCraftRefine(registry, intent.payload);
  case GameUiIntentKind::CraftAddAffix:
    return ExecuteCraftAddAffix(registry, intent.payload);
  case GameUiIntentKind::CraftFuse:
    return ExecuteCraftFuse(registry, intent.payload);
  case GameUiIntentKind::CraftSalvage:
    return ExecuteCraftSalvage(registry, intent.payload);
  case GameUiIntentKind::CraftBatchSalvage:
    return ExecuteCraftBatchSalvage(registry, intent.payload);
  case GameUiIntentKind::ConfirmAttributeAllocation:
    return ExecuteConfirmAttributes(registry, intent.payload);
  case GameUiIntentKind::SkillAssign:
    return ExecuteSkillAssign(registry, intent.payload);
  case GameUiIntentKind::SkillUnassign:
    return ExecuteSkillUnassign(registry, intent.payload);
  case GameUiIntentKind::SkillResetTalents:
    return ExecuteSkillResetTalents(registry, intent.payload);
  case GameUiIntentKind::SkillAllocateTalentPoint:
    return ExecuteSkillAllocateTalentPoint(registry, intent.payload);
  case GameUiIntentKind::SkillSelectMastery:
    return ExecuteSkillSelectMastery(registry, intent.payload);
  case GameUiIntentKind::SkillSetAttunement:
    return ExecuteSkillSetAttunement(registry, intent.payload);
  case GameUiIntentKind::SkillSetDebugUnlock:
    return ExecuteSkillSetDebugUnlock(registry, intent.payload);
  case GameUiIntentKind::AstrolabeAddPoint:
    return ExecuteAstrolabeAddPoint(registry, intent.payload);
  case GameUiIntentKind::AstrolabeTakeVow:
    return ExecuteAstrolabeTakeVow(registry, intent.payload);
  case GameUiIntentKind::ToggleTrainingDummy:
    return ExecuteToggleTrainingDummy(registry, intent.payload);
  case GameUiIntentKind::OpenSkillShop:
    return ExecuteOpenSkillShop(registry, intent.payload);
  case GameUiIntentKind::CloseSkillShop:
    return ExecuteCloseSkillShop(registry, intent.payload);
  case GameUiIntentKind::PurchaseSkillScroll:
    return ExecutePurchaseSkillScroll(registry, intent.payload);
  case GameUiIntentKind::Count:
    break;
  }
  return {false, GameUiResultCode::DomainPrecondition, "Unknown intent kind",
          {}};
}

// 训练木桩启用/关闭。切换走统一的“无法选中”机制（UntargetableComponent）：
// 关闭时施加永久无法选中，由其抑制 EnemyTag（全战斗/AI/血条系统的统一索敌标记），
// 木桩仅保留渲染与交互；开启时解除该状态、补回 EnemyTag、回满血量并标记重算。
template <typename Registry>
GameUiResult GameUiCommandHandler::ExecuteToggleTrainingDummy(
    Registry& registry, const GameUiIntentPayload& payload) const {
  const entt::entity dummy = ToEntity(payload.sourceDomainId);
  if (!registry.valid(dummy) ||
      !registry.template all_of<TrainingDummyTag>(dummy)) {
    return {false, GameUiResultCode::InvalidTarget, "Not a training dummy", {}};
  }

  if (registry.template all_of<EnemyTag>(dummy)) {
    // 关闭：施加永久“无法选中”，统一抑制 EnemyTag。
    NoMoreDay::EntityUtils::ApplyUntargetable(registry, dummy, 0.0f);
  } else {
    // 开启：解除“无法选中”，恢复战斗目标身份并回满血量。
    if (registry.template all_of<UntargetableComponent>(dummy)) {
      registry.template remove<UntargetableComponent>(dummy);
    }
    registry.template emplace<EnemyTag>(dummy);
    if (auto* health = registry.template try_get<HealthComponent>(dummy)) {
      health->current = health->max;
    }
    registry.template emplace_or_replace<StatsDirty>(dummy);
    // 开启木桩即视为与训练区交互：为半径内玩家开启临时全技能试用。
    NoMoreDay::SkillTrialService::StartTrialForDummy(registry, dummy);
  }
  return {true, GameUiResultCode::Success, "", {}};
}


// Explicit instantiations for the concrete registry type used in production.
template GameUiResult GameUiCommandHandler::Execute<entt::registry>(
    entt::registry&, const GameUiIntent&) const;


} // namespace NoMoreDay::ui
