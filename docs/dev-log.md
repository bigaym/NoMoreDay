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
