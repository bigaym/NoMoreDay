# NoMoreDay 游戏闭环完善实施计划（Game Loop Closure Plan）

- **对应设计**：[2026-12-19-game-loop-closure-design.md](file:///D:/PRJ/NoMoreDay/docs/designs/2026-12-19-game-loop-closure-design.md)
- **日期**：2026-12-19（已融合两轮审查意见与 D-1、D-3、D-4、D-5 决议；D-2 延后）
- **交付节奏**：分 Wave 1（战斗与终局闭环）与 Wave 2（传家宝、成就、排行榜与 UI 闭环）两波推进，每波独立构建、预检与测试验收。
- **决策记录**：设计 §6 的 D-1、D-3、D-4、D-5 已定稿并回填至各任务与 §6 决策摘要；D-2 延后（仅保留最小防回归护栏）。

---

## 1. 实施思路与架构原理

### 1.1 严守 M4 模块依赖单向性

| 层/模块 | 职责 | 硬约束 |
|---|---|---|
| `NoMoreDayGameFoundation` | `EndgameModifierIds`、固定容量 `EndgameModifierRuntimeComponent`、纯函数 `EndgameModifierMounting`、`WorldState.hpp` 新增 `NightmareRuntimeSnapshot` / `PendingNightmareFloorTag` / `PendingDeathSettlement` | 不依赖任何 game system 层 |
| `NoMoreDayGameWorld`（`EnemySpawnSystem` 等） | 敌人生成、阵营组件、终局挂载、Boss 保底 | 不得依赖 `NoMoreDayGameCombat`；不得 include States |
| `NoMoreDayGameCombat`（`CombatSystem`、`EndgameModifierContract`） | 战斗与死亡写 `PendingDeathSettlement`；终局合同读取固定容量组件 | **不得** include/调用 `LeaderboardSystem` 或 States 头文件 |
| `NoMoreDayGameNemesis`（`NemesisGenerator`、`FactionAggroSystem`、`NemesisDataStore`） | 宿敌生成/仇恨/进化；只读 foundation 常量与挂载辅助 | 不得反向依赖 Combat/States |
| `NoMoreDayGameItem` / Skill | `DropSystem`（`src/game/systems/item/DropSystem.cpp`）、`XPAwardingSystem`、`StatSourceContributor` 只读 `registry.ctx()` 的 `NightmareRuntimeSnapshot` 与挂载数据 | 禁止 include `CorruptionSystem` 或 States |
| `NoMoreDayGameStates`（顶层） | 编排 `CorruptionSystem`、`FactionAggroSystem`、`NightmareFloorState`、`LeaderboardSystem`、`HeirloomVaultState`、`SaveManager` | `CMakeLists.txt` 显式链接 `NoMoreDayGameNemesis` |

### 1.2 数据流与权威所有权

1. **传送门单一所有权**：`LevelManager::spawnLevelEntities()` 统一生成全部 `STAIRS_DOWN` 传送门（Town=`DimensionalGate`，非 Town=`NextLevel`）；删除 `SceneManager::ApplyLoadedLevel()` 中二次遍历 `STAIRS_DOWN` 生成 `PortalComponent` 的循环，仅保留出生点定位与上下文同步。
2. **无尽梦魇驱动流**：
   - 入口（城镇维度之门弹窗 / 裂隙通关弹窗）-> 状态层 `StartNightmareRun`：`ClearRiftInstanceData` -> `CorruptionSystem::Get().startRun(1)` -> `SyncNightmareContext(registry)` -> `SceneManager::RequestTransition(PickNightmareBiome(currentFloor), targetLevel, Start)`。
   - 非城镇地图触碰 `NextLevel` -> `PortalSystem` 检测 `NightmareRuntimeSnapshot.isActive` -> 玩家挂 `PendingNightmareFloorTag` -> `GameplayState` 消费并 `PushState<NightmareFloorState>()`（模态）。
   - `NightmareFloorState` 确认推进 -> `advanceFloor()`（只改楼层/腐化）-> `SyncNightmareContext` -> 在玩家实体写 `PendingSceneTransition(PickNightmareBiome(floor), targetLevel, Start)` -> `PopState()`；下一层 `GameplayState::OnEnter` 加载成功后 `recordHighestFloor()` + `SyncNightmareContext`。
   - `NightmareFloorState` ESC 放弃 或 `CombatSystem` 玩家死亡 -> 结算写入 `LeaderboardSystem` + `save()` -> `CorruptionSystem::Get().resetRun()`（保留 `highestFloor`）-> `SyncNightmareContext` -> 回城。死亡路径由 `CombatSystem` 写 `PendingDeathSettlement`，`GameplayState::OnUpdate` 最前端消费，确保 `CombatSystem` 不接触排行榜。
3. **宿敌驱动流**：
   - `EnemySpawnSystem::spawnEnemy` 按 `EnemyRace` 映射挂载 `FactionComponent`（全部非木桩）。
   - `GameplayState::OnEnter/OnExit` 管理 `FactionAggroSystem::Init/Shutdown`（`Init` 在 `Game.cpp:260` dispatcher 初始化之后；`Game::cleanup` 幂等兜底 `Shutdown`）。
   - `CombatEventDispatcher::OnKill` -> `FactionAggroSystem::OnKillHandler`：仅锁内更新 `NemesisDataStore` 仇恨/进化并置 dirty，无 IO、无实体增删。
   - `GameplayState::OnUpdate` 在非城镇、无活跃 `NemesisTag` 时安全点执行：`FactionAggroSystem::Update(registry)`（保证 `PlayerFactionAggro` 不在遍历中 emplace）-> `ShouldSpawnNemesis` -> 260–420px 环形有界搜索可行走点 -> `NemesisGenerator::SpawnNemesisIfReady` -> 成功后 `ConsumeNemesisTrigger`；失败不消费、下帧重试。
   - 异步单飞持久化：dirty 去抖 1s，worker 锁内拷快照、锁外序列化并原子写 `saves/nemesis.json.tmp` -> rename；回城与 `Game::shutdown()` 强制 flush。
4. **终局合同挂载流**：
   - `foundation/components/EndgameModifierMounting.hpp` 提供纯函数规则（维度裂隙词缀/难度、梦魇腐化/层数、宿敌进化阶数），`EnemySpawnSystem` 与 `NemesisGenerator` 共用，避免规则重复。
   - `EnemySpawnSystem` 生成敌人时依据 `ActiveDimensionalState` 与 `NightmareRuntimeSnapshot` 挂载；`NemesisGenerator::CreateNemesisEntity` 为宿敌挂载兜底 + 进化阶数匹配的合同。
   - `Game::init()` 显式调用 `EndgameModifierRegistry::Get().LoadFromFile("assets/data/endgame_modifier_contracts.json")`，失败则 `LOG_CRITICAL` + 抛异常阻断启动（D-3）；`GameplayState::OnEnter()` 幂等调用 `EnsureLoaded()` 预热，底层保留 `LoadBuiltins()` + `IsLoadedFromFile()` 供纯单元测试。
5. **腐化倍率单点权威（D-2 防回归护栏）**：
   - `EnemySpawnSystem` 现状没有腐化 HP/伤害/护甲乘法，**不新增**腐化乘法，仅保留既有 `m_resonanceMods`（初始化与生成时对 `minDamage`/`maxDamage`/`maxHealth`/速度的应用）不变；共鸣/词缀与 Buff 统一抽象延后至技能框架专题。
   - `ContributeAttributeStats(entt::registry&, entt::entity)`（`src/game/systems/skill/StatSourceContributor.cpp:616`，注册于 `:1350`）**仅在 `NightmareRuntimeSnapshot.isActive == true` 时**，在敌方分支终值写入 `CombatStats` 前应用腐化倍率一次：`MaxHealth` 乘 `healthMultiplier`，`min_weapon_damage`/`max_weapon_damage` 与 `Armor` 乘 `statMultiplier`；不得同时修改 `EnemySpawnSystem` 生成值以免双重相乘。
   - `StatsSystem::update` 的 `Recalculate` 后**仅在 `NightmareRuntimeSnapshot.isActive == true` 时**对 `EnemyTag + CombatStats + HealthComponent` 实体同步 `HealthComponent.max = stats.max_health` 并按比例夹取 `HealthComponent.current`；常规裂隙不触发回写以免覆盖 `m_resonanceMods.hpMultiplier`。
   - `XPAwardingSystem::update` 乘 `xpMultiplier`；`DropSystem::update` 对 pending 掉落先 `dropChance = clamp(dropChance + dropRateBonus, 0, 1)`，再 `magicFind += dropRateBonus`。
   - 峰值 DPS：固定环形桶（8 × 0.25s = 2.0s）零堆分配；每完成一桶 `recordPeakDPS(窗口累计 / 2.0f)`。
6. **Wave 2 传家宝与元进度流（D-1 方案 A 已定稿）**：
   - 城镇祭坛交互 -> 封存 Rare+ 装备（消耗原件，禁止封存激活传家宝副本）并写入 `ItemStorageService` + Section 9 模板元数据（不含 `is_active_this_run`）-> 触发全局档异步保存（dirty mask 含 `HeirloomVault`）；祭坛移除需二次确认销毁。
   - `MainMenuState` NEW GAME 且宝库非空 -> 模态 `HeirloomVaultState(Selection)` -> 选定/跳过写入 `SharedContext` 待发放字段 -> `GameplayState::InitializeEntities()` 一次性发放带 `HeirloomComponent{is_active_this_run=true}` 的副本（保留宝库原件）并清空字段。
   - `InventorySystem::equipItem` 对 `is_active_this_run == true` 的传家宝豁免等级 + 单角色 1 件上限；`is_active_this_run` 随角色存档持久化、角色终身有效，禁再次封存/进共享仓；`StatSourceContributor` 装备聚合时应用 `HeirloomScaling`（仅重算时一次）。
   - `Game::init` 加载/注册成就与排行榜并设 Toast 回调；事件钩子更新进度/解锁；`Game::shutdown` 保存并解绑回调。
7. **全局档加载顺序与存档归属**：`Game::init` 必须先向 `registry.ctx()` 注入 `SharedContext`（当前 `:323-327`）再执行 `SaveManager::loadGlobal`（当前 `:314`），`loadGlobal` 经 `SharedContext` 获取 `ItemStorageService` 并恢复 `SharedStash` 与 `HeirloomVault`（槽位+模板元数据）。`saveGlobalAsync` 快照必须显式复制 `SharedStash` 与 `HeirloomVault` 槽位/模板元数据/被引用 `ItemInstances`/`ItemSideTables`（不能只调用 `restoreSharedStashFrom`），并将 `ContainerDirtyFlags::HeirloomVault` 纳入全局 dirty mask 与 markClean；角色档 `charDirtyMask` 排除 `HeirloomVault`，`loadCharacter` 保留活体宝库（详见设计 §3.5）。

---

## 2. 关键接口与伪代码

### 2.1 Foundation 契约扩展

```cpp
// src/game/foundation/components/EndgameModifiers.hpp
namespace NoMoreDay::systems::EndgameModifierIds {
  inline constexpr uint32_t ExtraDamage = 1001u;
  inline constexpr uint32_t ResistanceRend = 1002u;
  inline constexpr uint32_t AilmentAmplification = 1003u;
  inline constexpr uint32_t ArmorBreaker = 1004u;
  inline constexpr uint32_t EnduringWard = 1005u;
}

struct EndgameModifierRuntimeComponent {
  static constexpr uint8_t kCapacity = 8;
  std::array<uint32_t, kCapacity> outgoing_modifier_ids{};
  std::array<uint32_t, kCapacity> incoming_modifier_ids{};
  uint8_t outgoing_count = 0;
  uint8_t incoming_count = 0;

  bool AddOutgoing(uint32_t id); // 去重；满则忽略并返回 false
  bool AddIncoming(uint32_t id);
  std::span<const uint32_t> Outgoing() const;
  std::span<const uint32_t> Incoming() const;
};

// src/game/foundation/components/WorldState.hpp
struct PendingNightmareFloorTag {};
struct PendingDeathSettlement {
  bool pending = false;
  uint32_t floor = 0;
  uint32_t corruption = 0;
  float peakDps = 0.0f;
};
struct NightmareRuntimeSnapshot {
  bool isActive = false;
  uint32_t currentFloor = 0;
  uint32_t corruption = 0;
  float peakDps = 0.0f;
  float statMultiplier = 1.0f;
  float healthMultiplier = 1.0f;
  float dropRateBonus = 0.0f;
  float xpMultiplier = 1.0f;
  float doubleT7Chance = 0.0f;
  bool isBossFloor = false;
};
```

### 2.2 CorruptionSystem 与快照同步（States 层）

```cpp
// CorruptionSystem.hpp（保留现有倍率公式与计算函数）
bool isActive() const { return m_currentFloor > 0; }

void startRun(uint32_t startFloor = 1) {
  if (isActive()) return;              // 已激活不得静默重置
  m_currentFloor = startFloor;
  m_corruption = (startFloor - 1) * kCorruptionPerFloor;
  m_peakDPS = 0.0f;                    // 保留 m_highestFloor
}

void resetRun() {
  m_currentFloor = 0;
  m_corruption = 0;
  m_peakDPS = 0.0f;                    // 保留 m_highestFloor
}

void advanceFloor() {
  ++m_currentFloor;
  m_corruption = (m_currentFloor - 1) * kCorruptionPerFloor; // 不更新 highestFloor
}

// 状态层辅助：写入 registry.ctx() 的 NightmareRuntimeSnapshot
void SyncNightmareContext(entt::registry& reg) {
  auto& c = CorruptionSystem::Get();
  auto& s = reg.ctx().get_or_emplace<NightmareRuntimeSnapshot>();
  s.isActive = c.isActive();
  s.currentFloor = c.getCurrentFloor();
  s.corruption = c.getCorruption();
  s.peakDps = c.getPeakDPS();
  s.statMultiplier = c.calculateStatMultiplier();
  s.healthMultiplier = c.calculateHealthMultiplier();
  s.dropRateBonus = c.calculateDropRateBonus();
  s.xpMultiplier = c.calculateXPMultiplier();
  s.doubleT7Chance = c.calculateDoubleT7Chance(); // CorruptionSystem.hpp:72
  s.isBossFloor = c.isBossFloor();
}
```

### 2.3 无尽梦魇层间推进、放弃与死亡结算

```cpp
// 生态池（全部为现有 BiomeID，禁止 VoidRift）
BiomeID PickNightmareBiome(uint32_t floor) {
  static constexpr BiomeID kPool[] = {
    BiomeID::Cave, BiomeID::SunPrairie, BiomeID::IceTundra, BiomeID::CrimsonWaste,
    BiomeID::DustSea, BiomeID::VoidFlats, BiomeID::EmeraldWet, BiomeID::AshPlain
  };
  return kPool[(floor - 1) % std::size(kPool)];
}

// NightmareFloorState::confirmAdvance()（模态状态）
auto& c = CorruptionSystem::Get();
c.advanceFloor();
SyncNightmareContext(*m_context->registry);
const uint32_t nextFloor = c.getCurrentFloor();
emplace PendingSceneTransition(player,
    PickNightmareBiome(nextFloor), max(playerLevel, 1u) + nextFloor, EntranceId::Start);
m_stateManager->PopState();
// recordHighestFloor() 延后到下一层加载成功后的 GameplayState::OnEnter()

// NightmareFloorState::abandonAndReturnTown()
if (CorruptionSystem::Get().isActive()) {
  RecordNightmareLeaderboardEntry(registry, SnapshotNightmare(registry)); // addEntry + save()
  CorruptionSystem::Get().resetRun();
  SyncNightmareContext(registry);
}
emplace PendingSceneTransition(player, BiomeID::Town, 1, EntranceId::Start, /*clearOrigin=*/true);
m_stateManager->PopState();

// CombatSystem（L2）玩家死亡：只写 foundation 数据与既有回城过渡
registry.ctx().get_or_emplace<PendingDeathSettlement>() = {
  .pending = true,
  .floor = snap.currentFloor,
  .corruption = snap.corruption,
  .peakDps = snap.peakDps,
};
emplace PendingSceneTransition(player, BiomeID::Town, 1, EntranceId::Start, /*clearOrigin=*/true);

// GameplayState::OnUpdate() 最前端（早于 PendingSceneTransition 消费）
void ConsumePendingDeathSettlement(entt::registry& reg) {
  auto& d = reg.ctx().get_or_emplace<PendingDeathSettlement>();
  if (!d.pending) return;
  const auto snap = reg.ctx().get<NightmareRuntimeSnapshot>();
  if (snap.isActive) {
    auto& lb = LeaderboardSystem::Get();
    lb.addEntry(MakeLeaderboardEntry(reg, d.floor, d.peakDps, d.corruption));
    lb.save();
    CorruptionSystem::Get().resetRun();
    SyncNightmareContext(reg);
    SetHudDeathNotification(reg, d); // 供 HUD 显示
  }
  d.pending = false; // 保证每次死亡仅结算一次
}
```

### 2.4 传送门修复

```cpp
// SceneManager::ApplyLoadedLevel()：删除以下重复生成逻辑（仅保留出生点定位/上下文同步）
// for (each STAIRS_DOWN tile) registry.emplace<PortalComponent>(e, PortalType::Dungeon, ...);

// LevelManager::spawnLevelEntities()：唯一权威
if (biomeId == BiomeID::Town)
  CreatePortal(registry, PortalType::DimensionalGate, nextBiome, pos);
else
  CreatePortal(registry, PortalType::NextLevel, BiomeID::Town, pos);
```

### 2.5 宿敌安全触发、ID 修复与异步持久化

```cpp
// GameplayState::OnEnter()：FactionAggroSystem::Init(); EndgameModifierRegistry::Get().EnsureLoaded();
// GameplayState::OnExit()：FactionAggroSystem::Shutdown();
// Game.cpp:cleanup()：FactionAggroSystem::Shutdown()（幂等，位于 dispatcher 销毁前）

// GameplayState::OnUpdate()（非城镇、无活跃宿敌时）
FactionAggroSystem::Update(registry); // 仅收集缺组件的玩家后再挂载，无视图内 emplace
FactionType faction{};
if (registry.view<NemesisTag>().empty() && FactionAggroSystem::ShouldSpawnNemesis(registry, faction)) {
  Position spawn{};
  if (FindSafeSpawnPoint(registry, playerPos, 260.0f, 420.0f, spawn)) { // 12 角度 × 5 半径，有界
    if (NemesisGenerator::SpawnNemesisIfReady(registry, spawn)) {
      FactionAggroSystem::ConsumeNemesisTrigger(registry, faction); // 成功才消费
    }
  }
}

// NemesisGenerator::SpawnNemesis：复用实体 ID，禁止二次 GenerateNemesisId()
entt::entity e = CreateNemesisEntity(registry, faction, affixes, resistances, spawnPos, evolution_tier);
const auto& comp = registry.get<NemesisComponent>(e);
NemesisData data{
  .nemesis_id = comp.nemesis_id,
  .faction = faction,
  .affixes = affixes,
  .resistances = resistances,
  .evolution_tier = evolution_tier,
  .display_name = comp.display_name,
  .is_active = true,
};
store.SetActiveNemesisLocked(data);

// FactionAggroSystem::OnKillHandler（主线程、dispatcher shared_lock 内）
void FactionAggroSystem::OnKillHandler(entt::registry& reg, const CombatEvent& ev) {
  std::lock_guard lock(store.Mutex());
  // 锁内仅内存更新：阵营仇恨 += 值；若目标带 NemesisTag -> store.EvolveActiveNemesisLocked()
  // 不写文件、不创建/销毁实体；更新后 store.MarkDirty()
}

// NemesisDataStore 异步保存（Taskflow executor，单飞）
if (dirty && !saveInFlight) {
  saveInFlight = true;
  executor::Post([this, snapshot = CopySnapshotLocked()] {
    WriteJsonAtomic("saves/nemesis.json", snapshot); // 锁外序列化 + .tmp + rename
    OnSaveFinished();                                 // 清 in-flight；若期间又 dirty 则再次调度（1s 去抖）
  });
}
// 回城、Game::shutdown()：FlushNemesisNow() 等待 in-flight 并同步保存
```

### 2.6 终局合同挂载辅助（foundation 纯函数）

```cpp
// src/game/foundation/components/EndgameModifierMounting.hpp
void MountDimensionalModifiers(EndgameModifierRuntimeComponent& rt,
                               bool armorShred, bool resistReduction, bool envElement,
                               float difficultyScore, bool isEliteOrBoss);
void MountNightmareModifiers(EndgameModifierRuntimeComponent& rt,
                             uint32_t currentFloor, uint32_t corruption,
                             bool isEliteOrBoss);
void MountNemesisModifiers(EndgameModifierRuntimeComponent& rt, uint32_t evolutionTier);

// 使用处（EnemySpawnSystem / NemesisGenerator）
EndgameModifierRuntimeComponent rt;
MountDimensionalModifiers(rt, ...);
MountNightmareModifiers(rt, ...);
if (rt.HasAny()) registry.emplace_or_replace<EndgameModifierRuntimeComponent>(entity, rt);
```

### 2.7 Wave 2 传家宝缩放与持久化（D-1 方案 A 已定稿）

```cpp
// StatSourceContributor 装备聚合（仅 StatsDirty 重算时）
float heirloomScale = 1.0f;
if (const auto* hc = registry.try_get<HeirloomComponent>(eItem);
    hc && hc->is_active_this_run) { // 角色终身有效，随角色存档持久化
  heirloomScale = HeirloomScaling::calculateScalingFactor(playerLevel, hc->original_level_requirement);
  // item.attack/defense 与数值型 implicits/affixes 的 value 乘 heirloomScale
  // 跳过 +技能等级、TitanGrip 等非数值/特殊词缀
}

// SaveManager：loadGlobal 经 SharedContext 获取 ItemStorageService，恢复 SharedStash 与
// HeirloomVault 槽位+模板元数据（Section 9 v5）；Game::init 先注入 SharedContext 再 loadGlobal；
// saveGlobalAsync 快照显式复制 SharedStash 与 HeirloomVault 槽位/元数据/引用 Instances/SideTables，
// 全局 dirty mask 纳入 ContainerDirtyFlags::HeirloomVault（角色档 charDirtyMask 排除 HeirloomVault，
// loadCharacter 保留活体宝库）；方案 A 下 Section 9 仅保存账号级槽位+模板元数据，不保存
// is_active_this_run（该字段存于 ItemSideTableData，随角色实例存档持久化）。
```

---

## 3. 原子任务拆分

### Wave 1：战斗与终局闭环

- [x] **W1-T0 性能基线与测试命名约定（D-4 两层门禁）**
  - 在 W1 代码改动前，按 D-4 场景（200 敌人、3600 逻辑帧等效 60s@60fps、无 sleep，同机预热后取 3 次中位数）采集改动前基线并记录到 `docs/dev-log.md`。
  - 明确 0 堆分配断言的检测方式（全局 new/delete 计数或分配钩子）与覆盖边界：覆盖敌方重算、掉落入队/处理、仇恨击杀回调、终局合同解析、DPS 环形桶、成就进度更新；`SpawnBiomeMaterialBonus`/`FragmentDropSystem` 等实体生成与名称字符串排除并记录原因；W1-T4 替换后的 `DropSystem` 固定环形队列纳入覆盖。
  - 在 `tests/CMakeLists.txt` 按现有 `nmd.tests.*` 约定新增命名 CTest：`nmd.tests.closure.Unit`（`[Unit]*GameLoopClosure*`）与 `nmd.tests.closure.Performance`（`[Performance]*GameLoopClosure*` 或独立性能可执行文件，沿用现有 perf 测试注册方式）。
  - 确认 `build-ninja` 为统一构建目录；保留 W1/W2 测试文件命名约定。
- [x] **W1-T1 Foundation 契约与传送门/文案修复**
  - `src/game/foundation/components/EndgameModifiers.hpp`：固定容量 `EndgameModifierRuntimeComponent`（`std::array<uint32_t,8>` + 计数 + 去重添加/span 访问）；在 `src/game/foundation/components/EndgameModifiers.hpp` 定义 `EndgameModifierIds`（`src/game/systems/combat/EndgameModifierContract.hpp` 保留兼容别名）。
  - 新增 `src/game/foundation/components/EndgameModifierMounting.hpp` 纯函数规则；新增 `src/game/foundation/components/WorldState.hpp` 中 `PendingNightmareFloorTag`、`PendingDeathSettlement`、`NightmareRuntimeSnapshot`。
  - `src/game/systems/combat/EndgameModifierContract.cpp` 与 `tests/integration/CombatEndgameLinkerIntegrationTests.cpp` 迁移到固定容量接口。
  - `src/game/application/scene/SceneManager.cpp` 移除重复 `PortalComponent` 生成；核查 `PortalSystem` 注册无重复；修复 `GameplayState_Rift.cpp` 乱码文案。
- [x] **W1-T2 无尽梦魇状态机、入口与层间/死亡结算**
  - 增强 `CorruptionSystem.hpp`：`isActive()`、`startRun(uint32_t=1)`、`resetRun()`、`advanceFloor()` 不更新最高层、保留 `reset()` 测试语义；`PickNightmareBiome` 使用 §2.3 的 8 个现有 `BiomeID`。
  - 新增 `SyncNightmareContext(registry)`（状态层）与在状态变化点调用：入局、推进、`resetRun`、`GameplayState::OnEnter` 加载成功（含 `recordHighestFloor()`）。
  - `GameplayState_Rift.cpp` / `GameplayState.cpp`：城镇维度之门与裂隙通关弹窗支持 `StartNightmareRun`；消费 `PendingNightmareFloorTag` 压入 `NightmareFloorState`；`GameplayState::OnUpdate` 最前端 `ConsumePendingDeathSettlement`（早于场景切换消费）。
  - `PortalSystem.cpp`：非城镇 `NextLevel` 优先检测 `NightmareRuntimeSnapshot.isActive` 并发 `PendingNightmareFloorTag`。
  - 重构 `NightmareFloorState.hpp/.cpp`：模态 `OnUpdate` 返回 `false`；全文本 `UISystem::GetFont()` + `UIRenderer`；下一层预览；继续 -> `advanceFloor` + `Sync` + `PendingSceneTransition` + `PopState`；ESC/按钮 -> 统一结算（`addEntry` + `save` + `resetRun` + `Sync` + 回城 + `PopState`）。
  - `CombatSystem.cpp` 玩家死亡分支改为只写 `PendingDeathSettlement` + 既有回满血蓝/回城过渡，删除对排行榜的直接调用（满足模块边界）。
  - 峰值 DPS：在 `GameplayState`/`CombatHistorySystem` 内实现 8×0.25s 固定环形缓冲并更新 `CorruptionSystem::recordPeakDPS`，开局/重置清零。
- [x] **W1-T3 腐化倍率单点应用、终局挂载与收益接入**
  - `EnemySpawnSystem.cpp`：为所有非木桩敌人按 `EnemyRace` 映射挂载 `FactionComponent`；接入 `MountDimensionalModifiers`/`MountNightmareModifiers` 挂载 `EndgameModifierRuntimeComponent`；Boss 层首怪强制 `BOSS` 且层内仅一次（`m_forcedBossSpawned`，切层重置）；**不新增**腐化 HP/伤害/护甲乘法（现状仅 `m_resonanceMods`，保持其初始化与生成时应用不变；D-2 延后至技能框架专题）。
  - `StatSourceContributor.cpp`：在 `ContributeAttributeStats(entt::registry&, entt::entity)`（`src/game/systems/skill/StatSourceContributor.cpp:616`，注册于 `:1350`）敌方分支**仅在 `NightmareRuntimeSnapshot.isActive == true` 时**，于终值写入 `CombatStats` 前从 ctx 的 `NightmareRuntimeSnapshot` 应用腐化倍率一次：`MaxHealth` 乘 `healthMultiplier`，`min_weapon_damage`/`max_weapon_damage` 与 `Armor` 乘 `statMultiplier`；不得同时改 `EnemySpawnSystem` 生成值造成双重相乘。
  - `StatsSystem.cpp`：`Recalculate` 后**仅在 `NightmareRuntimeSnapshot.isActive == true` 时**对 `EnemyTag + CombatStats + HealthComponent` 实体同步 `health.max = stats.max_health` 并按当前比例夹取 `health.current`（常规裂隙不回写，防止覆盖 `m_resonanceMods.hpMultiplier`）。
  - `XPAwardingSystem.cpp`：快照激活时乘以 `xpMultiplier`；`DropSystem.cpp`：快照激活时 `dropChance = clamp(dropChance + dropRateBonus, 0, 1)` 后 `magicFind += dropRateBonus`。
  - `Game.cpp` / `EndgameModifierContract.hpp/.cpp` / `GameplayState.cpp`：`Game::init()` 显式调用 `EndgameModifierRegistry::Get().LoadFromFile("assets/data/endgame_modifier_contracts.json")`，失败则 `LOG_CRITICAL` + 抛异常阻断启动；`EnsureLoaded()` 保留 `LoadBuiltins()` 回退并新增 `IsLoadedFromFile()` 供纯单元测试（D-3）；`GameplayState::OnEnter()` 幂等调用 `EnsureLoaded()` 预热；核对 `NoMoreDayGameWorld`/`Item`/`Skill` 未引入 Combat/States 头依赖。
- [x] **W1-T4 宿敌全链路、并发安全与持久化**
  - `src/game/application/states/CMakeLists.txt` 链接 `NoMoreDayGameNemesis`。
  - `NemesisGenerator.cpp`：修复双重 `GenerateNemesisId()`（`CreateNemesisEntity` 生成一次，`SpawnNemesis` 复用 `NemesisComponent` 的 `nemesis_id`/`display_name`）；补齐宿敌实体组件清单（`FactionComponent`、`LocalLevelTag`、`Radius`、`GPUIndex(-1)`、`IDComponent`、`AttackState`、`ActiveEffectsComponent`、`DropTableComponent`、`StatsDirty`、`EndgameModifierRuntimeComponent` 等，保留现有 `EnemyTag`/`CombatStats`/`HealthComponent`/`ColorComponent`）。
  - `FactionAggroSystem.cpp`：`Update` 改为“先收集后挂载”不触发遍历中 emplace；`OnKillHandler` 无 IO，通过 `NemesisDataStore` 互斥锁方法更新仇恨/进化/ID 生成并置 dirty；`Init/Shutdown` 幂等，`GameplayState::OnEnter/OnExit` 接入，`Game::cleanup` 在 dispatcher 销毁前兜底 `Shutdown`（`Init` 须在 `Game.cpp:260` `CombatEventDispatcher::Init` 之后）。
  - `GameplayState::OnUpdate` 安全点：无活跃宿敌且 `ShouldSpawnNemesis` 为真时，有界环形/扩展搜索可行走点（260–420px 优先，最远 600px），`SpawnNemesisIfReady` 成功才 `ConsumeNemesisTrigger`；失败保留触发下帧重试；生成后同步 HUD 宿敌提示。
  - `NemesisDataStore`：全部字段经锁访问；新增异步单飞保存（Taskflow executor、1s 去抖、锁内快照/锁外原子写 `saves/nemesis.json.tmp` -> rename）；回城与 `Game::shutdown()` 强制 flush；`Game::init()` 加载 `saves/nemesis.json`。
  - `DropSystem.hpp/.cpp`：`PendingDrop` 入队时快照 `isNemesis` 与 `nemesisGoldValue`（入队即移除 `DropTableComponent` 且每帧最多处理 8 条，不延后查实体）；`s_pendingDrops` 由 `std::queue` 改为固定容量环形缓冲（入队/处理零堆分配，满足 D-4）；宿敌实体带 `DropTableComponent` 走既有 `KilledTag` 活路径，对 `isNemesis` 走独立分支：① 经 `ItemFactory::createMaterial(registry, 2001, 1)` 固定保底 1 枚可入库材料 2001（不经 `SpawnBiomeMaterialBonus`，其 2001 特判会转 `FragmentDropSystem::CreateRandomFragment` 随机地图碎片），不受 `magicFind`/`dropRateBonus` 放大，每次击杀仅一次；② 金币 `nemesisGoldValue * (1.0f + goldBonus)` 仅受 `goldBonus` 影响、不受 `dropChance` 过滤，每次击杀仅一次（不得置于随机 roll 循环内）；③ 删除无调用者的 `DropSystem::GenerateDrops` 声明与实现（D-5）。
- [x] **W1-T5 Wave 1 测试、性能与门禁**
  - 新增 `tests/unit/GameLoopClosureWave1Tests.cpp`（`[Unit]` 标签，名称含 `GameLoopClosure`），覆盖：传送门唯一性与类型、梦魇状态机/快照/生态轮换/Boss 保底、双模式属性护栏（梦魇下腐化单次应用 + `HealthComponent` 同步 + 多次重算不叠加；常规裂隙下不破坏既有 `m_resonanceMods` 血量表现）、XP/掉落加成与 clamp、峰值 DPS 定窗、死亡 `PendingDeathSettlement` 幂等与排行榜写入、宿敌阵营映射/唯一 ID/组件完整/安全触发、`PendingDrop` 入队快照与跨帧处理、保底材料 2001 经 `ItemFactory::createMaterial` 进入 MaterialBank（非 MapFragment）且金币/碎片每次击杀仅一次（不在随机 roll 循环内）、`GenerateDrops` 已移除、固定环形队列入队/处理 0 堆分配、存储加锁与异步刷新、终局挂载规则与解析、`EnsureLoaded()` 的 `IsLoadedFromFile()` 与回退分支（D-3）。
  - 新增/扩展 `tests/performance/GameLoopClosurePerformanceTests.cpp`（`[Performance]` + `GameLoopClosure`）：200 敌人 3600 逻辑帧（等效 60s@60fps，无 sleep），校验热路径 0 堆分配断言（含 `DropSystem` 环形队列入队/处理；实体生成/名称字符串按 W1-T0 边界排除）与绝对 P95/P99 天花板（参考 P95 ≤ 4.0ms、P99 ≤ 6.0ms，按 W1-T0 实测定标），并与 W1-T0 基线做 3 次中位数对比（平均 ≤ +10%、P99 ≤ +15%）（D-4）。
  - 执行 `build.bat`、`python scripts/run_prechecks.py --build-dir build-ninja --force`、`nmd.tests.closure.Unit`、`nmd.tests.closure.Performance`、全量非性能 CI 测试，结果记录到 `docs/dev-log.md`。

### Wave 2：传家宝、成就、排行榜与 UI 闭环

- [x] **W2-T1 传家宝持久化与数据模型（D-1 方案 A 已定稿）**
  - `ItemStorageTypes.hpp` / `ItemStorageService` / `ItemPersistenceCodec`：新增 `HeirloomTemplateMeta`（`tier`、`original_level_requirement`、`created_timestamp`、`display_name`、`original_rarity`）与宝库槽位一并作为唯一权威存储；Section 9 随 `ITEM_STORE_BINARY_VERSION` 递增为 v5，实施阶段进一步升至 v6（Section 9 布局沿用 v5，Section 3 追加快照字段 `has_heirloom_template_snapshot`/`heirloom_template_snapshot` 与 64 位 `persistentInstanceId`，角色实例独立保存完整模板快照，兼容解码 v5/v4 旧档）：布局 `occupied:u32` + 每个占用槽 `(slotIndex:u16, ItemHandle)` + `metaCount:u32` + 每项 `[slotIndex:u16, tier:u8, original_level_requirement:u8, original_rarity:u8, created_timestamp:i64, nameLen:u16, display_name UTF-8]`，**不含** `is_active_this_run`；解码兼容 v4 旧 Section 9（无元数据段，非空槽按物品字段补 `tier=0`/`original_level_requirement=itemLevel`/`original_rarity=rarity`/`created_timestamp=0`/`display_name=item.name`，旧档空宝库）；版本/长度/CRC/越界失败时整份全局档 fail-closed，不部分加载、不写坏原文件。
  - `is_active_this_run` 角色侧载体（不扩 192 字节 `ItemInstance`）：`ItemSideTableData` 新增 `uint8_t heirloom_active_this_run = 0`，同步 `empty()`/`clear()`/`operator==` 与 `ItemStorageService` 移动/交换/拆分复制（`ItemStorageService.cpp` 相关分支）；Section 3 在 v5 的 `granted_active_skill_id` 后追加该字段（`ITEM_STORE_BINARY_VERSION` 4→5，解码兼容 v2–v5，旧档缺省 0）；`SaveManager::ProjectStoredEquipmentItem`/`ProjectEquippedItemsToEcs` 与 `ItemSerialization` 同步还原/写出 `HeirloomComponent` 全部字段（含 `original_level_requirement`/`tier`/`is_active_this_run`）；W2-T2 发放副本时同时写入组件与 side table。
  - 权威与缓存：`ItemStorageService` 新增 `HeirloomTemplateMeta` 存取与 `SealHeirloom`/`RemoveHeirloom` API；新增 `BuildHeirloomVaultView(const ItemStorageService&)` 从权威存储重建 `SharedContext::heirloomVault` 派生只读缓存（合并/移除 `Game::m_heirloomVault` 独立成员或明确仅为缓存，`HeirloomVaultState` 只读），在 `loadGlobal` 成功后及每次封存/移除/发放后调用；禁止直接修改缓存。
  - `SaveManager.cpp`：角色档 `saveCharacterAsync` 的 `charDirtyMask = All & ~(SharedStash | HeirloomVault)`（Section 9/宝库物品/元数据不得进入角色档）；`loadCharacter` 整体替换前保留活体 `SharedStash` 与 `HeirloomVault` 槽位+模板元数据（宝库权威只属于全局档）；`loadGlobal` 恢复 `SharedStash`、`HeirloomVault` 槽位+模板元数据及被引用物品；`saveGlobalAsync` 快照必须显式复制 `SharedStash` 与 `HeirloomVault` 槽位/模板元数据/被引用 `ItemInstances`/`ItemSideTables`（不能只调用 `restoreSharedStashFrom`），dirty mask 纳入 `ContainerDirtyFlags::HeirloomVault` 并验证 markClean/缓存失效；原子 `.tmp` + rename；`Game.cpp` 先注入 `SharedContext` 再 `loadGlobal`，`loadGlobal` 经 `SharedContext` 取得 `ItemStorageService`。
  - 补齐回归测试：`SharedStash` 与宝库的往返/漏写/角色档隔离（角色存读档或 NEW GAME 后活体宝库保留；`saveGlobal` 写出非空宝库与模板元数据；旧 v4 档兼容；损坏/截断 fail-closed 且原文件不变）。
- [x] **W2-T2 城镇祭坛、模态宝库 UI 与新局选择流（D-1 已定稿）**
  - 新增 `HeirloomAltarComponent`，在 `LevelManager::spawnLevelEntities()` Town 分支放置（避开仓库/木桩/训练师）；`GameUiHost` 新增 `NearbyKind::HeirloomAltar` 与按 E 打开管理面板。
  - 重构 `HeirloomVaultState.hpp/.cpp`：模态 `OnUpdate` 返回 `false`；输入移出 `OnRender`（按钮命中在输入处理中）；全文本改用 `UISystem::GetFont()` + `UIRenderer::DrawTextUI`/`DrawTextEx`；实现 `Selection` 与 `Altar` 双模式（选择/跳过/ESC、封存 Rare+ 消耗原件且拒绝激活传家宝副本、**移除二次确认销毁**、回调结果、失效索引处理）。
  - `MainMenuState.cpp`：NEW GAME 且宝库非空 -> `PushState<HeirloomVaultState>(Selection, onComplete)`；结果写入 `SharedContext` 待发放字段（跳过写空选择）；`GameplayState::InitializeEntities()` 一次性发放带 `ItemComponent + HeirloomComponent{is_active_this_run=true} + PersistentTag` 的副本到新角色背包（组件与 `ItemSideTableData::heirloom_active_this_run=1` 双写，保留宝库原件），并清空待发放字段、重建只读宝库缓存。
  - 祭坛封存/移除必须调用 `ItemStorageService::SealHeirloom`/`RemoveHeirloom`（消耗原件、二次确认销毁、记录首次封存事件），随后触发全局档保存、重建 `SharedContext::heirloomVault` 缓存并与 W2-T4 成就事件对接。
- [x] **W2-T3 传家宝穿戴豁免与动态缩放（D-1 角色终身制已定稿）**
  - `InventorySystem.cpp` 与 `ItemStorageService.cpp`：`equipItem` 对 `is_active_this_run == true` 的 `HeirloomComponent` 豁免 `stats.level < itemComp->itemLevel`；限制每角色同时至多穿戴 1 件激活传家宝，超限返回明确失败原因/日志；禁止将激活传家宝副本再次封存或放入共享仓库——在 `ItemStorageService::autoDeposit`（`ItemStorageService.hpp:51`）等写入共享仓入口统一拒绝（回退 `addItem` 到角色背包），`HeirloomVaultState` 与共享仓转移路径同步校验；`is_active_this_run` 回城/死亡/读档继续保留（读档/投影还原由 W2-T1 side table + `HeirloomComponent` 序列化保证）。
  - `StatSourceContributor.cpp`：装备聚合时按玩家等级与 `original_level_requirement` 调用 `HeirloomScaling::calculateScalingFactor`，缩放 `attack`/`defense` 与数值型 `implicits`/`affixes`（排除 `+技能等级`、`TitanGrip` 等），仅 `StatsDirty` 重算时执行；升级后属性按新等级回升。
- [x] **W2-T4 成就、排行榜与 Toast/UI 接入**
  - `AchievementSystem`：新增 `RegisterDefaultAchievements()` 幂等注册；查询/进度更新支持 `std::string_view` / 整型句柄避免热路径临时字符串；`Game::init()` 加载 `saves/achievements.json` 并设置 Toast 回调；`Game::shutdown()` 保存并清空回调（避免悬空）。
  - `LeaderboardSystem`：`Game::init()` 加载 `saves/leaderboard.json`、`shutdown()` 保存；修复 `addEntry` 日志误用 `m_entries.back()`；确保全部保存走原子写。
  - 事件钩子：首杀/100 杀/1000 杀、击杀宿敌、首次进入/通关裂隙、梦魇达到 10/50/100 层、首次封存传家宝（进度更新无热路径字符串分配）。
  - UI：固定容量 Toast 队列（8 条、顶部 3.5s 淡入淡出、中文字体、零每帧分配）；主菜单排行榜入口/城镇或暂停只读浮层展示 `getTopByFloor(10)`。
- [x] **W2-T5 Wave 2 测试、性能与全量验收**
  - 新增 `tests/unit/GameLoopClosureWave2Tests.cpp`（`[Unit]` + `GameLoopClosure`，16 个用例），覆盖：Section 9/v6 往返与模板元数据（不含 `is_active_this_run`、角色侧完整快照与 64 位 persistentInstanceId 碰撞）、旧 v5/v4 档兼容、损坏/截断/不支持版本 fail-closed 且原文件不变、`SharedStash` 回归、宝库 dirty mask 与 `saveGlobalAsync` 快照、角色档 `charDirtyMask` 排除 `HeirloomVault` 且 `loadCharacter`/NEW GAME 后活体宝库保留、`ItemSideTableData::heirloom_active_this_run` 序列化/投影/升级改名/移除原件后读档、`HeirloomVaultState` 模式/选择/跳过/20 条满容量滚动/二次确认销毁逻辑、Lv1 穿戴豁免/单件上限/回城死亡保持激活/禁二次封存与全部非背包/装备容器及 `autoDeposit` 拒绝激活副本、属性缩放与升级重算、ECS 祭坛封存保真（含 sockets/符文/side data 与深层销毁）、共享/宝库加载时序与只读缓存重建、成就默认注册/解锁/持久化/损坏结构 fail-closed/真实 `CombatEventDispatcher` 回调/Toast 独立计时/排行榜与成就写失败保护、热路径无临时字符串分配（代码审查/计数断言）。
  - Wave 2 性能场景纳入 `nmd.tests.closure.Performance` 并满足 D-4 两层阈值；执行 `build.bat`、`run_prechecks.py --build-dir build-ninja --force`、`nmd.tests.closure.*`、全量非性能 CI 测试，记录结果到 `docs/dev-log.md` 与 `memory` MCP。

---

## 4. 测试方法

- **构建**：`build.bat`（默认 `RelWithDebInfo`，严禁 `debug`）。
- **静态与边界预检**：`python scripts/run_prechecks.py --build-dir build-ninja --force`（含模块边界、UMR、GPU ABI、Schema 等；`build-ninja` 与现有缓存目录一致，`--force` 避免旧缓存掩盖新违规）。
- **命名 CTest（在 `tests/CMakeLists.txt` 新增）**：
  - `nmd.tests.closure.Unit`：`NoMoreDayTests_Unit` 过滤 `[Unit]*GameLoopClosure*`；
  - `nmd.tests.closure.Performance`：性能用例（`[Performance]` + `GameLoopClosure`，沿用现有 perf 注册/可执行文件约定）。
- **Wave 1 专项**：`ctest --test-dir build-ninja -R "^nmd\.tests\.closure\.Unit$" --output-on-failure`；直接运行兜底：`bin\NoMoreDayTests_Unit.exe --test-case="[Unit]*GameLoopClosure*"`。
- **Wave 2 专项**：同 `nmd.tests.closure.Unit`（测试名均含 `GameLoopClosure`）；必要时补跑既有相关测试：`ctest --test-dir build-ninja -R "^nmd\.tests\.(unit|integration)\." --output-on-failure`。
- **性能验证**：`ctest --test-dir build-ninja -R "^nmd\.tests\.closure\.Performance$" --output-on-failure`；校验热路径 0 堆分配 + 3600 逻辑帧绝对 P95/P99 天花板，并与 W1-T0 基线做同机 3 次中位数对比（平均 ≤ +10%、P99 ≤ +15%）（D-4）。
- **全量非性能回归**：`ctest --test-dir build-ninja -R "^nmd\.tests\.ci\.nonperf\." --output-on-failure`（覆盖既有 `nmd.tests.ci.nonperf.*` 命名目标；不跑 `nmd.tests.performance.*` / benchmark）。
- **门禁记录**：命令、耗时、失败用例与修复记录写入 `docs/dev-log.md`；实施后按 `docs/workflows/review.md` 追加审查跟进轮次。

---

## 5. 验证任务完成（Definition of Done）

1. **Wave 1**：`W1-T0 ~ W1-T5` 全部勾选 `[x]`；设计 §5 Wave 1 全部验收标准可观察验证通过；`build.bat`、`run_prechecks.py`、`nmd.tests.closure.Unit`、全量非性能 CI 测试通过并有日志证据；性能场景满足 D-4 阈值。
2. **Wave 2**：`W2-T1 ~ W2-T5` 全部勾选 `[x]`；设计 §5 Wave 2 验收标准通过；全部测试与预检通过并有日志证据；性能场景满足 D-4 两层阈值。
3. **代码质量**：无新增编译器告警、无未声明的跨目标 include、`CombatSystem` 不依赖排行榜、`World` 不依赖 `Combat`、热路径无新增每帧堆分配/临时字符串、无仓库根临时文件。
4. **文档与知识沉淀**：结果与验证结论记录至 `docs/dev-log.md` 与 `memory` MCP。

---

## 6. 决策摘要（D-1、D-3、D-4、D-5 已定稿；D-2 延后；对应设计 §6）

| 编号 | 最终决议 | 落点任务 |
|---|---|---|
| **D-1** | 方案 A（模板/实例分离）：`ItemStorageService` + `HeirloomTemplateMeta` 为唯一权威（Section 9 v5 含槽位+元数据，不含 `is_active_this_run`），`SharedContext::heirloomVault` 为派生只读缓存；`is_active_this_run` 存于角色侧 `ItemSideTableData`/`HeirloomComponent`（Section 3 v5），角色终身有效（回城/死亡/读档保留，禁二次封存/进共享仓，`autoDeposit` 拒绝）；封存消耗原件 -> 新局发副本 -> 祭坛移除二次确认销毁；`charDirtyMask` 排除 `HeirloomVault`，`loadCharacter` 保留活体宝库，`saveGlobalAsync` 快照显式复制宝库槽位/元数据/物品，`Game::init` 先注入 `SharedContext` 再 `loadGlobal` | W2-T1、W2-T2、W2-T3、W2-T5 |
| **D-2** | 延后（后续统一抽象至技能框架）；W1-T3 加最小防回归护栏：`EnemySpawnSystem` 现状无腐化乘法、不新增，保留既有 `m_resonanceMods` 初始化与生成应用；仅 `NightmareRuntimeSnapshot.isActive == true` 时在 `ContributeAttributeStats`（`StatSourceContributor.cpp:616`）敌方终值前应用腐化倍率一次（MaxHealth×`healthMultiplier`，min/max 武器伤害与 Armor×`statMultiplier`），`StatsSystem` 同步 `HealthComponent.max`；常规裂隙表现不变 | W1-T3、W1-T5 |
| **D-3** | 运行期严检 + 单测可回退：`Game::init()` 显式 `LoadFromFile` 失败则 `LOG_CRITICAL` + 抛异常阻断启动；`EnsureLoaded()` 保留 `LoadBuiltins()` + `IsLoadedFromFile()` 供纯单元测试 | W1-T3、W1-T5 |
| **D-4** | 两层门禁：CI 硬门禁（新增闭环热路径 0 堆分配断言，检测方式与排除边界按 W1-T0；`DropSystem::s_pendingDrops` 由 `std::queue` 改固定容量环形缓冲并纳入 0 分配断言；200 敌人 3600 逻辑帧绝对 P95/P99 天花板，参考 P95 ≤ 4.0ms、P99 ≤ 6.0ms）+ 同机 3 次中位数相对基线（平均 ≤ +10%、P99 ≤ +15%） | W1-T0、W1-T4、W1-T5、W2-T5 |
| **D-5** | 固定保底 1 枚可入库材料 2001，经 `ItemFactory::createMaterial(registry, 2001, 1)` 生成（不经 `SpawnBiomeMaterialBonus` 的 2001 随机地图碎片特判），不受 `magicFind`/`dropRateBonus` 放大，每次击杀仅一次；`PendingDrop` 入队快照 `isNemesis`/`nemesisGoldValue`，金币 `nemesisGoldValue * (1.0f + goldBonus)` 仅受 `goldBonus` 影响、不受 `dropChance` 过滤、每次击杀仅一次（不置于随机 roll 循环）；删除无调用者 `DropSystem::GenerateDrops` | W1-T4、W1-T5 |
