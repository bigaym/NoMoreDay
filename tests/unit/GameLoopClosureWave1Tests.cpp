#include "TestCommon.hpp"
#include "game/application/states/LeaderboardSystem.hpp"
#include "game/application/states/MainMenuState.hpp"
#include "game/application/states/NightmareFloorState.hpp"
#include "game/contracts/impl/CombatEventDispatcher.hpp"
#include "game/contracts/impl/StatsSystem.hpp"
#include "game/foundation/components/AIComponent.hpp"
#include "game/foundation/components/Combat.hpp"
#include "game/foundation/components/CombatStats.hpp"
#include "game/foundation/components/EndgameModifierMounting.hpp"
#include "game/foundation/components/EndgameModifiers.hpp"
#include "game/foundation/components/EnemyComponent.hpp"
#include "game/foundation/components/EntityLifecycleComponents.hpp"
#include "game/foundation/components/FactionComponent.hpp"
#include "game/foundation/components/GameplayCommonComponents.hpp"
#include "game/foundation/components/ItemComponent.hpp"
#include "game/foundation/components/NemesisComponent.hpp"
#include "game/foundation/components/PlayerState.hpp"
#include "game/foundation/components/RenderCommonComponents.hpp"
#include "game/foundation/components/SceneContext.hpp"
#include "game/foundation/components/TransformComponents.hpp"
#include "game/foundation/components/WorldState.hpp"
#include "game/foundation/data/NemesisDataStore.hpp"
#include "game/systems/combat/EndgameModifierContract.hpp"
#include "game/systems/combat/XPAwardingSystem.hpp"
#include "game/systems/item/DropSystem.hpp"
#include "game/systems/item/ItemFactory.hpp"
#include "game/systems/item/MaterialRegistry.hpp"
#include "game/systems/nemesis/FactionAggroSystem.hpp"
#include "game/systems/nemesis/NemesisGenerator.hpp"
#include "game/systems/world/CorruptionSystem.hpp"
#include "game/systems/world/EnemySpawnSystem.hpp"
#include "game/systems/world/MapSystem.hpp"
#include "game/foundation/data/BiomeRegistry.hpp"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <thread>
#include <vector>

namespace NoMoreDay {

namespace {

struct ClosureTestScope {
  ClosureTestScope() {
    DropSystem::Shutdown();
    DropSystem::ClearPendingDropsForTests();
    DropSystem::Init();
    XPAwardingSystem::Reset();
    CorruptionSystem::Get().reset();
    NemesisDataStore::Get().Reset();
    systems::EndgameModifierRegistry::Get().ResetForTests();
    CombatEventDispatcher::Init();
    FactionAggroSystem::Shutdown();
  }
  ~ClosureTestScope() {
    FactionAggroSystem::Shutdown();
    DropSystem::ClearPendingDropsForTests();
    DropSystem::Shutdown();
    XPAwardingSystem::Reset();
    CorruptionSystem::Get().reset();
    NemesisDataStore::Get().Reset();
    (void)systems::EndgameModifierRegistry::Get().EnsureLoaded();
  }
};

entt::entity CreateBasicPlayer(entt::registry &registry, float mf = 0.0f,
                               float goldBonus = 0.0f) {
  auto player = registry.create();
  registry.emplace<PlayerTag>(player);
  auto &stats = registry.emplace<CombatStats>(player);
  stats.magic_find = mf;
  stats.gold_bonus = goldBonus;
  registry.emplace<PlayerStats>(player);
  registry.emplace<PlayerLevel>(player, 30);
  registry.emplace<Position>(player, 0.0f, 0.0f);
  registry.emplace<EndgameModifierRuntimeComponent>(player);
  return player;
}

entt::entity CreateBasicEnemy(entt::registry &registry, int level = 20,
                              EnemyRarityComponent::Rarity rarity = EnemyRarityComponent::NORMAL,
                              EnemyRace::Type race = EnemyRace::UNDEAD) {
  auto enemy = registry.create();
  registry.emplace<EnemyTag>(enemy);
  auto &esc = registry.emplace<EnemyStateComponent>(enemy, race,
                                                    EnemyArchetype::FODDER);
  esc.level = level;
  registry.emplace<EnemyRarityComponent>(enemy, rarity);
  registry.emplace<CombatStats>(enemy);
  registry.emplace<HealthComponent>(enemy, 100.0f, 100.0f);
  registry.emplace<Position>(enemy, 50.0f, 0.0f);
  registry.emplace<Velocity>(enemy, 0.0f, 0.0f);
  registry.emplace<Radius>(enemy, 16.0f);
  registry.emplace<EndgameModifierRuntimeComponent>(enemy);
  registry.emplace<StatsDirty>(enemy);
  return enemy;
}

} // namespace

TEST_CASE("[Unit] GameLoopClosure - EndgameModifierRuntimeComponent fixed capacity and dedup") {
  EndgameModifierRuntimeComponent comp;
  CHECK(comp.Outgoing().empty());
  CHECK(comp.Incoming().empty());

  CHECK(comp.AddOutgoing(EndgameModifierIds::ExtraDamage));
  CHECK_FALSE(comp.AddOutgoing(EndgameModifierIds::ExtraDamage));
  CHECK(comp.Outgoing().size() == 1);

  for (uint32_t id = 10; id < 20; ++id) {
    (void)comp.AddOutgoing(id);
    (void)comp.AddIncoming(id);
  }
  CHECK(comp.Outgoing().size() == EndgameModifierRuntimeComponent::kMaxModifiers);
  CHECK(comp.Incoming().size() == EndgameModifierRuntimeComponent::kMaxModifiers);

  comp.Clear();
  CHECK(comp.Outgoing().empty());
  CHECK(comp.Incoming().empty());
}

TEST_CASE("[Unit] GameLoopClosure - EndgameModifierRegistry file load vs builtin fallback") {
  TestSetupScope base;
  ClosureTestScope scope;
  auto &reg = systems::EndgameModifierRegistry::Get();

  // 缺失文件回退内置合同且 IsLoadedFromFile() == false。
  CHECK_FALSE(reg.LoadFromFile("assets/data/does_not_exist_contracts.json"));
  CHECK_FALSE(reg.IsLoadedFromFile());
  CHECK(reg.Find(EndgameModifierIds::ExtraDamage) != nullptr);

  // 正式数据文件加载成功且 IsLoadedFromFile() == true。
  CHECK(reg.LoadFromFile("assets/data/endgame_modifier_contracts.json"));
  CHECK(reg.IsLoadedFromFile());
  CHECK(reg.Find(EndgameModifierIds::ResistanceRend) != nullptr);
  CHECK(reg.Find(EndgameModifierIds::EnduringWard) != nullptr);
}

TEST_CASE("[Unit] GameLoopClosure - Race faction mapping and modifier mounting") {
  CHECK(MapRaceToFaction(EnemyRace::UNDEAD) == FactionType::Undead);
  CHECK(MapRaceToFaction(EnemyRace::DEMON) == FactionType::Void);
  CHECK(MapRaceToFaction(EnemyRace::ELEMENTAL) == FactionType::Void);
  CHECK(MapRaceToFaction(EnemyRace::MACHINE) == FactionType::Void);
  CHECK(MapRaceToFaction(EnemyRace::CORRUPTED) == FactionType::Corrupted);
  CHECK(MapRaceToFaction(EnemyRace::BEAST) == FactionType::Corrupted);
  CHECK(MapRaceToFaction(EnemyRace::GOBLIN) == FactionType::Corrupted);
  CHECK(MapRaceToFaction(EnemyRace::CULTIST) == FactionType::Cultist);
  CHECK(MapRaceToFaction(EnemyRace::ElVES) == FactionType::Cultist);

  // 维度裂隙：词缀映射 + 精英/Boss 难度阈值
  ActiveDimensionalState rift;
  rift.isActive = true;
  rift.difficultyScore = 65;
  rift.explicitAffixes.push_back(
      MapAffix{MapAffixType::Enemy_ArmorShred, MapAffixCategory::Debuff, 10.0f, 1, "test"});
  rift.explicitAffixes.push_back(
      MapAffix{MapAffixType::Player_ResistRedAll, MapAffixCategory::Debuff, 10.0f, 1, "test"});
  rift.explicitAffixes.push_back(
      MapAffix{MapAffixType::Env_Firestorm, MapAffixCategory::Debuff, 10.0f, 1, "test"});

  EndgameModifierRuntimeComponent eliteMods;
  MountRiftEndgameModifiers(eliteMods, rift.explicitAffixes, rift.difficultyScore,
                            EnemyRarityComponent::ELITE);
  CHECK(eliteMods.Outgoing().size() == 4); // 1004, 1002, 1003, 1001
  CHECK(eliteMods.Incoming().size() == 1); // 1005

  EndgameModifierRuntimeComponent normalMods;
  MountRiftEndgameModifiers(normalMods, rift.explicitAffixes, rift.difficultyScore,
                            EnemyRarityComponent::NORMAL);
  CHECK(normalMods.Outgoing().size() == 3); // 1004, 1002, 1003
  CHECK(normalMods.Incoming().empty());

  // 无尽梦魇：腐化/楼层阈值
  EndgameModifierRuntimeComponent nmMods;
  MountNightmareEndgameModifiers(nmMods, 100, 21, EnemyRarityComponent::BOSS);
  CHECK(nmMods.Outgoing().size() == 4); // 1001, 1002, 1003, 1004
  CHECK(nmMods.Incoming().size() == 1); // 1005

  // 宿敌：阶数 1/2/3
  EndgameModifierRuntimeComponent nem1;
  MountNemesisEndgameModifiers(nem1, 1);
  CHECK(nem1.Outgoing().size() == 1);
  CHECK(nem1.Incoming().size() == 1);

  EndgameModifierRuntimeComponent nem3;
  MountNemesisEndgameModifiers(nem3, 3);
  CHECK(nem3.Outgoing().size() == 3); // 1001, 1004, 1002
  CHECK(nem3.Incoming().size() == 1); // 1005
}

TEST_CASE("[Unit] GameLoopClosure - CorruptionSystem lifecycle and DPS ring bucket") {
  ClosureTestScope scope;
  auto &c = CorruptionSystem::Get();

  c.startRun(1);
  CHECK(c.isActive());
  CHECK(c.getCurrentFloor() == 1);
  CHECK(c.getCorruption() == 0);
  c.recordHighestFloor();
  CHECK(c.getHighestFloor() == 1);

  c.advanceFloor();
  CHECK(c.getCurrentFloor() == 2);
  CHECK(c.getCorruption() == CorruptionSystem::kCorruptionPerFloor);
  // advanceFloor 不更新 highestFloor，延后至真正进入下一层后记录。
  CHECK(c.getHighestFloor() == 1);

  c.recordHighestFloor();
  CHECK(c.getHighestFloor() == 2);

  // 已激活时再次 startRun 不得静默重置进度。
  c.startRun(1);
  CHECK(c.getCurrentFloor() == 2);
  CHECK(c.getHighestFloor() == 2);

  // 双 T7 概率按 corruption * 0.001 线性增长。
  CHECK(c.calculateDoubleT7Chance() ==
        doctest::Approx(CorruptionSystem::kCorruptionPerFloor * 0.001f));

  // DPS 环形桶：2.0s 窗口内记录 4000 伤害 => peakDps == 2000。
  c.recordDamageSample(4000.0f);
  c.advanceDpsWindow(0.25f);
  CHECK(c.getPeakDPS() == doctest::Approx(2000.0f));

  // 滑出 2.0s 后当前窗口归零但峰值保留。
  for (int i = 0; i < 8; ++i) {
    c.advanceDpsWindow(0.25f);
  }
  CHECK(c.getPeakDPS() == doctest::Approx(2000.0f));

  // resetRun 保留 highestFloor，但清零 active 与 peakDps（无激活局时楼层归 0）。
  c.resetRun();
  CHECK_FALSE(c.isActive());
  CHECK(c.getCurrentFloor() == 0);
  CHECK(c.getCorruption() == 0);
  CHECK(c.getHighestFloor() == 2);
  CHECK(c.getPeakDPS() == doctest::Approx(0.0f));
}

TEST_CASE("[Unit] GameLoopClosure - D-2 nightmare enemy scaling applies once and syncs HP") {
  TestSetupScope base;
  ClosureTestScope scope;

  // 对照组：非梦魇
  entt::registry baseReg;
  auto baseEnemy = CreateBasicEnemy(baseReg, 20);
  StatsSystem::update(baseReg);
  const auto &baseStats = baseReg.get<CombatStats>(baseEnemy);

  // 实验组：梦魇激活
  entt::registry nmReg;
  NightmareRuntimeSnapshot snap;
  snap.isActive = true;
  snap.currentFloor = 10;
  snap.corruption = 45;
  snap.statMultiplier = 2.0f;
  snap.healthMultiplier = 3.0f;
  nmReg.ctx().emplace<NightmareRuntimeSnapshot>(snap);

  auto nmEnemy = CreateBasicEnemy(nmReg, 20);
  auto dummy = CreateBasicEnemy(nmReg, 20, EnemyRarityComponent::NORMAL,
                                EnemyRace::MACHINE);
  nmReg.emplace<TrainingDummyTag>(dummy);

  StatsSystem::update(nmReg);
  const auto &nmStats = nmReg.get<CombatStats>(nmEnemy);
  const auto &nmHp = nmReg.get<HealthComponent>(nmEnemy);

  CHECK(nmStats.max_health ==
        doctest::Approx(baseStats.max_health * snap.healthMultiplier).epsilon(0.01));
  CHECK(nmStats.armor ==
        doctest::Approx(baseStats.armor * snap.statMultiplier).epsilon(0.01));
  CHECK(nmStats.min_weapon_damage ==
        doctest::Approx(baseStats.min_weapon_damage * snap.statMultiplier)
            .epsilon(0.01));
  CHECK(nmStats.max_weapon_damage ==
        doctest::Approx(baseStats.max_weapon_damage * snap.statMultiplier)
            .epsilon(0.01));
  CHECK(nmHp.max == doctest::Approx(nmStats.max_health).epsilon(0.01));
  CHECK(nmHp.current == doctest::Approx(nmHp.max).epsilon(0.01));

  // 重复 StatsDirty 重算不得累乘，且战斗中半血按比例保持。
  auto &hpMut = nmReg.get<HealthComponent>(nmEnemy);
  hpMut.current = hpMut.max * 0.5f;
  for (int i = 0; i < 5; ++i) {
    nmReg.emplace_or_replace<StatsDirty>(nmEnemy);
    StatsSystem::update(nmReg);
  }
  CHECK(nmReg.get<CombatStats>(nmEnemy).max_health ==
        doctest::Approx(baseStats.max_health * snap.healthMultiplier).epsilon(0.01));
  CHECK(nmReg.get<HealthComponent>(nmEnemy).current ==
        doctest::Approx(nmReg.get<HealthComponent>(nmEnemy).max * 0.5f)
            .epsilon(0.01));

  // 木桩不受梦魇腐化缩放影响。
  entt::registry baseDummyReg;
  auto baseDummy = CreateBasicEnemy(baseDummyReg, 20, EnemyRarityComponent::NORMAL,
                                    EnemyRace::MACHINE);
  baseDummyReg.emplace<TrainingDummyTag>(baseDummy);
  StatsSystem::update(baseDummyReg);
  CHECK(nmReg.get<CombatStats>(dummy).max_health ==
        doctest::Approx(baseDummyReg.get<CombatStats>(baseDummy).max_health)
            .epsilon(0.01));
}

TEST_CASE("[Unit] GameLoopClosure - XPAwardingSystem applies nightmare xpMultiplier") {
  TestSetupScope base;
  ClosureTestScope scope;

  entt::registry registry;
  auto player = CreateBasicPlayer(registry);
  auto &ps = registry.get<PlayerStats>(player);
  ps.level = 30;
  ps.current_xp = 0.0f;
  ps.required_xp = 100000.0f;

  NightmareRuntimeSnapshot snap;
  snap.isActive = true;
  snap.xpMultiplier = 2.5f;
  registry.ctx().emplace<NightmareRuntimeSnapshot>(snap);

  auto enemy = registry.create();
  registry.emplace<EnemyTag>(enemy);
  auto &esc = registry.emplace<EnemyStateComponent>(enemy, EnemyRace::UNDEAD,
                                                    EnemyArchetype::FODDER);
  esc.level = 30;
  registry.emplace<EnemyRarityComponent>(enemy, EnemyRarityComponent::NORMAL);
  registry.emplace<KilledTag>(enemy, player);
  registry.emplace<Position>(enemy, 10.0f, 0.0f);

  XPAwardingSystem::update(registry);
  const float nmXp = ps.current_xp;
  CHECK(nmXp > 0.0f);

  // 对照组：未激活梦魇
  entt::registry baseReg;
  auto basePlayer = CreateBasicPlayer(baseReg);
  auto &basePs = baseReg.get<PlayerStats>(basePlayer);
  basePs.level = 30;
  basePs.current_xp = 0.0f;
  basePs.required_xp = 100000.0f;
  auto baseEnemy = baseReg.create();
  baseReg.emplace<EnemyTag>(baseEnemy);
  auto &baseEsc = baseReg.emplace<EnemyStateComponent>(
      baseEnemy, EnemyRace::UNDEAD, EnemyArchetype::FODDER);
  baseEsc.level = 30;
  baseReg.emplace<EnemyRarityComponent>(baseEnemy, EnemyRarityComponent::NORMAL);
  baseReg.emplace<KilledTag>(baseEnemy, basePlayer);
  baseReg.emplace<Position>(baseEnemy, 10.0f, 0.0f);

  XPAwardingSystem::update(baseReg);
  CHECK(nmXp == doctest::Approx(basePs.current_xp * 2.5f).epsilon(0.01));
}

TEST_CASE("[Unit] GameLoopClosure - DropSystem nemesis guaranteed reward bypasses dropChance and MF") {
  TestSetupScope base;
  ClosureTestScope scope;
  MaterialRegistry::Get().LoadMaterials("assets/data/materials.json");

  entt::registry registry;
  // 极高 MF 与 dropRateBonus，且 dropChance=0.0，验证保底 2001 材料恰 1 枚且金币仅乘 goldBonus。
  auto player = CreateBasicPlayer(registry, 50.0f, 0.5f);
  NightmareRuntimeSnapshot snap;
  snap.isActive = true;
  snap.dropRateBonus = 2.0f;
  registry.ctx().emplace<NightmareRuntimeSnapshot>(snap);

  auto nemesis = registry.create();
  registry.emplace<EnemyTag>(nemesis);
  registry.emplace<KilledTag>(nemesis, player);
  registry.emplace<Position>(nemesis, 120.0f, 80.0f);
  registry.emplace<EnemyStateComponent>(nemesis, EnemyRace::UNDEAD,
                                        EnemyArchetype::FODDER);
  registry.emplace<EnemyRarityComponent>(nemesis, EnemyRarityComponent::NEMESIS);
  auto &nemComp = registry.emplace<NemesisComponent>(nemesis, FactionType::Undead, 2);
  nemComp.gold_value = 2000;
  registry.emplace<NemesisTag>(nemesis);
  // minRolls/maxRolls 设 0 以隔离宿敌保底分支（不受常规掷骰随机金币污染）。
  registry.emplace<DropTableComponent>(nemesis, 0u, 0.0f, 0, 0);

  DropSystem::update(registry, 25);

  int mat2001Count = 0;
  int mat2001Stacks = 0;
  int goldTotal = 0;
  for (auto [e, item] : registry.view<ItemComponent>().each()) {
    if (item.type == ItemType::Material && item.baseId == 2001u) {
      ++mat2001Count;
      mat2001Stacks += item.quantity;
    }
  }
  for (auto [e, gold] : registry.view<GoldComponent>().each()) {
    goldTotal += gold.amount;
  }

  CHECK(mat2001Count == 1);
  CHECK(mat2001Stacks == 1);
  CHECK(goldTotal == 3000); // 2000 * (1.0f + 0.5f)
}

TEST_CASE("[Unit] GameLoopClosure - DropSystem nightmare dropRateBonus raises dropChance") {
  TestSetupScope base;
  ClosureTestScope scope;

  entt::registry registry;
  auto player = CreateBasicPlayer(registry, 0.0f, 0.0f);
  NightmareRuntimeSnapshot snap;
  snap.isActive = true;
  snap.dropRateBonus = 1.0f;
  registry.ctx().emplace<NightmareRuntimeSnapshot>(snap);

  auto enemy = registry.create();
  registry.emplace<EnemyTag>(enemy);
  registry.emplace<KilledTag>(enemy, player);
  registry.emplace<Position>(enemy, 50.0f, 50.0f);
  // 基础 dropChance=0，但激活梦魇 dropRateBonus=+1.0 后应提升至 1.0 并产出掉落。
  registry.emplace<DropTableComponent>(enemy, 0u, 0.0f, 3, 3);

  DropSystem::update(registry, 10);
  const size_t dropEntities =
      registry.view<ItemComponent>().size() + registry.view<GoldComponent>().size();
  CHECK(dropEntities > 0);
}

TEST_CASE("[Unit] GameLoopClosure - Nemesis single ID increment, completeness, and atomic store flush") {
  TestSetupScope base;
  ClosureTestScope scope;

  const auto tmpPath = std::filesystem::temp_directory_path() /
                       "nmd_closure_nemesis_test.json";
  std::filesystem::remove(tmpPath);
  std::filesystem::path tmpFile = tmpPath;
  tmpFile += ".tmp";
  std::filesystem::remove(tmpFile);

  auto &store = NemesisDataStore::Get();
  store.SetSavePath(tmpPath);

  entt::registry registry;
  auto player = CreateBasicPlayer(registry);
  FactionAggroSystem::Init();
  FactionAggroSystem::Init(); // 幂等
  FactionAggroSystem::Update(registry);
  REQUIRE(registry.all_of<PlayerFactionAggro>(player));

  auto nem1 =
      NemesisGenerator::SpawnNemesis(registry, FactionType::Undead, Position{100.0f, 100.0f});
  REQUIRE(registry.valid(nem1));
  CHECK(registry.all_of<Position, Velocity, Radius, GPUIndex, IDComponent,
                        LocalLevelTag, AttackState, ActiveEffectsComponent,
                        EnemyTag, EnemyStateComponent, CombatStats,
                        HealthComponent, ColorComponent, NemesisComponent,
                        NemesisTag, FactionComponent, DropTableComponent,
                        StatsDirty, EndgameModifierRuntimeComponent>(nem1));
  CHECK(registry.get<GPUIndex>(nem1).index == -1);
  const uint64_t id1 = registry.get<NemesisComponent>(nem1).nemesis_id;
  const auto snap1 = store.GetActiveNemesisSnapshot();
  REQUIRE(snap1.has_value());
  CHECK(snap1->nemesis_id == id1);

  auto nem2 =
      NemesisGenerator::SpawnNemesis(registry, FactionType::Void, Position{140.0f, 120.0f});
  const uint64_t id2 = registry.get<NemesisComponent>(nem2).nemesis_id;
  CHECK(id2 == id1 + 1);

  // 击杀回调仅内存更新与标脏，不直接落盘。
  CombatEvent killEvt;
  killEvt.type = CombatEventType::OnKill;
  killEvt.source = player;
  killEvt.target = nem2;
  CombatEventDispatcher::Dispatch(registry, killEvt);
  const auto afterKill = store.GetActiveNemesisSnapshot();
  REQUIRE(afterKill.has_value());
  CHECK(afterKill->evolution_tier == 2);
  CHECK_FALSE(afterKill->is_active);
  CHECK(store.GetFactionAggro(FactionType::Void) >=
        PlayerFactionAggro::AGGRO_NORMAL);

  // 原子落盘：连续写两次覆盖目标文件，不残留 .tmp，重载字段一致。
  store.FlushPendingSave();
  CHECK(std::filesystem::exists(tmpPath));
  CHECK_FALSE(std::filesystem::exists(tmpFile));

  store.RecordKillAffix(MonsterAffixType::Molten);
  store.FlushPendingSave();
  CHECK(std::filesystem::exists(tmpPath));
  CHECK_FALSE(std::filesystem::exists(tmpFile));

  store.Reset();
  store.Load(tmpPath);
  const auto reloaded = store.GetActiveNemesisSnapshot();
  REQUIRE(reloaded.has_value());
  CHECK(reloaded->nemesis_id == id2);
  CHECK(reloaded->evolution_tier == 2);
  CHECK_FALSE(reloaded->is_active);

  std::filesystem::remove(tmpPath);
  std::filesystem::remove(tmpFile);
}

TEST_CASE("[Unit] GameLoopClosure - B-5 nemesis baseline stats survive recalculation once") {
  TestSetupScope base;
  ClosureTestScope scope;

  entt::registry registry;
  auto nemesis = NemesisGenerator::CreateNemesisEntity(
      registry, FactionType::Undead, {}, Tag::None, Position{0.0f, 0.0f}, 1);
  const auto &nemComp = registry.get<NemesisComponent>(nemesis);
  REQUIRE(nemComp.baseline_captured);

  // 首次 StatsDirty 重算后，宿敌生成时的显式基础属性不得被通用属性管线覆盖。
  StatsSystem::update(registry);
  const auto &firstStats = registry.get<CombatStats>(nemesis);
  CHECK(firstStats.max_health == doctest::Approx(nemComp.base_max_health));
  CHECK(firstStats.armor == doctest::Approx(nemComp.base_armor));
  CHECK(firstStats.attack_speed == doctest::Approx(nemComp.base_attack_speed));
  CHECK(firstStats.move_speed == doctest::Approx(nemComp.base_move_speed));
  CHECK(firstStats.damage_multipliers[0] ==
        doctest::Approx(nemComp.base_damage_multipliers[0]));
  CHECK(registry.get<HealthComponent>(nemesis).max ==
        doctest::Approx(firstStats.max_health));

  // 梦魇激活后重算：基准属性仅叠一次梦魇倍率，重复标脏不得累乘。
  NightmareRuntimeSnapshot snap;
  snap.isActive = true;
  snap.statMultiplier = 1.5f;
  snap.healthMultiplier = 2.0f;
  registry.ctx().emplace<NightmareRuntimeSnapshot>(snap);

  for (int i = 0; i < 3; ++i) {
    registry.emplace_or_replace<StatsDirty>(nemesis);
    StatsSystem::update(registry);
  }
  const auto &nmStats = registry.get<CombatStats>(nemesis);
  CHECK(nmStats.max_health ==
        doctest::Approx(nemComp.base_max_health * snap.healthMultiplier));
  CHECK(nmStats.armor ==
        doctest::Approx(nemComp.base_armor * snap.statMultiplier));
  CHECK(nmStats.attack_speed == doctest::Approx(nemComp.base_attack_speed));
  CHECK(nmStats.move_speed == doctest::Approx(nemComp.base_move_speed));
  CHECK(nmStats.damage_multipliers[0] ==
        doctest::Approx(nemComp.base_damage_multipliers[0]));
  CHECK(registry.get<HealthComponent>(nemesis).max ==
        doctest::Approx(nmStats.max_health));
}

TEST_CASE("[Unit] GameLoopClosure - B-6 DropSystem defers removals during view traversal") {
  TestSetupScope base;
  ClosureTestScope scope;

  entt::registry registry;
  auto player = CreateBasicPlayer(registry);
  std::vector<entt::entity> victims;
  for (int i = 0; i < 10; ++i) {
    auto victim = registry.create();
    registry.emplace<KilledTag>(victim, player);
    registry.emplace<Position>(victim, static_cast<float>(i * 10), 0.0f);
    registry.emplace<DropTableComponent>(victim, 0u, 0.0f, 0, 0);
    victims.push_back(victim);
  }

  // 一帧内移除全部 DropTableComponent，验证遍历期间不会边迭代边移除。
  DropSystem::update(registry, 1);
  for (auto victim : victims) {
    CHECK_FALSE(registry.all_of<DropTableComponent>(victim));
  }
}

TEST_CASE("[Unit] GameLoopClosure - M-14 NemesisDataStore async failure retains dirty and retries") {
  TestSetupScope base;
  ClosureTestScope scope;

  const auto tmpRoot = std::filesystem::temp_directory_path() /
                       "nmd_closure_nemesis_retry_test";
  std::filesystem::remove_all(tmpRoot);
  std::filesystem::create_directories(tmpRoot);

  // 用普通文件占住父目录位置，使原子写稳定失败。
  const auto blocker = tmpRoot / "not_a_directory";
  {
    std::ofstream out(blocker);
    out << "block";
  }
  const auto badPath = blocker / "nemesis.json";
  const auto goodPath = tmpRoot / "nemesis.json";

  auto &store = NemesisDataStore::Get();
  store.Reset();
  store.SetSavePath(badPath);
  store.SetFactionAggro(FactionType::Undead, 42.0f);

  tf::Executor executor(1);
  store.BindExecutor(&executor);
  std::this_thread::sleep_for(
      std::chrono::milliseconds(NemesisDataStore::kDebounceMs + 50));
  store.MaybeFlushAsync();
  store.FlushPendingSave(); // 等待异步任务并再次验证失败路径重试，dirty 必须仍保留
  CHECK_FALSE(std::filesystem::exists(badPath));

  store.SetSavePath(goodPath);
  store.FlushPendingSave();
  CHECK(std::filesystem::exists(goodPath));

  store.BindExecutor(nullptr);
  store.Reset();
  store.Load(goodPath);
  CHECK(store.GetFactionAggro(FactionType::Undead) == doctest::Approx(42.0f));

  store.Reset();
  std::filesystem::remove_all(tmpRoot);
}

TEST_CASE("[Unit] GameLoopClosure - H-11 leaderboard atomic save and load roundtrip") {
  TestSetupScope base;
  ClosureTestScope scope;

  const auto tmpRoot = std::filesystem::temp_directory_path() /
                       "nmd_closure_leaderboard_test";
  std::filesystem::remove_all(tmpRoot);
  std::filesystem::create_directories(tmpRoot);
  const auto boardPath = tmpRoot / "leaderboard.json";
  auto tmpPath = boardPath;
  tmpPath += ".tmp";

  auto &board = LeaderboardSystem::Get();
  board.clear();
  board.addEntry(LeaderboardEntry{"低层", 3u, 900.0f, 15u, 1});
  board.addEntry(LeaderboardEntry{"高层", 8u, 1500.0f, 35u, 2});
  CHECK(board.save(boardPath.string()));
  CHECK(std::filesystem::exists(boardPath));
  CHECK_FALSE(std::filesystem::exists(tmpPath));

  board.clear();
  CHECK(board.size() == 0);
  CHECK(board.load(boardPath.string()));
  REQUIRE(board.size() == 2);
  CHECK(board.getAllEntries()[0].highest_floor == 8u);
  CHECK(board.getAllEntries()[0].player_name == "高层");
  CHECK(board.getAllEntries()[1].highest_floor == 3u);

  board.clear();
  std::filesystem::remove_all(tmpRoot);
}

TEST_CASE("[Unit] GameLoopClosure - H-8/H-12 nightmare entry, target level and transient reset") {
  TestSetupScope base;
  ClosureTestScope scope;

  entt::registry registry;
  auto player = CreateBasicPlayer(registry);
  registry.get<PlayerStats>(player).level = 30;

  auto &corruption = CorruptionSystem::Get();
  corruption.reset();
  CHECK(ResolveNightmareTargetLevel(registry, 10u) == 40u);
  CHECK(ResolveNightmareTargetLevel(registry, 0u) == 31u);

  // 进入梦魇前清空活跃裂隙实例，并把目标等级切到玩家等级 + 层数。
  auto &rift = registry.ctx().emplace<ActiveDimensionalState>();
  rift.isActive = true;
  rift.selectedBaseLevel = 7;
  rift.difficultyScore = 65;
  CHECK(StartNightmareRun(registry, nullptr, 10u));
  CHECK(corruption.isActive());
  CHECK(corruption.getCurrentFloor() == 10u);
  CHECK(corruption.isBossFloor());
  CHECK_FALSE(rift.isActive);
  CHECK(rift.selectedBaseLevel == 1);
  REQUIRE(registry.ctx().find<NightmareRuntimeSnapshot>() != nullptr);
  CHECK(registry.ctx().get<NightmareRuntimeSnapshot>().isActive);
  CHECK(registry.ctx().get<NightmareRuntimeSnapshot>().currentFloor == 10u);
  CHECK(registry.ctx().get<NightmareRuntimeSnapshot>().isBossFloor);

  // 活跃局再次启动不得静默重置进度。
  CHECK_FALSE(StartNightmareRun(registry, nullptr, 1u));
  CHECK(corruption.getCurrentFloor() == 10u);

  // 新局/读档复位：清理瞬态标记、裂隙与待结算，不残留上一局状态。
  corruption.recordHighestFloor();
  auto marker = registry.create();
  registry.emplace<PendingNightmareFloorTag>(marker);
  registry.emplace<PendingDimensionalGateTag>(marker);
  registry.emplace<PendingSceneTransition>(marker);
  registry.ctx().emplace<PendingDeathSettlement>();
  registry.ctx().emplace<GameplayNoticeState>();
  registry.ctx().emplace<RiftCompletionPromptState>().isPending = true;

  SharedContext ctx;
  ctx.registry = &registry;
  ResetTransientRunState(ctx, true);
  CHECK_FALSE(corruption.isActive());
  CHECK(corruption.getHighestFloor() == 0u);
  CHECK_FALSE(registry.ctx().get<ActiveDimensionalState>().isActive);
  CHECK_FALSE(registry.ctx().get<RiftCompletionPromptState>().isPending);
  CHECK(registry.ctx().find<PendingDeathSettlement>() == nullptr);
  CHECK(registry.ctx().find<GameplayNoticeState>() == nullptr);
  CHECK_FALSE(registry.all_of<PendingNightmareFloorTag>(marker));
  CHECK_FALSE(registry.all_of<PendingDimensionalGateTag>(marker));
  CHECK_FALSE(registry.all_of<PendingSceneTransition>(marker));

  // 继续读档保留最高层与用户所选裂隙基础等级，仅清理当前局运行态。
  corruption.startRun(4u);
  corruption.recordHighestFloor();
  registry.ctx().get<ActiveDimensionalState>().selectedBaseLevel = 9;
  ResetTransientRunState(ctx, false);
  CHECK_FALSE(corruption.isActive());
  CHECK(corruption.getHighestFloor() == 4u);
  CHECK(registry.ctx().get<ActiveDimensionalState>().selectedBaseLevel == 9);
}

TEST_CASE("[Unit] GameLoopClosure - M-12 pending death settlement consumed exactly once") {
  TestSetupScope base;
  ClosureTestScope scope;

  entt::registry registry;
  PendingDeathSettlement settlement;
  settlement.wasNightmare = false;
  registry.ctx().emplace<PendingDeathSettlement>(settlement);

  CHECK(ConsumePendingDeathSettlement(registry));
  CHECK(registry.ctx().find<PendingDeathSettlement>() == nullptr);
  CHECK_FALSE(ConsumePendingDeathSettlement(registry));
}

TEST_CASE("[Unit] GameLoopClosure - H-9 next-floor preview and corruption bucket peak") {
  TestSetupScope base;
  ClosureTestScope scope;

  auto &corruption = CorruptionSystem::Get();
  corruption.reset();
  corruption.startRun(9u);
  const NightmareFloorPreview preview = BuildNightmareFloorPreview(10u);
  CHECK(preview.floor == 10u);
  CHECK(preview.corruption == 9u * CorruptionSystem::kCorruptionPerFloor);
  CHECK(preview.isBossFloor);
  CHECK_FALSE(BuildNightmareFloorPreview(9u).isBossFloor);
  CHECK(preview.statMultiplier ==
        doctest::Approx(CorruptionSystem::calculateStatMultiplierAt(
            10u, preview.corruption)));
  CHECK(preview.healthMultiplier ==
        doctest::Approx(CorruptionSystem::calculateHealthMultiplierAt(
            10u, preview.corruption)));
  CHECK(preview.dropRateBonus ==
        doctest::Approx(CorruptionSystem::calculateDropRateBonusAt(preview.corruption)));
  CHECK(preview.xpMultiplier ==
        doctest::Approx(CorruptionSystem::calculateXPMultiplierAt(10u, preview.corruption)));
  CHECK(preview.doubleT7Chance ==
        doctest::Approx(CorruptionSystem::calculateDoubleT7ChanceAt(preview.corruption)));

  // 峰值只在完整桶结算时刷新，半桶样本不会立即抬高峰值。
  corruption.resetRun();
  corruption.startRun(1u);
  corruption.recordDamageSample(100.0f);
  CHECK(corruption.getPeakDPS() == doctest::Approx(0.0f));
  CHECK_FALSE(corruption.advanceDpsWindow(0.125f));
  CHECK(corruption.getPeakDPS() == doctest::Approx(0.0f));
  CHECK(corruption.advanceDpsWindow(0.125f));
  CHECK(corruption.getPeakDPS() ==
        doctest::Approx(100.0f / CorruptionSystem::kDpsWindowSeconds));

  // fromJson 以 currentFloor > 0 为唯一 active 权威，忽略过期的 active 字段。
  corruption.fromJson({{"active", true}, {"currentFloor", 0u},
                       {"corruption", 50u}, {"highestFloor", 2u},
                       {"peakDPS", 999.0f}});
  CHECK_FALSE(corruption.isActive());
  CHECK(corruption.getCorruption() == 0u);
  CHECK(corruption.getPeakDPS() == doctest::Approx(0.0f));
  corruption.fromJson({{"active", false}, {"currentFloor", 3u},
                       {"corruption", 10u}, {"highestFloor", 5u},
                       {"peakDPS", 123.0f}});
  CHECK(corruption.isActive());
  CHECK(corruption.getCorruption() == 10u);
  CHECK(corruption.getHighestFloor() == 5u);
  CHECK(corruption.getPeakDPS() == doctest::Approx(123.0f));
  corruption.reset();
}

TEST_CASE("[Unit] GameLoopClosure - H-10 nemesis spawn and defeat write HUD notices") {
  TestSetupScope base;
  ClosureTestScope scope;

  entt::registry registry;
  auto player = CreateBasicPlayer(registry);
  FactionAggroSystem::Init();

  auto nemesis = NemesisGenerator::SpawnNemesis(
      registry, FactionType::Undead, Position{100.0f, 100.0f});
  REQUIRE(registry.valid(nemesis));
  const auto *spawnNotice = registry.ctx().find<GameplayNoticeState>();
  REQUIRE(spawnNotice != nullptr);
  CHECK(spawnNotice->text.find("宿敌现身") != std::string::npos);
  CHECK(spawnNotice->remaining > 0.0f);

  CombatEvent killEvt;
  killEvt.type = CombatEventType::OnKill;
  killEvt.source = player;
  killEvt.target = nemesis;
  CombatEventDispatcher::Dispatch(registry, killEvt);
  const auto *defeatNotice = registry.ctx().find<GameplayNoticeState>();
  REQUIRE(defeatNotice != nullptr);
  CHECK(defeatNotice->text.find("宿敌已被击败") != std::string::npos);
  CHECK(defeatNotice->remaining > 0.0f);
}

TEST_CASE("[Unit] GameLoopClosure - M-12 regular rift resonance hp multiplier regression") {
  TestSetupScope base;
  ClosureTestScope scope;

  BiomeRegistry::Get().LoadFromJSON("assets/data/biomes.json");
  MapSystem mapSystem;
  EnemySpawnSystem spawnSystem;

  ActiveDimensionalState state;
  state.isActive = true;
  state.selectedBaseLevel = 5;
  state.currentDepth = 2;
  state.resonance.totalEnemyDensity = 1.0f;
  state.resonance.totalDropRate = 1.0f;
  state.resonance.totalLevelMod = 0;
  state.explicitAffixes.push_back(MapAffix{
      MapAffixType::Enemy_ExtraHealth, MapAffixCategory::Debuff, 0.5f, 1});

  spawnSystem.initData(64, 64, 1, mapSystem, BiomeID::Town, &state);
  // 显式词缀 +50%，深度 2 再乘 1.10。
  CHECK(spawnSystem.GetResonanceHpMultiplier() == doctest::Approx(1.5f * 1.10f));
}

} // namespace NoMoreDay
