# 技能框架 v2.0 实机玩法集成与全量内容接入设计文档（修订版）

- **状态**: 已修订（逐条闭环评审报告 `docs/reviews/2026-12-17-skill-v2-gameplay-integration-design-plan-review.md` 全部 27 项意见：B-01..B-04、H-01..H-12、M-01..M-08、L-01..L-03）
- **日期**: 2026-12-17
- **上位基线**:
  - `docs/designs/2026-12-16-non-spec-skill-extension-and-yog-integration-design.md`
  - `docs/reviews/2026-12-17-skill-framework-v2-implementation-review.md`
- **关联计划**: `docs/plans/2026-12-17-skill-v2-gameplay-integration-and-content-plan.md`

---

## 1. 背景、目标与非目标

### 1.1 上阶段基线与待闭环断层

上个提交已收口 Track A（`1..99` 剑修专精技）、Track B（`1000..1999` 通用主动技、`2000..2999` 派生子技、`3000..3999` 状态技能）、UMR v3 运行时（`OpCode 50..54`、`EvaluateStatsInto` 零堆求值）、`StatusSkillRegistry` 与 `CapabilityAssembler`。经源码与资产权威核对，从“框架与单测可用”推进至“玩家实机可玩闭环”仍需按 5 个阶段解决以下断层：

1. **Stage 1 — UI 视图模型、装配边界与专精槽契约（闭环 B-01 / H-07 / H-10 / M-04）**：
   - `SkillRegistry::Get().GetAllSkills()` 混合返回 `1..99`、`1001..1010` 与 `2001..2003`；`src/game/application/ui/OverlayController.cpp:384-438`、`src/game/application/ui/UISkillHub.cpp:231,526` 直接按全量列表构建网格、分页与悬停索引，`src/game/application/ui/GameUiHost.cpp:1006-1012` 为 `2001..2003` 尝试注册图标导致日志刷屏。
   - `src/game/application/ui/GameUiCommandHandler_SkillAstrolabe.cpp` 缺乏基于真实字段 `SkillData::execution_mode`（`src/game/foundation/data/SkillRegistry.hpp:25`，枚举 `SkillExecutionMode` 定义于 `src/game/foundation/components/SkillDefs.hpp:626-629`）和 `!IsDerivedSubSkill(skill.id)` 的硬校验；且需保留 `SkillSpecializationBaker::BakeDataDriven`（`src/game/systems/skill/SkillSpecializationBaker.cpp:365-402`，已有 `tests/unit/DataDrivenExecutorTests.cpp:402,445,563` 覆盖）允许 `1000..1999` 进入 `specialized_slots` 享受 `bonus_levels` 加成的既有能力。
2. **Stage 2 — VFX 路由、预算解耦与稳定基线加固（闭环 H-01 / H-08 / L-02）**：
   - 当前工作区 `bin/NoMoreDayTests.exe` 中 `VFXTierMatrixIntegrationTest`（1 case / 38 assertions）与 `ReleaseGateIntegrationTest`（1 case / 482 assertions，`vram_proxy_delta_bytes=0`）及 `*Integration*`（204 cases / 7818 assertions）均已通过，**取消旧稿“常驻 CI 双红灯”前提**，收敛为前置 **Task 2.0（洁净 `RelWithDebInfo` 构建基线复核 + 防御性加固）**。
   - 核心渲染断层为：`src/engine/render/GPUSkillEffectSystem.hpp/.cpp` 的 `kSkillCaps` / `kTriggerCaps` / `m_skillFrameCounts` 硬编码 `10` 槽位，`ResolveSkillCap` 对 `skillId >= 10` 返回 `0` 吞掉 `1000..2999` 全部事件；`GPUSkillEffectSystem.cpp:442-445` 拦截 `event.skillId == 0u` 导致旧稿 `(vfxIdHash == 0 && skillId == 0)` 兜底不可达；`SkillVfxRecipeSelector` 从未消费 `SkillVfxEvent::vfxIdHash`（`src/engine/render/SkillVfxEvent.hpp:77`，`SkillSystem.cpp:334` 已写入）；`SkillVfxEvent` 缺少 `radius` / `duration`；尚未加载 `assets/data/vfx/aux_skills_v3.json`。
3. **Stage 3 — 30 种 `CombatEventType` 生产发射与动态阈值监听（闭环 H-02 / H-03 / H-04 / M-05）**：
   - `src/game/contracts/CombatEvents.hpp` 现有 29 种 `CombatEventType` 中 19 种已在生产发射、10 种无生产发射点；同时为支持剑修剑意与通用资源获取触发，新增第 30 种通用事件 `CombatEventType::OnResourceGained`（取代旧稿不存在的剑意专用事件名）。
   - `OnStun` 明确保留防御语义（`evt.source = stunnedTarget`、`evt.target = stunner`，与 `src/game/systems/skill/ProcEngine.cpp:393-398` 的 `isDefensiveEvent` 一致）；攻击方“击晕敌人时触发”统一监听 `OnApplyAilment` 并过滤 `AilmentType::Stun`。
   - `CapabilityAssembler::RefreshDynamicStatWatch`（`src/game/systems/skill/CapabilityAssembler.cpp:777-836`）目前仅扫描 UMR 条件，需扩展扫描 `SkillStatusComponent` / `TriggerRuleComponent` 的 `OnLowHealth` / `OnFullHealth` 监听需求，并在 HP 变化同步出口执行边沿 + 迟滞判断。
4. **Stage 4 — 传奇生产闭环、星盘/符文之语能力接入与 Tooltip（闭环 B-02 / B-03 / H-05 / H-06 / H-11 / H-12 / M-02 / M-06 / L-03）**：
   - `assets/data/legendary_affixes.json` 共 50 条（`type: 1001..1030` 常规 30 条 + `1101..1120` 剑修 20 条），当前缺少 `ItemFactory` 生产生成与掉落/融合保留路径，缺少 `status_skill_ids` 与 `descriptionTemplate` 读取链路。
   - 星盘运行时权威数据源是 `assets/data/profession_talents.json`（`src/game/foundation/data/AstrolabeConstants.hpp:46` 的 `TALENT_DATA_PATH`），不是 `assets/data/astrolabe.json`（后者仅用于 `tests/performance/StatsBenchmark.cpp:22`）。
   - `RunewordSystem`（`src/game/systems/item/RunewordSystem.hpp:16-47`）尚无 `status_skill_ids` 字段与注入链路，且符文物品 ID（`3001..3033`）与状态技能 ID（`3000..3999`）必须严格命名空间隔离。
   - `CapabilityAssembler.cpp:45`（`kMaxStatusIds = 64`）与 `SkillStatusComponent`（`kMaxStatuses = 32`）需建立确定性溢出裁剪优先级与告警。
5. **Stage 5 — 生产获取/经济闭环、装备赋技与双层存档兼容（闭环 B-04 / H-09 / M-03 / M-07 / M-08）**：
   - 保持 `CURRENT_CHARACTER_SAVE_VERSION = 4`（`src/game/foundation/data/SaveData.hpp:17`）以兼容 `src/game/application/persistence/SaveManager.cpp:842-846,878-880` 的严格版本检查，以可选 JSON 字段新增 `unlocked_aux_skills`。
   - 严守 `static_assert(sizeof(ItemInstance) == 192)`（`src/game/systems/item/storage/ItemStorageTypes.hpp:155`），将 `granted_active_skill_id` 放入冷侧表 `ItemSideTableData`（`:162-192`），并将 `ITEM_STORE_BINARY_VERSION` 从 `3` 升至 `4`（保持 `ITEM_STORE_MIN_READABLE_VERSION = 2`）。
   - 建立城镇技能训练师商店 + 精英/首领掉落池 + 装备赋技 + 训练场临时试用完整闭环。

### 1.2 非目标（Out of Scope）

- 不涉及与技能框架无关的个人工具或 IDE 配置文件修改与清理（已从本方案彻底移除，闭环 M-08）。
- 不新增 RenderGraph Pass，不修改 UMR v3 二进制 `64/24/64/16B` ABI，不放宽 B3（P2 AD-8）禁止无 Fence 超时销毁 GPU 资源的约束。
- 不新增冗余的 `CapabilityDirty` 生产者——经核实 `CapabilityAssembler::ProcessDirtyEntities`（`src/game/systems/skill/CapabilityAssembler.cpp:993-1072`）每帧已通过 `ComputeSignature` 与 `CapabilitySignatureComponent` 自动检测装备与星盘变化并重建。
- Stage 4A 核心 DoD 限定为 **38 条**传奇词缀（快轨 5 条 + Batch 1 25 条 + Batch 2 8 条）；**Batch 3 的 12 条**全局规则/专精技能形态改写词缀单列为 **Stage 4B 独立演进**，不计入 Stage 4A DoD。

---

## 2. 三张权威数据与事件映射表

### 2.1 表 1：既有 `assets/data/status_skills.json`（`3001..3008`）权威映射表（闭环 B-03）

| Status ID | 字符串 ID | JSON 实装机制（以 `assets/data/status_skills.json` 为准） | 权威绑定归属 |
| :--- | :--- | :--- | :--- |
| `3001` | `status_infernal_touch` | `OnCrit` 触发释放派生子技 `2001`（炼狱火球爆炸） | 传奇词缀 `1001` (`leg_infernal_touch` 炼狱之触) |
| `3002` | `status_static_charge` | `OnMoveDistance` 充能（+10/步至 100 层），`OnSkillHit` 消耗并释放 `1004`（连锁闪电） | 传奇词缀 `1007` (`leg_static_charge` 静电积蓄) |
| `3003` | `status_fortress_stance` | `StanceAccumulator` 静止叠层，挂载 `5003003`（护甲与全抗加成） | 传奇词缀 `1029` (`leg_fortress` 移动堡垒) |
| `3004` | `status_phoenix_rebirth` | `InterceptLethal`（`listen_event=None`），120s 冷却，免死回血 50% 并释放 `2003` | 传奇词缀 `1009` (`leg_phoenix_rebirth` 凤凰涅槃) |
| `3005` | `status_berserker_rage` | 常驻挂载 `5003005`（按已损生命百分比动态缩放伤害） | 传奇词缀 `1012` (`leg_berserker_rage` 狂战士之怒) |
| `3006` | `status_dodge_aura` | `AuraEmitter`（半径 250），周期向范围内友军分发 `3008` | 星盘 Core 节点 `1032` 御剑御风（`assets/data/profession_talents.json`）及高阶闪避符文之语 |
| `3007` | *(保留空槽)* | 显式历史预留，不回收不复用，避免配置与存档 ID 漂移 | 预留位 |
| `3008` | `status_dodge_aura_child` | `is_aura_child: true`，0.6s 持续，挂载 `5003006` | 仅由 `3006` 光环动态分发，**严禁直接配置于装备/星盘/符文** |

> 显式修订说明：已彻底删除原草案中不存在的幻影词缀；映射表严格以 `assets/data/status_skills.json` 实际 ID/名称为准，禁止按序号推断。

### 2.2 表 2：全量 50 条传奇词缀 Manifest（1:1 对齐 `assets/data/legendary_affixes.json` 与 `设计文档/legendary_affixes.md`，闭环 B-03 / M-02 / L-03）

> **口径对齐（L-03）**：`assets/data/legendary_affixes.json` 常规词缀 `type` 为 `1001..1030`（对应 `设计文档/legendary_affixes.md` 草案编号 `1..30`），剑修职业词缀 `type` 为 `1101..1120`（对应草案编号 `101..120`）。合计 **50 条** = **Stage 4A 核心 DoD 38 条**（快轨 5 + Batch 1 25 + Batch 2 8）+ **Stage 4B 独立演进 12 条**（Batch 3）。`leg_endless_flow`（`1101`）保留现有 `"modifierRecordIds": [1001001]`。

#### A. 常规词缀（`type: 1001..1030`，共 30 条）

| Type | Affix ID | 名称 | 归属阶段 | Status / 派生技 | 触发事件、效果机制、冷却与叠层上限 | 验收要点 |
| :--- | :--- | :--- | :--- | :--- | :--- | :--- |
| `1001` | `leg_infernal_touch` | 炼狱之触 | 4A-快轨 | `3001` / `2001` | `OnCrit` 触发火焰爆炸（150% 火焰伤害+点燃），内建防重入冷却 0.25s，单层 | 暴击生成 `2001` 爆炸并挂点燃，非暴击不触发 |
| `1002` | `leg_absolute_zero` | 绝对零度 | 4A-Batch1 | `3010` | `OnDealDamage`（冰霜标签）15% 概率施加 1.5s 冻结（Boss 降级为减速），CD 0s，单层 | 冰伤命中触发冻结，对 Boss 仅施加减速 |
| `1003` | `leg_thunderlord` | 雷霆领主 | 4A-Batch1 | `3011` / `2004` | `OnDealDamage`（闪电标签）25% 概率触发派生链电 `2004` 弹射 3 次，每跳增伤 20%，CD 0.3s | 雷伤命中产生 3 跳链电，伤害逐跳递增 20% |
| `1004` | `leg_void_gaze` | 虚空凝视 | 4A-Batch1 | `3012` | `OnDealDamage`（暗影/虚空）给目标挂易伤 +10%，持续 4s，最高 3 层 | 连续命中叠至 3 层易伤（+30%），4s 无刷新衰减 |
| `1005` | `leg_burning_steps` | 烈焰步 | 4A-Batch1 | `3013` / `2005` | `OnMoveDistance`（每 1.5m）在路径生成 `2005` 火焰区域（3s，100% 火伤/s），CD 0.25s | 持续移动留火痕，静止不生成，区域 3s 消散 |
| `1006` | `leg_frozen_heart` | 冰封之心 | 4A-Batch1 | `3014` / `2006` | `OnTakeDamage` 20% 概率释放 `2006` 冰霜新星冻结周围 1s，CD 1.0s | 受击触发冰星冻结近身敌人，冷却期内不连发 |
| `1007` | `leg_static_charge` | 静电积蓄 | 4A-快轨 | `3002` / `1004` | `OnMoveDistance` 充能至 100 层；`OnSkillHit` 消耗满层释放 `1004` 连锁闪电（800% 雷伤） | 移动至 100 层后下次命中释放闪电链并清零层数 |
| `1008` | `leg_shadow_clone` | 影分身 | **4B-Batch3** | `3050` | `OnDash` 原地召唤持续 3s 的分身实体模仿上一个施放技能（30% 伤害），CD 3.0s，上限 1 个 | 冲刺后生成分身复刻上一技能且伤害系数为 0.3 |
| `1009` | `leg_phoenix_rebirth` | 凤凰涅槃 | 4A-快轨 | `3004` / `2003` | `InterceptLethal` 免死并回复 50% 生命，释放 `2003` 火焰爆发，CD 120s（持久化保留） | 致命伤免死回血 50% 并引爆，120s CD 读档不重置 |
| `1010` | `leg_elemental_harmony` | 元素谐振 | 4A-Batch2 | `3040` | `OnSkillCast` 记录施放元素，赋予其他元素总增 +50%，持续 5s，同元素不自增 | 火技能后冰/雷伤害 +50% 持续 5s，火伤不受益 |
| `1011` | `leg_vampiric_thirst` | 鲜血渴求 | 4A-Batch1 | `3015` | 常驻 UMR：生命自然回复归 0，生命偷取效果总增 +100%，单层 | 面板生命回复=0，吸血量翻倍，卸装恢复 |
| `1012` | `leg_berserker_rage` | 狂战士之怒 | 4A-快轨 | `3005` | 常驻 UMR `5003005`：每损失 1% 生命值，造成伤害提高 1%（动态缩放） | 50% HP 时伤害 +50%，满血时 +0% |
| `1013` | `leg_glass_cannon` | 玻璃大炮 | 4A-Batch1 | `3016` | 常驻 UMR：造成伤害 +50%，受到伤害 +25%，单层 | 攻防双向修饰符均准确体现在伤害管线 |
| `1014` | `leg_titans_grip` | 泰坦之握 | **4B-Batch3** | `3051` | 装备规则钩子：允许单手槽位装备双手武器，全局攻速 -20%，单层 | 单手槽可合法穿戴双手武器且攻速降 20%，卸装校验合法性 |
| `1015` | `leg_sure_strikes` | 必中之刃 | 4A-Batch2 | `3041` | 战斗标志规则：攻击必中无法被闪避，但暴击率强制锁定 0%，单层 | 高闪避目标 100% 命中且 100 次攻击 0 暴击 |
| `1016` | `leg_momentum` | 动能积累 | 4A-Batch1 | `3017` | `OnMoveDistance`（每 1m）叠 1 层（+5% 下次攻击伤害，上限 40 层=+200%），停步 2s 失效，命中清零 | 移动 10m 叠加 +50%，攻击命中后消耗，停步 2s 归零 |
| `1017` | `leg_echo` | 回响 | **4B-Batch3** | `3052` | `OnSkillCast`（非回响源）15% 概率免费重放一次（不耗蓝不进 CD，depth 守卫防递归），CD 0.2s | 施法触发 1 次免费重放且不产生二次回响递归 |
| `1018` | `leg_executioner` | 处决者 | 4A-Batch2 | `3042` | 伤害条件规则：目标生命值 `< 20%` 时攻击必定暴击，单层 | 目标 19% HP 时必定暴击，25% HP 按原暴击率结算 |
| `1019` | `leg_blood_magic` | 鲜血魔法 | **4B-Batch3** | `3053` | 资源消费管线覆写：技能法力消耗转为扣除等量生命值的 50%（低血防自杀下限保护），单层 | 施法不扣蓝而扣 50% 等量生命，蓝量为 0 仍可施放 |
| `1020` | `leg_mana_shield` | 法力护盾 | **4B-Batch3** | `3054` | 伤害吸收管线覆写：30% 受到伤害优先转由法力吸收（1 法力吸收 2 伤害），法力耗尽回退扣血 | 受 100 伤时扣 15 法力 + 70 生命；蓝不足按剩余蓝折算 |
| `1021` | `leg_thornmail` | 荆棘板甲 | 4A-Batch1 | `3018` | 常驻 UMR 动态转换：获得等同于护甲值 200% 的荆棘反伤（OpCode 50/52），单层 | 护甲 500 时面板荆棘 +1000，随护甲动态更新 |
| `1022` | `leg_unstoppable` | 势不可挡 | 4A-Batch1 | `3019` | 常驻 UMR+异常过滤：免疫眩晕/冰冻/减速，移速上限钳制在 120%，单层 | 施加眩晕/冰冻/减速全部被免疫，移速加速不超 120% |
| `1023` | `leg_goldskin` | 黄金之肤 | 4A-Batch1 | `3020` | 常驻金币掉率翻倍 + `OnGoldPickup` 获得 `amount * 1%` 护盾持续 5s（上限封顶） | 拾取 1000 金币获得 10 护盾持续 5s |
| `1024` | `leg_scavenger` | 拾荒者 | 4A-Batch2 | `3043` | 拾取范围规则：自动吸附拾取周围 10m 内材料与金币，单层 | 10m 内掉落金币/材料自动进入吸附拾取流程 |
| `1025` | `leg_phase_walk` | 相位行者 | 4A-Batch1 | `3021` | `OnDash` 赋予 0.5s 无敌状态，CD 0.5s，单层 | 冲刺后 0.5s 内承伤免疫，超时恢复正常受击 |
| `1026` | `leg_giant_slayer` | 巨人杀手 | 4A-Batch1 | `3022` | 常驻条件 UMR：对精英/首领伤害 +25%，受其伤害 -15%，单层 | 对普通怪无加成，对精英/Boss 攻防加成均生效 |
| `1027` | `leg_greed` | 贪婪 | 4A-Batch2 | `3044` | 动态金币缩放规则：按库存金币对数每单位 +0.01% 伤害，上限 +50%，单层 | 金币增长伤害平滑递增，极高金币下严格封顶 +50% |
| `1028` | `leg_second_wind` | 重整旗鼓 | 4A-Batch1 | `3023` | `OnUsePotion` 立即缩短全部技能剩余冷却 5s，内建 CD 30s，单层 | 喝药后技能 CD 减 5s，30s 内再次喝药不重复缩减 |
| `1029` | `leg_fortress` | 移动堡垒 | 4A-快轨 | `3003` | `StanceAccumulator` 静止每秒叠 +10% 护甲与全抗（上限 5 层=+50%），移动后 2s 内衰减 | 静止 5s 达 +50% 护甲/全抗，移动后 2s 归零 |
| `1030` | `leg_grandmaster` | 一代宗师 | **4B-Batch3** | `3055` | 装备唯一性规则放宽 +1 传奇位 + 常驻全属性 +15%，单层 | 全属性 +15%，且可额外穿戴 1 件唯一传奇装备 |

#### B. 剑修职业限定词缀（`type: 1101..1120`，共 20 条）

| Type | Affix ID | 名称 | 归属阶段 | Status / 派生技 | 触发事件、效果机制、冷却与叠层上限 | 验收要点 |
| :--- | :--- | :--- | :--- | :--- | :--- | :--- |
| `1101` | `leg_endless_flow` | 无尽剑流 | 4A-Batch1 | `3024`（保留 `modifierRecordIds:[1001001]`） | 常驻 UMR：剑意层数不随时间衰减，但最大剑意上限 -30%，单层 | 脱战长时间剑意不掉层，最大剑意上限按 -30% 生效 |
| `1102` | `leg_blade_resonance` | 剑气共鸣 | 4A-Batch1 | `3025` / `2007` | `OnResourceConsumed`（剑意）释放 `2007` 物理冲击波，造成 `[消耗层数×100%]` 物理伤害，CD 0.2s | 消耗 3 层剑意触发 300% 物理冲击波；消耗法力不触发 |
| `1103` | `leg_phantom_edge` | 幻影锋刃 | 4A-Batch1 | `3026` | `OnSkillCast`（非剑意技能）20% 概率获得 1 层剑意（发射 `OnResourceGained`），CD 0.1s | 非剑意技能触发剑意回复；剑意技能不自激触发 |
| `1104` | `leg_sword_heart` | 剑心通明 | 4A-Batch1 | `3027` | 常驻 UMR 动态缩放（OpCode 52）：每 100 点智力使最大剑意上限 +1，单层 | 智力 250 时剑意上限 +2，卸装恢复原上限 |
| `1105` | `leg_qi_infusion` | 真气灌注 | 4A-Batch1 | `3028` | 常驻 UMR 按剑意层数缩放：每层剑意提供 +3% 攻击速度与施法速度 | 5 层剑意提供 +15% 攻速/施速，剑意消耗后即时回落 |
| `1106` | `leg_heavenly_strike` | 天雷剑引 | 4A-Batch1 | `3029` / `2008` | `OnResourceGained`（剑意达满层时）召唤 `2008` 落雷攻击最近敌人（500% 攻击力），CD 3.0s | 剑意达到上限触发落雷；3s CD 内再满层不重复触发 |
| `1107` | `leg_blade_barrier` | 护体剑罡 | 4A-Batch1 | `3030` | 常驻 UMR 按剑意层数缩放：每层剑意提供 1.5% 伤害减免 | 10 层剑意减伤 15%，随层数增减实时更新 |
| `1108` | `leg_spirit_sword` | 元神御剑 | 4A-Batch2 | `3045` | 剑意技能主属性缩放源切换：改为基于精神（无精神则基于智力）替代力量，单层 | 高智低力角色剑意技能伤害显著高于力量基线 |
| `1109` | `leg_sword_domain` | 绝剑领域 | 4A-Batch1 | `3031` / `2009` | `OnKill`（满剑意状态下）在地面生成 `2009` 剑气领域（持续 5s，每秒 200% 武器伤害），CD 1.0s | 满剑意击杀生成 5s 伤害区域；非满剑意击杀不生成 |
| `1110` | `leg_formless_blade` | 无形之刃 | 4A-Batch2 | `3046` | 剑意消费判定钩子：消耗剑意的技能有 35% 概率免除本次剑意消耗，单层 | 多次施放剑意技能统计免耗率符合 35% 预期 |
| `1111` | `leg_lifestone` | 生命之石 | 4A-Batch1 | `3032` | `OnUsePotion`（生命药水）同步回复 30% 最大法力值与 30% 最大剑意（发射 `OnResourceGained`），CD 0s | 喝红药同步回蓝并加剑意；满蓝满剑意不溢出 |
| `1112` | `leg_rending_storm` | 裂空风暴 | **4B-Batch3** | `3056` | 专精技变形：【裂空斩】改为 360° 全向释放剑气，总伤害系数 -25%，单层 | 裂空斩命中身后敌人且单发伤害为原值 75% |
| `1113` | `leg_flowing_river` | 川流不息 | **4B-Batch3** | `3057` | 专精技变形：【流云刺】冷却归 0，改为每次施放消耗 1 层剑意，单层 | 有剑意时可连续施放无 CD，0 剑意时无法施放 |
| `1114` | `leg_infinite_formation` | 万剑归宗 | **4B-Batch3** | `3058` | 专精技变形：【灵剑决】取消持续时间改为持续开启，每秒消耗 10 点法力（发射 `OnManaSpent`） | 灵剑无限持续直至主动关闭或法力耗尽自动关闭 |
| `1115` | `leg_boomerang_galaxy` | 星河回旋 | **4B-Batch3** | `3059` | 专精技变形：【飞刃回旋】折返阶段分裂为 3 枚小型飞刃投射物，单层 | 回旋折返点稳定生成 3 枚子投射物并命中路径目标 |
| `1116` | `leg_shadow_dash` | 幽影闪 | **4B-Batch3** | `3060` | 专精技变形：【幻影闪】移除冷却，改为消耗 20% 最大法力值（发射 `OnManaSpent`），单层 | 蓝量足够可连续施放无 CD，蓝量 <20% 被阻止 |
| `1117` | `leg_sword_god` | 剑神降世 | 4A-Batch1 | `3033` | 常驻 UMR：所有【剑系】技能等级 +2，单层 | 装备后全部剑系技能有效等级 +2，卸装 -2 |
| `1118` | `leg_mind_pierce` | 心剑穿刺 | 4A-Batch2 | `3047` | 技能标签穿透规则：【心剑】攻击无视目标 50% 护甲与抗性，单层 | 心剑对高甲高抗目标伤害按 50% 穿透计算，其他技能不受益 |
| `1119` | `leg_blade_storm_ward` | 剑刃风暴 | 4A-Batch1 | `3034` / `2010` | 状态激活周期触发：【剑气护体】激活期间每秒释放 `2010` 对周围造成 100% 武器伤害，tick 1.0s | 剑气护体激活期间每秒造成范围伤害，护体结束立即停止 |
| `1120` | `leg_whirlwind` | 旋风斩 | **4B-Batch3** | `3061` | 移动自动斩击变形：手持剑类武器移动时按攻速周期自动斩击周围敌人，移速 -30%，单层 | 持剑移动自动出斩且移速降 30%；静止或非剑武器不触发 |

### 2.3 表 3：全量 30 种 `CombatEventType` 生产发射矩阵（29 既有 + 1 新增 `OnResourceGained`，闭环 H-02 / H-03 / H-04 / M-05 / L-01）

> `OnStun` 保留防御语义（`evt.source = 被晕者`、`evt.target = 施晕者`），与 `src/game/systems/skill/ProcEngine.cpp:393-398` `isDefensiveEvent` 一致；攻击方“击晕敌人时触发”统一监听 `OnApplyAilment` + `AilmentType::Stun`。30/30 覆盖率以本矩阵生产发射点与正向/负向集成断言为准。

| # | `CombatEventType` | 状态 | 精确生产发射位置（仓库真实路径） | `source` / `target` 与载荷语义 | 可证伪集成测试断言（正向 / 负向） |
| :--- | :--- | :--- | :--- | :--- | :--- |
| 1 | `OnSkillCast` | 既有 | `src/game/systems/skill/SkillSystem.cpp:2021` | `source=caster`, `skillId` | 施法确认触发 1 次 / 冷却不足施法失败不触发 |
| 2 | `OnSkillHit` | 既有 | `src/game/systems/combat/DamagePipeline.cpp:366,2236`; `src/game/systems/skill/AreaFieldDeliverySystem.cpp:293` | `source=attacker`, `target=victim`, `skillId` | 命中结算触发 / 未命中或闪避不触发 |
| 3 | `OnCrit` | 既有 | `src/game/systems/combat/DamagePipeline.cpp:425,2296` | `source=attacker`, `target=victim`, `damage` | `isCrit=true` 触发 / `isCrit=false` 不触发 |
| 4 | `OnDodge` | 既有 | `src/game/systems/combat/DamagePipeline.cpp:166-167` | `source=defender`, `target=attacker` | 闪避成功触发 / 必中或命中不触发 |
| 5 | `OnBlock` | 既有 | `src/game/systems/combat/DamagePipeline.cpp:193-194` | `source=defender`, `target=attacker` | 格挡成功触发 / 未格挡不触发 |
| 6 | `OnTakeDamage` | 既有 | `src/game/systems/combat/DamagePipeline.cpp:416,2282` | `source=victim`, `target=attacker`, `damage` | 有效扣血触发 / 0 伤或无敌免疫不触发 |
| 7 | `OnDealDamage` | 既有 | `src/game/systems/combat/DamagePipeline.cpp:408,2275` | `source=attacker`, `target=victim`, `damage` | 造成有效伤害触发 / 被无敌完全吸收不触发 |
| 8 | `OnKill` | 既有 | `src/game/systems/combat/CombatSystem.cpp:435` | `source=killer`, `target=victim` | 目标死亡确认触发 1 次 / 非致命伤不触发 |
| 9 | `OnHeal` | 既有 | `src/game/systems/combat/AilmentEngine.cpp:907`; `src/game/systems/skill/behaviors/BloodSea.cpp:210` | `source=healedEntity`, `value=actualHeal` | 实际回血 >0 触发 / 满血 0 回复不触发 |
| 10 | `OnOverkill` | 既有 | `src/game/systems/combat/CombatSystem.cpp:444` | `source=killer`, `target=victim`, `overkillDamage` | 击杀且溢出伤害 >0 触发 / 恰好归零不触发 |
| 11 | `OnMeleeHit` | 既有 | `src/game/systems/combat/DamagePipeline.cpp:380,2248` | `source=attacker`, `target=victim` | 近战标签命中触发 / 纯投射物不触发 |
| 12 | `OnProjectileHit` | 既有 | `src/game/systems/combat/DamagePipeline.cpp:390,2257` | `source=attacker`, `target=victim` | 投射物命中触发 / 近战不触发 |
| 13 | `OnAreaHit` | 既有 | `src/game/systems/combat/DamagePipeline.cpp:399,2266` | `source=attacker`, `target=victim` | 区域标签命中触发 / 单体非区域不触发 |
| 14 | `OnUsePotion` | 既有 | `src/game/systems/item/InventorySystem.cpp:578` | `source=player`, `potionType` | 扣库存喝药成功触发 / 空瓶或冷却中不触发 |
| 15 | `OnResourceConsumed` | 既有 | `src/game/systems/skill/BladeResourceService.cpp:166`; `src/game/systems/skill/SkillSystem.cpp:2905` | `source=caster`, `amount`, `resourceType` | 消耗剑意/资源 >0 触发 / 免耗（0 消耗）不触发 |
| 16 | `OnChannelEnd` | 既有 | `src/game/systems/skill/BeamChannelDeliverySystem.cpp:467` | `source=caster`, `skillId` | 引导正常结束或打断退出触发 1 次 / 引导中不触发 |
| 17 | `OnMoveDistance` | 既有 | `src/game/systems/combat/MovementStanceSystem.cpp:73` | `source=mover`, `distance` | 累计位移达步长阈值触发 / 静止不动不触发 |
| 18 | `OnMinionDeath` | 既有 | `src/game/systems/skill/SummonLifecycleSystem.cpp:20` | `source=owner`, `target=minion` | 召唤物死亡销毁前触发 / 存活不触发 |
| 19 | `OnMinionHit` | 既有 | `src/game/systems/skill/SummonCombatBridge.cpp:251` | `source=owner`, `target=victim` | 召唤物命中目标触发 / 本体命中不触发 |
| 20 | `OnApplyAilment` | **新增发射** | `src/game/systems/combat/AilmentEngine.cpp:691,711,718,727,737,772`（`Apply` 成功分支） | `source=attacker`, `target=victim`, `ailmentType` | 成功施加/刷新异常（含 `Stun`）攻击方触发 / 免疫或无效参数不触发 |
| 21 | `OnReceiveAilment` | **新增发射** | 同上（紧随 `OnApplyAilment`） | `source=victim`, `target=attacker`, `ailmentType` | 受击方成功挂上异常触发 / 免疫者不触发 |
| 22 | `OnStun` | **新增发射** | `src/game/systems/combat/AilmentEngine.cpp`（`ailment == AilmentType::Stun` 成功分支） | **防御语义**：`source=stunnedTarget`, `target=stunner`, `duration` | 双向矩阵：被晕者收到 `OnStun`（不收攻击方词缀）；施晕者不收 `OnStun` 而收 `OnApplyAilment(Stun)`；免疫眩晕双侧均不触发 |
| 23 | `OnLowHealth` | **新增发射** | `src/game/systems/combat/CombatSystem.cpp` & `src/game/contracts/impl/StatsSystem.cpp:560-573` 统一 HP 变化出口 + `CapabilityAssembler.cpp:777-836` | `source=entity`, `hp`, `maxHp` | 无 UMR 仅挂 status skill 时 HP 跌破 `<=0.35` 触发 1 次 / 在 `0.36..0.39` 波动不重发，须回升 `>=0.40` 后再跌破才重发 |
| 24 | `OnFullHealth` | **新增发射** | 同上统一 HP 变化出口 | `source=entity`, `maxHp` | 0.2s 内瞬时回满 `>=0.999` 同步触发 1 次 / 在 `0.96..0.99` 波动不重发，须跌破 `<=0.95` 复位 |
| 25 | `OnManaSpent` | **新增发射** | 统一 `SpendManaAndEmit` 收敛 `src/game/systems/skill/SkillSystem.cpp` 与 `src/game/systems/skill/BeamChannelDeliverySystem.cpp` 扣蓝点 | `source=caster`, `skillId`, `actualSpent` | `actualSpent > 0` 触发 1 次 / 0 耗蓝或扣蓝失败不触发 |
| 26 | `OnChannelTick` | **新增发射** | `src/game/systems/skill/BeamChannelDeliverySystem.cpp` 周期伤害/耗蓝 tick 出口 | `source=caster`, `skillId`, `tickIndex` | 每到达固定 tick 周期触发 1 次 / 渲染帧间隔内不重复触发 |
| 27 | `OnDash` | **新增发射** | `src/game/application/states/GameplayState.cpp:550` 冲刺起手 & `src/game/systems/skill/MobilityDeliverySystem.cpp` 位移启动 | `source=dasher`, `origin`, `targetPos` | 每次冲刺/位移起手触发 1 次 / 逐帧位移步进期间不重复触发 |
| 28 | `OnGoldPickup` | **新增发射** | `src/game/systems/item/InventorySystem.cpp:1160-1176` 金币入账后、销毁实体前 | `source=player`, `amount` | 真实拾取 `amount > 0` 触发 / `amount == 0` 或拾取失败不触发 |
| 29 | `OnSummon` | **新增发射** | `src/game/systems/skill/behaviors/BladeFormation.cpp:300`, `src/game/systems/skill/SkillSystem.cpp`, `src/game/systems/skill/MobilityDeliverySystem.cpp` | `source=owner`, `target=summonEntity` | 创建带 `SummonComponent` 实体后触发 1 次 / 召唤上限拒绝时不触发 |
| 30 | `OnResourceGained` | **新增枚举+发射** | `src/game/contracts/CombatEvents.hpp` 新增第 30 枚举与 `CreateResourceGained`；发射于 `src/game/systems/skill/BladeResourceService.cpp` 与 `SkillSystem::GainSwordIntent` | `source=entity`, `resourceType`, `amount`, `current`, `max` | 剑意/法力正向增加触发且携带 `current/max` / 满值溢出增量 0 或消耗时不触发 |

---

## 3. 分阶段架构与接口契约

### 3.1 Stage 1：技能域谓词、UI ViewModel 前置过滤与专精槽契约（闭环 B-01 / H-07 / H-10 / M-04）

1. **单一权威谓词（`src/game/foundation/data/SkillRegistry.hpp/.cpp`）**：
   - 使用真实字段 `SkillData::execution_mode`（`SkillRegistry.hpp:25`，`SkillExecutionMode::HardcodedBehavior` / `DataDriven` 定义于 `src/game/foundation/components/SkillDefs.hpp:626-629`）。
   - 统一提供 4 个静态谓词：
     - `IsDerivedSubSkill(uint32_t skillId)`：`skillId >= 2000 && skillId < 3000`；
     - `IsEquipableActiveSkill(const SkillData &skill)`：`!IsDerivedSubSkill(skill.id)` 且 `(skill.id < 100 || (skill.id >= 1000 && skill.id < 2000))`；
     - `CanAssignToSpecializationSlot(const SkillData &skill)`：`!IsDerivedSubSkill(skill.id)` 且 `IsEquipableActiveSkill(skill)`（允许 `1..99` 与 `1000..1999` 入槽，保留 `SkillSpecializationBaker::BakeDataDriven` 对 `1000..1999` 的 `specialized_slots[].bonus_levels` 加成能力，兼容 `tests/unit/DataDrivenExecutorTests.cpp:402,445,563`，显式拦截 `2000..2999` 与 `3000..3999`）；
     - `HasSpecializationTree(uint32_t skillId)`：`skill->execution_mode == SkillExecutionMode::HardcodedBehavior && GetSkillTree(skillId) != nullptr`。
2. **装配规则与空槽哨兵（`src/game/application/ui/GameUiCommandHandler_SkillAstrolabe.cpp`）**：
   - 快捷栏槽位写 `active->slots[slot].id`（`:68`）；专精槽写 `active->specialized_slots[i].skill_id`（`:74, :84`）；空槽统一使用 `NoMoreDay::INVALID_SKILL_ID`（`:51-54`），严禁使用魔数 `0`。
   - 对 `1000..1999` 入快捷栏，额外校验处于 `unlocked_aux_skills` 或由当前已穿戴装备 `granted_active_skill_id` 授予（Stage 1 联调阶段允许开发态开关，Stage 5 正式启用权限门禁）。
3. **UI ViewModel 先过滤后索引与图标兜底（H-10）**：
   - 在 `src/game/application/ui/OverlayController.cpp`（`:384-438`, `:646`）、`src/game/application/ui/UISkillHub.cpp`（`:231, 526`）与 `src/game/application/ui/GameUiHost.cpp`（`:1006-1012`）引入统一过滤后的 `SkillHubViewModel`（仅含合法可选主动技）。
   - **过滤必须发生在分页、网格坐标计算、悬停/点击索引与图标注册之前**，确保空列表、单元素、满页边界不越界、不错位。
   - 当 `HasSpecializationTree(skillId) == false` 时，`UISkillHub` 专精详情区显示明确说明卡片（“通用主动技：享受专精槽等级加成，无专属天赋树”），不渲染空白天赋树。
   - 从 `src/game/application/ui/SkillHotbarController.cpp:40-58` 抽离共享的“UTF-8 首字 + 元素主色底板”兜底绘制 Helper 供三端复用；`GameUiHost` 仅对过滤后集合或显式白名单注册纹理，消除 `2001..2003` 缺失 PNG 刷屏日志。

### 3.2 Stage 2：基线加固、64 槽预算池与 3 级 `vfxIdHash` 路由（闭环 H-01 / H-08 / L-02）

1. **Task 2.0（洁净构建基线复核 + 防御性加固，闭环 H-01 / L-02）**：
   - 以 `.\build.bat RelWithDebInfo` 执行洁净构建并复核 `ReleaseGateIntegrationTest`（`vram_proxy_delta_bytes == 0`）与 `VFXTierMatrixIntegrationTest` 单跑及全量结果；留存二进制与驱动环境记录。
   - 针对无 `SwapBuffers` 测试帧循环潜在饥饿风险，在 `src/engine/render/resources/GPUTexturePool.cpp:256` 调用封装函数 `utils::GPUUtils::ClientWaitSync(entry.fence, GL_SYNC_FLUSH_COMMANDS_BIT, 0)`（实现见 `src/engine/render/GPUUtils.cpp:468-474`），严守 B3（P2 AD-8）**绝不引入无 Fence 超时销毁**。
   - 针对 `src/engine/vfx/VFXSequenceManager.cpp:581-584` 的 `ts > it->second` 热重载判重，补充内容哈希/变更检测鲁棒性加固，消除文件系统时间粒度抖动。
2. **`SkillVfxEvent` 几何字段扩展（`src/engine/render/SkillVfxEvent.hpp:64-78`）**：
   - 在保持 POD 布局与零堆分配前提下新增 `float radius = 0.0f;`、`float duration = 0.0f;`（沿用既有 `origin` / `target` / `vfxIdHash`），由 `ChainBranchDeliverySystem.cpp`、`AreaFieldDeliverySystem.cpp`、`BeamChannelDeliverySystem.cpp`、`MobilityDeliverySystem.cpp` 填充。
3. **64 槽零堆预算池（`src/engine/render/GPUSkillEffectSystem.hpp/.cpp`，闭环 H-08）**：
   - `ResolveSkillCap` / `TrySubmitCapped`（`:476-521`, `:876-890`, `:1092-1098`）为配方路径与 legacy 路径共享；将硬编码 10 槽 `kSkillCaps`/`kTriggerCaps`/`m_skillFrameCounts` 重构为 **64 槽固定容量零堆映射池**（保留 `0..9` `std::array` `O(1)` 快速路径，将 `1000..2999` 映射到固定槽位并提供独立溢出兜底槽 + `LOG_WARN_ONCE`，不再对 `skillId >= 10` 返回 `0` 静默吞事件）。
4. **3 级 `SkillVfxRecipeSelector` 与 `aux_skills_v3.json`**：
   - 因 `GPUSkillEffectSystem.cpp:442-445` 拦截 `event.skillId == 0u`，**彻底删除不可达的 `(vfxIdHash == 0 && skillId == 0)` 兜底规则**。
   - 确立严格 3 级匹配优先级：
     - Tier 1：`skillId` 精确匹配（Track A `1..99` 及特化技能）；
     - Tier 2：`vfxIdHash` 精确匹配（`SkillVfxRecipeSelector` 新增 `vfxIdHash` 字段，加载 `vfxId` camelCase 时按 `SkillRegistry::ComputeVfxIdHash` 预计算，首次消费 `SkillSystem.cpp:334` 写入的 `event.vfxIdHash`）；
     - Tier 3：`matchAnySkill: true` + `elementType` / `eventType` 通用元素回退配方（允许任意非零 `skillId` 命中，确保新技能永不隐形）。
   - 新增 `assets/data/vfx/aux_skills_v3.json`（与 `assets/data/vfx/blade_ascendant_v3.json` 同 schema），在 `GPUSkillEffectSystem::Init` 同步加载，覆盖 `assets/data/aux_skills.json` 全部 13 个 `vfx_id`（`1001..1010` + `2001..2003`）。

### 3.3 Stage 3：30 种 `CombatEventType` 生产发射与血线边沿监听（闭环 H-02 / H-03 / H-04 / M-05）

1. **事件补齐与新增 `OnResourceGained`**：
   - 按 §2.3 表补齐 10 个既有未发射事件，并在 `src/game/contracts/CombatEvents.hpp` 的 `Count` 前新增第 30 种枚举 `OnResourceGained` 及工厂 `CombatEventFactory::CreateResourceGained(source, resourceType, amount, currentValue, maxValue)`，发射于 `src/game/systems/skill/BladeResourceService.cpp` 与 `SkillSystem::GainSwordIntent` 等正向资源获取出口。
   - 严守触发递归深度上限 `depth < kMaxTriggerDepth (2)`，防止资源消耗/获得或异常触发形成自激环。
2. **`OnStun` 语义定案（H-02）**：
   - `CreateOnStun(target, stunner, duration)` 保持防御语义：`evt.source = target`（被晕者）、`evt.target = stunner`（致晕者），与 `src/game/systems/skill/ProcEngine.cpp:393-398` `isDefensiveEvent` 完全对齐；攻击方“致晕敌人时触发”统一订阅 `OnApplyAilment` 并过滤 `AilmentType::Stun`。
3. **`OnLowHealth` / `OnFullHealth` 无 UMR 依赖监听与边沿迟滞（H-04）**：
   - 扩展 `CapabilityAssembler::RefreshDynamicStatWatch`（`src/game/systems/skill/CapabilityAssembler.cpp:777-836`）：除扫描 UMR 动态条件外，同步扫描 `SkillStatusComponent` 与 `TriggerRuleComponent` 中监听 `OnLowHealth` 或 `OnFullHealth` 的状态技能，自动挂载/维持 `DynamicStatWatchComponent`（消除“仅挂状态技能没有 UMR 条件时 watch 被移除”的漏洞）。
   - 在伤害/治疗统一结算出口同步执行边沿 + 迟滞评估（`OnLowHealth`: `<= 0.35f` 触发 / `>= 0.40f` 复位；`OnFullHealth`: `>= 0.999f` 触发 / `<= 0.95f` 复位），避免 0.2s 轮询漏掉瞬时满血；`src/game/contracts/impl/StatsSystem.cpp:560-573` 的 `UpdateDynamicWatches` 保留为兜底检查。

### 3.4 Stage 4：传奇生产路径、星盘/符文之语接入、溢出仲裁与 Tooltip（闭环 B-02 / B-03 / H-05 / H-06 / H-11 / H-12 / M-02 / M-06）

1. **传奇词缀生产生成与融合保留（B-02）**：
   - `ItemFactory::IsRandomRollableAffix` 保持仅服务普通词缀 `1..999`；在 `src/game/systems/item/ItemFactory.cpp` 新增传奇专用入口 `rollLegendaryAffix(item, classMask)`，按 `allowedTags` 与职业过滤从 `assets/data/legendary_affixes.json`（`1001..1030`/`1101..1120`）抽取并复制 `status_skill_ids` 与 `modifierRecordIds` 至 `ItemComponent::affixes`。
   - 在 `src/game/systems/item/DropSystem.cpp` 的 Boss/传奇品质掉落出口接入该入口，并在 `src/game/systems/item/CraftingSystem.cpp`（`fuseLegendary`）确保融合继承的传奇词缀完整保留 `status_skill_ids` 与 `granted_active_skill_id`。
2. **职业星盘与符文之语接入及命名空间隔离（H-05 / H-06 / M-06）**：
   - **星盘数据源**：严格编辑运行时权威文件 `assets/data/profession_talents.json`（`src/game/foundation/data/AstrolabeConstants.hpp:46` `TALENT_DATA_PATH`，`src/app/Game.cpp:257` 加载），首批为 Core 节点 `1010 剑意觉醒`、`1011 剑心通明`、`1030 剑意浩荡`、`1031 心剑合一`、`1032 御剑御风`（绑定 `3006` 闪避光环）配置 `status_skill_ids`；明确 `assets/data/astrolabe.json` 仅由 `tests/performance/StatsBenchmark.cpp:22` 使用，不作运行时星盘源。
   - **符文之语**：在 `src/game/systems/item/RunewordSystem.hpp:16-47` 为 `RuneDefinition` 与 `RunewordDefinition` 新增 `std::vector<uint32_t> status_skill_ids`，在 `src/game/systems/item/RunewordSystem.cpp`（含 `:265` `applyRuneword`）解析 `assets/data/runes.json` / `assets/data/runewords.json`（`1 Stealth`..`4 Spirit`）并写入物品组件，经 `CapabilityAssembler` 统一授予与卸装回收。
   - **命名空间隔离（M-06）**：符文物品 ID 段（`3001..3033`）与状态技能 ID 段（`3000..3999`）语义完全独立，禁止跨表混用；`scripts/validate_json.py` 与 `scripts/validate_canonical_schema.py` 增加跨表引用合法性校验（检验 50 条传奇覆盖、批次合计、`status_skill_ids` 目标存在、禁止直接引用 `is_aura_child: true` 的 `3008`），UI/调试日志带来源前缀（`[Affix]`/`[Runeword]`/`[Astrolabe]`）。
3. **状态技能容量溢出裁剪策略（H-11）**：
   - 针对 `CapabilityAssembler.cpp:45`（`kMaxStatusIds = 64`）与 `SkillStatusComponent`（`kMaxStatuses = 32`），收集超限时采用确定性 4 级优先级排序截断，严禁静默随机丢弃：
     1. `LethalProtection`（免死保护类，如 `3004`）；
     2. `EquipmentAffix / Runeword`（装备传奇词缀与符文之语）；
     3. `Astrolabe`（星盘 Core 节点能力）；
     4. `TimedBuff / AuraChild`（限时状态与光环子状态）。
   - 同优先级按 `status_skill_id` 升序稳定保序；发生截断时输出 `LOG_WARN` 并递增诊断计数器 `overflow_drop_count`；`scripts/validate_json.py` 校验单件装备与单配置表不超过合理预算。
4. **Tooltip 机制描述读取路径（H-12）**：
   - 在 `src/game/foundation/components/ItemStats.hpp:300-317` 的 `AffixDefinition` 新增 `std::string descriptionTemplate`（支持 `{value}`、`{tier}`、`{cooldown}`、`{status}` 占位符）。
   - 在 `src/game/systems/item/ItemFactory.cpp:153`（`ItemFactory::initialize()` 加载 `assets/data/legendary_affixes.json`）同步注册 `GetAffixDescriptionLookup()` 映射。
   - `GetAffixDescriptionRef`（`ItemStats.hpp:570-708`）传奇分支优先查表格式化 `descriptionTemplate`，缺失或未识别 `AffixType` 时安全回退至 `nameTemplate`。

### 3.5 Stage 5：生产获取闭环、装备赋技与双层存档兼容（闭环 B-04 / H-09 / M-03）

1. **角色存档 v4 增量兼容（B-04）**：
   - **保持 `CURRENT_CHARACTER_SAVE_VERSION = 4` 不变**（`src/game/foundation/data/SaveData.hpp:17`），因为 `src/game/application/persistence/SaveManager.cpp:842-846,878-880` 对版本不等执行严格拒绝。
   - 在 `CharacterSaveData`（`SaveData.hpp:80-102`）新增可选 JSON 字段 `std::vector<uint32_t> unlocked_aux_skills`；`from_json` 使用 `if (j.contains("unlocked_aux_skills")) ... else unlocked_aux_skills.clear()`，确保现有 v4 存档 100% 无损加载并配套 v4 黄金存档夹具回归测试（缺字段读档 -> 写回 -> 再加载）。
2. **装备授予主动技与物品二进制 v4 演进（H-09）**：
   - 严守 `src/game/systems/item/storage/ItemStorageTypes.hpp:155` 的 `static_assert(sizeof(ItemInstance) == 192)`。
   - 在冷侧表 `ItemSideTableData`（`ItemStorageTypes.hpp:162-192`）新增 `uint32_t granted_active_skill_id = NoMoreDay::INVALID_SKILL_ID;`，同步更新 `empty()`、`clear()`、`operator==`。
   - 在 `src/game/systems/item/storage/ItemPersistenceCodec.hpp:32,37` 将 `ITEM_STORE_BINARY_VERSION` 从 `3` 升至 `4`，**保持 `ITEM_STORE_MIN_READABLE_VERSION = 2`**；反序列化 v2/v3 旧记录时默认置为 `INVALID_SKILL_ID`，配套 v2/v3 升级读取二进制夹具测试。
   - **卸装安全回收规则**：卸下携带 `granted_active_skill_id` 的装备时，仅当该技能**既不在角色 `unlocked_aux_skills` 中、也不被当前其他已穿戴装备授予**时，才将对应快捷栏槽位 `active->slots[slot].id` 重置为 `INVALID_SKILL_ID`。
3. **生产获取与经济闭环（M-03）**：
   - **城镇技能训练师 NPC 商店**：售卖 `1001..1010` 技能学习卷轴（按技能定位阶梯固定金币定价：基础投射/位移 500G、连锁/区域 1200G、引导/天降 2500G；单角色已解锁限购 1 次，重复获取自动按 50% 售价折算金币返还）。
   - **精英/首领掉落池**：在 `src/game/systems/item/DropSystem.cpp` 接入通用技能卷轴掉落表（按区域等级加权，优先权重偏向未解锁技能并设保底计数）及带 `granted_active_skill_id` 的限定传奇装备。
   - **训练场试用开关**：仅限训练场场景激活临时全解锁试用，离场自动还原真实 `unlocked_aux_skills` 集合，不落盘污染正式角色存档。

---

## 4. 替代方案与取舍（Settled Decisions，闭环 M-07）

| 决策议题 | 备选方案 | 最终定案与取舍理由 |
| :--- | :--- | :--- |
| **1. `1000..1999` 通用主动技入专精槽策略（H-07）** | A) 全面禁止入专精槽并修改 `BakeDataDriven` 与既有单测<br>B) 允许入专精槽享 `bonus_levels`，UI 显式提示无专属天赋树 | **定案 B**：`SkillSpecializationBaker::BakeDataDriven` 已实现且有 `DataDrivenExecutorTests` 覆盖，方案 B 零破坏既有玩法深度与单测，仅拦截 `2000..2999` 派生子技与 `3000..3999` 状态技。 |
| **2. 50 条传奇词缀交付节奏（M-02）** | A) 50 条捆绑单一 Stage 阻塞验收<br>B) Stage 4A 核心 DoD 38 条 + Stage 4B 独立交付 Batch 3 12 条 | **定案 B**：38 条可完全由 UMR v3 + StatusSkill + Stage 3 事件管线高确定性交付；12 条涉及装备唯一性/资源扣血/6 个专精技能形态改写，拆分 Stage 4B 逐条独立 Spec 验收可控制回归半径。 |
| **3. 存档与物品持久化策略（B-04 / H-09）** | A) 强升 `CURRENT_CHARACTER_SAVE_VERSION = 5` 或扩大 `ItemInstance`<br>B) 角色保留 v4 可选 JSON 字段 + `ItemSideTableData` 升二进制 v4（兼容 v2/v3） | **定案 B**：`SaveManager.cpp` 严格拒载版本不等的角色档，保留 v4 避免旧档失效；`ItemInstance` 锁死 `192B` 热布局，放进 `ItemSideTableData` 并借助 `ITEM_STORE_MIN_READABLE_VERSION = 2` 可平滑升级。 |
| **4. 通用主动技获取与 VFX 打磨精度（M-03）** | A) 仅做训练场调试命令 + 全量新建定制 RenderGraph Pass<br>B) 商店/掉落/装备赋技生产闭环 + 复用现有粒子/序列原语实现 `aux_skills_v3.json` | **定案 B**：确保商业化可玩获取闭环与经济去重，同时零新增 RenderGraph Pass、严守帧预算。 |

---

## 5. 数据所有权与生命周期（闭环 M-07）

| 模块 / 数据实体 | 单一真源（Source of Truth） | 所有权与写入时机 | 消费方与线程模型 | 构造 / 销毁与失效规则 |
| :--- | :--- | :--- | :--- | :--- |
| 技能定义与域谓词 | `SkillRegistry`（加载自 `skills.json` / `aux_skills.json`） | 启动主线程只读初始化，运行期不可变 | UI / CommandHandler / SkillSystem（主线程及只读并发安全） | 进程退出释放；`SkillHubViewModel` 每帧或状态变更时在主线程重建 |
| 状态技能与修饰符 | `StatusSkillRegistry` + UMR v3 二进制（`gen_modifier_runtime_v2.py` 生成） | 启动加载与工具链离线编译 | `CapabilityAssembler` / `ProcEngine` / `AttributePipeline`（主线程仿真步） | 装备/星盘变化由 `CapabilityAssembler::ProcessDirtyEntities` `ComputeSignature` 触发重建 |
| 传奇词缀与 Tooltip 模板 | `assets/data/legendary_affixes.json` -> `ItemFactory` 查找表 | `ItemFactory::initialize()` 主线程初始化 | `ItemFactory::rollLegendaryAffix`、`GetAffixDescriptionRef`（主线程 UI/掉落） | 静态只读表随进程生命周期；物品实例词缀随物品销毁释放 |
| 物品授予技能侧表 | `ItemSideTableData::granted_active_skill_id`（二进制 v4） | `ItemFactory` / `CraftingSystem` / `ItemPersistenceCodec` | `InventorySystem`、装备变更回调、热键栏校验（主线程） | 物品销毁随之回收；卸装按“未解锁且无他件授予”条件置 `INVALID_SKILL_ID` |
| 角色通用技解锁列表 | 角色组件 + `CharacterSaveData::unlocked_aux_skills`（JSON v4） | 商店购买、卷轴使用、`SaveManager` 读档 | `UISkillHub`、`OverlayController`、`GameUiCommandHandler` | 训练场试用走内存态快照，离场还原；随角色存档生命周期持久化 |
| GPU VFX 64 槽预算与序列 | `GPUSkillEffectSystem` 固定数组 + `VFXSequenceManager` | 主线程渲染提交前 `SubmitSkillEvent` 写入 | 渲染线程/GL 主上下文 `EmitRecipeDrivenVisual`（无锁单线程提交） | 预算计数每帧末归零；GL 资源池必须在 GL 上下文销毁前显式 `Shutdown` |

---

## 6. 兼容性与回滚路径（闭环 M-07）

1. **角色存档 v4 回滚**：旧 v4 存档缺 `unlocked_aux_skills` 时视为空集合无损加载；若 Stage 5 需回滚，保留宽容读取忽略该键即可，不破坏任何玩家已有角色存档。
2. **物品二进制存储 v4 回滚**：`ItemPersistenceCodec` 保持 `ITEM_STORE_MIN_READABLE_VERSION = 2` 读取兼容 v2/v3/v4；若需回退写盘版本，可通过版本写开关切回 v3（忽略 `granted_active_skill_id` 扩展块）。
3. **分 Stage 独立开关与数据回滚**：
   - Stage 1 过滤逻辑与 ViewModel 独立于战斗后端，可单独回退；
   - Stage 2 `aux_skills_v3.json` 为独立增量资产文件，异常时移除加载即可回退至既有 `blade_ascendant_v3.json`；
   - Stage 3 新增发射点严格受 `depth < 2` 与独立事件类型隔离，单个事件异常可独立屏蔽发射点；
   - Stage 4A 与 Stage 4B 严格解耦，Stage 4A 清空对应 JSON `status_skill_ids` 即回退至纯属性词缀，不影响框架稳定性。

---

## 7. 风险登记表（Risk Register，闭环 M-07）

| 风险 ID | 风险描述 | 概率 / 影响 | 量化监测与缓解策略 |
| :--- | :--- | :--- | :--- |
| **R-01** | **状态技能容量溢出**：多件传奇 + 星盘 + 符文 + 光环叠加触发 `kMaxStatuses = 32` / `kMaxStatusIds = 64` 截断，静默丢弃免死技 | 中 / 高 | 实施 §3.4 四级确定性优先级（`LethalProtection` 最高），截断必打 `LOG_WARN` 并累计 `overflow_drop_count`；`validate_json.py` 与 32/64 边界单测兜底 |
| **R-02** | **高频事件触发递归或自激循环**：`OnResourceGained`、`OnManaSpent`、`OnApplyAilment` 构成闭环引发帧卡顿或栈溢出 | 中 / 高 | 强制 `depth < kMaxTriggerDepth (2)` 与最小内置 CD；30/30 集成测试显式覆盖递归阻断与血线迟滞窗口（`0.35/0.40`、`0.999/0.95`） |
| **R-03** | **VFX 粒子预算超载或 64 槽冲突**：高频链电/火痕/派生子技同帧爆发导致 GPU 掉帧或溢出丢效 | 中 / 中 | `GPUSkillEffectSystem` 保持零每帧堆分配与 64 槽 + 溢出兜底槽 + 单帧总粒子上限；Stage 2/5 使用 `%NMD_RENDERDOC%` 抓帧校验 |
| **R-04** | **存档/物品二进制破坏**：误改 `ItemInstance` 破坏 `192B` 对齐，或误升角色版本号导致老玩家 v4 档拒载 | 低 / 高 | 编译期 `static_assert(sizeof(ItemInstance) == 192)` 硬守卫；`CURRENT_CHARACTER_SAVE_VERSION == 4` 常量断言 + v4 JSON / v2-v3 二进制黄金夹具测试 |
| **R-05** | **传奇词缀数值失衡与性能退化**：Stage 4A 38 条词缀齐开导致 32 槽仿真开销超过阈值 | 中 / 中 | 建立 32 槽满载压测基线，以 `SkillFrameworkV2Benchmark` 守住 `framework mean < 0.15ms`、`attr ratio <= 1.15`，并使用 `%NMD_TRACY%` 采点回填 `docs/dev-log.md` |
| **R-06** | **Stage 4B Batch 3 技能变形耦合回归**：`blood_magic`、`mana_shield` 与 6 条剑修专精技变形改写核心战斗/行为类引发存量回归 | 中 / 高 | 严格隔离至 Stage 4B 独立交付，每条词缀配齐独立行为单测与存量专精技回归用例，未验收前不计入 Stage 4A DoD |
