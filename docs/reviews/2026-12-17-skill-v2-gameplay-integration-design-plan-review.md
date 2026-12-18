# 技能框架 v2 实机落地与内容接入设计/计划审查

## 审查目标

审查新增的《技能框架 v2 实机落地与内容接入总设计文档》与《Skill Framework v2 Gameplay Integration and Content Plan》，确认其与当前代码库、数据资产、测试基线是否一致，并判断方案能否进入实施。

- 设计：[docs/designs/2026-12-17-skill-v2-gameplay-integration-and-content-design.md](../designs/2026-12-17-skill-v2-gameplay-integration-and-content-design.md)
- 计划：[docs/plans/2026-12-17-skill-v2-gameplay-integration-and-content-plan.md](../plans/2026-12-17-skill-v2-gameplay-integration-and-content-plan.md)

## 结论

`修改`

方案方向基本正确，Stage 1 的域隔离、Stage 3 的事件补齐、Stage 4 复用 `status_skill_ids` 链路、Stage 5 的获取闭环都能落到现有架构上，且没有引入新的 RenderGraph pass 或 UMR ABI 变更。但当前文档仍有 4 项 Blocker 和多项 High：Stage 1 的伪代码使用了不存在的字段/类型，Stage 2 的两个“常驻红灯”在当前工作区无法复现，Stage 3 的 `OnStun` 主语/宾语语义未拍板且 `OnSwordIntentGain` 不存在，Stage 4 的 3003–3005 映射错位、传奇词缀没有生产生成路径，Stage 5 的旧存档兼容承诺与 `SaveManager` 的严格版本拒绝冲突。按现状实施会出现编译失败、词缀挂错技能、数据配置不生效、旧档被拒绝等问题，因此不能提交，需先修订设计与计划。

## 审查轮次

首次审查（2026-12-17）。采用“5 个只读子代理 + 父代理逐条复核”的方式：

- A：架构与阶段契约；
- B：计划可执行性、测试与验收；
- C：技能/装备/存档代码事实（输出截断，后由父代理补核）；
- D：CombatEvent/VFX/GPU（原会话两次输出截断，未采信；另起窄范围只读代理复核 3 个关键点）；
- E：内容、成长与词缀映射。

未修改设计、计划或源码；未编译；测试使用既有 `bin/NoMoreDayTests.exe`（构建时间 2026-12-17 16:59，源码未改）。

## 输入

- 设计/计划文档；
- `docs/workflows/review.md`；
- 代码与资产：`src/game/foundation/data/SkillRegistry.hpp/.cpp`、`src/game/foundation/components/SkillDefs.hpp`、`src/game/application/ui/GameUiCommandHandler_SkillAstrolabe.cpp`、`src/game/contracts/CombatEvents.hpp`、`src/game/systems/skill/SkillSystem.cpp`、`src/game/systems/skill/ProcEngine.cpp`、`src/game/systems/skill/CapabilityAssembler.cpp`、`src/game/contracts/impl/StatsSystem.cpp`、`src/engine/render/GPUSkillEffectSystem.cpp/.hpp`、`src/engine/render/SkillVfxEvent.hpp`、`src/game/application/persistence/SaveManager.cpp`、`src/game/foundation/data/SaveData.hpp`、`src/game/systems/item/ItemFactory.cpp`、`src/game/systems/item/CraftingSystem.cpp`、`assets/data/status_skills.json`、`assets/data/legendary_affixes.json`、`assets/data/profession_talents.json`、`assets/data/astrolabe.json`；
- 测试证据：`bin/NoMoreDayTests.exe` 的 VFX Tier Matrix、ReleaseGate、`*Integration*` 全量运行结果；
- 项目图谱与 `rg`/源码交叉核对。

## 变更文件边界

本次审查未产生代码变更。工作区新增两份未跟踪文档：

```
?? docs/designs/2026-12-17-skill-v2-gameplay-integration-and-content-design.md
?? docs/plans/2026-12-17-skill-v2-gameplay-integration-and-content-plan.md
```

`opencode.json` 的 `plugin` → `plugins` 修改与本次方案无关，未纳入范围；计划 5.3 把它列为工作项属于范围泄漏（见 M-07）。

## 范围对齐

### 成立或可保留的部分

| 方案点 | 判断 | 说明 |
|---|---|---|
| Stage 1 用 `SkillRegistry` 谓词做单一事实源 | ✅ 方向正确 | `GetAllSkills()` 确实混合返回 1..99、1001..1010、2001..2003；`OverlayController`/`UISkillHub` 没有域过滤。谓词应集中在 Registry，避免 UI 各自硬编码。 |
| Stage 1 抽出图标首字/元素色兜底 | ✅ 方向正确 | `SkillHotbarController` 已有该逻辑，`UISkillHub`/`OverlayController` 缺回退；共享 Helper 合理。 |
| Stage 3 的 10 种事件清单 | ✅ 清单基本准确 | `CombatEvents.hpp` 已有对应工厂；在 `src/` 中排除测试后，这 10 种只有工厂定义、没有生产发射点。 |
| Stage 4 复用 `status_skill_ids` | ✅ 基础设施已存在 | `Affix`/`AffixDefinition` 已有字段并在 `ItemFactory::createAffix` 拷贝，`CapabilityAssembler` 已收集，`ItemSideTableData` 已随 v3 编解码往返；不需要重造存储链路。 |
| Stage 2 用 `vfxIdHash` 做 DataDriven 配方路由 | ✅ 方向正确 | `SkillSystem.cpp:334` 已把 `aux_skills.json` 的 `vfx_id` 哈希写入 `SkillVfxEvent::vfxIdHash`；GPU 侧尚未消费该字段，补消费者是正确方向。 |
| 不新增 RenderGraph pass、不改 UMR ABI、不放宽 B3 | ✅ 约束正确 | 与现有渲染/能力架构一致。 |
| Stage 5 的 32 槽压测与 `<0.15ms` 门限 | ✅ 可验收 | 指标明确，但需要先定义测量场景、采样方法和基线；当前没有任何 32 槽基线数据。 |

### 与现状不一致的部分

- Stage 2 的“双红灯常驻失败”在当前工作区不成立（见 H-01）。
- Stage 4 的 3003–3005 映射、`astrolabe.json` 数据源、`descriptionTemplate` 均与代码/资产不一致（见 B-03、H-05、H-12）。
- Stage 5 的旧档无损承诺与 `SaveManager` 的严格版本检查冲突（见 B-04）。
- Stage 1 的 `behavior_kind`、`hotbar.slots[].skill_id` 与实际字段不一致（见 B-01）。

## 发现项

### Blocker

#### B-01 Stage 1 合同使用了不存在的字段/类型，按伪代码无法编译

证据：

- 设计 `:61`、计划 `:43` 写 `skill.behavior_kind == SkillBehaviorKind::HardcodedBehavior`；
- 实际 `src/game/foundation/data/SkillRegistry.hpp:25` 是 `SkillExecutionMode execution_mode = SkillExecutionMode::HardcodedBehavior;`，枚举定义在 `src/game/foundation/components/SkillDefs.hpp:626-629`，没有 `SkillBehaviorKind` / `behavior_kind`；
- 计划/设计中的热键槽字段写成 `hotbar.slots[slot].skill_id`，实际 `SkillSlot` 的字段是 `uint32_t id`（`SkillDefs.hpp:541-545`），`GameUiCommandHandler_SkillAstrolabe.cpp:68` 使用 `active->slots[slot].id`；专精槽才是 `specialized_slots[i].skill_id`（同文件 `:74`、`:84`）；
- 校验用 `skillId != 0` 不够，代码已有 `INVALID_SKILL_ID` 哨兵，见 `GameUiCommandHandler_SkillAstrolabe.cpp:51-54`。

影响：Stage 1 的谓词、CommandHandler 伪代码与单测都会按错误字段编写，实施时必然返工。

修正：

- 改为 `execution_mode == SkillExecutionMode::HardcodedBehavior`；
- 热键槽用 `active->slots[slot].id`，专精槽用 `specialized_slots[i].skill_id`；
- 所有“空槽”判断统一用 `INVALID_SKILL_ID`，不要用 0；
- `CanAssignToSpecializationSlot` 增加 `!IsDerivedSubSkill(skill.id)` 的显式条件（见 M-04）。

#### B-02 Stage 4 的 50 条传奇词缀只有“名字/档位”，没有生产生成路径

证据：

- `assets/data/legendary_affixes.json` 共 50 条，字段只有 `id/type/nameTemplate/isPrefix/tiers/allowedTags`，没有 effect、trigger、cooldown、stack cap、status id 等运行时语义；
- `ItemFactory::IsRandomRollableAffix` 仅允许普通词缀 1..999（`src/game/foundation/components/ItemStats.hpp:169-172`，`ItemFactory.cpp:430` 跳过非随机词缀）；传奇 type 为 1001..1030 / 1101..1120；
- `ItemFactory::rollAffixes` 使用同一 Normal 候选池（`ItemFactory.cpp:488-504`），没有传奇专用生成路径；
- `CraftingSystem::fuseLegendary`（`src/game/systems/item/CraftingSystem.cpp:398-401`）只是把继承来的 affix 标 `isLegendary=true`，并不会生成传奇 type 的词缀；
- 设计 `:130` 期望“在 `ItemFactory` 生成带能力词缀”，但当前没有 unique/legendary 物品工厂入口，也没有掉落/打造来源。

影响：即使把 `status_skill_ids` 填进 JSON，玩家也无法通过正常 gameplay 获得这些词缀；Stage 4 的“50 条接入”会变成只读数据。

修正：

- 明确传奇物品的生产来源（unique drop table、传奇打造、Boss 掉落、任务奖励至少一种），并实现 `ItemFactory` 的传奇生成入口；
- 或在设计/计划中明确本期只做“数据登记 + 测试注入”，把生产获取放到后续阶段，避免 DoD 声称已接入；
- 增加端到端测试：玩家获得并装备一件带 `status_skill_ids` 的传奇，状态技能真实生效，卸装后移除。

#### B-03 Stage 4 的 3003–3005 映射错位，且数量/ID 口径不一致

证据：

- 设计 `:130` 与计划 `:77`：`leg_phoenix_rebirth→3003`、`leg_berserker_rage→3004`、`leg_fortress→3005`；
- `assets/data/status_skills.json` 实际：3003 移动堡垒、3004 凤凰涅槃、3005 狂战士之怒、3006 闪避光环、3008 闪避子状态；没有 3007；
- 计划 `:77` 还写了 `leg_life_on_kill→3006`，但 `legendary_affixes.json` 不存在 `leg_life_on_kill`；
- 设计 Batch1 的 24 条 + Batch2 的 8 条 + Batch3 的 12 条 + 速通 5 条 = 49，漏了 `leg_thunderlord`（JSON 中存在，`leg_thunderlord` 在 `legendary_affixes.json` 与 `legendary_affixes.md` 都有）；
- 设计 `:126` 称“常规 1–30、剑修 101–120”，实际 JSON type 是 1001..1030 / 1101..1120；这是文档口径错误，容易让实施按错 ID 段写代码。

影响：凤凰/狂战士/堡垒会挂反，3006/3008 被误用，`leg_life_on_kill` 直接查不到；50 条验收实际只有 49 条映射。

修正：

- 以 `status_skills.json` 的实际 id/name 建映射表，禁止按“顺序”推断；
- 明确 3006/3008 的语义：3006 是闪避光环，3008 是其子状态，只有需要“闪避光环”时才挂 3006；不要用 3008 冒充独立词缀；
- 为 3007 明确“预留/新增/不复用”，不要留隐形空洞；
- 补 `leg_thunderlord` 的批次与机制；
- 统一 type 段描述为 1001..1030 / 1101..1120，并在 `validate_json.py` 校验 50 条覆盖。

#### B-04 Stage 5 的旧存档兼容承诺与 `SaveManager` 的严格版本检查冲突

证据：

- `src/game/foundation/data/SaveData.hpp:17`：`CURRENT_CHARACTER_SAVE_VERSION = 4`；
- `src/game/application/persistence/SaveManager.cpp:842-846` 与 `:878-880`：`charData.header.version != CURRENT_CHARACTER_SAVE_VERSION` 直接 `LOG_ERROR` 并拒绝存档/备份，没有迁移分支；
- 设计 `:155` 承诺“旧存档加载时不因缺字段报错”，但没有说明是“保持 v4 + 可选字段默认值”还是“升 v5 + 迁移”；
- 若把 `unlocked_aux_skills` 直接加入 `NLOHMANN_DEFINE_TYPE_INTRUSIVE` 的必填字段，旧 JSON 缺少该 key 时会解析失败；若升 v5，则现有 v4 档会被上述检查直接拒绝。

影响：Stage 5 的“旧档无损”无法按当前代码成立，可能造成玩家旧档无法加载。

修正：

- 方案 A（推荐，若字段可缺省）：保持 `CURRENT_CHARACTER_SAVE_VERSION=4`，用 `value("unlocked_aux_skills", ...)` / `std::optional` 读取，写回时补默认值；增加 v4 旧档 golden fixture 测试；
- 方案 B（若必须升版）：升 v5，补 `v4→v5` 迁移分支和备份回滚测试，明确迁移失败策略；
- 在设计中写清 `unlocked_aux_skills`、`granted_active_skill_id` 的存储位置（CharacterSaveData / ItemSideTableData / 组件）和版本策略。

### High

#### H-01 Stage 2 的两个“常驻红灯”在当前工作区不可复现，2.2 的根因与测试代码矛盾

证据（2026-12-17 21:08–21:09，既有二进制，源码未改）：

- `bin\NoMoreDayTests.exe --test-case="*VFXTierMatrix*"`：1 case / 38 assertions，全过；
- `bin\NoMoreDayTests.exe --test-case="*ReleaseGate*"`：1 case / 482 assertions，全过，输出 `RELEASE_GATE_METRIC vram_proxy_delta_bytes=0`；
- `bin\NoMoreDayTests.exe --test-case="*Integration*"`：204 cases / 7818 assertions，全过，exit 0；
- `tests/integration/VFXTierMatrixIntegrationTest.cpp:115-122` 已显式把 `last_write_time` 增加 2 秒，然后才 `TryHotReload`；`VFXSequenceManager.cpp:581-584` 用 `ts > it->second` 判重。计划 `:50` 把失败归因于“同秒 mtime 粒度”与测试代码不符；
- ReleaseGate 的实际调用是 `GPUTexturePool.cpp:256` 的 `utils::GPUUtils::ClientWaitSync(entry.fence, 0, 0)`，封装在 `src/engine/render/GPUUtils.cpp:468-474` 只透传 flags；设计 `:79` 直接写 `glClientWaitSync` 不精确，但“未带 `GL_SYNC_FLUSH_COMMANDS_BIT`”这个方向仍可能成立。

影响：Stage 2 的优先级和 2.1/2.2 的修复对象建立在过期/环境相关的失败上；如果按文档实施，可能修一个已经通过的测试，真正的问题（DataDriven VFX 消费）反而被推迟。

修正：

- 先在相同 commit、相同构建配置（`RelWithDebInfo`）、相同驱动/CI 环境复现，附失败日志、二进制 hash、GPU/驱动信息；拿不到就删除 2.1/2.2 的“常驻失败”前提，改为“防御性加固/可选”；
- 2.2 的根因改写为“热重载变更检测的鲁棒性”，不要说“mtime 粒度导致当前测试失败”；
- 把 Stage 2 的主线收敛到 H-08 的 VFX 路由/预算，而不是两个已通过的测试。

#### H-02 Stage 3 的 `OnStun` 主客体语义未拍板，攻击方词缀不会命中

证据：

- `src/game/contracts/CombatEvents.hpp:384-394`：`CreateOnStun(target, stunner, duration)` 把被晕者写入 `evt.source`，致晕者写入 `evt.target`；
- `src/game/systems/skill/SkillSystem.cpp:1168` 的 proc 监听器优先取 `evt.source` 作为监听实体，即监听者是被晕者；
- `src/game/systems/skill/ProcEngine.cpp:393-401` 把 OnStun 当防御性事件，解析 `attacker=event.target`、`victim=event.source`；
- 设计 `:119` 已经提示“实施时需核对”，但没有给出决定；`CreateOnStun` 目前只有测试引用，没有生产发射。

影响：Batch2 及后续任何“致晕敌人时触发”的词缀会挂到被晕者身上，攻击方永远不触发；如果按防御语义使用，则攻击方词缀的设计目标不成立。

修正：

- 在设计中明确二选一：A) 攻击方词缀统一走 `evt.target` 派发；B) 新增 `OnStunEnemy`/`OnStunSource` 或在 `ProcEngine` 中按词缀归属显式选择 source/target；
- 单测同时覆盖“自身被晕”和“致晕敌人”两种监听者，断言触发/不触发；
- 在 Stage 3 的 29/29 验收中加入该双向矩阵。

#### H-03 `OnSwordIntentGain` 不存在，Batch1 的 13 条剑修词缀缺事件

证据：

- `src/game/contracts/CombatEvents.hpp` 的 `CombatEventType` 无 `OnSwordIntentGain`；`rg` 在 `src/`、`assets/`、`tests/` 无该符号；
- 设计 `:131` 的 Batch1 说明依赖 `OnSwordIntentGain`；`legendary_affixes.md` 中 13 条剑修词缀（`leg_endless_flow` 等）需要“剑意获取”触发；
- 现有可替代事件是 `OnResourceConsumed`（`CombatEvents.hpp:42`、`:481`），但需要资源类型/剑意识别。

影响：Batch1 的 13 条词缀无法按文档实现，29/29 事件覆盖也会因新增事件变成 30/30。

修正：

- 若“剑意获取”可归入资源消耗，使用 `OnResourceConsumed` 并在 `value`/`resource_id` 中区分剑意；
- 若必须独立语义，新增 `OnSwordIntentGain` 并把它纳入 Stage 3 的事件清单和 29/29 统计（改为 30/30 或明确“新增事件不计入原 29”）；
- 为 13 条词缀补触发条件、叠层上限、冷却、移除规则。

#### H-04 `OnLowHealth`/`OnFullHealth` 只依赖 UMR 生成的 DynamicStatWatch，状态技能单独挂载不会发射

证据：

- `src/game/systems/skill/CapabilityAssembler.cpp:776-836` 的 `RefreshDynamicStatWatch` 只遍历 `EntityModifierRuntimeComponent`（UMR）记录，按 LowHealth/FullHealth/Stationary/Moving/SwordRiding/HasBarrier 条件聚合 `watch_mask`；mask 为 0 时移除 `DynamicStatWatchComponent`（`:831-833`）；
- `src/game/contracts/impl/StatsSystem.cpp:560-573` 的 `UpdateDynamicWatches` 只遍历已有 `DynamicStatWatchComponent`，每 0.2 秒评估一次；
- 设计 `:116-117` 说“`StatsSystem::UpdateDynamicWatches` 与伤害结算后统一评估”，但没有定义“仅挂 status skill、没有对应 UMR 条件”的 watch 来源。

影响：只带 `OnLowHealth`/`OnFullHealth` 状态技能的装备不会创建 watch，事件永不发射；0.2 秒轮询还可能漏掉“瞬间满血”这种短暂边沿。

修正：

- 为拥有 LowHealth/FullHealth 状态技能的实体显式注册 `DynamicStatWatchComponent`，不要只依赖 UMR 条件；
- 或在伤害/治疗结算处直接做边沿+迟滞评估，`UpdateDynamicWatches` 仅作兜底；
- 单测覆盖：无 UMR 条件的 status skill、0.2 秒内回满、低血反复跨越阈值。

#### H-05 Stage 4 写错星盘数据源，运行时不会读取 `astrolabe.json`

证据：

- 设计 `:136` 要求写 `assets/data/astrolabe.json`；
- 实际运行时加载 `assets/data/profession_talents.json`：`src/game/foundation/data/AstrolabeConstants.hpp:46`、`AstrolabeRegistry.cpp:9-15`、`src/app/Game.cpp:257`；
- `assets/data/astrolabe.json` 只被 `tests/performance/StatsBenchmark.cpp:22` 加载，不是运行时星盘数据；
- `TalentData.hpp` 的解析器已支持 `status_skill_ids`（`TalentData.hpp:105,154,294,323,373,403`），但 `profession_talents.json` 当前没有该字段。

影响：按设计改 `astrolabe.json` 后，游戏内星盘不会生效；Stage 4 的“点亮星盘 → 技能生效”验收会失败。

修正：

- 改为编辑 `assets/data/profession_talents.json`，或明确 `astrolabe.json → profession_talents.json` 的生成脚本（`scripts/update_astrolabe_json.py` 目前只处理 `astrolabe.json` 的 trait_id，不生成 `profession_talents.json`）；
- 在 `validate_json.py` 中校验星盘 `status_skill_ids` 是否存在、是否指向合法 status skill；
- 增加“点亮节点 → 获得状态 → 重启读档仍生效”的集成测试。

#### H-06 符文之语 schema 没有 `status_skill_ids`，设计假设不成立

证据：

- `src/game/systems/item/RunewordSystem.hpp:16-47`：`RuneDefinition` / `RunewordDefinition` 使用 `AffixStats = std::map<std::string, float>`，没有 `status_skill_ids`；
- `RunewordSystem.cpp:265` 的 `applyRuneword` 只合并 affix stats，没有状态技能授予/移除；
- `assets/data/runes.json`、`runewords.json` 当前也没有 `status_skill_ids`。

影响：设计 `:142` 要求符文之语接入 status id，但 schema/应用链都不存在；直接写 JSON 不会生效。

修正：

- 给 `RuneDefinition`/`RunewordDefinition` 增加 `std::vector<uint32_t> status_skill_ids` 与 JSON 解析；
- 在 `applyRuneword`/移除路径调用 `CapabilityAssembler` 的授予/收回接口，并处理重复、卸下、读档；
- 补 `runes.json` / `runewords.json` 的字段和验证。

#### H-07 “禁止 aux 进专精槽”与现有 DataDriven 专精能力冲突

证据：

- 设计 `:65` 说通用主动技（1001..1010）无专精树，UI 禁用“拖入专精槽”；计划 `:44` 要求 `CanAssignToSpecializationSlot` 仅允许 HardcodedBehavior + 有专精树；
- 但 `SkillSpecializationBaker::BakeDataDriven`（`src/game/systems/skill/SkillSpecializationBaker.cpp:365-402`）接受 1000..2999，并读取 `specialized_slots[].bonus_levels`；
- `tests/unit/DataDrivenExecutorTests.cpp:402,445,563` 已把 1001 放进专精槽并断言加成。

影响：按设计实施会改变现有数据驱动专精行为并破坏测试；如果保留现有能力，Stage 1 的硬校验会拒绝合法配置。

修正：

- 明确产品策略：A) 确实禁止 aux 进专精槽，则同步修改 Baker、现有测试、存档迁移和 UI 文案；B) 允许无专精树的 aux 进专精槽（仅吃通用加成），则删除“禁用拖入”合同，改为“允许但提示无专精树”；
- 在设计中给出迁移/回归测试，不要只改 UI 过滤。

#### H-08 VFX 路由合同有不可达兜底，且 `vfxIdHash` 目前没有消费者

证据：

- `src/engine/render/GPUSkillEffectSystem.cpp:442-445` 的 `SubmitSkillEvent` 对 `skillId==0` 直接返回；设计 `:95` 的 `(vfxIdHash==0 && skillId==0)` 通用兜底因此不可达；
- `GPUSkillEffectSystem` 从未读取 `event.vfxIdHash`；`SkillVfxRecipeSelector` 只按 `skillId`/event/element 匹配；`vfxIdHash` 只在 `SkillVfxEvent.hpp:77` 定义、`SkillSystem.cpp:334` 写入；
- `SkillVfxEvent`（`SkillVfxEvent.hpp:64-78`）只有 `origin/target`，没有设计 `:98` 要求的 `targetPos/radius/duration`；
- 配方路径与 legacy 路径共用 `ResolveSkillCap`/`TrySubmitCapped`（`GPUSkillEffectSystem.cpp:876-890`、`:1092-1098`）；`ResolveSkillCap` 对 `skillId>=10` 返回 0（`:493` 附近），所以 aux 的 `1000..2999` 仍会被上限丢弃。设计 `:88` 的“解封 skillId>=10”是必要的，不是可选项；配方路径并不绕过上限。

影响：DataDriven 技能即使有 `vfx_id` 也不会命中配方；通用兜底永远不触发；`radius/duration` 无法传给 GPU；aux 技能会被 cap 丢弃。

修正：

- 删除 `(vfxIdHash==0 && skillId==0)` 兜底，改为“按 `vfxIdHash` 匹配 + 按 element/DeliveryKind 的通用配方”，并允许 `skillId` 非零；
- 在 `SkillVfxRecipeSelector` 增加 `vfxIdHash` 字段与匹配优先级，补 `aux_skills_v3.json` 的 13 个 vfx_id 覆盖测试；
- 给 `SkillVfxEvent` 增加 `target_pos/radius/duration`（或明确复用 `target` + 配方侧参数），并让 DeliverySystem 填充；
- 为 `1000..2999` 建立固定容量 cap 映射（64 槽），保留 0..9 的 `std::array` 快速路；不要只对 legacy 生效。

#### H-09 `granted_active_skill_id` 没有存储落点，物品二进制版本也未规划

证据：

- `src/game/systems/item/storage/ItemStorageTypes.hpp:155`：`ItemInstance` 有 `static_assert(sizeof(ItemInstance)==192)`；
- `ItemSideTableData`（同文件 `:162-187`）已有 `status_skill_ids`，但没有 `granted_active_skill_id`；
- `ItemPersistenceCodec.hpp:32`：`ITEM_STORE_BINARY_VERSION=3`；
- 设计 `:152-154` 只写“由物品定义/词缀授予”，没有说字段放在物品定义、词缀、SideTable 还是 ECS 组件；也没有说 `192B` 布局和 codec 版本怎么处理。

影响：若直接加进 `ItemInstance` 会破坏 192B 断言；若只加 JSON 定义，运行时物品实例拿不到；若加 SideTable，必须升 codec 版本并处理旧档。

修正：

- 明确放在 `ItemSideTableData`（推荐）或 `ItemDefinition` + 运行时组件，给出生命周期；
- 若改 `ItemSideTableData`，升 `ITEM_STORE_BINARY_VERSION` 到 4，补 v3→v4 迁移与旧档测试；
- 卸装清理要覆盖“其它装备/解锁列表仍授予”的情况，不能无条件清空热键槽；补 `INVALID_SKILL_ID` 写回测试。

#### H-10 Stage 1 只过滤列表，分页/悬停索引/图标注册仍会错位

证据：

- `OverlayController.cpp:384-438` 的技能菜单按全量列表构建，`:646` 附近用同一个索引做悬停/选择；
- `UISkillHub.cpp:231,526` 的网格/专精面板按全量 `GetAllSkills()` 构建；
- `GameUiHost.cpp:1006-1012` 按 `icon_id`（1001..2003）注册纹理；设计 `:71` 要求对缺失 PNG 做降级，但只改列表过滤不会改变图标注册和索引。

影响：过滤后如果仍用原始索引，悬停会指向错误技能，分页高度/滚动范围也可能越界；图标注册仍会为 2001..2003 打日志。

修正：

- 在 UI 层建立“过滤后的 view model”（`vector<const SkillData*>` 或 id 列表），分页、悬停、选择、图标注册全部基于同一 view model；
- 过滤发生在分页/索引之前，并加空列表/单元素/满页边界测试；
- `GameUiHost` 的图标注册按过滤后的集合或显式“允许缺失”列表处理，避免刷屏。

#### H-11 状态技能容量可能被 50 词缀 + 符文 + 星盘撑爆，缺少溢出策略

证据：

- `CapabilityAssembler.cpp:45`：`kMaxStatusIds=64`；`SkillStatusComponent.hpp:80`：`kMaxStatuses=32`；
- 设计 Stage 4 要接入 50 条传奇 + 星盘 + 符文，单件装备可能多个 status，玩家可同时佩戴多件；`AppendUnique` 满容量时丢弃/截断的行为没有在设计中定义；
- `status_skills.json` 当前 7 条，尚看不出压力；但 50 条词缀的合成/build 可能超过 32 个活跃 status。

影响：超出容量时可能静默丢失关键 status，且难以定位是哪个词缀被截断。

修正：

- 定义优先级/预算（按来源、按词缀稀有度、按剩余持续时间）和溢出日志/调试命令；
- 在 `validate_json.py` 或启动校验中断言单 build 的 status 数不超过上限；
- 增加 32/64 边界测试，明确“拒绝装备/替换最旧/告警”中的一种行为。

#### H-12 Tooltip 没有 `descriptionTemplate` 的读取路径

证据：

- 设计 `:142-143` 要求传奇词缀用 `descriptionTemplate` 生成机制说明；
- `ItemStats.hpp` 的 `Affix`（`:186-198`）只有 `type/value/tier/.../status_skill_ids`，没有描述字段；`AffixDefinition`（`:300-317`）只有 `nameTemplate`；
- `GetAffixDescriptionRef`（`:570`）只接收 `Affix`，传奇分支 `:695-704` 返回名称/占位文本，没有从定义读取模板的路径。

影响：Tooltip 只能显示名字，无法显示“触发条件/数值/冷却”，Stage 4 的“三者一致”验收不成立。

修正：

- 给 `AffixDefinition` 加 `descriptionTemplate`，`GetAffixDescriptionRef` 增加 definition 参数或按 `AffixType` 查 registry；
- 定义占位符（value/tier/cooldown/status name）和缺失值回退；
- 增加 Tooltip 快照测试（普通/传奇/未识别 type）。

### Medium

#### M-01 计划的测试命令无法按 L1/L2 选择用例

证据：

- 计划 `:285-291` 用 `ctest -R "<目标用例>"` 选 L1、`ctest -L "integration|vfx"` 选 L2；
- `tests/CMakeLists.txt` 的标签是 `ci;nonperf`、`unit;integration`、`gpu;contract;diagnostic`、`gpu-hardware` 等，没有 `vfx` 标签；
- doctest 用例名/标签过滤应通过测试二进制 `--test-case` / `--test-suite`，`ctest -R` 只匹配测试名（当前大量用例聚合在少数可执行目标中）。

影响：计划里的验证命令会跑全量或选不到目标，L1/L2 证据不可复现。

修正：改为 `bin\NoMoreDayTests.exe --test-case="*<name>*"` 或 `--test-suite`；L2 用实际标签（如 `-L "integration"` + `--test-case`），并在计划中写 expected count/assertions。

#### M-02 Batch3 的 12 条强定制词缀没有验收标准，计划任务也不原子

证据：

- 设计 `:132` 的 Batch3 包含 6 条特殊全局 + 6 条剑修行为，涉及自定义 Handler/子技；没有说明每条的效果、触发、数值、冷却、测试；
- 计划 4.4/4.5 把 Batch1/2/3 与星盘/符文混在一起，缺少单条词缀的完成定义；
- 设计 §10 把 Batch3 范围列为待决策项。

影响：Batch3 很容易变成“先挂 ID 再说”，无法验收；也会拖累 Stage 4 的整体完成度。

修正：把 Batch3 拆成独立子阶段，逐条给出 effect/trigger/cooldown/stack/status id 和测试；未决策前不计入 50 条 DoD。

#### M-03 获取/掉落/经济闭环缺失

证据：

- 设计 Stage 5 只写“解锁/装备授予入口”，计划 5.1 只写“训练场 NPC/调试命令”；没有掉落权重、保底、商店价格、解锁成本、重复获取处理；
- 设计 §10 把“通用技能获取侧重”列为待决策；
- 当前 `aux_skills.json` 的 1001..1010 只有定义，没有获取来源。

影响：Stage 5 的“实机可获取”只能靠调试命令，不能证明正常 gameplay 闭环。

修正：至少定义一条生产获取链（掉落/任务/商店/打造），给出权重/保底/成本/去重；若本期只做调试入口，DoD 应降级为“调试可获得”，不要写“实机可获取”。

#### M-04 Stage 1 的 `CanAssignToSpecializationSlot` 缺少“非派生子技”条件

证据：设计 `:61` 的条件只有 `execution_mode == HardcodedBehavior && GetSkillTree != nullptr`；`IsDerivedSubSkill` 是 2000..2999，若某个派生子技恰好是 Hardcoded 且有树，会误通过。

修正：增加 `!IsDerivedSubSkill(skill.id)`；补 2001..2003 的拒绝测试。

#### M-05 “29/29 真实发射”不可证伪

证据：设计 DoD `:307` 只写覆盖率 29/29；但 `CombatEventType` 有 29 种，部分事件可能在测试/工厂中存在而生产路径没有；A/B 报告都指出该指标缺少“真实调用点”和“负向不发射”断言。

修正：建立事件矩阵（事件 → 生产调用点 → 触发条件 → 监听者 → 负向断言），每个事件至少一个集成测试；29/29 以矩阵为准，不以枚举数或工厂数计数。

#### M-06 状态技能 ID 与符文 ID 共用 3001–3033 段，存在命名空间冲突风险

证据：`status_skills.json` 使用 3001..3008；`runes.json`/`runewords.json` 使用 3001..3033（C 报告与 `rg` 核对）；设计没有说明两个 registry 如何隔离。

修正：在文档中明确“status id 与 rune id 是不同命名空间”，或在数据校验中禁止跨表引用；UI/调试输出带来源前缀。

#### M-07 设计文档缺少替代方案、数据所有权与风险登记

证据：设计只有目标/合同/任务，没有“为什么选这个方案、放弃了什么、谁拥有字段、失败如何回滚”；review.md 的质量要求包含范围对齐与风险。

修正：补一节“替代方案与取舍”“数据所有权/生命周期”“兼容与回滚”“风险登记”，至少覆盖 Stage 4 的生成路径与 Stage 5 的存档策略。

#### M-08 计划 5.3 夹带无关的 `opencode.json` 工作区清理

证据：计划 `:275-277` 把“处理工作区遗留未提交 opencode.json”列入 Stage 5；该文件与技能方案无关，且是用户既有修改。

修正：从计划移除，改为独立的工作区清理事项；不要在功能分支里顺手改。

### Low

- L-01 计划中的路径有多处偏差：`src/game/systems/item/BladeFormation.cpp` 实际在 `src/game/systems/skill/behaviors/BladeFormation.cpp`；`src/game/systems/combat/BeamChannelDeliverySystem.cpp` 实际在 `src/game/systems/skill/BeamChannelDeliverySystem.cpp`；`src/game/foundation/data/CapabilityAssembler.cpp` 实际在 `src/game/systems/skill/CapabilityAssembler.cpp`；`src/game/foundation/data/ItemStats.hpp` 实际在 `src/game/foundation/components/ItemStats.hpp`。建议统一改为仓库真实路径，避免实施者按图索骥。
- L-02 设计/计划中的行号（如 `GPUTexturePool.cpp:241-305`、`VFXSequenceManager.cpp:582`、`SkillSystem.cpp:334`）多数可用，但 `glClientWaitSync` 直接调用点与封装调用点不一致；引用时以“封装函数 + 调用行”表述，避免误导。
- L-03 设计 `:126` 的 type 段“1–30/101–120”与 JSON 的 1001..1030/1101..1120 不一致，按 B-03 修正。

### 已排除的误报

A 报告曾把“`CapabilityDirty` 没有生产端”列为 Blocker。复核不成立：`CapabilityAssembler::ProcessDirtyEntities`（`src/game/systems/skill/CapabilityAssembler.cpp:993-1072`）除了 `CapabilityDirtyComponent`，还每帧遍历全部 `EquipmentComponent`（`:1022`）和 `AstrolabeComponent`（`:1031`），用 `ComputeSignature` 与 `CapabilitySignatureComponent`（`:1049`）比较后 `Rebuild`。因此装备/星盘变化不需要显式 dirty 生产者，Stage 1/4 不应按“补 dirty 生产者”实施。该条已在报告中排除，避免把子代理的误报带进方案。

## 最佳实践

1. **单一事实源 + 数据校验**：`SkillRegistry` 只保留一套域谓词；`validate_json.py` 校验 status id 存在、50 条传奇覆盖、批次合计、`leg_*` 引用、星盘/符文引用，构建期失败而不是运行期静默。
2. **事件矩阵测试**：每个 CombatEvent 一行：生产调用点、触发条件、source/target、监听者、正向/负向断言；`OnStun` 和 `OnReceiveAilment` 必须有双向用例。
3. **存档 golden 测试**：保留一份 v4 旧档 fixture，覆盖“缺字段加载/读档/写回/再加载”；若升 v5，补迁移与备份回滚。
4. **红灯先复现再修**：Stage 2 要先提交失败日志/CI 环境/二进制 hash；修复后用 `vram_proxy_delta_bytes==0` 和单跑/全量双证据收口。
5. **UI 先建 view model 再做过滤**：过滤、分页、悬停、图标注册共用同一列表，避免索引错位。
6. **内容 manifest 化**：50 条词缀每条显式记录 effect/trigger/cooldown/stack/status id/来源，禁止“只挂 ID”。

## 剩余风险

- 当前测试使用既有二进制，未重新 `build.bat RelWithDebInfo`；Stage 2 的失败可能是驱动/CI 环境相关，仍需一次干净构建 + 全量 `ctest` 复核。
- D 原会话两次输出截断，仅窄范围复核了 OnStun、VFX 兜底、health watch 三点；其余 29 事件的生产调用点未逐条审计，A/C 报告中部分结论仍属未完全验证。
- `profession_talents.json` 与 `astrolabe.json` 的双数据源/生成链路未完全确认；若 `profession_talents.json` 由脚本生成，需把生成步骤纳入计划。
- 32 槽性能、`attr ratio<=1.15` 没有基线数据；`<0.15ms` 目前只是目标值。
- `status_skill_ids` 的存储链路已存在，但当前数据为 0，实际收集/去重/卸下行为仍需集成测试证明。
- `OnStun` 的语义选择会直接影响 Batch2 词缀设计，属于产品/架构决策，不能留给实施者临场决定。

## 下一步

1. 先修订设计与计划：B-01（字段/API）、B-02（传奇生成路径）、B-03（状态 ID 映射/50 条）、B-04（存档策略）、H-01（Stage 2 前提）、H-02/H-03（OnStun/剑意事件）、H-05/H-06（星盘/符文数据源）、H-08/H-09（VFX/授予字段）。
2. 补三张表：状态技能 ID→词缀映射表、50 条词缀批次/机制/验收表、29 事件生产调用点矩阵。
3. 对 §10 的三项决策给出明确结论（获取侧重、Batch3 范围、VFX 打磨精度）；未决策前不要把这些工作计入 DoD。
4. 修订后重新走一次 design/plan 审查；通过后再进入实现。Stage 1 可在 B-01 修正后先行，Stage 2 必须等红灯基线复现，Stage 3 必须等 OnStun/剑意语义拍板，Stage 4 必须等生成路径和映射表，Stage 5 必须等存档策略。
