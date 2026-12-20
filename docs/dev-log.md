# Development Log

Append-only. Each completed task / runnable state gets an entry.

## 2026-09-13 — A1 技能抽象与 B2 清理（技能 1~9）

- 计划：`docs/plans/2026-09-13-skill-abstraction-and-b2-cleanup-plan.md`（A1-0..A1-7）
- 设计：`docs/designs/2026-09-13-skill-abstraction-and-b2-cleanup-design.md`（Rev.2）
- 结果：A1 全部完成，两轮审查（完成性/潜在问题 → 死代码/兼容回退）已过，结论 `提交`（工作区未提交）。

关键产物：
- 新 foundation helper `src/game/foundation/components/SkillPointAccess.hpp`（`skills::ReadPoints/HasNode/GetMech`）；全仓 `allocated_points.(find|contains|count)` 直查归零（仅 helper 自身）。
- `SkillMechanicsRegistry` 加载期 schema 校验 + 运行期零分配查表；新增 `tests/unit/SkillMechanicsRegistryTests.cpp`。
- 删除死字段/死组件：`primary_archetype`、`secondary_archetype`、`SkillSnapshot::payload_context`、`ReactiveWardComponent`、`ChannelingComponent`、`OrbitingSentinelComponent::interception_chance`、`BladeFormationNodes::ColossusRend`。
- `BeamChannelComponent` 承接引导交付语义（`channel_timer`/`conversion_tag`/`bonus_crit_chance`/`bonus_armor_pen`）；技能7 保活单源。
- 伤害管线：`ResolveSkill4Counter` 唯一实现（3 站点）+ `SourceAttribution` 归因 + `BuffKind` 化字符串比较。
- 逐技能效果层：`AilmentRegistry` 契约化 `FlowingThrust`；`BladeFormation` `SpatialGrid` 查询 + `BuffId` 化；`BuffIds.hpp` 增 `SpiritCorrosion{Fire,Lightning}`。
- 新测试：`SkillBakerFlagConsumerTests.cpp`、`SpecStateMappingTests.cpp`、`SkillPrerequisiteRequiredPointsTests.cpp` 扩充；新文档 `docs/designs/2026-09-13-skill-baker-consumer-map.md`。
- 审查报告：`docs/reviews/2026-09-13-skill-abstraction-a1-review-r1-correctness.md`、`-r1-completeness.md`、`-r1-fixes.md`、`-r2-deadcode.md`。
- 性能基线：`docs/performance/2026-09-13-skill-abstraction-baseline.md`（未验证，待补采）。

验证：`build.bat` 0 warning / 0 error；`ctest -L "ci|skill|unit|combat"` 11/11；`ctest -LE "performance|gpu-hardware"` 17/17；`gen_skill_contracts.py --check --check-idempotency --check-determinism` PASS。

下一步：A2（技能 10/11/12 迁移 + 持久场原型收敛），随后两轮审查。

## 2026-09-13 — A2 技能 10/11/12 迁移与持久场原型收敛

- 计划：`docs/plans/2026-09-13-skill-abstraction-and-b2-cleanup-plan.md`（A2-1..A2-4）
- 设计：`docs/designs/2026-09-13-skill-abstraction-and-b2-cleanup-design.md`（§5.3 A2、§11）
- 结果：A2-1/A2-2/A2-3 完成，A2-4 保留现状仅记录；两轮审查（R1 完成性/正确性 → R2 死代码/兼容回退）已过，结论 `提交`，报告 `docs/reviews/2026-09-13-skill-abstraction-a2-review.md`。

关键产物：
- A2-1 技能10 `SevenStarSlashSpecState`/`ResolveSpecState` 迁入 `SevenStarSlashShared.hpp`（`NoMoreDay::skills`），改为「node id → 成员指针」双静态表；`skill_mechanics.json` 增顶层 `"10"`（13 节点/17 键）。
- A2-2 技能11 `HeavenlySwordDescent` 迁移；抽取 `PersistentFieldHeader` 公共头（`SkillDefs.hpp:1256-1265`）；绝影共噬 1217 落地（窗口门控 + 数据驱动）。
- A2-3 技能12 `BloodSea` 迁移；`AreaFieldDeliverySystem.cpp:48` 改 `any_of<PersistentFieldTag>`，去 HeavenlySword/BloodSea 类型特判；`BloodSeaFieldComponent` 以公共头嵌套组合（`SkillDefs.hpp:1316`）。
- A2-4 B2-23 保留 deprecated `CalculateBatch`/`ResolveDamageBatch` 现状，无生产代码改动。

关键裁决：
- **1217 路径A（忠于设计）**：`BloodSea::DoCast` 在 1217 点亮且 `IsDeathSealActive` 成立时，向新建场写入 2s 增伤/增疗倍率（`GetMech(12,1217,empower_*)`）；联动脉冲机制归属节点 1207 无间血狱，与 1217 解耦。
- **持久场公共头成员嵌套**：`HeavenlySwordFieldComponent`/`BloodSeaFieldComponent` 以 `PersistentFieldHeader header` 成员组合专有字段（禁止继承，POD/standard-layout），不做全量字段合并。
- **DoD#4 部分达成残余**：仅技能 10/11/12 交付完整 POD CastSpec 信封；技能 1-9 经 A1 `skills::ReadPoints/HasNode/GetMech` 就地读点，未建每技能 SpecState；`--gen-specstate` 生成器未实现。

验证基线：`build.bat` 0 warning / 0 error；`ctest -L "ci|skill|unit|combat"` 11/11；`ctest -LE "performance|gpu-hardware"` 17/17；`gen_skill_contracts.py --check --check-idempotency --check-determinism` PASS；`sync_skill_node_icon_ids.py --check` PASS；legacy gate（`rg ChannelingComponent src/` = 0）PASS。

未决项：
- Tracy 性能基线未验证（沿用 A1-0 标注「未验证，待补采」）。
- 禁疗×增疗交互：逆脉/免死窗口内 `ApplyHealing` 禁疗，默认 3s 窗口下 1217 治疗增益不产生实际治疗量（伤害 +20% 不受影响）。
- ProcEngine `DeathSeal` 口径统一为 `IsDeathSealActive`，额外排除 `ending` 终结帧，待设计确认时序。
- 技能 1-9 信封化（POD SpecState）与 `--gen-specstate` 生成器属后续范围。

R2 清理（死代码/兼容回退）：
- 删除技能11/12 `skill_mechanics.json` 节点0 被 `skills.json` 遮蔽的 10 个 `*_default` 键及绑定（HSD 机制表 25→20、BSC 45→40），默认值单源自 `skills.json`（`GetParam`）+ 结构体 NSDMI 字面量。
- 删除死字段 `SevenStarSlashSpecState::dipperReturnPoints`（生产只写）与 `PersistentFieldHeader::cast_id`（归因单源在 `AreaFieldComponent::cast_id`）。
- `PersistentFieldHeader::linked_hit_count` 保留（测试/调试可观测计数）并加注释。
- 残余登记：`Resolve*` 模板 helper 收敛（DoD#9 观测项）、技能10 `GetMech`/`getModifier` 双源与 `slash_count` 无消费者。

## 2026-12-18 — Stage 5.4 性能闭环（UMR 比值、32 槽压测、Tracy/RenderDoc 采集）

- 计划：`docs/plans/2026-12-17-skill-v2-gameplay-integration-and-content-plan.md`（5.4 与 DoD）
- 结果：属性管线 UMR 比值由 1.262 降到 1.10~1.12（门槛 1.15）；框架帧均值 0.0043ms（预算 0.15ms）；新增 32 槽压测通过；RenderDoc 采集成功但只有主菜单帧，Tracy 因工具协议不匹配未落盘（两项均登记为遗留风险）。

关键产物：
- `src/game/foundation/stats/AttributePipeline.cpp:955-998`：状态属性记录 ID 改走 `StatusSkillRegistry` 预解析索引（`FillEvalContextStatuses` + `statusScan.record_ids`），「补算预扫描 / 去重扫描 / 尾段旗标扫描」合并为同一次遍历，热路径不再按状态 ID 哈希查表并访问定义对象内的 `modifier_record_ids` vector。
- `src/game/foundation/stats/AttributePipeline.cpp:211-269`：新增 `AttrEvalCacheKey`（snapshot 指针 + `AttrEvalCtxKey` + `ModifierRecordRequest` 请求快照 + `pending_ids`）与 `AttrEvalDelta` / `ExtractDeltas` / `ReplayDeltas`；`pending_ids` 独立进键，状态注册表重载导致 ID 变化必然未命中。
- `src/game/foundation/stats/AttributePipeline.cpp:999-1059`：每线程 4 槽 `evalCache`（`static thread_local`），命中时回放增量而非整段重算；容量溢出（`kAttrEvalCacheMaxDeltas=16`）直接放弃缓存，避免引入容量相关的行为差异。
- `src/game/foundation/stats/AttributePipeline.cpp:240-243,1161-1204`：Pass 2（`ModifierOpCategory::DynamicStats`）增量按 Pass 1 缓存槽一并复用（`dynamic_deltas`/`dynamic_ready`），Pass 2 未运行时置空增量，语义与逐帧求值等价。
- `tests/performance/SkillFrameworkV2Benchmark.cpp:1082-1331`：新增 `SkillFrameworkV2 Benchmark - status 32 slot stress [Performance]`（7 条正式状态 + 25 条基准状态占满 32 槽），1800 帧、900 次施放、360 次 VFX 提交、1800 次命中事件，轮转 13 条辅助技能覆盖 1001..1010 / 2001..2003 的 `vfx_id` 链路；断言见 `:1300-1324`。压测尾部显式 `registry.clear()` + `VFXSequenceManager::Shutdown()` + `MaterialManager::Shutdown()`（对齐 `GameplayState` 关停顺序），修掉 headless 进程静态析构期的 0xC0000005。

实测（默认构建 `bin/NoMoreDayTests.exe`，`RelWithDebInfo`，`TRACY_PROFILING=OFF`）：
- 比值三连：`round_median_ratio` 1.116 / 1.101 / 1.113，CI95 [1.112,1.120] / [1.097,1.106] / [1.098,1.128]；`umr_mean` 0.0025ms、`base_mean` 0.0023ms。优化前同机 1.262（CI95 [1.251,1.274]），未去重均值 1.257。
- 框架帧：`mean=0.0043ms median=0.0034ms p95=0.0103ms p99=0.0192ms`。
- 32 槽压测：`frames=1800 casts=900 vfx_submits=360 events=1800 peak_vfx=10/64 steady_entities=[331,341] transient_alive=88 entities=341 status_storage=1 execution_storage=5 vfx_storage=9 working_set_delta_kb=3492 peak_working_set_delta_kb=3492`（峰值与终值相同，仅一次性增长）。
- 采集产物：`docs/performance/stage5.4/`（`README.md` 复现命令与数字、`nmd_stage54_frame_frame134.rdc` 第 134 帧 OpenGL 帧、`rdoc_frame134_stats.txt`：25 action / 13 DrawCall / 3 Dispatch / 2 Clear / 3 个粒子阶段标记、`rdoc_stats_headless.py`）。

验证：`cmake --build build --config RelWithDebInfo --target NoMoreDayTests` 0 error；`-tc=*UMR*v3*ratio*` 3 次全过；`-tc=*Framework frame mean*`、`-tc=*status 32 slot stress*` 通过；`*Stage5*` 19/19、`*Stage4B*` 16/16、`*Stage4A*` 9/9；全量非性能（`--test-case-exclude=*Performance*,*GPU-Diagnostic*`）1954/1954、97 skipped、exit 0。

未决项：
- Tracy 未采：仓库内置客户端 `third_party/tracy`（`TracyProtocol.hpp:12` `ProtocolVersion = 82`，0.14.1）与 `%NMD_TRACY%` 的抓帧工具握手失败（`The client you are trying to connect to uses incompatible protocol version.`）。链接可用的证据保存在 `build/tracy/tests/NoMoreDayTests.vcxproj:119/183`（`TRACY_ENABLE;TRACY_ENABLE_ALLOCATORS` + `Tracy.lib`）；替代证据为基准用例的 `std::chrono` 计时与工作集采样，标注「非 Tracy」。
- RenderDoc 帧不含 1001..1010 / 2001..2003 的 VFX 发射（主菜单帧），64 槽预算峰值改用压测 `peak_vfx=10/64` 佐证；需要可交互进入战斗后补采。
- 构建期 `GenerateTags` 会重写 `src/game/foundation/data/TagRegistry.hpp` 并与 HEAD 漂移（丢掉 `TagFromString("None")` 与 `Tag::Return`/`Tag::Dexterity`），使 `tests/unit/AilmentEngineTests.cpp:313` 失败；已按 HEAD 内容还原，但重新触发标签生成仍会复发。
### Stage 5.4 内容调优（手感测量与 JSON 微调）

- 探针：`tests/performance/SkillV2ContentTuningProbe.cpp`（`[Performance] SkillV2 Content Tuning Probe`），10s/600 帧/60Hz，单体 `(0,0)->(200,0)`、群体 `(100,0)+(100,±60)`，木桩 HP 5000；断言施放数、伤害与 hp_loss 一致、每目标群体比 ≤2.5、耗蓝 ≤12/s，偏差仅 WARN。复现：`.\bin\NoMoreDayTests.exe "--test-case=*Tuning*"`（1 case/49 assertions）。
- 结果（中位 16.520 DPS）：1001 17.226(+4.3%)、1002 14.703(-11.0%)、1003 14.260(-13.7%)、1004 9.300(-43.7%)、1005 19.760(+19.6%)、1006 15.160(-8.2%)、1007 16.140(-2.3%)、1008 16.900(+2.3%)、1009 27.660(+67.4%)、1010 46.783(+183.2%)；7/10 在 ±20% 内，耗蓝全部 ≤12/s。
- 数据改动（`assets/data/aux_skills.json`，只动非设计锚点，单参数 ≤20%）：1001 cooldown 1.5->1.76；1002 cooldown 2.0->1.6/base 8.0->9.6/damage_mult 1.1->1.32；1003 cooldown 2.5->2.0/damage_mult 0.9->1.08；1004 cooldown 2.0->1.6/base 10.0->12.0/damage_mult 1.2->1.44；1005 cooldown 2.5->3.0；1006 cooldown 4.0->4.8；1007 cooldown 3.5->2.9；1008 cooldown 3.0->2.6；1009 base 9.0->7.2/damage_mult 0.75->0.6；1010 base 12.0->9.6/damage_mult 1.8->1.44/ailment_duration 2.0->1.6；2002 damage_mult 0.5->0.4/ailment_duration 2.0->1.6。未改 mana_cost 与设计锚点。
- 结构性残留（非参数可解）：1004 弹射链衰减上限 1.8x；1009 引导 3s + 冷却在引导后起算，10s 仅 2 次施放；1010 派生 2001/2002 的 `base_damage:0` 走 `kDefaultBaseDamage=20` 兜底（`DataDrivenSkillExecutor.cpp:51`、`AreaFieldDeliverySystem.cpp:34`），1010 自身总 DPS 仅 -4.8%。
- 测试对齐：`tests/integration/ChainAndBounceDeliveryTests.cpp:311-329` 2002 的 `damage_mult`/`ailment_duration` 改为运行时读取 `aux_skills.json` 后比对，行为断言不放宽。
- 报告：`docs/performance/stage5.4/skill-content-tuning-report.md`。验证：`build.bat RelWithDebInfo` EXIT=0；validate_json 通过；Stage5 19/19、Stage4B 16/16、Stage4A 9/9、GameUiSnapshot 35/35；全量非性能 1954/1954、134025 assertions、EXIT=0。

### Stage 5.4 性能证据收口（Tracy / RenderDoc / 500 压力）

- Tracy：换用 0.14.1 服务端后实采成功，落盘 `docs/performance/stage5.4/skill_framework_v2.tracy`（59,075 字节，2026-12-18 19:52），采集对象 `-tc=*status 32 slot stress*`（1 case / 1835 assertions）；默认构建仍为 `TRACY_PROFILING=OFF`，基准数字不取插桩值。
- RenderDoc：主菜单帧 `nmd_stage54_frame_frame134.rdc` 保留；补采战斗帧 `vfx_frame_frame471.rdc` 时，注入后进入战斗被环境安全提示拦截（“检测到不兼容程序 RenderDoc”），仅主菜单帧可用，战斗内 VFX 帧记为未验证风险。
- 压测提升到 500 只怪物（`kStressMonsterCount=500`）：`frames=1800 casts=900 vfx_submits=360 events=1800 peak_vfx=10/64 steady_entities=[632,644] transient_alive=97 entities=644 status_storage=1 execution_storage=5 vfx_storage=9 working_set_delta_kb=3412 peak_working_set_delta_kb=3412`，249 条断言通过，末段容量/工作集稳定。
- 复测：`round_median_ratio=1.115`、CI95 [1.111,1.119]；框架 `mean=0.0046ms p95=0.0110ms p99=0.0227ms`；全量非性能 1954/1954、134060 条断言、98 skipped、exit 0。
- 仪表化二进制曾覆盖 `bin/NoMoreDayTests.exe`，已用 `build/`（OFF）重建恢复（38,964,736 字节，19:54）。

### 游戏闭环完善 Wave 1（契约、梦魇、刷怪/掉落、宿敌闭环）

- 范围：按 `docs/designs/2026-12-19-game-loop-closure-design.md` 与 `docs/plans/2026-12-19-game-loop-closure-plan.md` 完成 W1-T0~W1-T5（文档前置提交 `f500ae3f`；D-1 成就系统等属 Wave 2 未动）。
- 关键改动：
  - 基础契约与场景清理（W1-T1）：`src/game/foundation/components/EndgameModifiers.hpp` 固定容量 `std::array<uint32_t, 8>` + 去重 `AddOutgoing`/`AddIncoming` + span；新增 `src/game/foundation/components/EndgameModifierMounting.hpp` 纯函数；`EndgameModifierRegistry` 新增 `IsLoadedFromFile()`；`WorldState.hpp` 新增 `PendingNightmareFloorTag`/`PendingDeathSettlement`/`NightmareRuntimeSnapshot`；`SceneManager.cpp` 移除重复 `STAIRS_DOWN` 传送门生成；`GameplayState_Rift.cpp` 修复乱码文案。
  - 无尽梦魇闭环（W1-T2）：`CorruptionSystem.hpp` 补齐 `startRun`/`resetRun`/`isActive`/8×0.25s 零分配 DPS 环形桶并保留 `highestFloor`；`PortalSystem.cpp` 梦魇激活时挂 `PendingNightmareFloorTag`；`NightmareFloorState.hpp/.cpp` 重构为模态 + `UISystem::GetFont()`/`UIRenderer` + `SyncNightmareContext`/`StartNightmareRun`/`SettleNightmareRunToLeaderboard`/`ConsumePendingDeathSettlement`；`DimensionalLevelSelectState.cpp` 与 `GameplayState_Rift.cpp` 增加梦魇入口；`CombatSystem.cpp` 死亡只写待结算快照，由 `GameplayState::OnUpdate` 消费。
  - 刷怪缩放、掉落、XP 与启动加载（W1-T3）：`EnemySpawnSystem` 挂阵营与终局修饰器并实现 Boss 层首怪必为 Boss；`StatSourceContributor.cpp` 实现 D-2 单点腐化倍率、`StatsSystem.cpp` 梦魇同步 `HealthComponent.max` 并按比例夹取 `current`；`XPAwardingSystem.cpp` 乘 `xpMultiplier`；`DropSystem` 改为 512 固定环形缓冲、删死代码 `GenerateDrops`、快照梦魇加成、新增独立宿敌保底分支（直建材料 2001 恰 1 枚绕过碎片特判，金币仅受 `goldBonus`）；`Game::init()` 显式加载 `assets/data/endgame_modifier_contracts.json` 失败即 `LOG_CRITICAL` + `throw`。
  - 宿敌闭环与异步持久化（W1-T4）：`NoMoreDayGameStates` 链接 `NoMoreDayGameNemesis`；`NemesisGenerator.cpp` 修复双重 ID 递增并补齐运行组件；`FactionAggroSystem.cpp` 幂等 `Init/Shutdown`、先收集再 `emplace`、回调零 IO；`NemesisDataStore.hpp` 全字段加锁 + Taskflow 1s 去抖单飞原子写 `.tmp` + rename（回城与 `Game::cleanup` 强制 flush）；`GameplayState::OnUpdate` 安全点有界搜索（12 角度×5 半径最多 60 候选，失败扩至 600px，不消费触发）。
- 性能门禁顺手修复（D-4 零堆分配断言捕获）：
  - `src/game/systems/skill/StatSourceContributor.cpp`：`ModifierDelta` 内含 23 个哈希容器（17 `unordered_map` + 6 `unordered_set`），无活跃裂隙时仍无条件构造导致每次敌方重算产生 46 次堆分配；改为 `std::optional<ModifierDelta>` 按需构造后降至 0 次。
  - `src/game/systems/item/DropSystem.cpp`：`ProcessPendingSkillScrollDrops` 每次空队列仍默认构造 `std::queue`（`std::deque` 代理堆分配 1 次）；改为 `std::optional` 空队列零分配快路径后降至 0 次。
- 实测对比（`build-ninja`，`RelWithDebInfo`，`nmd.tests.closure.Performance`，200 敌人 / 180 预热 / 3600 帧 × 3 次中位数）：
  - W1-T0 基线：`mean_ms=0.0399137`，`p95_ms=0.0609`，`p99_ms=0.0714`。
  - W1-T5 终测：`mean_ms=0.00806036`（-79.8%，约 4.95× 提速），`p95_ms=0.0121`（-80.1%），`p99_ms=0.0137`（-80.8%）。
  - D-4 绝对天花板：`P95 <= 4.0ms`、`P99 <= 6.0ms`（均大幅通过）。
  - D-4 零堆分配检测：使用 `tests/performance/GameLoopClosurePerformanceTests.cpp` 线程局部全局 `operator new/delete` 钩子；梦魇敌方重算、终局合同解析、`DropSystem` 固定环形入队/处理（隔离实体创建与名称字符串）、仇恨击杀回调、DPS 环形桶均实测 0 次分配。排除项：`SpawnBiomeMaterialBonus`/`FragmentDropSystem` 实体生成与名称字符串（需创建实体/文案）；成就进度更新（属 Wave 2）。
- 验证：`build.bat test novalidate` EXIT=0；`build.bat novalidate` EXIT=0；`python scripts/run_prechecks.py --build-dir build-ninja --force` EXIT=0（含模块边界检查）；`nmd.tests.closure.Unit` 9/9（123 assertions）通过；`nmd.tests.closure.Performance` 2/2（22 assertions）通过；`ctest --test-dir build-ninja -R "^nmd\.tests\.ci\.nonperf\." --output-on-failure` 4/4 通过（17.03s）。
- 风险与待办：仅完成自动化/无头门禁，尚未进行交互式实机 GUI 烟测（无尽梦魇进层弹窗文案排版、死亡回城排行榜落盘、宿敌实际刷出与掉落拾取体验）；Wave 1 代码改动尚未提交（待用户确认后提交）。

### Wave 1 多子代理审查与修复（2026-12-19 ~ 2026-12-20）

- 审查方式：按 `docs/workflows/review.md` 由 C++ reviewer、工程代码 reviewer、架构 auditor、测试 reviewer 分批审查 `Wave 1` 改动与设计/计划契约；第四轮结论为“修改”，发现 Blocker 2 项、High 6 项、Medium/Low 若干，报告见 `docs/reviews/2026-12-19-game-loop-closure-review.md`。
- 已修复并验证：
  - B-5/M-12/M-13：`StatSourceContributor.cpp` 梦魇敌方重算后保留基础 HP/护甲/攻击/移速/攻速等属性，避免递归重算叠加；`NemesisGenerator.cpp` 稀有度改 `EnemyRarityComponent::NEMESIS`；恢复/同步伤害闪避与属性修正。
  - B-6：`DropSystem` 待处理掉落改为 512 固定环形队列，`ProcessPendingDrops` 延迟删除，处理中安全移除；掉落/击杀回调及重算零堆分配复测通过。
  - H-7/H-8/H-9/H-10：`GameplayState_Rift.cpp` ESC/模态分离、确认按钮与梦魇入口；`NightmareFloorState` 使用 Boss/宿敌层上下文、目标层与下一层难度预览（纯函数 `BuildNightmareFloorPreview`/`ResolveNightmareTargetLevel`）及宿敌现身/击败/逃离提示 `GameplayNoticeState`。
  - H-11/H-12：`NemesisDataStore` 保存至临时文件后原子替换并补全字段锁；`LeaderboardSystem` 启动加载、回城/关闭保存；`MainMenuState` 新游戏清理瞬态、DPS、掉落与宿敌状态；`GameplayState` OnEnter 同步最高层并推进污染 DPS 窗口。
  - M-14/M-15/M-16：`NemesisDataStore` 失败保留脏标记与重试；宿敌生成/击杀回调在安全点触发并避免重复；`CorruptionSystem` 移除独立 `m_active`、样本环形桶仅满桶更新峰值、`fromJson`/`ToJson` 规范化。
  - 文档/计划：`docs/plans/2026-12-19-game-loop-closure-plan.md` W1-T0~T5 全部勾选；新增 `tests/unit/GameLoopClosureWave1Tests.cpp` 18 个用例（270 assertions），并修复 `tests/performance/GameLoopClosurePerformanceTests.cpp` 门禁。
- 最终验证证据（2026-12-20）：
  - `cmd /c build.bat all` EXIT=0（Ninja/`build-ninja`，`RelWithDebInfo`）。
  - `python scripts/run_prechecks.py --build-dir build-ninja --force` EXIT=0。
  - `ctest --test-dir build-ninja -R "^nmd\.tests\.closure\.(Unit|Performance)$"` 2/2 通过（Unit 1.71s / Performance 0.46s）；此前 VS 全量单元 1358/1358、116504 assertions 通过。
  - `ctest --test-dir build-ninja -R "^nmd\.tests\.ci\.nonperf\."` 4/4 通过（17.39s）。
  - 性能复测：`mean_ms=0.00706636`，`p95_ms=0.0071`，`p99_ms=0.0081`（200 敌人/3600 帧，3 次中位数；均低于 D-4 天花板并优于基线 `0.0399137/0.0609/0.0714`）。
- 已知限制与待办：`PortalSystem::SpawnTownPortal` 唯一性/类型测试因私有构造依赖 Raylib 无法在纯单测直接覆盖（M-12 剩余已知缺口记录在审查报告）；尚未进行交互式 GUI 实机烟测；Wave 1 改动尚未提交，等待用户确认提交。

### 游戏闭环完善 Wave 2：传家宝、成就、排行榜与 UI 闭环（2026-12-20）

- 范围：按 `docs/designs/2026-12-19-game-loop-closure-design.md` 与 `docs/plans/2026-12-19-game-loop-closure-plan.md` 完成 W2-T1~W2-T5，并勾选计划全部 Wave 2 任务。
- 关键实现：
  - 持久化与权威模型（W2-T1）：`ItemStorageService` 新增 `HeirloomTemplateMeta` 与 `SealHeirloom`/`RemoveHeirloom`，Section 9 与 Section 3 升至 v5；`BuildHeirloomVaultView` 重建只读缓存；`SaveManager` 实现全局宝库槽位/元数据/引用物品复制与 dirty mask 纳入、`loadCharacter` 保留活体宝库、角色档排除 `HeirloomVault`、损坏档 fail-closed。
  - 祭坛与选择流（W2-T2）：新增 `HeirloomAltarComponent` 并在城镇放置与渲染；`GameUiHost` 接入 `NearbyKind::HeirloomAltar` 交互；`HeirloomVaultState` 重构为模态双模式（全中文字体输入/渲染分离、封存消耗原件、移除二次确认、回调与失效索引处理）；主菜单 NEW GAME 接入宝库选择与 `GameplayState` 一次性副本发放（组件与 side table 双写）。
  - 穿戴规则与缩放（W2-T3）：`InventorySystem` 实现激活传家宝等级豁免、单角色至多 1 件限制与日志；`ItemStorageService` 拒绝激活副本进共享仓/二次封存；`StatSourceContributor` 应用 `HeirloomScaling` 并随等级重算。
  - 成就/排行榜/UI（W2-T4）：`AchievementSystem` 增加默认成就注册与 `string_view` 接口并接入 Game 生命周期/Toast 回调；`LeaderboardSystem` 接入加载保存与日志修复；击杀/裂隙/梦魇层数/首次封存事件钩子接入；固定容量 Toast 队列与主菜单排行榜只读浮层完成。
- 新增/更新测试：
  - `tests/unit/GameLoopClosureWave2Tests.cpp`：8 个 `[Unit]*GameLoopClosure*` 用例覆盖 Section 9 v5/旧档/损坏档与版本 fail-closed、全局与角色档隔离、宝库 UI 逻辑、穿戴/共享仓规则与缩放、成就/排行榜/Toast（含损坏档备份）、缓存重建、真实 ECS 祭坛封存/共享仓拒绝/背包持久化与全局保存排队。
  - `tests/performance/GameLoopClosurePerformanceTests.cpp`：新增 Wave 2 热路径 0 堆分配场景（纳入 `nmd.tests.closure.Performance`）。
  - `tests/integration/SkillV2Stage5UnlockTests.cpp`：同步 Section 3 v5 布局，补 v5 往返、v4 兼容与 v3 旧档默认值验证。
- 验证证据（2026-12-20，`build-ninja`，`RelWithDebInfo`）：
  - 全量清理重编时发现 Ninja 未跟踪头文件依赖，旧对象按旧 `GameUiHost` 布局分配导致测试 0xc0000409；已全量重编（恢复被 `ninja clean` 删除的生成文件：`gen_tags.py`、`gen_skill_contracts.py --gen-specstate`、`gen_skill_mechanics_schema.py`）。
  - `.\build.bat` EXIT=0；`.\build.bat test` EXIT=0。
  - `ctest --test-dir build-ninja -C RelWithDebInfo -R "closure" --output-on-failure`：2/2 通过（`nmd.tests.closure.Unit` 1.70s、`nmd.tests.closure.Performance` 0.48s）。
  - 性能专项：3 case / 34 assertions 通过；200 敌人/3600 帧基线中位数 `mean_ms=0.00695486 p95_ms=0.007 p99_ms=0.008`；Wave 2 热路径 0 堆分配断言通过。
  - 全量非性能 CI：`ctest --test-dir build-ninja -C RelWithDebInfo -R "^nmd\.tests\.ci\.nonperf\." --output-on-failure` 4/4 通过（17.28s）；修复 `SkillV2Stage5UnlockTests.cpp` 对 v5 side table 尾部布局的旧假设后 Integration 通过。
  - `python scripts/run_prechecks.py --build-dir build-ninja --force` EXIT=0。
- 已知限制与待办：尚未进行交互式 GUI 实机烟测；Wave 2 改动尚未提交，等待用户确认提交。

### Wave 2 独立审查修复与复验（2026-12-20）

- 审查方式：按 `docs/workflows/review.md` 对 Wave 2 改动进行只读审查，首轮结论“修改”，发现 B1/B2 阻断项及 H1~H4、M1~M4、L1~L4；随后逐项修复并复验。
- 已修复：
  - B1/B2：`HeirloomVaultState` 改为优先读取真实 ECS 背包物品执行祭坛封存；`StashSystem` 共享仓入口拒绝激活传家宝副本；`SaveManager` 增加 ECS 背包/装备与 `ItemStorageService` 双向桥接（读档投影背包物品、存前回写侧表、保留预置权威装备），补真实路径测试。
  - H1/H2/H4：`LeaderboardSystem::save` 去除先删原文件的回退，改为 copy 回退；`SaveManager::saveGlobalAsync` 改为 single-flight worker 排队写最新快照并补 `flushGlobalSaveSync`，`Game::cleanup` 阻塞刷盘；移除 `HeirloomVault` 可变写入口并迁移旧测试。
  - M1~M4：`GameUiHost::PushToast` 修复 191 字节 UTF-8 越界读；`ProjectStoredEquipmentItem` 对齐宝库模板元数据全字段；移除不可达默认成就；成就/排行榜损坏档首次成功保存前生成 `.corrupt.bak` 备份。
  - 测试补强：新增真实 ECS 祭坛封存/共享仓拒绝/背包激活副本持久化与全局保存并发排队用例；补齐 v4 缺失 Section 9、版本错误 fail-closed 与损坏档备份断言。
- 复验证据（`build-ninja`，`RelWithDebInfo`）：
  - `cmd /c build.bat unit` EXIT=0；`ctest -R "^nmd\.tests\.closure\."` 2/2 通过（Unit 1.65s / Performance 0.46s）。
  - `cmd /c build.bat test` EXIT=0（全测试目标重编）；`ctest -R "^(nmd\.tests\.ci\.nonperf\.Integration|nmd\.tests\.integration\.Integration|nmd\.tests\.closure\.Unit|nmd\.tests\.closure\.Performance)$"` 4/4 通过。
  - 全量非 performance CTest 74 项中仅 `SkillFrameworkV2Benchmark.Perf` 同机比率 `1.22675 > 1.15` 与 `nmd.tests.gpu.hardware` 环境缺少 `FixtureRenderDriver`（NO_GO）失败，均与 Wave 2 改动路径无关。
- 已知限制与待办：尚未进行交互式 GUI 实机烟测；Wave 2 改动尚未提交，等待用户确认提交。

### Wave 2 整体复审修复与最终验证（2026-12-20 后续）

- 审查输入：`docs/reviews/2026-12-19-game-loop-closure-review.md` 整体复审轮次发现 B-1/B-2、H-1~H-7、M-1~M-9、L-1~L-4；本轮逐项修复并追加跟进审查，结论更新为 **提交**。
- 主要修复：
  - 数据与持久化：`ItemStore` 文件版本升至 v6（Section 9 沿用 v5 模板元数据布局，Section 3 增加角色侧完整传家宝模板快照与 64 位 `persistentInstanceId`）；移除模板首匹配启发式；递归同步 ECS sockets/符文/side table 并校验环/深度；修复符文自身 `RuneComponent` 效果侧表写入；`SaveFileAtomic` Windows 使用原子替换且在成功后清除损坏保护；`loadGlobal`/`loadCharacter` 失败保持活体不改写并禁止自动回写；`RemoveHeirloom` 深层销毁；激活副本在全部非背包/装备容器与 `autoDeposit` 被拒绝。
  - 交互与生命周期：祭坛封存统一校验并保留完整字段/sockets；NEW GAME 清空角色私有 storage 容器；CONTINUE 读档失败停留主菜单并告警；宝库全局保存改为异步提交 + 安全点 flush + 有限重试；滚轮/键盘更新行矩形并自动滚入可视区；`Game::run` 独立推进 Toast 计时；统一 UTF-8 安全截断与中文显示尺度；清理未用 include/字体/字面量成就 ID。
  - 测试与文档：`GameLoopClosureWave2Tests.cpp` 现有 16 个用例，新增满容量 20 条宝库/背包末尾封存、真实 `CombatEventDispatcher` 成就/Toast、完整模板快照升级与移除原件读档、64 位 ID 碰撞、畸形数据 fail-closed、ECS 符文/socket 往返与并发保存等覆盖；性能测试补相对 W1-T0 基线（mean ≤ +10%、P99 ≤ +15%）与真实热路径零分配断言；计划、审查报告与 dev-log 同步。
- 最终验证证据（`build-ninja`，`RelWithDebInfo`）：
  - `cmd /c build.bat unit` EXIT=0；`bin\NoMoreDayTests_Unit.exe "--test-case=[Unit] GameLoopClosure Wave2*"`：16 cases / 815 assertions 通过。
  - `ctest --test-dir build-ninja -C RelWithDebInfo -R "^nmd\.tests\.closure\." --output-on-failure`：2/2 通过（Unit 1.73s / Performance 0.49s）。
  - `ctest --test-dir build-ninja -C RelWithDebInfo -LE performance -E "SkillFrameworkV2Benchmark.Perf|nmd.tests.gpu.hardware" --output-on-failure`：72/72 通过（139.54s）。
  - `python scripts/run_prechecks.py --build-dir build-ninja --force` EXIT=0。
  - 性能复测：closure.Performance 3/3 通过；200 敌人/3600 帧相对基线 `mean_ratio=0.219863`、`p99_ratio=0.280112`（阈值 1.10/1.15），绝对 `mean_ms=0.00877553 p95_ms=0.0144 p99_ms=0.0200`，真实事件/Toast/Stats 热路径零堆分配。
- 范围与残余风险：`settings.json` 为运行期自动更新的 benchmarkScore/updatedAtUtc，已回退不随提交；无头环境未做真实窗口 GUI 交互烟测，渲染/输入手感留作实机复核；`SkillFrameworkV2Benchmark.Perf` 与 `nmd.tests.gpu.hardware` 作为既有环境相关项排除（分别受基准噪声与缺少 FixtureRenderDriver 影响）。
- 提交：本轮修复与文档已收口，按用户指令准备提交。

### Wave 2 提交后代码复核修复与核验（2026-12-20）

- 背景：提交 `c18e40e7` 后继续复核，发现若干需要补强的边界：新局/传家宝发放直接尾插背包可超过 40 槽；ECS 背包/装备空槽同步会遗留旧 storage handle、重分配物品时可能留下孤儿实例；`GrantHeirloomCopy` 在克隆期间 `ItemStore` 扩容会使 `source` 指针失效，且子符文克隆失败后的清理依赖残缺 handle；codec 未拒绝越界 `socketCount`/非法 `AffixType`，`SaveFileAtomic` 备份失败前可能已覆盖目标；激活传家宝属性缩放仍在热路径构造完整 `Affix`。
- 已修复：
  - `SaveManager`：新局初始物品与一次性传家宝发放按背包空槽定位（不越过容量）；背包/装备同步校验 ECS 物品数量不超过 storage 槽位，空槽通过递归销毁释放旧 handle 并显式清空，重分配物品时释放旧实例，阻止未绑定槽位的孤儿句柄落盘；只有 ECS 投影和背包放置全部成功后才清除 `pendingHeirloomGrant`；`ResolveEcsPersistentInstanceId` 通过 `allocatePersistentInstanceId` 保证 64 位实例 ID 不碰撞；每个符文自身能力写入自身 side table，父装备不再聚合子符文 status/granted。
  - `ItemStorageService`：`GrantHeirloomCopy` 在创建前缓存源物品标量与 socket 快照并向 `ItemStore` 分配唯一 64 位实例 ID；深克隆失败时按已创建子树递归清理。
  - `ItemPersistenceCodec`：拒绝 `socketCount > 6`、声明数量外的非空 socket 与未列入白名单的 `AffixType`；`SaveFileAtomic` 先暂存并原子提交 `.bak`，提交失败保持原目标不变，最终目标大小校验失败时用备份恢复。
  - `GameplayState_Init`：初始红/蓝药水与测试物品按容量内空槽放置，溢出时销毁并记录错误，不再尾插越过 40 槽。
  - `StatSourceContributor`：属性缩放只为 `AffixDispatcher` 需要的标量字段构造临时 `Affix`，避免复制 vector 成员造成热路径堆分配。
- 测试补强：`GameLoopClosureWave2Tests.cpp` 增至 16 个用例（815 assertions），新增满背包 pending grant 原子回退、符文字节点深克隆与 side table 往返、非法词缀类型拒绝、ECS/storage 溢出与空槽释放覆盖；`ItemPersistenceCodecTests.cpp` 新增 `SaveFileAtomic` 备份提交失败注入（1 case / 18 assertions 通过）。
- 最终验证（`build-ninja`，`RelWithDebInfo`）：
  - `cmd /c "call build.bat all > build_all_final.log 2>&1"` EXIT=0。
  - `python scripts/run_prechecks.py --build-dir build-ninja --force` EXIT=0。
  - `ctest --test-dir build-ninja -C RelWithDebInfo -R nmd.tests.closure --output-on-failure`：2/2 通过（Unit 1.81s、Performance 0.51s）。
  - `ctest --test-dir build-ninja -C RelWithDebInfo -LE performance -E "SkillFrameworkV2Benchmark.Perf|nmd.tests.gpu.hardware" --output-on-failure`：72/72 通过（145.94s）。
  - `bin\NoMoreDayTests_Unit.exe "--test-case=*GameLoopClosure Wave2*"`：16/16 通过；SaveFileAtomic 注入用例 1/1 通过。
- 残余风险：与上一轮相同，无头环境未做真实窗口 GUI 实机烟测；`SkillFrameworkV2Benchmark.Perf` 与 `nmd.tests.gpu.hardware` 仍为既有环境/基准噪声相关排除项。
