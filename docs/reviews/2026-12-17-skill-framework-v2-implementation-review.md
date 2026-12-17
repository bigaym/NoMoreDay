# 技能框架 v2.0（UMR v3 + YOG）实施评审

## 1. 审查目标

对“技能框架优化整合 v2.0（UMR v3 + 非专精技能扩展 + YOG 基础接入）”P0–P4 的实施结果进行提交前评审，重点确认：

- 实现是否满足设计：`docs/designs/2026-12-16-non-spec-skill-extension-and-yog-integration-design.md`
- 实现是否满足 YOG 指南：`docs/designs/2026-12-16-yog-skill-parsing-and-template-guide.md`
- 是否完成计划及验收条件：`docs/plans/2026-12-16-skill-framework-v2-umr-v3-and-yog-base-plan.md`
- 是否满足 `docs/workflows/review.md`、`conductor/code_standard.md` 与 `AGENTS.md` 的代码质量、热路径、数据安全与测试证据要求。

评审按六类并行进行：核心数值/UMR/Attribute/Stats、触发/事件/状态/致死保护、技能执行与投递、存档/UI/集成、数据资产/YOG/脚本/构建门禁、测试质量与覆盖。

## 2. 结论

**提交**

2026-12-17 最终复核：首次审查发现的 B1–B4、H1–H17、M1–M22、L1–L10 均已修复并补充回归测试；计划 §5 Definition of Done 五项已逐项核验通过，验证证据见 §12、§12.1 与 §13。2 个既有 GPU/VFX 环境失败作为显式记录的剩余风险，不属于本次实现代码路径。

以下为首次审查（历史记录）的结论与阻断点，保留用于追踪：

> **首次审查结论：修改**
>
> P0–P4 的主干能力已经落地，构建与既有自动化测试均通过，正式配置表、UMR v3 运行时、数据驱动执行/投递、状态/被动机制/致死保护、能力装配、存档恢复、UI 合并、YOG 工具与门禁都有实际实现，且未发现旧测试被削弱或核心框架方向偏离设计。
>
> 但当前实现不满足“可提交”标准，阻断点集中在：
>
> 1. 多个每帧/热路径仍存在堆分配，以及每实体调用路径上的 `std::string` 比较，违反 `review.md` 硬否决与设计零堆约束。
> 2. 遍历 EnTT 组件时持有组件引用/指针跨实体创建、销毁或组件增删，存在悬垂引用风险。
> 3. 部分验收测试存在条件必真断言、只验证存在性不验证行为，甚至把 `trigger_depth=2` 的绕过行为固化为通过条件。
> 4. 多个运行时行为与设计不符：帧内系统顺序倒置、触发深度门禁不一致、动态属性监视未完成且精度不足、多实例状态重复到期事件、致死保护与预算路径缺口、DataDriven 烘焙档案未消费、Skyfall/AreaField 与 Orbit/Chain 生命周期及参数缺失、ECS 到持久化侧表的能力 ID 桥接缺失。
> 5. 工具链在真实 `.bin`（MessagePack）与干净检出场景下失败。
>
> 完成本报告 B1–B4、H1–H17 以及可行的 M1–M22 修复，并补充相应回归测试后可再次评审。

## 3. 审查轮次

首次实施评审。

评审方式为只读分类评审 + 父代理抽查：

- 六路只读子代理并行审查，全部给出“修改”结论；其中技能执行与投递审查原会话因输出过长连续截断后，已按要求更换新子代理完成审查。
- 父代理对关键发现逐条用 `rg`/`Read` 复核源码与设计/计划条款。
- 审查期间未修改源码、未编译、未运行测试；本文引用的构建与测试结果来自评审前的实施收尾验证记录。

## 4. 输入

- 设计与指南：
  - `docs/designs/2026-12-16-non-spec-skill-extension-and-yog-integration-design.md`
  - `docs/designs/2026-12-16-yog-skill-parsing-and-template-guide.md`
- 计划：`docs/plans/2026-12-16-skill-framework-v2-umr-v3-and-yog-base-plan.md`
- 评审与工程标准：`docs/workflows/review.md`、`docs/workflows/implementation.md`、`docs/workflows/testing.md`、`conductor/code_standard.md`、`AGENTS.md`
- 工作区变更：`git status --short` 共 140 条记录；源码与测试通过 `rg`/`Read` 复核。MCP 图谱此前索引存在 skipped 路径，子代理部分无 MCP 工具，故本轮以源码实读为准。
- 评审前最终验证记录（由实施收尾阶段执行）：
  - `cmd /c build.bat check`：通过（但见 H9：干净检出时缺生成物会失败）
  - `cmd /c build.bat`（RelWithDebInfo）、`cmd /c build.bat release`：均通过
  - `ctest --test-dir build -C RelWithDebInfo -R "^nmd\.tests\.unit$"`：通过
  - `ctest --test-dir build -C RelWithDebInfo -R "^nmd\.tests\.integration$"`：通过
  - `SkillFrameworkV2` E2E：13/13 用例、477/477 断言通过
  - `ctest --test-dir build -C Release -R SkillFrameworkV2Benchmark`：通过；framework mean 约 0.0021–0.0026ms，属性管线 ratio 约 1.074–1.110
  - `python -m unittest discover -s tests/python -p "*GateTest.py"`：87 tests OK
  - `python -m unittest discover -s tests/python`：196 tests 中 18 个 `ModuleBoundaryCheckerTest` 失败，经确认为仓库无基线夹具的既有环境问题，新增 GateTest 全部通过
  - `python scripts/validate_json.py assets/data`、`python scripts/gen_modifier_runtime.py --check`、`git diff --check`：均通过
- 评审中核实的非缺陷项：`PersistentCooldownComponent` 满 16 槽时拒绝新增并拒绝重置既有长 CD，符合设计 `:147` 明文要求；子代理将其列为缺陷属误报，本报告不作为发现项。

## 5. 变更文件边界

评审时 `git status --short` 共 140 条：52 条未跟踪、88 条已修改。主要范围：

- 核心运行时（`src/game/**` 修改 57 个文件，另有新增头/源文件）：UMR v3 类型/评估器/注册表、`AttributePipeline`、`StatsSystem`、`ProcEngine`、`TriggerRuleComponent`、`SkillStatusService`、`PassiveMechanismSystem`、`CapabilityAssembler`、`SkillSystem`、投递/执行系统、`SaveManager`、UI、`GameplayState` 等。
- 渲染契约：`src/engine/render/SkillVfxEvent.hpp`。
- 测试：`tests/unit` 15 个修改 + 新增单测、`tests/integration/SkillFrameworkV2EndToEndTests.cpp`、`tests/performance/SkillFrameworkV2Benchmark.cpp`、`tests/TestCommon.hpp`、`tests/CMakeLists.txt`、`tests/python`、`tests/fixtures/yog_mock/`。
- 数据与工具脚本：`assets/data/aux_skills.json`、`assets/data/status_skills.json`、`assets/data/modifier_v2/status_skill_modifiers.json`、`modifier_catalog.json`、`scripts/validate_json.py`、`scripts/import_yog_skill_template.py`、`scripts/gen_modifier_runtime.py`、`scripts/gen_modifier_runtime_v2.py`、`scripts/check_monster_behavior_dispatch.py`、`build.bat`、`CMakeLists.txt`。
- 文档：设计、YOG 指南、计划、可行性评审报告（均未跟踪）；本次新增本评审报告。
- 配置文件：`opencode.json`（插件配置，与本次功能无关）、`.gitignore`（其中 `:73-77` 忽略 modifier runtime 生成物，与 H9 相关）。

`TagRegistry.hpp` 的误删已在评审前恢复，不在当前 diff 中。

## 6. 范围对齐

### 6.1 已完成且方向一致的部分

- **UMR v3**：统一 v3 运行时格式与 ABI（64/24/64/16B）、v2 兼容 shim、Python 生成器、C++ 加载器、Pass 1/Pass 2、opcode 50–54 源/目标映射均已落地；`ResolveOpScale` 动态缩放重复计算已在 E2E 中暴露并修复。
- **事件/触发/状态/致死**：29 种 `CombatEventType` 均接入路由；`ProcEngine` 具备每帧事件缓冲、预算、冷却、防重入与持久化冷却；`SkillStatusService` 两阶段 Tick、失效 caster 清理、4 个 `status_flags` 真实消费端、`PassiveMechanismSystem` 与致死保护三级优先级均已实现；固定容量组件多含 `static_assert` 与满槽告警。
- **数据驱动与投递**：`SkillRegistry::LoadAuxSkillsFromJson`、`DataDrivenSkillExecutor`、`BakedAuxProfile` 16 槽缓存、`SkillSpecializationBaker::BakeDataDriven`、Projectile 墙面反弹、Chain 弹射、Deferred 触发与 `trigger_depth` 基础框架已实现；正式 1001..1010、2001..2003 已由 `assets/data/aux_skills.json` 提供。
- **能力装配与持久化**：装备/星盘/状态授予记录汇聚、`CapabilityAssembler` 签名去抖与 UMR 同步、`PersistentCooldownComponent` 与 `TimedSkillStatus` 存档字段、读档后重建能力、UI 只读合并 legacy/SkillStatus buff、hotbar 占位文字与进度清零均已实现。
- **YOG 与门禁**：离线 YOG importer、正式数据自研重映射、modifier runtime 生成器与多项 Python GateTest 已落地；正式 3001..3006 语义闭合，modifier 记录与 catalog 引用闭合，表域命名空间允许与 runes/materials 重 ID；合成 YOG 夹具无版权内容。
- **计划状态**：P0–P4 全部任务已标记 `[x]`；评审前最终验证中构建、单元/集成/E2E/Release benchmark、87 个新增相关 Python GateTest 均通过。

### 6.2 与设计/计划不一致或未闭环的部分

| 维度 | 设计/计划要求 | 实际实现 | 判定 |
| :--- | :--- | :--- | :--- |
| 帧内顺序 | 计划 §2.3、设计 §4.5：状态 Tick/机制先于能力装配与属性刷新 | 实际 `MovementStance → ... → CapabilityAssembler → DynamicStatWatch → StatsSystem → ... → EffectSystem(SkillStatus Tick)/PassiveMechanism` | 不一致（H1） |
| 触发深度 | 设计 §4.1.4/§7.3：入口 `trigger_depth>=2` 即阻断 | `SkillSystem::TriggerCast` 允许 `depth==2`，Skyfall 上限 3，Deferred 仅拒绝 `>2`；测试还把 depth=2 生成 AreaField 视为通过 | 不一致（H2/M16） |
| 零堆热路径 | 设计 §3.3/§7.2、计划 P0-4/P2/P3 零堆约束 | 状态 Tick、被动机制、能力装配、技能规格适配、投递载体等处仍使用 `std::vector`/`thread_local vector`/`unordered_map` | 未满足（B1） |
| DataDriven 有效档案 | 设计 §4.1.3、计划 P2-3：UMR 交付算子影响蓝耗/CD/充能，TryCast/冷却/UI 使用有效值 | `BakedAuxProfile` 对 DataDriven 强制 `is_baked=false`，施法与冷却路径只查 `GetValidBakedSkillProfile`，`effective_cooldown`/`effective_mana_cost`/`effective_charges` 从未被消费 | 未闭环（H11） |
| Skyfall/AreaField | 设计 §4.1.3/§4.1.4：消费 DataDriven 档案、异常与 `leave_field` 子技能参数/深度 | `AreaFieldDeliverySystem` 取不到 DataDriven 档案，硬编码倍率/5s/0.3s/0.5x，新增异常未施加，`leave_field` 未传 `trigger_depth+1` | 未闭环（H12/H2） |
| 投递载体生命周期 | 设计 §4.1/§7.2：投递结束清理实体，duration 生效 | ChainBranch 载体不销毁、Orbit 哨兵不按 duration 过期且 count 重复表达；Boomerang 继承射程 lifeTime 会在回程前被销毁 | 不一致（H13/H14/M15） |
| 动态属性监视 | 计划 P0-4：状态栈/光环监视、条件阈值触发 | `UpdateDynamicWatches` 仍留有 P3 接入点 TODO，未实现 `ActiveStatusStacks`/`ActiveAuraCount`；HP/MP/护盾以 1% 整数档位代替阈值跨越 | 未闭环（H3/H4） |
| 能力来源持久化 | 设计 §5/P3-3：装备词缀 `status_skill_ids` 进入能力装配与存档 | 生产端缺少 ECS `Affix.status_skill_ids` → `ItemSideTableData.status_skill_ids` 桥接（`ItemStorageTypes.hpp:167-172` 注释也标注 T-P3-3 TODO） | 缺失（H8） |
| 唯一状态 ID / 正式数据 | 设计 §6.2 与计划验收：`10+3+6`，3001..3006，3007 预留寒冰屏障 | 新增未登记的 3008 作为 3006 光环子状态，且测试/过滤器硬编码 3008 | 偏差（M6） |
| 存档加载失败可见性 | 设计 §4.5：读档前校验注册表加载；加载失败不得静默降级 | `Game.cpp` 对 `status_skills.json` 解析失败仅 `LOG_ERROR` 后继续空注册表；`SaveManager` 仅在新字段非空时校验注册表 | 不一致（M18/M19） |
| YOG 真实输入 | YOG 指南：支持 `example_14_6M.bin` MessagePack 3 行恢复；多版本表取最大/全量 | importer 对所有 `.bin` 直接 XML 解析，真实输入必抛异常；多版本 table 选择未实现 | 未满足（H10/M8） |
| 干净检出验证 | 计划 DoD：干净工作区可复验 | `build.bat check` 调 `gen_modifier_runtime.py --check`，而 `.bin` 被 `.gitignore` 忽略且仅 CMake 生成 | 不一致（H9） |
| 正式技能行为验证 | 计划 DoD/E2E 验收：1001..1010 与 2001..2003 完整闭环 | 多数正式技能只验证组件挂接，无伤害/异常/成长/生命周期断言；3004 绕过真实伤害管线 | 证据不足（H15–H17） |

## 7. 质量与风险评估

### 7.1 分类评审结论汇总

| 类别 | 范围 | 结论 | 关键阻断/高风险 |
| :--- | :--- | :--- | :--- |
| A 核心数值与 UMR | UMR v3、`ModifierEvaluator`、`ModifierRuntimeRegistry`、`AttributePipeline`、`StatsSystem`、`EntityModifierState` | 修改 | 每实体字符串比较（B2）、动态监视 TODO/1% 档位（H3/H4）、热路径分配、过滤器上下文失效与双入口差异 |
| B 触发/状态/致死 | `ProcEngine`、`TriggerRule`、`SkillStatusService`、`PassiveMechanismSystem`、`CapabilityAssembler`、致死保护 | 修改 | 热路径 vector（B1）、EnTT 悬垂引用（B3）、帧顺序（H1）、深度（H2）、重复到期事件、持久冷却/预算缺口 |
| C 技能执行与投递 | `SkillSystem`、`DataDrivenSkillExecutor`、Baker、Chain、Projectile、AreaField、Orbit、Sentinel、投递测试 | 修改 | DataDriven 烘焙档案未消费（H11）、AreaField 参数缺失（H12）、深度不一致（H2）、载体/哨兵泄漏与生命周期（H13/H14）、回旋镖寿命、VFX/成长字段缺口 |
| D 存档/UI/集成 | `SaveManager`、`SaveData`、`Game.cpp`、`GameplayState`、`GameUiSnapshotBuilder`、`SkillHotbarController` | 修改 | 帧顺序（H1）、词缀能力 ID 无生产桥（H8）、注册表加载失败静默（M18/M19）、Ring 投影不一致（M17） |
| E 数据/YOG/脚本/构建 | 正式 JSON、`validate_json.py`、`gen_modifier_runtime.py`、YOG importer、`build.bat`、GateTest | 修改 | 真实 `.bin` 崩溃（H10）、干净检出 `build.bat check` 失败（H9）、3008 偏差（M6）、门禁/生成器校验缺口（M5/M7/M8） |
| F 测试质量与覆盖 | E2E、benchmark、单元/集成/Python 测试辅助与夹具 | 修改 | 条件必真断言（B4）、正式技能覆盖不足（H15）、基准夹具与双 Tick（H16）、旧 1..12/3002 断言过浅（H17）、反向锁定深度缺陷（M16） |

### 7.2 代码标准对照

- **§2.1 热路径零堆分配**：多处每帧路径使用 `std::vector`、`thread_local std::vector`、返回 `ModifierDelta`（含 18 个 `unordered_map`）以及动态 `sort/unique`，与计划“固定有界缓冲/零堆”承诺冲突（B1）。部分结构已使用 `std::array` 与容量告警，但未贯彻到所有热点。
- **§7.2 字符串无关核心逻辑**：`AttributePipeline::Calculate` 对每个实体调用 `ModifierRuntimeRegistry::EnsureLoaded()`，内部进行 `std::string` 路径比较（B2）；`OnSkillCast` 丢失 tag 等信息也使字符串/标签过滤失效（M10）。
- **§5.3 EnTT 迭代安全**：遍历期间同步触发可创建/销毁实体的回调，且持有组件引用/裸指针跨操作（B3）；`SkillStatusService` Phase A 内改组件结构（M9）。
- **资源与生命周期**：Chain 载体实体、Orbit 哨兵未清理/不过期；`Orbit` 刷新每次分配 vector；Boomerang 寿命设置与投射物到期销毁冲突（H13/H14/M15）。
- **数据结构与并发**：`ModifierRuntimeRegistry` 路径字符串与 `loaded` 标志存在无锁并发访问（M2）；`ProcEngine` active mask 短路条件有误（L8）。
- **接口与错误处理**：`EntityModifierRuntimeComponent::Add` 失败被吞且热路径无诊断；若干 Python 加载/生成路径缺少异常捕获或字段范围校验；`SaveManager` 部分容错路径不对称。
- **未发现**：审查范围内未发现裸 `new/delete`、`dynamic_cast`、C 风格强转或裸 `std::thread`；固定容量结构普遍具备 `static_assert`；旧 1..12 基础数据和测试未被削弱。
- **测试有效性**：存在硬否决 1 的条件必真断言（B4），且部分测试以当前实现为准反向固化缺陷（M16）；基准测试没有验证满配夹具与统计稳健性（H16/M21）。

### 7.3 严重度汇总

| 编号 | 严重度 | 发现 | 关键证据 |
| :--- | :---: | :--- | :--- |
| B1 | Blocker | 多处每帧/热路径仍堆分配 | `SkillStatusService.cpp:475-578`、`PassiveMechanismSystem.cpp:434-438`、`CapabilityAssembler.cpp:704-933`、`SkillSpecializationBaker.cpp:447`、`SkillSpecModifierAdapter.cpp:119-247`、`ChainBranchDeliverySystem.cpp:243-250`、`DataDrivenSkillExecutor.cpp:484-495` |
| B2 | Blocker | 每实体热路径执行字符串路径比较 | `AttributePipeline.cpp:677-678`、`ModifierRuntimeRegistry.cpp:146-154` |
| B3 | Blocker | 持 EnTT 组件引用/指针跨结构变更 | `SkillSystem.cpp:1901-2031`、`PassiveMechanismSystem.cpp:458,122-374`、`CombatSystem.cpp:460-601` |
| B4 | Blocker | 条件必真/空断言测试 | `SkillFrameworkV2EndToEndTests.cpp:576,761,1128,1216` |
| H1 | High | 帧内处理顺序倒置，状态/机制晚一帧 | `GameplayState.cpp:360-364,722-724`、`EffectSystem.cpp:99-102` |
| H2 | High | 触发深度门禁不统一，允许第三层嵌套/跳过 | `SkillSystem.cpp:84,1718-1720`、`AreaFieldDeliverySystem.cpp:36,474-481`、`ProjectileSystem.cpp:1169-1171`、`ProcEngine.cpp:294,424` |
| H3 | High | 动态属性监视缺少状态栈/光环监视 | `StatsSystem.cpp:558-640`、`DynamicStatWatchComponent.hpp:36-37,54` |
| H4 | High | HP/MP/护盾监视按 1% 档位而非阈值跨越 | `StatsSystem.cpp:592-619` |
| H5 | High | 同 ID 多实例到期生成重复事件 | `SkillStatusService.cpp:500-530,548-573` |
| H6 | High | 致死规则未先检查持久冷却 | `CombatSystem.cpp:539,553-563` |
| H7 | High | `skill_id==0` CastSkill+返还冷却绕过预算 | `ProcEngine.cpp:103-108,118-125,453-459` |
| H8 | High | ECS 词缀 `status_skill_ids` 无生产持久化桥接 | `ItemStorageTypes.hpp:167-172`、`ItemFactory.cpp:361,473,612`、`ItemPersistenceCodec.cpp:846` |
| H9 | High | 干净检出 `build.bat check` 必失败 | `build.bat:322`、`.gitignore:73-77`、`gen_modifier_runtime.py:675-683`、`CMakeLists.txt:238-243` |
| H10 | High | YOG importer 对真实 MessagePack `.bin` 直接 XML 解析崩溃 | `import_yog_skill_template.py:22,93-104,204-218`、指南 `:42-55` |
| H11 | High | DataDriven `BakedAuxProfile` 有效蓝耗/CD/充能/算子未被消费 | `SkillSpecializationBaker.cpp:447`、`SkillSystem.cpp:2098-2221` |
| H12 | High | Skyfall/AreaField 丢失 DataDriven 参数并硬编码倍率/时长 | `AreaFieldDeliverySystem.cpp:446-507` |
| H13 | High | ChainBranch 载体实体泄漏 | `ChainBranchDeliverySystem.cpp:114,243-250` |
| H14 | High | Orbit 哨兵 count 重复且 duration 永不生效 | `DataDrivenSkillExecutor.cpp:497-521`、`OrbitingSentinelDeliverySystem.cpp:20-37` |
| H15 | High | 正式技能 1001..1010/2001..2003 E2E 行为断言不足 | `SkillFrameworkV2EndToEndTests.cpp:539-694,946-954` |
| H16 | High | 基准夹具非满配、失败静默且每帧双推机制 | `SkillFrameworkV2Benchmark.cpp:43-104,132-133,390-391` |
| H17 | High | 旧 1..12 与 3002 链式断言过浅 | `SkillFrameworkV2EndToEndTests.cpp:1502-1514,825-826,845-849` |
| M1 | Medium | 光环计数按唯一状态 ID 且 32 槽溢出静默 | `EntityModifierState.hpp:87-123,193-225` |
| M2 | Medium | 运行时注册表路径/loaded 状态数据竞争 | `ModifierRuntimeRegistry.cpp:146-187,268` |
| M3 | Medium | UMR 过滤上下文硬编码并清空星盘/技能字段 | `EntityModifierState.hpp:132-138`、`ModifierEvaluator.cpp:162-205` |
| M4 | Medium | 双评估入口在 `effectivePoints==0` 时语义不同 | `ModifierEvaluator.cpp:543-594,597-642` |
| M5 | Medium | 生成器 source/target 解析与参数校验缺口 | `gen_modifier_runtime.py:334-380,550`、`ModifierRuntimeRegistry.cpp:38-40,253-265` |
| M6 | Medium | 新增未登记状态 3008 | `status_skills.json:148,155-169`、设计 `:476-484,520` |
| M7 | Medium | 资产门禁/状态加载契约校验缺口 | `validate_json.py:168-199,312-347,453-495,519-554,598-671,616-646,690`、`StatusSkillRegistry.cpp:344-502` |
| M8 | Medium | YOG importer 未按多版本表选择规则实现 | `import_yog_skill_template.py:147-153` |
| M9 | Medium | Phase A 视图遍历中修改组件结构并置脏 | `SkillStatusService.cpp:526` |
| M10 | Medium | `OnSkillCast` 丢失真实 tags/mana_cost/target | `SkillSystem.cpp:1943-1947` |
| M11 | Medium | DataDriven CastImpact VFX 重复或缺失 | `DataDrivenSkillExecutor.cpp:566-579`、`SkillSystem.cpp:1924-1927` |
| M12 | Medium | GroundField 伤害未消费成长/暴击字段 | `DataDrivenSkillExecutor.cpp:444-477` |
| M13 | Medium | `delay`/`chain_falloff` 默认值 0 被当作显式配置 | `DataDrivenSkillExecutor.cpp:408-433` |
| M14 | Medium | 非弹射投递未消费 `on_hit_skill_id` | `DataDrivenSkillExecutor.cpp:240-258`、`DeliveryArchetypes.hpp:41-66` |
| M15 | Medium | Boomerang 寿命与到期销毁语义冲突 | `DataDrivenSkillExecutor.cpp:353-363`、`ProjectileSystem.cpp:617-630` |
| M16 | Medium | 深度测试反向锁定绕过行为 | `ChainAndBounceDeliveryTests.cpp:308-315` |
| M17 | Medium | 存档 Ring 投影与 Rune Ring 处理不一致 | `SaveManager.cpp:202-243`、`CapabilityAssembler.cpp:84-120` |
| M18 | Medium | 空新字段跳过注册表加载校验但读档仍重建能力 | `SaveManager.cpp:64-100,590` |
| M19 | Medium | `status_skills.json` 解析失败仅记录错误继续空表 | `Game.cpp:258-274` |
| M20 | Medium | 测试污染全局 UMR 单例与顺序依赖 | `DynamicStatWatchTests.cpp:303-349`、`SaveManagerCapabilityTests.cpp:726-731`、`TestCommon.hpp:19-22,184-204` |
| M21 | Medium | 基准基线等效性与统计护栏不足 | `SkillFrameworkV2Benchmark.cpp:308-354,414-423,464-475` |
| M22 | Medium | 随机持久化测试依赖全局 RNG、非确定 | `ItemPersistenceStatusSkillIdsTests.cpp:248-280` |
| L1 | Low | 测试死代码、忽略返回值与间接断言 | `SkillFrameworkV2EndToEndTests.cpp:361-365,486-487`、`SkillHotbarControllerTests.cpp:189-250` |
| L2 | Low | 浮点阈值测试贴边 | `PassiveMechanismTests.cpp:553-558` |
| L3 | Low | TestCommon 忽略 status_skills 加载返回值 | `TestCommon.hpp:194-203` |
| L4 | Low | benchmark 不在默认 CI 且未强制 Release | `tests/CMakeLists.txt:54-61,72-79` |
| L5 | Low | 持久冷却阈值常量重复定义 | `ProcEngine.cpp:24`、`CapabilityAssembler.cpp:37` |
| L6 | Low | `StatusSkillIdsJson` 未过滤 3000..3999 | `StatusSkillIdsJson.hpp:13-48` |
| L7 | Low | 运行时槽满吞返回值/无日志、CRC 零后门、派生属性契约不清 | `EntityModifierRuntimeComponent.hpp:26-32`、`CapabilityAssembler.cpp:564-569`、`ModifierRuntimeRegistry.cpp:38-40`、`AttributePipeline.cpp:765-831` |
| L8 | Low | `active_event_mask` 短路条件错误 | `ProcEngine.cpp:309-312` |
| L9 | Low | YOG/门禁脚本编码、异常、u32 范围、负例与版权边界说明不足 | `import_yog_skill_template.py`、`validate_json.py`、`gen_modifier_runtime.py`、门禁测试 |
| L10 | Low | 限时状态 `source_kind=None` 容错与冷却校验不对称 | `SaveManager.cpp:90-95` |

## 8. 发现项

### B1（Blocker）每帧/热路径存在多处堆分配与按值返回动态容器

**观测与证据**：

- `src/game/systems/skill/SkillStatusService.cpp:475-476,488,532,578` 每帧构造 `overflow_pending` 与 `dirty_entities` 两个 `std::vector` 并 `push_back`。
- `src/game/systems/skill/PassiveMechanismSystem.cpp:434-438` 每帧构造 `entities` 向量并 `reserve/emplace`。
- `src/game/systems/skill/CapabilityAssembler.cpp:704,798-799,825-876,831,847,856,873,933` 在脏实体扫描与签名计算中多次构造临时 `std::vector`/`pair` 集合并重复扫描。
- `src/game/systems/skill/SkillSpecializationBaker.cpp:447` 回退调用 `EvaluateSkillDeliveryDeltas`；`src/game/systems/modifier/SkillSpecModifierAdapter.cpp:119-140,227-247` 每次构造 `std::vector` 并 `sort/unique`；`ModifierEvaluator::Evaluate` 返回含约 18 个 `unordered_map` 的 `ModifierDelta`，每次施放堆分配。
- `src/game/systems/skill/ChainBranchDeliverySystem.cpp:243-250` 使用 `static thread_local std::vector`，首次使用或扩容时分配且不可重入。
- `src/game/systems/skill/DataDrivenSkillExecutor.cpp:484-495` 刷新哨兵时每次分配 `std::vector stale_sentinels`。

**影响**：违反 `review.md` 硬否决 12、`code_standard.md` §2.1 与设计 §3.3/§7.2 零堆热路径要求，在群体战斗高频触发时产生持续分配与抖动。

**修复建议**：全部改为成员/栈上有界固定缓冲（`std::array` + count/容量位图），超限时告警/延迟处理；技能规格适配提供定长 recordIds 与零堆评估入口（或保证 aux 预烘焙缓存必中、不回退）；Chain/Orbit 改用组件内固定数组或帧末延迟销毁列表，禁止 `thread_local vector` 和按值返回动态 map。

### B2（Blocker）`AttributePipeline` 每实体调用路径执行字符串比较

**观测与证据**：`src/game/foundation/stats/AttributePipeline.cpp:677-678` 在逐实体属性计算中调用 `ModifierRuntimeRegistry::EnsureLoaded()`；`src/game/systems/modifier/ModifierRuntimeRegistry.cpp:146-154` 的快路径比较 `m_loadedPath.empty() || m_loadedPath == path` 及 `m_failedPath == path`，为热路径 `std::string` 比较分支；同时存在 M2 的无锁读写竞态。

**影响**：违反 `review.md` 硬否决 7 与 `code_standard.md` §7.2 字符串无关核心逻辑；在实体数量大时放大属性管线耗时，并使每帧属性刷新依赖注册表路径状态。

**修复建议**：移除每实体 `EnsureLoaded()`；在系统初始化/加载阶段一次性确保注册表加载，属性路径仅查询已加载的原子状态或预解析指针/记录索引；将路径字符串比较移出热路径。

### B3（Blocker）遍历/执行期间持有 EnTT 组件引用或裸指针跨结构变更

**观测与证据**：

- `src/game/systems/skill/SkillSystem.cpp:1901-2031` `UpdateStates` 在 `view.each` 中持 `SkillExecution& exec`，同步回调 `OnSkillCast`（`:1943-1947`）/数据驱动执行（`:1956-1966`）可调用 `TriggerCast` 创建新的 `SkillExecution`（`:1741-1743`），导致组件池重排/视图失效，而 `:2017-2031` 继续访问原 `exec.state/timer`。
- `src/game/systems/skill/PassiveMechanismSystem.cpp:458,122-132,229-241,353,361-374` 持 `MechanismInstance& inst` 跨 `ApplyStatus`/`TriggerCast`，`ApplyAuraPulse` 持 `Position* owner_pos` 跨回调。
- `src/game/systems/combat/CombatSystem.cpp:460,499-505,560-601` `EvaluateLethalProtection` 持 `HealthComponent& hp` 跨破坏剑实体（`:499-505` 后仍读）、`get_or_emplace<BarrierComponent>` 与 `TriggerRule& rule`（`:535`）跨操作。

**影响**：违反 `code_standard.md` §5.3 与 `review.md` 硬否决 8；当技能触发、召唤/销毁或状态施加导致 EnTT 组件池扩容/移动/实体销毁时，存在读取悬垂引用或未定义行为风险。

**修复建议**：统一先复制小 POD/ID 快照，结束视图遍历或完成结构变更后再读取组件；在回调后按实体重新 `get`/有效性检查；禁止在遍历中持引用/指针跨 `TriggerCast`、组件 `emplace/get_or_emplace`、实体 `destroy/create`；Phase A 只收集事件与 POD 变更，Phase B 再改结构。

### B4（Blocker）验收测试存在条件必真/空断言

**观测与证据**：`tests/integration/SkillFrameworkV2EndToEndTests.cpp:576` 在敌人 HP 仍为 5000、未推进任何伤害时断言 `current <= 5000`；`:761,1128,1216` 对从未挂载 `SkillExecution` 的敌人断言 `CHECK_FALSE(registry.all_of<SkillExecution>(enemy))`，无法证明技能执行或未执行；`:759` 附近 2002 地面场与点燃未做伤害/异常断言。

**影响**：违反 `review.md` 硬否决 1，测试通过不能证明对应需求成立，掩盖了正式技能行为与深度/生命周期缺陷。

**修复建议**：改为断言明确的前后值、事件计数、伤害数值/状态层数/实体数量/定时到期结果；禁止用恒真上界或对未构造状态的反向存在性检查代替行为验证；为每个 E2E 场景增加失败可控的严格正负断言。

### H1（High）帧内系统顺序与计划/设计相反

**观测与证据**：`src/game/application/states/GameplayState.cpp:360-364,722-724` 实际顺序为 `MovementStance → UpdateBuffs → CapabilityAssembler::ProcessDirtyEntities → UpdateDynamicWatches → StatsSystem::update → ... → EffectSystem::update（内含 SkillStatusService::Tick）/PassiveMechanismSystem::Update`；`EffectSystem.cpp:99-102` 自身注释要求状态 Tick 在属性同步前。

**影响**：状态到期、光环脉冲、被动机制置脏晚一帧，属性面板/伤害判定可能使用旧值，违反计划 §2.3 与设计 §4.5。

**修复建议**：按计划伪代码调整：先 `EffectSystem`（状态 Tick/宽限与清理）、`PassiveMechanismSystem`/`MovementStance` 产生状态变化，再 `CapabilityAssembler`、`UpdateDynamicWatches`、`StatsSystem`；补同一帧到期 Root 清理与属性刷新的顺序回归测试。

### H2（High）触发深度门禁不统一且允许第三层嵌套

**观测与证据**：`SkillSystem.cpp:84,1718-1720` `if (depth > kMaxTriggerDepth)` 允许 `depth==2` 进入硬编码 `castFunc`；`ProcEngine.cpp:294,424` 将事件深度推进到 2；`AreaFieldDeliverySystem.cpp:36,474-481` Skyfall 上限为 3；`ProjectileSystem.cpp:1169-1171` Deferred 仅拒绝 `trigger_depth>2`；`DataDrivenSkillExecutor` 使用 `>=2` 阻断；`leave_field` 未做深度检查且未传 `trigger_depth+1`。

**影响**：违反设计 §4.1.4“入口强校验 `trigger_depth>=2` 立即阻断”和 §7.3；形成三层嵌套并造成不同投递行为分叉，可能绕过预算与性能上界。

**修复建议**：所有入口统一为 `depth >= 2` 立即阻断，所有钩子与派生施法一律传入 `parent_depth + 1`；删除 Skyfall/Deferred 的自定义例外；修复 M16 测试，断言 depth=2 不生成 AreaField，并补 1005→2001→2002 真实档案深度链测试。

### H3（High）`UpdateDynamicWatches` 未实现状态栈/光环监视

**观测与证据**：`src/game/contracts/impl/StatsSystem.cpp:558-640` 仍保留“P3 接入点”注释（`:631-632`），未实现 `DynamicStatWatchComponent.cpp` 中定义的 `kWatchActiveStatusStacks`/`kWatchActiveAuraCount`（`DynamicStatWatchComponent.hpp:36-37,54`）；`CapabilityAssembler.cpp:662` 已写入相应 mask。当前仅靠 `SkillStatusService` 各入口 `MarkStatsDirty` 兜底。

**影响**：状态直接变化/外部组件修改/机制路径若未走服务入口，依赖状态栈或光环计数的动态属性不会刷新；计划 P0-4 该项未完成。

**修复建议**：在 `StatsSystem::UpdateDynamicWatches` 中补全对活跃状态栈计数与光环计数的监视（与 UMR 动态快照/监听位一致），并在 `SkillStatusService` 与 `PassiveMechanismSystem` 的全部状态增删/叠层/过期路径保证置脏或由监视自动触发。

### H4（High）HP/MP/护盾动态监视按 1% 整数档位而非阈值跨越

**观测与证据**：`StatsSystem.cpp:592-619` 对 hp/mana/barrier 使用 `floor()` 计算 1% 整数档位，未读取 `condition_threshold`；例如 HP 从 50.9% 降到 50.1% 不刷新，跨越设计阈值时可能漏触发。

**影响**：依赖 `HpBelow`/`MpBelow` 等条件的 UMR/动态属性不能按设计阈值刷新，计划 P0-4 与设计 §2.1/§7.3 未满足。

**修复建议**：记录阈值跨越状态或按 `condition_threshold` 精确比较，只有跨越边界或监听位匹配时才置脏；不要用固定 1% 整数档位近似阈值监视；补充边界测试（50.9→50.1、恰好等于阈值等）。

### H5（High）同 ID 多实例状态到期生成重复过期事件

**观测与证据**：`SkillStatusService.cpp:500-530,548-573` Phase A 对每个被移除实例调用 `enqueue_event`；同实体同 `status_skill_id` 多个 `IndependentBySource` 实例同时到期时重复入队，Phase B 因已无活跃实例多次触发 `AtomicCleanupStatus`/`on_expire` 派生施法。

**影响**：违反设计 §4.4 原子清理一次语义，可能重复触发子技能/回调与 VFX。

**修复建议**：Phase A 按 `(entity, status_skill_id)` 去重收集过期候选，Phase B 仅对最终无活跃实例的状态 ID 执行一次清理与回调；补充多施法者同 ID 同时到期的回归测试。

### H6（High）致死规则未先检查持久化冷却

**观测与证据**：`CombatSystem.cpp:539,553-563` `InterceptLethal` 扫描只检查 `rule.current_cooldown > 0`，未先查询 `PersistentCooldownService::GetRemaining`；当瞬态冷却为 0 而持久化长冷却仍存在时仍会触发免死，随后仅用 `max` 写回保全冷却。

**影响**：读档或组件不同步时长 CD 规则可被错误触发，破坏设计长冷却语义。

**修复建议**：扫描时同时校验瞬态与 `PersistentCooldownService` 剩余时间，任一 >0 视为冷却中；触发提交时统一走 `CommitRuleCooldown`/共享 helper，避免双写逻辑分叉。

### H7（High）`skill_id==0` 的 CastSkill+冷却返还绕过预算

**观测与证据**：`ProcEngine.cpp:103-108,118-125,453-459` `ActionNeedsBudget` 仅在 `CastSkill && skill_id != 0` 时返回 true，但 `ValidateAction` 允许 `skill_id==0` 且 `cooldown_refund` 动作通过，导致该类动作绕过 `ProcBudgetManager` 直接提交 ICD/返还。

**影响**：违反设计 §4.3 预算控制；构造规则可用零技能 ID 返还绕过预算上限，造成冷却/资源异常。

**修复建议**：统一预算需求判定：凡会写入冷却、提交动作或返还资源的 CastSkill 动作均需预算放行（无论 `skill_id` 是否为 0）；或加载/规范化阶段直接拒绝 `skill_id==0 && cooldown_refund` 组合；补预算满时阻断测试。

### H8（High）ECS 词缀 `status_skill_ids` 缺少生产端持久化桥接

**观测与证据**：`src/game/foundation/components/ItemStats.hpp:197` 定义 `Affix.status_skill_ids`，但生产端没有写入 `ItemSideTableData.status_skill_ids` 的路径（仅测试、`ItemPersistenceCodec.cpp:846` 解码与 `SaveManager.cpp` 读档投影侧存在）；`ItemFactory.cpp:361,473,612` 生成装备时未桥接；`src/game/systems/item/ItemStorageTypes.hpp:167-172` 注释确认 ECS 轨到存储轨无生产桥接，标注为 T-P3-3 TODO。

**影响**：单轨物品存储下，随机/生成装备携带的词缀状态能力 ID 可能在存档/读档后丢失，装备不再授予对应状态能力。

**修复建议**：在装备生成/词缀附着/物品写入单轨存储的入口统一桥接 `ItemSideTableData.status_skill_ids`，读档与生成共用同一校验/范围过滤（3000..3999）；补“生成→装备→保存→重载→能力装配”的完整集成测试。

### H9（High）干净检出执行 `build.bat check` 必失败

**观测与证据**：`build.bat:322` 调用 `python scripts\gen_modifier_runtime.py --check`；`.gitignore:73-77` 忽略 `assets/generated/modifier_runtime_v3.bin` 与 `.debug.json`；`scripts/gen_modifier_runtime.py:675-683` 在产物缺失时返回 1；`CMakeLists.txt:238-243` 仅在编译阶段生成；同时 `YogAssetIntegrityGateTest.py:676-728` 要求 `check=0`，而 `SkillSpecBatch3/4GateTest.py:280-289,331-339` 允许缺产物跳过，语义矛盾。

**影响**：违反计划 DoD“干净工作区可复验”，新克隆或清理构建产物后 CI/本地第一步校验失败；当前通过依赖工作区已有未跟踪生成物。

**修复建议**：明确生成物策略：`check` 前要求先生成（在 `build.bat check` 流程内自动生成或区分 `--check` 与 `--generate-if-missing`），或提交/构建预生成产物；统一 GateTest 断言语义并加入“删除生成物后干净检出执行 `build.bat check`”的 CI 测试。

### H10（High）YOG importer 无法处理真实 MessagePack `.bin`

**观测与证据**：`scripts/import_yog_skill_template.py:22,93-104,204-218` 对所有 `graphs/*.bin` 一律 `ET.fromstring` 按 XML 解析；YOG 指南 `docs/designs/2026-12-16-yog-skill-parsing-and-template-guide.md:42-55` 明确 `example_14_6M.bin` 为 MessagePack（含 `decode('utf-8', errors='surrogatepass')` 3 行恢复方案）；当前 Python 测试夹具仅包含 XML。

**影响**：对指南指定的真实样本运行 importer 必抛 `YogImportError: malformed XML in graphs/example_14_6M.bin`，离线原型主路径不可用。

**修复建议**：按魔数区分 XML 与 MessagePack；对 MessagePack 使用指南恢复逻辑解码后再走技能图提取；把真实样本或其脱敏最小 MessagePack 夹具纳入测试；增加格式错误输入的明确报错测试。

### H11（High）DataDriven 技能的有效蓝耗/CD/充能及 UMR 交付算子完全未消费

**观测与证据**：`SkillSpecializationBaker.cpp` 对 DataDriven 技能烘焙强制 `is_baked=false`（仅生成 `BakedAuxProfile`）；`src/game/systems/skill/SkillSystem.cpp:2098-2101,2147-2154,2216-2221` 施法、槽位冷却、UI 查询均仅调用 `GetValidBakedSkillProfile`，从不读取 `GetValidBakedAuxProfile` 的 `effective_cooldown`、`effective_mana_cost`、`effective_charges`；UMR 交付算子 31/32/33/36/38 因此对实际蓝耗/CD/充能无效。

**影响**：直接违反设计 §4.1.3 与计划 P2-3；所有通过 UMR v3 修改 DataDriven 技能蓝耗、冷却、充能的配置与词缀效果实际不生效，测试未覆盖真实施法资源变化。

**修复建议**：定义统一的“有效技能档案”访问入口：专精走 `GetValidBakedSkillProfile`，DataDriven 走 `GetValidBakedAuxProfile`；在 `TryCast`、资源扣除、槽位冷却、充能结算、UI 查询与冷却显示全路径消费有效字段；补 1001..1010 受 UMR 31/32/33/36/38 影响后的实际蓝耗/CD/充能断言。

### H12（High）Skyfall/AreaField 丢弃 DataDriven 参数并硬编码倍率/时长

**观测与证据**：`src/game/systems/skill/AreaFieldDeliverySystem.cpp:446-468,482-507` 对 DataDriven 技能调用 `GetValidBakedSkillProfile` 必为空，导致 1005/1006 的 `damage_mult`、`more_damage`、`tags` 丢失并硬编码 1.5 倍率；新增 `ailment_type`/`stacks`/`duration`/`magnitude` 未被施加；`leave_field` 直接创建 `AreaField`，硬编码 5s/0.3s/0.5x/`impact_radius`，绕过 2002 的 DataDriven 档案且不传 `trigger_depth+1`。

**影响**：违反设计 §4.1.3/§4.1.4；1005 落地与 2002 燃烧地表的真实参数、异常效果、深度与生命周期均不可信，正式技能闭环未达成。

**修复建议**：统一从 `GetValidBakedAuxProfile` 读取倍率、标签与持续/伤害参数；在落地/场伤路径施加配置的异常类型、层数、持续时间与强度；`leave_field` 改用 `TriggerCast(子技能, trigger_depth+1)` 或完整消费 2002 的 DataDriven 烘焙值，删除硬编码常量。

### H13（High）ChainBranch 载体实体泄漏

**观测与证据**：`src/game/systems/skill/ChainBranchDeliverySystem.cpp:114,243-250` 移除 `ChainBranchComponent` 后不销毁载体实体；DataDriven 每次施放通过 `create` 创建的 `Position+SkillComponent` 载体永久残留；同时 :243-250 使用 `static thread_local std::vector` 收集/处理分支（分配与不可重入问题并入 B1）。

**影响**：长局战斗中实体数量随链式施放线性增长，造成 ECS 内存/遍历性能恶化与潜在状态错误。

**修复建议**：区分独立技能载体与实体本体：对仅作为 Chain 载体的实体在链结束/组件移除时标记并延迟销毁；复用固定容量栈缓冲处理分支；补“反复施放后实体数稳定/载体被回收”的 E2E 断言。

### H14（High）Orbit 哨兵数量语义重复且 duration 永不生效

**观测与证据**：`src/game/systems/skill/DataDrivenSkillExecutor.cpp:497-521` 创建 `count` 个哨兵实体且给每个实体设置 `orb.count=count`，而 `OrbitingSentinelDeliverySystem.cpp:20-37` 按每实体独立环绕、不消费 `count` 字段；`delivery.duration`（1008 为 5s）未写入任何组件，哨兵永不消失；`:484-495` 刷新时每次分配 `std::vector stale_sentinels`（分配并入 B1）。

**影响**：1008 哨兵实体数量变成 `count²`，且永久存在；违反设计 §4.1 的 duration 参数消费与资源生命周期要求，也是 B1 热路径分配来源。

**修复建议**：统一单实体/多实体模型，只保留一处 `count` 表达；为哨兵写入剩余寿命并在到期/刷新替换时销毁；用固定容量数组收集过期哨兵；补 1008 数量与 5 秒自动消失测试。

### H15（High）正式技能 1001..1010 / 2001..2003 的 E2E 行为覆盖不足

**观测与证据**：`tests/integration/SkillFrameworkV2EndToEndTests.cpp:539-694,946-954` 中多数正式技能只验证组件挂接/参数回显/VFX 事件，缺少伤害、异常、成长与生命周期断言：1006 四波、1007 Chill、1008 Shock、1009 Beam tick/超时、1010/2001/2002/2003 伤害或异常无断言；2001→2002 `on_expire` 与 3004→2003 无正向输出断言；3004 直接设 HP=0 调 `EvaluateLethalProtection` 绕过真实 `DamagePipeline`/`ApplyDamage`，且没有 2003 结算断言。

**影响**：H11/H12/H14 等严重行为缺陷仍能通过 E2E，无法证明计划 DoD 的“正式 10+3+6 全部闭环”。

**修复建议**：建立按技能的行为矩阵：真实施法→资源/冷却→投射物/区域/连锁实体→命中伤害与异常层数/时长→派生施法→结束清理；3004 走真实致死伤害入口并断言 2003 执行结果；为每个正式技能至少绑定一个可失败的数值/状态断言。

### H16（High）Benchmark 夹具非满配、失败静默且每帧双推机制

**观测与证据**：`tests/performance/SkillFrameworkV2Benchmark.cpp:43-52,54-72,76-104,132-133,390-391` 加载返回值被丢弃、`ApplyStatus` 失败静默、`PreparePlayer` 无 `CHECK/REQUIRE` 且缺机制过早返回；仅配置约 6 个状态/3 条规则，非设计要求的满配 24–28 状态/22–28 规则；`RunFrameworkFrame` 每帧同时调用两参数与三参数 `PassiveMechanismSystem::Update`，而生产 `GameplayState.cpp:724` 仅两参数，基线相当于双倍推进 `dt`；测试只校验 samples 非空与 mean<0.15ms。

**影响**：性能验收未覆盖真实满载负载，且测量对象与生产帧不等价，存在漏报性能回归或失真风险。

**修复建议**：夹具构造失败直接 `FAIL`/`REQUIRE`；补齐满配状态/规则/装备/符文数量；每帧只调用生产路径对应的 `PassiveMechanismSystem::Update` 重载；断言状态/机制数量和实际生效计数；在 Release 与默认 CI 入口固化性能门禁（见 M21/L4）。

### H17（High）旧 1..12 回归与 3002 链式断言过浅

**观测与证据**：`tests/integration/SkillFrameworkV2EndToEndTests.cpp:1502-1514` 旧 1..12 仅断言 `GetSkill` 非空与 id 自回声，仅技能 1 尝试施放；`:825-826` 3002 断言 `after == nullptr || after->stacks == 0`，即使错误移除组件/状态也能通过；`:845-849` 8 帧循环无任何伤害/层数/冷却断言。

**影响**：旧技能零回归承诺与 3002 静电积蓄闭环并未被测试真正验证。

**修复建议**：旧 1..12 至少逐技能真实施放并验证核心伤害/资源/冷却/召唤结果；3002 改为严格断言满层消耗后对手状态被正确移除/层数归零以及 1004 链式触发结果；为每帧循环内断言伤害/异常变化。

### M1（Medium）光环计数只按唯一状态 ID 计 1，且 32 槽溢出静默丢弃

**观测与证据**：`EntityModifierState.hpp:87-123,193-225` `active_aura_count` 在 `merged` 分支不累加，只按唯一 status ID 计数，多施法者同 ID 光环仍为 1；32 状态槽溢出直接丢弃且无 `LOG_WARN`。

**影响**：依赖光环数量的动态属性可能低于实际；状态槽满时难以排查能力失效。

**修复建议**：明确设计口径（独立施法者/层数）并按实例或累加层数统计；槽满输出限频告警并在调试/测试中可观测丢弃计数。

### M2（Medium）`ModifierRuntimeRegistry` 路径字符串/loaded 状态存在数据竞争

**观测与证据**：`ModifierRuntimeRegistry.cpp:146-161,165-187,268` `EnsureLoaded`/`Reload` 无锁读写 `m_loadedPath`/`m_failedPath`；`LoadFromBytes` 在 `:268` 先设 `loaded=true`，Reload `:185` 才赋值路径；并发 reload/热加载时可能读到半写字符串或状态不一致，且 `m_loadedPath` 比较在热路径（B2）。

**影响**：并发调用 `EnsureLoaded`/`Reload` 时产生数据竞争与未定义行为；原有缺陷被每实体热路径调用放大。

**修复建议**：加载状态、路径与指针由单线程初始化或互斥保护；热路径仅读取原子发布指针；`loaded` 发布必须在路径、记录索引完全可见之后，使用 release/acquire 或一次性初始化。

### M3（Medium）UMR 过滤上下文硬编码并使部分过滤器失效

**观测与证据**：`EntityModifierState.hpp:132-138` `FillEvalContext` 硬编码 `profession_id=0; skill_id=0; skill_tags=None; weapon_class_mask=0xFFFFFFFF; equip_slot_mask=0xFFFFFFFF` 并清空星盘，`ModifierEvaluator.cpp:162-205` 的过滤器/条件判断会因此误判或必不命中。

**影响**：按职业、技能、技能标签、武器类型、装备槽或星盘节点过滤的修改器在运行时可能错误生效/失效，测试难以覆盖真实过滤组合。

**修复建议**：由调用方从实体组件填充真实上下文；热路径使用预解析的位掩码/索引而非字符串；补各过滤维度的正反命中测试。

### M4（Medium）双评估入口在 `effectivePoints==0` 时语义不一致

**观测与证据**：`ModifierEvaluator.cpp:543-594` `EvaluateRuntimeRecord` 在 `effectivePoints==0` 时若节点白名单不匹配会跳过整条记录；`:597-642` `EvaluateRuntimeRecordStats` 仍以 `statScale=1.0` 施加 `op.flags==0` 属性算子，两入口对同一记录结果不等价。

**影响**：Pass 1 路径与属性统计路径可能出现伤害与面板数值不一致，破坏单一计算真源。

**修复建议**：统一有效点数为 0、白名单过滤与 statScale/attributeScale 的判定顺序；共享同一过滤与跳过逻辑，并用双入口等价测试覆盖 0 点/白名单不匹配场景。

### M5（Medium）modifier 生成器 source/target 解析与参数校验缺口

**观测与证据**：`scripts/gen_modifier_runtime.py:334-380` source/target 解析不区分 opcode：50/51 应按 `StatType`，52–54 应按 `DynamicSourceKind`；schema2 未知 target 静默返回 0，flags/范围未充分校验。`gen_modifier_runtime.py:550` `reserved_filter` 可任意（应为 0），records 不拒绝重复 id 且加载器 `ModifierRuntimeRegistry.cpp:253-265` 后写覆盖，`:38-40` `header.crc32==0` 跳过校验为测试后门。

**影响**：非法/歧义 modifier 配置可生成损坏或语义错误的二进制，重复 ID 静默覆盖，测试后门削弱校验可信度。

**修复建议**：按 opcode 分派字段解析与范围校验；schema2 未知 target 显式报错；强校验 `reserved_filter=0`、唯一 ID、域/枚举值；移除生产加载器的 CRC 零跳过或改为显式测试编译开关；补负例门禁测试。

### M6（Medium）新增未登记状态 3008，与设计/计划 ID 表不一致

**观测与证据**：`assets/data/status_skills.json:148,155-169` 新增 `3008` 作为 3006 光环子状态；设计 §6.2 `:476-484,520` 仅列 3001..3006 与“10+3+6”，且 3007 已预留给寒冰屏障；`assets/data/modifier_v2/status_skill_modifiers.json:88` 的 `5003006` 过滤 3008；E2E/Benchmark 测试硬编码 3008。

**影响**：正式数据 ID 表与设计/验收计数不一致，后续 3007/3008 扩展与存档迁移存在冲突风险。

**修复建议**：先更新设计/计划明确 3008 语义，或将光环子状态改为设计允许的同 ID 叠加/机制表达（不占用 3007/3008）；同步修改过滤器、测试与计数验收，禁止未登记 ID 进入正式资产。

### M7（Medium）数据门禁与状态注册表加载契约校验缺口

**观测与证据**：

- `scripts/validate_json.py:453-495` 技能表缺少必填 `schema_version`/结构校验（`aux_skills.json:1-2` 实际缺 `schema_version`，`SkillRegistry.cpp:767-773` LoadAux 未校验而 `StatusSkillRegistry.cpp:746-752` 强制）；空状态表/缺基底包可过门禁。
- `validate_json.py:616-646` 未校验 `target_status_skill_id`、`required_status_skill_id`、`status_skill_id` 引用闭合（使用点 `status_skills.json:45,86,148`、`status_skill_modifiers.json:13,52,88`）。
- `validate_json.py:519-554` 与 `gen_modifier_runtime.py:181-221,501-643` 不拒绝重复 modifier record ID；`validate_json.py:598-671` 未按设计 §5.2 拒绝 `InterceptLethal` 显式 `OnTakeDamage`；`:168-199,312-347` 未校验 v3 opcode/StatType/flag 枚举、取值范围、catalog domain 一致性以及未入 catalog 文件的 modifier 覆盖；`:690` utf-8-sig 与生成器 `:176-178` utf-8 不一致。
- `StatusSkillRegistry.cpp:404-434,344-346,442,488-502` 加载宽松：未知 capability 源字符串回退并仅告警（`TriggerSourceKind.hpp:21` 已有 Capability=9）；未知 action 回退 CastSkill；`rule_id` 缺省 0/未校验重复；`required_min_stacks`/`status_stack_delta`/`ailment_type`/`stacks` 无范围校验；`InterceptLethal + OnTakeDamage` 被 `TriggerRuleComponent.hpp:96-100` 静默归一化而非拒绝。

**影响**：错误数据可能通过资产门禁并在运行时静默降级/错误解释，`InterceptLethal` 隔离与引用完整性无法保证。

**修复建议**：统一 schema_version/字段契约与加载器校验；补全跨表引用、重复 ID、opcode/枚举/范围/domain/catalog 覆盖和非法动作负例；加载器对未知源/动作/非法范围显式报错拒绝，而非回退默认值；为每类新增校验补 Python/C++ 负例测试。

### M8（Medium）YOG importer 未实现多版本表选择规则

**观测与证据**：`scripts/import_yog_skill_template.py:147-153` 对同名多版本 table 直接按发现顺序采用，未按指南“避坑点 1”选择最大版本或全量版本。

**影响**：真实 YOG 导出中同名不同版本表可能被低版本覆盖，生成参数与原版不一致。

**修复建议**：解析 table 文件名/元数据中的版本，按指南规则选择最大/全量版本，并输出选择日志；增加多版本夹具测试。

### M9（Medium）`SkillStatusService::Tick` Phase A 遍历中修改组件结构

**观测与证据**：`SkillStatusService.cpp:526` 在 `registry.view<SkillStatusComponent>()` 遍历中调用 `MarkCapabilityDirty`（`get_or_emplace` 可能改变组件结构），违反计划 §2.2 Phase A 只修改 POD/收集事件、Phase B 再变更组件结构。

**影响**：可能使视图/迭代失效或创建组件池；与 B3 同属 EnTT 遍历安全风险。

**修复建议**：Phase A 仅记录需要置脏的实体（固定数组），Phase B 遍历结束视图后统一调用 `MarkCapabilityDirty`。

### M10（Medium）`OnSkillCast` 构造事件丢失真实 tags/mana_cost/target

**观测与证据**：`SkillSystem.cpp:1943-1947` `OnSkillCast` 使用 `CreateSkillCast(cast_owner, cast_skill_id, Tag::None, 0.0f)`，丢弃真实 tags/mana_cost/target；`CombatEvents.hpp:273-283` 已提供对应参数。

**影响**：依赖技能标签、蓝耗数值或目标过滤的触发规则在施法事件上不会命中，设计标签/数值过滤语义不完整。

**修复建议**：从 `SkillExecution`/技能定义/施法上下文传递真实 tags、实际法力消耗与目标实体；补标签/蓝耗过滤的事件测试。

### M11（Medium）DataDriven CastImpact VFX 重复或缺失

**观测与证据**：`DataDrivenSkillExecutor.cpp:566-579` `SelfStatus`/`Restore` 在 `:567/:571` 提前 return，跳过 CastImpact VFX；其余 DataDriven kind 在 `SkillSystem.cpp:1924-1927` `UpdateStates` 已发通用 CastImpact，Execute 又发带 `vfx_id_hash` 的 CastImpact，造成重复与不一致。

**影响**：违反设计 §2.5 统一 `EmitSkillVfxEvent` 出口；不同技能 VFX 缺失/重复，且 hash 标识不稳定。

**修复建议**：统一由单一位置携带 `vfx_id_hash` 发射 CastImpact，SelfStatus/Restore 也走统一出口；测试断言每种 kind 仅发一次且包含正确 hash。

### M12（Medium）GroundField 伤害未消费成长/暴击字段

**观测与证据**：`DataDrivenSkillExecutor.cpp:444-477` GroundField payload 的 `value_mult` 仅用 `damage_mult * more_damage_mult`，完全未使用 `base_damage`、`flat_damage`、`per_level_damage_mult`、`per_level_flat_damage`、`effective_level`、`bonus_crit`。

**影响**：等级成长与暴击配置对地面场无效，正式 2002/1010 等伤害与设计参数不一致。

**修复建议**：复用 `BuildDamagePayload` 的成长与暴击计算，或向 `AreaField` 传递完整 payload context；补等级变化与暴击率 100% 的数值断言。

### M13（Medium）`delay`/`chain_falloff` 默认值 0 被误当显式配置

**观测与证据**：`DataDrivenSkillExecutor.cpp:408,427-433` 使用 `delay >= 0` 使未配置 delay（默认 0）立即落地而非默认 0.4s；`chain_falloff >= 0` 使默认 0 覆盖 `ChainBranchComponent` 默认 0.1。

**影响**：未显式配置字段的技能行为与设计默认契约不一致，链式衰减/延迟落地可能失效。

**修复建议**：采用正数判断（`> 0`）回退安全默认值，或在加载期强制必填并校验范围；补缺省字段正式技能与显式 0 的区分测试。

### M14（Medium）`on_hit_skill_id` 在非弹射投递中被静默丢弃

**观测与证据**：`DataDrivenSkillExecutor.cpp:240-258` 与 `DeliveryArchetypes.hpp:41-66` 显示 Nova 仅填 `on_arrive/on_expire`，`DirectStrikeComponent` 无 `on_hit_skill_id`；Skyfall/Beam/Orbit/Chain/GroundField 也不消费 `delivery.on_hit_skill_id`（仅 `ProjectileSystem.cpp:794` 消费），配置的 on_hit 钩子被静默忽略。

**影响**：复合钩子配置对多数 `delivery_kind` 不生效，数据与运行时契约不一致。

**修复建议**：补齐各投递组件的 on_hit 字段与命中消费，或在加载/校验阶段按 `delivery_kind` 明确拒绝不支持的钩子并给出错误；补每种投递 on_hit 触发测试。

### M15（Medium）Boomerang 寿命与投射物到期销毁冲突

**观测与证据**：`DataDrivenSkillExecutor.cpp:353-363` 为 Boomerang 设置 `p.lifeTime = range / speed`；`ProjectileSystem.cpp:617-630` 在到期分支无条件 Destroy（仅命中上限分支 `:867` 豁免 Boomerang），导致 1003 在折返/悬停超寿命时被销毁；`pierceCount=99` 与 `max_pierce=kUnlimitedPiercing` 语义不一致。

**影响**：回旋镖无法完成回程或悬停，行为与数据驱动投递原型不符。

**修复建议**：Boomerang 不按射程设置 lifetime 或到期不销毁，由 `BoomerangDeliverySystem` 接管生命周期；统一穿透字段语义并补回程完成断言。

### M16（Medium）深度测试反向锁定绕过行为

**观测与证据**：`tests/integration/ChainAndBounceDeliveryTests.cpp:308-315` 设置 `skyfall.trigger_depth=2` 仍断言生成 `AreaField`，把深度绕过固化为通过条件；且使用 `skill_id=106` 非 DataDriven 档案，无法暴露 `leave_field` 忽略 2002 真实参数的问题。

**影响**：违反设计 §4.1.4/§7.3，并掩盖 H2/H12；后续修复 H2 时该测试会成为错误阻力。

**修复建议**：改为断言 `trigger_depth>=2` 拒绝派发；补 1005→2001→2002 真实 DataDriven 档案的参数/异常/深度链测试。

### M17（Medium）SaveManager Ring 投影与 Rune Ring 处理不一致

**观测与证据**：`SaveManager.cpp:228-243` `ProjectEquippedItemsToEcs` 循环 `i=1..12` 将 12 投影为 `EquipmentSlot::Ring`，但 `EquipmentSlot` 注释 Ring 不用于装备栏索引且 `kEquipmentCapacity=13`；`CapabilityAssembler.cpp:84-120` `SelectRuneEffects` 漏处理 Ring，而 `SaveManager.cpp:202-210` 又处理了 Ring，两条路径装备/符文来源不一致。

**影响**：第 12 槽装备或戒指/符文效果在存档投影和能力重建中可能错位或丢失。

**修复建议**：明确 13 槽枚举映射与戒指/符文读取规则，抽取共享投影 helper 供 `SaveManager` 与 `CapabilityAssembler` 共用；补含槽 12 装备、戒指/符文的存档往返能力断言。

### M18（Medium）空新字段跳过注册表校验但读档仍无条件重建能力

**观测与证据**：`SaveManager.cpp:64-100` `AreCapabilityRegistriesLoadedForSave` 在 `persistent_cooldowns` 与 `timed_skill_statuses` 均为空时直接放行（即使 `StatusSkillRegistry` 未加载），但 `restoreFromSnapshot:590` 仍调用 `CapabilityAssembler::Rebuild`；若装备侧表 `status_skill_ids` 存在引用，会在状态注册表未加载时静默无法授予能力。

**影响**：读档兼容放行与能力重建前提不一致，可能产生部分能力缺失且无提示。

**修复建议**：根据存档实际内容（装备/星盘/词缀/套装状态引用、冷却、限时状态）统一判定所需注册表；不满足时明确拒绝或给出可观测降级告警，避免静默空表重建。

### M19（Medium）`status_skills.json` 解析失败仅记录错误继续空表

**观测与证据**：`src/app/Game.cpp:258-274` aux 缺失/失败抛异常阻断启动，但 `status_skills.json` 文件存在且解析失败时仅 `LOG_ERROR` 后继续空注册表；后续限时状态读档被拒、装备状态能力静默失效。

**影响**：正式数据损坏时降低问题可见性，违反设计 §4.5 对注册表加载校验的意图。

**修复建议**：正式 `status_skills.json` 存在但解析失败应视为启动致命错误（与 aux 一致）；若允许可选文件，则在文档/读档校验路径明确其后果并检测依赖功能不可用。

### M20（Medium）测试污染全局 UMR 单例并存在顺序依赖

**观测与证据**：`tests/unit/DynamicStatWatchTests.cpp:303-310,344-349`、`tests/unit/SaveManagerCapabilityTests.cpp:726-731` 向 `ModifierRuntimeRegistry::Get()` 注入合成记录但不恢复正式 `modifier_runtime_v3.bin`；`tests/TestCommon.hpp:19-22,184-204` `TestSetupScope` 不重载/重置 UMR，执行顺序变化可能使后续测试读到污染或缺失运行时。

**影响**：测试结果依赖执行顺序，CI 随机顺序/单独运行用例可能失败，且掩盖真实加载路径问题。

**修复建议**：测试 setup/teardown 保存并恢复注册表单例状态，或提供测试隔离工厂；每个测试显式加载所需正式/合成运行时；增加随机顺序运行测试。

### M21（Medium）基准基线等效性与统计护栏不足

**观测与证据**：`SkillFrameworkV2Benchmark.cpp:308-354,414-423,464-475` 基线只核对 armor、`damage_multipliers[0]`、`resistances` 三组，未验证全部 `CombatStats` 等价；基线预计算 80 Flat 未包含 3005 动态项/3006 watch；`ratio <= 1.15` 仅以 200 批 mean 判断，无 p95/median/方差护栏；当前实测 1.074–1.110 距阈值余量仅 3.5–7%。

**影响**：基线不等价会低估/高估 UMR 开销；仅均值判定对抖动敏感，容易偶发失败或掩盖长尾回归。

**修复建议**：对比完整 `CombatStats` 字段并验证状态/watch 生效；同时记录 mean/p95/p99 与置信区间，设置多轮采样与合理阈值，纳入可复现环境。

### M22（Medium）随机持久化测试依赖全局 RNG、非确定

**观测与证据**：`tests/unit/ItemPersistenceStatusSkillIdsTests.cpp:248-280` 5000 次/300 次随机词缀/武器生成只断言 `seen > 0`，依赖全局 RNG 状态，未固定种子或覆盖所有 ID 组合。

**影响**：测试覆盖不可复现，可能偶发漏测或受前序用例影响。

**修复建议**：使用确定性种子或枚举固定样本矩阵，增加每个状态 ID 的往返覆盖与无效 ID 负例；避免全局 RNG 依赖。

### L1–L10（Low / 最佳实践建议）

- **L1** 清理测试死代码与忽略返回值：`SkillFrameworkV2EndToEndTests.cpp:361-365,486-487`、`SkillHotbarControllerTests.cpp:189-250`；所有 `Execute` 调用应检查结果。
- **L2** 避免贴边浮点断言：`PassiveMechanismTests.cpp:553-558` 使用明显跨越阈值的数据。
- **L3** `tests/TestCommon.hpp:194-203` 检查 `status_skills` 加载返回值，不要静默继续。
- **L4** 将 benchmark 纳入默认 CI 并在 CMake 强制 Release/声明标签，避免仅在手工步骤运行。
- **L5** 抽取共享 `kPersistentCooldownThreshold` 常量，避免 `ProcEngine.cpp:24` 与 `CapabilityAssembler.cpp:37` 漂移。
- **L6** `StatusSkillIdsJson.hpp:13-48` 解析时过滤非法/越界 ID。
- **L7** `EntityModifierRuntimeComponent` 满槽返回 false 时打印限频告警；`CapabilityAssembler.cpp:564-569` 检查 `Add` 返回值；移除 `ModifierRuntimeRegistry.cpp:38-40` 生产路径 CRC 零跳过或隔离到测试编译开关；明确 `AttributePipeline.cpp:765-831` `effective_*` 与派生属性契约。
- **L8** 修正 `ProcEngine.cpp:309-312` `active_event_mask` 短路条件为 `(active_event_mask & event_bit) == 0u` 再早退（仅当 mask 为 0 时才无事件）。
- **L9** 统一 Python 脚本 UTF-8/UTF-8-SIG 读取与异常捕获（`gen_modifier_runtime.py:749-751` 捕 OSError/struct.error），校验 `_validate_u32_array`/非转换 source/target 范围；补充门禁测试缺失的负例（`YogImportMockTest`、`YogAssetIntegrityGateTest`、`ModifierV3CompilerGateTest`）；importer 输出原 XML 时增加“仅离线参考、不入正式资产”提示；合并 validate/gen 重复校验逻辑。
- **L10** `SaveManager.cpp:90-95` 限时状态 `source_kind=None` 容错与冷却校验不对称；明确允许范围并统一校验。

## 9. 最佳实践建议

1. **性能契约先测后用**：为所有声明“固定容量/零堆”的结构增加编译期容量断言与运行时分配回归检查；将 benchmark 纳入 Release CI，报告 p50/p95/p99 与多轮统计。
2. **EnTT 变更协议化**：建立统一“收集事件/POD → 结束遍历 → 执行 TriggerCast/组件变更 → 重建视图”的阶段模板，并用调试构建断言捕获持引用跨结构修改。
3. **数据门禁单一实现**：C++ 加载器与 Python `validate_json.py`/`gen_modifier_runtime.py` 共享 schema 约束表与负例测试集，确保“门禁通过 ⇔ 加载器接受 ⇔ 运行时语义被消费”。
4. **正式技能行为矩阵**：以 `aux_skills.json`/`status_skills.json` 为输入自动生成 E2E 场景清单（资源→冷却→投递→伤害/异常→派生→清理），每个字段至少有消费断言，避免配置字段静默失效。
5. **构建可重复性**：验证脚本区分“生成前置”与“校验”，在干净检出上执行完整 DoD 流程；所有忽略生成物与 GateTest 跳过逻辑保持一致。
6. **存档双向契约**：为 ECS 组件、单轨物品存储、侧表、能力装配和持久化建立字段映射表与往返测试；对读档时注册表缺失/损坏使用显式结果和告警，而非静默空表。
7. **YOG 导入健壮性**：按真实样本格式（XML/MessagePack）双路径解析，固定多版本选择规则，输出仅作为离线参数参考并保留自研重映射记录。

## 10. 剩余风险与未验证项

- （已关闭）原“基于静态源码审查与评审前证据、未重新编译/运行测试”的限制：已由 §12、§12.1 与 §13 的完整 `build.bat`/`build.bat check`、RelWithDebInfo 与 Release 测试/benchmark、全量 Python 门禁复核关闭。
- 正式 1001..1010 与 2001..2003 的运行期数值平衡、VFX 资源映射和 3006/3008 最终 ID 方案最终仍需设计确认；当前行为与 ID 契约由自动化测试锁定，玩家体验数值平衡属于接受的设计验收项。
- （已关闭）`ModuleBoundaryCheckerTest` 的 18 项失败根因是夹具未同步 `scripts/check_module_boundaries.py` 的四根策略；已修复 `tests/python/ModuleBoundaryCheckerTest.py`，全量 204 项 Python 门禁通过（§13）。
- `opencode.json`、`.gitignore` 等既有改动的来源与最终提交范围仍需提交者确认；本次实施未创建 commit/worktree，按工作区边界保持未提交状态。
- 高并发/多线程加载运行、长时间战斗实体泄漏、极端词缀/状态槽满场景尚无自动化压测证据；作为剩余性能/稳定性风险保留。
- 2 个既有 GPU/VFX 集成测试（`ReleaseGateIntegrationTest.cpp:120`、`VFXTierMatrixIntegrationTest.cpp:122`）在本机/仓库基线环境下失败，涉及文件未被本次实现修改，已通过重复日志与源码路径确认与本变更无关；作为环境残项显式接受并在 CI 复测。

## 11. 下一步动作

1. （历史计划，已执行）修复 B1–B4 与 H1–H17、M1–M22 及可执行 L1–L10，见 §12、§12.1。
2. （历史计划，已完成）补全正式技能行为矩阵、benchmark 满配夹具、全量 Python 门禁与 DoD 验证，见 §13。
3. 提交者确认工作区改动边界并提交（未在本任务中创建 commit）；在 CI 环境复跑完整门禁与 2 个既有 GPU/VFX 环境测试。

## 12. 修复实施与验证记录（2026-12-17）

- 已按发现项修复 B1–B4、H1–H17、M1–M22 与 L1–L10：覆盖 UMR/属性管线热路径去堆分配、EnTT 结构修改安全、系统帧顺序与统一深度门禁、动态监视阈值与状态栈、致死保护持久化冷却、金币/冷却预算原子回滚、正式资产与状态加载契约、DataDriven/Skyfall/AreaField/Chain/Orbit/Boomerang 生命周期、存档读档投影、YOG importer 与 `build.bat check` 干净检出流程等；设计/计划已同步 3008 独立光环子状态与注册表失败契约。
- 验证结果：
  - `cmd /c build.bat`（RelWithDebInfo）：退出码 0。
  - `cmd /c build.bat release`：退出码 0。
  - `ctest --test-dir build -C RelWithDebInfo -R "^nmd\\.tests\\.unit$"`：通过（1/1）。
  - `ctest --test-dir build -C RelWithDebInfo -R "^nmd\\.tests\\.integration$"`：191/193 用例通过，仅余 2 个与本次变更无关的既有/环境相关 GPU 测试失败（`ReleaseGateIntegrationTest.cpp:120` framebuffer fence 未触发、`VFXTierMatrixIntegrationTest.cpp:122` 全量运行时热重载偶发失败，单独运行通过且进程退出异常）。
  - `ctest --test-dir build -C RelWithDebInfo -R "nmd\\.tests\\.ci\\.nonperf"`：1843/1845 通过（仅上述 2 个失败），123829/123831 断言通过。
  - Release E2E：`*SkillFrameworkV2*`（排除 Benchmark）13/13 用例、503 断言通过。
  - Release benchmark：单独运行通过；framework mean≈0.0022–0.0024ms (<0.15ms)，attr pipeline ratio≈1.139–1.145 (<=1.15)，接近阈值需关注环境噪声。
  - `python -m unittest discover -s tests/python -p "*GateTest.py"`：91 tests OK。
  - `python scripts/validate_json.py assets/data`、`python scripts/gen_modifier_runtime.py --check`、`git diff --check`：均通过。
- 遗留风险：上述 2 个 GPU/VFX 集成测试在仓库基线/本机环境中不稳定；benchmark 属性管线比例接近 1.15 硬阈值；完整复核仍需独立评审确认。

### 12.1 延迟改动与 E2E 修复补充验证（2026-12-17）

- 延迟完成的 benchmark 子代理改动已复核：新增 `SkillFrameworkV2Benchmark` CTest 与满配夹具；修复 `CapabilityAssembler.cpp` 主动辅助技能 ID 下界为 1000，使 `GetValidBakedAuxProfile` 覆盖 1004/2001/2003；优化 `ModifierRuntimeRegistry` 裸快照指针/稀疏哈希查找与 `AttributePipeline`/`ModifierEvaluator` 热路径（上下文存储缓存、状态位图、预取指针、`StatAccumBuffer` 位扫描），并移除临时诊断代码。
- 修复并发子代理遗留的 E2E/Chain 测试夹具与生产缺陷：`ProjectileSystem.cpp` 对 `trigger_depth>0` 且带 payload 的 DirectStrike 使用 `DamageOrigin::SecondaryProc`，修复 2001/2003 派生技能零伤害；E2E/Chain 测试补齐物理步进、目标点、执行体生命周期充分推进、1005 首击点燃预期、1010 场地 tick 时间、legacy 技能签名解锁与满充能初始化，以及 3004 冷却期残留执行清理。
- 验证结果：
  - `cmd /c build.bat`：退出码 0；`cmd /c build.bat check`：通过。
  - `ctest --test-dir build -C RelWithDebInfo -R "^nmd\\.tests\\.unit$"`：通过。
  - `ctest --test-dir build -C RelWithDebInfo -R "^nmd\\.tests\\.integration$"`：194 用例 192 通过（7691 断言 7689 通过），仅余上述 2 个既有 GPU/VFX 环境失败；`SkillFrameworkV2EndToEndTests` 相关集成用例（含 legacy 1..12）全部通过。
  - `ctest --test-dir build -C RelWithDebInfo -R "^nmd\\.tests\\.ci\\.nonperf$"`：1846 用例 1844 通过（124012 断言 124010 通过），仅余上述 2 个既有失败。
  - `ctest --test-dir build -C RelWithDebInfo -R "^SkillFrameworkV2Benchmark$"`：通过（1/1）；直接运行：framework mean=0.0034ms、p95=0.0092ms（<0.15ms 预算），attr ratio overall=1.120、round_median=1.127、95%CI=[1.116,1.139]（<=1.15）。
  - `python -m unittest discover -s tests/python -p "*GateTest.py"`：91 tests OK；`git diff --check`：通过。
- 遗留风险：2 个 GPU/VFX 集成测试失败与基线环境相关；benchmark 已留出阈值余量但仍依赖运行环境噪声。

## 13. 最终通过审查（2026-12-17）

- **审查目标**：技能框架 v2.0（UMR v3 + 非专精技能扩展 + YOG 基础接入）实施包对照设计、计划与 `docs/workflows/review.md` 的最终完成复核。
- **结论**：**提交**
- **审查轮次**：最终通过审查（首次审查见 §3–§11，修复与补充验证见 §12/§12.1）。
- **输入**：`docs/designs/2026-12-16-non-spec-skill-extension-and-yog-integration-design.md`、`docs/plans/2026-12-16-skill-framework-v2-umr-v3-and-yog-base-plan.md`、`docs/workflows/review.md`、`git status --short`、构建/测试日志（`build/_final_check.log`、`build/_final_build.log`、`build/_final_unit.log`、`build/_final_ci.log`、`build/_final_integration.log`、`build/_final_python.log`、`build/_final_release_build.log`、`build/_final_release_benchmark.log`）。
- **本轮变更内容与复查范围**：
  - 对照计划 §5 Definition of Done 五项逐条核验实现、测试与证据。
  - 修复 `tests/python/ModuleBoundaryCheckerTest.py` 的夹具根目录漂移，使 `scripts/check_module_boundaries.py` 四根策略与夹具一致，计划 4.2 全量 Python 门禁恢复通过。
  - 在 `tests/unit/PassiveMechanismTests.cpp` 增加 `capability_system_enabled=false` 下 `PassiveMechanismSystem::Update` 跳过更新的回归断言，与 `CapabilityAssemblerTests.cpp`、`DataDrivenExecutorTests.cpp` 的关闭路径测试共同覆盖三项回退（`SkillFrameworkConfig` 派生路由、能力装配、被动机制）。
  - 更新本报告结论/剩余风险与计划文档状态。
- **上一轮发现项状态**：B1–B4、H1–H17、M1–M22、L1–L10 全部已在 §12/§12.1 关闭并由本轮命令复核；无未关闭阻塞项。2 个既有 GPU/VFX 环境失败继续作为显式剩余风险记录，不归因于本实现代码改动。
- **验证结果（本轮实际执行）**：
  - `cmd /c build.bat check`：退出码 0。
  - `cmd /c build.bat`（RelWithDebInfo）：退出码 0。
  - `ctest --test-dir build -C RelWithDebInfo -R "^nmd\\.tests\\.unit$"`：通过（PassiveMechanism 过滤用例 3/3、164 断言通过；完整 unit 通过）。
  - `ctest --test-dir build -C RelWithDebInfo -L ci --output-on-failure`：`nmd.tests.ci.nonperf` 1846 用例 1844 通过（124025 断言 124023 通过），`SkillFrameworkV2Benchmark` 通过；全命令仅余上述 2 个既有 GPU/VFX 环境失败（`ReleaseGateIntegrationTest.cpp:120`、`VFXTierMatrixIntegrationTest.cpp:122`）。
  - `ctest --test-dir build -C RelWithDebInfo -R "^nmd\\.tests\\.integration$"`：194 用例 192 通过（7691 断言 7689 通过），仅余上述 2 个既有失败；`SkillFrameworkV2EndToEndTests`（含 legacy 1..12、`10+3+6+3008`、事件、存档/120s 冷却、`source_prebaked`）与 `ChainAndBounceDeliveryTests` 全部通过。
  - `cmd /c build.bat release`：退出码 0；`ctest --test-dir build -C Release -R "^SkillFrameworkV2Benchmark$" --output-on-failure`：通过（2/2 用例、4910 断言），framework mean=0.0041ms、p95=0.0090ms、95%CI=[0.0033,0.0050]ms（<0.15ms），attr overall_ratio=1.109、round_median_ratio=1.109、95%CI=[1.107,1.111]（<=1.15）。
  - `python -m unittest discover -s tests/python -p "*Test.py"`：`Ran 204 tests in 24.484s`、`OK`（含原 18 项 `ModuleBoundaryCheckerTest` 全部通过）。
- **DoD 对照结论**：
  1. 工具链与门禁：已通过。
  2. ABI/零堆/架构：`ModifierRuntimeHeader/Record/Filter/Op` 与 6 个组件 POD `static_assert` 均在源码并通过编译；`source_prebaked` E2E 与关闭开关三项回退测试通过。
  3. 既有功能与存档：`-L ci` 除 2 个既有 GPU/VFX 环境失败外全部通过；legacy 1..12、旧 Buff/Ailment、旧 v4 存档、10 次脱穿装备与 120s 长冷却是通过项。
  4. `10 + 3 + 6`（含 3008）：E2E 正式资产行为、5 主动槽、29 类/19 已发射事件与全部派生/状态测试通过。
  5. 性能与安全：Release benchmark 硬断言与预算/深度阻断测试通过。
- **剩余风险**：
  - 2 个既有 GPU/VFX 集成测试受本机/仓库基线环境影响失败，源码未触及，需在 CI 或图形环境复测确认。
  - 高并发/长时战斗压测、正式技能数值平衡与 VFX 资源映射最终体验由设计/CI 验收。
  - 工作区改动尚未提交；`opencode.json`、`.gitignore` 等既有改动归属提交者确认。
- **下一步动作**：提交者确认变更边界并提交；CI 复跑完整门禁与 2 个 GPU/VFX 环境测试。
