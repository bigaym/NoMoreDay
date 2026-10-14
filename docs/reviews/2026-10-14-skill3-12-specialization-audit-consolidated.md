# 技能 3~12 专精节点实现审计（汇总与复验）

- 日期：2026-10-14
- 范围：技能 3 灵剑决 / 4 剑气护体 / 5 万剑归宗 / 6 剑阵·诛仙 / 7 心剑·无影 / 8 御剑·回旋 / 9 绝影绝剑 / 10 七星斩 / 11 天剑降临 / 12 血海，以及技能专精共享基础设施。
- 触发背景：技能 1（`fcea6746`）、技能 2（`b1830273`）经实机验证修复后，将观察面扩大到其余技能。
- 结论：**修改**。存在 1 项 High（疑似）与 7 项 Medium 需处理；未发现技能 1/2 三次提交对技能 3~12 引入的真实回归。

---

## 1. 方法与证据等级

| 阶段 | 执行者 | 手段 | 证据等级 |
|---|---|---|---|
| 逐节点审计 | 6 个只读子代理（5 技能组 + 1 共享基础设施组） | `glob/grep/read` | Tier 1 静态读码（**未获 MCP 图谱工具、无写工具**，未执行 `check_index_coverage`） |
| 汇总复验 | 主代理 | 图谱工具 + `rg` + 定点 `read` + `python -X utf8` 数据探针 | Tier 2（关键发现已回读源码与数据核对） |

**方法学限制**：子代理仅有三件套，故全部结论为静态读码、报告文件未落盘；本报告由主代理合并并逐条复验。所有标「疑似」的条目仍需实机确认。

三方数据源（技能 3~9 在 `assets/data/skills.json` → `talent_tree`；技能 10~12 在 `assets/data/mastery_skill_trees.json`）已核对到节点级。

---

## 2. 已核实发现（按严重度）

### High（疑似，需实机确认）

**H1 · 技能 10/11/12 节点 1011/1111/1211 自触发导致双重交付**

- 数据事实：`assets/data/mastery_skill_trees.json` 中三节点均为 `role=Trigger` 且 `trigger_skill_id` 等于**自身技能**（1011→10，1111→11，1211→12），`effectiveness` 分别 0.35 / 0.1 / 0.3，`internal_cooldown` 3.0 / 4.0 / 3.5；无 `base_chance`、无 `required_skill_id`。
- 默认值证据：`src/game/foundation/data/SkillContract.hpp:53` `float base_chance = 1.0f;`；`src/game/foundation/components/TriggerRuleComponent.hpp:31` `bool use_proc_scaling = true;`。
- 引擎触发路径：`src/game/systems/skill/SkillSystem.cpp:770-1000` 的 OnSkillHit 契约触发循环会读取 `node_contract->trigger.trigger_skill_id`（:896）并创建**整技能重施法**的 `SkillExecution`（:945-972），`trigger_effectiveness` 取 `:958-959`，冷却写入 `runtime.trigger_cooldowns`（:974-977）；另有 `ProcEngine` 轨道（`SkillSystem.cpp:641` → `ProcEngine.cpp:55/73-83`）由 `SyncTriggerRules` 烘焙的 `TriggerRuleComponent` 驱动。
- 关键缺口：该循环对节点级条件**只硬编码了 513（:861-879 需满层命印）与 635（:882-894 需处决）**，1011/1111/1211 **无任何门控**，仅受 `scope_policy=SkillOnly`（:834）与冷却约束。
- 行为层已独立交付同一节点效果：
  - 1011：`src/game/systems/skill/behaviors/SevenStarSlash.cpp:677-684`（`starScarFollow` 且剑流满层且锁定目标时 `ApplySlashDamage(baseSlashDamage * mech follow_up_damage_ratio)`）。
  - 1111：`src/game/systems/skill/behaviors/HeavenlySwordDescent.cpp:715` `field.has_trigger_echo = spec.swordRainEcho;`（回响斩击由行为层结算）。
  - 1211：`src/game/systems/skill/behaviors/BloodSea.cpp`（`triggerBurst` 开启爆发脉冲）。
- 判定：同一命中既走引擎「整技能重施法」，又走行为层「单次追加效果」→ **双重交付**，且引擎路径抹平了行为层条件（满层剑流/元素/血怒）。与项目自身约定冲突：`src/game/systems/skill/SkillSpecializationBaker.cpp:168-171` 明确「`trigger_skill_id == 0` 表示行为层自行处理触发……引擎轨道禁用以免与行为层轨道双重触发」。
- 测试缺口（TESTGAP）：`tests/integration/SkillContractRegistryTests.cpp:166/265/305` **锁死**了上述自触发数值；`tests/game/skills/BladeMasteryGameTests.cpp:106-178` 只验证行为层伤害（未 `InitHooks`，不覆盖引擎路径）；`tests/unit/SkillBehaviorGuardTests.cpp:1162-1293` 同样只验证行为层字段。
- 反例并存（须在修复时一并判定）：513 也是自触发（skill5→skill5），但它是**有意设计**（满层命印时重施放主剑），且有 :861 专门门控——说明「自触发」本身不是非法模式，缺陷在于 1011/1111/1211 **缺门控且与行为层重复**。

### Medium

| 编号 | 类别 | 技能 | 证据（path:line） | 说明 |
|---|---|---|---|---|
| M1 | WRONG（单位） | 5 · 575 | `assets/data/skill_mechanics.json` 575 `ailment_chance_pct_per_point=0.3`；`src/game/systems/skill/behaviors/InfiniteBlades.cpp:449-452` | 概率直接 `值×pts` 与 `GetRandomValue(1,100)` 比较，**未 ×100**（对照 512 路径已 ×100.0f）→ 1 点≈0%、2~3 点≈1%，实际几乎不触发 |
| M2 | INEFFECTIVE | 3 · 434 | `src/game/systems/combat/damage/DamageInterceptors.cpp:38-42`（`is_projectile_source` 提前 return，:48-55 才消费 `perfect_parry_ready`）；`src/game/systems/skill/ProjectileSystem.cpp:517-535` | 投射物拦截路径从不检查 `perfect_parry_ready` → 「下一次受到的**击中**伤害被完全抵消」对投射物失效；测试 `tests/functional/Skill4FollowupTests.cpp:362-397` 仅覆盖 interceptor 路径（同源 TESTGAP） |
| M3 | WRONG（每点缩放） | 7 · 710 | `src/game/systems/skill/BeamChannelDeliverySystem.cpp:255-258` | 用 `mech(7,710,"more_per_stack",0.05)×层数`，与 `pts710` 无关；`pts710` 全文件零引用。设计 5 点应 +100%，实际 +20% |
| M4 | DRIFT/INEFFECTIVE | 3 · 311 | `assets/data/skill_mechanics.json` 311 `damage_penalty=0.40`；`src/game/systems/skill/behaviors/BladeFormation.cpp:157` | 行为层硬编码 `hasInfiniteSheath ? 0.6f : 1.0f`，数据键无消费者（改数据不生效） |
| M5 | Double-count + DRIFT | 5/6 · 554/555/653 | `src/game/systems/skill/BeamChannelDeliverySystem.cpp:1202-1204`（无条件 `+= bonus_crit_damage`）与 `InfiniteBlades.cpp:166-168`（再乘 `bonus_damage_mult`）；`assets/data/skills.json:3876-3895` 节点 653 `stat_modifiers Armor +28%` | 双通道可能重复计暴伤；653 在 F-06 后生效，**与既有登记 R-2 重合**（见 §3），不另计新缺陷，但需按 R-2 的统一口径复核 |
| M6 | CONFLICT（潜在） | 2/3/5/7 | `src/game/systems/skill/SkillSpecializationBaker.cpp:470`(skill2 251)、`:566`(skill3 334)、`:282`(skill5 533 带 `skill_id==5` 门禁)；消费者 `src/game/systems/skill/BeamChannelDeliverySystem.cpp:1179` 以 `beam.skill_id ? beam.skill_id : 5` 解析 profile，**无 `skill_id==5` 门禁** | bit 4096 被 3 个技能复用；当前靠 `BeamChannelDeliverySystem.cpp:997` 的 `kMindBladeSkillId==7u` 提前 `continue` 兜底，一旦该分流调整，技能 7 会误判为 533「巨剑术」 |
| M7 | DEADFLAG/DRIFT | 1/3/4/7/9 | `SkillSpecializationBaker.cpp` 写位；行为层改读 `allocated_points`（如 `src/game/systems/combat/DamagePipeline.cpp:562`、`SkillSystem.cpp:2255,2653`） | feature_flags「写后无读」，与 `allocated_points` 双源并行，专精树改动易只更新一源 |

### Low

- **L1** 技能 3 · 334 眩晕几率数据键死：`BladeFormation.cpp:166` 硬编码 `0.3333f*pts`，`skill_mechanics.json` 334 `stun_chance_pct_per_point=33.33` 无消费者。DRIFT。
- **L2** 技能 7 · 733 缺「御剑步」门控：`BeamChannelDeliverySystem.cpp:877-885` 仅判 `pts733>0` 即放大次级撕裂半径/伤害。
- **L3** 技能 7 · 750 牵引缺 `dt`：`BeamChannelDeliverySystem.cpp:861-862` 直接 `vel += dir*pullStrength`，与同文件 712（`:647-648` 乘 `dt`）量纲不一致（约 50×）。
- **L4** 技能 8 · 810 标志死写（`BladeBoomerang.cpp:36` 仅别名，:142-143 只读 `Magnet/Giant`）；835 位（32768）未消费。
- **L5** 技能 11/12 desc-vs-mech 漂移：1110 被封顶（`HeavenlySwordDescent.cpp:545-546` `min(2,...)`，第 3 点无效）；1113 desc「-15%」vs mech -20%；1101 交付 8%/点 vs desc 10%；1119 交付 0.5s vs desc 1s/2s/3s；1201 交付 6% vs desc 10%；1107 全通路 35% vs desc 25%；另有 1122/1204/1206/1216/1209 等节点同型漂移（疑 B1-28/29 类残留）。
- **L6** 技能 3 热路径 `std::string`：`BladeFormation.cpp:458`（334 路径）与 `:624`（374 路径）在 `DoHit` 内构造临时 `std::string`；对照 `:608` 已用零分配 `Get(string_view)`。

---

## 3. 明确排除项（既有裁决，不作为新缺陷）

| 排除项 | 依据 |
|---|---|
| 技能 10/11/12 `talent_tree` 的 `damage_modifiers`（1004/1005/1007/1008/1010/1022/1024、1104/1105/1113/1114/1118/1120/1121/1122/1123、1206/1214/1223）由 `DamagePipeline.cpp:1140/1322` 消费 | `docs/designs/2026-09-17-umr-skill-batch4-seven-stars-heavenly-sword-blood-sea-design.md:322-330` 声明「属机制层增伤，**不属于本批范围**」；1107=35.0 为 `docs/reviews/2026-09-17-umr-skill-batch4-...-review.md:106` 有意保留。子代理 A5 报的「无条件叠加双重计数」与此裁决冲突，**不作为新缺陷**（条件抹平另属设计待议） |
| 节点 653 `Armor +28%` 生效 | 已登记 `docs/reviews/2026-09-17-skill-system-final-closure-review.md` R-2 |
| 天剑「多元素形态」未落地 | 决策 8 / F-05（未来玩法包） |
| F-06（`StatsSystem::apply_if_tags_match` 新增 `source_prebaked`）激活的 ~42 个惰性 `stat_modifiers` | 已登记 R-1/R-4（数值上升但属 GDD 预期休眠修正）；主代理未发现 SCOPE 泄漏 |

---

## 4. 技能 1/2 三次提交的回归结论

- 未发现技能 1（`fcea6746`）、技能 2（`b1830273`）、木桩（`8056974a`）对技能 3~12 引入的**真实回归**（与子代理共享基础设施组结论一致，主代理未见反证）。
- `BoomerangDeliverySystem` 折返单口径改动未破坏技能 8 折返伤害；`AilmentEngine` `SyncAilmentSnapshot` / `AilmentTickDriver::Tick` 顺序修正对其余 DoT 来源的全局影响**尚无实机回归证据**（见 §5）。
- F-06 未发现专精节点修饰符泄漏到非本技能域。

---

## 5. 未验证风险 / 限制

1. H1 与 M1 均为**静态推导**，未在运行时复现；H1 需判定 513 式「有意重施法」与行为层重复交付的边界。
2. 子代理无 MCP 图谱工具，未执行 `check_index_coverage`；`assets/` 数据文件多为 `not_indexed`，已用 `rg`/`read`/`python` 直接核对。
3. 技能 3~12 在三次改动后**无自动化 feature_flags 位回归测试**（仅技能 1/2 实机复验）。
4. M6 位冲突当前被 `:997` 分流兜底，属**潜在**而非在线缺陷。
5. 训练木桩 `UntargetableComponent` 仅影响木桩实体（`GameUiCommandHandler.cpp:115/121`），对正常敌人无影响。

---

## 6. 建议修复顺序

1. **H1**：将 1011/1111/1211 的 `trigger_skill_id` 归零（交由行为层）或为引擎路径补齐与行为层等价的门控并去重；同步修正 `SkillContractRegistryTests.cpp:166/265/305` 的锁死断言，补引擎路径可证伪测试。
2. **M1**（575 单位）→ **M2**（434 投射物）→ **M3**（710 每点）→ **M4**（311 数据键）→ **L1**（334）——统一「数据键有消费者」口径并补负向/门控测试。
3. **M6**：为 `BeamChannelDeliverySystem.cpp:1179` 补 `skill_id==5` 门禁，或改用技能私有位段，消除潜在冲突。
4. **M7/M5**：纳入 F-06 后续专项（死位清理 / 双源统一 / R-2 口径复核）。
5. **L5**：按数据-文案一致性专项批量对齐（desc-vs-mech 漂移）。

---

## 7. 修复落地（2026-10-14）

用户裁定：**H1、M1 因需实机复现而留置，先处理静态已确认缺陷**。本轮修复 M2 / M3 / M4 / L1 / L3 / M6。

| 缺陷 | 位置 | 修复 | 验证 |
| --- | --- | --- | --- |
| M4 节点 311 数据键死 | `src/game/systems/skill/behaviors/BladeFormation.cpp:157-161` | `damage_penalty = 1 - mech(3, 311, "damage_penalty", 0.40)`；未点 311 时保持 1.0 | 新增用例 `[Functional] Skill 3 - Node 311 Infinite Sheath Damage Penalty` |
| L1 节点 334 硬编码 | `src/game/systems/skill/behaviors/BladeFormation.cpp:170-174` | `crush_stun_chance = min(1.0, mech(3, 334, "stun_chance_pct_per_point", 33.33)/100 * pts334)` | 既有用例断言更新为 `>= 0.999f`（数据线性封顶） |
| M3 节点 710 缺每点缩放 | `src/game/systems/skill/BeamChannelDeliverySystem.cpp:255-259` | `more *= 1 + mech(7, 710, "more_per_stack", 0.05) * pts710 * charge_stacks` | 新增用例 `710 per-point per-stack more scaling (M3)`（5 点/1 点 ≈ 1.6667） |
| L3 节点 750 牵引缺 dt | `src/game/systems/skill/BeamChannelDeliverySystem.cpp:863-864` | 牵引冲量补 `* dt`，与同文件 712 口径一致 | 新增用例 `750 pull impulse scales with dt (L3)` |
| M6 位 4096 无技能门禁 | `src/game/systems/skill/BeamChannelDeliverySystem.cpp:1176-1180 / :1209` | 新增 `barrageSkillId = beam.skill_id ? beam.skill_id : 5u`，仅 `==5u` 时读取巨剑特征位 | 由既有技能 5/7 用例回归覆盖 |
| M2 节点 434 对投射物失效 | `src/game/systems/skill/ProjectileSystem.cpp`（DeferredAction 末尾新增 `perfect_parry`；拦截块优先判定 `perfect_parry_ready`，消费者据此决定是否扣飞剑） | 完全招架路径消费充能、不消耗飞剑、消解投射物 | 新增用例 `[Integration] SkillSystem - BladeWard 434 perfect parry negates projectile` |

附带：因新增对 311/334 键的 C++ 消费点，`assets/data/skill_mechanics_schema.json` 的 manifest 排序发生变化；已按生成器重生成（`python scripts/gen_skill_mechanics_schema.py`），使 `tests/unit/SkillMechanicsKeySchemaTests.cpp:170` 通过。

**验证记录**：
- 构建：`build.bat novalidate`（RelWithDebInfo）成功。
- ctest 通过：`nmd.tests.ci.nonperf`、`nmd.tests.skill.unit`、`nmd.tests.skill.integration`、`nmd.tests.integration`、`nmd.tests.combat.unit`、`nmd.tests.combat.integration`。
- 新增 4 个用例单独执行：4 passed / 34 assertions。
- 注意：默认 `build.bat` 的预检 `gen_skill_mechanics_schema.py --check` 在 manifest 未重生成时会中止构建；重生成后 `--check` 返回 0。

**仍留置**：H1（1011/1111/1211 自触发双轨，需实机）、M1（节点 575 单位错误，需实机）。

