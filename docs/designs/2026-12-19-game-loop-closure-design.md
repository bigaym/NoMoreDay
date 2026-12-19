# NoMoreDay 游戏闭环完善设计（Game Loop Closure）

- **日期**：2026-12-19
- **状态**：已按审查报告与 D-1、D-3、D-4、D-5 决议定稿（2026-12-19）；D-2 延后（仅保留最小防回归护栏）；决策汇总见 §6
- **关联基线**：
  - `设计文档/局外成长与终局玩法.md`
  - `设计文档/游戏流程与状态管理.md`
  - `docs/reviews/2026-12-19-build-optimization-wave3-review.md`
  - `docs/reviews/2026-12-19-game-loop-closure-review.md`
  - `assets/data/endgame_modifier_contracts.json`

---

## 1. 背景与要解决的问题

当前 NoMoreDay 的技能框架（v2 + UMR v3 + YOG）与构建模块化基线已经收敛，但“从主菜单进城 -> 下本挑战 -> 宿敌追猎 -> 无尽梦魇冲层 -> 结算/死亡 -> 传家宝跨局继承 -> 成就/排行榜持久化”这条核心游戏闭环存在多处断链：

1. **城镇传送门重复叠加缺陷**：`LevelManager::spawnLevelEntities()`（已生成 `PortalType::DimensionalGate`）之后，`SceneManager::ApplyLoadedLevel()` 又遍历 `Tile::Type::STAIRS_DOWN` 重复生成 `PortalComponent`（`PortalType::Dungeon`，直连 Cave Lv1），导致同一传送门位置出现重叠实体/注册项，回城后交互错乱。
2. **无尽梦魇（Eternal Nightmare）与腐化系统未接入运行态**：`NightmareFloorState` 与 `CorruptionSystem` 已有核心计算，但无生产调用点；`CorruptionSystem` 缺少开局/重置本局语义；`NightmareFloorState` 使用 Raylib `DrawText()` 绘制中文导致乱码且 `OnUpdate` 未暂停底层战斗；推进层数不切换地图；死亡/放弃未统一回城与记录成绩。
3. **宿敌（Nemesis）系统未接通主循环**：`FactionAggroSystem` 未在 `GameplayState` 初始化/清理/更新；`EnemySpawnSystem` 未给非木桩敌人挂载 `FactionComponent`；`SpawnNemesisIfReady` 无生产调用点；`NemesisGenerator` 存在双重 `GenerateNemesisId()` 导致实体与 `NemesisDataStore` ID 不一致；宿敌实体缺少多项战斗/渲染/掉落组件；`NemesisDataStore` 未在启动/存档阶段加载与保存，且写入无并发保护。
4. **终局战斗合同（`EndgameModifierContract`）零生产挂载**：`DamagePipeline`、`DamageMitigationService`、`AilmentEngine` 已完整读取 `EndgameModifierRuntimeComponent`，但全生产代码无挂载点，`assets/data/endgame_modifier_contracts.json`（ID 1001–1005）形同虚设。
5. **传家宝（Heirloom）跨局闭环断裂**：城镇缺少封存交互入口；`SaveManager::loadGlobal`/`saveGlobalAsync` 只编解码 `SharedStash`，未纳入 `ItemPersistenceCodec` 已具备的 `ContainerKind::HeirloomVault`（Section 9）；`MainMenuState` 新开游戏未弹出 `HeirloomVaultState`；`HeirloomVaultState` 用 `DrawText` 乱码且非模态；`InventorySystem::equipItem` 未对传家宝豁免等级；`StatSourceContributor` 未对装备中的传家宝应用 `HeirloomScaling`。
6. **成就与排行榜未接入**：`LeaderboardSystem` 与 `AchievementSystem` 从未在启动时加载、运行中触发或 UI 展示，且 `LeaderboardSystem::addEntry` 存在日志取值错误。

---

## 2. 目标用户体验与分波交付策略

### 2.1 目标闭环流转

```mermaid
flowchart TD
    MainMenu["主菜单 (MainMenuState)"] -->|NEW GAME 且宝库非空| VaultSelect["HeirloomVaultState 选择模式（模态）"]
    MainMenu -->|NEW GAME 宝库为空 / CONTINUE| Town["平安镇 (Town Hub)"]
    VaultSelect -->|确认选择或跳过/ESC| Town

    Town -->|按 E 交互祭坛 Wave 2| Altar["传家宝祭坛: 封存/移除稀有+装备并保存"]
    Town -->|触碰维度之门| GateDialog["维度之门弹窗"]

    GateDialog -->|维度裂隙 Resume/New| RiftFlow["等级选择 -> 马赛克拼接 -> 维度裂隙"]
    GateDialog -->|无尽梦魇| NightmareStart["clearRift -> startRun(1) -> 同步快照 -> 进入梦魇地图"]

    RiftFlow -->|每层击杀累积仇恨| CombatLoop["战斗循环: 阵营仇恨 + 宿敌刷新 + 终局合同生效"]
    NightmareStart --> CombatLoop

    CombatLoop -->|常规裂隙 NextLevel| RiftEnd["裂隙通关弹窗: 重拼接 / 转无尽梦魇 / 回城"]
    RiftEnd -->|转无尽梦魇| NightmareStart

    CombatLoop -->|无尽梦魇 NextLevel| NightmareUI["NightmareFloorState（模态）: 下一层预览"]
    NightmareUI -->|继续下一层| NextNightmareMap["advanceFloor -> 切换下一梦魇层地图 -> 加载成功后 recordHighestFloor"]
    NightmareUI -->|ESC/结束挑战| Settle["结算写 Leaderboard + 保存 -> resetRun -> 同步 -> 回城"]
    CombatLoop -->|玩家死亡| DeathHandle["CombatSystem 写 PendingDeathSettlement -> GameplayState 安全点结算（若梦魇）-> 回城"]
```

### 2.2 分波范围

- **Wave 1（战斗与终局闭环）**：
  - 基础契约下沉：`EndgameModifierIds` 与 `EndgameModifierRuntimeComponent` 固定容量化、`EndgameModifierMounting` 纯函数挂载辅助、`NightmareRuntimeSnapshot`、`PendingNightmareFloorTag`、`PendingDeathSettlement` 放入 `foundation`。
  - 修复重复传送门缺陷 + `GameplayState_Rift.cpp` 乱码文案修正。
  - 打通无尽梦魇全链路（两处入口 + 模态过渡界面 + 真实地图切换 + 峰值 DPS 固定窗口 + 死亡/放弃统一结算 + 快照单点腐化倍率）。
  - 打通宿敌全链路（`FactionComponent` 挂载 + `FactionAggroSystem` 生命周期与安全触发 + `NemesisGenerator` ID 修复与组件补全 + 掉落 + 线程安全数据与异步单飞持久化 + HUD 状态提示）。
  - 打通 `EndgameModifierContract` 实战挂载（裂隙高难 / 梦魇腐化 / 宿敌，确定性与去重，预加载合同）。
- **Wave 2（元进度与 UI 闭环）**：
  - 城镇传家宝祭坛（封存 Rare+ 装备 / 管理宝库）。
  - 全局档 `global.nmd` 打通 `HeirloomVault` 持久化（方案 A：`ItemStorageService` + Section 9 模板元数据为唯一权威，见 D-1）。
  - `MainMenuState` 新局弹出模态 `HeirloomVaultState`（中文字体修复），确认/跳过，以 `HeirloomComponent` 实体发放到新角色背包。
  - `InventorySystem::equipItem` 对激活传家宝豁免等级并限制每角色至多穿戴 1 件；`StatSourceContributor` 在属性重算时应用 `HeirloomScaling`。
  - `AchievementSystem` 与 `LeaderboardSystem` 在 `Game` 生命周期加载/保存，关键事件触发成就，Toast 与排行榜只读 UI。

### 2.3 明确非目标（Non-Goals）

- 不重写怪物基础 AI 架构或新增多阶段 Boss 行为树。
- 不引入新音频资产或重做 `AudioSystem`。
- 不做联网排行榜或服务器同步，仅本地持久化。
- 不新增角色职业或技能树节点。
- 不修复与本次闭环无关的既有平衡数值；敌方共鸣/词缀与 Buff 统一抽象至技能框架延后至后续专题（见 D-2）。

---

## 3. 行为规则、数据所有权与跨系统合同

### 3.1 传送门与场景切换合同（修复重复传送门）

- **唯一权威生成点**：`LevelManager::spawnLevelEntities()` 是 `Tile::Type::STAIRS_DOWN` 传送门实体的唯一生成者：
  - Town：`PortalType::DimensionalGate`；
  - 非 Town：`PortalType::NextLevel`；
  - 生产路径不再生成 `PortalType::Dungeon`。
- **移除重复生成**：`SceneManager::ApplyLoadedLevel()` 删除遍历 `STAIRS_DOWN` 生成 `PortalComponent` 的循环，仅保留出生点定位（`STAIRS_UP` / `RiftResume` / 可行走回退）与场景上下文同步；`PortalSystem` 不得对同一位置/同一实体重复注册。
- **验收约束**：城镇 -> 副本 -> 回城后，每个 `STAIRS_DOWN` 位置恰好 1 个带 `PortalComponent` 的实体，类型为 `DimensionalGate`；副本内返回门类型为 `NextLevel`；任意地图不存在 `PortalType::Dungeon`。

### 3.2 无尽梦魇（Eternal Nightmare）与腐化合同

- **运行态归属与状态机（`CorruptionSystem`）**：
  - `CorruptionSystem::Get()` 管理 `currentFloor`（0 表示未在无尽梦魇模式，>=1 表示进行中）、`corruption`、`highestFloor`、`peakDPS`。
  - `bool isActive() const` 等价 `currentFloor > 0`。
  - `void startRun(uint32_t startFloor = 1)`：若当前未激活，则设置 `currentFloor = startFloor`、`corruption = (startFloor - 1) * kCorruptionPerFloor`、`peakDPS = 0`，保留 `highestFloor`；已激活时不得静默重置（调用方须先结算或 `resetRun()`）。
  - `void resetRun()`：清除本局 `currentFloor = 0`、`corruption = 0`、`peakDPS = 0`，保留 `highestFloor`。
  - `void reset()`：保持全量清零（含 `highestFloor`），仅供测试/全局重置使用，不用于单局结束。
  - `void advanceFloor()`：只推进 `currentFloor` 并按权威公式重算 `corruption = (currentFloor - 1) * kCorruptionPerFloor`（避免累积漂移）；**不**更新 `highestFloor`。
  - `recordHighestFloor()` 仅在下一层地图加载成功后调用（`GameplayState::OnEnter` 在 `NightmareRuntimeSnapshot.isActive` 时执行 `recordHighestFloor()` 并 `SyncNightmareContext`），确保失败加载不会提前推高历史最高层。
  - 现有 `calculateHealthMultiplier()` / `calculateStatMultiplier()` / `calculateXPMultiplier()` / `calculateDropRateBonus()` / `isBossFloor()` 作为唯一数值来源保留。
- **运行态快照（`foundation/components/WorldState.hpp`）**：
  - `NightmareRuntimeSnapshot` 为纯 POD，存于 `registry.ctx()`：`isActive, currentFloor, corruption, peakDps, statMultiplier, healthMultiplier, dropRateBonus, xpMultiplier, doubleT7Chance, isBossFloor`。
  - 仅在状态变化点通过 `SyncNightmareContext(registry)` 写入：`startRun` 后、`advanceFloor` 后、`resetRun` 后、地图加载成功后、峰值 DPS 刷新时（更新 `peakDps`）、以及测试直接起点。`Item`/`Skill`/`Combat` 系系统只读该快照，不 include `CorruptionSystem` 或各 `States` 头文件。
- **入口合同**：
  1. 城镇维度之门弹窗：无进行中常规裂隙时提供「维度裂隙（马赛克拼接）」「无尽梦魇（腐化冲层）」「取消」；有进行中常规裂隙时保留「继续裂隙」「新开裂隙」「无尽梦魇」「取消」。
  2. 常规裂隙通关弹窗（`m_showRiftCompletedDialog`）提供「继续重拼接」「转入无尽梦魇」「回城」。
  3. 进入无尽梦魇统一走 `StartNightmareRun`（`GameplayState`/状态层辅助）：`ClearRiftInstanceData` -> `CorruptionSystem::Get().startRun(1)` -> `SyncNightmareContext(registry)` -> `SceneManager::RequestTransition(PickNightmareBiome(currentFloor), targetLevel, EntranceId::Start)`，`targetLevel = max(playerLevel, 1) + currentFloor`。
  4. 梦魇生态池只使用已存在的 `BiomeID`：`Cave -> SunPrairie -> IceTundra -> CrimsonWaste -> DustSea -> VoidFlats -> EmeraldWet -> AshPlain`，索引 `(currentFloor - 1) % 8`（不使用不存在的 `VoidRift`）。
- **层间推进合同**：
  - 非城镇地图触碰 `PortalType::NextLevel`：若 `NightmareRuntimeSnapshot.isActive`，玩家实体挂 `PendingNightmareFloorTag`，由 `GameplayState` 消费并 `PushState<NightmareFloorState>()`；否则保持原逻辑（`ActiveDimensionalState::isActive` -> `AdvanceRiftLayer`，否则打开 `MosaicEditorState`）。
  - `NightmareFloorState` 行为：
    - `OnUpdate` 返回 `false`（模态，暂停底层战斗与状态更新）。
    - 全部文本使用 `UISystem::GetFont()` + `UIRenderer::DrawTextUI`/`DrawTextEx`，禁止直接 Raylib `DrawText`。
    - 展示下一层预览：`currentFloor + 1`、预计腐化值 `(nextFloor - 1) * kCorruptionPerFloor`、是否 Boss 层（`nextFloor % 10 == 0`）、`calculateHealthMultiplier`/`calculateStatMultiplier`、`calculateDropRateBonus`、`calculateXPMultiplier`、双 T7 几率。
    - 继续（`SPACE`/`ENTER`/按钮/倒计时）：`advanceFloor()` -> `SyncNightmareContext` -> 向玩家实体写 `PendingSceneTransition(PickNightmareBiome(newFloor), max(playerLevel,1)+newFloor, Start)` -> `PopState()`；`recordHighestFloor()` 延后到下一层 `GameplayState::OnEnter`。
    - 结束挑战（`ESC`/按钮）：见“结算合同”。
- **结算合同（两处入口统一）**：
  - 放弃（`NightmareFloorState` ESC/按钮）：在状态层构造 `LeaderboardEntry`（`player_name` 由 `SharedContext`/既有默认“玩家”解析，`highest_floor = currentFloor`，`peak_dps = peakDPS`，`corruption_reached = corruption`）-> `LeaderboardSystem::Get().addEntry` + `save()`（同步落盘，仅在结算点）-> `CorruptionSystem::Get().resetRun()` -> `SyncNightmareContext` -> `PendingSceneTransition(Town, 1, Start, clearOrigin=true)` -> `PopState()`。
  - 玩家死亡（`CombatSystem`，L2）：**不**直接调用 `LeaderboardSystem`/`CorruptionSystem`。仅向 `registry.ctx()` 写 `PendingDeathSettlement{pending=true, floor, corruption, peakDps}`（纯 POD，取自 `NightmareRuntimeSnapshot`），并保持既有回满血蓝与回城 `PendingSceneTransition` 行为。
  - `GameplayState::OnUpdate` 最前端（早于任何 `PendingSceneTransition` 消费/场景加载）调用 `ConsumePendingDeathSettlement(registry)`：若 `pending && snapshot.isActive`，执行一次 `addEntry + save()` -> `resetRun()` -> `SyncNightmareContext` -> 设置 HUD 死亡通知上下文；无条件清除 `pending`。保证每次死亡至多结算一次且存档先于回城。
- **战斗数值与收益合同（单点权威，禁止双重相乘）**：
  - **敌方属性（D-2 已延后，仅保留最小防回归护栏）**：`EnemySpawnSystem` 现状没有腐化 HP/伤害/护甲乘法，仅保留既有 `m_resonanceMods`（初始化与生成时应用）不变，**不新增**腐化乘法。仅当 `NightmareRuntimeSnapshot.isActive == true` 时，在 `StatsSystem::update` 的 `StatsDirty` 重算链路上由 `ContributeAttributeStats(entt::registry&, entt::entity)`（`src/game/systems/skill/StatSourceContributor.cpp:616`，注册于 `:1350`）在敌方分支终值写入 `CombatStats` 前应用腐化倍率一次：`MaxHealth` 乘 `healthMultiplier`，武器/物理伤害（`min_weapon_damage`/`max_weapon_damage`）与 `Armor` 乘 `statMultiplier`；不得同时修改 `EnemySpawnSystem` 的生成值以免双重相乘。非梦魇模式（常规裂隙/普通地图）完全维持既有 `EnemySpawnSystem` 的 `m_resonanceMods` 与 `HealthComponent` 行为不变；敌方共鸣/词缀与 Buff 的统一抽象延后至后续技能框架专题。
  - **血条一致（仅梦魇模式）**：`StatsSystem::update` 完成 `Recalculate` 后，仅在 `NightmareRuntimeSnapshot.isActive == true` 时，对带 `EnemyTag + CombatStats + HealthComponent` 的实体同步 `health.max = stats.max_health` 并按当前比例夹取 `health.current`，保证梦魇下 UI 血条与权威 `CombatStats` 一致；常规裂隙不触发回写以免覆盖 `m_resonanceMods.hpMultiplier`。测试需同时覆盖：梦魇下连续多次 `StatsDirty` 重算数值稳定不叠加、常规裂隙下既有共鸣血量表现不被破坏。
  - **Boss 层保底**：`NightmareRuntimeSnapshot.isBossFloor == true` 时，`EnemySpawnSystem` 在进入该层后的首次敌人生成强制稀有度为 `BOSS`（层内标志 `m_forcedBossSpawned`，切层/重建系统时重置），此后按正常随机；非 Boss 层不受影响。
  - **经验**：`XPAwardingSystem::update` 在快照激活时乘以 `xpMultiplier`。
  - **掉落**：`DropSystem::update` 在快照激活时对每个 pending 掉落：先 `dropChance = clamp(dropChance + dropRateBonus, 0, 1)`，再 `magicFind += dropRateBonus`（与既有 biome magicFind 同口径相加）；顺序固定，禁止重复加入。宿敌保底见 3.3。
  - **峰值 DPS**：`GameplayState`（或既有 `CombatHistorySystem` 内的固定内存结构）维护固定容量环形桶（8 桶 × 0.25s = 2.0s 窗口，`std::array<float, 8>` + 索引 + 桶计时，零堆分配）：玩家造成的伤害计入当前桶，每完成一桶用 `窗口累计 / 2.0f` 更新 `recordPeakDPS` 并同步 `NightmareRuntimeSnapshot.peakDps`；`startRun`/`resetRun` 时清零环形缓冲与快照 `peakDps`。

### 3.3 宿敌（Nemesis）系统合同

- **阵营映射（`EnemySpawnSystem::spawnEnemy`）**：所有非训练木桩敌方实体创建时挂载 `FactionComponent`：
  - `EnemyRace::UNDEAD` -> `FactionType::Undead`
  - `EnemyRace::DEMON` / `EnemyRace::ELEMENTAL` / `EnemyRace::MACHINE` -> `FactionType::Void`
  - `EnemyRace::CORRUPTED` / `EnemyRace::BEAST` / `EnemyRace::GOBLIN` -> `FactionType::Corrupted`
  - `EnemyRace::CULTIST` / `EnemyRace::ElVES` -> `FactionType::Cultist`
- **生命周期**：
  - `GameplayState::OnEnter()` 调用 `FactionAggroSystem::Init()`；必须在 `Game.cpp:260` 的 `CombatEventDispatcher::Init()` 之后。
  - `GameplayState::OnExit()` 调用 `FactionAggroSystem::Shutdown()`；`Game::cleanup()` 在销毁 dispatcher 前再次幂等调用 `Shutdown()` 兜底（`Init/Shutdown` 内部以 `s_handler_id` 判空去重）。
- **安全更新与触发**：
  - `FactionAggroSystem::Update(registry)` 只负责确保玩家实体具备 `PlayerFactionAggro`：先收集缺少组件的玩家 `entt::entity` 列表，再在视图循环外挂载，禁止遍历中 `emplace`；**不**在 Update 中写 `NemesisDataStore`（store 写入仅发生在击杀回调与触发消费处）。文档与实现语义保持一致。
  - `GameplayState::OnUpdate` 在非城镇战斗地图、且 `registry.view<NemesisTag>()` 为空时，于安全点依次执行：`FactionAggroSystem::Update(registry)` -> `ShouldSpawnNemesis(registry, outFaction)` -> 环形搜索落点 -> `NemesisGenerator::SpawnNemesisIfReady(registry, spawnPos)`（生成成功）-> `ConsumeNemesisTrigger(registry, outFaction)`。
  - 落点搜索有界确定：围绕玩家 12 个角度（每 30°）× 半径 `[260, 300, 340, 380, 420]` px，共最多 60 个候选，使用 `MapSystem::isWalkable` 校验；若均不可用，以玩家为中心向外扩展环形搜索至 600px 取首个可行走点；仍失败则本帧不生成、不消费触发，下帧重试（避免丢失仇恨）。
- **ID 一致性与组件完整性（`NemesisGenerator`）**：
  - `CreateNemesisEntity` 内调用 `store.GenerateNemesisId()` 一次并写入 `NemesisComponent.nemesis_id` 与 `display_name`；`SpawnNemesis` 构造 `NemesisData` 时复用实体上的 `nemesis_id`/`display_name`，禁止第二次 `GenerateNemesisId()`。
  - 宿敌实体必须挂载：`Position`、`Velocity`、`Radius`、`GPUIndex(-1)`、`IDComponent`、`LocalLevelTag`、`AIComponent`、`AttackState`、`ActiveEffectsComponent`、`EnemyTag`、`EnemyStateComponent`、`CombatStats`、`HealthComponent`、`ColorComponent`、`NemesisComponent`、`NemesisTag`、`FactionComponent`、`DropTableComponent`（高掉落率 + 保底 rolls）、`StatsDirty`，以及与进化阶数匹配的 `EndgameModifierRuntimeComponent`（按 3.4 规则；兜底挂载常量 1001/1005）。保留现有 `ColorComponent` 占位渲染，不新增无用的 `SpriteComponent`。
  - `StatsDirty` 会触发 `StatsSystem::Recalculate`，须通过 W1-T3 的“敌方重算保留基础战斗属性”测试，确认宿敌 `CombatStats` 重算后不丢失 `damage_multipliers`/`resistances`/`attack_speed`。
- **击杀、进化与并发**：
  - `CombatEventDispatcher::Dispatch` 在 `shared_lock` 内同步调用回调；`FactionAggroSystem::OnKillHandler` 只做内存更新，不做任何文件 IO、不创建/销毁实体。
  - `NemesisDataStore` 所有字段访问（`faction_aggro`、`active_nemesis`、`next_id`、`stats` 等）通过内部互斥锁保护的方法完成，禁止无锁读写成员；`OnKillHandler` 在锁内累加仇恨/触发；击杀 `NemesisTag` 目标时在锁内 `EvolveActiveNemesis()` 并置 dirty。`GenerateNemesisId()` 须在锁内或仅在主线程初始化阶段调用。
  - **异步单飞持久化**：`NemesisDataStore` 新增 dirty 标志与异步保存调度（复用应用级 Taskflow `tf::Executor`）：安全点/回调后置 dirty，调度器以 1.0s 去抖并合并请求（single-flight，已有保存进行中则只置脏）；worker 先在锁内拷贝快照，再在锁外序列化并写 `saves/nemesis.json.tmp` 后原子重命名。回城（`GameplayState::OnExit` 检测返回 Town/进入 Town）与 `Game::shutdown()` 执行强制 flush 并等待完成。
- **掉落（D-5 已定稿）**：宿敌实体带 `DropTableComponent`，死亡被击杀系统打上 `KilledTag` 后走既有 `DropSystem::update` 活路径（`KilledTag + DropTableComponent + Position`）；`PendingDrop` 必须在入队时快照 `isNemesis` 与 `nemesisGoldValue`（入队即移除 `DropTableComponent`，且每帧最多处理 8 条、跨帧后击杀实体可能失效/被回收），处理时对 `isNemesis` 走独立分支：
  - 固定保底掉落 **1 枚可入库材料 2001**（`MaterialRegistry` 的 “Dimension Fragment”，经 `ItemFactory::createMaterial(registry, 2001, 1)` 直接生成）；不得复用 `SpawnBiomeMaterialBonus`（该函数对 2001 特判转 `FragmentDropSystem::CreateRandomFragment`，产出随机地图碎片）。独立于随机掉落池，**不受 `magicFind` / `dropRateBonus` 放大**，每次击杀仅一次；
  - 金币 `nemesisGoldValue * (1.0f + goldBonus)`（仅受 `goldBonus` 影响，不受 `dropChance` 过滤），每次击杀仅一次，不得置于随机 roll 循环内；
  - `DropSystem::GenerateDrops` 已无调用者，实施时删除其声明与实现，禁止新逻辑引用旧路径。
- **加载/保存时机**：`Game::init()` 加载 `saves/nemesis.json`（缺失视为空状态并记录日志）；回城、击败宿敌（去抖异步）与 `Game::shutdown()`（强制）保存。

### 3.4 终局战斗合同（`EndgameModifierContract`）实战接入

- **模块边界契约（严守 M4 分层）**：
  - `src/game/foundation/components/EndgameModifiers.hpp` 定义：
    - `EndgameModifierIds`（`ExtraDamage=1001`, `ResistanceRend=1002`, `AilmentAmplification=1003`, `ArmorBreaker=1004`, `EnduringWard=1005`）；
    - `EndgameModifierRuntimeComponent` 固定容量内联存储：`std::array<uint32_t, 8> outgoing_modifier_ids` / `incoming_modifier_ids` + `uint8_t` 计数，提供 `AddOutgoing/AddIncoming`（去重、满则忽略）与只读 span 访问；零堆分配。
  - `src/game/foundation/components/EndgameModifierMounting.hpp` 提供纯函数挂载辅助（接受 POD 词缀标志/难度分/腐化值/稀有度/进化阶数），`NoMoreDayGameWorld` 与 `NoMoreDayGameNemesis` 共用，禁止各写一份规则。
  - `src/game/systems/combat/EndgameModifierContract.hpp` 保留 `EndgameModifierIds` 兼容别名；`EndgameModifierContract.cpp` 与 `tests/integration/CombatEndgameLinkerIntegrationTests.cpp` 改为遍历新固定容量接口。
  - `NoMoreDayGameWorld` 不得依赖 `NoMoreDayGameCombat`；`CombatSystem`（L2）不得 include/调用 `LeaderboardSystem`（States，L4）。
- **加载策略（D-3 已定稿）**：
  - **正式运行期（`Game::init()`）**：显式调用 `systems::EndgameModifierRegistry::Get().LoadFromFile("assets/data/endgame_modifier_contracts.json")`，缺失或 JSON 损坏则 `LOG_CRITICAL` + `throw std::runtime_error` 阻断启动（与 `Game.cpp` 其它正式数据表策略完全一致，禁止静默跑旧内置值）。
  - **底层 `EnsureLoaded()`**：保留 `LoadBuiltins()` 回退，并新增 `IsLoadedFromFile()` 可观测状态，供脱离资产目录的纯单元测试使用与断言回退分支。
  - `GameplayState::OnEnter()` 可幂等调用 `EnsureLoaded()` 兜底预热；热路径只读，无锁无 IO。
- **确定性挂载规则（不与 `MapModifierAdapter` 重复叠加）**：
  - 仅在 `EndgameModifierRuntimeComponent` 非空时挂载；同一 ID 去重。
  - `MapModifierAdapter` 负责常规数值属性（HP/抗性/暴击/移速）；`EndgameModifierRuntimeComponent` 负责合同级攻防机制：
    1. **常规维度裂隙（`ActiveDimensionalState::isActive`）**：
       - `MapAffixType::Enemy_ArmorShred` -> `outgoing: ArmorBreaker (1004)`；
       - `MapAffixType::Player_ResistRedAll` / `Player_ResistRedSpecific` -> `outgoing: ResistanceRend (1002)`；
       - 含环境元素词缀（`Env_Firestorm` / `Env_GroundIce` / `Env_LightningStorm`）-> `outgoing: AilmentAmplification (1003)`；
       - 精英/Boss 且 `difficultyScore >= 40` -> `outgoing: ExtraDamage (1001)`；
       - 精英/Boss 且 `difficultyScore >= 60` -> `incoming: EnduringWard (1005)`。
    2. **无尽梦魇（`NightmareRuntimeSnapshot.isActive`）**，仅精英/Boss：
       - `corruption >= 20` 且 `currentFloor >= 5` -> `outgoing: ExtraDamage (1001)`；
       - `corruption >= 50` 且 `currentFloor >= 11` -> 追加 `outgoing: ResistanceRend (1002)` 与 `incoming: EnduringWard (1005)`；
       - `corruption >= 100` 且 `currentFloor >= 21` -> 追加 `outgoing: AilmentAmplification (1003)` 与 `outgoing: ArmorBreaker (1004)`。
       - 说明：腐化值由层数权威公式决定（`(floor-1)*5`），层数条件与腐化阈值共同保证第 5/11/21 层起生效；阈值语义以本条为准。
    3. **宿敌（Nemesis）**：固定 `outgoing: ExtraDamage (1001)` + `incoming: EnduringWard (1005)`；进化阶数 >= 2 追加 `outgoing: ArmorBreaker (1004)`；>= 3 追加 `outgoing: ResistanceRend (1002)`。
  - `EnemySpawnSystem` 与 `NemesisGenerator` 使用挂载辅助后统一 `emplace_or_replace<EndgameModifierRuntimeComponent>`；`ResolveForEntities` 对上述实体必须产出非空 trace 与对应伤害/抗性/护甲修正。

### 3.5 Wave 2：传家宝、成就与排行榜合同

> **D-1 已定稿**：采用方案 A（`ItemStorageService` 槽位 + Section 9 模板元数据为唯一权威，`SharedContext::heirloomVault` 为派生只读缓存）；`is_active_this_run` 仅属角色存档实例且角色终身有效；新局发副本；祭坛移除需二次确认销毁。

- **城镇传家宝祭坛**：
  - `LevelManager::spawnLevelEntities()` 的 Town 分支新增祭坛交互实体（`HeirloomAltarComponent`），位置与个人/共享仓库、木桩、技能训练师错开。
  - `GameUiHost` 新增 `NearbyKind::HeirloomAltar`，靠近按 `E` 打开 `HeirloomVaultState` 的“祭坛管理模式”（模态）。
  - 管理能力：浏览已封存传家宝；将背包中 `Rarity >= Rare`（且非角色身上的激活传家宝副本）的装备封存加入宝库（消耗原件，写 `HeirloomComponent` 模板元数据并同步持久化 + 触发全局档异步保存）；移除指定传家宝（**需二次确认后销毁**并记录日志，禁止无损退回背包以防刷副本或将宝库当作免费共享仓）。首次封存触发成就事件。封存/移除只通过 `ItemStorageService` 的 `SealHeirloom`/`RemoveHeirloom`（或等价命名）API 修改槽位与元数据，完成后重建 `SharedContext::heirloomVault` 缓存并标记 `ContainerDirtyFlags::HeirloomVault`。
- **持久化与数据所有权（方案 A 已定稿）**：
  - `ItemStorageService` 为唯一权威（`ContainerKind::HeirloomVault` 槽位 + 与槽位一一对应的模板元数据表 `HeirloomTemplateMeta` + `ItemPersistenceCodec` Section 9），`SharedContext::heirloomVault` 作为派生只读视图，在 `loadGlobal` 成功后及每次宝库变更后由 `BuildHeirloomVaultView(const ItemStorageService&)`（或等价重建函数）重建；`HeirloomVaultState` 只读该缓存，所有写操作必须走 `ItemStorageService`，禁止直接修改缓存或 `Game::m_heirloomVault` 成员（合并/移除现有独立 `HeirloomVault` 成员，或声明其仅为缓存并由重建函数同步）。
  - **账号模板与角色实例分离**：Section 9 只保存账号级**模板元数据**（`tier`、`original_level_requirement`、`created_timestamp`、`display_name`、`original_rarity`），**不存储** `is_active_this_run`。Section 9 随 `ITEM_STORE_BINARY_VERSION` 递增显式版本化（v5）：负载布局固定为 `occupied:u32` + 每个占用槽 `(slotIndex:u16, ItemHandle)` + `metaCount:u32` + 每项 `[slotIndex:u16, tier:u8, original_level_requirement:u8, original_rarity:u8, created_timestamp:i64, nameLen:u16, display_name UTF-8 字节]`；读取 v4 旧 Section 9 无元数据段时，非空槽按物品自身字段补缺省模板元数据（`tier=0`、`original_level_requirement=itemLevel`、`original_rarity=rarity`、`created_timestamp=0`、`display_name=item.name`）；旧档无 Section 9 为空宝库。任何版本/长度/CRC/越界校验失败时整份全局档拒绝应用（fail-closed），保留当前内存状态与原文件，不部分加载。
  - **`is_active_this_run` 角色侧载体**：不扩展 `ItemInstance`（保持 192 字节 POD 与 `static_assert` 不变）；在 `ItemSideTableData` 新增 `uint8_t heirloom_active_this_run = 0`（纳入 `empty()`/`clear()`/`operator==` 及 `ItemStorageService` 的槽位移动/交换/拆分复制逻辑）；Section 3 随 item-store 版本 v5 在 `granted_active_skill_id` 之后追加该 `uint8` 字段（`ITEM_STORE_BINARY_VERSION` 由 4 递增为 5，解码兼容 v2–v5，旧档缺省 0）。`SaveManager::ProjectStoredEquipmentItem` / `ProjectEquippedItemsToEcs` 与 `ItemSerialization` 同步还原/写出 `HeirloomComponent` 全部字段（含 `original_level_requirement`/`tier`/`is_active_this_run`）。
  - **存档归属与保存路径**：
    - 角色档：`SaveManager::saveCharacterAsync` 的 `charDirtyMask` 明确排除 `ContainerDirtyFlags::HeirloomVault`（`All & ~(SharedStash | HeirloomVault)`），不得把 Section 9/宝库槽位/模板元数据写入角色档；`loadCharacter` 在整体替换存储前保留活体宝库槽位与模板元数据（与 `SharedStash` 同等处理），角色档只恢复角色自身物品与 `ItemSideTables`（含 `heirloom_active_this_run`）。
    - 全局档：`Game::init` 先向 `registry.ctx()` 注入 `SharedContext`（当前 `:323-327`）再调用 `SaveManager::loadGlobal`（当前 `:314`），`loadGlobal` 经 `SharedContext` 获取 `ItemStorageService`，恢复 `SharedStash`、`HeirloomVault` 槽位+模板元数据及被引用物品。`saveGlobalAsync` 的快照构建不得只调用 `restoreSharedStashFrom`，必须扩展为同时复制 `SharedStash` 与 `HeirloomVault` 槽位、模板元数据、被引用 `ItemInstances` 与 `ItemSideTables`，将 `ContainerDirtyFlags::HeirloomVault` 纳入全局 dirty mask 与随后的 `markClean`/缓存失效逻辑；写入走原子 `.tmp` + rename。宝库权威只属于全局档。
  - **兼容**：旧 `global.nmd` 无 Section 9 时初始化为空宝库，不得影响 `SharedStash`；解码失败/截断时保持原存档不被写坏（不得部分加载后无条件覆盖）；旧档缺 `heirloom_active_this_run` 缺省未激活；`SaveManager` 对全局档的写入需验证 dirty flag 能真实触发（补测试覆盖旧快照仅复制 `SharedStash` 导致的宝库漏写风险）。
- **`HeirloomVaultState` 重构**：
  - `OnUpdate` 返回 `false`（模态）；输入在自身输入处理中完成，不得在 `OnRender` 里处理按钮点击。
  - 全部文本改用 `UISystem::GetFont()` + `UIRenderer::DrawTextUI`/`DrawTextEx`；鼠标命中检测统一复用 UI 文本测量/布局辅助。
  - 支持两种模式：`Selection`（新局选择，可确认 1 件或跳过/ESC）与 `Altar`（管理/封存/移除二次确认销毁）；`ESC` 在 Selection = 跳过，在 Altar = 取消并关闭；确认通过回调返回所选索引/实体 ID，并处理索引失效（物品已被移除）。
  - 保持 `IsTransparent()` 视觉语义，但模态时不渲染/不更新底层交互状态。
- **新开游戏继承**：
  - `MainMenuState` 点击 `NEW GAME`：若宝库非空，先 `PushState<HeirloomVaultState>(Selection, onComplete)`；选择结果写入 `SharedContext` 待发放字段（`pendingHeirloomSelection`，存权威槽位/模板引用或物品快照）；跳过/ESC 写入“无选择”。确认后才开始新局。
  - `GameplayState::InitializeEntities()` 一次性消费待发放字段，从权威存储按 ID 拷贝物品数据，创建带 `ItemComponent + HeirloomComponent{is_active_this_run=true} + PersistentTag` 的副本放入新角色背包（宝库原件保留供后续新角色继承），然后清空待发放字段。
  - **激活生命周期（角色终身制）**：`is_active_this_run` 在 `NEW GAME` 选定发放给新角色副本时置 `true`，**随角色存档持久化**（经 `ItemSideTableData::heirloom_active_this_run` 与 `HeirloomComponent` 双写/投影，见上）；回城、死亡、读档继续均保持有效，伴随角色升级动态解封属性；禁止角色身上的激活传家宝副本再次封存或放入共享仓库（防跨角色多穿），由 `ItemStorageService::autoDeposit` 与祭坛 `SealHeirloom` 统一拒绝并记录日志，覆盖 UI 转移路径，禁止绕过。
- **穿戴与缩放**：
  - `InventorySystem::equipItem`：若物品含 `HeirloomComponent` 且 `is_active_this_run == true`，豁免 `stats.level < itemComp->itemLevel` 检查；每角色同时至多穿戴 1 件激活传家宝，超限拒绝并记录原因（不静默失败）。
  - 禁止将带 `HeirloomComponent && is_active_this_run`（或 `ItemSideTableData::heirloom_active_this_run != 0`）的副本再次封存进祭坛或存入共享仓库：拦截点定在 `ItemStorageService::autoDeposit(const SlotRef&, ContainerKind, ...)`（`ItemStorageService.hpp:51`，共享仓/个人仓入仓通用入口，拒绝并返回失败原因 + 日志）与祭坛 `SealHeirloom`；不依赖 UI 自行判断。
  - `StatSourceContributor`：聚合 `EquipmentComponent` 时，遇到含 `HeirloomComponent` 的装备，`scale = HeirloomScaling::calculateScalingFactor(playerLevel, heirloom.original_level_requirement)`；对 `item.attack`、`item.defense` 及数值型 `implicits`/`affixes` 的数值应用（排除 `+技能等级`、`TitanGrip` 等非数值/特殊词缀）。只在 `StatsDirty` 重算时执行一次，不在每帧循环中计算。
- **成就与排行榜接入**：
  - `Game::init()` 在 `SaveManager` 初始化后调用 `LeaderboardSystem::Get().load()`、`AchievementSystem::Get().load()`，并幂等调用默认成就注册（新增 `RegisterDefaultAchievements()`）；注册后立即 `SetUnlockCallback` 推入 Toast 队列。`Game::shutdown()` 在销毁 UI/HUD 前保存两者（`save()`）并清空回调，避免悬空引用。
  - 关键事件钩子（在事件源/状态层，测试可注入触发）：首杀、100 杀、1000 杀、击杀宿敌、首次进入/通关裂隙、无尽梦魇达到 10/50/100 层、首次封存传家宝。
  - 性能约束：成就进度更新不得在每次击杀/每帧构造 `std::string` 临时对象；`AchievementSystem` 查询接口改为接受 `std::string_view` 并使用透明哈希的映射或注册时返回的整型句柄；仅在真正解锁（低频事件）时构造/存储 Toast 文本。
  - `LeaderboardSystem::addEntry` 修复日志取值错误（记录实际插入条目而非排序后 `m_entries.back()`）；所有成绩（放弃/死亡）在离开梦魇前同步保存。
  - UI：主菜单提供排行榜入口（或城镇/暂停只读浮层），展示 `LeaderboardSystem::Get().getTopByFloor(10)`；中文使用 `UISystem::GetFont()`。Toast 队列固定容量（如 8 条），屏幕顶部 3.5 秒淡入淡出，零每帧分配。
- **旧档/缺失文件**：`saves/nemesis.json`、`saves/leaderboard.json`、`saves/achievements.json` 缺失时静默初始化为空状态，不阻塞启动；写入采用 `.tmp` + 原子重命名（至少覆盖 `nemesis.json`，排行榜/成就保存同规范）。

---

## 4. 风险、边界与性能约束

1. **模块依赖边界**：
   - `NoMoreDayGameStates`（顶层）链接 `NoMoreDayGameNemesis`；编排 `FactionAggroSystem`、`NemesisGenerator`、`NightmareFloorState`、`LeaderboardSystem`、`HeirloomVaultState`、`SaveManager`。
   - `NoMoreDayGameWorld` 不得依赖 `NoMoreDayGameCombat`；`EndgameModifierIds`/固定容量组件/挂载辅助全部下沉 `foundation`。
   - `DropSystem`/`XPAwardingSystem`（Item 层）与 `StatSourceContributor`（Skill 层）只通过 `registry.ctx()` 的 `NightmareRuntimeSnapshot` 读取腐化倍率，禁止 include 状态层/`CorruptionSystem`。
   - `CombatSystem`（L2）不得 include/调用 `LeaderboardSystem`；死亡只写 foundation 的 `PendingDeathSettlement`，由 `GameplayState` 结算。
2. **并发与生命周期**：
   - `CombatEventDispatcher::Dispatch` 持 `shared_lock` 同步回调；回调内禁止 IO、禁止实体增删；宿敌生成与触发消费延迟到 `GameplayState::OnUpdate` 安全点。
   - `NemesisDataStore` 内部互斥锁保护所有字段；文件 IO 在锁外基于快照进行；异步保存单飞 + 强制 flush 保证退出不丢档。
   - `FactionAggroSystem::Update` 禁止在 EnTT 视图遍历中 `emplace`；`Init` 必须在 `CombatEventDispatcher::Init()` 后，`Shutdown` 在状态退出与游戏清理时幂等调用。
   - `StatsSystem::update` 健康同步只针对敌方实体，避免影响玩家/其他实体语义。
3. **热路径与性能约束（NoMoreDay DOD/ECS）**：
   - 峰值 DPS：固定 8×0.25s 环形缓冲（`std::array`），零堆分配。
   - `EndgameModifierRuntimeComponent`：固定容量 `std::array` 零堆分配；挂载仅在生成时执行一次。
   - 成就/宿敌/仇恨路径：热路径无字符串临时构造、无每帧文件 IO/无阻塞锁；Toast 仅在解锁事件入队；宿敌异步保存去抖 1s + 单飞。
   - 环形落点搜索最多 60 候选/帧（失败扩展搜索有界），避免全图搜索。
   - 传家宝缩放只在 `StatsDirty` 重算时执行，O(装备数)，无每帧开销。
   - `EnsureLoaded()` 仅 `OnEnter` 预热，热路径只读；`DropSystem` 收益计算只做常数次加法与 clamp。
   - 性能验收场景与阈值（D-4 已定稿，两层策略）：
     1. **自动化 CI 硬门禁**：新增闭环热路径 **0 堆分配断言**（覆盖敌方重算、掉落 hot path、仇恨击杀回调、终局合同解析、DPS 环形桶、成就进度更新）；掉落 hot path 覆盖范围内要求 W1-T4 将 `DropSystem::s_pendingDrops` 由 `std::queue` 改为固定容量环形缓冲（入队/处理零堆分配）；`SpawnBiomeMaterialBonus`/`FragmentDropSystem` 等实体生成与名称字符串部分排除在 0 分配断言之外，W1-T0 须写清检测方式（全局 new/delete 计数或分配钩子）与断言边界；200 敌人跑 3600 逻辑帧（等效 60s@60fps，无 sleep）设绝对天花板（参考默认 P95 ≤ 4.0ms、P99 ≤ 6.0ms，按 W1-T0 实测基线定标）。
     2. **变更前/后相对基线对比**（同机预热后取 3 次中位数，记录进 `docs/dev-log.md`）：相对改动前基线 **平均帧耗增幅 ≤ +10%、P99 增幅 ≤ +15%**。
4. **存档兼容性**：
   - 旧 `global.nmd` 无 Section 9 时初始化为空宝库，`SharedStash` 不受影响；Section 9（v5）与 Section 3（v5 追加 `heirloom_active_this_run`）保留版本/长度/CRC 校验并兼容读取 v2–v4（缺省未激活/按物品字段补模板元数据）；角色档不写入宝库，读档保留活体宝库；全局档快照必须复制宝库槽位/模板元数据/引用物品与 side tables。
   - `saves/nemesis.json`、`saves/leaderboard.json`、`saves/achievements.json` 缺失或损坏时安全初始化为空/告警，不阻塞启动且不覆盖原文件直至下次成功保存。
   - 全局档保存顺序修正（先注入 `SharedContext` 再 `loadGlobal`，`loadGlobal` 经 `SharedContext` 取 `ItemStorageService`）避免宝库/共享仓库上下文错位。

---

## 5. 可观察验收标准

### Wave 1 验收标准

1. **无重复传送门**：城镇 -> 副本 -> 回城后，每个 `STAIRS_DOWN` 位置恰好 1 个带 `PortalComponent` 的实体且类型为 `PortalType::DimensionalGate`，不存在 `PortalType::Dungeon` 与重复 `PortalSystem` 注册；副本内返回门类型为 `PortalType::NextLevel`。
2. **无尽梦魇端到端可用**：可从城镇维度之门与裂隙通关弹窗进入；触碰 `NextLevel` 弹出中文字体正常且模态（`OnUpdate == false`）的 `NightmareFloorState`；继续后 `currentFloor` 精确 +1、加载下一层地图、`highestFloor` 在地图加载成功后更新；Boss 层（10/20 等）首怪强制 `BOSS`；梦魇模式下敌方血量/伤害/护甲与 `StatSourceContributor` 公式匹配且多次 `StatsDirty` 重算不叠加、`HealthComponent.max == CombatStats.max_health`（常规裂隙模式不破坏既有共鸣血量表现）；经验、掉落率/`magicFind` 加成生效且 `dropChance` 夹取 `[0,1]`；峰值 DPS 使用 2s 固定窗口；ESC 放弃与玩家死亡各恰好写入 1 条 `LeaderboardEntry` 并在回城前保存，`resetRun` 保留 `highestFloor`；死亡结算由 `GameplayState` 消费 `PendingDeathSettlement` 完成，`CombatSystem` 不调用排行榜。
3. **宿敌端到端可用**：所有非木桩敌人挂载正确 `FactionComponent`；击杀累积对应阵营仇恨；仇恨达阈值且无活跃宿敌时在 260–420px 可行走位置刷新 1 只宿敌（失败下帧重试且不丢触发），`NemesisComponent.nemesis_id` 与 `NemesisDataStore.active_nemesis->nemesis_id` 严格一致；宿敌实体组件齐全并带有规则匹配的 `EndgameModifierRuntimeComponent`；击败后进化阶数 +1，`PendingDrop` 在入队时快照宿敌标记与 `gold_value`，走 `DropSystem::update` 活路径独立分支掉落额外金币（`gold_value * (1 + goldBonus)`，独立于 `dropChance`）并固定保底 1 枚可入库材料 2001（经 `ItemFactory::createMaterial(registry, 2001, 1)` 生成并进入 MaterialBank，非 `FragmentDropSystem` 随机地图碎片；不受 MF/腐化放大）；金币与材料每次击杀仅一次；`DropSystem::GenerateDrops` 已删除；`s_pendingDrops` 为固定容量环形缓冲且入队/处理零堆分配；击杀回调内无文件 IO，`saves/nemesis.json` 通过异步单飞原子写入且退出/回城强制 flush；`FactionAggroSystem::Update` 不触发 EnTT 迭代失效。
4. **终局合同实战生效**：裂隙/梦魇精英与 Boss、宿敌按 3.4 规则挂载预期 ID 且去重；`EndgameModifierRegistry::ResolveForEntities` 产出非空 trace 与伤害/抗性/护甲修正；`EndgameModifierRuntimeComponent` 为固定容量零堆分配；正式运行 `Game::init()` 显式加载合同 JSON 失败阻断启动，底层 `EnsureLoaded()` 保留可观测内置回退供单测验证（D-3）。
5. **构建、性能与回归门禁**：`build.bat`（`RelWithDebInfo`，严禁 `debug`）+ `python scripts/run_prechecks.py --build-dir build-ninja --force` 通过（含 `check_module_boundaries`）；新增命名 CTest（`nmd.tests.closure.Unit` 等）通过；全量非性能 CI 测试（`^nmd\.tests\.ci\.nonperf\.`）无回归；性能场景满足 D-4 两层阈值（CI 0 堆分配（含 `DropSystem` 固定环形队列）+ 3600 逻辑帧绝对上限，同机 3 次中位数相对基线平均 ≤ +10%、P99 ≤ +15%）；零新增编译告警、仓库根无临时文件。

### Wave 2 验收标准

1. **传家宝端到端可用（D-1 方案 A 已定稿）**：城镇按 E 与祭坛交互可封存 Rare+ 装备（消耗原件）并持久化模板元数据到 `global.nmd` Section 9 v5（不含 `is_active_this_run`；v4 旧档无元数据段兼容）；角色存档不写入 Section 9/宝库，角色存读档或 NEW GAME 后活体宝库保留；重启后宝库槽位、物品与模板元数据完整恢复（`saveGlobalAsync` 快照真实复制宝库槽位/元数据/引用物品，`HeirloomVault` dirty mask 生效）；旧档无 Section 9 安全初始化为空且不影响 `SharedStash`；损坏/截断/版本错误安全失败不崩溃不写坏原文件；点击 `NEW GAME` 弹出字体正常、模态的 `HeirloomVaultState`，可选 1 件（发副本并保留宝库原件）或跳过；发放副本带 `HeirloomComponent.is_active_this_run = true` 且写入 `ItemSideTableData::heirloom_active_this_run = 1`（Section 3 v5 往返，旧档缺省未激活），回城/死亡/读档继续有效；激活传家宝副本再次封存或经 `ItemStorageService::autoDeposit` 入共享仓被明确拒绝；Lv1 角色可穿戴且同时至多 1 件激活传家宝；祭坛移除经二次确认销毁；`CombatStats` 按 `HeirloomScaling` 精确缩放并在升级后按重算更新。
2. **成就与排行榜可用**：默认成就注册幂等；关键闭环事件触发解锁并显示 Toast；重启保留进度；无尽梦魇放弃/死亡成绩在排行榜 UI 可见且重启保留；`addEntry` 日志记录正确；热路径无每帧字符串分配。
3. **验收记录**：Wave 1/2 测试、构建、预检、性能结果记录到 `docs/dev-log.md` 与 `memory` MCP；实施完成后按 `docs/workflows/review.md` 追加跟进审查轮次。

---

## 6. 决策记录（D-1、D-3、D-4、D-5 已定稿；D-2 延后）

以下事项已完成讨论并回填至正文对应章节与实施计划（D-2 延后，仅保留最小防回归护栏）：

| 编号 | 决策主题 | 最终决议 | 关键约束 / 后续跟踪 |
|---|---|---|---|
| **D-1** | 传家宝权威存储模型、`is_active_this_run` 生命周期与祭坛移除去向 | **方案 A（模板/实例分离）**：`ItemStorageService` 槽位 + 模板元数据表 + Section 9 v5 仅存账号级模板元数据（`tier`、`original_level_requirement`、`created_timestamp`、`display_name`、`original_rarity`），`SharedContext::heirloomVault` 为派生只读缓存（`BuildHeirloomVaultView` 重建）；`is_active_this_run` 仅属角色存档实例且**角色终身有效**，由 `ItemSideTableData::heirloom_active_this_run`（Section 3 v5，不扩 `ItemInstance`）与 `HeirloomComponent` 双写/投影，随角色存档持久化；封存消耗原件 -> 新局发副本 -> 祭坛移除**二次确认销毁** | 角色档 `charDirtyMask` 排除 `HeirloomVault`、`loadCharacter` 保留活体宝库；全局 `saveGlobalAsync` 快照必须显式复制宝库槽位/元数据/引用物品/side tables 并纳入 dirty mask；`autoDeposit` 与 `SealHeirloom` 拒绝激活副本再次封存或进共享仓；旧 `global.nmd` 无 Section 9 安全初始化为空宝库，v4 旧档兼容缺省元数据 |
| **D-2** | 敌方重算与共鸣/词缀的权威划分 | **延后**：后续专题将 Buff 与敌人词缀统一抽象至技能框架（`SkillStatus` / UMR 路线），本次不在 `StatSourceContributor` 新增共鸣特例通道 | 最小防回归护栏：`EnemySpawnSystem` 现状无腐化乘法、不新增且保留既有 `m_resonanceMods`；腐化乘区与 `HealthComponent.max` 回写同步**仅在 `NightmareRuntimeSnapshot.isActive == true` 时生效**，由 `ContributeAttributeStats` 在敌方终值应用（`MaxHealth`×`healthMultiplier`，武器/物理伤害与 `Armor`×`statMultiplier`）；常规裂隙保持既有行为不变；W1-T3 拆双模式测试 |
| **D-3** | `assets/data/endgame_modifier_contracts.json` 缺失/损坏策略 | **运行期严检 + 单测可回退**：`Game::init()` 显式调用 `LoadFromFile`，缺失或损坏则 `LOG_CRITICAL` + 抛异常阻断启动；底层 `EnsureLoaded()` 保留 `LoadBuiltins()` 回退并新增 `IsLoadedFromFile()` | 与 `Game.cpp` 其它正式数据表策略对齐；W1-T3 单测验证 `IsLoadedFromFile()` 与回退分支 |
| **D-4** | 性能回归阈值与基准 | **两层门禁**：① CI 硬门禁：新增闭环热路径 **0 堆分配断言**（掉落 hot path 前置：`DropSystem::s_pendingDrops` 改为固定容量环形缓冲；实体生成/名称字符串排除并记录边界）+ 200 敌人 3600 逻辑帧（等效 60s@60fps，无 sleep）绝对 P95/P99 天花板（参考 P95 ≤ 4.0ms、P99 ≤ 6.0ms，按 W1-T0 实测定标）；② W1-T0 vs W1-T5/W2-T5 同机预热后 3 次中位数相对基线 **平均 ≤ +10%、P99 ≤ +15%** | 降低 Windows 睿频/调度噪声导致的 flaky；相对基线记录入 `docs/dev-log.md` |
| **D-5** | 宿敌保底掉落与金币叠加规则 | 固定保底 **1 枚可入库材料 2001**（经 `ItemFactory::createMaterial(registry, 2001, 1)` 生成，不经 `SpawnBiomeMaterialBonus` 的 2001→随机地图碎片分支），独立于随机掉落池、**不受 `magicFind`/`dropRateBonus` 放大**，每次击杀仅一次；金币 `nemesisGoldValue * (1.0f + goldBonus)` 在 `DropSystem::update` 独立分支发放（仅受 `goldBonus` 影响、不受 `dropChance` 过滤），每次击杀仅一次；`PendingDrop` 入队快照 `isNemesis`/`nemesisGoldValue`；删除无调用者的 `DropSystem::GenerateDrops` | 宿敌自身高掉落率 `DropTableComponent` 仍正常享受 MF/腐化加成；不得在随机 roll 循环内发放金币/碎片 |
