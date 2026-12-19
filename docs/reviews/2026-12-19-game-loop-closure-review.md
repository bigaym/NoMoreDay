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