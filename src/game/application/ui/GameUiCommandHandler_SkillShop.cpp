#include "game/application/ui/GameUiCommandHandler.hpp"
#include "game/application/ui/GameUiCommandHandlerInternal.hpp"

#include "game/foundation/components/SkillTrainerComponent.hpp"
#include "game/foundation/data/SkillScrollRegistry.hpp"
#include "game/application/services/SkillShopService.hpp"

#include <cstdio>

using namespace NoMoreDay::ui::detail;

namespace NoMoreDay::ui {

// --- Skill shop (Stage 5.2) -------------------------------------------------

template <typename Registry>
GameUiResult GameUiCommandHandler::ExecuteOpenSkillShop(
    Registry& registry, const GameUiIntentPayload& payload) const {
  entt::entity player = entt::null;
  if (!TryResolvePlayer(registry, player)) {
    return {false, GameUiResultCode::NoPlayer, "No player", {}};
  }
  const entt::entity trainer = ToEntity(payload.sourceDomainId);
  if (!registry.valid(trainer) ||
      !registry.template all_of<NoMoreDay::SkillTrainerComponent>(trainer)) {
    return {false, GameUiResultCode::InvalidTarget, "Not a skill trainer", {}};
  }
  if (!NoMoreDay::application::SkillShopService::IsPlayerInTrainerRange(
          registry, player, trainer)) {
    return {false, GameUiResultCode::TooFarAway, "Trainer is too far away", {}};
  }
  auto& session =
      registry.template get_or_emplace<NoMoreDay::SkillShopSessionComponent>(
          player);
  session.trainer = trainer;
  session.open = true;
  return {true, GameUiResultCode::Success, "", {}};
}

template <typename Registry>
GameUiResult GameUiCommandHandler::ExecuteCloseSkillShop(
    Registry& registry, const GameUiIntentPayload& payload) const {
  (void)payload;
  entt::entity player = entt::null;
  if (!TryResolvePlayer(registry, player)) {
    return {false, GameUiResultCode::NoPlayer, "No player", {}};
  }
  if (auto* session =
          registry.template try_get<NoMoreDay::SkillShopSessionComponent>(
              player)) {
    session->open = false;
    session->trainer = entt::null;
  }
  return {true, GameUiResultCode::Success, "", {}};
}

template <typename Registry>
GameUiResult GameUiCommandHandler::ExecutePurchaseSkillScroll(
    Registry& registry, const GameUiIntentPayload& payload) const {
  entt::entity player = entt::null;
  if (!TryResolvePlayer(registry, player)) {
    return {false, GameUiResultCode::NoPlayer, "No player", {}};
  }
  // payload.skillId 是目标拓展主动技能 id；卷轴条目由数据表反查。
  const auto* scroll =
      NoMoreDay::data::SkillScrollRegistry::Get().GetScrollBySkillId(
          payload.skillId);
  if (scroll == nullptr) {
    return {false, GameUiResultCode::InvalidTarget, "Unknown skill scroll",
            {}};
  }
  const auto* session =
      registry.template try_get<NoMoreDay::SkillShopSessionComponent>(player);
  if (session == nullptr || !session->open) {
    return {false, GameUiResultCode::DomainPrecondition, "Shop is closed", {}};
  }
  const auto outcome =
      NoMoreDay::application::SkillShopService::PurchaseSkillScroll(
          registry, session->trainer, player, scroll->id);
  switch (outcome.result) {
  case NoMoreDay::application::SkillShopResult::Success:
    return {true, GameUiResultCode::Success, "", {}};
  case NoMoreDay::application::SkillShopResult::InvalidScroll:
    return {false, GameUiResultCode::InvalidTarget, "Unknown skill scroll",
            {}};
  case NoMoreDay::application::SkillShopResult::NoTrainer:
  case NoMoreDay::application::SkillShopResult::ShopClosed:
    return {false, GameUiResultCode::DomainPrecondition, "Shop is closed", {}};
  case NoMoreDay::application::SkillShopResult::TooFarAway:
    return {false, GameUiResultCode::TooFarAway, "Trainer is too far away",
            {}};
  case NoMoreDay::application::SkillShopResult::AlreadyOwned:
    return {false, GameUiResultCode::AlreadyOwned, "Skill already unlocked",
            {}};
  case NoMoreDay::application::SkillShopResult::NotEnoughGold:
    return {false, GameUiResultCode::NotEnoughGold, "Not enough gold", {}};
  }
  return {false, GameUiResultCode::DomainPrecondition, "Purchase failed", {}};
}

// Explicit instantiations for the concrete registry type used in production.
template GameUiResult
GameUiCommandHandler::ExecuteOpenSkillShop<entt::registry>(
    entt::registry&, const GameUiIntentPayload&) const;
template GameUiResult
GameUiCommandHandler::ExecuteCloseSkillShop<entt::registry>(
    entt::registry&, const GameUiIntentPayload&) const;
template GameUiResult
GameUiCommandHandler::ExecutePurchaseSkillScroll<entt::registry>(
    entt::registry&, const GameUiIntentPayload&) const;

} // namespace NoMoreDay::ui