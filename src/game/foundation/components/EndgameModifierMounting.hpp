#pragma once

#include "game/foundation/components/EndgameModifiers.hpp"
#include "game/foundation/components/EnemyComponent.hpp"
#include "game/foundation/components/FactionComponent.hpp"
#include "game/foundation/data/MapAffix.hpp"
#include <cstdint>
#include <span>

namespace NoMoreDay {

// 将非木桩敌人种族映射到四大宿敌阵营。
[[nodiscard]] inline FactionType
MapRaceToFaction(EnemyRace::Type race) noexcept {
  switch (race) {
  case EnemyRace::UNDEAD:
    return FactionType::Undead;
  case EnemyRace::DEMON:
  case EnemyRace::ELEMENTAL:
  case EnemyRace::MACHINE:
    return FactionType::Void;
  case EnemyRace::CORRUPTED:
  case EnemyRace::BEAST:
  case EnemyRace::GOBLIN:
    return FactionType::Corrupted;
  case EnemyRace::CULTIST:
  case EnemyRace::ElVES:
    return FactionType::Cultist;
  default:
    return FactionType::Void;
  }
}

[[nodiscard]] inline bool
IsEliteOrBossRarity(EnemyRarityComponent::Rarity rarity) noexcept {
  return rarity == EnemyRarityComponent::ELITE ||
         rarity == EnemyRarityComponent::BOSS ||
         rarity == EnemyRarityComponent::NEMESIS;
}

// 依据维度裂隙词缀与难度系数挂载终局修饰器（去重、零堆分配）。
inline void MountRiftEndgameModifiers(EndgameModifierRuntimeComponent &comp,
                                      std::span<const MapAffix> affixes,
                                      int difficultyScore,
                                      EnemyRarityComponent::Rarity rarity) noexcept {
  for (const auto &affix : affixes) {
    switch (affix.type) {
    case MapAffixType::Enemy_ArmorShred:
      comp.AddOutgoing(EndgameModifierIds::ArmorBreaker);
      break;
    case MapAffixType::Player_ResistRedAll:
    case MapAffixType::Player_ResistRedSpecific:
      comp.AddOutgoing(EndgameModifierIds::ResistanceRend);
      break;
    case MapAffixType::Env_Firestorm:
    case MapAffixType::Env_GroundIce:
    case MapAffixType::Env_LightningStorm:
      comp.AddOutgoing(EndgameModifierIds::AilmentAmplification);
      break;
    default:
      break;
    }
  }

  if (IsEliteOrBossRarity(rarity)) {
    if (difficultyScore >= 40) {
      comp.AddOutgoing(EndgameModifierIds::ExtraDamage);
    }
    if (difficultyScore >= 60) {
      comp.AddIncoming(EndgameModifierIds::EnduringWard);
    }
  }
}

// 依据梦魇腐化值与层数为精英/首领叠加终局修饰器。
inline void MountNightmareEndgameModifiers(
    EndgameModifierRuntimeComponent &comp, uint32_t corruption, uint32_t floor,
    EnemyRarityComponent::Rarity rarity) noexcept {
  if (!IsEliteOrBossRarity(rarity)) {
    return;
  }
  if (corruption >= 20u && floor >= 5u) {
    comp.AddOutgoing(EndgameModifierIds::ExtraDamage);
  }
  if (corruption >= 50u && floor >= 11u) {
    comp.AddOutgoing(EndgameModifierIds::ResistanceRend);
    comp.AddIncoming(EndgameModifierIds::EnduringWard);
  }
  if (corruption >= 100u && floor >= 21u) {
    comp.AddOutgoing(EndgameModifierIds::AilmentAmplification);
    comp.AddOutgoing(EndgameModifierIds::ArmorBreaker);
  }
}

// 依据宿敌进化阶数挂载基础与进阶终局修饰器。
inline void MountNemesisEndgameModifiers(EndgameModifierRuntimeComponent &comp,
                                         int evolutionTier) noexcept {
  comp.AddOutgoing(EndgameModifierIds::ExtraDamage);
  comp.AddIncoming(EndgameModifierIds::EnduringWard);
  if (evolutionTier >= 2) {
    comp.AddOutgoing(EndgameModifierIds::ArmorBreaker);
  }
  if (evolutionTier >= 3) {
    comp.AddOutgoing(EndgameModifierIds::ResistanceRend);
  }
}

} // namespace NoMoreDay
