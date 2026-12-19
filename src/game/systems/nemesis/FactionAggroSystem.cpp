#include "game/foundation/components/EntityLifecycleComponents.hpp"
#include "game/systems/nemesis/FactionAggroSystem.hpp"
#include "core/logging/Logger.hpp"
#include "game/foundation/components/PlayerState.hpp"
#include "game/foundation/components/WorldState.hpp"
#include "game/foundation/data/NemesisDataStore.hpp"
#include "game/contracts/impl/CombatEventDispatcher.hpp"
#include <vector>

namespace NoMoreDay {

uint32_t FactionAggroSystem::s_handler_id = 0;

void FactionAggroSystem::Init() {
  if (s_handler_id != 0) {
    return;
  }
  s_handler_id = CombatEventDispatcher::Register(
      CombatEventType::OnKill, &FactionAggroSystem::OnKillHandler,
      100 // High priority to ensure we capture kills early
  );

  LOG_INFO("FactionAggroSystem: Initialized");
}

void FactionAggroSystem::Shutdown() {
  if (s_handler_id != 0) {
    CombatEventDispatcher::Unregister(CombatEventType::OnKill, s_handler_id);
    s_handler_id = 0;
  }
  LOG_INFO("FactionAggroSystem: Shutdown");
}

void FactionAggroSystem::Update(entt::registry &registry) {
  // 先收集缺失 PlayerFactionAggro 的玩家实体，避免遍历 view 时结构性修改。
  std::vector<entt::entity> missingPlayers;
  for (auto [entity] : registry.view<PlayerTag>().each()) {
    if (!registry.any_of<PlayerFactionAggro>(entity)) {
      missingPlayers.push_back(entity);
    }
  }
  if (missingPlayers.empty()) {
    return;
  }

  const auto snapshot = NemesisDataStore::Get().GetFactionAggroSnapshot();
  for (auto entity : missingPlayers) {
    auto &aggro = registry.emplace<PlayerFactionAggro>(entity);
    aggro.aggro = snapshot;
    LOG_DEBUG("FactionAggroSystem: Initialized player aggro from store");
  }
}

bool FactionAggroSystem::ShouldSpawnNemesis(entt::registry &registry,
                                            FactionType &outFaction) {
  auto view = registry.view<PlayerTag, PlayerFactionAggro>();
  for (auto [entity, aggro] : view.each()) {
    if (aggro.HasTriggeredNemesis(outFaction)) {
      return true;
    }
  }
  return false;
}

void FactionAggroSystem::ConsumeNemesisTrigger(entt::registry &registry,
                                               FactionType faction) {
  auto view = registry.view<PlayerTag, PlayerFactionAggro>();
  for (auto [entity, aggro] : view.each()) {
    aggro.ResetAggro(faction);
  }
  NemesisDataStore::Get().SetFactionAggro(faction, 0.0f);

  LOG_INFO("FactionAggroSystem: Consumed Nemesis trigger for faction {}",
           FactionTypeName(faction));
}

void FactionAggroSystem::OnKillHandler(entt::registry &registry,
                                       const CombatEvent &evt) {
  if (!registry.valid(evt.source) || !registry.any_of<PlayerTag>(evt.source)) {
    return;
  }
  if (!registry.valid(evt.target)) {
    return;
  }

  // 击杀宿敌：仅在内存锁内更新进化阶数并标记脏，不执行任何磁盘 IO。
  if (registry.all_of<NemesisComponent, NemesisTag>(evt.target)) {
    std::string defeated_name = "未知宿敌";
    if (const auto *nemesis_comp =
            registry.try_get<NemesisComponent>(evt.target);
        nemesis_comp != nullptr && !nemesis_comp->display_name.empty()) {
      defeated_name = nemesis_comp->display_name;
    }
    NemesisDataStore::Get().EvolveActiveNemesis();
    const std::string notice_text = "宿敌已被击败：" + defeated_name;
    if (auto *notice = registry.ctx().find<GameplayNoticeState>()) {
      notice->text = notice_text;
      notice->remaining = 4.0f;
    } else {
      auto &emplaceNotice = registry.ctx().emplace<GameplayNoticeState>();
      emplaceNotice.text = notice_text;
      emplaceNotice.remaining = 4.0f;
    }
    LOG_INFO("FactionAggroSystem: Player defeated a Nemesis! Evolution tier increased.");
  }

  if (!registry.any_of<FactionComponent>(evt.target)) {
    return;
  }

  const auto &faction_comp = registry.get<FactionComponent>(evt.target);
  const FactionType faction = faction_comp.faction;

  float aggro_amount = PlayerFactionAggro::AGGRO_NORMAL;
  if (auto *rarity = registry.try_get<EnemyRarityComponent>(evt.target)) {
    switch (rarity->rarity) {
    case EnemyRarityComponent::ELITE:
      aggro_amount = PlayerFactionAggro::AGGRO_ELITE;
      for (const auto &affix : rarity->affixes) {
        NemesisDataStore::Get().RecordKillAffix(affix);
      }
      break;
    case EnemyRarityComponent::BOSS:
      aggro_amount = PlayerFactionAggro::AGGRO_BOSS;
      break;
    default:
      break;
    }
  }

  if (auto *player_aggro = registry.try_get<PlayerFactionAggro>(evt.source)) {
    const bool triggered = player_aggro->AddAggro(faction, aggro_amount);
    const float totalAggro = player_aggro->GetAggro(faction);
    NemesisDataStore::Get().SetFactionAggro(faction, totalAggro);

    LOG_DEBUG("FactionAggroSystem: Added {:.1f} aggro to {} (total: {:.1f})",
              aggro_amount, FactionTypeName(faction), totalAggro);

    if (triggered) {
      LOG_INFO("FactionAggroSystem: Nemesis threshold reached for {}!",
               FactionTypeName(faction));
    }
  }
}

} // namespace NoMoreDay
