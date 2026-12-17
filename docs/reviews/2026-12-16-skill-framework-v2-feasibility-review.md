# 技能框架 v2.0（UMR v3 + YOG）可行性与计划评审

## 1. 审查目标

审查新增的“技能框架优化整合 v2.0”方案是否与 NoMoreDay 当前代码库一致、是否可按计划实施，重点覆盖：

- `docs/designs/2026-12-16-non-spec-skill-extension-and-yog-integration-design.md`（设计 v2.0，472 行）
- `docs/designs/2026-12-16-yog-skill-parsing-and-template-guide.md`（YOG 指南，291 行）
- `docs/plans/2026-12-16-skill-framework-v2-umr-v3-and-yog-base-plan.md`（计划 v1.0，283 行）

## 2. 结论

**修改**

架构方向可行，但当前设计/计划不能直接进入实现。阻断点集中在六类：阶段契约不成立、数据驱动烘焙模型不成立、能力数据模型缺失、持久化缺失、UMR v3 语义未定义、事件/触发器存在行为错误。完成本报告 B1–B6、H1–H5 以及可行的 M1–M10 修订后，才具备重新评审并进入 P0 的条件。

## 3. 审查轮次

首次审查。

## 4. 输入

- 设计：`docs/designs/2026-12-16-non-spec-skill-extension-and-yog-integration-design.md`
- YOG 指南：`docs/designs/2026-12-16-yog-skill-parsing-and-template-guide.md`
- 计划：`docs/plans/2026-12-16-skill-framework-v2-umr-v3-and-yog-base-plan.md`
- 审查标准：`docs/workflows/review.md`、`docs/workflows/design.md`、`docs/workflows/planning.md`、`AGENTS.md`
- 代码证据：`codebase-memory-mcp` 图谱（project `D-PRJ-NoMoreDay`，generation `2026-12-16T08:00:57Z`，full 模式）+ `rg`/`Read` 源码复核
- 评审方式：六路只读子代理并行评审（Phase 0–4 + 架构一致性），父级对关键结论做源码抽查；**本轮未编译、未运行测试、未修改设计/计划/源码**

## 5. 变更文件边界

`git status --short`：

```text
 M opencode.json
?? docs/designs/2026-12-16-non-spec-skill-extension-and-yog-integration-design.md
?? docs/designs/2026-12-16-yog-skill-parsing-and-template-guide.md
?? docs/plans/2026-12-16-skill-framework-v2-umr-v3-and-yog-base-plan.md
```

`opencode.json` 是插件配置改动（移除 ACP/ignore/tokenscope，保留 cc-safety-net），与本方案无关，不属于本次审查范围。审查对象为三份新增文档及其引用的源码事实。

## 6. 范围对齐

### 6.1 与现有架构一致的部分

以下判断与源码一致，方案不是另起炉灶：

- “专精技能 Track A + 数据驱动 Track B”符合现有 `SkillBehaviorRegistry`、`SkillSpecializationBaker`、`BakedSkillProfile`、`ProcEngine`、`AttributePipeline` 的演进方向。
- `SkillData` 位于 `src/game/foundation/data/SkillRegistry.hpp:12-33`，不在 `SkillDefs.hpp`，设计已纠正。
- `GetBakedSkillProfile` 确实只覆盖 5 个主动槽位：`src/game/systems/skill/SkillSystem.cpp:2785-2798`，`2000..2999` 当前恒为空。
- 29 个 `CombatEventType` 的数量正确：`src/game/contracts/CombatEvents.hpp:14-59`。
- UMR v2 结构确实为 64/24/48/12B：`src/game/systems/modifier/ModifierRuntimeTypes.hpp:25-26/56-61`；v2 的 50/51/52–54 等 OpCode 也确有空间（当前最大 42，`ModifierContext.hpp:11-63`）。
- 12 个投递原型枚举、`ChainBranchComponent` 零消费端、`SkyfallImpactComponent::leave_field_skill_id` 为 `uint8_t` 等判断均可在源码中复核。

### 6.2 与现有架构不一致或未对齐的部分

| 维度 | 设计/计划表述 | 源码事实 | 判定 |
| :--- | :--- | :--- | :--- |
| 能力来源 | `AffixDefinition::capabilityIds` | `src/game/foundation/components/ItemStats.hpp:294-309` 只有 `modifierRecordIds`（:305），序列化 :322-347 也无该字段 | 未对齐 |
| 套装来源 | `set_bonuses.json` | `SetBonus` 内嵌于 `ItemComponent.hpp:145-148`，`setBonuses` :175-176；无全局文件 | 未对齐 |
| 长冷却 | `PersistentCooldownComponent` | 全仓不存在；`SaveData.hpp:33-37` 只有 `TriggerCooldownSaveData{node_id, remaining}` | 未对齐 |
| 烘焙缓存 | `BakedAuxProfileCache = array<BakedSkillProfile,16>` | 类型不存在；`BakedSkillProfile`（`SkillDefs.hpp:671-704`）不含数据驱动投递字段 | 不可承载 |
| 派生技烘焙 | `CapabilityAssembler` 调用 `Bake` 预烘焙 | `SkillSpecializationBaker::Bake` 只接受 `SpecializedSkill*`，switch 仅 1..12，唯一成功出口 `is_baked=true`（`SkillSpecializationBaker.cpp:353`） | 入口缺失 |
| 事件接入 | 全量 29 事件 | 当前注册 8 种路由，其中 `OnSkillCast` 无发射点；实际“已发射且已路由”为 7 种，另有 11 种已发射未路由、11 种无发射点 | 范围夸大 |
| 技能加载 | 复用 `SkillRegistry` 加载 aux | `SkillRegistry::LoadFromJson` 在 `SkillRegistry.cpp:677-679` 清空 skills/trees/contracts，直接二次加载会清掉 1..12 | 会丢数据 |
| UMR 零堆 | “零堆分配”“单一执行路径” | `ModifierDelta` 仍为约 18 个 `unordered_map` + 6 个 `unordered_set`（`ModifierEvaluator.hpp:57-82`），按值返回（:91-119） | 不成立 |

### 6.3 文档计数与术语一致性

设计内部、设计与计划之间存在以下计数/命名冲突，必须在实施前统一：

- 设计 `:427`、`:470` 与计划 `:231`、`:282` 写“5 个能力闭环（`3001..3006`）”，但 `3001..3006` 是 **6 个 ID**。
- 设计 `:432` 把 `3004` 同时命名为“凤凰涅槃 / 寒冰屏障”，而设计 JSON 示例 `:357-359` 只有凤凰涅槃；寒冰屏障没有独立 ID、数据或测试。
- “10 + 5”“10 + 3 + 6”两套计数口径并存；计划 P4-3 与 DoD 的数字不一致。
- 设计 `:19/:31` 称“12 大投递原型”，`:184` 又称“10 种 `delivery_kind`”，首包实际覆盖 8 种形态；“12 个存量组件 / 10 个数据驱动 kind / 8 种首包形态”是三个不同概念，文档没有映射表。
- `wall_bounce_count`、`wall_bounce_remaining`、`wall_bounce` 三套命名混用；`enemy_chain_bounce_count` 与 `enemy_bounce_remaining` 的语义关系未说明。

## 7. 质量与风险评估

### 7.1 六路评审结论汇总

| 角度 | 范围 | 结论 | 关键阻断 |
| :--- | :--- | :--- | :--- |
| A | Phase 0：UMR v3 | 有条件可行 | v2 迁移面缺项、零堆不成立、Pass 2 语义未定义 |
| B | Phase 1：事件/触发/致死 | 有条件，不能独立 | 29 事件不可达、致死保护误触发、动作未实现、预算/深度缺口 |
| C | Phase 2：数据驱动执行/投递 | 按当前文本不可行 | `BakedAuxProfile` 不能承载数据驱动字段；缓存生产者与加载器缺失 |
| D | Phase 3：状态/机制/装配 | 有条件可行 | 装备/星盘/符文无状态载体；`set_bonuses` 与持久化缺失 |
| E | Phase 4：YOG/工具链/门禁 | 有条件可行 | 外部 YOG 源不可访问；性能门禁只告警；schema/ID 命名空间冲突 |
| F | 架构一致性与集成风险 | 方向可行，计划不可直接实施 | 阶段依赖倒置、计数不一致、数据模型缺口、容量策略缺失 |

### 7.2 代码标准对照

- `ModifierDelta` 使用 `unordered_map/unordered_set` 并按值返回（`ModifierEvaluator.hpp:57-82/91-119`），属于热路径堆分配，与 `conductor/code_standard.md` §2.1 及设计“零堆”承诺冲突；需定长化或缩小承诺范围。
- 计划在 `SkillStatusService::Tick` 中直接 `TriggerCast`（计划 `:81-102`），而 `Tick` 正在遍历状态/机制组件；实施时必须遵守 `code_standard.md` §5.3（先拷贝小 POD、后增删实体），否则有 EnTT 迭代器/组件指针失效风险。
- `SkillData::params` 为 `std::unordered_map<std::string,float>`（`SkillRegistry.hpp:25`）；字符串键只能停留在加载/烘焙阶段，不能进入运行时逐帧分支，否则违反 §7.2“字符串无关核心逻辑”。
- 本轮未发现设计层要求裸 `new/delete`、`dynamic_cast` 或裸 `std::thread`，但实现阶段仍需按 §5.2/§6.1/§8.1 检查；本报告不把尚未实现的代码问题升级为阻塞项。

### 7.3 严重度汇总

| 编号 | 严重度 | 发现 | 关键证据 |
| :--- | :---: | :--- | :--- |
| B1 | Blocker | “每阶段独立编译/回归”不成立 | 计划 `:12`、P0-3/P1-2/P2-3/P3-3；源码迁移面缺项 |
| B2 | Blocker | 数据驱动烘焙模型不成立 | `SkillDefs.hpp:624-704`、`SkillSpecializationBaker.cpp:21-27/69/353`、计划 P2-3/P3-3 |
| B3 | Blocker | 能力数据模型缺失 | `ItemStats.hpp:294-309`、`ItemComponent.hpp:145-148`、设计 `:253-254` |
| B4 | Blocker | 状态/长冷却持久化缺失 | `SaveData.hpp:33-37/:56-75`、设计 `:251`、计划 P1-3/P3-3 |
| B5 | Blocker | UMR v3 的 Pass 2/零堆/动态监视语义未定义 | `ModifierEvaluator.hpp:57-82/91-119`、`ModifierContext.hpp:127-157`、设计 `:146/:155-173` |
| B6 | Blocker | 事件/触发器存在行为错误与未实现动作 | `CombatEvents.hpp:14-59`、`SkillSystem.cpp:621/1025/1107-1114`、`TriggerRuleComponent.hpp:59`、`ProcEngine.cpp:28/85` |
| H1 | High | 计数、ID 命名空间与容量策略不一致 | 设计 `:19/:31/:184/:427/:432/:470`、计划 `:231/:282`、`runes.json`/`materials.json` |
| H2 | High | 性能与 YOG 验收不可执行 | `SkillSystemBenchmark.cpp:22-29`、`CMakeLists.txt:24-29`、外部 YOG 目录、`validate_json.py:120/162` |
| H3 | High | 加载器/缓存/注册表契约不完整 | `SkillRegistry.cpp:677-679`、`SkillSystem.cpp:2785-2805`、`skills.json` 仅 1..12 |
| H4 | High | 状态语义、时序与消费端不完整 | `AttributePipeline.cpp:841-843`、`StatsSystem.cpp:545-554`、`GameplayState.cpp:359/376`、`GameUiSnapshotBuilder.cpp:1044-1076` |
| H5 | High | 设计/计划状态与流程门禁不一致 | 设计 `:3` “正式定稿”、计划 `:3` “待评审”、无设计评审报告、P4-1 临时路径 |

## 8. 发现项

### B1（Blocker）阶段契约与“独立编译/回归”不成立

**观测**：计划 `:12` 明确声称“每个 Phase 可独立完成代码、单测、集成测试与回归，不依赖后续 Phase”。但源码与计划任务表显示多个阶段存在反向依赖。

**证据与原因**：

1. **Phase 0 迁移面不完整。** P0-3 只列 `Game.cpp`、`MapModifierAdapter.cpp`、`MonsterModifierAdapter.cpp`，但硬切 v3 至少还影响：
   - `CMakeLists.txt:229-243`：仍生成/引用 `modifier_runtime_v2.bin`；
   - `build.bat:321`：无条件调用 v2 生成器；
   - `src/game/systems/modifier/ModifierRuntimeRegistry.hpp:23`：默认路径仍是 v2；
   - `tests/TestCommon.hpp:26`、`tests/integration/ModifierRuntimeBootstrapIntegrationTest.cpp:12`：硬编码 v2；
   - `tests/python/SkillSpecBatch3GateTest.py:284`、`SkillSpecBatch4GateTest.py:335`：硬编码 v2 产物；
   - `tests/unit/ModifierRuntimeTypesTests.cpp`：48/12 尺寸断言需同步改为 64/16。
   因此“既有 UMR 单测全绿”不是独立验证，必须先完成上述迁移，而计划没有对应任务。
2. **Phase 1 依赖 Phase 3。** 计划 P1-2 `:138-144` 直接调用 `SkillStatusService::ConsumeStacks/ApplyStatus/ModifyStacks`，但 `SkillStatusService` 在 P3-1 `:217` 才创建；`InterceptLethal` 的持久化冷却组件也不存在。
3. **Phase 2 依赖 Phase 3。** `SelfStatus`/`Restore` 分支（计划 `:181-182`）依赖 `SkillStatusService`；`BakedAuxProfileCache` 的生产者按设计 `:194` 是 `CapabilityAssembler::Rebuild`，而它在 P3-3 `:221`；且 `BakedSkillProfile` 本身不能承载数据驱动字段。
4. **Phase 3 依赖 Phase 2。** P3-3 需要数据驱动 profile/baker 产出；`AffixDefinition::capabilityIds`、`set_bonuses.json` 在 P3 阶段也没有创建任务。
5. **Phase 4 不可复现。** P4-1 使用 `C:\Users\yuminao\AppData\Local\Temp\opencode\yog_extract` 作为源路径，未入库、无下载脚本、无缺失时的 CI 行为。

**影响**：计划最核心的安全声明失效。按当前任务表实施，CI 会在阶段中间长期红，回滚粒度失效，无法判断“哪一阶段已完成”。

**修复建议**：

- 二选一：① 把 `SkillStatusService` 最小桩和 `PersistentCooldownComponent` 前移到 Phase 1，把 `BakedAuxProfile` 最小类型前移到 Phase 2；② 把 Phase 1/2 中依赖 P3 的动作显式后移，并在计划中标注“不可独立验证”。
- P0 增加“v2 消费者/测试/CMake/build.bat/Python gate 全量迁移”任务，列出完整文件清单。
- 每个任务增加“依赖 / 状态 / 验收命令”列，删除无法证明的“独立编译”声明，直到 `build.bat check` + 对应 `ctest -L` 实际通过。

### B2（Blocker）数据驱动烘焙模型不成立

**观测**：设计 `:193-195` 把 `BakedAuxProfileCache` 定义为 `std::array<BakedSkillProfile, 16>`，并计划由 `CapabilityAssembler` 预烘焙 `2000..2999`。但现有 `BakedSkillProfile` 不能承载数据驱动技能参数。

**证据与原因**：

- `BakedDeliveryParams`（`SkillDefs.hpp:624-668`）与 `BakedSkillProfile`（`:671-704`）只有专精技能的伤害/速度/散射/爆炸等字段，没有 `delivery_kind`、`chain_*`、`wave_*`、`pierce`、`bounce`、`on_hit`/`on_arrive`、`apply_status_skill_id` 等数据驱动字段。
- `SkillSpecializationBaker::Bake` 的签名（`SkillSpecializationBaker.hpp:28-33`）只接受 `SpecializedSkill*`，实现（`SkillSpecializationBaker.cpp:21-354`）按技能 ID 1..12 硬编码推导；对任意 `SkillData` 都会在 `:353` 置 `is_baked=true`，可能返回“看似有效、实际未承载数据驱动参数”的档案。
- `BakedAuxProfileCache` 全仓不存在；`GetValidBakedSkillProfile` 是静态函数（`SkillSystem.cpp:2785-2805`），若把缓存做成成员会无法访问。
- `ChainBranchComponent` 全仓仅 `DeliveryArchetypes.hpp:118,128,129`，零消费端；`SkyfallImpactComponent::leave_field_skill_id` 为 `uint8_t`（`:144`），无法承载 `2000..2999`；`Projectile.hpp:13-144` 没有 `wall_bounce_count`、`enemy_chain_bounce_count`、`on_hit_skill_id`、`on_arrive_skill_id`。

**影响**：Phase 2 的 10 种投递、Phase 3 的预烘焙、Phase 4 的 `1001..1010`/`2001..2003` 全部可能返工；`is_baked=true` 的假阳性会让运行时静默走默认投递。

**修复建议**：

- 新增 `BakedAuxProfile`（或扩展 `BakedSkillProfile`），显式承载 `DataDrivenSkillProfile` 的定长 POD 字段；新增 `SkillSpecializationBaker::BakeDataDriven` 重载。
- 定义 UMR `SkillDelivery` 到 `delivery_kind/chain/wave/on_hit/on_arrive` 的映射表；无数据驱动 profile 时禁止置 `is_baked=true`。
- 明确 `BakedAuxProfileCache` 的所有权（建议 EnTT 实体组件），并在 Phase 2 提供最小 `RebakeAuxProfiles`，不要等到 P3-3 才有写入者。
- 补 `ChainBranch` 消费端、`leave_field_skill_id` 扩为 `uint32_t`、`Projectile` 反弹/钩子字段及对应测试。

### B3（Blocker）能力数据模型缺失

**观测**：`CapabilityAssembler` 的设计依赖装备词缀、套装、星盘、符文提供 `status_skill_id`/`capabilityId`，但源码没有这些字段。

**证据与原因**：

- `AffixDefinition` 只有 `modifierRecordIds`（`ItemStats.hpp:294-309`，字段在 :305），序列化 :322-347 也只处理它；设计 `:253` 与计划 `:112` 却读取 `AffixDefinition::capabilityIds`。
- `SetBonus` 是物品内联结构 `{requiredCount, vector<Affix>}`（`ItemComponent.hpp:145-148`），`setBonuses` 在 :175-176；设计 `:254` 要求 `set_bonuses.json` 阈值后收集 `status_skill_id`，但该文件与 loader 不存在。
- `StarNode`（`TalentData.hpp:88-106`）只有 modifiers/damage/conversions/effects；`RuneComponent`/`RunewordDefinition` 只承载 Affix；未发现 `status_skill_ids` 字段或“被动槽”符号。
- 装备状态 ID 未进入 `ItemFactory`/`ItemPersistenceCodec` 的序列化路径。

**影响**：`CapabilityAssembler` 无法从装备/套装/星盘/符文收集状态技能，`3001..3006` 的“能力闭环”只能靠硬编码或调试入口，不是框架能力；Phase 3/4 必然返工。

**修复建议**：

- 先定数据所有权：新增 `AffixDefinition::capabilityIds` 并同步 `to_json/from_json`、50 条传奇词缀/33 条 affix 数据与 validators；或明确用 `status_skill_ids` 的独立映射表。
- 套装二选一：① 新增全局 `set_bonuses.json` + loader，物品只存 set 名/hash；② 扩展内联 `SetBonus` 增加 `status_skill_ids`。不能同时保留两套所有权而不定义优先级。
- 为 `StarNode`/`Rune` 增加状态字段，并打通 `ItemFactory`、`ItemPersistenceCodec`、存档；补悬空 ID/循环引用的构建门禁与测试。

### B4（Blocker）状态与长冷却持久化缺失

**观测**：设计要求 120s 免死冷却“脱穿装备不重置”，限时状态/机制也需要存档，但现有存档只有节点冷却。

**证据与原因**：

- `SaveData.hpp:33-37` 只有 `TriggerCooldownSaveData{node_id, remaining}`；`CharacterSaveData` :56-75 没有 `SkillStatusComponent`、`TriggerRuleComponent`、`ActiveMechanismComponent` 的 DTO。
- `PersistentCooldownComponent` 全仓不存在；设计 `:251`/计划 `:110` 只写“持久化长冷却映射”。
- 状态技能若按 `IndependentBySource` 多实例，键需要 `status_skill_id + source_kind + source_id + caster`；当前没有定义存档键与读档回填顺序。

**影响**：B1 中的 120s 免死验收、脱穿/读档一致性、限时状态恢复都无法实现；可能出现“读档后免死立即可用”或状态永久残留。

**修复建议**：

- 定义 `PersistentCooldownComponent`（定长数组，key = `source_kind/source_id/rule_or_mechanism_id`）及存档 DTO；明确 Phase 1 先落组件、Phase 3 复用。
- 定义 `SkillStatusSaveData`/`MechanismSaveData` 的字段、版本与读档顺序（先加载定义，再回填实例，再 Rebuild）。
- 补旧档 100% 兼容测试、脱穿 10 次测试、存档 round-trip 测试；旧档缺失字段按默认值处理，不重置长冷却。

### B5（Blocker）UMR v3 的 Pass 2、零堆与动态监视语义未定义

**观测**：设计把“两阶段 AttributePipeline + 零堆分配 + 单一执行路径 + 动态监视”作为核心卖点，但关键语义没有落到可实现的结构。

**证据与原因**：

- `ModifierDelta` 仍是约 18 个 `unordered_map` + 6 个 `unordered_set`（`ModifierEvaluator.hpp:57-82`），并按值返回（`:91-119`）；热路径堆分配与 `code_standard.md` §2.1 及设计“零堆”冲突。
- `ModifierEvalContext`（`ModifierContext.hpp:127-157`）没有 status stacks、条件快照、Pass 1 快照字段；无法支撑 `ScaleByStatusStacks`/`ScaleByDynamicSource`。
- Pass 2 的 50/51 究竟是“只读 Pass 1 快照”还是“按 DAG 拓扑链式求值”未定义；设计 `:155-173` 与计划伪代码 `:61-68` 的表述不一致。多转换（Dex→Phys→Dex）的确定性无法保证。
- `ClampMax` 只有 flag，没有定义 clamp 上限值放在哪里；v3 record 只有 1 个 reserved u32，无法同时承载 source + clamp 值。
- `dynamic_watch_mask` 与 5Hz 节流没有存储位置、生产者、消费者；`StatsDirty` 是空 tag（`Stats.hpp:220`），`StatsSystem.cpp:545-554` 在循环后 clear；`GameplayState.cpp:359-361` 的 StatsSystem 早于 SkillSystem `:374`，存在 1 帧延迟。
- `GPUEntitySync.cpp:130/167-168` 可能提前移除 dirty，调用时序未核实。

**影响**：性能目标 `<0.15ms` 与“属性管线增幅 <15%”不可解释；不同实现者会得到不同的转换结果；动态属性可能延迟一帧或永久不刷新。

**修复建议**：

- 明确 Pass 2 语义（建议：Pass 1 只读快照，Pass 2 按 DAG 拓扑链式；或禁止链式并说明 DAG 检查只是防御），给出两跳/多转换的确定性规则。
- 要么把 `ModifierDelta` 重构为固定容量数组，要么把“零堆”限定为“新增组件零堆”，不覆盖 evaluator，并在设计/验收中写清楚。
- 为 `ClampMax` 定义上限值载体（新增字段或复用 value 的语义），为 `dynamic_watch_mask` 定义组件/位图/5Hz 生产端，并核对 GPUEntitySync 顺序。
- 补 Dex→Phys→Dex、Dex→Phys→Str 两跳、MissingHp/StatusStacks、1 帧延迟与关闭开关的测试。

### B6（Blocker）事件/触发器存在行为错误与未实现动作

**观测**：计划把 29 事件全量接入、8 种动作、致死保护、预算限流作为 P1 目标，但当前源码与伪代码存在误触发、静默丢弃和空实现。

**证据与原因**：

1. **事件矩阵不成立。** `CombatEvents.hpp:14-59` 共 29 个；当前注册 8 种路由（`SkillSystem.cpp:621/1025/1107-1114`），其中 `OnSkillCast` 注册但无发射点；实际“已发射且已路由”为 7 种（8 种注册 = 7 种已发射且已路由 + `OnSkillCast`），另有 11 种已发射未路由（如 `OnMoveDistance`/`MovementStanceSystem.cpp:66`、`OnUsePotion`/`InventorySystem.cpp:578`、`OnMinionDeath`/`SummonLifecycleSystem.cpp:20-21`），11 种无发射点（含 `OnSkillCast`、`OnLowHealth`、`OnApplyAilment`、`OnDash`、`OnSummon` 等）。因此“全量 29 事件”不可验收。
2. **致死保护可能被普通受击误触发。** 若 `InterceptLethal` 仍作为 `OnTakeDamage` 的动作，普通受击也会进入路由并写入 120s 冷却；必须只在致死判定路径触发，或使用独立事件/严格的伤害后判定。
3. **规则容量与去重不足。** `TriggerRuleComponent.hpp:59` 的 `kMaxRules=8`；`AddRule/RemoveRule` 只按 `rule_id` 去重（:63-88），无法承载 `source_kind/source_id`；设计要求 32 条规则 + `active_event_mask` + 来源键。
4. **动作未完整实现。** 设计 `:207` 列 8 种动作；计划 `:138-149` 中 `RemoveStatusSkill` 缺失，`RestoreResourceOrShield`/`RefundCooldown` 为空 case；`restore_hp_pct` 只在 JSON/伪代码（计划 `:156`、设计 `:370`），`TriggerRule` 字段清单没有它。
5. **预算与深度缺口。** `ProcEngine.cpp:28` 的 `pending_actions` 只有 4 槽，满则静默丢弃（`:85`）；`ProcEngine` 没有调用 `ProcBudgetManager`，只有 `SkillSystem.cpp:911` 使用；`trigger_depth` 守卫（`SkillSystem.cpp:79/1670`、`ProcEngine.cpp:16`）要求新增 on_hit/on_arrive 从 `DamagePayloadContext.trigger_depth`（`SkillDefs.hpp:768-780`）继承父深度，否则复合钩子绕过守卫。

**影响**：可能出现“普通受击浪费 120s 免死”“规则满 8 条后静默不触发”“pending 满后动作丢失”“复合钩子无限递归/超深度”等行为错误；P1 的验收无法成立。

**修复建议**：

- 先产出“29 事件 × 发射点 × 路由点 × 是否可验收”矩阵；P1 只承诺已发射事件，未发射事件单列并标注依赖。
- 致死保护改为独立判定路径（或独立事件），与普通 `OnTakeDamage` 路由互斥；ICD 在预算通过后写入，失败回滚。
- 规则扩到 32 条，增加 `active_event_mask` 与 `source_kind/source_id` 复合键；`pending_actions` 满时告警/拒绝而非静默丢弃。
- 补全 8 个动作的 switch 与单测；`restore_hp_pct` 加入 `TriggerRule` 字段/JSON schema；`trigger_depth` 从父 payload 继承并测试上限。
- 预算在 ICD 写入前调用，或写入后可回滚；补 `ProcBudgetManager` 拒绝路径测试。

### H1（High）计数、ID 命名空间与容量策略不一致

**观测**：文档中的“5/6/10/12”多套计数并存，且 `3001..3006` 与现有数据表数值重叠；容量上限没有溢出策略。

**证据与原因**：

- 设计 `:427`/`:470` 与计划 `:231`/`:282` 的“5 个闭环（`3001..3006`）”是 6 个 ID；`3004` 双名称（设计 `:432`，JSON `:357-359`）。
- 设计 `:19/:31` 的“12 大原型”、`:184` 的“10 种 `delivery_kind`”、首包 8 种形态没有映射表。
- `assets/data/runes.json` 已有 `3001..3006`，`materials.json` 已有 `3001/3002`；另有 `profession_talents.json` 1001..1010、`endgame_modifier_contracts.json` 1001..1005、`mastery_skill_trees.json` 1001..1010 等数值占用。设计 `:117` 要求“ID 分段唯一”，但没有定义“表域内唯一”还是“全局唯一”。
- 32 status / 32 rule / 16 mechanism / 16 BakedAux / 8 pending 都是静默满槽；50 条传奇词缀按字面可能超过 32 个 status/rule。

**影响**：验收资产数量无法确定；按全局唯一校验会与现有 `runes`/`materials` 冲突；满配场景会丢规则/丢状态且无告警，测试不可复现。

**修复建议**：

- 统一为“10 个主动原型 `1001..1010` + 3 个派生 `2001..2003` + 6 个状态 ID `3001..3006`（覆盖 5 个主题）”，或明确删去 `3006`；`3004` 给寒冰屏障独立 ID 或定义 `variant` 字段与互斥/存档规则。
- 增加“12 存量组件 ↔ 10 `delivery_kind` ↔ 首包 `1001..1010` 覆盖”三列表；明确首包 8 种形态，`SelfStatus`/`Restore` 不计入投递原型。
- ID 表增加“命名空间/表域”列；validator 按表域校验，不跨表误报；补 ID 集合测试。
- 为每个定长容器定义满槽策略（告警/淘汰/拒绝），并补满配测试；50 条传奇词缀需给出容量证明。

### H2（High）性能与 YOG 验收不可执行

**观测**：设计把 `<0.15ms`、`AttributePipeline <15%`、Tracy、YOG 半自动导入作为验收，但现有测试设施与数据源不足以支撑。

**证据与原因**：

- `tests/performance/SkillSystemBenchmark.cpp:22-29` 的阈值只 `LOG_WARN`，`:75` 只 `CHECK(!samples.empty())`；没有 1000 怪物夹具，Tracy 默认 OFF（`CMakeLists.txt:24-29`），ProcEngine/PassiveMechanism/SkillStatusService/AttributePipeline 没有 zone。
- 计划测试表 `:245` 只有 `<0.15ms`，DoD `:283` 也没有 `+15%` 断言；设计 `:455` 同时要求 Tracy 与 `+15%`，但计划没有采集步骤、基准机器、场景与基线。
- YOG 外部目录 `C:\Users\yuminao\AppData\Local\Temp\opencode\yog_extract` 的读取被拒绝（`Permission denied: external_directory`）；10 个模板名在仓库内无代码/JSON 命中，仅指南文本。指南规模为 82 tables、9 graphs、17,464 exp-action、8,624 exp-condition、1,059 formula-action、598 time-filter、680 effect-buf、289 common-action、3,926 triggers、1,518 commons，不能按“逐模板机械翻译”估算。
- `scripts/validate_json.py:120-121/159-163` 硬编码 `schema_version == 2`；`build.bat:321` 仍调用 v2 生成器；`CMakeLists.txt:229-243` 仍产 v2。新增 v3 资产会被现有门禁拒绝。

**影响**：性能目标不可测量、不可复现；YOG 导入在干净检出/CI 上无法执行；v3 资产无法通过现有校验。

**修复建议**：

- 新建可失败的 benchmark（`CHECK` 而非 `LOG_WARN`），固定机器/构建配置/帧数/场景，输出 baseline 与 ratio；`<0.15ms` 与 `<15%` 都进入 DoD。
- 拆 P4A（工具/门禁/契约）与 P4B（10+5 内容/性能）；YOG 导入用 `--source-root`/`NMD_YOG_EXTRACT` + fixture 入库，记录来源/许可/校验和。
- 新增 `scripts/validate_skill_assets.py`，按 schema 3 校验 v3；ID 按表域校验；`build.bat` 根据 `--format-version` 选择生成器，或明确 v3 切换点。
- 补 1000 怪物夹具、Tracy zone、基线归档；若暂时无法达到，降级为“观测指标”而非硬验收。

### H3（High）加载器、缓存与注册表契约不完整

**观测**：aux 技能加载、缓存访问、槽位容量和 JSON 字段没有形成端到端契约。

**证据与原因**：

- `SkillRegistry::LoadFromJson` 在 `SkillRegistry.cpp:677-679` 清空 `skills_/skill_trees_/skill_contracts_`；直接第二次加载 aux 会清掉 1..12。`skills.json` 顶层 ID 仅 1..12，没有 `aux_skills.json`。
- `BakedAuxProfileCache` 全仓不存在；`GetValidBakedSkillProfile` 为静态（`SkillSystem.cpp:2785-2805`），成员缓存无法访问；16 槽对首批 13 个唯一 ID 尚余 3，但设计 `:194` 还要求把 1000..1999 写入，会与 5 个主动槽重复并可能超限。
- `charge_count` 解析到 `max_charges`（`SkillRegistry.cpp:699`），aux schema 若继续用 `charge_count` 需明确兼容；`params` 只接受 number（:702-708），`icon_id/name_key/desc_key`、学习/获取入口缺失；`ActiveSkillsComponent::to_json`（`SkillDefs.hpp:722-726`）只存 slots/specialized/points。
- 正常学习/商店/掉落入口不存在，仅 `SkillSetDebugUnlock`（`UISkillHub.hpp:21-27`）与 `SkillAssign` 调试路径。

**影响**：aux 技能可能在加载时清空基础技能、缓存不可达/溢出、无法被玩家正常获得或存档，`1001..1010` 只能靠调试入口验收。

**修复建议**：

- 新增 `LoadAuxSkillsFromJson`（merge，不清空基础表）；定义 `skills.json` 与 `aux_skills.json` 的字段映射（`charge_count`/`max_charges`、icon/name/desc）。
- 把 `BakedAuxProfileCache` 定为实体组件；定义 16 槽的去重/溢出/淘汰策略，明确 1000..1999 是否写入；缓存 `to_json` 排除、读档重建。
- 定义正常获取/学习/装配入口；补加载、存档、超槽、重复 ID、缺失字段的负向测试。

### H4（High）状态语义、时序与消费端不完整

**观测**：状态技能/被动机制的设计依赖多个当前不存在或不完整的消费端与时序保证。

**证据与原因**：

- `SkillStatusComponent`、`SkillStatusService`、`PassiveMechanismSystem`、`CapabilityAssembler` 全仓不存在；`status_flags`（Root/Silence/Invulnerable/CannotCrit）没有消费端。
- Rebuild 时序矛盾：设计 `:249` 说“在 `AttributePipeline::Calculate` 尾段检查签名，变更则先 Rebuild 再完成 Pass 1/2”，计划 `:70-72` 又说 Pass 1 之前；当前 `AttributePipeline.cpp:841-843` 的 `RebakeSkillProfiles` 在尾段。若 Rebuild 产生 `TriggerCast`/创建销毁实体，不能在 `Calculate` 内直接做。
- `StatsSystem.cpp:545-554` 在循环后 `registry.clear<StatsDirty>()`；若 Rebuild 在 `Calculate` 中置脏，会被同帧清除。`GameplayState.cpp:359-361` 的 StatsSystem 早于 SkillSystem `:374`，存在 1 帧延迟；`GPUEntitySync` 可能提前移除 dirty（未核实）。
- `MovementStanceSystem::Update` 在 `GameplayState.cpp:359` 与 `:376` 调用两次，没有 stationaryTimer；`SpatialHashGrid::query`（`SpatialGrid.hpp:82-116`）只按半径回调，没有阵营过滤；Aura 4Hz + 0.40s 宽限在帧尖峰下会闪烁。
- UI 只读 `ActiveEffectsComponent`（`GameUiSnapshotBuilder.cpp:1044-1076`），没有 `SkillStatusComponent` 视图；32 槽/16 槽溢出与 `IndependentBySource` 复合键未定义；`SkillStatusService::Tick` 内直接 `TriggerCast` 会迭代失效。
- 状态/机制/长冷却没有存档 DTO（见 B4）。

**影响**：状态技能可能“加了但不生效”；Rebuild 同帧失效或延迟一帧；Aura 闪烁；Tick 内施法导致迭代器失效；UI 与实际状态不一致。

**修复建议**：

- 为 `status_flags` 增加消费者（EffectSystem/Input/伤害拦截），或明确 v1 只做 UI 标记、不参与战斗语义。
- Rebuild 统一到 Pass 1 之前；`Calculate` 内只置脏/排队，不直接 `TriggerCast` 或创建销毁实体；核对 StatsDirty/GPUEntitySync 顺序。
- 增加 stationaryTimer、阵营过滤、Aura 宽限；`Tick` 使用待处理队列；定义 32/16 槽溢出、`IndependentBySource` 键与 caster 失效清理。
- UI 以 `SkillStatusComponent` 为唯一来源，去重 `ActiveEffects` 视图；补状态生效/移除/存档/脱穿测试。

### H5（High）设计/计划状态与流程门禁不一致

**观测**：设计 `:3` 标注“正式定稿 v2.0”，计划 `:3` 标注“待评审 v1.0”；`docs/reviews` 中没有 2026-12-16 的设计评审报告。

**证据与原因**：

- `docs/workflows/design.md`/`planning.md` 要求设计评审通过后再进入计划评审；设计自称“正式定稿”但没有评审记录，计划又“待评审”，状态语义矛盾。
- 计划任务表没有“依赖/状态/验收命令”列，不满足 planning.md 对原子任务的要求。
- P4-1 使用临时目录，不可在 CI/其他机器复现；没有源快照、下载脚本、缺失行为与许可记录。
- 全局开关 `capability_system_enabled`、`source_prebaked` 断言、`AttributePipeline +15%` 只停留在文字，没有配置/测试落点。

**影响**：后续变更没有稳定基线；计划无法按原子任务跟踪；P4 验收不可复现；回退路径不可验证。

**修复建议**：

- 二选一：① 补 `docs/reviews/2026-12-16-...-design-review.md` 并链接；② 把设计状态改为“待评审”，计划保持“待评审”。
- 计划任务增加依赖、状态、验收命令列；删除或限定“每阶段独立编译”声明（见 B1）。
- P4-1 改为可复现的源快照/下载脚本 + 校验和 + 许可记录；定义缺失时的 CI 行为。
- 为全局开关、`source_prebaked`、`+15%` 增加配置、断言与回归测试。

### Medium / Low 发现项

| 编号 | 严重度 | 发现 | 证据 | 建议 |
| :--- | :---: | :--- | :--- | :--- |
| M1 | Medium | `ConsumeStacks` 不在设计 API；`DataRegistry` 与 `StatusSkillRegistry` 双注册表；反弹字段三套命名 | 计划 `:138`、设计 §4.3 API；设计 `:69/:117` vs 计划 `:217`；设计 `:31` vs 计划 P2-2 | 统一 API/命名；明确 `StatusSkillRegistry` 是 `DataRegistry` 专用视图或合并 |
| M2 | Medium | 8 种动作未全部实现/测试；`RemoveStatusSkill` 缺失，`RestoreResourceOrShield`/`RefundCooldown` 为空 case | 设计 `:207`、计划 `:138-149` | 补全 switch + 单测；未实现动作标为非目标 |
| M3 | Medium | `restore_hp_pct` 不在 TriggerRule 字段清单；`source_prebaked`/全局开关无测试 | 计划 `:156`、设计 `:370`；设计 `:455-456` | schema/字段/配置/断言/回归测试补齐 |
| M4 | Medium | 测试与 DoD 缺口：容量溢出、ID 集合、旧档、缓存去重、链深度、开关关闭、性能 ratio | 计划 §4 测试表、DoD `:280-283` | 增加对应负向/集成/性能测试 |
| M5 | Medium | `1001..1010` 无正常学习/商店/掉落入口；UI 只有调试解锁 | `UISkillHub.hpp:21-27`、`GameUiSnapshotBuilder.cpp:833-856` | 明确首包获取路径或标为调试/非目标 |
| M6 | Medium | `gen_modifier_runtime_v2.py` 仍名 v2；`build check` 写 bin；docs 无索引 | `build.bat:321`、`scripts/gen_modifier_runtime_v2.py:15` | 重命名/`--format-version`；纯只读 check；补索引 |
| M7 | Medium | `SetBonus` 内联 vs 全局文件所有权未定 | `ItemComponent.hpp:145-148` | 先定所有权，再写 P3-3/P4-2（见 B3） |
| M8 | Medium | `StatsDirty` 1 帧延迟；GPUEntitySync 可能提前移除 dirty（未核实） | `GameplayState.cpp:359-361/374`、`StatsSystem.cpp:545-554` | 补时序测试/文档；必要时调整更新顺序 |
| M9 | Low | 设计引用 `SkillSystem.cpp:621,1025,1107-1114` 的“8 种事件”易被读成 8 种都在 `1107-1114` | 设计 `:31` | 改为“6 个主注册 + OnSkillHit + OnTakeDamage”并加事件矩阵 |
| M10 | Low | 文档结论“编译器拒绝环”实为 Python 生成器/门禁 | 设计 `:460` | 改为“生成器/构建门禁拒绝并输出环路径” |

## 9. 最佳实践建议

1. **先修阶段契约，再谈实现。** 把 P0 迁移面、P1/P2 对 P3 的依赖、P4 源路径写进任务依赖图；每个任务给出 `build.bat check`/`ctest -L` 的验收命令。不能证明的“独立编译”先删除。
2. **数据模型先行。** 先落 `BakedAuxProfile`/`BakeDataDriven`、`AffixDefinition::capabilityIds`、`SetBonus`/`set_bonuses`、`PersistentCooldownComponent`，再写执行器/装配器；否则 P2/P3/P4 会反复返工。
3. **UMR 语义先定，再写 OpCode。** 明确 Pass 2 是快照还是拓扑链式、`ClampMax` 上限值放哪里、`dynamic_watch_mask` 存哪里/谁生产；零堆要么做定长 `ModifierDelta`，要么缩小承诺范围。
4. **事件与触发器先做安全路径。** 先隔离致死保护，再补 29 事件矩阵；预算/ICD 顺序、`pending_actions` 满槽、`trigger_depth` 继承都要有测试；8 个动作完整实现或用设计明确排除。
5. **计数/ID/容量一次收口。** 用一张表统一“10 主动 + 3 派生 + 6 状态（5 主题）”“12 组件/10 kind/8 形态”“32/32/16/16/8”，并给每个定长容器定义满槽策略；ID 按表域校验。
6. **验收必须可失败。** 性能 benchmark 用 `CHECK` + baseline/ratio，YOG 用可复现源快照 + schema 3 校验；不要用 `LOG_WARN` 或无夹具的 benchmark 作为通过证据。
7. **状态生命周期按时序设计。** Rebuild 放在 Pass 1 前；`Calculate` 内不创建/销毁实体、不直接 `TriggerCast`；Aura/移动/阵营过滤/UI 来源都要有明确消费者或非目标声明。
8. **流程状态要诚实。** 设计“正式定稿”必须有评审报告；计划任务必须有依赖/验收；临时路径不入库；评审报告只记录结论与修复建议，不代替设计/计划修订。

## 10. 剩余风险

- **本轮是静态评审**：未编译、未运行 CTest、未跑 benchmark，所有性能/行为结论来自源码与文档；实现后仍可能出现未覆盖的编译/链接/运行时问题。
- **YOG 源数据不可访问**：即使设计修订，外部模板的许可、来源、完整性和映射成本仍是高风险；需要数据快照与校验和。
- **性能基线未建立**：当前 `ModifierDelta` 的堆分配和 5Hz 动态监视可能使 `<0.15ms`/`<15%` 不可达；需要真实基准机器与场景。
- **50 条传奇词缀的容量**：32 status/32 rule 是否必然溢出未证明；若溢出，需要容量扩展或淘汰策略。
- **玩家获取路径未排期**：`1001..1010` 目前只有调试解锁；若首包要求可玩，需补学习/商店/掉落/UI。
- **与 v1 `ActiveEffects`/`ProcEngine` 的共存**：迁移期可能出现双写/双触发；需要明确唯一数据源与回退开关测试。
- **EnTT 1024 页内存**：新增组件从约 0.58KB 增至 2.8–3.1KB/实体，首分配约 2.4–3.2MB；需要池容量/内存预算测试。

## 11. 下一步动作

1. **不启动 P0 实现。** 先按 B1–B6、H1–H5 以及 M1–M10 修订设计与计划；重点是阶段契约、`BakedAuxProfile`、capability/set/persistence 数据模型、UMR Pass 2 语义、事件/触发器安全、计数/ID/容量、性能/YOG 验收。
2. **补设计评审基线。** 要么新增 `docs/reviews/2026-12-16-...-design-review.md` 并将设计状态改为“已评审”，要么把设计改为“待评审”；计划保持“待评审”，补任务依赖/状态/验收列。
3. **修订后重新评审。** 本轮结论为 `修改`；只有在修订稿上重新审查并得到 `提交` 后，才进入 P0。
4. **实现阶段的验证证据**（本轮未执行，建议后续执行）：
   - `build.bat check`（或项目等价命令）；
   - `ctest -L "Unit|Integration"`；
   - `tests/python` 下的 schema/门禁测试；
   - 新的性能 benchmark（含 baseline/ratio）与 YOG fixture 测试。
5. **报告维护。** 后续轮次在同一文件追加“本轮变更内容 / 复查范围 / 上一轮发现项状态”，不得删除本轮记录。
