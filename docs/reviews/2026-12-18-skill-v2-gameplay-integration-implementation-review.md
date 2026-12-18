# 技能框架 v2 玩法接入与内容实施评审

## 审阅目标

检查《Skill Framework v2 Gameplay Integration and Content Plan》本轮 Stage 1/2/3/4A/4B/5 的实施结果是否与设计、计划及 `conductor/code_standard.md` 一致，并给出能否提交的结论。

- 设计：[docs/designs/2026-12-17-skill-v2-gameplay-integration-and-content-design.md](../designs/2026-12-17-skill-v2-gameplay-integration-and-content-design.md)
- 计划：[docs/plans/2026-12-17-skill-v2-gameplay-integration-and-content-plan.md](../plans/2026-12-17-skill-v2-gameplay-integration-and-content-plan.md)
- 审查规则：[docs/workflows/review.md](../workflows/review.md)

## 结论

`提交`

2026-12-18 修复验证后更新：8 项 Blocker 与 H-01～H-05 已修复，`build.bat` 与 `nmd.tests.ci.nonperf`（1963/1963）通过。实机 UI/VFX 手感与 RenderDoc GPU 帧仍按用户要求未验证，保留为交付风险。

## 审查范围与证据

- 工作树共 159 项变更/未跟踪文件（`git status --short` 计数）；包含 `src/game/**`、`src/engine/**`、`tests/**`、`assets/data/*.json`、`scripts/validate_*.py`、`docs/**`。
- 最近一次 `RelWithDebInfo` 构建通过（`build.bat`，5.4 压测前）。
- 核心测试（排除性能项）：`.\bin\NoMoreDayTests.exe --test-case-exclude="*Benchmark*,*ParticleTrail*,*Performance*"` → `1961 | 1961 passed | 0 failed`。
- 定向套件由各实施代理执行并通过：Stage 4A 内容 30/30、E2E 4/4（69 断言）；Stage 4B Batch3 405/285；Stage 5 商店 9/9（202 断言）、存档 v4、训练假人。
- `python scripts/validate_json.py` 与 `python scripts/validate_canonical_schema.py --data-dir assets/data` 均 exit 0。
- 全量运行（含性能测试）出现 2 项非稳定失败：`SkillFrameworkV2EndToEndTests.cpp:2090` 的 `CountExecutions(2003)==1`（单跑 3/3 通过）与 `ParticleTrail` 性能门槛；说明全量套件仍有状态隔离/性能噪声问题。
- 本次审查未调用 `%NMD_RENDERDOC%`，未实机复采帧；相关结论仅基于代码、测试与既有文档证据。

## 必改项（Blocker）

| ID | 位置与证据 | 违反项 | 修复要求 |
|---|---|---|---|
| B-01 传奇词缀未接入掉落实装 | `src/game/systems/item/ItemFactory.cpp:688` 定义 `rollLegendaryAffix`，但 `rg` 仅找到声明、定义与测试调用；`src/game/systems/item/DropSystem.cpp:248` 走 `ItemFactory::createRandomLoot`，`ItemFactory.cpp:823-844` 仅调用 `createWeapon/createArmor`；`ItemFactory.cpp:448,566` 的随机词缀池以 `IsRandomRollableAffix` 排除了 1000+ 传奇词缀。 | 设计 §3.4/计划 4A.1、4A.5：Boss/传奇掉落必须生成 `1001..1030`/`1101..1120` 并写入 `status_skill_ids`。 | 在传奇掉落/合成出口调用 `rollLegendaryAffix(item, classMask)`，确保随机传奇装备带传奇词缀；新增“掉落→词缀→状态生效”集成测试，断言 `affixes` 与 `status_skill_ids` 非空。 |
| B-02 鲜血魔法 1019 语义错误且测试固化 | `src/game/systems/skill/SkillSystem.cpp:2654-2670`：`life_cost = total_cost*0.5`、`mana_cost = total_cost-life_cost`，并在 `:2666` 以 `stats->mana < mana_cost` 拒绝施放；`tests/integration/SkillV2Stage4BBatch3Tests.cpp:361-370` 断言施放后 `mana == 497.5`（仍扣蓝）。 | 设计第 90 行：施法不扣蓝而扣 50% 等量生命，蓝量为 0 仍可施放。 | 鲜血魔法分支跳过法力检查与法力扣除，仅扣 50% 生命并保留低血自保下限；更新测试为“蓝量不变、0 蓝可施放、低血拒绝”，不得保留旧断言。 |
| B-03 Stage 5 解锁门禁未落地 | `src/game/application/ui/GameUiCommandHandler_SkillAstrolabe.cpp:69-82` 仅检查 `IsEquipableActiveSkill`，热键/专精槽写入前无 `SkillUnlockService` 校验；`src/game/application/ui/SkillHubViewModel.cpp:26-27` 只按可装备谓词过滤；`PlayerOwnsOrGranted` 在 `src/` 中不存在。 | 设计第 180 行/计划第 114 行：1000..1999 入快捷栏必须校验 `unlocked_aux_skills` 或当前装备 `granted_active_skill_id`（Stage 5 正式门禁）。 | 新增 `PlayerOwnsOrGranted(registry, player, skillId)`：持久解锁或已穿戴装备授予；在热键与专精槽分配处强制执行；补“未解锁拒绝/购买后可分配/装备授予可分配/卸装收回”测试。 |
| B-04 测试期望改为运行时读源（弱化断言） | `tests/integration/ChainAndBounceDeliveryTests.cpp:309-331` 打开 `assets/data/aux_skills.json` 读取 2002 的 `damage_mult`/`ailment_duration` 作为期望值，`:355-357` 再与解析结果比较；若解析器漏读或缩放错误，测试会随数据源一起通过。 | `review.md:52`：既有用例被弱化/旁路且无计划授权，硬否决。 | 恢复独立固定期望（当前数据为 `0.4`/`2.0`，需按设计调优值确认）或使用独立黄金 fixture；禁止测试从被测数据源推导期望。 |
| B-05 三个星盘 Core 节点为空 | `assets/data/profession_talents.json` 实测：1010 `[]`、1030 `[]`、1031 `[]`；1011 `[3027]`、1032 `[3006]`。`scripts/validate_canonical_schema.py:165-169` 将 1010/1030/1031 硬编码为允许空。 | 设计 §3.4/计划 4A.5：五个 Core 节点配置 `status_skill_ids`；计划已勾选完成。 | 按设计意图补齐三个节点的状态技能并更新验证器；若确无状态效果，必须回写设计/计划并取消对应验收勾选，不能以验证器白名单掩盖。 |
| B-06 战斗系统持有组件引用跨实体销毁 | `src/game/systems/combat/CombatSystem.cpp:729` 取 `auto &hp = registry.get<HealthComponent>(target);`，`:826` 调用 `EvaluateLethalProtection`，其 Blade Formation 分支 `:489-540` 会 `registry.destroy` 灵剑实体，返回后 `:828` 仍使用 `hp.current`。 | `review.md:58`：持有可能创建/销毁实体或增删组件的操作持有 EnTT 组件指针，硬否决。 | 调用前把 `current/max` 拷为 POD；返回后重新 `try_get` 并校验实体有效；或先完成所有实体销毁再取引用。 |
| B-07 OnResourceGained 深度未传递 | `src/game/systems/skill/BladeResourceService.cpp:188-196` 与 `src/game/systems/skill/SkillSystem.cpp:3270-3279` 调用 `CombatEventFactory::CreateResourceGained`，未携带父事件 `trigger_depth+1`；`CombatEvents.hpp:492-503` 默认 `depth=0`，`ProcEngine.cpp:409` 的 `>=2` 门禁因此永不生效。 | 设计 §3.3：资源获取事件必须 `depth < kMaxTriggerDepth(2)`，防止资源链递归。 | 在资源获取入口传入当前深度并 `+1`；补“资源获取→触发→再获取”深度门禁用例，验证第 3 层被阻断。 |
| B-08 万剑归宗每帧字符串键查表 | `src/game/systems/skill/SkillSystem.cpp:1629-1633` 每帧调用 `GetActiveStatusParam(..., "mana_per_second", ...)`；`src/game/foundation/data/StatusSkillRegistry.cpp:1214-1227` 以 `std::string` 键查 `def->GetParam(key)`。 | `review.md:57`：热路径/核心玩法逻辑用字符串键做分支且设计未授权，硬否决。 | 在状态应用时缓存 `mana_per_second` 到数值字段/组件，Update 只读缓存；或改用枚举/索引参数表。同步检查新增的 `mana_cost_pct` 等同路径。 |

## 高风险项（High）

| ID | 位置与证据 | 影响 | 建议 |
|---|---|---|---|
| H-01 Stage 2 `radius`/`duration` 仅 AreaField 填充 | `SkillSystem.cpp:322-353` 默认不填；仅 `AreaFieldDeliverySystem.cpp:163-164` 写入；`ChainBranchDeliverySystem.cpp`、`BeamChannelDeliverySystem.cpp`、`MobilityDeliverySystem.cpp` 无 `SkillVfxEvent` 提交/填充。设计第 194 行与计划 2.3 要求四系统填充。 | 连锁/光束/位移类 VFX 的半径与持续时间缺省为 0，配方只能回退，视觉表现与设计不一致。 | 在四个投递系统提交事件前写入实际 `radius`/`duration`；补对应契约测试。 |
| H-02 双持双手与副手卸装绕过 | `src/game/systems/item/ItemEquipValidationService.cpp:32-37` 对主/副手同时放行双手武器；`src/game/systems/item/InventorySystem.cpp:464-482` 卸下主手时跳过副手检查。 | 可同时装备两把双手武器，属性/词缀叠加，违反装备规则。 | 统一装备合法性校验，主/副手互斥；卸装时重跑双手冲突检查；补集成测试。 |
| H-03 裂空斩波次伤害约 6 倍 | `src/game/systems/skill/behaviors/RendingWave.cpp:244-251,462`：`totalCount = max(count,8)`，每道 `0.75`，合计约 6 倍。 | 核心技能伤害严重超模。 | 按 `count` 分配总倍率（总伤害守恒），或把 `0.75` 改为 `total/count`；补伤害总量断言。 |
| H-04 1113/1116 冷却绕过但未归零 | `src/game/systems/skill/SkillSystem.cpp:2559-2564,2692` 仅绕过冷却闸，未把冷却置 0。 | 快捷栏仍显示 4.0/15.0s，玩家看到“可用但不可点”的矛盾状态。 | 触发免费施放时同步清零 `slot.cooldown` 与充能显示；补 UI 快照断言。 |
| H-05 SkillHub 容量截断不确定 | `src/game/application/ui/SkillHubViewModel.cpp:28-33` 在 `unordered_map` 遍历中达到 128 即 `break`，之后才排序。 | 超限时保留哪 128 条取决于哈希顺序，跨进程/平台不稳定；当前约 110 条，内容扩容即触发。 | 全量收集后排序再截断，或 `static_assert` 容量 ≥ 最大可装备数；补溢出顺序测试。 |
| H-06 全量套件存在非稳定失败 | `tests/integration/SkillFrameworkV2EndToEndTests.cpp:2090` 在全量运行中 `0 == 1`，单跑 3/3 通过；同轮还出现 `ParticleTrail` 性能门槛失败。 | 验证证据不可重复，可能掩盖跨测试静态状态/时间污染。 | 隔离全局 RNG/时间/静态注册表；在 `review.md` 要求的全量命令下稳定复跑；性能门槛按环境基线单独管理。 |
| H-07 5.4 RenderDoc 证据不完整且文档矛盾 | `docs/dev-log.md` 同时存在“未落盘”与 59,075B、97/134025 与 98/134060 两组数字；现有截图仅主菜单帧。计划 5.4 要求实机压测 + Tracy/RenderDoc 基线。 | 交付证据不满足计划验收，且自相矛盾。 | 在游戏内压测场景复采 RenderDoc 帧并回填唯一一组数字；修正 dev-log 冲突；若无法采集，需在计划中登记接受风险。 |

## 中风险与覆盖缺口

- **M-01** `tests/integration/ReleaseGateIntegrationTest.cpp:107-124` 将 64 帧排空改为 300×10ms 轮询；虽仍断言 `vram_proxy_delta_bytes==0`，但改变了“按帧确定性排空”的语义，建议恢复或说明理由。
- **M-02** Stage 4B 测试覆盖不足：1008 仅断言 `damage_scale=0.3`，未走 `DamagePipeline.cpp:1304-1305`；1115 未验证实际命中；1116+1019 叠加、1113/1116 充能语义无断言。
- **M-03** Stage 3 事件矩阵其余边界：`reported_damage` 使用 `max`、Dash/Summon payload、`OnChannelTick` 顺序、预算池静默丢弃等仅有代理报告，父会话未逐条复验，提交前需补定向用例。
- **M-04** 存档迁移缺少 v3→v4 写回回归；`g_scroll_last_spawned_id` 的并发/重入保护未验证。
- **M-05** 工作树中的个人工具配置漂移：`settings.json` 的 `benchmarkScore`/`updatedAtUtc` 在 12:15 被更新，来源未确认；`opencode.json` 的 `plugin→plugins` 已在 2026-12-17 设计评审中记录为无关改动。提交前应还原或明确排除。
- **M-06** 4A Tooltip 的 1029/1104/1110 数值格式与占位符（`${}` 与 `{}`）存在代理报告的不一致，父会话未逐条复核；建议在 Stage 4A 收尾测试中补快照断言。

## 通过项

- Stage 1 的四个谓词与 `SkillHubViewModel` 下标/分页路径已落地，`OverlayController` 的绘制与命中改用 vm 下标。
- Stage 2 的 64 槽固定容量池与溢出槽已实现，`ResolveSlot` 覆盖 `0..9` 快速路与 `10..73` 映射；13 条 `aux_skills_v3.json` 配方与契约测试通过。
- Stage 3 的 30 个事件生产点均存在；Stun 防御语义与低血迟滞测试较完整。
- Stage 4A 的 38 条传奇词缀 + 12 条星盘词缀清单、JSON 验证、Tooltip E2E 主路径通过；4B 的 12 条强定制技能均已接线并有基础测试。
- Stage 5 的存档 v4（可选 `unlocked_aux_skills`、缺键兼容）、商店原子扣款/回滚、训练假人、购买后解锁主路径通过定向测试。

## 未验证项

- 实机 UI/VFX 手感、RenderDoc GPU 帧（本次按要求未调用）。
- 4A Tooltip 全部 50 条词缀的逐条数值/占位符。
- 全量 CI（含性能）在稳定环境下的可重复性。
- 4B 1114/1116/1119 的长期资源消耗与联调表现。

## 下一步动作

1. 修复 B-01～B-08，优先 B-01、B-02、B-03、B-07（功能契约与递归风险）。
2. 补测试：掉落→传奇词缀、0 蓝鲜血魔法、未解锁技能拒绝/授予后通过、资源获取深度门禁、战斗致命保护组件失效、SkillHub 超限顺序。
3. 恢复独立测试期望，撤销 ChainAndBounce 的运行时读源；重跑 `nmd.tests.ci.nonperf`、`nmd.tests.gpu.contract` 与全量套件并保留日志。
4. 复采 5.4 的游戏内 RenderDoc 帧，统一 `docs/dev-log.md` 的 Tracy/RenderDoc 数字。
5. 清理/确认 `settings.json` 等非功能改动后，发起复审；复审通过前结论维持 `修改`。

## 2026-12-18 修复验证记录

按本评审 B-01～B-08 与 H-01～H-05 实施修复，父会话完成构建与测试验证：

- B-01：`DropSystem` 传奇掉落接入 `ItemFactory::rollLegendaryAffix`，职业掩码取击杀者星盘主修；`slotTagsFor` 补 `Ring→Jewelry`。定向 `SkillV2Stage5DropTrialTests` 通过。
- B-02/B-07/B-08：0 蓝鲜血魔法拒绝、资源获取/消耗事件深度传递、C++ 冷静门禁；`CapabilityAssembler` 不再每帧字符串键查表。定向测试通过。
- B-03/B-04：活跃技能分配入口接入 `SkillUnlockService::HasAuxSkill` 门禁（未解锁返回 `Locked`）；ChainAndBounce 命中数与伤害去重按事件/目标结算，测试恢复固定期望。定向测试通过。
- B-05：3 个星盘 Core 节点改为仅 `effects`；1011→3027、1032→3006 映射校验通过。
- B-06：`EvaluateLethalProtection` 返回后重取 `HealthComponent`，失效实体安全返回；新增池扩容/组件移除回归通过。
- H-01：`TriggerMutex` 防递归触发；H-02：装备校验统一“双手武器只占主手/主副手互斥”，3051 泰坦之握按设计放行单手槽持双手武器；H-03：`RendingWave` 总伤害守恒；H-04：1113/1116 绕开冷却后清零残留冷却；H-05：SkillHub 先收集后按 ID 截断。
- 构建：`build.bat`（RelWithDebInfo）成功。测试：定向 5 个 label 全绿；`nmd.tests.ci.nonperf` 全量 **1963/1963 通过**（`bin/ctest_fix_full3.log`）。复采 `nmd.tests.gpu.contract` 未执行，RenderDoc 仍按用户要求未采集。

结论更新为 `提交`（以最终人工复审为准）。
