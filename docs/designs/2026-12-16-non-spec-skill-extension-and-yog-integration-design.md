# NoMoreDay 技能框架 v2.1（双轨扩展、Buff 即状态技能、UMR v3 与 YOG 模板集成）设计规范

- **文档状态**：待复审（v2.1 — 已按 2026-12-16 可行性评审报告全量修订）
- **设计日期**：2026-12-16
- **系统代号**：`SKILL-FRAMEWORK-V2-UMR-V3-YOG`
- **前置基线、评审与依赖文档**：
  - [2026-12-16-skill-framework-v2-feasibility-review.md](file:///D:/PRJ/NoMoreDay/docs/reviews/2026-12-16-skill-framework-v2-feasibility-review.md)（首轮可行性评审报告，结论：`修改` → 本 v2.1 全量闭环修订）
  - [2026-12-16-skill-framework-v2-umr-v3-and-yog-base-plan.md](file:///D:/PRJ/NoMoreDay/docs/plans/2026-12-16-skill-framework-v2-umr-v3-and-yog-base-plan.md)（关联分阶段实施计划 v1.1）
  - [职业被动和技能设置.md](file:///D:/PRJ/NoMoreDay/%E8%AE%BE%E8%AE%A1%E6%96%87%E6%A1%A3/%E8%81%8C%E4%B8%9A%E8%A2%AB%E5%8A%A8%E5%92%8C%E6%8A%80%E8%83%BD%E8%AE%BE%E7%BD%AE.md)（Combat vNext / 剑修 12 技能与专精体系）
  - [统一修饰器运行时系统_UMR.md](file:///D:/PRJ/NoMoreDay/%E8%AE%BE%E8%AE%A1%E6%96%87%E6%A1%A3/%E7%BB%9F%E4%B8%80%E4%BF%AE%E9%A5%B0%E5%99%A8%E8%BF%90%E8%A1%8C%E6%97%B6%E7%B3%BB%E7%BB%9F_UMR.md)（UMR 单一执行路径与禁旁路约束）
  - [legendary_affixes.md](file:///D:/PRJ/NoMoreDay/%E8%AE%BE%E8%AE%A1%E6%96%87%E6%A1%A3/legendary_affixes.md)（50 个传奇独特词缀设计草案）
  - [2026-09-17-skill-system-final-closure-design.md](file:///D:/PRJ/NoMoreDay/docs/designs/2026-09-17-skill-system-final-closure-design.md)（`source_prebaked` 口径与 `GetValidBakedSkillProfile` 守卫）
  - [2026-12-16-yog-skill-parsing-and-template-guide.md](file:///D:/PRJ/NoMoreDay/docs/designs/2026-12-16-yog-skill-parsing-and-template-guide.md)（YOG 技能解析与模板复用指南）

---

## 1. 背景、源码现状盘点与核查纠偏

### 1.1 要解决的问题与核心洞察

`NoMoreDay` 目前已经建成高深度的“职业专精技能垂直切片”（剑修 12 个带 25~29 节点专精树的主动技能、`SpecState` 代码生成、UMR v2 交付算子、两阶段 `ProcEngine` 与 12 大投递原型组件），但仍存在三大结构性限制：

1. **非专精技能与数据驱动能力缺位**：缺少无专精树的通用/装备授予主动技能、派生投递子技能、传奇词缀触发技与套装/光环能力的数据驱动执行链。
2. **Buff / 被动 / 动态属性割裂**：此前各子系统分散使用 `ActiveEffectsComponent`（手写 `std::string` ID 与 `std::vector<StatModifier>`，且存在热路径刷新缺陷）、`GlobalModifierComponent`、`ModifierList` 与局部开关组件，缺乏“Buff 即状态技能”的统一能力模型；同时 UMR v2 不支持条件过滤、按状态层数缩放、属性动态转换与按资源百分比动态增伤。
3. **YOG 模板落地瓶颈**：初期需要从《依盖之书（YOG）》搬运标准投递原型与词缀机制作为技能基底，但绝不能将 YOG 基于 C# 字符串黑板（`robot.xxx`）、运行时 XML/公式求值和对称 `<start-action>` / `<end-action>` 手动撤销的工程坏味道引入 `NoMoreDay` 的 C++20 / EnTT POD 架构。

### 1.2 现有代码资产与 6 大源码核查纠偏

经逐文件源码实测核查，现有基础设施与必须修正的 6 处边界如下：

| 序号 | 源码核查结论（精确路径） | v2.1 必须落实的设计纠偏 |
| :---: | :--- | :--- |
| **1** | [`DeliveryArchetypes.hpp`](file:///D:/PRJ/NoMoreDay/src/game/foundation/components/DeliveryArchetypes.hpp#L16-L149) 定义了 12 大原型；`DirectStrike`/`StickyDetonation` 在 `ProjectileSystem.cpp`、`SkyfallImpact` 在 [`AreaFieldDeliverySystem.cpp:428`](file:///D:/PRJ/NoMoreDay/src/game/systems/skill/AreaFieldDeliverySystem.cpp#L428)、`PhantasmClone` 在 [`MobilityDeliverySystem.cpp:77`](file:///D:/PRJ/NoMoreDay/src/game/systems/skill/MobilityDeliverySystem.cpp#L77) 已有实现，但 **`ChainBranchComponent` 全仓零消费端**；且 [`SkyfallImpactComponent::leave_field_skill_id`](file:///D:/PRJ/NoMoreDay/src/game/foundation/components/DeliveryArchetypes.hpp#L144) 为 `uint8_t`（上限 255）。 | ① 新增 `ChainBranchDeliverySystem` 消费 `ChainBranchComponent`；② 将 `leave_field_skill_id` 升级为 `uint32_t` 并补充 `uint8_t trigger_depth`；③ 在 [`Projectile`](file:///D:/PRJ/NoMoreDay/src/game/foundation/components/Projectile.hpp#L13) 补齐 `wall_bounce_remaining`、`enemy_bounce_remaining`、`on_hit_skill_id`、`on_arrive_skill_id` 与 `trigger_depth`。 |
| **2** | [`CombatEvents.hpp:14-59`](file:///D:/PRJ/NoMoreDay/src/game/contracts/CombatEvents.hpp#L14-L59) 定义了 29 种 `CombatEventType`；[`SkillSystem.cpp`](file:///D:/PRJ/NoMoreDay/src/game/systems/skill/SkillSystem.cpp#L621-L1114) 当前注册了 **8 种路由**（`:1107-1114` 数组注册 `OnSkillCast`/`OnDealDamage`/`OnCrit`/`OnKill`/`OnDodge`/`OnBlock` 共 6 个 + `:621` `OnSkillHit` + `:1025` `OnTakeDamage`），其中 `OnSkillCast` 当前无发射点；全仓 29 种事件中 **7 种已发射且已路由、11 种已发射未路由、11 种当前无发射点**。 | ① 升级 [`TriggerRuleComponent`](file:///D:/PRJ/NoMoreDay/src/game/foundation/components/TriggerRuleComponent.hpp#L58) 为 `kMaxRules = 32` + `uint32_t active_event_mask`；② 在 `SkillSystem::InitHooks` 接入全量 29 事件路由，并在 P1 补齐 `OnSkillCast` 发射点，使 **19 种已发射事件** 可真实集成验收（其余 10 种路由就绪并由合成事件单测覆盖）；③ 阶段二接入 [`ProcBudgetManager`](file:///D:/PRJ/NoMoreDay/src/game/contracts/impl/ProcBudgetManager.cpp#L183) 且先预算后写 ICD。 |
| **3** | `SkillData` 定义在 [`SkillRegistry.hpp:12-33`](file:///D:/PRJ/NoMoreDay/src/game/foundation/data/SkillRegistry.hpp#L12-L33)；[`SkillRegistry::LoadFromJson`](file:///D:/PRJ/NoMoreDay/src/game/foundation/data/SkillRegistry.cpp#L677-L679) 会清空基础表；[`BakedSkillProfile`](file:///D:/PRJ/NoMoreDay/src/game/foundation/components/SkillDefs.hpp#L671-L704) 不含数据驱动字段；[`SkillSpecializationBaker::Bake`](file:///D:/PRJ/NoMoreDay/src/game/systems/skill/SkillSpecializationBaker.cpp#L21-L354) 仅针对 1..12 硬编码且总在 `:353` 置 `is_baked = true`。 | ① `SkillRegistry` 新增 merge 式 `LoadAuxSkillsFromJson`；② 新增独立 POD `BakedAuxProfile` + `BakedAuxProfileCache` 实体组件 + `SkillSpecializationBaker::BakeDataDriven` 重载，并禁止 `Bake` 对 `DataDriven` 置 `is_baked = true`；③ `SkillSystem::GetValidBakedAuxProfile` 查组件缓存并支持安全降级。 |
| **4** | [`DamageInterceptors.cpp:12-73`](file:///D:/PRJ/NoMoreDay/src/game/systems/combat/damage/DamageInterceptors.cpp#L12-L73) 仅负责伤前无敌与偏转；真正的濒死截断与致死保护逻辑位于 [`CombatSystem.cpp:547-605`](file:///D:/PRJ/NoMoreDay/src/game/systems/combat/CombatSystem.cpp#L547-L605)（已有技能 9 `lethal_triggered` 与技能 3 `immortality_ready`）。 | 将 `InterceptLethal` 挂载点收口于 `CombatSystem::EvaluateLethalProtection`；`InterceptLethal` 规则强制设 `listen_event = CombatEventType::Count` 哨值（绝不进入 `OnTakeDamage` 路由），防止普通受击误消耗 120s 免死冷却。 |
| **5** | [`AttributePipeline.cpp:594-604`](file:///D:/PRJ/NoMoreDay/src/game/foundation/stats/AttributePipeline.cpp#L594-L604) 消费 `ActiveEffectsComponent` 时**不乘以 `buff.stacks`**，且 [`Buff.hpp:230-240`](file:///D:/PRJ/NoMoreDay/src/game/foundation/components/Buff.hpp#L230-L240) 的 `UpdateModifierValue` 仅改写 `modifiers[0]`（多属性 Buff 会漏刷）；同时存量 [`ModifierDelta`](file:///D:/PRJ/NoMoreDay/src/game/systems/modifier/ModifierEvaluator.hpp#L57-L83) 仍含 `unordered_map/set`。 | ① 全面采用 `SkillStatusComponent` + UMR v3 `ScaleByStatusStacks` 驱动多属性状态缩放；② 新增热路径零堆 `EvaluateStatsInto(..., StatAccumBuffer&)` 供 `AttributePipeline` Pass 1 / Pass 2 调用；③ 将 `CapabilityAssembler::ProcessDirtyEntities` 移出 `Calculate`，与 `StatsSystem::UpdateDynamicWatches` 共同排在 `StatsSystem::update` 之前消除同帧抹脏与 1 帧延迟。 |
| **6** | [`AttributePipeline.cpp:485-525`](file:///D:/PRJ/NoMoreDay/src/game/foundation/stats/AttributePipeline.cpp#L485-L525) 已统计装备词缀与内联 [`SetBonus`](file:///D:/PRJ/NoMoreDay/src/game/foundation/components/ItemComponent.hpp#L145-L148)（`setBonuses`）；但 `AffixDefinition`（[`ItemStats.hpp:294-309`](file:///D:/PRJ/NoMoreDay/src/game/foundation/components/ItemStats.hpp#L294-L309)）、`StarNode`（[`TalentData.hpp:88-106`](file:///D:/PRJ/NoMoreDay/src/game/foundation/data/TalentData.hpp#L88-L106)）与 [`SaveData.hpp:33-75`](file:///D:/PRJ/NoMoreDay/src/game/foundation/data/SaveData.hpp#L33-L75) 尚无状态 ID 与长冷却持久化字段。 | ① 统一扩展 `AffixDefinition`/`Affix`/`SetBonus`/`StarNode` 的 `status_skill_ids`（取消无事实依据的 `set_bonuses.json` 与 `capabilityIds`）；② 在 `SaveData.hpp` 增加 `PersistentCooldownSaveData` 与 `TimedSkillStatusSaveData`，保持旧 v4 存档 100% 向前兼容。 |

### 1.3 目标与明确的非目标

- **目标**：
  1. 建立 **“专精手写行为（Track A：`1..99`）+ 数据驱动统一技能与能力框架（Track B：`1000..3999`）”** 完整双轨架构；
  2. 实现 **“Buff 即状态技能”** 的统一建模：所有新增 Buff、Debuff、光环效果、装备/星盘/套装常驻被动均以状态技能（`3000..3999`）描述，共享统一的生命周期、触发器、周期机制与原子回收；
  3. 将 **UMR 升版至 v3**：支持条件掩码过滤、状态层数缩放、属性单跳转化与按资源/生命百分比动态缩放，确保新增运行时组件与属性求值热路径（`EvaluateStatsInto`）零堆分配；
  4. 交付 **YOG → NoMoreDay 离线可复现导入工具 + `build.bat` 只读静态校验门禁 + 首批 `10 + 3 + 6` 基底包**（`10` 个主动投递原型 `1001..1010` + `3` 个派生子技能 `2001..2003` + `6` 个状态技能 `3001..3006` 覆盖 `5` 大能力主题）。
- **非目标**：
  1. **不重写或替代** 12 个剑修带专精树的 `behaviors/*.cpp` 与 `SpecState` 管线；
  2. **一期不强行迁移** 全量 40 个文件引用的旧 `ActiveEffectsComponent` / `AilmentEngine`（含 `snapshot_source` DoT 冻结快照与 `BuffKind::QiBrand`/`FateMark`/`FreeCast`）——维持只读视图兼容，严禁双写同一状态；
  3. **不引入** 运行时 XML/字符串公式解析器或 YOG 式全量黑板变量表（`robot.xxx`）；
  4. **不新增第 6 技能快捷槽**：`1000..1999` 非专精主动技能直接复用现有 `ActiveSkillsComponent::slots`（Q/W/E/R/RMB）自由装配；
  5. **一期不新增 `1001..1010` 的游戏内商店/掉落/任务投放 UI**（留待后续内容排期）：一期通过通用技能初始解锁配置表 + 既有 5 槽位装配/存档 API 及装备/星盘授予状态技能验证完整可玩闭环；
  6. **不破坏** [`StatsSystem.cpp`](file:///D:/PRJ/NoMoreDay/src/game/contracts/impl/StatsSystem.cpp#L318) 的 `source_prebaked` 语义边界，不在 UMR 之外新增静态属性旁路。

---

## 2. 总体架构：完整双轨模型与“Buff 即状态技能”

### 2.1 技能 ID 分段与表域命名空间

为防止与现有 [`runes.json`](file:///D:/PRJ/NoMoreDay/assets/data/runes.json)（占用 `3001..3006`）、`materials.json`（占用 `3001..3002`）、`profession_talents.json`（`1001..1010`）、`mastery_skill_trees.json`（`1001..1010`）、`endgame_modifier_contracts.json`（`1001..1005`）发生跨表冲突，明确所有 ID 均按 **所属表域（Namespace）** 唯一校验，不做跨非技能表的全局互斥：

| ID 范围 | 所属表域（Namespace） | 轨道与类别 | 槽位归属 | 核心载体与执行器 | 典型用途 |
| :---: | :--- | :--- | :--- | :--- | :--- |
| **`1 .. 99`** | **Skill/Status 表域**（`skills.json`） | **Track A**：职业专属专精技能 | 5 主动槽位（带 25~29 节点树） | `SkillBehaviorRegistry` + `SpecState` + `SkillSpecializationBaker::Bake` | 剑修 1..12 技能及未来职业主技能 |
| **`1000 .. 1999`** | **Skill/Status 表域**（`aux_skills.json`） | **Track B**：通用/装备/YOG 基底主动技能 | **复用现有 5 主动槽位自由替换** | `DataDrivenSkillExecutor` + `BakedAuxProfileCache` | 多重散射箭、连锁闪电、陨石爆弹、烈焰光束等 |
| **`2000 .. 2999`** | **Skill/Status 表域**（`aux_skills.json`） | **Track B**：派生投递子技能 | **不占主动栏**（由事件/复合/机制触发） | `DataDrivenSkillExecutor` + `BakedAuxProfileCache` | 炼狱爆裂、燃烧地表、涅槃爆焰 |
| **`3000 .. 3999`** | **Skill/Status 表域**（`status_skills.json`） | **Track B**：状态技能（Buff/Debuff/光环/被动/词缀/套装） | 挂载于 `SkillStatusComponent`（永久/限时/光环宽限） | `CapabilityAssembler` + UMR v3 + `TriggerRule` + `ActiveMechanism` | 炼狱之触、静电积蓄、移动堡垒、凤凰涅槃、狂战士之怒、闪避光环 |

### 2.2 全链路架构图

```mermaid
flowchart TB
    subgraph SRC["静态定义与编译期产物 (启动期只读加载)"]
        D_SPEC["skills.json (1..99) -> SkillRegistry"]
        D_AUX["aux_skills.json (1000..2999) -> SkillRegistry::LoadAuxSkillsFromJson"]
        D_STAT["status_skills.json (3000..3999) -> StatusSkillRegistry"]
        D_UMR["assets/data/modifier_v2/*.json -> modifier_runtime_v3.bin (UMR v3)"]
    end

    subgraph ASM["装配、动态监听与两阶段求值层 (主循环显式有序调度)"]
        ASSM["CapabilityAssembler::ProcessDirtyEntities (消费 CapabilityDirty -> 幂等 Rebuild)"]
        WATCH["StatsSystem::UpdateDynamicWatches (5Hz 节流检测 DynamicStatWatchComponent)"]
        ATTR["AttributePipeline::Calculate (Pass 1 静态/层数 -> Pass 2 单跳快照, 经 EvaluateStatsInto 零堆)"]
        BAKER["SkillSpecializationBaker (Bake -> active 5槽 | BakeDataDriven -> BakedAuxProfileCache 组件)"]
    end

    subgraph RT["纯 POD 运行时组件层 (零堆分配)"]
        STAT_C["SkillStatusComponent (32槽 POD)"]
        TRIG_C["TriggerRuleComponent (32槽 + active_event_mask + source归属)"]
        MECH_C["ActiveMechanismComponent (16槽 POD)"]
        PCD_C["PersistentCooldownComponent (16槽 POD, >10s 长冷却跨换装/存档保留)"]
        AUX_C["BakedAuxProfileCache (16槽 POD EnTT组件, 不序列化)"]
    end

    subgraph EXEC["统一执行与交付层 (Execution)"]
        TRK_A["Track A: SkillBehaviorRegistry (1..99)"]
        TRK_B["Track B: DataDrivenSkillExecutor (1000..2999)"]
        PROC["ProcEngine::DispatchEvent (29事件路由 + O(1)掩码 + 先ProcBudgetManager后写ICD)"]
        PASS["PassiveMechanismSystem::Update (PeriodicPulse / StanceAccumulator / 4Hz AuraEmitter)"]
        LETHAL["CombatSystem::EvaluateLethalProtection (哨值隔离的 InterceptLethal 链)"]
        DELIV["12大 Delivery 原型 (含 ChainBranchDeliverySystem) + DamagePipeline + AilmentEngine"]
    end

    D_SPEC --> BAKER --> TRK_A --> DELIV
    D_AUX --> BAKER --> AUX_C --> TRK_B --> DELIV
    D_STAT --> ASSM
    D_UMR --> ATTR
    ASSM --> STAT_C
    ASSM --> TRIG_C --> PROC
    ASSM --> MECH_C --> PASS
    ASSM --> PCD_C
    STAT_C -->|"层数/激活态/条件掩码"| ATTR
    STAT_C -->|"到期/驱散 -> 原子清理"| TRIG_C
    WATCH -->|"StatsDirty (同帧)"| ATTR
    PROC -->|"CastSkill(1000..2999)"| TRK_B
    PROC -->|"Apply/Remove/ModifyStatus"| STAT_C
    PASS -->|"脉冲/满层释放"| TRK_B
    PASS -->|"叠层/广播0.60s宽限状态"| STAT_C
    LETHAL -->|"回血+派生2003+写PCD"| TRK_B
```

### 2.3 数据所有权、生命周期与容量策略

| 数据/状态 | 所有权归属 | 生命周期规则 | 跨系统合同 |
| :--- | :--- | :--- | :--- |
| **静态技能表** | `SkillRegistry`（`skills.json` + `aux_skills.json`） | 启动期加载（`LoadFromJson` 先加载 `1..99`，再 `LoadAuxSkillsFromJson` 增量 merge `1000..2999`） | 运行期只读；ID 重复或落出分段立即报错拒收 |
| **静态状态技能表** | `StatusSkillRegistry`（`status_skills.json`） | 启动期加载与 Schema/引用完整性校验 | 运行期只读；ID 必须落在 `3000..3999` |
| **实体状态技能实例** | `SkillStatusComponent`（POD 32 槽） | 常驻源（`duration < 0`）由 `CapabilityAssembler` 差量同步；动态源由 `SkillStatusService::Tick` 两阶段安全倒计时 | 新增、改层、消费、到期或驱散均经 `SkillStatusService` 统一入口；变动即置 `StatsDirty`，到期自动按 `(StatusSkill, status_skill_id)` 原子清理规则与机制 |
| **静态与动态属性加成** | UMR v3 + `AttributePipeline::Calculate` | 通过 `EvaluateStatsInto` 零堆求值 Pass 1 / Pass 2 并烘焙入 `CombatStats` | 严禁在 `PassiveMechanismSystem` 或 `SkillStatusComponent` 中另设属性计算旁路；严守 `StatsSystem` `source_prebaked` 口径 |
| **触发规则实例** | `TriggerRuleComponent`（POD 32 槽） | `SkillSpec` 来源由 `SkillSpecializationBaker` 管理；非专精来源由 `CapabilityAssembler` 幂等重建 | 复合去重键 `(source_kind, source_id, rule_id)`；长冷却（`> 10s`）同步归档至 `PersistentCooldownComponent` |
| **机制实例** | `ActiveMechanismComponent`（POD 16 槽） | `CapabilityAssembler` 差量同步（保留 `timer`/`cooldown`/`stacks`，仅刷新配置参数） | 仅负责周期/姿态/4Hz 光环节拍；动态数值缩放全权交由 UMR v3 |
| **持久化长冷却** | `PersistentCooldownComponent`（POD 16 槽） | 由 `SkillSystem::Update` 独立随 `dt` 递减；穿脱装备不清理、读档恢复 | Key = `(source_kind, source_id, entry_id)`；所有 `> 10s` 的 `TriggerRule`/`Mechanism` 冷却必须双写至此组件 |
| **数据驱动烘焙缓存** | `BakedAuxProfileCache`（POD 16 槽 EnTT 组件） | 实体级缓存，`to_json` 排除、读档重建；由 `SkillSystem::RebakeAuxProfiles` 刷新 | 仅写入 `execution_mode == DataDriven` 的 `1000..2999`；缓存未命中时运行时退回栈上临时 `BakeDataDriven` |
| **旧版 Buff 与异常状态** | `ActiveEffectsComponent` + `AilmentEngine` | 保持既有剑修 12 技能与 DoT 快照载体不变 | `GameUiSnapshotBuilder` 与 `EffectSystem` 只读联合消费；严禁对同一效果双写 |

#### 定长容器容量上限、满槽策略与“50 条传奇词缀”容量证明

所有新增热路径容器严禁动态堆扩容，满槽时统一执行 **“告警记录（`LOG_WARN` 附带实体 ID 与冲突 ID）+ 显式拒绝/安全降级，绝不静默丢弃或误写 ICD”**：

| 容器 | 固定容量 | 满槽策略 | 容量裕度说明与满配证明 |
| :--- | :---: | :--- | :--- |
| `SkillStatusComponent` | **32 槽** | `ApplyStatus` 返回 `false` 并打 `LOG_WARN`；不挂接其附属规则/机制 | 设计中 `50` 条传奇词缀为**全局词缀池规模**，而非单角色同时穿戴数。单角色至多 10–12 件装备（典型有效传奇词缀 ≤ 16 条）+ 套装 2–3 个 + 星盘大节点 3–5 个 + 战斗临时/光环状态 4–6 个 ≈ **24–28 条**，处于 32 槽包络内。 |
| `TriggerRuleComponent` | **32 槽** | `AddRule` 返回 `false` 并打 `LOG_WARN`；`active_event_mask` 仅统计成功写入规则 | 剑修单技能专精约 2–4 条规则（5 槽 ≤ 12 条）+ 满配装备/状态规则约 10–16 条 ≈ **22–28 条 ≤ 32**。 |
| `ActiveMechanismComponent` | **16 槽** | `AddMechanism` 返回 `false` 并打 `LOG_WARN` | 单个角色同时激活的光环/姿态/周期机制通常 3–8 个，16 槽留有 2× 裕度。 |
| `BakedAuxProfileCache` | **16 槽** | 按 `skill_id` 去重写入；超 16 槽打 `LOG_WARN` 停止入缓存，消费端未命中时退回栈上即时 `BakeDataDriven` | 首包全量 `2001..2003` + 主动 `1001..1010` 至多 5 个入栏 + 触发子技 ≈ 8–10 个唯一 ID ≤ 16。 |
| `PersistentCooldownComponent` | **16 槽** | 超 16 槽打 `LOG_WARN` 拒绝新增并拒绝重置既有长 CD | 仅记录 `> 10s` 的长冷却（免死/大招保命类），单角色通常 ≤ 4 个。 |
| `ProcEngine::pending_actions` | **8 槽** | 达 8 条后打 `LOG_WARN` 并立即停止继续收集本事件后续规则（绝不对未收集规则写入 ICD） | 单事件同步派生动作上限 8 条，覆盖极限满触发。 |

---

## 3. UMR v3 升级规格（Binary ABI、零堆热路径与单跳求值）

直接将 [`ModifierRuntimeTypes.hpp`](file:///D:/PRJ/NoMoreDay/src/game/systems/modifier/ModifierRuntimeTypes.hpp) 从 `format_version = 2` 升级至 `3`。由于 `.bin` 为构建期生成物，全仓同步将 `CMakeLists.txt`、`build.bat`、`ModifierRuntimeRegistry` 与测试/Python 门禁切换至 `assets/generated/modifier_runtime_v3.bin`，运行时严格校验 `format_version == 3`，不保留废弃 v2 运行时分支。Python 主编译器升级为 `scripts/gen_modifier_runtime.py`，同时保留 `scripts/gen_modifier_runtime_v2.py` 作为薄兼容 shim（透传 CLI 并重新导出 `OPCODE_VALUES` 等符号），保证现有 `SkillSpecBatch1..4GateTest.py`、`validate_skill_spec_modifiers.py` 与 `check_monster_behavior_dispatch.py` 无缝过渡。

### 3.1 二进制 ABI 布局（v2 → v3）

| 结构体 | v2 大小 | v3 大小 | v3 字段定义与缓存行对齐说明 |
| :--- | :---: | :---: | :--- |
| **`ModifierRuntimeHeader`** | `64 B` | **`64 B`** | `format_version = 3`（原字段偏移不变） |
| **`ModifierRuntimeRecord`** | `24 B` | **`24 B`** | 保持不变（`id, priority, filter_index, op_offset, op_count, reserved`） |
| **`ModifierRuntimeFilter`** | `48 B` | **`64 B`** | 保留原有 48B 字段，末尾追加 16B：<br>• `uint32_t required_status_skill_id`（0=不限；非0=实体需激活该状态技能）<br>• `uint32_t condition_flags`（位掩码：`LowHealth` / `FullHealth` / `Stationary` / `Moving` / `SwordRiding` / `HasBarrier`）<br>• `float condition_threshold`（条件阈值，如低血线 `0.35f`）<br>• `uint32_t reserved_filter`（对齐 64B 单缓存行） |
| **`ModifierRuntimeOp`** | `12 B` | **`16 B`** | 4 条 op 刚好占 64B：<br>• `uint16_t opcode`<br>• `uint16_t flags`（`ModifierOpFlags`）<br>• `uint32_t target_u32`（目标 `StatType` 或 `skill_id`，对应原 `param_u32`）<br>• `uint32_t source_u32`（源 `StatType` / 源 `status_skill_id` / `DynamicSourceKind`）<br>• `float param_f32`（系数 / 数值 / 阈值） |

### 3.2 `ModifierOpFlags`、`DynamicSourceKind`、OpCode `50..54` 与 `ModifierEvalContext`

1. **`ModifierOpFlags`（`uint16_t`）**：
   - `None = 0`：直接使用 `param_f32`；
   - `ScaleByNodePoints = 1 << 0`：按专精节点点数缩放；
   - `ScaleByStatusStacks = 1 << 1`：按 `ModifierEvalContext` 中 `source_u32` 指定 `status_skill_id` 的当前层数线性放大（解决旧 Buff 不乘 `stacks` 且仅改单条属性的问题）；
   - `ScaleByDynamicSource = 1 << 2`：按 `source_u32` 指定的 `DynamicSourceKind` 实测值线性缩放；
   - `1 << 3` 为未使用保留位（**不再定义无上限载体的 `ClampMax`**；属性总上限由 `AttributePipeline` 原有抗性/暴击钳位及 `SkillStatus` 的 `max_stacks` 负责）。
2. **`DynamicSourceKind`（`uint32_t`，用于动态缩放算子 `52..54`）**：
   - `MissingHpPercent = 1`（已损生命百分比 `0..100`）
   - `CurrentHpPercent = 2`（当前生命百分比 `0..100`）
   - `CurrentMana = 3`（当前法力绝对值）
   - `CurrentBarrier = 4`（当前护盾绝对值）
   - `ActiveStatusStacks = 5`（按 `filter.required_status_skill_id` 的当前层数缩放）
   - `ActiveAuraCount = 6`（当前激活光环子状态数量）
3. **新增 OpCode `50..54`（归属 `ModifierOpCategory::DynamicStats = 1u << 4`）**：
   - `STAT_CONVERT_TO_FLAT = 50`：读取 Pass 1 快照源属性 `pass1_stats[source_u32]` × `param_f32`，加到目标 `target_u32` 的 `Flat` 桶；
   - `STAT_CONVERT_TO_PERCENT_ADD = 51`：读取 Pass 1 快照源属性 `pass1_stats[source_u32]` × `param_f32`，加到目标 `target_u32` 的 `PercentAdd` 桶；
   - `DYNAMIC_SCALE_STAT_FLAT = 52`：动态量纲 `source_u32` × `param_f32`，加到目标 `target_u32` 的 `Flat` 桶；
   - `DYNAMIC_SCALE_STAT_PERCENT_ADD = 53`：动态量纲 `source_u32` × `param_f32`，加到目标 `target_u32` 的 `PercentAdd` 桶；
   - `DYNAMIC_SCALE_STAT_PERCENT_MULT = 54`：动态量纲 `source_u32` × `param_f32`，按 `(1 + delta)` 叠乘进目标 `target_u32` 的 `PercentMult` 桶。
4. **`ModifierEvalContext` v3 新增定长 POD 字段**（[`ModifierContext.hpp:127-157`](file:///D:/PRJ/NoMoreDay/src/game/systems/modifier/ModifierContext.hpp#L127-L157)）：
   - `struct StatusStackView { uint32_t status_skill_id = 0; int16_t stacks = 0; };`
   - `std::array<StatusStackView, 32> active_statuses{};` 与 `uint8_t active_status_count = 0;`
   - `uint32_t condition_flags = 0;`
   - `float current_hp_pct = 100.0f;`、`float missing_hp_pct = 0.0f;`、`float current_mana = 0.0f;`、`float current_barrier = 0.0f;`、`uint8_t active_aura_count = 0;`
   - `const float* pass1_stats = nullptr;`（指向 Pass 1 栈上只读快照数组，长度 `StatType::Count`）。

### 3.3 零堆热路径、Pass 2 单跳快照语义、防环门禁与同帧监听

1. **零堆热路径边界澄清与 `EvaluateStatsInto`**：
   - 存量 `ModifierDelta`（[`ModifierEvaluator.hpp:57-83`](file:///D:/PRJ/NoMoreDay/src/game/systems/modifier/ModifierEvaluator.hpp#L57-L83)）含 18 个 `unordered_map` 与 6 个 `unordered_set` 且按值返回，仍保留兼容专精烘焙与怪物行为适配器（非每帧属性求值热路径）。
   - 新增定长栈上结构 `StatAccumBuffer`（内含 `std::array<float, StatType::Count>` 的 `flat`、`percent_add`、`percent_mult`）与窄入口 `ModifierEvaluator::EvaluateStatsInto(registry, recordIds_or_requests, ctx, categories, StatAccumBuffer& out)`，专供 `AttributePipeline` Pass 1 / Pass 2 使用，确保**属性计算热路径与全部新增 POD 组件 100% 零堆分配**。
2. **Pass 1 / Pass 2 确定性单跳快照语义**：
   - **Pass 1**：收集基础属性、装备、星盘、旧 `ActiveEffectsComponent` 与 UMR v3 `ModifierOpCategory::Stats`（`ctx` 已含 `SkillStatusComponent` 状态 ID/层数与 `condition_flags`），产出所有属性的 Pass 1 终值并写入栈上数组 `pass1_stats[StatType::Count]`。
   - **Pass 2**：将 `ctx.pass1_stats = pass1_stats.data()` 与生命/法力/护盾/光环计数填入 `ModifierEvalContext`，调用 `EvaluateStatsInto(..., ModifierOpCategory::DynamicStats)`。**Pass 2 严格只读 Pass 1 快照，不进行同次 Pass 2 内部多跳级联**（例如同时存在 `Dex -> Phys` 与 `Phys -> Str` 时，`Phys -> Str` 读取的是 Pass 1 结算后的 `Phys`，结果完全确定且与记录顺序无关）。
3. **离线防环与多跳提示门禁**：
   - Python 生成器 `scripts/gen_modifier_runtime.py` 构建 `STAT_CONVERT_*`（`50/51`）有向依赖图 `(source_stat -> target_stat)`：发现任何环（如 `Dex -> Phys -> Dex`）或未知 `StatType` 立即报错退出并打印环路径；发现 2+ 跳转换链（如 `Dex -> Phys -> Str`）输出明确告警提示“Pass 2 为单跳快照语义”。
4. **`DynamicStatWatchComponent` 与零延迟同帧时序**：
   - 新增纯 POD 组件 `DynamicStatWatchComponent`（仅挂载在 `watch_mask != 0` 的实体上，普通怪物零开销）：含 `uint32_t watch_mask`、`float check_timer`、`int32_t last_hp_pct_bucket`、`uint32_t last_condition_flags`、`int32_t last_mana_bucket`、`int32_t last_barrier_bucket`。
   - **生产者**：`CapabilityAssembler::Rebuild` 统计实体生效的 UMR v3 记录所需的 `DynamicSourceKind` 与 `ConditionFlags` 写入 `watch_mask`（全零时移除该组件）。
   - **消费者**：`StatsSystem::UpdateDynamicWatches(registry, dt)` 以 **5Hz（`0.2s` 节流）** 检查阈值变化，一旦跨越阈值立即挂上 `StatsDirty`。由于在 `GameplayState.cpp` 中调度于 `StatsSystem::update(registry)` **之前**，属性变化**同帧生效，零 1 帧延迟**。
   - **GPU 同步隔离**：已核实 [`GPUEntitySync.cpp:130,167-168`](file:///D:/PRJ/NoMoreDay/src/game/application/render/GPUEntitySync.cpp#L130) 当前未接入 `GameplayState` 主循环；明确架构规则：**任何渲染/GPU 同步模块严禁清除 `StatsDirty`**（未来接入时必须使用独立 `GpuStatsDirty` 标记）。

---

## 4. 四大核心运行时模块与持久化设计

### 4.1 模块 1：数据驱动技能模板层、12/10/8 映射与 `BakedAuxProfileCache`

1. **`SkillData`、`DataDrivenSkillProfile` 与 `LoadAuxSkillsFromJson`**（[`SkillRegistry.hpp:12-50`](file:///D:/PRJ/NoMoreDay/src/game/foundation/data/SkillRegistry.hpp#L12-L50)）：
   - `enum class SkillExecutionMode : uint8_t { HardcodedBehavior = 0, DataDriven = 1 };`
   - `DataDrivenSkillProfile`（定长 POD）：包含 `DataDrivenDeliveryKind delivery_kind`（`Nova`/`Projectile`/`Boomerang`/`Chain`/`Skyfall`/`GroundField`/`Orbit`/`Beam`/`SelfStatus`/`Restore`）、成长系数（`damage_mult`/`flat_damage`/`per_level_damage_mult`/`per_level_flat_damage`）、几何/投递参数（`radius`/`range`/`count`/`spread_deg`/`speed`/`duration`/`tick_interval`/`delay`/`hover_duration`/`return_damage_mult`/`pierce_count`/`wall_bounce_count`/`enemy_chain_bounce_count`/`chain_jumps`/`chain_range`/`chain_falloff`/`wave_count`/`wave_interval`/`spread_radius`/`orbit_radius`/`angular_velocity`/`turn_rate`）、状态/异常/钩子（`ailment_type`/`ailment_stacks`/`ailment_duration`/`apply_status_skill_id`/`status_stacks`/`restore_hp_pct`/`restore_mana_flat`/`restore_barrier_flat`/`vfx_id_hash`/`on_hit_skill_id`/`on_arrive_skill_id`/`on_expire_skill_id`）。
   - **合并式加载器**：`SkillRegistry::LoadAuxSkillsFromJson(const std::string& path)` 采用 **merge 语义**，**绝不清空** `skills_`、`skill_trees_`、`skill_contracts_`；校验 ID 落在 `1000..2999`，遇重复 ID 报错拒收。兼容 `charge_count -> max_charges`、`name_key`/`desc_key`/`icon_id`，加载期预计算 `vfx_id` 哈希；`params` 严禁进入运行期热路径分支。
2. **12 存量原型 ↔ 10 `DataDrivenDeliveryKind` ↔ 首包 `1001..1010` 映射表**：

| 存量 `DeliveryArchetype` 枚举 | `DataDrivenDeliveryKind` | 首包原型覆盖（`1001..1010`） | 归属说明 |
| :--- | :--- | :--- | :--- |
| `DirectStrike` | `Nova` | `1010` 熔岩火柱（初始爆发）+ `2001` 炼狱爆裂、`2003` 涅槃爆焰 | 8 大几何投递形态之一 |
| `BallisticProjectile` | `Projectile` | `1001` 多重散射箭、`1002` 弹射穿透箭 | 8 大几何投递形态之一（含反弹/弹射） |
| `BoomerangProjectile` | `Boomerang` | `1003` 扇形环刃 | 8 大几何投递形态之一 |
| `ChainBranching` | `Chain` | `1004` 连锁闪电 | 8 大几何投递形态之一（新增 `ChainBranchDeliverySystem`） |
| `AreaField` | `GroundField` | `1007` 极寒冰雨 + `2002` 燃烧地表 | 8 大几何投递形态之一 |
| `SkyfallImpact` | `Skyfall` | `1005` 陨石爆弹、`1006` 天雷轰顶 | 8 大几何投递形态之一 |
| `BeamChannel` | `Beam` | `1009` 烈焰光束 | 8 大几何投递形态之一 |
| `OrbitingSentinel` | `Orbit` | `1008` 环绕雷球 | 8 大几何投递形态之一 |
| `Mobility` / `PhantasmClone` / `ReactiveWard` / `StickyDetonation` | — | 一期非 YOG 首包投递范围（保留 Track A 既有实现） | `ReactiveWard` 保留枚举编号不动 |
| —（非投递直效动作） | `SelfStatus` / `Restore` | 由状态/派生动作按需调用 | **不计入“8 种投递形态”**，属于非投递动作 kind |

3. **独立 `BakedAuxProfile` + `BakeDataDriven` + `BakedAuxProfileCache` 实体组件**：
   - 不复用专精专用的 `BakedSkillProfile`；新增纯 POD **`BakedAuxProfile`**（`skill_id`, `is_baked`, `effective_level`, `effective_cooldown`, `effective_mana_cost`, `effective_tags`, `more_damage_mult`, `effective_charges`, `bonus_crit`, `bonus_crit_damage`, `BakedDataDrivenDelivery delivery`）。
   - **防假阳性守卫**：既有 `SkillSpecializationBaker::Bake` 若检测到 `skillData->execution_mode == DataDriven`，必须置 `out_profile.is_baked = false` 并提前返回；新增 `SkillSpecializationBaker::BakeDataDriven(registry, caster, skill_id, out_aux_profile)`，显式映射 UMR `SkillDelivery` OpCode（`30..42`）：
     - `30 SKILL_MORE_DAMAGE_MULT` → `more_damage_mult`；`31/32` → `effective_cooldown`；`33` → `effective_charges`；`34/39` → `bonus_crit`/`bonus_crit_damage`；`35` → `delivery.radius`；`36/38` → `effective_mana_cost`；`37` → `delivery.count`；`40` → `delivery.range`/`chain_range`；`41` → `delivery.duration`；`42` → `delivery.speed`。
   - **所有权与刷新时机**：`BakedAuxProfileCache`（`std::array<BakedAuxProfile, 16>`, `uint8_t count`）作为 **EnTT 实体组件** 挂载（不序列化，读档重建）；由 Phase 2 提供的 `SkillSystem::RebakeAuxProfiles(registry, entity, extra_aux_ids)` 按 `skill_id` 去重烘焙实体已装配 `1000..1999` 主动技、其直接派生 `2000..2999` 子技能，以及 Phase 3 `CapabilityAssembler` 额外收集的状态关联子技能。`SkillSystem::GetValidBakedAuxProfile(registry, entity, skill_id)` 查组件缓存，未命中时对有效 `DataDriven` 技能退回栈上临时 `BakeDataDriven`。
4. **投递缺口补齐与统一反弹/`trigger_depth` 继承**：
   - 新增 `ChainBranchDeliverySystem` 消费 `ChainBranchComponent`（按 `SpatialHashGrid` 寻最近未命中敌方，递减 `damage_falloff`，触发 `DamagePipeline` 与感电）。
   - `SkyfallImpactComponent::leave_field_skill_id` 升级为 `uint32_t` 并新增 `uint8_t trigger_depth = 0`。
   - `Projectile` 新增 `uint8_t wall_bounce_remaining = 0`、`uint8_t enemy_bounce_remaining = 0`、`uint32_t on_hit_skill_id = 0`、`uint32_t on_arrive_skill_id = 0`、`uint8_t trigger_depth = 0`（统一约定：配置与烘焙字段名始终为 `wall_bounce_count`/`enemy_chain_bounce_count`，`Projectile` 运行时递减字段名始终为 `wall_bounce_remaining`/`enemy_bounce_remaining`）。
   - 所有复合钩子（`on_hit`/`on_arrive`/`on_expire`/`leave_field`）向子 `TriggerCast` 传递 `parent_depth + 1`，入口强校验 `trigger_depth >= 2` 立即阻断。
5. **统一执行入口**：[`SkillSystem::UpdateStates`](file:///D:/PRJ/NoMoreDay/src/game/systems/skill/SkillSystem.cpp#L1888-L1893) 优先查 `SkillBehaviorRegistry::GetCast`；为空且 `execution_mode == DataDriven` 时调用 `DataDrivenSkillExecutor::Execute(registry, exec)`。

### 4.2 模块 2：来源可追踪触发引擎、29 事件矩阵与统一致死保护

1. **全量 29 种 `CombatEventType` 现状与 P1 验收矩阵**：

| 状态分类 | 事件列表（共 29 种） | 现有发射点 / P1 处置 | P1 验收方式 |
| :--- | :--- | :--- | :--- |
| **已发射且已路由（7 种）** | `OnSkillHit`, `OnCrit`, `OnDodge`, `OnBlock`, `OnTakeDamage`, `OnDealDamage`, `OnKill` | 已有 `DamagePipeline`/`CombatSystem` 发射及 `SkillSystem` 路由 | P1 全量集成回归 |
| **已发射未路由（11 种）** | `OnOverkill` (`CombatSystem.cpp:441`), `OnMeleeHit` (`DamagePipeline.cpp:379,2228`), `OnProjectileHit` (`DamagePipeline.cpp:389,2237`), `OnAreaHit` (`DamagePipeline.cpp:398,2246`), `OnHeal` (`AilmentEngine.cpp:907`, `BloodSea.cpp:210`), `OnUsePotion` (`InventorySystem.cpp:578`), `OnResourceConsumed` (`BladeResourceService.cpp:166`, `SkillSystem.cpp:2711`), `OnChannelEnd` (`BeamChannelDeliverySystem.cpp:467`), `OnMoveDistance` (`MovementStanceSystem.cpp:66`), `OnMinionDeath` (`SummonLifecycleSystem.cpp:20`), `OnMinionHit` (`SummonCombatBridge.cpp:251`) | P1 在 `SkillSystem::InitHooks` 全部接入 `ProcEngine::DispatchEvent` | **P1 真实触发集成验收** |
| **已路由补发射点（1 种）** | `OnSkillCast` | 原 `:1108` 已路由但无发射点；P1 在 `SkillSystem::UpdateStates` 技能释放入口补齐发射点 | **P1 真实触发集成验收**（共 **19 种**） |
| **当前无发射点（10 种）** | `OnApplyAilment`, `OnReceiveAilment`, `OnStun`, `OnLowHealth`, `OnFullHealth`, `OnManaSpent`, `OnChannelTick`, `OnDash`, `OnGoldPickup`, `OnSummon` | P1 注册 `ProcEngine` 路由并做好防御性映射；真实发射点随后续对应子系统迭代接入 | **路由就绪，P1 用合成事件单测覆盖**（不作为未发射系统的阻塞验收） |

2. **`TriggerRuleComponent` 与完整 8 种动作**（[`TriggerRuleComponent.hpp:26-103`](file:///D:/PRJ/NoMoreDay/src/game/foundation/components/TriggerRuleComponent.hpp#L26-L103)）：
   - `kMaxRules` 扩至 `32`（保持 `std::is_standard_layout_v` 与 `std::is_trivially_destructible_v`），新增 `uint32_t active_event_mask = 0`（对 `listen_event < CombatEventType::Count` 置位）。
   - 新增复合去重键：`(TriggerSourceKind source_kind, uint32_t source_id, uint32_t rule_id)`，支持 `ClearByNonSpecSources()` 与 `RemoveBySource(source_kind, source_id)`。
   - **完整 `TriggerRule` 新增字段**：
     - `TriggerActionKind action_kind`（8 选 1：`CastSkill`、`ApplyStatusSkill`、`RemoveStatusSkill`、`ModifyStatusStacks`、`ApplyAilment`、`RestoreResourceOrShield`、`RefundCooldown`、`InterceptLethal`）；
     - 状态前置与消耗：`uint32_t required_status_skill_id = 0`、`int16_t required_min_stacks = 0`、`bool consume_status_stacks = false`；
     - 动作参数字段：`uint32_t target_status_skill_id = 0`、`int16_t status_stack_delta = 0`、`float status_duration_override = 0.0f`、`uint8_t ailment_type = 0`、`uint8_t ailment_stacks = 0`、`float restore_hp_pct = 0.0f`、`float restore_mana_flat = 0.0f`、`float restore_barrier_flat = 0.0f`（以及既有 `cast_skill_id`/`cooldown_refund_skill_id`/`cooldown_refund_amount`）。
   - **预算与 ICD 顺序修正**：阶段一仅收集动作到 `std::array<PendingAction, 8>`（不预先锁定 `current_cooldown`；满 8 条打 `LOG_WARN` 并停止收集）；阶段二对 `CastSkill` / `ApplyAilment` 先请求 `ProcBudgetManager::Get().RequestProc(...)`，仅在预算放行后才回写对应规则的 `current_cooldown`（若 `internal_cooldown > 10.0f` 同步写入 `PersistentCooldownComponent`）并扣减 `consume_status_stacks`。
3. **统一致死保护入口（`CombatSystem::EvaluateLethalProtection`）与哨值隔离**：
   - 凡 `action_kind == TriggerActionKind::InterceptLethal` 的规则，加载与装配时**强制设 `listen_event = CombatEventType::Count` 哨值**（参考 [`BehaviorInjectionRegistry.cpp:54`](file:///D:/PRJ/NoMoreDay/src/game/systems/skill/BehaviorInjectionRegistry.cpp#L54)）。因此 `ProcEngine::DispatchEvent(OnTakeDamage)` 永不会误触发或消耗 120s 免死冷却。
   - 仅当 [`CombatSystem.cpp:547`](file:///D:/PRJ/NoMoreDay/src/game/systems/combat/CombatSystem.cpp#L547) 判定 `hp.current <= 0` 时进入 `EvaluateLethalProtection`：优先级 1（技能 9 `PhantomTrance`）→ 优先级 2（技能 3 `BladeFormation`）→ 优先级 3（扫描 `TriggerRuleComponent` 中 `action_kind == InterceptLethal` 且 `current_cooldown <= 0` 的规则，写入 `internal_cooldown` 并持久化到 `PersistentCooldownComponent`，恢复 `hp.current = min(hp.max, max(1.0f, hp.max * rule.restore_hp_pct))` 及护盾，若 `cast_skill_id != 0` 则派发子技能 `2003`）。

### 4.3 模块 3：统一状态技能运行时（`SkillStatusComponent`）与 `PassiveMechanismSystem`

1. **纯 POD 状态实例组件 `SkillStatusComponent`（固定 32 槽）与 `SkillStatusService`**：
   - `SkillStatusInstance`（POD）：`status_skill_id`（`3000..3999`）、`source_kind`、`source_id`、`caster`、`stacks`、`max_stacks`、`duration`（`< 0` 为常驻）、`remaining`、`status_flags`（`IsDebuff`/`IsAuraChild`/`Root`/`Silence`/`Invulnerable`/`CannotCrit`）、`stack_policy`（`RefreshOnly`/`AddStackAndRefresh`/`ReplaceIfStronger`/`IndependentBySource`）。
   - **完整 API**：`ApplyStatus`、`ModifyStacks`、`ConsumeStacks`、`RemoveById`、`RemoveBySource`、`GetStacks`、`HasStatus`、`Tick(registry, dt)`；`IndependentBySource` 使用 `(status_skill_id, source_kind, source_id, caster)` 四元组复合键。
   - **两阶段安全 `Tick(registry, dt)`**：Phase A 遍历时先检查 `caster` 有效性（若 `IsAuraChild` 且 `!registry.valid(caster)` 则立即标记移除；独立状态仅置 `caster = entt::null`）、扣减 `remaining`，将到期/待触发项收集至栈上定长缓冲；Phase B 脱离 `view` 后统一执行 `AtomicCleanupStatus`（按 `(StatusSkill, status_skill_id)` 清除关联规则与机制 + 置 `StatsDirty`）及 `on_expire_skill_id` 派生施法。
   - **`status_flags` 真实消费端**：`EffectSystem.cpp` 联合读取 `Root` 与 `ActiveEffectsComponent` 写入 `PlayerStats::isRooted`；`SkillSystem::TryCast` 读取 `Silence` 阻断施法；`DamageInterceptors` 读取 `Invulnerable` 免疫伤害；`DamagePipeline` 读取 `CannotCrit` 禁止暴击。
2. **`PassiveMechanismSystem` + `ActiveMechanismComponent`（POD 16 槽）**：
   - **去重与静止计时修复**：删除 [`GameplayState.cpp:376`](file:///D:/PRJ/NoMoreDay/src/game/application/states/GameplayState.cpp#L376) 重复调用的 `MovementStanceSystem::Update`，仅保留 `:359` 单次更新；在 `MovementStanceComponent` 增加 `float stationaryTimer = 0.0f;`。
   - **`MechanismKind`（3 类）**：
     - `PeriodicPulse`：周期触发 `target_skill_id` 或刷新状态；
     - `StanceAccumulator`：读取 `MovementStanceComponent` 的 `movingTimer`/`stationaryTimer` 叠层与衰减；
     - `AuraEmitter`：固定 **4Hz（`0.25s`）** 经 `SpatialHashGrid::query` 筛选目标，并在回调内基于 `PlayerTag` / `EnemyTag` 显式执行阵营过滤（`AlliesOnly`/`EnemiesOnly`/`SelfAndAllies`），施加 **`duration = 0.60s`**（2.4× 宽限抗帧尖峰闪烁）的 `IsAuraChild` 子状态。

### 4.4 模块 4：能力数据所有权、`CapabilityAssembler` 与主循环严格帧时序

1. **能力数据所有权（全仓统一 `status_skill_ids`，取消 `capabilityIds` 与 `set_bonuses.json`）**：
   - **装备词缀**：在 [`AffixDefinition`](file:///D:/PRJ/NoMoreDay/src/game/foundation/components/ItemStats.hpp#L294-L309) 与 [`Affix`](file:///D:/PRJ/NoMoreDay/src/game/foundation/components/ItemStats.hpp#L185-L194) 新增 `std::vector<uint32_t> status_skill_ids`（JSON 缺省兼容、`ItemFactory` 继承复制、`ItemPersistenceCodec` 二进制 side-table 向后兼容）。
   - **套装奖励**：扩展内联 [`SetBonus`](file:///D:/PRJ/NoMoreDay/src/game/foundation/components/ItemComponent.hpp#L145-L148) 增加 `std::vector<uint32_t> status_skill_ids`（向后兼容 JSON，直接复用 `AttributePipeline` 已有 `SetTrack` 计数）。
   - **星盘天赋**：扩展 [`StarNode`](file:///D:/PRJ/NoMoreDay/src/game/foundation/data/TalentData.hpp#L88-L106) 增加 `std::vector<uint32_t> status_skill_ids`。
   - **符文/符文之语**：通过现有镶嵌 `Affix` 自动继承 `Affix::status_skill_ids`（取消虚构的“被动槽”表述）。
2. **`CapabilityAssembler::ProcessDirtyEntities` 移出 `Calculate` 与主循环严格 5 步帧时序**：
   - 为彻底解决在 `AttributePipeline::Calculate` 内部增删组件引发的迭代器风险及 `StatsSystem::update` 尾段 `registry.clear<StatsDirty>()` 同帧抹脏问题，主循环按以下不可逆顺序调度：
     1. `MovementStanceSystem::Update(registry, dt)`（单次，更新移动/静止计时）；
     2. `EffectSystem::update(registry, dt)`（含 `SkillStatusService::Tick`）+ `PassiveMechanismSystem::Update(registry, dt)`；
     3. `CapabilityAssembler::ProcessDirtyEntities(registry)`：检查全局开关 `SkillFrameworkConfig::capability_system_enabled` 与 `CapabilityDirty` / 装备星盘签名变化，执行幂等 `Rebuild`（快照长冷却并合并 `PersistentCooldownComponent` → 收集装备/套装/星盘 `status_skill_ids` → 差量同步 `duration < 0` 常驻状态 → 重建非专精规则并回填冷却 → 差量同步机制 → 调用 `SkillSystem::RebakeAuxProfiles` → 刷新 `DynamicStatWatchComponent`），完成后置位 `StatsDirty`；
     4. `StatsSystem::UpdateDynamicWatches(registry, dt)`（5Hz 节流检查，跨阈值同帧置 `StatsDirty`）；
     5. `StatsSystem::update(registry)`（纯计算 `AttributePipeline::Calculate` Pass 1 + Pass 2 → 尾段 `RebakeSkillProfiles` + `RebakeAuxProfiles` → `registry.clear<StatsDirty>()`）。

### 4.5 持久化、读档顺序与旧档兼容契约

1. **新增持久化载体**：
   - 运行时 POD 组件 `PersistentCooldownComponent`（16 槽，`{source_kind, source_id, entry_id, remaining}`），由 `SkillSystem::Update` 独立递减，穿脱装备不清除。
   - [`SaveData.hpp`](file:///D:/PRJ/NoMoreDay/src/game/foundation/data/SaveData.hpp#L56-L75) 的 `CharacterSaveData` 新增两个向后兼容可选字段（缺省空向量）：
     - `std::vector<PersistentCooldownSaveData> persistent_cooldowns;`
     - `std::vector<TimedSkillStatusSaveData> timed_skill_statuses;`（仅保存 `duration > 0.0f` 且非 `IsAuraChild` 的限时动态状态，包含 `status_skill_id`/`source_kind`/`source_id`/`stacks`/`duration`/`remaining`）。
2. **严格 5 步读档顺序**：
   - ① 校验 `SkillRegistry`（1..2999）与 `StatusSkillRegistry`（3000..3999）已加载 →
   - ② 恢复 `CharacterSaveData` 基础组件、已穿戴装备与 `astrolabe` →
   - ③ 恢复 `PersistentCooldownComponent`（过滤 `remaining <= 0` 或无效条目）→
   - ④ 恢复 `timed_skill_statuses`（校验 `StatusSkillRegistry::Get(id)` 存在后写入 `SkillStatusComponent`）→
   - ⑤ 触发 `CapabilityAssembler::Rebuild` + 置 `StatsDirty`，完成常驻状态、规则、机制、`BakedAuxProfileCache` 与 `DynamicStatWatchComponent` 的确定性重建（旧 v4 存档缺失新字段时视为空向量，100% 向前兼容）。

---

## 5. YOG → NoMoreDay 离线导入管线与只读构建门禁

### 5.1 可复现导入工具与许可合规边界

1. **可复现路径与脱敏夹具**：`scripts/import_yog_skill_template.py` **严禁硬编码个人临时路径**，统一通过 `--source-root` 参数或环境变量 `NMD_YOG_EXTRACT` 指定外部解包目录；同时在仓库内提供最小脱敏合成夹具 `tests/fixtures/yog_mock/`（模拟 YOG 表行、XML 触发器与 `<common-action>`），供干净检出环境与 CI 100% 离线验证转译逻辑。当未设置 `NMD_YOG_EXTRACT` 时，CI 自动跳过外部抽取步骤并强制运行 `yog_mock` 夹具测试与已入库 JSON 资产门禁。
2. **来源与许可边界**：YOG 数据仅作研发期机制原型与参数结构参考；所有正式入库资产（`aux_skills.json`、`status_skills.json`、`status_skill_modifiers.json`）均由 `NoMoreDay` 自行重映射命名、本地化文案、数值平衡与自研 VFX，不包含受版权保护的原始素材或文本。
3. **只读构建门禁（接入 [`build.bat`](file:///D:/PRJ/NoMoreDay/build.bat#L287-L322)）**：
   - `build.bat check` 阶段调用 `python scripts\gen_modifier_runtime.py --check`（**纯只读校验，严禁写 `.bin`**）与 `python scripts\validate_json.py`；
   - `validate_json.py` 扩展支持 `schema_version` 2 与 3，按**表域命名空间**校验 ID 唯一性（`1000..2999` / `3000..3999` 不与 `runes.json`/`materials.json` 冲突），校验所有 `modifier_record_ids` / `cast_skill_id` / `on_*_skill_id` / `status_skill_ids` 引用闭合，阻断任何残留 `todo_manual_map`，并校验 `STAT_CONVERT_*` 严格无环。

### 5.2 核心 JSON Schema 示例（v2.1 统一口径）

#### 1. `assets/data/aux_skills.json`（`1000..2999`，映射 `charge_count -> max_charges`）
```json
{
  "schema_version": 1,
  "skills": [
    {
      "id": 1005,
      "name_key": "陨石爆弹",
      "desc_key": "召唤陨石砸击目标点，落地引发炼狱爆裂并留下燃烧地表。",
      "execution_mode": "DataDriven",
      "tags": ["Fire", "Area", "Spell", "Hit"],
      "mana_cost": 18.0,
      "cooldown": 2.5,
      "charge_count": 1,
      "icon_id": 1005,
      "delivery": {
        "kind": "Skyfall",
        "radius": 110.0,
        "delay": 0.45,
        "wave_count": 1,
        "damage_mult": 2.2,
        "per_level_damage_mult": 0.2,
        "on_arrive_skill_id": 2001,
        "vfx_id": "vfx_meteor_fall"
      }
    },
    {
      "id": 2001,
      "name_key": "炼狱爆裂",
      "execution_mode": "DataDriven",
      "tags": ["Fire", "Area", "Spell", "Hit", "SecondaryHit"],
      "mana_cost": 0.0,
      "cooldown": 0.0,
      "delivery": {
        "kind": "Nova",
        "radius": 180.0,
        "damage_mult": 1.5,
        "ailment": "Ignite",
        "ailment_stacks": 1,
        "on_expire_skill_id": 2002,
        "vfx_id": "vfx_fire_nova_small"
      }
    }
  ]
}
```

#### 2. `assets/data/status_skills.json`（`3000..3999`，`InterceptLethal` 强制使用哨值隔离）
```json
{
  "schema_version": 1,
  "status_skills": [
    {
      "id": 3003,
      "key": "status_fortress_stance",
      "name_key": "移动堡垒",
      "category": "EquipmentAffix",
      "is_debuff": false,
      "default_duration": 2.5,
      "max_stacks": 5,
      "stack_policy": "RefreshOnly",
      "modifier_record_ids": [5003003],
      "triggers": [],
      "mechanisms": [
        {
          "mechanism_id": 300301,
          "kind": "StanceAccumulator",
          "require_stationary": true,
          "interval": 1.0,
          "decay_delay": 2.0,
          "max_stacks": 5,
          "target_status_skill_id": 3003
        }
      ]
    },
    {
      "id": 3004,
      "key": "status_phoenix_rebirth",
      "name_key": "凤凰涅槃",
      "category": "EquipmentAffix",
      "is_debuff": false,
      "default_duration": -1.0,
      "max_stacks": 1,
      "triggers": [
        {
          "rule_id": 9004,
          "listen_event": "None",
          "action": "InterceptLethal",
          "internal_cooldown": 120.0,
          "restore_hp_pct": 0.50,
          "cast_skill_id": 2003,
          "target_mode": "Self"
        }
      ]
    }
  ]
}
```
> 注：加载器与 `TriggerRule` 构造层将 `"action": "InterceptLethal"` 统一强制绑定至 `CombatEventType::Count` 哨值（JSON 写 `"None"` 或省略 `listen_event` 均等价处理；显式写 `"OnTakeDamage"` 将被校验门禁拒绝）。

#### 3. UMR v3 记录示例（`assets/data/modifier_v2/status_skill_modifiers.json`）
```json
{
  "schema_version": 3,
  "domain": "status_skill",
  "records": [
    {
      "id": 5003003,
      "priority": 100,
      "filters": { "required_status_skill_id": 3003 },
      "ops": [
        { "opcode": "ADD_STAT_PERCENT_ADD", "flags": ["ScaleByStatusStacks"], "target": "Armor", "source_u32": 3003, "param_f32": 0.10 },
        { "opcode": "ADD_STAT_FLAT", "flags": ["ScaleByStatusStacks"], "target": "ResistAll", "source_u32": 3003, "param_f32": 10.0 }
      ]
    },
    {
      "id": 5003005,
      "priority": 200,
      "filters": { "required_status_skill_id": 3005 },
      "ops": [
        { "opcode": "DYNAMIC_SCALE_STAT_PERCENT_ADD", "flags": ["ScaleByDynamicSource"], "target": "PhysicalDamage", "source": "MissingHpPercent", "param_f32": 0.01 },
        { "opcode": "STAT_CONVERT_TO_FLAT", "target": "PhysicalDamage", "source": "Dexterity", "param_f32": 1.0 }
      ]
    }
  ]
}
```

---

## 6. 首批 YOG 基底包（`10 + 3 + 6` 全链路闭环清单）

### 6.1 10 个主动投递原型（`1001..1010`）与 3 个派生子技能（`2001..2003`）

| `NoMoreDay` ID | 技能名 | 类别 | YOG 参考原型 | `DataDrivenDeliveryKind` 与关键参数 |
| :---: | :--- | :---: | :--- | :--- |
| **`1001`** | 多重散射箭 | 主动 | `survivorArrowStrike` | `Projectile`（`count=5`, `spread_deg=35`, `pierce_count=0`） |
| **`1002`** | 弹射穿透箭 | 主动 | `rougeRangedAttack` | `Projectile`（`pierce_count=2`, `wall_bounce_count=2`, `enemy_chain_bounce_count=2`） |
| **`1003`** | 扇形环刃 | 主动 | `survivorChakramMissile` | `Boomerang`（`count=3`, `spread_deg=45`, `hover_duration=0.25s`, 折返全穿） |
| **`1004`** | 连锁闪电 | 主动 | `roguelightingFork` | `Chain`（`ChainBranchDeliverySystem`: `chain_jumps=5`, `chain_range=220`, `chain_falloff=0.15`, `ailment=Shock`） |
| **`1005`** | 陨石爆弹 | 主动 | `fireBallBounce` | `Skyfall`（`delay=0.45s`）→ `on_arrive_skill_id: 2001` |
| **`1006`** | 天雷轰顶 | 主动 | `roguegodThunder` | `Skyfall`（`wave_count=4`, `wave_interval=0.2s`, `spread_radius=160`） |
| **`1007`** | 极寒冰雨 | 主动 | `survivorBingYu` | `GroundField`（`duration=4.0s`, `tick_interval=0.4s`, `radius=150`, `ailment=Chill`） |
| **`1008`** | 环绕雷球 | 主动 | `survivorBallLightning` | `Orbit`（`count=3`, `orbit_radius=80`, `angular_velocity=180`） |
| **`1009`** | 烈焰光束 | 主动 | `survivorLaser` | `Beam`（`duration=3.0s`, `tick_interval=0.2s`, `turn_rate=240`） |
| **`1010`** | 熔岩火柱 | 主动 | `survivorFirePillar` | `Nova`（半径爆发）+ `on_arrive_skill_id: 2002` |
| **`2001`** | 炼狱爆裂 | 派生 | `fireBallBounce` 子环 | `Nova`（`radius=180`, `damage_mult=1.5`, `ailment=Ignite`）→ `on_expire_skill_id: 2002` |
| **`2002`** | 燃烧地表 | 派生 | `survivorFirePillar` 留场 | `GroundField`（`duration=3.0s`, `tick_interval=0.5s`, `radius=120`, `ailment=Ignite`） |
| **`2003`** | 涅槃爆焰 | 派生 | 濒死反击火焰环 | `Nova`（`radius=240`, `damage_mult=2.5`, `ailment=Ignite`） |

### 6.2 6 个状态技能与 5 大能力主题闭环（`3001..3006`）

1. **主题一（事件触发派生）— `3001` 炼狱之触**：`OnCrit -> CastSkill 2001`；`ProcEngine` 位掩码命中 → `ProcBudgetManager` 放行后锁定 ICD → `DataDrivenSkillExecutor` 从 `BakedAuxProfileCache` 读取 `2001` 释放 `Nova` + `Ignite`。
2. **主题二（移动蓄能 + 层数消费触发）— `3002` 静电积蓄**：`OnMoveDistance` 全事件路由激活 → `ModifyStatusStacks(3002, +10)` 叠至 `100` 层 → 下次 `OnSkillHit` 满足 `required_status_skill_id=3002, required_min_stacks=100, consume_status_stacks=true` → 清零层数并经 `ChainBranchDeliverySystem` 释放 `1004` 连锁闪电。
3. **主题三（静止姿态 + 多属性层数缩放）— `3003` 移动堡垒**：`StanceAccumulator` 读 `MovementStanceComponent::stationaryTimer`，静止每秒叠 1 层（上限 5 层），置 `StatsDirty`，UMR v3 `ScaleByStatusStacks` 一次性准确放大 `Armor (+10%/层)` 与 `ResistAll (+10/层)`；移动超 `decay_delay` 清零并原子卸载。
4. **主题四（哨值隔离致死保护 + 持久化冷却）— `3004` 凤凰涅槃**（`status_phoenix_rebirth`）：`listen_event = Count` 隔离普通受击；仅在 `CombatSystem::EvaluateLethalProtection` 濒死时触发 `InterceptLethal`，保留 `1 HP`、回复 `50%` 最大生命、派生 `2003` 涅槃爆焰，并将 `120s` 冷却写入 `PersistentCooldownComponent`（脱穿装备与读档均不重置）。*（注：若后续新增寒冰屏障，将分配独立 ID `3007`，不与 `3004` 混用。）*
5. **主题五（Pass 2 动态算子 + 4Hz 阵营光环）— `3005` 狂战士之怒 + `3006` 闪避光环**：
   - `3005` 验证 Pass 2 单跳 `DYNAMIC_SCALE_STAT_PERCENT_ADD(MissingHpPercent)` 与 `STAT_CONVERT_TO_FLAT(Dexterity -> PhysicalDamage)` + `DynamicStatWatchComponent` 5Hz 同帧重算；
   - `3006` 验证 `AuraEmitter` 每 `0.25s` 通过 `SpatialHashGrid` 按阵营向友方施加 `duration=0.60s` 的光环子状态 `3008`（`is_aura_child=true`，`modifier_record_ids=[5003006]`），离开范围后自然过期并自动回退属性；`3008` 与 `3006` 永久本体分离，避免子状态过期时误删光环本体，`3007` 继续预留给寒冰屏障。

---

## 7. 对现有系统、存档、性能预算的影响与决策归档

### 7.1 影响评估与渐进兼容边界

| 影响域 | 改动点 | 兼容性与安全边界 |
| :--- | :--- | :--- |
| **UMR v3 与编译器** | `ModifierRuntimeTypes.hpp`、`ModifierContext.hpp`、`ModifierEvaluator.cpp`、`ModifierRuntimeRegistry.hpp/cpp`、`gen_modifier_runtime.py`（+ v2 shim）、`CMakeLists.txt`、`build.bat` | 升版至 `format_version = 3`（`64B/24B/64B/16B`）与 `modifier_runtime_v3.bin`；全仓消费端与 Python gate 同步切换；热路径新增 `EvaluateStatsInto` 实现属性求值零堆分配 |
| **`SkillRegistry` / `SkillDefs`** | `SkillData` 增 `DataDrivenSkillProfile`；`LoadAuxSkillsFromJson` 增量加载；`BakedAuxProfile` + `BakedAuxProfileCache` 实体组件 | `skills.json` 1..12 缺省 `HardcodedBehavior`，零改动；`Bake` 禁止对 `DataDriven` 置 `is_baked = true`；现有 5 主动槽位 UI/按键/存档完全复用 |
| **投递与战斗系统** | 新增 `ChainBranchDeliverySystem`；`SkyfallImpactComponent::leave_field_skill_id` 升 `uint32_t`；`Projectile` 增反弹/钩子/深度；`CombatSystem::EvaluateLethalProtection` | 技能 9/3 致死保护优先级排在通用 `InterceptLethal` 之前；`InterceptLethal` 哨值隔离普通 `OnTakeDamage` |
| **Buff、机制与能力装配** | `SkillStatusComponent`、`PassiveMechanismSystem`、`CapabilityAssembler::ProcessDirtyEntities`、`Affix`/`SetBonus`/`StarNode::status_skill_ids` | 旧 `ActiveEffectsComponent` 与 `AilmentEngine` 保持原位只读联合展示；`CapabilityAssembler` 在 `AttributePipeline::Calculate` 之前独立执行 |
| **存档系统（Persistence）** | `SaveData.hpp` 增加 `persistent_cooldowns` 与 `timed_skill_statuses`；`ItemPersistenceCodec` 兼容词缀 `status_skill_ids` | 读档按 5 步顺序回填并 `Rebuild`；旧 v4 存档 100% 向前兼容 |

### 7.2 性能预算、可失败基准与全局回退开关

- **热路径零堆分配边界**：所有新增组件/缓冲（`SkillStatusComponent[32]`、`TriggerRuleComponent[32]`、`ActiveMechanismComponent[16]`、`BakedAuxProfileCache[16]`、`PersistentCooldownComponent[16]`、`ProcEngine::pending_actions[8]`）及 `AttributePipeline` 新增 `EvaluateStatsInto(..., StatAccumBuffer&)` 均采用固定数组/栈上缓冲，零堆分配；既有 `ModifierDelta` 保留兼容技能烘焙与怪物适配器。
- **可失败性能基准规范（硬 `CHECK` 断言，禁止仅 `LOG_WARN`）**：
  - 新增 `tests/performance/SkillFrameworkV2Benchmark.cpp`（Release 配置构建，启用 Tracy `ZoneScopedN` 当 `NMD_ENABLE_TRACY=ON`），构建固定夹具：**1000 个同屏怪物 + 满配传奇词缀玩家（4 个光环 + 3001..3006 激活）**，10 帧预热 + 300 帧采样。
  - 硬断言：`CHECK(framework_frame_mean_ms < 0.15)`（`ProcEngine` + `PassiveMechanismSystem` + `SkillStatusService::Tick` 合计均值）；`CHECK(attr_pipeline_ratio <= 1.15)`（v3 两阶段对比基线组单帧耗时比值 `<= 1.15`）。
- **全局回退开关与 `source_prebaked` 守卫**：新增 `SkillFrameworkConfig::capability_system_enabled`（默认 `true`，暴露测试开关接口）；关闭时跳过 `CapabilityAssembler`、`PassiveMechanismSystem` 与 `DataDrivenSkillExecutor` 路由，瞬时回退至剑修 12 技能垂直切片；新增回归测试验证 `StatsSystem` `source_prebaked` 下绝无重复加乘。

### 7.3 可观测验收标准

1. **UMR v3 与只读门禁**：`static_assert` 锁定 `64B/24B/64B/16B` ABI；构造 `Dex -> Phys -> Dex` 成环夹具，**Python 生成器/构建门禁（`gen_modifier_runtime.py`）必须拒绝并输出环路径**；`Dex -> Phys -> Str` 校验 Pass 2 单跳快照确定性；`build.bat check` 对已存在产物只读校验、不覆盖已生成文件，干净检出缺失 `.bin` 时由 `--ensure` 按需确定性生成后再校验。
2. **双轨与 `10 + 3 + 6` 基底包（含光环子状态 `3008`）**：5 槽位装配 `1001..1010` 均可施法、冷却、耗蓝并触发投递与 VFX 事件；`2001..2003`、`3001..3006` 与 `3006` 派生的光环子状态 `3008` 全部跑通集成测试；19 种已发射事件真实触发，其余 10 种合成单测覆盖。
3. **安全、幂等与持久化**：`trigger_depth == 2` 强制阻断三层嵌套；`ProcBudgetManager` 拒绝时不写 ICD；普通 `OnTakeDamage` 绝不触发 `3004` 免死；连续 `Rebuild` 10 次与“脱穿装备”后属性/规则零重复且 `120s` 长 CD 跨脱穿与存档读档不归零；旧 v4 存档 100% 兼容。

### 7.4 已拍板决策记录与剩余低风险开放项

| 决策项 | 最终拍板结论 | 备注 |
| :--- | :--- | :--- |
| **Track B 定位与槽位归属** | 完整双轨：`1000..1999` 非专精主动技**复用现有 5 主动槽位（Q/W/E/R/RMB）自由替换**；`2000..2999` 派生子技能；`3000..3999` 状态技能 | 无需新建第 6 快捷槽 |
| **动态/条件属性与 Buff 架构** | **直接升版 UMR 至 v3，且 Buff 统一并入技能框架**（`SkillStatusComponent` + `status_skills.json`），取消 `buff_templates.json` 与 `DynamicStatBridge` | 一期保持旧 `ActiveEffectsComponent`/`AilmentEngine` 只读共存以保障 12 技能零回归 |
| **首批 YOG 基底包范围** | **`10 + 3 + 6`（+1 光环子状态）**：`10` 个 YOG 投递原型（`1001..1010`）+ `3` 个派生子技能（`2001..2003`）+ `6` 个状态技能（`3001..3006`，覆盖 `5` 大能力主题），以及 `3006` 的光环子状态 `3008`（`3007` 预留寒冰屏障） | 覆盖 8 种几何投递形态与核心触发/光环/致死/动态属性链路 |
| **后续工作流** | 评审报告修改项已同步落入 v2.1 设计与 v1.1 计划，待复审通过后依次推进 Phase 0 ~ Phase 4B | 实施计划见 [2026-12-16-skill-framework-v2-umr-v3-and-yog-base-plan.md](file:///D:/PRJ/NoMoreDay/docs/plans/2026-12-16-skill-framework-v2-umr-v3-and-yog-base-plan.md) |
| **剩余低风险开放项** | ① 后期是否将旧剑修 `BuffKind::QiBrand`/`FateMark`/`FreeCast` 逐步迁入 `SkillStatusComponent`；② `1001..1010` 在游戏内商店/掉落/任务 UI 中的投放排期；③ 10 个尚未发射的 `CombatEventType` 真实发射点接入排期 | 均不阻塞 Phase 0 ~ Phase 4B 主线实施 |
