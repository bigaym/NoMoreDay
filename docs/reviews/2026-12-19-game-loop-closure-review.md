# 游戏闭环方案审查（设计与计划首次审查）

## 审查目标

对 `docs/designs/2026-12-19-game-loop-closure-design.md`（下称“设计”）与 `docs/plans/2026-12-19-game-loop-closure-plan.md`（下称“计划”）做首次设计/计划审查，重点回答两个问题：

1. **可行性**：计划中的每一项改动，在现有代码库中是否有真实、可达的接入点；伪代码/接口/数据模型是否与现状一致；是否会引入重复实现、分层违规或存档数据丢失。
2. **性能与门禁**：新增逻辑是否满足热路径约束（`docs/code_standard.md` §2.1 热路径禁止堆分配/字符串临时、§7.2 热路径字符串比较、§5.3 EnTT 指针安全等），以及计划给出的测试/门禁命令是否真的可执行。

审查方式：设计/计划全文阅读 + 5 路并行源码核对（宿敌/终局、游戏闭环与 UI、传家宝与存档、传送门/阵营/属性/掉落、性能与测试门禁），关键结论由审查者二次复核源码并修正子代理的口径偏差。**本轮为静态审查，未运行构建、ctest 或 `run_prechecks.py`。**

## 结论

**修改**

方案主干方向（传送门唯一权威、腐化/梦魇闭环、终局合同挂载、宿敌唯一 ID 与进化、传家宝 NEW GAME 选择）与现有代码结构基本对得上，大量“断链”判断属实；但存在 **3 个 Blocker**（测试门禁命令不可执行、跨层依赖违规、Wave2 传家宝双轨数据模型未定义）以及多项 High/Medium 级可行性与性能缺口，需修订设计与计划后再进入实施。

## 审查轮次

首次审查

## 输入

- 设计：`docs/designs/2026-12-19-game-loop-closure-design.md`（197 行）
- 实施计划：`docs/plans/2026-12-19-game-loop-closure-plan.md`（197 行）
- 审查标准：`docs/workflows/review.md`、`docs/code_standard.md`、`scripts/check_module_boundaries.py`、`tests/CMakeLists.txt`
- 验证证据：
  - 源码核对范围包括 `src/app/Game.cpp`、`src/game/application/scene/SceneManager.cpp`、`src/game/application/scene/StateManager.cpp`、`src/game/application/states/{NightmareFloorState,HeirloomVaultState,GameplayState_Rift}.cpp`、`src/game/application/states/{LeaderboardSystem,AchievementSystem}.hpp`、`src/game/application/persistence/SaveManager.cpp`、`src/game/systems/world/{EnemySpawnSystem,LevelManager,PortalSystem}.cpp`、`src/game/systems/world/CorruptionSystem.hpp`、`src/game/systems/combat/{CombatSystem,EndgameModifierContract.hpp}`、`src/game/systems/nemesis/NemesisGenerator.cpp`、`src/game/systems/item/{DropSystem,InventorySystem,HeirloomVault.hpp}`、`src/game/systems/item/storage/{ItemStorageService.hpp,ItemPersistenceCodec.cpp}`、`src/game/systems/skill/StatSourceContributor.cpp`、`src/game/contracts/impl/StatsSystem.cpp`、`src/game/foundation/*` 等。
  - 子代理核对报告 5 份（宿敌与终局、游戏闭环与 UI、传家宝存档、传送门/阵营/属性/掉落、性能与测试门禁），关键路径已由审查者复查并对齐口径。

## 变更文件边界

`git status --short`：

```text
?? docs/designs/2026-12-19-game-loop-closure-design.md
?? docs/plans/2026-12-19-game-loop-closure-plan.md
```

- 本轮没有实现代码改动、没有设计/计划之外的修改。
- 本审查报告新增于 `docs/reviews/2026-12-19-game-loop-closure-review.md`，不修改被审查文档与任何源码。

## 范围对齐

| 设计/Wave 范围 | 计划覆盖 | 核对结论 |
|---|---|---|
| 3.1 传送门唯一权威 | W1-T1（计划 138-141） | 问题真实：`SceneManager.cpp:304-342` 与 `LevelManager.cpp:202-236` 双份生成 `PortalComponent`；`SceneManager::ApplyLoadedLevel` 在 `SceneManager.cpp:259-261` 先 `activateLevel`，需在改造后回归“每张图只有一个正确类型传送门”。范围可行，但测试与验收未落计划。 |
| 3.2 梦魇与腐化闭环 | W1-T2（计划 142-147） | 方向可行。`CorruptionSystem` 目前仅有 `advanceFloor/addCorruption/reset` 等，缺 `isActive/startRun`；`reset()`（`CorruptionSystem.hpp:95-102`）会把最高层与峰值 DPS 一起清零，与“重置保留最高记录”的设计意图需对齐。计划未写 `NightmareFloorState` 的按钮/鼠标与绘制 API、`OnUpdate` 返回 false 的消费语义验证。 |
| 3.3 宿敌 | W1-T4（计划 153-157） | 问题真实且比计划更严重：ID 双重生成、缺失组件、无挂载、无加载/保存调用点均成立；但“立即保存”、`FactionAggroSystem` 接入顺序与并发、掉落路径变更均未讲清（见 H-1/H-3/M-1/M-4）。 |
| 3.4 终局合同 | W1-T3（计划 148-152） | 合同 ID 1001-1005 与 JSON、`EndgameModifierContract.hpp:15-42` 一致，读取端已存在于 `DamagePipeline`/`AilmentEngine` 等，真正缺的是“挂载方”；但腐化倍率接入点与属性重算存在双计/覆盖风险（H-2），伪代码 API 需按真实字段修正（M-3）。 |
| 3.5 Wave2 传家宝/祭坛/成就/排行榜 | W2-T1~T4（计划 163-177） | **不可直接实施**：两套传家宝数据模型并存，`ItemStorageService` 的 `HeirloomVault` 只存 `ItemHandle`，`HeirloomVault` 内存列表存 `HeirloomData{ItemComponent,HeirloomComponent}`，`HeirloomComponent` 在生产代码中从未挂载；全局存档读写只处理 `SharedStash`（B-3）。`HeirloomVaultState` 菜单叠加时 `OnUpdate` 返回 true，底层状态仍会更新/收输入（M-5）。 |
| 计划 §4 测试方法 | W1-T5/W2-T4（计划 158-160、175-177、181-188） | 计划命令与实际 CTest 名称不匹配，且 `build/` 非当前产物目录（B-1）；验收项未逐条映射到用例与人工检查（M-6）。 |
| 计划 §5 DoD | 计划 192-197 | 只有 4 条笼统条目，缺性能基准、帧耗、内存分配、存档兼容 fixture 的验收口径（H-4、M-6）。 |

## 质量与风险评估

| 维度 | 结论 | 依据 |
|---|---|---|
| 分层与模块边界（`check_module_boundaries.py`；`GAME_TARGET_LAYERS`） | **高风险/阻断** | `NoMoreDayGameCombat` 为 L2，`NoMoreDayGameStates` 为 L4（`scripts/check_module_boundaries.py:119,127`）；设计 `:109` 让 `CombatSystem` 直接写 `LeaderboardSystem`（位于 `src/game/application/states/`）并保存，规则 “systems must not include application header”与 layer 链接检查会直接拦截。 |
| 热路径与性能（`docs/code_standard.md` §2.1、§7.2） | **高风险** | 死亡回调内同步 JSON 写盘（`CombatEventDispatcher.cpp:68,81-83` 持 `shared_lock` 调回调；`NemesisDataStore.hpp:37-86` 同步 `ofstream`）；DPS 滑窗容器、伤害事件来源未定；`AchievementSystem::UpdateProgress` 每次 `std::string(id)` 分配；每只怪挂载两个 `std::vector` 字段的运行时组件。 |
| 并发与生命周期 | **高风险** | `FactionAggroSystem.cpp:76-136` 无锁改 `store.faction_aggro`、无锁调用 `GenerateNemesisId()`；`FactionAggroSystem::Update` 在遍历 `view<PlayerTag>()` 时 `emplace` 玩家组件；Init/Shutdown 顺序未写入计划。 |
| EnTT 使用安全（§5.3） | **中风险** | `EnemySpawnSystem::spawnEnemy` 生成后依赖 `StatsSystem::update` 全量重算，若同时改写 `cStats` 与 `HealthComponent`，必须明确顺序与是否持有指针跨越组件增删。 |
| 存档数据完整性 | **高风险/阻断** | `SaveManager::loadGlobal` 仅恢复 `SharedStash`（`SaveManager.cpp:953-1023`），`saveGlobalAsync` 快照只拷贝 `SharedStash`（`:1049-1051`）且 mask 不含 `HeirloomVault`（`:1067-1071`）；`ItemPersistenceCodec` 的 Heirloom 段只写槽位 handle（`:449-470`），无法保存 `HeirloomComponent` 元数据；`SharedContext::heirloomVault` 在 `Game.cpp:227` 注入但 `loadGlobal`（`Game.cpp:312-314`）早于其向 ECS context 暴露（`:323-327`），`SaveManager` 自身也拿不到该对象。 |
| 可测试性/门禁 | **中风险** | 测试目标名与计划 `-R` 不符（B-1）；新单测按 `tests/unit/*.cpp` GLOB 可自动纳入（`tests/CMakeLists.txt:4-6`），但缺少具名 CTest 与旧档 fixture；`saves/` 当前无旧 `global.nmd`，兼容性必须自行构造 fixture。 |
| 与既有实现复用的重复造轮风险 | **中风险** | `LeaderboardSystem` 已有完整 JSON save/load（`LeaderboardSystem.hpp:141-209`，另有 `:83-84` 日志取错条目的既有 bug）；`AchievementSystem` 已有 save/load 与路径；`GameUiHost`/`OverlayController` 已有 Toast/浮层能力；计划未明确“复用而非重写”。 |

## 发现项

### Blocker

#### B-1. ctest 门禁命令与实际测试名不匹配，且构建目录不一致

- 位置：`docs/plans/2026-12-19-game-loop-closure-plan.md:181-188`；`tests/CMakeLists.txt:176-191,234-239`；`build-ninja/tests/CTestTestfile.cmake`。
- 观测问题：计划使用 `ctest --test-dir build -R "GameLoopClosure|Nemesis|Rift|..."`，但仓内 CTest 注册名是 `nmd.tests.unit.Unit`、`nmd.tests.combat.unit.Unit`、`nmd.tests.ci.nonperf.Unit`、`nmd.tests.performance.*` 等；`-R` 的模式匹配不到任何测试。另一方面，仓库同时存在 `build/` 与 `build-ninja/`，实际测试注册文件与 `.precheck_cache` 在 `build-ninja/`，`build/` 为旧缓存。
- 为何成问题：门禁命令是计划 §4 的核心验收证据，零匹配会让“测试通过”成为假证据，违反 `docs/workflows/review.md` 对测试证据必须真实可复现的要求；错误目录还会让人基于陈旧构建判断结果。
- 修复建议：统一以 `build-ninja` 为构建/缓存目录；测试命令改为 `ctest --test-dir build-ninja -R "^nmd\.tests\.(unit|combat\.unit|ci\.nonperf)\.Unit$"` 并配合 `bin\NoMoreDayTests_*.exe --test-case="..."[Unit]` 精确过滤；或在 `tests/CMakeLists.txt` 为本方案新增具名 CTest（如 `nmd.closure.*`）。计划中同时写明 doctest 标签约定（既有 `TEST_CASE("[Unit] ...")`，见 `tests/unit/NemesisEvolutionTests.cpp:14`）。

#### B-2. 死亡结算从 CombatSystem 直写 LeaderboardSystem 构成跨层依赖

- 位置：`docs/designs/2026-12-19-game-loop-closure-design.md:109`；`scripts/check_module_boundaries.py:119,127,1036-1042`；`src/game/systems/combat/CombatSystem.cpp:874-903`；`src/game/application/states/LeaderboardSystem.hpp`（save/load 见 `:141-209`）。
- 观测问题：设计要求 NPC/玩家死亡时由 `CombatSystem`（`NoMoreDayGameCombat`，L2）调用 `LeaderboardSystem::Get().addEntry/save`（定义在 `src/game/application/states/`，属于 `NoMoreDayGameStates`，L4）并做存档。这既违反“systems must not include application header”，也会触发 layer 目标链接检查；此外 `CombatSystem` 目前只负责写 `PendingSceneTransition` 标记（`CombatSystem.cpp:887-893`），应用层状态才是消费点。
- 为何成问题：`run_prechecks.py` 的 `check_module_boundaries.py` 会直接判失败；并且把同伴 IO/持久化塞进战斗热路径会放大锁竞争与帧抖动。
- 修复建议：`CombatSystem` 只向 `registry.ctx()` 写入纯 POD 的“死亡结算待处理”标记（层数、腐化、峰值 DPS、时间戳、去重键）；由 `GameplayState::OnUpdate` 或场景切换安全点统一消费：写排行榜、调用存档、重置腐化与回城。注明一次死亡只入榜一次的去重语义并在计划中列出对应单测。

#### B-3. Wave2 传家宝“双向同步”缺少权威数据模型，且全局存档无法保存传家宝元数据

- 位置：`docs/designs/2026-12-19-game-loop-closure-design.md:151-167`；`docs/plans/2026-12-19-game-loop-closure-plan.md:163-166`；`src/game/systems/item/storage/ItemStorageService.hpp:32,86-89,166`；`src/game/systems/item/storage/ItemPersistenceCodec.cpp:449-470,1034-1052,1209-1210`；`src/game/application/persistence/SaveManager.cpp:953-1023,1049-1051,1067-1071`；`src/game/systems/item/HeirloomVault.hpp:19-26,30-123`；`src/game/foundation/components/HeirloomComponent.hpp`；`src/app/Game.cpp:227,312-314,323-327`。
- 观测问题：
  1. 目前存在两套互不连通的数据：`ItemStorageService::m_heirloomVault`（20 个 `ItemHandle` 槽位，持久化在 `ItemPersistenceCodec` Section 9，只写槽位索引与 `ItemHandle`）与 `SharedContext::heirloomVault` 指向的 `HeirloomVault`（`std::vector<HeirloomData>`，每项内含完整 `ItemComponent` 副本 + `HeirloomComponent` 元数据 + 预计算战力）。生产代码中没有任何地方调用 `HeirloomVault::addHeirloom`（仅 `SystemMechanics.cpp` 测试调用），`HeirloomComponent` 在 `rg` 范围内只被 `HeirloomVault.hpp` 引用，说明“物品进入宝库”的写入路径本身从未实现。
  2. 计划的“双向同步”没有定义谁是权威、何时同步、如何从 `ItemHandle` 物化出带 `HeirloomComponent` 的实体、以及 `HeirloomComponent` 字段（`tier`/`original_level_requirement`/`is_active_this_run` 等）存在哪里——`ItemPersistenceCodec` 的 HeirloomVault 段只序列化槽位 handle，不含这些字段；若把它们挂在 ECS item 实体上，一旦回收到 `ItemStore` 就丢失。
  3. 全局读写路径目前根本不碰传家宝：`loadGlobal` 只恢复 SharedStash（`SaveManager.cpp:953-1023`，关键行 `:969,987`），`saveGlobalAsync` 快照只拷贝 SharedStash（`:1049-1051`），`dirtyMask` 不含 `ContainerDirtyFlags::HeirloomVault`（`:1067-1071`）；全局存档加载发生在 `Game.cpp:312-314`，早于 `SharedContext*` 注入 `registry.ctx()`（`:323-327`），`SaveManager` 也没有 context 指针，无法在该时机做同步。
- 为何成问题：按现计划实施，会出现“UI 显示一份宝库、持久化存另一份槽位”、重启后元数据丢失、旧档升级丢宝库或 `SharedContext::heirloomVault` 永远为空的问题；这直接违反设计 §3.5 的“退出重进仍生效”目标。
- 修复建议：先在设计层面做单权威决策并写进合同，二选一：
  - **方案 A（推荐）**：以 `ItemStorageService` 的 `ItemHandle` 槽位为唯一权威，扩展 ItemStore / `ItemPersistenceCodec` 为 `HeirloomComponent`（或等价 side-table）建立持久化字段；`HeirloomVault` 降级为只读视图/缓存，在 `loadGlobal` 完成后由应用层（`Game` 持 `m_itemStorage` 与 `m_heirloomVault`）从槽位句柄同步生成 `HeirloomData`，`HeirloomVaultState` 与 `equipItem` 只读该缓存，修改走 `ItemStorageService` 事务 API。
  - **方案 B**：以 `HeirloomVault`（内存列表）为权威，明确新增独立的 `saves/heirlooms.json` 或独立 Section 并维护 version/migration，`ContainerKind::HeirloomVault` 槽位仅作容量/句柄映射；同样需要定义加载顺序与失败回退。
  - 无论哪种方案，计划须写清：快照是否拷贝宝库、`HeirloomVault` dirty flag 置位点、`loadGlobal` 后同步入口、旧 `global.nmd`（缺少相关内容）兼容与迁移 fixture、`HeirloomComponent` 全字段序列化契约，以及对应单元测试（读→改→写→重载→保留、缺字段默认值、重复装备同一传家宝拒绝）。

### High

#### H-1. 回调内同步落盘宿敌并持锁，违反热路径与锁规则

- 位置：`docs/designs/2026-12-19-game-loop-closure-design.md:127`；`docs/plans/2026-12-19-game-loop-closure-plan.md:27,157`；`src/game/systems/combat/CombatEventDispatcher.cpp:68,81-83`；`src/game/foundation/data/NemesisDataStore.hpp:37-86`；`src/game/systems/nemesis/FactionAggroSystem.cpp:76-136`。
- 观测问题：设计要求 `OnKillHandler` 击杀后“立即 `Save(saves/nemesis.json)`”；但 `CombatEventDispatcher::Dispatch` 持 `shared_lock` 同步调用回调，而 `NemesisDataStore::Save` 在锁内执行文件创建 + JSON 序列化 + `ofstream` 写盘。另 `FactionAggroSystem::OnKillHandler` 无锁修改 `store.faction_aggro` 并在 `:85,107,124-125` 无锁调用 `GenerateNemesisId()`，与异步 `Save`/读路径存在数据竞争。
- 为何成问题：击杀事件高峰时主线程出现毫秒级卡顿；回调持锁写盘会阻塞并发读且若回调链重入有死锁风险；无锁写共享 store 是数据竞争（UB 级别问题，属于审查硬否决项）。同时违背 `docs/code_standard.md` 热路径/锁约定。
- 修复建议：击杀回调只做内存状态更新并置 `dirty` 原子标志（store 所有写操作统一加锁或限定在单线程安全点）；由 `GameplayState::OnUpdate` 安全点或 `GameplayState::OnExit`/回城/退出流程触发异步保存（复用 `SaveManager` 的执行器或新增专属异步保存任务，沿用 `SaveFileAtomic` 式临时文件+重命名保证原子性）；计划中写明 dirty 合并窗口（如 1s 去抖）、保存失败重试、以及 `GenerateNemesisId` 的线程安全保证或调用约束。

#### H-2. 腐化倍率接入点与属性重算路径重叠，存在覆盖/双计与血条不同步风险

- 位置：`docs/plans/2026-12-19-game-loop-closure-plan.md:148-152`（W1-T3）；`src/game/systems/world/EnemySpawnSystem.cpp:444-452,534-536`；`src/game/contracts/impl/StatsSystem.cpp:610-619`；`src/game/systems/skill/StatSourceContributor.cpp:853-856,1230-1232`。
- 观测问题：计划要求在生成怪物时对 `CombatStats` 应用腐化倍率，同时又打算在 `StatSourceContributor` 重算路径里读腐化。实际代码中 `spawnEnemy` 直接写 `cStats.min_weapon_damage/max_weapon_damage/armor/attack_speed` 与 `HealthComponent(modifiedHP)`（`:448-452,:534`），而 `StatsSystem::update` 对带 `StatsDirty` 的实体全量 `Recalculate`，`StatSourceContributor` 末尾会覆盖 `stats.max_health/max_mana/armor` 等（`:1230-1232`），却**不写回 `HealthComponent`**；同时敌人武器伤害在 `StatSourceContributor.cpp:853-862` 基于 `kRaceData[...].baseDamage` 重新计算，不读 `cStats` 初始值。也就是说：生成时的 cStats 倍率会被第一次重算覆盖；若重算里再加腐化则可能和生成时“双计”；而 `HealthComponent.max` 来自 `result.maxHealth * m_resonanceMods.hpMultiplier`，与重算后的 `max_health` 不同源，血条与伤害模型必不一致。
- 为何成问题：属性值与血条失真会直接破坏战斗闭环数值可信度；“在哪一层乘一次”是本方案的核心数值合同，计划没有给出唯一权威与更新顺序。
- 修复建议：在设计/计划里明确“腐化/难度乘区只在一个权威点应用”：建议统一在 `StatSourceContributor` 重算终值层对敌人 `MinWeaponDamage/MaxWeaponDamage/Armor/MaxHealth` 乘一次，并在重算结束后同步 `HealthComponent.max`（按比例保留当前 HP 或仅在初始生成时设置并标注不重算字段）；`EnemySpawnSystem` 不再单独乘腐化（仅保留 `m_resonanceMods` 现有逻辑），或在生成时一次性设定最终值并禁止重算覆盖。补充单测：生成后立即断言 `CombatStats.max_health == HealthComponent.max`、多次重算结果不变、与 `calculateHealthMultiplier/calculateStatMultiplier` 数值一致。

#### H-3. 启用 FactionAggroSystem 引入存量 ECS 风险与生命周期缺口，且相关组件当前从未挂载

- 位置：`docs/designs/2026-12-19-game-loop-closure-design.md:111-129`；`docs/plans/2026-12-19-game-loop-closure-plan.md:153-157`；`src/game/systems/nemesis/FactionAggroSystem.cpp:31-48,68-69,76-136`；`src/game/systems/world/EnemySpawnSystem.cpp:16,354-593,595,628`；`src/game/foundation/components/FactionComponent.hpp:14-20,56-98`。
- 观测问题：
  1. `FactionAggroSystem::Update` 先查 `view<PlayerTag, PlayerFactionAggro>`，仅当为空时在遍历 `view<PlayerTag>()` 的循环内 `registry.emplace<PlayerFactionAggro>`——在 EnTT 遍历中创建/添加组件会改变存储并导致迭代器失效/未定义行为；正确做法是先收集再添加，或利用创建玩家时的 `on_construct`/初始化点挂载。
  2. 计划称“`FactionAggroSystem` 每帧同步 store”，实际 `Update` 不做任何 store 同步；store 写入发生在击杀/触发路径（`:68-69,:123-125`），且无锁。文档语义与实现不符。
  3. `EnemySpawnSystem.cpp:16` 只包含 `FactionComponent.hpp`，`spawnEnemy`（`:354-593`）与木桩路径都未挂载 `FactionComponent`；`FactionAggroSystem::Init/Shutdown` 生产调用点为 0。计划未写 Init 必须发生在 `Game.cpp:260` `CombatEventDispatcher::Init()` 之后，也未写 `GameplayState::OnExit`/`Game::cleanup` 的 Shutdown（避免悬空回调）；同时 `SpawnNemesisIfReady`、`ConsumeNemesisTrigger/ShouldSpawnNemesis` 与设计的“击杀触发 → 260–420px 生成”关系未串联。
- 为何成问题：直接启用现有 `Update` 在首次进入战斗时就会触发 EnTT 迭代失效；缺少生命周期与组件挂载导致闭环整体不生效或退出后回调悬挂。
- 修复建议：计划中补一节“阵营系统接入与生命周期”：创建敌人时按 `EnemyRace -> Faction` 映射 switch 挂载 `FactionComponent`（附全枚举覆盖断言/静态测试）；Init 放在 `CombatEventDispatcher::Init()` 之后，Shutdown 放在 GameplayState 退出或 `Game` 清理时；修复 `Update` 的收集后 emplace；明确触发流程（`ConsumeNemesisTrigger` 消费 flag → `SpawnNemesisIfReady(registry, playerPos)`）与宿主调用点（`GameplayState::OnUpdate` 安全点），并更正“每帧同步”的文档表述或真正实现所需同步。

#### H-4. 性能设计缺失：DPS 滑窗、伤害事件来源、组件分配与性能验收均未定义

- 位置：`docs/designs/2026-12-19-game-loop-closure-design.md:107`、`:171-182`；`docs/plans/2026-12-19-game-loop-closure-plan.md:142-147,192-197`；`src/game/foundation/components/EndgameModifiers.hpp:9-10`；`src/game/systems/world/EnemySpawnSystem.cpp:354-593`；`src/game/systems/skill/StatSourceContributor.cpp:1230-1232`。
- 观测问题：峰值 DPS 的“2 秒滑窗”容器设计只给了二选一（设计 `:107`），没有定容/无堆分配实现；伤害事件来源（哪个系统/钩子回调、每帧几次）未写；`EndgameModifierRuntimeComponent` 含两个 `std::vector<uint32_t>`，若在 `spawnEnemy` 里默认构造并 push 会每只怪至少两次堆分配；`FactionComponent` 同样新增；每次 `StatsSystem::update` 重算都要读单例腐化并做浮点 pow。计划 §5 DoD 与测试计划没有帧耗、分配、基准门槛或 `[Performance]` 测试。
- 为何成问题：本任务明确要求“确保性能”，且 `docs/code_standard.md` §2.1 对热路径分配有硬约束；没有量化验收则性能只能靠事后感觉。
- 修复建议：DPS 滑窗改为固定容量环形缓冲（如 2s 分 N 桶的 POD 数组，O(1) 累加与滚动、零分配）；明确伤害事件写入点与每帧预算；`EndgameModifierRuntimeComponent` 改为固定容量 `std::array` 或 `SmallVector`/inline storage，并在挂载时 `reserve`（或使用 ECS 池 + 复用）；明确新增 `Update` 在 `GameplayState::OnUpdate` 中的顺序与频率；在 DoD 增加可重复基准（如 200 怪场景 60s、峰值帧耗 P99、每帧堆分配次数为 0 的计数断言）与 `[Performance]` 标签测试用例，并把命令写入计划。

### Medium

#### M-1. 宿敌金币掉落路径不可达，碎片保底与掉落倍率需要重定接入点

- 位置：`docs/designs/2026-12-19-game-loop-closure-design.md:124-128`；`docs/plans/2026-12-19-game-loop-closure-plan.md:153-157`；`src/game/systems/item/DropSystem.cpp:48,201-367,369-588,565-588,232-239`；`src/game/systems/nemesis/NemesisGenerator.cpp:283-366`。
- 观测问题：计划在 `DropSystem` 追加碎片并声称宿敌“既有金币掉落”可直接利用；但 `GenerateDrops`（`:369-588`，宿敌金币在 `:565-588`）全仓无调用者，活路径 `DropSystem::update`（`:201-367`）需要实体带 `DropTableComponent`，而 `CreateNemesisEntity` 并未挂载 `DropTableComponent`。此外 `dropChance/magicFind` 在 `:232-239` 乘 biome 后 clamp，新增腐化/宿敌倍率必须在正确位置相乘并重新 clamp。
- 为何成问题：宿敌击杀后不会掉任何东西，保底 1 枚材料 2001 的契约失效，闭环奖励断链；“既有金币”结论与代码事实不符。
- 修复建议：在设计中把宿敌死亡发奖明确为两条之一并写清单测：① 给宿敌实体挂载 `DropTableComponent` 并让死亡流程走 `update` 活路径；② 提供独立的 `AwardNemesisKill` 发奖函数（金币 + 保底 1×2001 碎片 + 腐化加成），在 `OnKillHandler` 安全点调用，不依赖 `GenerateDrops`。掉落倍率只在活路径的乘区起点应用，乘后统一 clamp 到 `[0,1]` 并写单测覆盖边界（高 magicFind 仍 ≤1、低概率不为负）。

#### M-2. 每 10 层保底 Boss 只在 UI 出现，生成侧没有机制定义

- 位置：`docs/designs/2026-12-19-game-loop-closure-design.md:104`；`docs/plans/2026-12-19-game-loop-closure-plan.md:149`；`src/game/systems/world/CorruptionSystem.hpp:90-93`；`src/game/application/states/NightmareFloorState.cpp:128`；`src/game/systems/world/EnemySpawnSystem.cpp:396-409`。
- 观测问题：`CorruptionSystem::isBossFloor()` 仅在 `NightmareFloorState.cpp:128` 用于显示文本；`spawnEnemy` 的 BOSS 仅靠随机 roll（`:396-399`）且无“必出/只出一次/已在场不再刷”的保证。
- 为何成问题：设计验收“Boss 层必出 Boss”无实现落点与测试；随机漏刷会破坏层间节奏与闭环验证。
- 修复建议：在计划中写明触发点（进入 Boss 层后的首次波次生成或层加载完成）、调用哪个生成接口（复用 `spawnEnemy` 强制 `rarity=BOSS` 还是专用生成函数）、去重规则（本层只设一次、存活期间不重复、死亡后可再次？）、确定性（测试用 seed）及单测（第 10/20 层必含 BOSS、第 11 层不再强制）。同时明确 `CorruptionSystem` 的初始层语义：`currentFloor` 从 0 还是 1 开始、`advanceFloor` 调用时机（现在 `NightmareFloorState.cpp:41,70` 自动/按键推进都调用，容易进入时多推进一层，需在 W1-T2 对账）。

#### M-3. W1-T3 伪代码中的 API/字段名与真实源码不一致

- 位置：`docs/plans/2026-12-19-game-loop-closure-plan.md:86-102`；`src/game/foundation/components/EndgameModifiers.hpp:8-11`；`src/game/systems/combat/EndgameModifierContract.hpp:73-98`；`src/game/systems/combat/EndgameModifierContract.cpp:33-44`。
- 观测问题：计划伪代码写 `outgoing/incoming`，真实组件字段是 `outgoing_modifier_ids/incoming_modifier_ids`；`hasAffix/hasEnvElementAffix` 在 `WorldState.hpp`/`ActiveDimensionalState` 中不存在，真实字段为 `explicitAffixes/aggregatedAffixes`（`MapAffix.hpp:15-71`）；`ResolveForEntities` 是 `EndgameModifierRegistry` 的实例方法而非静态；`EnsureLoaded()` 在文件缺失回退后仍返回 true（`EndgameModifierContract.cpp:33-44`），不能把返回值当作“文件存在”的判据；`nightmareSnap/dimensionalState` 指针的获取位置（registry.ctx）未写。
- 为何成问题：伪代码是实施的直接输入，字段/方法名错误会导致编译失败或返工，也会掩盖 `ctx` 中 `ActiveDimensionalState` 缺失时（`Game.cpp:318-320` 已保证多数场景存在，但单测/工具路径不一定）的默认行为。
- 修复建议：按真实接口改写伪代码并固定 `const`/实例调用；把 `EnsureLoaded` 的返回值语义写明为“初始化完成”，另加 `loaded_`/`Size()>0` 或返回值改造后再测“缺文件回退”；补 `WorldState` 访问 helper 的空指针/缺省回退契约。

#### M-4. 宿敌环形搜索与“延迟到安全点生成”未落为算法与状态机

- 位置：`docs/designs/2026-12-19-game-loop-closure-design.md:118,123,179`；`src/game/systems/world/MapSystem.hpp:68-71`、`MapSystem.cpp:542`；`src/game/systems/world/EnemySpawnSystem.cpp:595,628`；`src/game/systems/nemesis/NemesisGenerator.cpp:45,66,85,292`。
- 观测问题：设计给出 260-420px 半径生成与“延迟到安全点”，但没有采样步长、最大候选数、失败回退；`isWalkable` 是 O(1) 查询，但逐角度全扫 + 随机重试的上界未定；在 `OnKillHandler` 内直接 `create/emplace` 不安全（可能与死亡处理 iteration 冲突）。此外 `SpawnNemesisIfReady(registry, spawnPos)` 会自行判定并消耗触发，但调用位置未写；`CreateNemesisEntity` 需补齐的组件清单未在计划中逐项列出（包括 `CombatStats.min/max_weapon_damage`、`LocalLevelTag`、`Radius`、`GPUIndex`、`IDComponent`、`AttackState`、`ActiveEffectsComponent`、`DropTableComponent`、`StatsDirty`、`SpriteComponent`）。
- 为何成问题：算法未定则无法估算最坏耗时与保证生成成功，验收“宿敌生成在 260-420px 可走区域”不可测；死亡回调内生成存在迭代安全与热路径风险。
- 修复建议：在计划中定死算法：如固定 13 个角度候选（30° 步进）+ 最多 2 圈螺旋回退，全部失败则当帧终止并保留 pending flag；击杀只置 `PendingNemesisSpawn`，由 `GameplayState::OnUpdate` 安全点调用 `SpawnNemesisIfReady` 并 `create/emplace`（或 `EnemySpawnSystem` 提供安全点 API）；列出补全组件清单、唯一 ID 修复（复用 `NemesisComponent.nemesis_id`，只生成一次）与对应单测（唯一 ID、位置合法、组件齐全、失败不崩）。

#### M-5. Wave2 传家宝 UI/选择流与装备规则存在未定义的交互与叠加状态问题

- 位置：`docs/designs/2026-12-19-game-loop-closure-design.md:151-167`；`src/game/application/states/HeirloomVaultState.cpp:39-46,82-98`；`src/game/application/scene/StateManager.cpp:17-29`；`src/game/systems/item/InventorySystem.cpp:426-457`；`src/game/systems/item/HeirloomScaling.hpp`。
- 观测问题：
  1. `HeirloomVaultState::OnUpdate` 固定 `return true`（注释“允许底层状态继续更新”），而 `StateManager::Update` 会继续向下更新并让底层状态照常收输入（`StateManager.cpp:22-28`）。若在主菜单 NEW GAME 流复用该覆盖状态做选择，主菜单/游戏状态会同时响应输入（ENTER/ESC/鼠标），存在双触发风险。
  2. 该状态当前只保存 `size_t m_selectedIndex` 的确认值，没有“传家宝定义/实例、所属角色、本局是否启用”的上下文；设计要“新局选中 1 件带入并使用”，但未定义取消选择、离线切换、死亡回城后保留/清除、新局重置换出等状态机。
  3. `HeirloomScaling::calculateScalingFactor` 只在 `HeirloomScaling.hpp` 内部被 `calculateEffectivePowerPercent` 调用，尚无任何生产使用点；设计未写明 `equipItem` 的豁免判断需要检查什么组件/标记（`HeirloomComponent` 当前从未挂载），以及“每角色最多 1 件激活”是 `is_active_this_run` 在背包/装备全容器统计还是单独状态。
- 为何成问题：与 B-3 叠加会造成 UI 能选但装备不生效、输入冲突、规则无法测试。
- 修复建议：设计/计划补“传家宝选择器为独立模态 State（`OnUpdate` 返回 false 消费更新，或内置输入消费）”，明确确认回调；定义 `HeirloomComponent` 挂载点、`is_active_this_run` 的维护者与重置时机（进入新局/回城/死亡），`equipItem` 豁免实现为“当角色处于梦魇/新局且物品带 `HeirloomComponent::is_active_this_run` 时跳过 `stats.level < itemLevel` 检查，并拒绝同角色第二件激活传家宝”；为选择/取消/换装/死亡重置分别写单测与主菜单人工验收步骤。

#### M-6. 测试与验收清单未逐条覆盖设计验收项，缺少旧档 fixture 与关键回归用例

- 位置：`docs/designs/2026-12-19-game-loop-closure-design.md:186-197`；`docs/plans/2026-12-19-game-loop-closure-plan.md:158-160,175-177,181-188`；`tests/CMakeLists.txt:4-6`；`saves/`（当前只有 `temp/`）。
- 观测问题：测试计划只给打包标签与宽泛命令行，没有把 Wave1/Wave2 验收条目一对一到用例名；未列出：主菜单 NEW GAME 选传家宝的流程测试、`global.nmd` 读写后 `HeirloomVault` 保留与旧档兼容（当前仓库无旧档，需要构造 fixture）、重复传送门回归（场景加载后 PortalComponent 数量与类型）、玩家死亡一次只写一条排行榜、宿敌 ID 唯一且组件齐全、阶 2/3 进化后追加 1002/1004 与固定 1001/1005、Boss 层必出 Boss、Toast/字体加载与交互人工检查。`tests/CMakeLists.txt:4-6` 已自动 GLOB `tests/unit/*.cpp`，新测试文件不需要改 CMake，但需要 `[Unit]` 标签与文档化的执行命令。
- 为何成问题：无法证明“完善游戏闭环”的每条验收真实通过，且最容易出回归的存档与传送门无自动化保障。
- 修复建议：在计划里加一张“设计验收项 → 测试文件/用例名/标签/命令/人工步骤”映射表；为旧 `global.nmd` 准备最小二进制 fixture（保留旧版本 Section 组合，缺 HeirloomVault 段）；补充上述回归用例与 `[Performance]` 基准；把人工验收步骤（字体、按 E 交互、主菜单流程）写成可勾选清单。

#### M-7. 未明确复用现有排行榜/成就/Toast 能力，存在重复实现与既存小 bug 风险

- 位置：`docs/designs/2026-12-19-game-loop-closure-design.md:171-174`；`src/game/application/states/LeaderboardSystem.hpp:63-85,141-209`；`src/game/application/states/AchievementSystem.hpp:68-139,196-219`；`src/game/application/ui/GameUiHost.cpp`、`OverlayController`（现有浮层/Toast 宿主）。
- 观测问题：计划/设计没有指定复用既有 `LeaderboardSystem`/`AchievementSystem` 的 JSON 持久化与 `GameUiHost` 的 Toast/浮层管线，容易另写一套文件格式或直接在 `OnRender` 里拼 HUD 文本；另外 `LeaderboardSystem::addEntry` 的日志取的是 `m_entries.back()`（`:83-84`），并非刚插入的那条（排序后位置不定），修复时应注意。
- 为何成问题：重复轮子违反审查规则，且两套存档/两套提示会造成状态分叉；既有日志 bug 会掩盖新逻辑的验证。
- 修复建议：计划明确复用清单：排行榜入口读 `LeaderboardSystem::getAllEntries/getTopByFloor`，写入走 `GameplayState` 安全点调用 `LeaderboardSystem::addEntry`+`save`；成就通过 `RegisterAchievement/UpdateProgress/Unlock` 并只在事件点触发，ID 改 constexpr/枚举避免 `std::string(id)`；Toast 使用 `GameUiHost` 既有能力并缓存文案，渲染统一 `UISystem::GetFont()`+`UIRenderer::DrawTextUI`；顺手修复 `LeaderboardSystem.hpp:83-84` 日志引用并加对应断言测试。

#### M-8. 旧 `global.nmd` 兼容与“缺文件静默初始化”缺少可执行的迁移/失败策略

- 位置：`docs/designs/2026-12-19-game-loop-closure-design.md:175-182`；`docs/plans/2026-12-19-game-loop-closure-plan.md:163-166`；`src/game/application/persistence/SaveManager.cpp:953-1023,1049-1092`；`src/game/systems/combat/EndgameModifierContract.cpp:33-44`；`assets/data/endgame_modifier_contracts.json`。
- 观测问题：设计风险章节提到旧 `global.nmd` 兼容，但计划没有给出“旧档缺少新 Section / dirtyMask 位”时的解码行为、版本号/迁移入口与回退策略；当前 `saves/` 下无旧档可测；`EnsureLoaded()` 在找不到合同 json 时会回退内置值并返回 true，测试与运行期无法从返回值区分“加载成功”与“静默回退”。
- 为何成问题：旧档升级可能直接读取失败或静默丢数据；静默回退还会掩盖部署时资源缺失。
- 修复建议：在 Wave2 计划中补充契约：`global.nmd` 新 Section/字段向后兼容读取（缺失即默认空宝库且保留现有 SharedStash）、必要时显式版本升级迁移、原子写回前的备份策略、fixture 测试；`EndgameModifierRegistry::EnsureLoaded` 增加可观测的加载状态（如 `LoadedFromFile()`/错误码）或对缺失合同文件按设计启动阻断（与 `Game.cpp` 其他必须资源一致），并在计划中定夺其一。

### Low

#### L-1. `LeaderboardSystem::addEntry` 日志输出错误条目

- 位置：`src/game/application/states/LeaderboardSystem.hpp:83-84`。
- 观测问题：`LOG_INFO` 使用 `m_entries.back()`，`std::sort` 后 `back()` 是最差条目而非刚加入条目。
- 为何成问题：会误导排障与新测试断言；属于接入新死亡结算时的顺带修复点。
- 修复建议：在 `push_back` 前保存条目副本用于日志，或按查找定位新条目再加单元测试。

#### L-2. `run_prechecks.py` 并非严格只读，缓存位置需与构建目录一致

- 位置：`scripts/run_prechecks.py:47-58,60-142`。
- 观测问题：包含 9 项只读检查（含 `check_module_boundaries`），但整体脚本带生成步骤并写入 `<build_dir>/.precheck_cache.json`；缓存默认位置与实际构建目录（`build-ninja`）需统一，否则可能复用旧状态。
- 为何成问题：审查证据要求可复现；缓存目录不一致会让门禁结果失真。
- 修复建议：计划中规定 `run_prechecks.py` 传入的 build dir 统一为 `build-ninja`，并在文档中说明缓存写入行为与清理方式。

#### L-3. 新增标签/快照名称需先确认无重名

- 位置：`docs/plans/2026-12-19-game-loop-closure-plan.md:43-67`（`PendingNightmareFloorTag`、`NightmareRuntimeSnapshot` 等）；`src/game/foundation/components/MapComponent.hpp:99,132`。
- 观测问题：现有 `PendingDimensionalGateTag`/`PendingMosaicEditorTag` 已存在于 `MapComponent.hpp`；本轮未对计划拟新增的 `PatchNightmareFloorTag`/`NightmareRuntimeSnapshot` 做全仓同名穷尽检索。
- 为何成问题：重名会导致编译冲突或误用既有定义。
- 修复建议：实施前在全仓 `rg` 确认命名空间与名称唯一；新增组件/标签统一放入 foundation 的组件头并保持命名风格一致。

## 最佳实践建议

1. **先写“权威归属表”再写伪代码**：对三处核心数据（腐化倍率乘区、传家宝宝库、死亡结算/排行榜/宿敌存档）各用一行写清“唯一所有者、写入点、读取点、同步时机、失败回退”，可避免本审查中 B-3/H-2/M-8 这类双轨问题。
2. **把热路径约束变成验收而非口号**：在计划 §5 DoD 增加量化指标——战斗循环中每帧动态堆分配 0 次（用计数或 `[Performance]` 压测验证）、200 怪场景 P99 帧耗不高于基线的某个倍数、回调内不得出现文件 IO/锁内盘写；并要求新增组件使用固定容量容器。
3. **安全点消费模式**：死亡、宿敌触发、层间切换、存档落盘统一采用“事件回调只写 POD pending 标记 → `GameplayState::OnUpdate`/状态切换安全点消费”，既解决 EnTT 迭代安全，也把跨层依赖挡在 L2 以下。
4. **计划中的接口全部按真实源码重誊**：伪代码需逐行对照 `EndgameModifiers.hpp`、`EndgameModifierContract.hpp`、`WorldState.hpp`/`MapAffix.hpp`、`CorruptionSystem.hpp` 的字段名与 const/实例语义；并在 W1-T1 之前增加一个“编译级契约检查”步骤。
5. **测试前移与一对一映射**：把设计验收表复制到计划中逐行补“用例名 / 文件 / 标签 / 运行命令 / 人工步骤”；新增测试统一 `[Unit]` 标签并依赖现有 GLOB，同时把旧档 `global.nmd` fixture 作为二进制文件入库（或测试运行时生成）。
6. **复用现有基础设施**：排行榜与成就 JSON 读写、Toast/浮层、异步执行器、`SaveFileAtomic` 已存在，计划应明确“复用 + 修正既有小 bug”，而不是新增平行实现。

## 剩余风险

- 本轮为静态审查，未执行 `run_prechecks.py`、模块边界脚本、构建与测试；`check_module_boundaries.py` 对 `CombatSystem` 引入 `LeaderboardSystem` 的具体报错文本需实施前实跑确认（规则本身已读取确认：`systems` 不得 include `application`，且 `GameCombat` L2 不得链接 `GameStates` L4）。
- 子代理对部分路径的引用与真实源码存在偏差（如 `StatSourceContributor.cpp` 实际在 `src/game/systems/skill/`、`StatsSystem.cpp` 在 `src/game/contracts/impl/`），已在本审查中按真实文件复核关键结论；尚未逐函数穷尽验证 `CorruptionSystem` 是否还有内联调用点，以及 `EndgameModifierTrace`/结算路径是否含额外堆分配。
- `HeirloomScaling` 与 `HeirloomComponent` 的生产语义在本轮仅确认“未见生产挂载/调用点”，没有查到可能通过脚本或数据驱动生成的挂载路径；实施 Wave2 前需再做一次全仓确认。
- 宿敌数据 `NemesisData` 定义所在文件与 `FactionAggroSystem` 的 `ConsumeNemesisTrigger/ShouldSpawnNemesis` 具体语义未逐段核对，触发流与设计 `:123,179` 的对应关系仍待实施设计补全。
- 旧 `global.nmd` 兼容测试所需的真实历史存档样本当前仓库不存在（`saves/` 仅 `temp/`），需在计划中明确 fixture 生成方式，否则兼容性验收不可复现。

## 下一步动作

1. 修订 `docs/designs/2026-12-19-game-loop-closure-design.md` 与 `docs/plans/2026-12-19-game-loop-closure-plan.md`：
   - 解决 B-3：确定传家宝唯一权威模型与 `HeirloomComponent` 持久化/加载顺序合同；
   - 按 B-1、B-2 修正测试/门禁命令与死亡结算分层方案；
   - 补写 H-1~H-4 的接入点、锁/异步保存、腐化乘区唯一权威、FactionAggro 生命周期与性能预算/基准；
   - 按 M-1~M-8 补全掉落路径、Boss 层机制、真实 API 伪代码、环形搜索/延迟生成状态机、传家宝 UI 模态规则、测试映射表、复用清单与旧档兼容策略。
2. 修订完成后按 `docs/workflows/review.md` 进行跟进审查（逐条核对上述 Blocker/High/Medium 的关闭证据，并补充实跑 `run_prechecks.py` 与测试命令的证据）。
3. 实施阶段先落地 W1-T1 传送门唯一权威与 W1-T2 腐化/梦魇核心，再进入 W1-T3/T4；Wave2 必须在 B-3 关闭并完成 fixture 设计后启动。

---

## 第二轮复核（2026-12-19，更新后设计/计划）

### 审查输入与方式

- 输入：`docs/designs/2026-12-19-game-loop-closure-design.md`（282 行，更新稿）、`docs/plans/2026-12-19-game-loop-closure-plan.md`（402 行，更新稿）；用户确认 D-2 延后，其余决策已回填。
- 方式：对照更新稿逐项回查 `SaveManager`、`ItemPersistenceCodec`、`ItemStorageTypes`、`DropSystem`、`FragmentDropSystem`、`ItemFactory`、`InventorySystem`、`EnemySpawnSystem`、`StatSourceContributor`、`CorruptionSystem` 当前源码；静态审查，未运行构建/测试/预检。

### 结论

**修改**

首轮 B-1（CTest 名称与 `build-ninja` 目录）、B-2（`PendingDeathSettlement` 解耦）、B-3 的权威模型定义已基本关闭；H-1/H-3/H-4 已有对应任务与接口设计。但 D-1 持久化落地仍有 1 个 Blocker（宝库会被角色存档写入/覆盖，全局档快照未真正复制宝库），另有 2 个 High（角色实例 `HeirloomComponent` 持久化/Section 9 元数据格式未定义；D-5 的 2001 材料语义与宿敌队列快照不明确）及 3 个 Medium（D-4 零分配与 `std::queue` 冲突、D-2 伪代码 API/现状描述错误、文档一致性残留）。完成后可进入实施。

### 已关闭 / 已响应的首轮项

- **B-1 关闭**：计划 §4 已统一 `build-ninja`，新增 `nmd.tests.closure.Unit` / `nmd.tests.closure.Performance` 命名 CTest 与直接运行兜底命令（`docs/plans/2026-12-19-game-loop-closure-plan.md:372-380`）。
- **B-2 关闭**：`CombatSystem` 只写 `PendingDeathSettlement`，由 `GameplayState::OnUpdate` 统一消费（`docs/designs/2026-12-19-game-loop-closure-design.md:120-121`）。
- **B-3 部分关闭**：D-1 方案 A 模板/实例分离已写死（`design.md:190-200,278`），但落地层存在 B-4/H-5 残留。
- **H-1/H-3/H-4 已响应**：宿敌异步单飞持久化、阵营组件与生命周期、固定容量终局组件/环形 DPS/性能门禁均已写入（`design.md:132-151,281`；`plan.md:333-343`）。
- **D-3 对齐**：`Game::init` 显式失败阻断 + `EnsureLoaded` 回退 + `IsLoadedFromFile` 与 `EndgameModifierContract.cpp:28-123` 现状兼容（`plan.md:40,332`）。

### 仍未关闭 / 新发现问题

#### B-4（Blocker，D-1 持久化残留）宝库会被角色存档写入并在读档时被覆盖；全局档快照仍只复制 SharedStash

- 位置：`docs/plans/2026-12-19-game-loop-closure-plan.md:348-350`、`docs/designs/2026-12-19-game-loop-closure-design.md:196-200`；`src/game/application/persistence/SaveManager.cpp:788,811,861-867,896-901,1050-1051,1067-1071`；`src/game/systems/item/storage/ItemPersistenceCodec.hpp:122`、`ItemPersistenceCodec.cpp:449-470`。
- 观察问题：
  1. `saveCharacterAsync` 复制整个 `*storage`，且 `charDirtyMask = ContainerDirtyFlags::All & ~ContainerDirtyFlags::SharedStash`（`SaveManager.cpp:811`）；`All = 0xFFFFFFFF` 包含 `HeirloomVault`。D-1 后宝库非空，则每次角色存档都会把宝库槽位/Section 9/物品实例写入角色档。
  2. `loadCharacter` 仅保留 `SharedStash`（`:861-867,896-901`）后整体替换 `*storage`，会覆盖/清空活体宝库；NEW GAME 走 `loadCharacter` 路径时同样发生。
  3. `saveGlobalAsync` 的快照仅 `restoreSharedStashFrom(snapshot, *storage)`（`:1050-1051`），该函数只复制 `SharedStash`；dirty mask（`:1067-1071`）也不含 `HeirloomVault`。计划第 349 行只写“快照与 dirty mask 纳入 `HeirloomVault`”，未要求扩展快照提取逻辑（宝库槽位 + 模板元数据 + 被引用 ItemInstances/ItemSideTables）。
- 影响：即使按 W2-T1 写完，仍会在“存档角色/读档/NEW GAME/退出全局保存”路径丢失或回滚账号宝库，属于数据丢失风险。
- 修改建议：在 W2-T1 明确补充：① 角色档 `charDirtyMask` 排除 `ContainerDirtyFlags::HeirloomVault`（或不序列化 Section 9/宝库物品）；② `loadCharacter` 像 `SharedStash` 一样保留活体宝库（宝库权威只属于全局档）；③ `saveGlobalAsync` 扩展快照提取以复制宝库槽位、模板元数据及关联 ItemInstances/ItemSideTables，并将 `HeirloomVault` 纳入 mask；④ W2-T5 增加角色存读档/NEW GAME 后宝库完整保留、saveGlobal 写出非空宝库的回归测试。

#### H-5（High）`is_active_this_run` 随角色存档持久化缺少数据结构与序列化/投影方案；Section 9 模板元数据落点格式未定义

- 位置：`docs/designs/2026-12-19-game-loop-closure-design.md:197-198,266,278`、`docs/plans/2026-12-19-game-loop-closure-plan.md:348-358`；`src/game/systems/item/storage/ItemStorageTypes.hpp:110-158`（`ItemInstance` 为 192 字节 POD，`:157` 有 `static_assert(sizeof(ItemInstance) == 192)`，无 Heirloom 字段）；`src/game/systems/item/ItemSerialization.hpp:1-200`（无 `HeirloomComponent` 序列化）；`src/game/application/persistence/SaveManager.cpp:137-270`（`ProjectStoredEquipmentItem` 只还原 `ItemComponent`）；`src/game/systems/item/storage/ItemPersistenceCodec.cpp:449-470`（Section 9 只写 slot+handle）；`src/game/systems/item/storage/ItemStorageService.hpp`（只有 `m_heirloomVault` 槽位，无元数据容器）；`src/app/Game.cpp:227,601`（`m_heirloomVault` 独立成员）、`HeirloomVaultState.cpp:14-19`（直接读 `ctx->heirloomVault`）。
- 观察问题：
  1. 计划要求 `is_active_this_run` 随角色存档物品实例持久化（`plan.md:348`、`design.md:198`），但 `ItemInstance` 是固定 192 字节 POD，没有 `HeirloomComponent` 字段，`ItemSerialization`/`SaveManager` 投影也未处理 `HeirloomComponent`。未说明方案：扩字段（破坏尺寸/格式）、side-table（`ItemSideTables`/`ItemSideTableData`）、版本升级与旧档缺省值；实施者无法从计划直接落地。
  2. Section 9 模板元数据只给了字段列表，未定义存储结构、编码布局/版本、与 ItemHandle 槽位映射、旧 Section 9（有槽位无元数据）/截断/损坏时的 fail-closed 行为、CRC/长度兼容。
  3. `SharedContext::heirloomVault` 派生缓存的重建函数与变更入口未指定：`HeirloomVault` 当前是 `Game` 独立成员且 `HeirloomVaultState` 直接通过指针访问，需明确只由 `ItemStorageService` 槽位+元数据重建、UI 写操作走服务 API。
  4. “禁止激活传家宝副本放入共享仓库”（`plan.md:357`、`design.md:278`）未落到具体拦截点；已查到仓库相关 API 为 `ItemStorageService::autoDeposit(const SlotRef &, ContainerKind, ...)`（`ItemStorageService.hpp:51`），或具体 UI 转移路径，需点名并加测试。
- 修改建议：在 W2-T1 选定并写死 `HeirloomComponent` 角色侧持久化载体（推荐 side-table，保持 `ItemInstance` 192 字节不变并补格式版本/旧档默认值测试）及投影还原逻辑；给出 Section 9 精确编码结构/版本/兼容与失败策略；补充重建/写入 API 任务；W2-T3 明确共享仓拦截函数与单测；W2-T5 增加 `is_active_this_run` 存读档往返与旧档缺省测试。

#### H-6（High）D-5 宿敌保底 2001 的语义冲突与 PendingDrop 缺少宿敌快照

- 位置：`docs/designs/2026-12-19-game-loop-closure-design.md:152,282`、`docs/plans/2026-12-19-game-loop-closure-plan.md:339`；`src/game/systems/item/DropSystem.cpp:48,111-161,128-146,201-367,208-254,253,360,369-599,444,565-590`；`src/game/systems/item/DropSystem.hpp:23-35,48,70-71`；`src/game/systems/item/FragmentDropSystem.cpp:166-232`；`src/game/systems/item/ItemFactory.cpp:1195-1250`；`src/game/systems/item/InventorySystem.cpp:160-186`；`assets/data/materials.json`（id 2001）。
- 观察问题：
  1. `DropSystem.cpp:48` 定义 `kMaterialIdDimensionMapFragment = 2001`，`SpawnBiomeMaterialBonus` 对 2001 特判走 `FragmentDropSystem::CreateRandomFragment`（`:128-146`），生成 `ItemType::Consumable + MapFragmentComponent` 的随机地图碎片（仅 Terrain 类型 id 才为 2001，见 `FragmentDropSystem.cpp:166-232`）；而 `MaterialRegistry` 中 2001 “Dimension Fragment” 是 `ItemType::Material`（`materials.json`，经 `ItemFactory::createMaterial` 生成并被 `InventorySystem::pickUpItem:160-186` 自动入库 MaterialBank）。文档写“固定保底 1 枚维度碎片（材料 ID 2001）/材料 2001”，未说明走哪条生成路径；若实施直接复用 `SpawnBiomeMaterialBonus` 会得到随机地图碎片而非可入库材料 2001，反之则需绕开现有 2001 特判。
  2. `PendingDrop`（`DropSystem.hpp:23-35`）没有 `isNemesis`/`nemesisGoldValue` 快照字段；`DropSystem::update` 入队后立刻 `registry.remove<DropTableComponent>(entity)`（`DropSystem.cpp:253`），且 `s_pendingDrops` 每帧最多处理 8 个（`:71,257-363`），跨帧时击杀实体可能已失效/被回收，届时再 `try_get<NemesisComponent>` 不安全。必须在入队时快照宿敌标记与 `gold_value`。
  3. 旧 `GenerateDrops` 的宿敌金币位于 `rolls` 循环内（`:444,565-590`），新分支（`plan.md:339`）需明确“碎片与金币均为每次击杀仅一次”，不能按 roll 重复发放；`GenerateDrops` 仍为公开声明（`DropSystem.hpp:48`）且无调用者，建议删除或标记废弃并移除实现，避免后续误用。
- 修改建议：文档明确保底为可入库材料 `ItemFactory::createMaterial(registry, 2001, 1)`（直接在独立分支调用，不经过 `SpawnBiomeMaterialBonus` 的 2001 特判），或若意图是随机地图碎片则改写设计并统一 ID/文案；在 W1-T4 增加 `PendingDrop` 入队快照字段（`isNemesis`、`nemesisGoldValue`）与“每次击杀仅一次”说明，并删除/废弃 `GenerateDrops`；W1-T5 测试覆盖材料 2001 入库 MaterialBank 而非 MapFragment、跨帧队列与金币单次发放。

#### M-9（Medium）D-4 “0 堆分配” 门禁与现有 `std::queue<PendingDrop>` 冲突，缺少改造任务/检测机制

- 位置：`docs/designs/2026-12-19-game-loop-closure-design.md:281`、`docs/plans/2026-12-19-game-loop-closure-plan.md:311,342,379,401`；`src/game/systems/item/DropSystem.hpp:70`；`src/game/systems/item/DropSystem.cpp:208-254,360`。
- 观察问题：`DropSystem` 使用 `static std::queue<PendingDrop> s_pendingDrops`（底层 `std::deque`，首次入队及扩容会堆分配），计划未安排替换；W1-T5/D-4 却要求新增闭环热路径“0 堆分配断言”，代码与门禁直接矛盾。另 `SpawnBiomeMaterialBonus`/`FragmentDropSystem` 路径创建实体会涉及字符串（`item.name` 等）赋值，需界定断言覆盖范围。
- 修改建议：W1-T4 将 `s_pendingDrops` 改为固定容量环形缓冲（可顺带解决跨帧实体失效快照问题），或明确将队列内存排除在 0 分配断言之外；W1-T0 写清检测手段（全局 new/delete 计数或分配钩子）与覆盖场景。

#### M-10（Medium）D-2 伪代码含不存在的 API 名称，且对 EnemySpawnSystem 现状描述不实

- 位置：`docs/designs/2026-12-19-game-loop-closure-design.md:123`、`docs/plans/2026-12-19-game-loop-closure-plan.md:42-43,141,328-329`；`src/game/systems/skill/StatSourceContributor.cpp:616,649,694-732,853-861,1230,1232,1350`；`src/game/systems/world/EnemySpawnSystem.cpp:89,96-139,444-446,452`；`src/game/systems/world/CorruptionSystem.hpp:72`。
- 观察问题：
  1. `StatSourceContributor::UpdateStats` 不存在；真实函数为 `ContributeAttributeStats(entt::registry &, entt::entity)`（定义 `StatSourceContributor.cpp:616`，注册 `:1350`）。建议统一改为真实函数名与文件位置。
  2. `EnemySpawnSystem` 当前没有任何腐化 HP/伤害/护甲乘法，只有 `m_resonanceMods`（计算 `:96-139`，应用到 `minDamage/maxDamage/maxHealth` `:444-446`、速度 `:452`）；`plan.md:328` “**移除** EnemySpawnSystem 对 cStats 的腐化乘法”与 `design.md:123` “不再乘 healthMultiplier/statMultiplier” 容易被理解为现状存在该逻辑，应改为“不新增腐化乘法，保留既有 m_resonanceMods 初始化与表现不变”。
  3. `CorruptionSystem` 实际方法为 `calculateDoubleT7Chance()`（`CorruptionSystem.hpp:72`），不是 `plan.md:141` 的 `getDoubleT7Chance()`，按伪代码实现会编译失败。
  4. 需写明 `healthMultiplier` 与 `statMultiplier` 的具体落点（建议 `MaxHealth` 用 `healthMultiplier`、武器/物理伤害与 `Armor` 用 `statMultiplier`，在敌方终值上各应用一次），并注明 `StatsDirty` 重算会覆盖 `spawnEnemy` 写入的 `CombatStats`（`StatsSystem.cpp:610-619`、`StatSourceContributor.cpp:1230-1232`），`HealthComponent` 保持生成值，非梦魇不同步。
- 修改建议：按上述真实符号/现状修订设计 123 行与计划 42-43、141、328-329 行；在 W1-T3 明确乘算公式/落点与测试断言。

#### M-11（Medium）文档一致性与模块表残留矛盾

- 位置：`docs/designs/2026-12-19-game-loop-closure-design.md:4,184,272`、`docs/plans/2026-12-19-game-loop-closure-plan.md:6,17,20,52,394`。
- 观察问题：
  1. 用户已确认 D-2 延后，但 `design.md:4,272` 与 `plan.md:6,394` 仍写“D-1 ~ D-5 已全部定稿”，与 D-2 行内容矛盾（`design.md:279`、`plan.md:399` 写“延后”）；应改为“D-1、D-3、D-4、D-5 已定稿；D-2 延后”。
  2. `design.md:184` 残留“若 D-1/后续调整起始层”的旧引用，D-1 与起始层无关，应删除。
  3. `plan.md:17` 将 `DropSystem` 列入 `NoMoreDayGameWorld`，`plan.md:20` 又列在 `NoMoreDayGameItem`；真实路径 `src/game/systems/item/DropSystem.cpp`（Item 模块），应删除重复项并保持模块表与边界规则一致。
  4. `plan.md:52` 对全局档加载顺序给出两个备选（先注入 `SharedContext` 或 `loadGlobal` 显式接收 vault/storage 引用），应选定一个方案写死（推荐先注入 `SharedContext` 再 `loadGlobal`，现状 `Game.cpp:314` 早于 `:323-327` 已确认）。
  5. `design.md:198` “Section 9（或伴随的元数据段）”应统一为确定格式（见 H-5）。
- 修改建议：按上述逐项修正文案与模块表、加载顺序；修正后无需重开已关闭项。

### 剩余风险

- 本轮仍为静态审查，未运行 `run_prechecks.py`、`build.bat` 或 CTest；`CorruptionSystem` 是否还有其他调用点、`ItemSideTables` 现有数据结构细节、`AchievementSystem` 热路径分配对 D-4 断言的潜在影响需在 W1-T0/W2-T1 实施前实跑确认。
- `HeirloomScaling`/`HeirloomComponent` 生产侧写入路径仍仅来自既有 `HeirloomVault` 代码；W2 实施时需同步确认没有其他脚本/数据驱动路径绕过 `ItemStorageService`。
- `getDoubleT7Chance` 已确认不存在，真实为 `calculateDoubleT7Chance()`；其余伪代码 API 名称在实施前建议整体对照源码做一次编译级核对。

### 下一步动作

1. 修订两份文档关闭 B-4、H-5、H-6、M-9、M-10、M-11（主要是 W1-T3/T4/T5、W2-T1/T3/T5 的实现细节与验收测试）；无需重新讨论 D-2。
2. 修订完成后进入实施；实施前执行 W1-T0 基线采集与 `run_prechecks.py --build-dir build-ninja --force`，实施后按 `docs/workflows/review.md` 追加跟进审查轮次并附构建/测试日志证据。

---

## 第三轮复核（2026-12-19，修订合并后关闭确认）

- **审查目标**：确认第二轮 B-4、H-5、H-6、M-9、M-10、M-11 已合并进设计与计划，且未引入新的文档矛盾。
- **审查输入**：`docs/designs/2026-12-19-game-loop-closure-design.md`（284 行）、`docs/plans/2026-12-19-game-loop-closure-plan.md`（407 行）。
- **方式**：对照源码结论逐项核对文档修订（`SaveManager.cpp`/`ItemPersistenceCodec.*`/`ItemStorageTypes.hpp`/`ItemSideTableData`/`DropSystem.*`/`FragmentDropSystem.cpp`/`ItemFactory.cpp`/`InventorySystem.cpp`/`StatSourceContributor.cpp`/`CorruptionSystem.hpp`/`EnemySpawnSystem.cpp`）；静态审查，未运行构建/测试/预检。
- **结论**：**通过（可进入实施；实施阶段须以实跑基线与预检证据验证）**。

### 发现项（均已关闭）

- **B-4 关闭**：设计 §3.5 与 W2-T1/W2-T5 已明确 `charDirtyMask = All & ~(SharedStash | HeirloomVault)`、`loadCharacter` 保留活体宝库、`saveGlobalAsync` 快照显式复制宝库槽位/模板元数据/引用 Instances 与 SideTables，并将 `HeirloomVault` 纳入全局 dirty mask/markClean；`Game::init` 写死先注入 `SharedContext` 再 `loadGlobal`。
- **H-5 关闭**：已选定 `ItemSideTableData::heirloom_active_this_run` 作为角色侧载体（保持 192 字节 `ItemInstance` 不变），Section 3 随 `ITEM_STORE_BINARY_VERSION` 4→5 追加字段（兼容 v2–v5 默认 0）；Section 9 v5 编码布局、v4 旧档补缺省、CRC/长度/版本失败 fail-closed 均已写死；`ProjectStoredEquipmentItem`/投影 + `ItemSerialization` 还原 `HeirloomComponent` 已列入 W2-T1；`SealHeirloom`/`RemoveHeirloom`/`BuildHeirloomVaultView` 与 `autoDeposit` 拦截点（`ItemStorageService.hpp:51`）已明确并配测试。
- **H-6 关闭**：D-5 统一为可入库材料 2001，经 `ItemFactory::createMaterial(registry, 2001, 1)` 直接生成，明确不得经过 `SpawnBiomeMaterialBonus` 的 2001 随机地图碎片特判；`PendingDrop` 入队快照 `isNemesis`/`nemesisGoldValue`，金币/材料每次击杀仅一次且不置于 roll 循环；删除 `DropSystem::GenerateDrops` 已写入设计/W1-T4/验收。
- **M-9 关闭**：`DropSystem::s_pendingDrops` 改为固定容量环形缓冲并纳入 0 堆分配断言；W1-T0 明确检测方式（new/delete 计数或分配钩子）与实体生成/名称字符串排除边界。
- **M-10 关闭**：D-2 已改为真实符号 `ContributeAttributeStats(entt::registry&, entt::entity)`（`StatSourceContributor.cpp:616`，注册 `:1350`）与 `calculateDoubleT7Chance()`；明确 `EnemySpawnSystem` 现状无腐化乘法、不新增、保留既有 `m_resonanceMods`；乘区映射为 `MaxHealth×healthMultiplier`、武器伤害与 `Armor×statMultiplier`，仅 `NightmareRuntimeSnapshot.isActive == true` 生效，常规裂隙不回写。
- **M-11 关闭**：状态/标题统一为“D-1、D-3、D-4、D-5 已定稿；D-2 延后”；旧 D-1 残留引用已删除；模块表修正 `DropSystem` 真实路径 `src/game/systems/item/DropSystem.cpp`；加载顺序写死单方案；计划 2.7 伪代码注释与设计 §3.5 同步更新。

### 剩余风险与下一步

- 本次仍为静态复核；未运行 `build.bat`、`run_prechecks.py --build-dir build-ninja --force` 与 CTest。实施从 W1-T0 基线采集开始，完成后按 `docs/workflows/review.md` 追加实施后跟进审查并附日志证据。
- `ItemPersistenceCodec` v5 与 Section 3 布局变更需在 W1-T0/W2-T1 前补齐编码器/解码器单测（旧 v2–v4/v5 兼容与 fail-closed 原文件不变），避免实施期才发现版本兼容问题。

---

## 第四轮实施后审查（2026-12-19，Wave 1 代码变更复核）

- **审查目标**：对 Wave 1（W1-T0~T5）已落地的 30 个修改文件 + 3 个新增文件做实施后审查，确认是否满足设计/计划、验收合同及代码规范，并识别回归风险。
- **方式**：按宿敌/属性/掉落、玩法闭环/UI/状态生命周期、测试与性能、架构与模块边界分路并行复核；关键结论由审查者二次读取源码、diff、计划/设计原文及 `git status`/`git diff --stat` 核对。**本轮为代码复核，未重新运行构建、CTest 或预检脚本**；构建/测试结果引自 `docs/dev-log.md:98-115`（closure.Unit 9/9、closure.Performance 2/2、`run_prechecks.py --force` 通过），不替代本轮实跑证据。
- **变更边界**：`git status --short` 显示 30 个 modified（含计划列出的 `EndgameModifierMounting.hpp`、`EndgameModifierContract.cpp`、`GameLoopClosureWave1Tests.cpp` 等）+ 3 个 untracked（`src/game/foundation/components/EndgameModifierMounting.hpp`、`tests/performance/GameLoopClosurePerformanceTests.cpp`、`tests/unit/GameLoopClosureWave1Tests.cpp`）；`git diff --stat HEAD` 为 30 files changed, 1411 insertions(+), 624 deletions(-)。未发现 Wave 2 文件（`LeaderboardSystem`/`HeirloomVault`/`SaveManager` 等）被改动。
- **结论**：**修改**

### Blocker

#### B-5（Blocker）宿敌实体的定制战斗属性会在生成后首个 `StatsSystem::update` 被重算覆盖
- 位置：`src/game/systems/nemesis/NemesisGenerator.cpp:311-387`（写入 `damage_multipliers[0]=2.5*stat_mult`、`resistances[*]=0.75`、`attack_speed=1.5`、`armor=200*stat_mult`、`max_health=5000*stat_mult`、`HealthComponent.max/current=combat.max_health`，末尾 `emplace<StatsDirty>`）；`src/game/systems/skill/StatSourceContributor.cpp:58-100`（`ResetCombatStats` 将 `damage_multipliers` 重置为 `1.0f`、`resistances` 重置为 `0.0f`、攻速重置为默认值并覆盖血量/护甲），`:1239-1249` 的 D-2 块仅处理梦魇倍率、无 `Nemesis` 分支，`:1295-1306` 写回 `HealthComponent.max/current`；`src/game/contracts/impl/StatsSystem.cpp:616` 起对 `StatsDirty` 实体重算。
- 观察问题：`NemesisGenerator` 给宿敌挂载 `StatsDirty` 后，`StatsSystem` 下一帧会通过属性管线用等级/基础属性重新计算并覆盖上述宿敌专属值；`NemesisTag` 未被任何重算保护逻辑识别（`StatSourceContributor.cpp`/`StatsSystem.cpp` 中无宿敌分支）。此外，`StatsSystem` 当前只在梦魇激活时同步 `HealthComponent.max`（`StatsSystem.cpp` 相关分支），常规裂隙中宿敌重算后会留下 `HealthComponent.max` 与 `CombatStats.max_health` 不一致。
- 测试缺口：`tests/unit/GameLoopClosureWave1Tests.cpp:419-493` 只断言组件/ID/落盘，没有“生成宿敌 → `StatsSystem::update` → 属性保留”的断言，无法证明设计 §3.3 与计划 W1-T3 的“重算不丢失宿敌基础战斗属性”。
- 建议：在重算链路保护宿敌基础战斗属性（由 `NemesisComponent` 或生成时基准值恢复，注意与 D-2 梦魇乘区的先后顺序），并明确 `HealthComponent.max` 的同步策略；补充重算后伤害倍率/抗性/攻速/护甲/血量断言。

#### B-6（Blocker）`DropSystem::update` 在 EnTT 视图遍历中移除被视图包含的组件
- 位置：`src/game/systems/item/DropSystem.cpp:207` `registry.view<KilledTag, DropTableComponent, Position>()`，`:214` 遍历，`:281` `registry.remove<DropTableComponent>(entity)`（遍历体内还通过 `view.get<>` 解引用该实体）。
- 观察问题：`DropTableComponent` 正是该视图的组件池；在遍历中移除会导致视图迭代器/组件引用失效（跳过后续实体、重复处理或未定义行为），违反 EnTT 安全约束（`conductor/code_standard.md:36-38`）。同帧多击杀时症状明显。`Dist` 需保留“入队即移除、避免重复入队”语义，但应改为“先收集待入队实体/快照，遍历结束后统一 `remove`”。
- 建议：拆分为快照收集与遍历后移除两阶段，并补同帧多个可掉落击杀的回归测试。

### High

#### H-7（High）进行中常规裂隙的维度之门弹窗缺少「无尽梦魇」入口
- 位置：`src/game/application/states/GameplayState_Rift.cpp:92-127`（仅 `resumeRect`/`startNewRect`/`cancelRect` 三按钮），`:191-203` 同样只渲染“继续/新开/取消”；`GameplayState.cpp:457-465` 在有进行中裂隙时固定进入该弹窗。
- 偏离：设计 §3.2 要求四按钮「继续裂隙 / 新开裂隙 / 无尽梦魇 / 取消」。当前玩家在常规裂隙未结束时无法从维度之门转入无尽梦魇（只能放弃/打完），入口合同不完整。

#### H-8（High）`StartNightmareRun` 未 `ClearRiftInstanceData`，且梦魇目标等级未加玩家等级
- 位置：`src/game/application/states/NightmareFloorState.cpp:79-96`（`startRun(floor)` + `Sync` + `RequestTransition(..., floor, Start)`，无清裂隙数据、无玩家等级）；`:171-175`（推进时 `targetLevel = static_cast<int>(nextFloor)`）；`src/game/application/states/DimensionalLevelSelectState.cpp:198-202`（直接调用 `StartNightmareRun`，未预先清理）。
- 观察问题：
  1. 入口缺 `ClearRiftInstanceData`，残留 `ActiveDimensionalState` 字段可能被 `ItemFactory`/`DropSystem` 读取旧 `calculatedRarity` 等（读取处不检查 `isActive`），使梦魇继承旧裂隙奖励/词缀数据。
  2. 进入和层间推进目标等级都应使用 `max(playerLevel,1)+currentFloor/nextFloor`，当前仅为层号，导致梦魇怪物等级与掉落 `areaLevel` 低于设计。
- 建议：在统一的梦魇开局/层间推进函数中清理裂隙数据、读取玩家等级并计算目标等级，并补入口与推进测试。

#### H-9（High）`NightmareFloorState` 下一层预览显示当前层数据，且缺少下一层 Boss 提示
- 位置：`src/game/application/states/NightmareFloorState.cpp:345-381`（`calculate*` 全部基于当前层 `m_floor`，`:318-343` 展示当前腐化/峰值 DPS），`:309-315` 仅当前层为 Boss 层时显示“首领层已通关”。
- 偏离：设计 §3.2 要求展示下一层 `currentFloor+1`、预计腐化 `(nextFloor-1)*kCorruptionPerFloor`、`nextFloor%10==0` 是否 Boss 层，以及下一层的血量/属性/掉率/经验/双 T7 几率。当前预览和 Boss 判断都是已通关的当前层，会误导玩家；建议抽出纯函数生成下一层预览并补单测。

#### H-10（High）宿敌 HUD 提示与死亡结算通知未实现
- 位置：`src/game/application/states/NightmareFloorState.cpp:122-137` 消费死亡结算后仅 `LOG_INFO`；`GameplayState.cpp:495-511` 生成宿敌后未写入 HUD 上下文；全仓 UI 未发现宿敌提示/死亡通知渲染（`MonsterHealthBar*` 仅有枚举颜色）。
- 偏离：设计 §2.2/§2.3 及 W1-T4 明确要求“生成后同步 HUD 宿敌提示”和死亡结算通知。当前玩家无法看到宿敌的位置/存活/进化阶数及死亡结算信息。

#### H-11（High）排行榜 W1 结算只 `save()` 不 `load()`，且写入非原子，会跨会话覆盖/损坏记录
- 位置：`src/game/application/states/NightmareFloorState.cpp:98-120`（`addEntry` + `save()`）；`src/game/application/states/LeaderboardSystem.hpp:141-169`（`std::ofstream` 直接写目标文件）；全仓未发现 `LeaderboardSystem::Get().load()` 调用；`:83-84` 日志仍记录 `m_entries.back()`。
- 观察问题：进程重启后 `m_entries` 为空，W1 首次结算会写出只含本次条目的 JSON 并覆盖旧记录；保存中途崩溃会留下截断文件；日志记录的条目与刚写入条目不一致。虽然设计与计划把“启动 load / 退出 save”安排到 W2-T4，但 W1 验收已要求死亡/ESC 结算在回城前 `addEntry+save`，因此数据覆盖已在 W1 实际生效，属于跨波次数据完整性风险。建议 W1 至少在 `Game::init` 调一次 `load()`，并改为临时文件 + rename 的原子写；日志记录本次 entry。

#### H-12（High）NEW GAME / 返回主菜单未清理梦魇/裂隙上下文，旧局状态泄漏到新局
- 位置：`src/game/application/states/MainMenuState.cpp:70-91`（NEW GAME 仅 `registry->clear()`，不会清 `registry.ctx()`；CONTINUE `:92-118` 同样无清理）；`src/game/application/states/GameplayState.cpp:241-287`（`OnExit` 无 `CorruptionSystem`/上下文重置）；`CorruptionSystem` 为进程级单例，全仓仅 `NightmareFloorState.cpp:118` 调用 `resetRun()`。
- 观察问题：从暂停返回主菜单后开新游戏，`CorruptionSystem::isActive()` 仍为 true，ctx 中 `NightmareRuntimeSnapshot`、`ActiveDimensionalState`、`PendingDeathSettlement` 等残留；新角色在城镇会按“梦魇 active”逻辑阻塞入口/非城镇地图按梦魇倍率运行，构成状态泄漏。建议 NEW GAME/返回菜单流程统一重置 `CorruptionSystem`（至少 `resetRun`，按需 `reset`）并清理 ctx 梦魇/裂隙/结算 POD，补生命周期回归测试。

### Medium / Low

#### M-12（Medium）W1-T5 测试覆盖低于计划验收，若干关键条款无自动化证据
- `tests/unit/GameLoopClosureWave1Tests.cpp` 共 9 个 `TEST_CASE`、`tests/performance/GameLoopClosurePerformanceTests.cpp` 2 个；未发现以下验收点的直接测试：宿敌 `StatsDirty` 重算属性保留（见 B-5）、`DropSystem` 遍历移除组件回归（B-6）、传送门唯一性与无生产 `PortalType::Dungeon`、梦魇入口/下一层预览/模态与 ESC 结算、死亡 `PendingDeathSettlement` 恰好消费一次并先于回城落盘、`NemesisDataStore` 异步写失败不丢 dirty、常规裂隙 `m_resonanceMods.hpMultiplier` 既有行为回归。
- 性能测试覆盖了 Hot path 零分配子集（含 StatsDirty、DropSystem 固定缓冲等），但未覆盖完整宿敌生成/掉落实体流程；不能仅凭 2 个性能 case 宣称闭环热路径全部零分配。

#### M-13（Medium）宿敌稀有度写成 `EnemyRarityComponent::BOSS` 而非 `NEMESIS`
- 位置：`src/game/systems/nemesis/NemesisGenerator.cpp:333-334`（注释 `// Use BOSS for now`）；`EnemyComponent.hpp:197` 已定义 `NEMESIS=4`；`MonsterHealthBarSystem.cpp:174`/`MonsterHealthBarController.cpp:50` 对 `NEMESIS` 有专门红色显示；`DropSystem.cpp:265-266` 对 BOSS 额外 +3 rolls。
- 结果：宿敌血条颜色按普通 Boss 显示，且掉落会额外获得 BOSS 掷骰；应改为 `NEMESIS` 并核对 `MonsterScaling`/`XPAwardingSystem`/掉落逻辑对 NEMESIS 的处理，补 UI/掉落断言。

#### M-14（Medium）`NemesisDataStore` 异步写失败会丢 dirty，公共字段绕过锁
- 位置：`src/game/foundation/data/NemesisDataStore.hpp:69-111`（`:94` 在异步写之前就 `m_dirty.store(false)`，写失败只返回 false 不恢复脏标记）；`:380-383`（`faction_aggro/kill_affix_history/active_nemesis`）及 `:488`（`next_nemesis_id`）仍为公开成员。
- 结果：异步 `WriteFileAtomic` 失败后本次宿敌进度不再被重试落盘，进程退出即丢失；公共成员使生产代码可绕锁读写，违反设计 §3.3“所有字段访问经互斥锁保护方法”的约束。应只在写成功后清 dirty（失败重新置脏），并收紧公共成员访问。

#### M-15（Medium）计划/设计与实现存在漂移，计划 W1 全部未勾选
- `docs/plans/2026-12-19-game-loop-closure-plan.md:312-346` 所有 W1 任务仍为 `- [ ]`，DoD/验收状态未更新。
- 实现与文档不一致：`recordHighestFloor` 实际在 `GameplayState::OnUpdate` 每帧调用而非设计 §3.2 的 `OnEnter` 只调用一次；`SyncNightmareContext` 每帧调用而非仅状态变化/峰值刷新时；`SpawnNemesisIfReady` 无生产调用，生产路径直接 `SpawnNemesis` + `ConsumeNemesisTrigger`；`CorruptionSystem` 用独立 `m_active` 而非 `currentFloor > 0`，`fromJson` 可产生两者不一致状态；DPS 峰值在每个样本立即更新而非按完成桶更新。
- 建议：修复后同步文档与计划勾选，或明确修订设计口径，避免后续按旧合同验收。

#### M-16（Medium）弹窗 ESC 输入判断错误
- 位置：`src/game/application/states/GameplayState_Rift.cpp:83-84,121-122,161-162`：`mouseReleased && (CheckCollision... || IsKeyPressed(KEY_ESCAPE))`。仅按 ESC 时 `mouseReleased` 为假，无法关闭弹窗；应把 `IsKeyPressed(KEY_ESCAPE)` 从 `mouseReleased &&` 中拆出。

#### L-6（Low）其他一致性项
- `PortalSystem` 的 `m_lastTriggeredPortal` 在场景切换后未显式清空，新场景若复用旧实体 ID 可能造成首个传送门不触发（`PortalSystem.cpp` 相关成员）；建议切场景时重置。
- `GameplayState.cpp:494` 无条件 `FactionAggroSystem::Update`，而生成宿敌分支仅非 Town 执行，建议合并条件避免城镇无效更新与语义误读。
- `Game::init` 先 `loadGlobal` 后注入 `SharedContext` 属计划 W2-T1 调整项，本轮不计为 W1 缺陷，但应保留为已知未完成项。
- 弹窗/预览使用原始像素布局并由字号反推缩放，建议与非模态 UI 统一逻辑分辨率/缩放接口，实机复核命中区域与文字居中。

### 本轮已确认符合设计/计划的部分（静态核对）
- W1-T1：终局修饰器固定容量去重与挂载纯函数、`WorldState` POD、`EndgameModifierContract` 接口迁移、`SceneManager` 删除重复 `STAIRS_DOWN` 传送门循环、未生成生产 `PortalType::Dungeon`。
- W1-T2：腐化系统接口与生态轮换、DPS 环形桶固定容量、传送门在梦魇激活时优先写 `PendingNightmareFloorTag`、`CombatSystem` 死亡后写 `PendingDeathSettlement` 与回城请求且不直接触碰排行榜、`GameplayState` 最前端消费死亡结算（先于回城处理）。
- W1-T3：Boss 层首怪强制 BOSS、D-2 梦魇倍率在属性终值单次应用、`StatsSystem` 梦魇下同步 `HealthComponent.max`、掉落难度/MF/经验倍率接入；但需修复 B-5 宿敌重算。
- W1-T4：宿敌 ID 单次生成/复用、组件清单、落点有界搜索、阵营仇恨回调无 IO、固定 512 容量掉落环形缓冲、材料 2001 用 `ItemFactory::createMaterial` 独立发放且金币仅一次、异步原子写与主线程 Flush（仍需修复 M-14 及 B-6）。
- W1-T5：两个 CTest 目标存在；dev-log 记录 9/9 单元测试、2/2 性能测试与预检通过；但覆盖缺口见 M-12，且本轮未重新执行验证。

### 建议修复顺序
1. 先修 B-5、B-6（正确性/迭代安全），补对应回归测试。
2. 修 H-7~H-12（入口/预览/等级/清状态/HUD/排行榜/生命周期），并补入口、结算、预览、生命周期的单元测试。
3. 修 M-13、M-14、M-16 及 M-15 文档同步，补异步写失败、普通裂隙回归与零分配覆盖。
4. 重新执行 `build.bat novalidate` / `build.bat test novalidate` / `run_prechecks.py`，并在实机确认梦魇入口、HUD、弹窗缩放、倒计时与排行榜持久化；全部通过后再更新计划勾选与关闭本审查。

### 剩余风险
- 本轮仅静态复核；源码之外的行为（梦魇实时刷怪节奏、真实战斗手感、不同分辨率 UI 布局、宿敌异步落盘失败重试、跨进程排行榜恢复）需在修复后实机/测试验证。
- 多路审查对同一缺陷的命名/层级略有差异，已由审查者合并为上述条目；B-6、H-11 等涉及 EnTT/持久化生命周期，修复时需避免引入新的结构性修改或跨波次范围扩张。

## 第五轮复核（2026-12-20，审查问题修复验证与最终结论）

- **审查轮次**：第五轮（最终）；前四轮记录保留。
- **审查目标**：按用户要求核对第四轮提出的 Blocker/High/Medium/Low 问题是否已在 Wave 1 代码、测试、计划与日志中闭环，并重新运行构建/预检/测试门禁。
- **输入**：设计 `docs/designs/2026-12-19-game-loop-closure-design.md`、实施计划 `docs/plans/2026-12-19-game-loop-closure-plan.md`、审查标准 `docs/workflows/review.md`、`docs/dev-log.md`、`docs/reviews/2026-12-19-game-loop-closure-review.md:359-451`（第四轮原文）、当前 `git diff HEAD` / `git status --short` 与构建/测试输出。
- **变更文件边界**：`git status --short` 显示 37 个已跟踪修改 + 3 个新增文件（`src/game/foundation/components/EndgameModifierMounting.hpp`、`tests/performance/GameLoopClosurePerformanceTests.cpp`、`tests/unit/GameLoopClosureWave1Tests.cpp`）；`git diff --stat HEAD` 为 37 files changed, 2054 insertions(+), 696 deletions(-)（最后仅清理 `DimensionalLevelSelectState.cpp` 行尾空白，不改变语义）；已逐项复核 `src/app/Game.cpp`、`src/game/application/states/*`、`src/game/contracts/impl/StatsSystem.cpp`、`src/game/foundation/components/*`、`src/game/foundation/data/NemesisDataStore.hpp`、`src/game/systems/{combat,item,nemesis,skill,world}/*` 与测试/文档变更，未触碰 Wave 2 专属实现范围。
- **方式**：代码实现/静态复核 + 实际执行 `build.bat all`、`run_prechecks.py --build-dir build-ninja --force`、closure Unit/Performance 与全量非性能 CTest；本轮仍无交互式 GUI 实机烟测，性能数字来自同机 3 次中位数。
- **范围对齐**：W1-T0~T5 全部对齐设计与计划（契约/固定容量修饰器、梦魇状态机与入口、刷怪/掉落/XP、宿敌闭环与安全点生成、测试与性能门禁）；计划 W1-T0~T5 已勾选，设计 D-1 等 Wave 2 条目保持未实现。
- **质量与风险评估**：对照 `conductor/code_standard.md`/`tech-stack.md` 复核了热路径零堆分配、EnTT 视图修改安全（`DropSystem` 延迟删除）、属性重算与梦魇倍率单次应用、异步持久化失败脏标记、原子排行榜写入、生命周期清理及 0 分配性能断言；未发现新增 Blocker/High 残留。
- **结论**：**提交**（全部第四轮发现的 Blocker/High/Medium 已在代码中处理；M-12 的剩余已知测试限制与未实机烟测显式列为风险，不阻塞本次代码提交）。
- **最佳实践建议**：本轮发现的修复已闭环，无需额外阻塞性修改；后续为 `PortalSystem::SpawnTownPortal` 增加 Raylib 窗口/资源注入集成测试，并将实机 UI 缩放与弹窗命中区域纳入最终烟测。

### 关闭项与证据
- **B-5 关闭**：`src/game/systems/skill/StatSourceContributor.cpp` 在敌方梦魇属性重算/终局修正后恢复基础战斗属性，保留梦魇加成并避免重算叠乘；`src/game/systems/combat/CombatSystem.cpp` 死亡只写待结算快照，由 `GameplayState` 统一消费。
- **B-6 关闭**：`src/game/systems/item/DropSystem.hpp/.cpp` 改为固定容量 512 环形缓冲，`ProcessPendingDrops` 延迟删除，避免 EnTT 视图遍历中移除组件；空队列快路径保持零分配。
- **H-7 关闭**：`src/game/application/states/GameplayState_Rift.cpp` 已分离 ESC 模态输入并补齐梦魇入口按钮。
- **H-8 关闭**：`src/game/application/states/NightmareFloorState.cpp` 的 `StartNightmareRun`/`ResolveNightmareTargetLevel` 使用目标层并加玩家等级，进入前清理裂隙实例数据。
- **H-9 关闭**：`NightmareFloorState.cpp` 预览基于 `currentFloor + 1`，下一层首领层（10 的倍数）显示“首领层/首位敌人强化为 Boss”提示；纯函数 `BuildNightmareFloorPreview` 可单测。
- **H-10 关闭**：`GameplayState` 渲染并消费 `GameplayNoticeState`；`NemesisGenerator.cpp`、`FactionAggroSystem.cpp`、`NightmareFloorState.cpp` 在宿敌现身/击败/逃离及死亡结算时写入通知。
- **H-11 关闭**：`src/game/application/states/LeaderboardSystem.hpp` 保存至临时文件后 rename 原子替换；`src/app/Game.cpp` 与 `NightmareFloorState` 接入启动 `load()` / 退出 `save()`。
- **H-12 关闭**：`src/game/application/states/MainMenuState.cpp` 新增 `ResetTransientRunState`，NEW GAME/返回菜单清理梦魇、裂隙、掉落队列、DPS 窗口、宿敌上下文与通知；`PortalSystem::ResetTransientState()` 在场景切换清理 `m_lastTriggeredPortal`。
- **M-12 部分关闭/已记录**：新增 `tests/unit/GameLoopClosureWave1Tests.cpp` 共 18 个用例、270 assertions，覆盖契约固定容量、梦魇目标层与预览、宿敌生成/击杀回调、掉落保底与环形队列、Catastrophe/终结局、元数据与存档等；`PortalSystem::SpawnTownPortal` 唯一性/类型测试因依赖私有 Raylib 资源且在纯单测中无法直接构造，未强行加入，保留为已知缺口。
- **M-13 关闭**：`NemesisGenerator.cpp` 稀有度使用 `EnemyRarityComponent::NEMESIS`。
- **M-14 关闭**：`NemesisDataStore.hpp` 将 `faction_aggro`/`kill_affix_history`/`active_nemesis` 移入私有锁保护区，异步写失败不清除脏标记并按生成号重试。
- **M-15 关闭**：`docs/plans/2026-12-19-game-loop-closure-plan.md:312-343` W1-T0~T5 全部勾选；设计与实现漂移项在 `docs/dev-log.md` 记录。
- **M-16 关闭**：`CorruptionSystem.hpp` 移除独立 `m_active`，仅以 `currentFloor > 0` 判定活跃；DPS 样本环形桶仅满桶时更新峰值，`fromJson`/`ToJson` 规范化。
- **L-6 处理**：`GameplayState.cpp:236` 场景切换重置 `PortalSystem` 瞬态；`FactionAggroSystem::Update` 仅在非 Town 更新；`Game::init` 加载顺序与 UI 缩放/实机布局按计划保留为 Wave 2/实机风险。

### 最终验证证据
- `cmd /c build.bat all`（Ninja/`build-ninja`，RelWithDebInfo）EXIT=0。
- `python scripts/run_prechecks.py --build-dir build-ninja --force` EXIT=0（全部 OK，含模块边界/资源/ modifier 契约等）。
- `ctest --test-dir build-ninja -R "^nmd\.tests\.closure\.(Unit|Performance)$" --output-on-failure`：2/2 passed（Unit 1.71s、Performance 0.46s）。
- `ctest --test-dir build-ninja -R "^nmd\.tests\.ci\.nonperf\." --output-on-failure`：4/4 passed（17.39s）。
- 此前同提交下 VS 全量 `bin\NoMoreDayTests_Unit.exe`：1358/1358 passed、116504 assertions；closure Unit 18/18（270 assertions）；closure Performance 2/2（22 assertions），median `mean_ms=0.00706636`、`p95_ms=0.0071`、`p99_ms=0.0081`（基线 `0.0399137/0.0609/0.0714`）。
- `git diff --check` 无空白错误（2026-12-20 复跑）。

### 剩余风险与下一步
- 仅完成自动化/无头门禁，仍缺交互式实机 GUI 烟测：梦魇进层弹窗文案排版、死亡回城排行榜落盘、宿敌实际刷出与提示显示、掉落拾取体验、不同分辨率命中区域。
- `PortalSystem::SpawnTownPortal` 唯一性/类型自动化覆盖（M-12 剩余项）建议在具备 Raylib 窗口/资源注入的集成测试中补齐。
- Wave 1 改动尚未提交；等待用户确认后按仓库提交流程提交，提交信息需涵盖设计 W1-T0~T5 与审查修复。

## Wave 2 审查跟进（2026-12-20）

- **审查对象**：`docs/plans/2026-12-19-game-loop-closure-plan.md` W2-T1~W2-T5、`src/game/systems/item/*`、`src/game/application/{states,persistence,ui}/*`、`src/app/Game.cpp`、Wave 2 单测/性能用例与 `docs/dev-log.md`。
- **首轮结论**：修改。发现 B1/B2（阻挡）、H1~H4、M1~M4、L1~L4。
- **复审结果**：**提交**（阻断/高危问题已闭环；无关性能基准与环境 GPU 门禁不作为本波阻塞项）。
- **问题关闭证据**：
  - **B1**：`HeirloomVaultState.cpp` 祭坛候选与封存优先读取真实 ECS `InventoryComponent` 物品，封存后消耗 ECS 原件并写入 `ItemStorageService` 权威宝库；`SaveManager.cpp` 读档把存储背包物品投影回 ECS、存前回写 ECS 背包/装备到存储侧表并保留预置权威装备；新增真实 ECS 祭坛封存与背包装备存档往返用例通过。
  - **B2**：`StashSystem::canStoreItem` 拒绝 `HeirloomComponent::is_active_this_run` 副本，真实共享仓入口测试断言通过；`ItemStorageService::autoDeposit` 拒绝保持。
  - **H1**：`LeaderboardSystem::save` 失败回退改为 `copy_file(overwrite_existing)`，不再先删除目标文件。
  - **H2**：`SaveManager` 全局保存改 single-flight worker 排队写最新快照并统一完成等待；`Game::cleanup` 调用 `flushGlobalSaveSync` 阻塞落盘；并发两次 `saveGlobalAsync` + `flushGlobalSaveSync` 测试通过。
  - **H3**：补强 v4 完全缺失 Section 9 兼容、版本错误 fail-closed、损坏档备份断言及真实 ECS/共享仓接线测试；dirty mask 采用显式域掩码 + 保存后重建缓存契约落实。
  - **H4**：移除 `HeirloomVault::addHeirloom/removeHeirloom` 写入口，旧测试迁移到 `ItemStorageService::SealHeirloom/RemoveHeirloom + BuildHeirloomVaultView`。
  - **M1~M4/L1~L3**：Toast 191 字节 UTF-8 边界修复；投影按宝库模板元数据恢复 `created_timestamp/display_name` 等字段；移除不可达默认成就 `first_legendary/max_corruption`；成就与排行榜损坏档保存前生成 `.corrupt.bak`；`Game::init`/读档失败补告警；宝库满容量冗余判断清理。
- **复验命令与结果**：
  - `cmd /c build.bat unit` EXIT=0；`ctest --test-dir build-ninja -C RelWithDebInfo -R "^nmd\.tests\.closure\." --output-on-failure` 2/2 passed（Unit 1.65s、Performance 0.46s）。
  - `cmd /c build.bat test` EXIT=0（全测试目标重编）；`ctest ... -R "^(nmd\.tests\.ci\.nonperf\.Integration|nmd\.tests\.integration\.Integration|nmd\.tests\.closure\.Unit|nmd\.tests\.closure\.Performance)$"` 4/4 passed。
  - 全量非 performance CTest 74 项中仅 `SkillFrameworkV2Benchmark.Perf`（同机 `robustRatio=1.22675 > 1.15`）与 `nmd.tests.gpu.hardware`（环境缺少 `FixtureRenderDriver`，NO_GO）失败，均不涉及 Wave 2 改动路径。
- **剩余风险**：尚未进行交互式 GUI 实机烟测；改动尚未提交，等待用户确认。

## Wave 2 整体复审（2026-12-20，对照设计与方案）

- **审查目标**：`docs/plans/2026-12-19-game-loop-closure-plan.md` Wave 2（W2-T1 ~ W2-T5）及对应 `docs/designs/2026-12-19-game-loop-closure-design.md` 的端到端闭环实现。
- **审查轮次**：跟进审查 / Wave 2 整体复审。
- **结论**：**修改**。本轮仅做只读代码/文档审查并追加本报告，未修改实现。
- **审查标准**：`docs/workflows/review.md`、`conductor/code_standard.md`、`conductor/tech-stack.md`。
- **输入与验证证据**：
  - 设计：`docs/designs/2026-12-19-game-loop-closure-design.md`（尤其 §3.5、§4.2、§5 Wave 2、D-1/D-4）。
  - 计划：`docs/plans/2026-12-19-game-loop-closure-plan.md` W2-T1~W2-T5、§4 性能门禁、§5 DoD。
  - 工作树：`git status --short` 显示 38 个已跟踪变更文件（含文档及 `settings.json`）、4 个未跟踪文件：`src/game/foundation/components/HeirloomAltarComponent.hpp`、`src/game/foundation/components/HeirloomScaling.hpp`、`src/game/systems/item/HeirloomVault.cpp`、`tests/unit/GameLoopClosureWave2Tests.cpp`；另有 `settings.json` 非 Wave 2 源码变更待归属确认。
  - 本轮复跑：`ctest --test-dir build-ninja -C RelWithDebInfo -R "^nmd\.tests\.closure\." --output-on-failure` → **2/2 passed**（Unit 1.77s，Performance 0.51s）。
  - 前轮构建/门禁证据（本次未重新执行完整构建、全量非性能 CI 和 `run_prechecks.py`）：`build.bat` / `build.bat unit` / `build.bat test` 曾 EXIT=0，非性能 CI 74 项中 2 项失败属已知环境/基准问题（`SkillFrameworkV2Benchmark.Perf` 同机比率 `1.22675 > 1.15`、`nmd.tests.gpu.hardware` 缺 `FixtureRenderDriver`）。
- **范围对齐**：Wave 2 的 D-1 单权威模型、旧档兼容、祭坛模态、传家宝选用/发放、穿戴豁免与缩放、成就/排行榜/Toast 均已建立落点；但 ECS 与 storage 轨的同步语义、祭坛封存数据保真、`autoDeposit` 全仓库拦截、持久化失败闭环与 D-4 性能证据仍未满足设计验收，故不能判定提交。
- **质量与风险评估**：按 `docs/workflows/review.md` 硬否决项，存在可能造成物品复活/丢失、损坏档被覆盖和必要验证证据失效的 Blocker/High；本轮发现均给出源码/测试行号，按严重度排序如下。

### Blocker

#### B-1 空 ECS 背包槽位不清理 storage，祭坛封存未走 storage 清槽，且 NEW GAME 保留旧角色 inventory/equipment 残留
- 位置：`src/game/application/persistence/SaveManager.cpp:1085-1089`、`src/game/application/states/HeirloomVaultState.cpp:752-770`、`src/game/application/states/MainMenuState.cpp:104-127`、`src/game/application/states/GameplayState_Init.cpp:93-193`。
- 观测问题：
  1. `SyncRuntimeInventoryAndEquipmentToStorage()` 对 `inventory.items[i] == entt::null` 或无效实体直接 `continue`，不清理对应 `SlotRef{Inventory,0,0,i}` 的 storage handle；封存/销毁/丢弃后旧 handle 仍留在 storage。
  2. 祭坛 ECS 封存分支只把 ECS `inv.items[inventorySlot]` 置空并销毁实体，没有同步清除 storage 的 inventory 槽位；下一次角色保存会把旧 handle 及引用实例写入角色档，读档投影后原件重新出现，而宝库已新增副本，形成复制/复活。
  3. NEW GAME 闭包只 `registry->clear()` + `ResetTransientRunState`，没有清理 `ItemStorageService` 的 Inventory/Equipment 容器；`GameplayState_Init` 新局消费 pending 之前，旧局物品可能留在 storage 中并被后续角色同步写回。
- 为何成问题：违反设计 D-1 方案 A 的“封存消耗原件”“角色档不得写活体宝库之外的角色私有物品一致投影”和 W2-T2/T3 验收，属于数据完整性与复制漏洞。
- 修复建议：在 `SyncRuntimeInventoryAndEquipmentToStorage()` 中对无效/空 ECS 槽位显式清除对应 storage inventory 槽位（注意 handle 映射/槽位压缩）；祭坛封存经统一 storage API 事务完成并清除原槽位，禁止只改 ECS；NEW GAME 开始时重置角色私有 Inventory/Equipment 容器但保留 `SharedStash`/`HeirloomVault`。补充“封存/丢弃后角色存档往返原件不复活、NEW GAME 不继承旧局物品”的回归测试。

#### B-2 装备同步的 `seeded` 分支会跳过新换上的 ECS 装备，且状态侧表同步发生在 handle 建立之前
- 位置：`src/game/application/persistence/SaveManager.cpp:1142-1168`、`src/game/application/persistence/SaveManager.cpp:1199-1200`。
- 观测问题：当 ECS 装备槽实体按 `instanceId` 在 storage 中找不到 handle 时，只要 storage 该装备槽已有 `seeded` handle 且它不在当前 storage inventory 中，代码直接 `continue`，新装备不写入 storage；角色档因此继续引用旧武器装备，读档后换装丢失、旧装备复活。另有 `SyncEquippedStatusSkillIdsToStorage()` 先于 `SyncRuntimeInventoryAndEquipmentToStorage()` 执行（`:1199-1200`），新装备 handle 尚未建立时侧表状态会先写给旧 handle 或完全丢失。
- 为何成问题：违反“ECS 装备 ↔ storage 双向同步不得覆盖权威存储、不得丢失物品/元数据”，且直接触发 Blocker B-1 同类的跨槽位数据错位。
- 修复建议：废弃无条件的 `seeded` 保留分支——存在有效 ECS 装备实体时必须以其为权威创建/更新 handle；仅当 ECS 装备槽为空时才允许保留 storage 预置槽位。先完成 inventory/equipment handle 对齐，再统一写入状态技能、主动技能、传家宝等 side table。增加“读档后换新武器并出售旧武器→保存→重载”的回归用例。

### High

#### H-1 ECS→storage 镜像丢失 sockets、implicits、conversions/modifiers 及 `AffixType::Count` 侧表数据
- 位置：`src/game/application/persistence/SaveManager.cpp:992-1015`、`:1037-1058`、`:1199-1200`。
- 观测问题：`BuildRuntimeItemInstance()` 只复制基础字段与非 `Count` 的 `ItemComponent::affixes`，不复制 `item->sockets`、`implicits`、`conversions`、`damage_modifiers`、`skill_modifiers`；`UpdateStoredRuntimeItem()` 用 `dst = proto` 整体覆盖已有 `ItemInstance`，会清掉 storage 轨原有 `sockets/socketCount`；`AffixType::Count` 词缀的侧表数据也未同步。新装备 handle 建立后没有补写状态/主动技能侧表。
- 为何成问题：镶嵌符文、implicits、转换/伤害/技能修饰器在读档后永久丢失；违反设计 §3.5 数据保真与 Wave 2 读档往返验收。
- 修复建议：建立 ECS socket 实体到 storage handle 的完整反向映射并保留/同步 `sockets/socketCount`；完整复制 `implicits`、`conversions`、`damage_modifiers`、`skill_modifiers` 和 `AffixType::Count` 侧表项；所有 side table 在最终 handle 确定后统一写入。增加带符文 sockets、implicits、modifier 的装备保存→重载→加符文→再保存测试。

#### H-2 ECS 祭坛封存手写 `ItemInstance`，丢失 implicits/modifiers/侧表并销毁符文，且与 storage 轨封存语义不一致
- 位置：`src/game/application/states/HeirloomVaultState.cpp:713-769`、`src/game/systems/item/storage/ItemStorageService.cpp:910-954`。
- 观测问题：真实 ECS 封存路径手写 `ItemInstance` 只复制基础字段和非 `Count` affixes，未复制 `implicits`、`conversions`、`damage_modifiers`、`skill_modifiers`，`SealHeirloomInstance()` 未写新 handle 的 side table；随后销毁所有 socket 实体，符文永久消失且不返还。对比 storage 轨 `SealHeirloom()` 直接移动原 handle，保留全部物品数据与 socket，两条路径语义不一致。
- 为何成问题：直接违反设计 §3.5“封存 Rare+ 装备（消耗原件）并保持物品数据保真”、D-1 单权威模型和 W2-T2 验收。
- 修复建议：抽出唯一权威的“ECS 物品→storage 权威实例”投影函数，祭坛封存必须带完整 implicits/modifiers/Count 侧表与 socket 图；明确 socket 处理策略（随封印保留并克隆，或返还背包），不得静默销毁；两条封存路径走同一事务逻辑并补充数据保真测试。

#### H-3 D-4 相对基线性能门禁未落实，Wave 2 性能证据不足
- 位置：`tests/performance/GameLoopClosurePerformanceTests.cpp:270-295`；`docs/designs/2026-12-19-game-loop-closure-design.md:246-248`；`docs/plans/2026-12-19-game-loop-closure-plan.md:370-371,384`。
- 观测问题：性能用例只断言绝对天花板 `medP95 <= 4.0`、`medP99 <= 6.0`，没有与 W1-T0 基线做同机预热后 3 次中位数对比，也没有实现/记录“平均帧耗 ≤ +10%、P99 ≤ +15%”的相对阈值；Wave 2 零分配用例未覆盖真实事件钩子、Toast 计时与激活传家宝后的 `StatsSystem` 重算路径；`StatSourceContributor.cpp` 对 `Affix` 的复制（含 vector 成员）存在热路径分配风险，需以分配断言或代码评审排除。设计 D-4 明确要求两层门禁，计划 W2-T5 要求两层阈值。
- 为何成问题：当前通过只证明绝对上限，不足以证明相对基线无回归；属于必要验证证据缺失与性能硬门禁未闭合。
- 修复建议：固化和读取 W1-T0 基线（同机、预热、3 次中位数），增加平均/P99 相对阈值断言与失败输出；将真实击杀事件回调、Toast 生命周期、StatsSystem 重算后的零堆分配纳入计数断言；修复或证明 `StatSourceContributor` Affix 复制的分配边界，并把两次测量命令写入 `docs/dev-log.md`。

#### H-4 关键运行态路径与文档证据未被有效测试覆盖
- 位置：`tests/unit/GameLoopClosureWave2Tests.cpp:199-1100`（8 个 `[Unit]` TEST_CASE）、`tests/unit/GameLoopClosureWave2Tests.cpp:288-291`、`docs/dev-log.md`、`docs/plans/2026-12-19-game-loop-closure-plan.md:370-371`。
- 观测问题：现有用例主要直接调用 `AchievementSystem`/`HeirloomVaultState` 内部或测试辅助路径，未验证真实 `CombatEventDispatcher::Dispatch(OnKill, ...)` 到成就解锁和 Toast 回调链、`Game::init/cleanup` 的默认注册/load/save/回调清理顺序、MainMenuState NEW GAME 的选择与跳过回调流、模态状态下 ESC/Enter/鼠标输入和二次确认交互、Toast 淡出计时及 LevelManager 祭坛交互链路；`:288-291` 使用 `if (v4Granted)` 条件包裹兼容断言，可能静默跳过关键兼容测试。`docs/dev-log.md` 记录的 performance 用例/断言数量与当前源码不一致；计划 W2-T5 要求的 memory MCP 记录在仓库中无可核验证据。
- 为何成问题：按 `docs/workflows/review.md`，测试通过不能替代对设计与关键路径的直接验证；含条件跳过的测试和未覆盖的运行态入口使 W2-T4/T5 验收证据不充分。
- 修复建议：补真实钩子派发、生命周期、菜单选择流、模态输入和 Toast 计时测试；将 `if` 包裹关键兼容断言改为 `REQUIRE`/独立 TEST_CASE；修正 `docs/dev-log.md` 中用例/断言计数并补充 memory 记录或明确工具不可用限制；增加至少一条端到端手工验收清单。

### Medium

#### M-1 激活传家宝副本仅拦截 SharedStash，未在统一存储入口拦截 PersonalStash/通用转移
- 位置：`src/game/systems/item/storage/ItemStorageService.cpp:202-219`、`:246-260`、`:472-498`；设计 `docs/designs/2026-12-19-game-loop-closure-design.md:215`。
- 观测问题：`canStoreItem()` 仅 `SharedStash` 分支检查 `heirloom_active_this_run`；`autoDeposit()` 只拒绝 `targetKind == SharedStash`；`moveItem()`/`transferItem()` 依赖该判定，可将激活副本转移至 `PersonalStash`。设计明确拦截点定在 `autoDeposit`（共享仓/个人仓入仓通用入口），不能依赖 UI 侧判断。
- 修复建议：对所有仓库入口（至少 PersonalStash/SharedStash 及 `canStoreItem` 相应分支）统一拒绝 `heirloom_active_this_run != 0` 并返回明确错误+日志；补充 storage API 层单元测试，不只测 StashSystem/UI。

#### M-2 `loadGlobal()` 失败后没有禁止后续全局保存的状态，清理阶段可能用空状态覆盖损坏档
- 位置：`src/game/application/persistence/SaveManager.cpp:1362-1448`、`:1545-1564`、`src/app/Game.cpp:382-384`、`:662-664`。
- 观测问题：主档与备份均损坏或版本失败时 `loadGlobal()` 返回 `false`，但 `Game::init()` 仅 `LOG_WARN` 后继续；启动后的 `saveGlobalAsync()` 或 `Game::cleanup()` 的 `flushGlobalSaveSync()` 会以当前空/残缺 storage 构造 `SharedStash/HeirloomVault` 快照并写回 `global.nmd`（旧文件可能被轮转为备份，进而覆盖此前可用备份）。设计 W2 验收要求损坏/截断/版本错误 fail-closed 且不写坏原文件。
- 修复建议：在 `SaveManager` 增加 `globalLoadFailed` 状态；加载失败后在本会话禁止 `saveGlobalAsync`/`flushGlobalSaveSync` 自动覆盖主档，要求显式恢复/另存处理，并保留原始损坏档与独立备份；补充“损坏 global 启动→退出→文件字节不变”测试。

#### M-3 `CloneItemDeep()` 递归克隆 sockets 无环检测/深度上限
- 位置：`src/game/application/persistence/SaveManager.cpp:878-909`、`src/game/systems/item/storage/ItemPersistenceCodec.cpp:1243-1256`。
- 观测问题：解码阶段只校验 socket handle 存在，不检查自引用或环；`CloneItemDeep()` 对 `cloned.sockets` 递归调用自身且无 visited/深度上限，畸形或恶意存档可导致栈溢出，而不是 fail-closed 返回失败。
- 修复建议：克隆跟踪 visited handle 与最大深度并在异常时返回失败且不部分写入目标容器；解码阶段也校验 socket 图无环/不自引用，增加畸形档回归测试。

#### M-4 `AfterVaultMutation()` 在主线程用 `.get()` 同步等待全局落盘
- 位置：`src/game/application/states/HeirloomVaultState.cpp:626-640`。
- 观测问题：每次封存/移除调用 `saveGlobalAsync(...).get()`，UI 主线程等待磁盘 I/O，违背“异步保存”意图并可能造成帧卡顿；设计 D-4 关注热路径阻塞。
- 修复建议：改为提交异步保存而不阻塞交互，在退出/回城/安全点统一 flush；记录保存失败并安排重试，避免依赖每次点击时同步 waiting。

#### M-5 激活副本投影用 `baseId+rarity+itemLevel` 首匹配恢复宝库模板元数据
- 位置：`src/game/application/persistence/SaveManager.cpp:299-344`。
- 观测问题：读档/投影激活副本时按 `baseId/rarity/itemLevel` 在宝库中寻找第一个匹配 meta；宝库存在同模板多件时会恢复错误 `tier/display_name/created_timestamp`，原件被移除时则回退推导并改写角色仍持有副本的元数据。
- 修复建议：为实例保存稳定的模板元数据 ID/快照（随角色持久化），不要启发式首匹配；若宝库原件不存在，应保留角色副本已持久化元数据而非重新推导。

#### M-6 64 位 `ItemInstance::instanceId` 投影为 32 位 `ItemComponent::id` 后再反查存在碰撞风险
- 位置：`src/game/application/persistence/SaveManager.cpp:203`、`:1097-1102`、`:1137-1142`。
- 观测问题：`ProjectStoredEquipmentItem()` 将 64 位 `instanceId` 截断为 `uint32_t item.id`，同步时 `FindStorageHandleByInstanceId()` 用截断值扫描 store；两个高 32 位不同、低 32 位相同的实例会匹配错误 handle，可能保存时覆盖错物品。
- 修复建议：ECS 侧保留完整 64 位 instanceId（或独立 uint64 组件/映射），全链路按完整值匹配；若受组件布局限制，使用稳定无截断的 64 位 side map 并增加碰撞回归测试。

### Low

#### L-1 持久化失败语义仍有两处边角需要统一
- 位置：`src/game/application/states/AchievementSystem.hpp`、`src/game/application/states/LeaderboardSystem.hpp`。
- 观测问题：
  1. `AchievementSystem::Save()` 在备份后、rename 成功前就清除 `m_loadFailed`，若随后写盘失败，下次保存不会重新保留损坏档备份；需要先确认写入成功再清标志。
  2. `LeaderboardSystem` 的 rename 失败回退 `copy_file(overwrite_existing)` 不是原子替换，崩溃窗口内可能产生截断文件；需与 `SaveFileAtomic` 统一或确保目标+临时文件完整性。
- 修复建议：统一使用原子写封装并只在成功后更新备份状态；增加写失败注入/损坏备份保留测试。另 `GameLoopClosureWave2Tests.cpp` 的条件断言与 `docs/dev-log.md` 计数问题已在 H-4 列为阻塞证据项。

#### H-5 角色实例仅持久化传家宝激活位，模板元数据与显示名无法终身保真
- 位置：`src/game/application/persistence/SaveManager.cpp:299-344`、`:205`、`src/game/systems/item/storage/ItemStorageTypes.hpp:165-179`。
- 观测问题：角色实例侧仅持久化 `ItemSideTableData::heirloom_active_this_run` 一个布尔位；`ProjectStoredEquipmentItem()` 恢复时通过宝库中 `baseId/rarity/itemLevel` 首匹配寻找 `HeirloomTemplateMeta`，找不到则按当前属性重新推导并把 `created_timestamp` 置 0、`display_name` 置为模板名。玩家在祭坛移除宝库原件，或激活副本升级导致 `itemLevel` 变化后，下次读档无法匹配原模板元数据，`original_level_requirement` 被改写，进而改变 `HeirloomScaling` 缩放结果；此外 `ProjectStoredEquipmentItem()` 第 205 行始终将 `ItemComponent.name` 设为 `tmpl->name`，不使用元数据 `display_name`，自定义名称也会丢失。
- 为何成问题：违反 D-1“角色终身有效”和设计 §3.5“`ProjectStoredEquipmentItem` / `ProjectEquippedItemsToEcs` 与 `ItemSerialization` 还原/写出 `HeirloomComponent` 全部字段”。该问题不是仅显示问题，会直接改变升级后的属性缩放基准。
- 修复建议：将 `HeirloomComponent` 的模板快照字段（`tier`、`original_level_requirement`、`original_rarity`、`created_timestamp`、`display_name`、`is_active_this_run`）随角色实例显式持久化（扩展 side table/Section 3 并版本化，或持久化稳定模板 ID 与完整快照），读档直接还原，禁止依赖宝库首匹配；投影显示名时优先使用已持久化的 `display_name`。补充“移除宝库原件后读档”“升级后读档”“自定义名称读档”测试。

#### H-6 宝库界面滚轮只修改滚动变量，不刷新行布局，超出首屏的条目实际不可达
- 位置：`src/game/application/states/HeirloomVaultState.cpp:325-342`、`:127-139`、`:118`、`:629`。
- 观测问题：`HandleMouseWheel()` 只更新 `m_vaultScroll`/`m_bagScroll`，不调用 `RefreshLayout()` 或行矩形重算；`OnUpdate()` 仅在窗口尺寸变化时调用 `RefreshLayout()`。因此 `m_layout.vaultRows/bagRows` 保持旧坐标，绘制与命中检测都使用旧矩形；宝库/祭坛背包装备超过一屏（最大 20 件）时后续条目无法滚动查看或点击，键盘移动选中行也不会自动滚入可视区。
- 为何成问题：W2-T2“浏览已封存传家宝并将背包中 Rare+ 装备封存”的核心管理操作对超过首屏的条目不可用，违反设计 §3.5 布局/命中一致要求。
- 修复建议：滚轮更新后刷新行矩形布局（可抽轻量 `UpdateRowRects()` 仅重算矩形并 clamp），并在键盘选择变化时确保选中项滚入可视区；补充滚轮/键盘滚动到第 20 条并执行封存或移除的 UI 逻辑测试。

#### H-7 CONTINUE 忽略 `loadCharacter()` 返回值，损坏或版本不匹配的角色档被静默当作新角色启动
- 位置：`src/game/application/states/MainMenuState.cpp:190-200`、`src/game/application/persistence/SaveManager.cpp:1250-1360`。
- 观测问题：CONTINUE 分支直接调用 `ctx->saveManager->loadCharacter(*ctx->registry, 0)` 且不检查返回值；主档和备份均损坏、版本不匹配或能力注册表未加载时 `loadCharacter()` 返回 `false`，但随后仍 `activateLevel()` 并切换到 `GameplayState`，`GameplayState::OnEnter()` 因无玩家实体而进入新角色初始化，随后可能保存并覆盖损坏档。
- 为何成问题：违反“角色档损坏/版本不匹配安全失败并告警、不得静默当作成功或覆盖原档”，属于数据完整性与必要错误处理缺口。
- 修复建议：检查返回值；失败时停留在主菜单或展示明确告警/恢复提示，禁止自动进入新角色流程与自动保存；只有用户明确确认“开始新游戏”后才允许初始化新角色。补损坏角色档 CONTINUE 路径测试。

### Medium（补充：UI 与存储服务边界）

#### M-7 storage service 封存校验不完整：未统一装备类型白名单与 side-table 激活位检查
- 位置：`src/game/systems/item/storage/ItemStorageService.cpp:854-882`、`:910-921`、`src/game/application/states/HeirloomVaultState.cpp:700-711`。
- 观测问题：`SealHeirloom` / `SealHeirloomInstance` 只拒绝 `ItemType::Quest` 与 `Material`，模板为空时默认放行；`ItemType::Consumable`、`Bag` 等只要稀有度满足也可被 service 封存。设计中 `ItemStorageService` 是唯一权威，装备类型白名单（Weapon/Armor/Shield/Jewelry）不应只靠 UI `IsEligibleBackpackItemKind()` 过滤。ECS 路径也只检查 `HeirloomComponent::is_active_this_run`，未检查 `ItemSideTableData::heirloom_active_this_run != 0`；`SealHeirloomInstance` 无来源 `ItemHandle`/`SlotRef` 参数，无法在服务层校验来源激活状态并消费原槽位（与 B-1 同源）。
- 修复建议：在 service 层统一校验模板存在、装备类型白名单、稀有度、来源句柄有效性及组件/side-table 两处激活标记；提供带来源句柄的封存接口完成消费原槽位；增加直接调用 service 的越权封存与非法类型测试。

#### M-8 `LeaderboardSystem::load()` 对结构损坏的 JSON 静默按空数据成功加载且不保留备份
- 位置：`src/game/application/states/LeaderboardSystem.hpp:229-276`。
- 观测问题：`j.contains("entries") && j["entries"].is_array()` 不成立时（例如 `[]`、`{"entries": 5}` 或缺少 `entries` 字段），不会抛异常，`loaded` 保持为空，随后设置 `m_entries = loaded`、`m_loadFailed = false` 并正常返回 `true`；下次 `save()` 不创建 `.corrupt.bak`，原损坏文件可能被直接覆盖。相较 `AchievementSystem::Load()` 对非对象/缺字段有明确损坏告警与 fail-closed 保护。
- 修复建议：要求根节点为 object、`entries` 为 array 且字段类型/范围合法；否则告警、设置 `m_loadFailed = true` 并返回 `false`，保留当前状态与原文件；添加缺字段、错误类型、错误条目字段的损坏档测试。

#### M-9 模态宝库界面期间 Toast 时钟停止，成就解锁提示被延迟且初始不可见
- 位置：`src/game/application/ui/GameUiHost.cpp:735-747`、`:1059-1089`、`src/game/application/states/HeirloomVaultState.cpp:779`、`:840`。
- 观测问题：`HeirloomVaultState::OnUpdate()` 返回 `false` 停止下层 `GameplayState::OnUpdate()`，而 Toast age 只在 `GameUiHost::Update()` 中推进；封存时解锁 `first_heirloom` 推入的 Toast 在模态界面中 `age` 不增长、fadeIn 为 0，实际不可见，必须关闭祭坛后才能看到。
- 修复建议：将 Toast 计时/生命周期从状态更新链解耦（在宿主 Tick/Draw 使用独立时钟推进），确保模态状态下 UI 反馈可见；增加模态打开期间触发成就并断言 Toast 进度/可见性的测试。

### Low（补充）

#### L-2 宝库/主菜单固定字符缓冲按字节截断，可能切断 UTF-8 多字节字符
- 位置：`src/game/application/states/HeirloomVaultState.cpp:913-930`、`:996-1010`、`:1038-1041`、`src/game/application/states/MainMenuState.cpp:318-335`。
- 观测问题：使用固定 `char[]` + `snprintf`/`fmt::format_to_n` 按字节上限截断中文或自定义名称，可能截出半个 UTF-8 字符导致 Raylib 字体测量/绘制异常或乱码；`GameUiHost::PushToast()` 已有 UTF-8 边界回退但此处未复用。
- 修复建议：抽取统一 UTF-8 安全截断辅助（按字符边界回退）并用于所有定长展示缓冲；补长中文名/多字节名称渲染缓冲测试。

#### L-3 排行榜浮层关闭按钮文本测量与绘制尺度不一致
- 位置：`src/game/application/states/MainMenuState.cpp:302`、`:345-352`。
- 观测问题：关闭按钮文本用 `20.0f * scale` 测量，但绘制使用 `20.0f / scale` 传入 `DrawTextUI`，在 UI `scale != 1.0` 的高分辨率缩放下居中位置偏移。
- 修复建议：统一逻辑坐标/字号约定与测量 API，覆盖 scale 1.0 与高分屏缩放测试。

#### L-4 细节清理项
- `src/game/application/states/HeirloomVaultState.cpp:13`、`:847`、`:871`：未使用的 `HeirloomScaling.hpp` include 与 `Font font` `(void)` 残留；`AchievementSystem::Unlock("first_heirloom")` 使用字面量而非 `AchievementId::FirstHeirloom`。
- `src/game/systems/item/storage/ItemStorageService.cpp:956-972`：`RemoveHeirloom()` 只销毁主句柄，未递归销毁可能存在的 socket 子句柄（与 `CloneItemDeep()` 对应），存在句柄/池容量泄漏风险；应明确禁止带 socket 封存或实现深层销毁及测试。
- `src/app/Game.cpp:353-362`、`:381`：成就/排行榜加载发生在 `SaveManager::Initialize` 之前，与设计描述顺序不一致；虽当前无直接依赖，建议对齐顺序或记录理由。

### 范围边界与验证说明

- `settings.json` 在 `git status --short` 中为已修改状态，本轮未归因为 Wave 2 设计/计划变更；提交前应确认是否为 IDE/工具自动修改并回退或单独说明。
- 本轮未重新执行 `build.bat`、`run_prechecks.py` 与全量非性能 CI；仅复跑 closure 2 项并全部通过，因此“测试通过”不能替代上述 Blocker/High 的数据保真与有效验证检查。
- 独立源码审查确认当前工作树中上述 B-1/B-2、H-1/H-2、M-1/M-2/M-3 的代码与行号；未进行真实窗口上的祭坛/Toast/排行榜交互烟测。

### 最佳实践建议

1. **一次落盘、单一权威**：将 ECS 物品投影、storage 权威实例更新和槽位清空合并为同一事务；任何删除/封存/丢弃都必须写“删除”动作，不能只跳过空槽位。
2. **封存路径只保留一个实现**：`HeirloomVaultState` 不手写 `ItemInstance` 复制逻辑；统一复用完整投影函数并显式定义 socket/符文与 side table 的保真/返还策略。
3. **失败状态显式化**：加载失败、写盘失败、备份保留用状态机记录；失败后默认只读/禁止覆盖原档，并要求显式恢复路径。
4. **性能门禁用相对基线断言**：D-4 的两层阈值应成为测试断言而不是文档描述；基线、测量环境、次数与中位数都写入 `dev-log`。
5. **测试从公开入口走真实生命周期**：优先覆盖 `CombatEventDispatcher`、`Game::init/cleanup`、状态输入处理与保存 worker；不允许用条件断言或仅调用内部 helper 替代关键路径验收。
6. **完整 64 位身份与稳定模板引用**：避免 32 位截断和“按属性猜模板”的启发式；身份键与元数据引用应可直接持久化、可碰撞测试。

### 剩余风险

- 本轮为静态审查 + closure 测试复跑，未执行全量构建、预检和完整非性能 CI；历史的 2 项非性能 CI 失败（性能基准噪声/GPU driver fixture 缺失）需在后续验证中明确隔离，不能与 Wave 2 回归混淆。
- 真实窗口 GUI 交互（祭坛打开、ESC/Enter/鼠标、二次确认、Toast 淡出、排行榜浮层、字体加载）未实测；现有测试对 UI 交互和生命周期覆盖不足（H-4）。
- `StatSourceContributor` 等热路径的潜在堆分配仅通过源码审查标记，尚未以分配计数或 profiler 证据验证；D-4 相对基线也尚未执行。
- 持久化损坏档、socket 环等异常路径的测试依赖手工构造 fixture，当前未见覆盖所有 fail-closed 状态的完整注入证据。

### 下一步动作

1. 先修复 B-1/B-2：清理空 ECS 槽位的 storage handle、统一祭坛封存事务、NEW GAME 清理角色私有容器、消除 seeded 装备跳过分支并调整 side table 同步顺序。
2. 修复 H-1/H-2 的完整物品/符文/side table 投影，补充数据保真往返测试；同时修复 M-1（全仓库拒绝激活副本）、M-2（加载失败禁止回写）、M-3（socket 环检测）。
3. 落实 H-3：固化并读取 W1-T0 基线，新增平均 ≤ +10%、P99 ≤ +15% 相对断言及真实事件/Toast/Stats 重算覆盖，更新 `docs/dev-log.md`。
4. 修复 H-4 测试缺口与文档证据，处理 M-4/M-5/M-6、L-1 和 `settings.json` 归属；重新执行 `build.bat`、`run_prechecks.py --build-dir build-ninja --force`、closure 与全量非性能 CI，完成 GUI 烟测后再做跟进审查。当前复审结论维持 **修改**。

---

### 整体复审修复跟进审查（2026-12-20）

- **审查目标**：游戏闭环完善 Wave 2（传家宝、成就、排行榜、UI 与持久化）整体复审发现项修复。
- **结论**：**提交**。
- **审查轮次**：跟进审查（基于静态检视、补充测试与完整自动化验证）。
- **输入**：
  - 设计：`docs/designs/2026-12-19-game-loop-closure-design.md`
  - 实施计划：`docs/plans/2026-12-19-game-loop-closure-plan.md`
  - 审查标准：`docs/workflows/review.md`
  - 验证日志：`build/logs/2026-12-20-wave2/` 下 `build_unit.log`、`wave2_tests.log`、`ctest_closure_final.log`、`ctest_nonperf_final.log`、`prechecks_final.log`
- **本轮变更内容**：
  - 持久化与数据保真：Section 3/9 升级 v6；角色侧新增完整 `HeirloomTemplateMeta` 快照与 `ItemComponent::persistentInstanceId`（全链路 64 位）；移除按 `baseId/rarity/itemLevel` 首匹配模板回退；`SyncEcsItemTreeToStorage` 递归同步 sockets/符文/side table 并校验环与深度；补 `RuneComponent` 自身效果进入 side table；原子写 Windows 使用 `MoveFileExW` 并只在成功后清除损坏保护标记；`loadGlobal`/`loadCharacter` 失败不修改活体、不覆盖原档，`m_globalLoadFailed` 阻止自动回写；新增 `SaveFileAtomic` 失败语义测试与畸形 socket 环/深度、结构损坏测试。
  - 交互与生命周期：统一祭坛封存事务校验（装备白名单、来源槽位消费、side-table active 检查、完整字段/socket 保真）及深层销毁；激活副本在全部非背包/装备容器与 `autoDeposit` 被拒绝；NEW GAME 清空角色私有 storage 容器而保留全局宝库/共享仓；CONTINUE 读取失败停留主菜单并告警；`HeirloomVaultState` 改为异步提交 + 退出安全点 flush + 有限重试；滚轮/键盘刷新行矩形并自动滚入可视区；`Game::run` 独立 `TickToasts` 解除模态对 Toast 计时的阻塞；UTF-8 安全截断抽取到 `FmtBuffer` 并复用于宝库/主菜单/Toast；移除未用头与字体变量、统一 `AchievementId::FirstHeirloom` 与排版尺度。
  - 测试与文档：`tests/unit/GameLoopClosureWave2Tests.cpp` 扩展为 16 个用例，覆盖完整模板快照/升级/移除原件/低 32 位碰撞、20 条满容量宝库与背包末尾封存、真实 dispatcher 派发/Toast 计时、畸形 rank/成就档、写失败保护、ECS 祭坛完整字段与符文往返、全局并发保存、条件断言移除，以及提交后补强的满背包 pending grant、符文深克隆/侧表、非法词缀与槽位溢出用例；性能测试补相对 W1-T0 基线门禁（mean ≤ +10%，P99 ≤ +15%）与真实事件/Toast/Stats 热路径零分配；`ItemPersistenceCodecTests.cpp` 适配 v6 布局并补 `SaveFileAtomic` 失败注入；计划与 `docs/dev-log.md` 同步更新。
- **变更文件边界**：`git status --short` 覆盖 `src/`、`tests/`、`docs/` 与 `settings.json`（后者为运行期自动写入的 benchmarkScore/updatedAtUtc，已回退，不纳入提交）；未新增根目录临时文件，构建/测试日志不纳入版本控制。
- **范围对齐**：对照设计与计划 W1/W2 验收条款，D-1 单权威模型、角色终身元数据保真、全局/角色档隔离、损坏档 fail-closed、D-4 两层性能门禁均已在代码与测试中落地。
- **质量与风险评估**：
  - 对照 `conductor/code_standard.md` 复核：热路径事件钩子/Toast/Stats 重算未引入堆分配或临时字符串；ECS 同步与销毁路径使用快照 handle/实体列表，不在遍历中增删组件；持久化使用原子临时文件替换与 RAII/标准容器，无裸 new/delete；存档解析失败保持原状态并给出来源日志。
  - 复核既有实现后复用 `SaveFileAtomic`、`DestroyItemSubtree`、`ItemStorageService` 事务入口与 `CombatEventDispatcher`，未重复制造等价轮子。
- **发现项**：上一轮 B-1/B-2、H-1/H-2/H-3/H-4/H-5/H-6/H-7、M-1~M-9、L-1~L-4 均已关闭；本轮未发现新的阻塞项或高风险缺陷。
- **验证证据（2026-12-20，`build-ninja`，`RelWithDebInfo`）**：
  - `cmd /c build.bat unit`：EXIT=0；`bin\NoMoreDayTests_Unit.exe "--test-case=[Unit] GameLoopClosure Wave2*"`：16 cases / 815 assertions 全部通过。
  - `ctest --test-dir build-ninja -C RelWithDebInfo -R "^nmd\.tests\.closure\." --output-on-failure`：2/2 通过（Unit 1.73s / Performance 0.49s）。
  - `ctest --test-dir build-ninja -C RelWithDebInfo -LE performance -E "SkillFrameworkV2Benchmark.Perf|nmd.tests.gpu.hardware" --output-on-failure`：72/72 通过（139.54s；GPU 8 项因无头环境仅运行可执行子集，2 项环境相关测试如上排除）。
  - `python scripts/run_prechecks.py --build-dir build-ninja --force`：EXIT=0。
- **剩余风险**：
  - 无头环境无法进行真实窗口交互式 GUI 烟测；祭坛/宝库滚轮与键盘操作、主菜单排行榜浮层视觉、Toast 字体渲染已通过逻辑与布局测试覆盖，但高分屏与真实输入手感仍需实机复核。
  - 硬件 GPU 测试 `nmd.tests.gpu.hardware` 与既有基准 `SkillFrameworkV2Benchmark.Perf` 在本机环境分别因缺少 `FixtureRenderDriver` 与基准比率噪声被排除；与 Wave 2 改动路径无关。
- **下一步动作**：提交 Wave 2 全量修复与文档更新。

### 提交后复核与修复验证（2026-12-20）

- **触发**：`c18e40e7` 提交后继续对真实运行路径做代码复核，发现若干首轮跟进审查遗漏的边界缺陷，需在提交后追加修复并重新验证。
- **发现与修复**：
  - 背包越界与发放原子性：`GameplayState_Init` 与 `SaveManager::ConsumePendingHeirloomGrant` 原先直接 `push_back` 到 ECS 背包，超过 40 槽后物品无法落盘；现统一按容量内空槽放置，溢出则销毁并保留 pending 状态。只有 storage 授予、ECS 投影与背包放置全部成功后才清除 `pendingHeirloomGrant`，失败路径递归释放副本并保留全局宝库。
  - ECS 空槽与身份：`SyncRuntimeInventoryAndEquipmentToStorageImpl` 原实现只跳过空槽，导致 storage 中已删除物品的旧 handle 仍在落盘；现校验 ECS 物品不超过 storage 容量，空槽通过 `ReleaseSlotStorageHandle` 递归释放并清空，重分配时释放旧实例；`ResolveEcsPersistentInstanceId` 通过 `allocatePersistentInstanceId()` 分配当前 store 未占用的 64 位实例 ID，避免截断碰撞或未绑定槽位的孤儿句柄。
  - 传家宝副本克隆：`GrantHeirloomCopy` 在 `ItemStore::create` 扩容前缓存源物品标量与 sockets 快照，修复 `source` 悬空；新副本与符文递归分配唯一实例 ID，子节点克隆失败时清理已创建子树。
  - 符文侧表归属：父装备侧表不再聚合子符文的 status/granted 数据，每个符文在自身 side table 保存自身效果，父装备只保存自身词缀与能力，读档按各自实例恢复。
  - 解析与原子写：`ItemPersistenceCodec::decode` 拒绝 `socketCount > 6`、声明数量外的非空 socket 及非法 `AffixType`；`SaveFileAtomic` 改为先暂存并原子提交 `.bak`，备份提交失败保持原目标不变，最终目标校验失败时用备份恢复。
  - 热路径分配：`StatSourceContributor` 属性缩放不再复制完整 `Affix`（含 vector 成员），仅为 `AffixDispatcher` 所需标量构造临时副本，保持语义并满足零堆分配热路径。
- **测试补强**：`tests/unit/GameLoopClosureWave2Tests.cpp` 扩至 16 个用例 / 815 assertions，补满背包 pending grant 原子回退、符文 socket 深克隆与 side table 往返、非法词缀拒绝、ECS/storage 槽位溢出与空槽释放；`tests/unit/ItemPersistenceCodecTests.cpp` 补 `SaveFileAtomic` 备份提交失败注入（1 case / 18 assertions）。
- **验证证据（`build-ninja`，`RelWithDebInfo`）**：
  - `cmd /c "call build.bat all > build_all_final.log 2>&1"`：EXIT=0。
  - `python scripts/run_prechecks.py --build-dir build-ninja --force`：EXIT=0。
  - closure CTest：2/2 通过（Unit 1.81s / Performance 0.51s）。
  - 全量非性能 CTest（排除既有环境相关项）：72/72 通过（145.94s）。
  - `GameLoopClosure Wave2*`：16/16 通过；`SaveFileAtomic*`：1/1 通过。
- **残余风险**：无头环境无法完成真实窗口 GUI 实机烟测；`SkillFrameworkV2Benchmark.Perf` 与 `nmd.tests.gpu.hardware` 仍为既有基准噪声/缺少 `FixtureRenderDriver` 的环境排除项。
- **下一步动作**：追加提交上述提交后修复与文档更新。
