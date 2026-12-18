# 技能框架 v2 实机落地与内容接入分阶段实施计划（修订版）

**日期**: 2026-12-17  
**状态**: 已修订（与修订版设计文档 100% 同步，逐条闭环评审报告全部 B/H/M/L 意见）  
**前置基线**:
- 本期总设计文档: [2026-12-17-skill-v2-gameplay-integration-and-content-design.md](file:///D:/PRJ/NoMoreDay/docs/designs/2026-12-17-skill-v2-gameplay-integration-and-content-design.md)
- 上期设计基线: [2026-12-16-non-spec-skill-extension-and-yog-integration-design.md](file:///D:/PRJ/NoMoreDay/docs/designs/2026-12-16-non-spec-skill-extension-and-yog-integration-design.md)
- 上期计划: [2026-12-16-skill-framework-v2-umr-v3-and-yog-base-plan.md](file:///D:/PRJ/NoMoreDay/docs/plans/2026-12-16-skill-framework-v2-umr-v3-and-yog-base-plan.md)（P0–P4 已完成）
- 上期评审: [2026-12-17-skill-framework-v2-implementation-review.md](file:///D:/PRJ/NoMoreDay/docs/reviews/2026-12-17-skill-framework-v2-implementation-review.md)
- 本期首轮评审: [2026-12-17-skill-v2-gameplay-integration-design-plan-review.md](file:///D:/PRJ/NoMoreDay/docs/reviews/2026-12-17-skill-v2-gameplay-integration-design-plan-review.md)
- 传奇词缀设计草案: [legendary_affixes.md](file:///D:/PRJ/NoMoreDay/%E8%AE%BE%E8%AE%A1%E6%96%87%E6%A1%A3/legendary_affixes.md)

**总体目标**: 将已收口的技能框架 v2.0（Track A `1..99` + Track B `1000..3999` + UMR v3 + YOG 首包）推进至“UI 视图模型安全装配、DataDriven VFX 64 槽路由可见、30 种 `CombatEventType` 生产全发射、Stage 4A 38 条传奇/星盘/符文接入与 Tooltip 闭环、Stage 4B 12 条强定制独立演进、Stage 5 商店/掉落/赋技获取与双层存档兼容”。

**核心工程约束**:
- 遵循 `AGENTS.md`：UTF-8 编码、源码/标识符/日志英文、中文注释、构建统一 `.\build.bat RelWithDebInfo`（严禁 `debug`）。
- 零热路径堆分配：不改变 UMR v3 `64/24/64/16B` ABI，严守 `static_assert(sizeof(ItemInstance) == 192)`，不新增 RenderGraph Pass，不放宽 B3（P2 AD-8）无 Fence 超时禁删约束。
- 各 Stage 可独立合入、独立测试、独立回滚；Stage 4 依赖 Stage 3 的新增事件发射点，Stage 4B 独立于 Stage 4A DoD 演进；Stage 1 与 Stage 2/3 可并行分派。

---

## 阶段总览与依赖路线

```
Stage 1: SkillRegistry 谓词、UI ViewModel 前置过滤与专精槽契约 (P0)
   │
   ├──▶ Stage 2: Task 2.0 基线复核/加固 → 64 槽预算池 + 3 级 vfxIdHash 路由 + aux_skills_v3.json (P0)
   │
   └──▶ Stage 3: 补齐 10 种既有事件 + 新增 OnResourceGained（30/30 生产矩阵）+ 血线迟滞监听 (P1)
           │
           ▼
        Stage 4A: 传奇生成路径 + 38 条词缀（快轨5+Batch1 25+Batch2 8）+ profession_talents + Runeword + 溢出策略 + Tooltip (P0/P1)
           │
           ├──▶ Stage 4B (独立演进): Batch 3 12 条强定制/技能变形词缀（不阻塞 Stage 4A DoD）
           ▼
        Stage 5: 商店/掉落/装备赋技生产闭环 + 角色 v4 可选字段 + 物品二进制 v4 + 32 槽压测/Tracy/RenderDoc 收口 (P1/P2)
```

---

## 1. 实施思路与架构原理

### 1.1 Stage 1 — 域谓词、ViewModel 前置过滤与专精槽能力保留
- **根因与边界**: `SkillRegistry::Get().GetAllSkills()` 混合返回 `1..99`、`1001..1010` 与 `2001..2003`。`OverlayController.cpp:384-438`、`UISkillHub.cpp:231,526` 直接按全量列表建网格与分页，`OverlayController.cpp:646` 复用同索引做悬停命中，`GameUiHost.cpp:1006-1012` 按全量 `icon_id` 注册纹理。若仅改渲染过滤不重构索引源，会导致悬停错位、分页越界与日志刷屏。
- **实现原理**:
  - 在 `src/game/foundation/data/SkillRegistry.hpp/.cpp` 基于真实字段 `SkillData::execution_mode`（`SkillRegistry.hpp:25`，`SkillExecutionMode` 位于 `src/game/foundation/components/SkillDefs.hpp:626-629`）提供 4 个权威谓词：`IsDerivedSubSkill`、`IsEquipableActiveSkill`、`CanAssignToSpecializationSlot`（显式要求 `!IsDerivedSubSkill(skill.id)` 且允许 `1000..1999` 入专精槽以保留 `SkillSpecializationBaker::BakeDataDriven` 在 `src/game/systems/skill/SkillSpecializationBaker.cpp:365-402` 的 `bonus_levels` 加成能力）、`HasSpecializationTree`。
  - 在 `src/game/application/ui/GameUiCommandHandler_SkillAstrolabe.cpp` 严格读写 `active->slots[slot].id`（`:68`）、`active->specialized_slots[i].skill_id`（`:74,:84`），空槽统一使用 `NoMoreDay::INVALID_SKILL_ID`（`:51-54`）。
  - 在 UI 层构造过滤后的 `SkillHubViewModel`，分页、悬停索引、点击选择与 `GameUiHost` 纹理注册全部基于同一 ViewModel；从 `src/game/application/ui/SkillHotbarController.cpp:40-58` 抽离共享 UTF-8 首字 + 元素色兜底 Helper。

### 1.2 Stage 2 — 前置基线复核加固与 64 槽 3 级 VFX 消费打通
- **前提修正（H-01 / L-02）**: 既有二进制运行 `VFXTierMatrixIntegrationTest`（1/38）与 `ReleaseGateIntegrationTest`（1/482，`vram_proxy_delta_bytes=0`）均已通过，取消“常驻红灯”假设。设立前置 **Task 2.0**：先以 `.\build.bat RelWithDebInfo` 洁净构建复核基线，再对 `src/engine/render/resources/GPUTexturePool.cpp:256` 调用的封装函数 `utils::GPUUtils::ClientWaitSync`（实现见 `src/engine/render/GPUUtils.cpp:468-474`）补充 `GL_SYNC_FLUSH_COMMANDS_BIT` 防御性加固（严守 B3 禁止超时强删），并对 `src/engine/vfx/VFXSequenceManager.cpp:581-584` 的 `ts > it->second` 判重增强内容哈希/鲁棒性。
- **核心渲染主线（H-08）**:
  - 扩展 `src/engine/render/SkillVfxEvent.hpp:64-78` POD 结构新增 `radius` / `duration`，由 `ChainBranchDeliverySystem.cpp`、`AreaFieldDeliverySystem.cpp`、`BeamChannelDeliverySystem.cpp`、`MobilityDeliverySystem.cpp` 填入。
  - 重构 `src/engine/render/GPUSkillEffectSystem.hpp/.cpp` 中配方与 legacy 共享的 `ResolveSkillCap`/`TrySubmitCapped`（`:476-521`, `:876-890`, `:1092-1098`）：保留 `0..9` 快速路径，为 `1000..2999` 建立 64 槽零堆定容预算池 + 独立溢出兜底槽（`LOG_WARN_ONCE`），消除对 `skillId >= 10` 返回 `0` 吞事件的问题。
  - 删除不可达的 `(vfxIdHash == 0 && skillId == 0)` 规则（因 `GPUSkillEffectSystem.cpp:442-445` 拦截 `event.skillId == 0u`），在 `SkillVfxRecipeSelector` 实现 3 级路由：`skillId` 精确 -> `vfxIdHash` 精确（消费 `SkillSystem.cpp:334` 写入） -> `matchAnySkill: true` + 元素/事件通用回退；加载 `assets/data/vfx/aux_skills_v3.json` 覆盖 13 个 `vfx_id`，零新增 RenderGraph Pass。

### 1.3 Stage 3 — 30/30 战斗事件生产发射与无 UMR 依赖血线监听
- **事件语义与反递归**:
  - `OnStun` 保持防御语义（`evt.source = stunnedTarget`, `evt.target = stunner`，与 `src/game/systems/skill/ProcEngine.cpp:393-398` `isDefensiveEvent` 一致）；攻击方“致晕敌人时触发”监听 `OnApplyAilment` 并过滤 `AilmentType::Stun`。
  - 在 `src/game/contracts/CombatEvents.hpp` 新增第 30 种通用事件 `CombatEventType::OnResourceGained` 与工厂 `CombatEventFactory::CreateResourceGained`，在 `src/game/systems/skill/BladeResourceService.cpp` 与 `SkillSystem::GainSwordIntent` 发射，替代不存在的剑意专用事件。
  - 补齐其余 10 个既有未发射事件（`AilmentEngine.cpp:691,711,718,727,737,772`、`GameplayState.cpp:550`、`BeamChannelDeliverySystem.cpp`、`InventorySystem.cpp:1160-1176`、`src/game/systems/skill/behaviors/BladeFormation.cpp:300` 等），全部受 `depth < kMaxTriggerDepth (2)` 约束。
- **血线阈值监听闭环（H-04）**: 扩展 `CapabilityAssembler::RefreshDynamicStatWatch`（`src/game/systems/skill/CapabilityAssembler.cpp:777-836`）扫描 `SkillStatusComponent` / `TriggerRuleComponent` 的 `OnLowHealth` / `OnFullHealth` 监听者并自动注册 `DynamicStatWatchComponent`；伤害/治疗统一出口同步评估迟滞边沿（`<=0.35 / >=0.40`；`>=0.999 / <=0.95`），`src/game/contracts/impl/StatsSystem.cpp:560-573` 作兜底。

### 1.4 Stage 4A / 4B — 传奇生产链路、星盘/符文之语接入、溢出仲裁与 Tooltip
- **生产生成与融合保留（B-02）**: 保持 `ItemFactory::IsRandomRollableAffix` 仅滚普通词缀 `1..999`；在 `src/game/systems/item/ItemFactory.cpp` 新增 `rollLegendaryAffix`，接入 `src/game/systems/item/DropSystem.cpp` Boss/传奇掉落出口，并在 `src/game/systems/item/CraftingSystem.cpp` `fuseLegendary` 完整保留 `status_skill_ids` 与 `granted_active_skill_id`。不新增冗余 `CapabilityDirty` 生产者（已由 `CapabilityAssembler.cpp:993-1072` `ComputeSignature` 覆盖）。
- **内容分层推进（B-03 / M-02）**:
  - **Stage 4A（核心 DoD 38 条）**：先直连既有 `3001..3005` 快轨 5 条（严格按 `status_skills.json`：`3003->leg_fortress`、`3004->leg_phoenix_rebirth`、`3005->leg_berserker_rage`，`3007` 保留空槽，`3006+3008` 归星盘/符文）；随后完成 Batch 1 25 条（`3010..3034`，含 `1003 leg_thunderlord`、保留 `1101 leg_endless_flow` 的 `modifierRecordIds:[1001001]`）与 Batch 2 8 条（`3040..3047`）。离线编译用 `scripts/gen_modifier_runtime_v2.py`（或兼容入口 `scripts/gen_modifier_runtime.py`），校验用 `scripts/validate_json.py` 与 `scripts/validate_canonical_schema.py`。
  - **Stage 4B（独立演进 12 条）**：Batch 3（6 条全局规则 `1008,1014,1017,1019,1020,1030` + 6 条剑修变形 `1112,1113,1114,1115,1116,1120`）拆为 12 个独立原子任务，逐条按独立验收标准合入，不阻塞 Stage 4A。
- **星盘、符文之语与命名空间隔离（H-05 / H-06 / M-06）**:
  - 编辑运行时权威源 `assets/data/profession_talents.json`（`src/game/foundation/data/AstrolabeConstants.hpp:46` `TALENT_DATA_PATH`）Core 节点 `1010,1011,1030,1031,1032`（`1032` 绑定 `3006` 闪避光环），不改仅用于性能基准的 `assets/data/astrolabe.json`。
  - 扩展 `src/game/systems/item/RunewordSystem.hpp/.cpp` 的 `RuneDefinition`/`RunewordDefinition` 与 `assets/data/runes.json`/`assets/data/runewords.json` 增补 `status_skill_ids` 并注入 `CapabilityAssembler`；强制隔离符文 ID（`3001..3033`）与状态技能 ID（`3000..3999`）命名空间。
- **容量溢出与 Tooltip（H-11 / H-12）**: 在 `CapabilityAssembler` 实现 4 级确定性裁剪优先级（`LethalProtection > EquipmentAffix/Runeword > Astrolabe > TimedBuff/AuraChild`，同级按 ID 升序）+ `LOG_WARN` + `overflow_drop_count`；在 `src/game/foundation/components/ItemStats.hpp:300-317` `AffixDefinition` 新增 `descriptionTemplate`，在 `ItemFactory.cpp:153` 注册 `GetAffixDescriptionLookup()` 供 `GetAffixDescriptionRef`（`:570-708`）渲染并回退 `nameTemplate`。

### 1.5 Stage 5 — 生产获取闭环、双层存档兼容与 32 槽压测收口
- **双层存档兼容（B-04 / H-09）**:
  - 保持 `CURRENT_CHARACTER_SAVE_VERSION = 4`（`src/game/foundation/data/SaveData.hpp:17`），在 `CharacterSaveData` 增加可选 JSON 字段 `unlocked_aux_skills`（缺键默认空，兼容 `SaveManager.cpp:842-846,878-880`）。
  - 保持 `sizeof(ItemInstance) == 192`（`src/game/systems/item/storage/ItemStorageTypes.hpp:155`），在 `ItemSideTableData`（`:162-192`）新增 `granted_active_skill_id = INVALID_SKILL_ID`，将 `ITEM_STORE_BINARY_VERSION`（`src/game/systems/item/storage/ItemPersistenceCodec.hpp:32`）从 `3` 升至 `4` 并保留 `ITEM_STORE_MIN_READABLE_VERSION = 2`（`:37`）。
- **生产获取闭环（M-03）**: 主城技能训练师 NPC 商店（阶梯定价、限购 1 次、重复 50% 退金）+ `DropSystem.cpp` 精英/Boss 通用技能卷轴掉落池 + 装备 `granted_active_skill_id`（卸装按“未解锁且无他件授予”条件置 `INVALID_SKILL_ID`）+ 训练场不落盘临时试用开关。

---

## 2. 关键伪代码与接口草图引导

> 仅提供数据契约与逻辑骨架（非完整可编译代码），实施阶段按真实上下文展开。

### 2.1 Stage 1 — 域谓词、ViewModel 与命令硬校验（闭环 B-01 / H-07 / H-10 / M-04）

```text
// src/game/foundation/data/SkillRegistry.hpp/.cpp
fn IsDerivedSubSkill(skillId: uint32) -> bool:
  return skillId >= 2000 && skillId < 3000

fn IsEquipableActiveSkill(skill: SkillData) -> bool:
  return !IsDerivedSubSkill(skill.id) &&
         (skill.id < 100 || (skill.id >= 1000 && skill.id < 2000))

fn CanAssignToSpecializationSlot(skill: SkillData) -> bool:
  // 允许 1..99 与 1000..1999 进专精槽享受 bonus_levels，显式拦截 2000..2999 派生子技
  return !IsDerivedSubSkill(skill.id) && IsEquipableActiveSkill(skill)

fn HasSpecializationTree(skillId: uint32) -> bool:
  skill = GetSkill(skillId)
  return skill != null &&
         skill.execution_mode == SkillExecutionMode::HardcodedBehavior &&
         GetSkillTree(skillId) != null

// src/game/application/ui/GameUiCommandHandler_SkillAstrolabe.cpp
fn ExecuteSkillAssign(target, slotIndex, skillId) -> bool:
  if skillId == INVALID_SKILL_ID:
    assign INVALID_SKILL_ID to target slot; return true
  skill = SkillRegistry::Get().GetSkill(skillId)
  if skill == null: return false
  if target == Hotbar:
    if !IsEquipableActiveSkill(*skill) || !PlayerOwnsOrGranted(skillId):
      LOG_WARN("Blocked invalid skill {} for hotbar", skillId); return false
    active->slots[slotIndex].id = skillId
  else if target == Specialized:
    if !CanAssignToSpecializationSlot(*skill):
      LOG_WARN("Blocked invalid skill {} for spec slot", skillId); return false
    active->specialized_slots[slotIndex].skill_id = skillId
  return true

// OverlayController / UISkillHub / GameUiHost: 先过滤构建 ViewModel 再分页/索引/注册图标
fn BuildSkillHubViewModel(registry, player) -> SkillHubViewModel:
  vm.entries = [s for s in SkillRegistry::Get().GetAllSkills() if IsEquipableActiveSkill(s)]
  vm.pageCount = ceil(len(vm.entries) / kPageSize)
  // 悬停索引、点击选择与图标注册全部索引 vm.entries，严禁使用全量原始下标
```

### 2.2 Stage 2 — Fence 刷出、64 槽零堆预算池与 3 级 VFX 路由（闭环 H-01 / H-08 / L-02）

```text
// src/engine/render/resources/GPUTexturePool.cpp:256 -> utils::GPUUtils::ClientWaitSync (GPUUtils.cpp:468-474)
fn ProcessRetireQueue():
  for entry in m_retireQueue:
    // 严守 B3/AD-8：只允许带 GL_SYNC_FLUSH_COMMANDS_BIT 轮询，严禁无 fence 超时强删
    status = utils::GPUUtils::ClientWaitSync(entry.fence, GL_SYNC_FLUSH_COMMANDS_BIT, 0)
    if status == GL_ALREADY_SIGNALED || status == GL_CONDITION_SATISFIED:
      DeleteSync(entry.fence); ReleaseTexture(entry); erase(entry)

// src/engine/render/GPUSkillEffectSystem.hpp/.cpp
// SkillVfxEvent 新增 POD 字段: float radius = 0.0f; float duration = 0.0f;
fn ResolveBudgetSlot(skillId: uint32) -> uint32:
  if skillId < 10: return skillId                       // 0..9 专精快速路
  return FindOrInsertFixedPool64(skillId, kOverflowSlot) // 零堆 64 槽固定映射 + 溢出槽告警

fn SelectVfxRecipe(evt: SkillVfxEvent) -> const SkillVfxRecipe*:
  // 注意: SubmitSkillEvent 已在 :443 拦截 skillId == 0u，严禁依赖 skillId == 0 兜底
  if r = MatchTier1_ExactSkillId(evt.skillId, evt.eventType, evt.elementType): return r
  if evt.vfxIdHash != 0:
    if r = MatchTier2_ExactVfxHash(evt.vfxIdHash, evt.eventType, evt.elementType): return r
  return MatchTier3_MatchAnySkillFallback(evt.eventType, evt.elementType) // matchAnySkill == true
```

### 2.3 Stage 3 / 4 / 5 — 血线监听、事件新增、溢出仲裁与存档兼容（闭环 H-02..H-04 / H-09 / H-11 / B-04）

```text
// Stage 3: CapabilityAssembler::RefreshDynamicStatWatch (CapabilityAssembler.cpp:777-836)
fn RefreshDynamicStatWatch(reg, entity):
  mask = CollectUmrDynamicWatchMask(reg, entity)
  if HasStatusOrTriggerListening(reg, entity, OnLowHealth):  mask |= WatchLowHealth
  if HasStatusOrTriggerListening(reg, entity, OnFullHealth): mask |= WatchFullHealth
  UpdateOrRemoveDynamicStatWatchComponent(reg, entity, mask)

// HP 变化统一同步出口 (CombatSystem / StatsSystem)
fn OnEntityHealthChanged(reg, entity, hp, maxHp):
  if !HasHealthWatch(reg, entity) || maxHp <= 0: return
  ratio = hp / maxHp
  if !state.wasLow && hp > 0 && ratio <= 0.35:  state.wasLow = true;  Dispatch(CreateOnLowHealth(...))
  else if state.wasLow && ratio >= 0.40:        state.wasLow = false
  if !state.wasFull && ratio >= 0.999:          state.wasFull = true; Dispatch(CreateOnFullHealth(...))
  else if state.wasFull && ratio <= 0.95:       state.wasFull = false

// Stage 4: CapabilityAssembler 容量裁剪 (kMaxStatusIds=64 / kMaxStatuses=32)
fn TrimStatusesByPriority(candidates):
  stable_sort(candidates, by: (PriorityRank(src), status_skill_id asc))
  // PriorityRank: 0=LethalProtection, 1=EquipmentAffix/Runeword, 2=Astrolabe, 3=TimedBuff/AuraChild
  if len(candidates) > kMaxStatuses:
    overflow_drop_count += len(candidates) - kMaxStatuses
    LOG_WARN("Status capacity exceeded ({}/{}), dropped lowest priority entries", len(candidates), kMaxStatuses)
    candidates.resize(kMaxStatuses)

// Stage 5: 角色 v4 可选字段 + 物品侧表 v4 升级 + 卸装清理
fn CharacterSaveData::from_json(j, data): // CURRENT_CHARACTER_SAVE_VERSION 保持 4
  if j.contains("unlocked_aux_skills"): j.at("unlocked_aux_skills").get_to(data.unlocked_aux_skills)
  else: data.unlocked_aux_skills.clear()

fn OnUnequipItem(reg, player, itemSideTable):
  sid = itemSideTable.granted_active_skill_id
  if sid != INVALID_SKILL_ID && !IsUnlocked(player, sid) && !AnyOtherEquippedItemGrants(player, sid):
    for slot in active->slots:
      if slot.id == sid: slot.id = INVALID_SKILL_ID
```

---

## 3. 分阶段原子任务拆分

### Stage 1：技能域谓词、UI ViewModel 前置过滤与专精槽契约（闭环 B-01 / H-07 / H-10 / M-04）
- [x] **1.1 技能域谓词抽离**: 在 `src/game/foundation/data/SkillRegistry.hpp/.cpp` 新增 `IsDerivedSubSkill`、`IsEquipableActiveSkill`、`CanAssignToSpecializationSlot`（含 `!IsDerivedSubSkill(skill.id)`，允许 `1..99` 与 `1000..1999` 入专精槽）与 `HasSpecializationTree`（检查 `execution_mode == SkillExecutionMode::HardcodedBehavior && GetSkillTree(id) != nullptr`）。
- [x] **1.2 UI 过滤前置与 ViewModel 统一**: 在 `src/game/application/ui/OverlayController.cpp`、 `src/game/application/ui/UISkillHub.cpp` 与 `src/game/application/ui/GameUiHost.cpp` 先构建过滤后的 `SkillHubViewModel` 再做分页、悬停/点击索引与图标纹理注册；无专精树技能在专精面板展示“通用主动技：享受专精槽等级加成，无专属天赋树”提示卡。
- [x] **1.3 命令层装配硬拦截**: 更新 `src/game/application/ui/GameUiCommandHandler_SkillAstrolabe.cpp` `ExecuteSkillAssign`，热键槽写 `active->slots[slot].id`、专精槽写 `active->specialized_slots[i].skill_id`，空槽统一 `NoMoreDay::INVALID_SKILL_ID`，严禁 `2000..2999` 与 `3000..3999` 写入任何槽位。
- [x] **1.4 共享图标缺失回退与日志降噪**: 从 `src/game/application/ui/SkillHotbarController.cpp:40-58` 抽离 UTF-8 首字 + 元素色底板 Helper 供三端复用；`GameUiHost.cpp` 对 `2001..2003` 不再尝试注册纹理或放入显式允许缺失表以消除日志刷屏。
- [x] **1.5 Stage 1 单元与边界回归测试**: 覆盖 `2001..2003` 拒绝进热键/专精槽、`1001..1010` 允许进专精槽并保留 `BakeDataDriven` `bonus_levels`、`SkillHubViewModel` 空列表/单元素/满页索引边界测试。

### Stage 2：Task 2.0 基线复核加固与 DataDriven VFX 消费打通（闭环 H-01 / H-08 / L-02）
- [x] **2.0 洁净构建基线复核与防御性加固**: 执行 `.\build.bat RelWithDebInfo` 并复核 `ReleaseGateIntegrationTest`（`vram_proxy_delta_bytes == 0`）与 `VFXTierMatrixIntegrationTest` 单跑/全量结果；在 `src/engine/render/resources/GPUTexturePool.cpp:256` 调用封装函数 `utils::GPUUtils::ClientWaitSync`（`src/engine/render/GPUUtils.cpp:468-474`）传 `GL_SYNC_FLUSH_COMMANDS_BIT`（严守 B3 禁超时强删）；在 `src/engine/vfx/VFXSequenceManager.cpp:581-584` 增强热重载变更检测鲁棒性。
- [x] **2.1 扩展 `SkillVfxEvent` 与 64 槽零堆预算池**: 在 `src/engine/render/SkillVfxEvent.hpp:64-78` 新增 POD 字段 `radius` / `duration`；重构 `src/engine/render/GPUSkillEffectSystem.hpp/.cpp` 共享的 `ResolveSkillCap`/`TrySubmitCapped` 为 64 槽固定容量无堆池（保留 `0..9` `std::array` 快速路 + 独立溢出兜底槽与 `LOG_WARN_ONCE`），解除 `skillId >= 10` 返回 `0` 的阻断。
- [x] **2.2 3 级 `SkillVfxRecipeSelector` 路由与多文件加载**: 删除不可达的 `skillId == 0` 兜底规则，按 `skillId` 精确 -> `vfxIdHash` 精确（消费 `SkillSystem.cpp:334` 写入） -> `matchAnySkill: true` + `elementType`/`eventType` 通用回退实现 3 级路由；在 `GPUSkillEffectSystem::Init` 加载新增资产 `assets/data/vfx/aux_skills_v3.json`。
- [x] **2.3 编写 13 个 `DataDriven` VFX 配方与投递参数透传**: 创建 `assets/data/vfx/aux_skills_v3.json`（与 `assets/data/vfx/blade_ascendant_v3.json` 同 schema）覆盖 `assets/data/aux_skills.json` 全部 13 个 `vfx_id`；补全 `ChainBranchDeliverySystem.cpp`、`AreaFieldDeliverySystem.cpp`、`BeamChannelDeliverySystem.cpp`、`MobilityDeliverySystem.cpp` 的 `radius`/`duration` 填充。
- [x] **2.4 Stage 2 GPU/VFX 契约测试**: 补齐 13 个 `vfx_id` 配方命中测试、64 槽不丢事件测试与 `matchAnySkill` 回退测试，确认零新增 RenderGraph Pass 与 `nmd.tests.gpu.contract` / `nmd.tests.ci.nonperf` 0 failed。

### Stage 3：30/30 `CombatEventType` 生产发射与血线边沿监听（闭环 H-02 / H-03 / H-04 / M-05）
- [x] **3.1 新增第 30 事件 `OnResourceGained`**: 在 `src/game/contracts/CombatEvents.hpp` 新增 `CombatEventType::OnResourceGained` 与 `CombatEventFactory::CreateResourceGained`，接入 `src/game/systems/skill/BladeResourceService.cpp` 与 `SkillSystem::GainSwordIntent` 等资源正向获取出口。
- [x] **3.2 `OnApplyAilment` / `OnReceiveAilment` / `OnStun`**: 在 `src/game/systems/combat/AilmentEngine.cpp:691,711,718,727,737,772` 成功落地分支发射；`OnStun` 保持防御语义（`source=stunnedTarget`, `target=stunner`），攻击方致晕词缀统一监听 `OnApplyAilment(Stun)`，遵循 `depth < 2`。
- [x] **3.3 `OnManaSpent` 与 `OnChannelTick`**: 提取统一 `SpendManaAndEmit` 收敛 `src/game/systems/skill/SkillSystem.cpp` 与 `src/game/systems/skill/BeamChannelDeliverySystem.cpp` 扣蓝点（`actualSpent > 0` 才发射）；在 `BeamChannelDeliverySystem.cpp` 固定周期结算点发射 `OnChannelTick`。
- [x] **3.4 `OnDash` / `OnGoldPickup` / `OnSummon`**: 分别在 `src/game/application/states/GameplayState.cpp:550` + `MobilityDeliverySystem.cpp` 起手点、`src/game/systems/item/InventorySystem.cpp:1160-1176` 入账后销毁前、`src/game/systems/skill/behaviors/BladeFormation.cpp:300` + `SkillSystem.cpp` + `MobilityDeliverySystem.cpp` 创建出口发射。
- [x] **3.5 `OnLowHealth` / `OnFullHealth` 无 UMR 监听与边沿迟滞**: 扩展 `CapabilityAssembler::RefreshDynamicStatWatch`（`src/game/systems/skill/CapabilityAssembler.cpp:777-836`）扫描 `SkillStatusComponent`/`TriggerRuleComponent` 自动挂载 watch；伤害/治疗统一出口执行同步迟滞评估（`<=0.35 / >=0.40`；`>=0.999 / <=0.95`），`src/game/contracts/impl/StatsSystem.cpp:560-573` 作兜底。
- [x] **3.6 Stage 3 30/30 事件矩阵集成测试**: 逐条覆盖设计 §2.3 全部 30 个事件的正向/负向断言，重点验证 `OnStun` 双向矩阵（被晕 vs 致晕）、无 UMR 状态技 0.2s 内瞬时回满/低血震荡防抖、递归深度阻断。

### Stage 4A：传奇生产路径、核心 38 条词缀、星盘/符文接入与 Tooltip（闭环 B-02 / B-03 / H-05 / H-06 / H-11 / H-12 / M-06）
- [x] **4A.1 传奇词缀生产生成与融合保留（B-02）**: 在 `src/game/systems/item/ItemFactory.cpp` 新增 `rollLegendaryAffix`（按 `allowedTags`/职业从 `1001..1030`/`1101..1120` 抽取并拷贝 `status_skill_ids`）；接入 `src/game/systems/item/DropSystem.cpp` Boss/传奇掉落出口，并在 `src/game/systems/item/CraftingSystem.cpp` `fuseLegendary` 保留 `status_skill_ids`。
- [x] **4A.2 快轨 5 条传奇直连既有 `3001..3005`（B-03）**: 在 `assets/data/legendary_affixes.json` 严格按权威映射绑定 `1001->3001`、`1007->3002`、`1029->3003`、`1009->3004`、`1012->3005`（`3007` 保留空槽，`3006+3008` 归星盘/符文）。
- [x] **4A.3 Batch 1 25 条传奇词缀（`3010..3034`）**: 按设计 §2.2 编写常规 14 条（含 `1003 leg_thunderlord` + 派生 `2004..2006`）与剑修 11 条（保留 `1101 leg_endless_flow` 的 `modifierRecordIds:[1001001]`，新增派生 `2007..2010`）至 `assets/data/status_skills.json`、`assets/data/aux_skills.json`、`assets/data/modifier_v2/status_skill_modifiers.json` 与 `assets/data/legendary_affixes.json`。
- [x] **4A.4 Batch 2 8 条传奇词缀（`3040..3047`）**: 实现轻量通用规则/OpCode 扩展并接入 `1010,1015,1018,1024,1027`（常规 5 条）与 `1108,1110,1118`（剑修 3 条）。
- [x] **4A.5 星盘与符文之语能力接入及命名空间隔离（H-05 / H-06 / M-06）**: 在运行时权威数据源 `assets/data/profession_talents.json` 接入 Core 节点能力：有状态效果的 Core 配置 `status_skill_ids`（`1011` 剑心通明 -> `3027`、`1032` 御剑御风 -> `3006` 闪避光环）；被动型 Core（`1010` 剑意觉醒、`1030` 剑意浩荡、`1031` 心剑合一）允许 `status_skill_ids` 为空，由 `effects` 实现被动效果。`scripts/validate_canonical_schema.py` 的 Core 契约改为“非空 `status_skill_ids` 或非空 `effects`”，并保留 `1011->3027`、`1032->3006` 显式映射校验；扩展 `src/game/systems/item/RunewordSystem.hpp/.cpp`（含 `applyRuneword`）与 `assets/data/runes.json`/`assets/data/runewords.json` 支持 `status_skill_ids` 并接入 `CapabilityAssembler`；在 `scripts/validate_json.py` 与 `scripts/validate_canonical_schema.py` 增补 50 条覆盖、跨表命名空间隔离（符文 `3001..3033` vs 状态 `3000..3999`）与禁止直配 `3008` 校验。
- [x] **4A.6 状态容量溢出裁剪策略（H-11）**: 在 `CapabilityAssembler` 实现 4 级确定性裁剪优先级（`LethalProtection > EquipmentAffix/Runeword > Astrolabe > TimedBuff/AuraChild`，同级 ID 升序）+ `LOG_WARN` + `overflow_drop_count` 诊断计数，补充 32/64 边界测试。
- [x] **4A.7 Tooltip `descriptionTemplate` 闭环（H-12）**: 在 `src/game/foundation/components/ItemStats.hpp:300-317` `AffixDefinition` 新增 `descriptionTemplate`，在 `ItemFactory.cpp:153` 注册 `GetAffixDescriptionLookup()`，改造 `GetAffixDescriptionRef`（`:570-708`）按模板格式化并回退 `nameTemplate`；补普通/传奇/未知 type 快照测试。
- [x] **4A.8 Stage 4A 端到端集成测试**: 运行 `scripts/gen_modifier_runtime_v2.py` + `scripts/validate_json.py` + `scripts/validate_canonical_schema.py`；验证掉落/穿戴/卸装传奇、点亮星盘 Core 节点、镶嵌符文之语、长冷却（如 `3004` 120s）读档保持全链路。

### Stage 4B（独立演进，不阻塞 Stage 4A DoD）：Batch 3 12 条强定制/技能变形词缀（闭环 M-02）
> 每条词缀独立实现、独立单测验收，全部采用真实 `assets/data/legendary_affixes.json` `id`/`type` 与 `设计文档/legendary_affixes.md` 机制：
- [x] **4B.1 `1008 leg_shadow_clone`（`3050`）**: `OnDash` 生成 3s 分身复刻上个技能（30% 伤害，CD 3s，上限 1）— 验收：分身复刻技能且伤害为本体 0.3x。
- [x] **4B.2 `1014 leg_titans_grip`（`3051`）**: 单手槽允许持双手武器、全局攻速 -20% — 验收：装备校验放行、攻速 -20%、卸装合法性重检。
- [x] **4B.3 `1017 leg_echo`（`3052`）**: `OnSkillCast` 15% 免费重放（不耗蓝不进 CD，`depth` 防递归）— 验收：触发重放 1 次且零二次递归。
- [x] **4B.4 `1019 leg_blood_magic`（`3053`）**: 技能耗蓝转扣 50% 等量生命（含防自杀下限保护）— 验收：0 蓝可施放且正确扣血。
- [x] **4B.5 `1020 leg_mana_shield`（`3054`）**: 30% 承伤优先由法力吸收（1 蓝=2 伤）— 验收：受 100 伤扣 15 蓝 + 70 血，蓝尽回退扣血。
- [x] **4B.6 `1030 leg_grandmaster`（`3055`）**: 唯一传奇位上限 +1 + 全属性 +15% — 验收：可额外穿戴 1 件唯一传奇且全属性 +15%。
- [x] **4B.7 `1112 leg_rending_storm`（`3056`）**: 【裂空斩】改 360° 释放、伤害 -25% — 验收：命中身后目标且单发伤害为原值 75%。
- [x] **4B.8 `1113 leg_flowing_river`（`3057`）**: 【流云刺】无冷却、改为每次消耗 1 层剑意 — 验收：有剑意连放无 CD，0 剑意拦截。
- [x] **4B.9 `1114 leg_infinite_formation`（`3058`）**: 【灵剑决】无限持续开关、每秒耗 10 法力（发射 `OnManaSpent`）— 验收：蓝尽自动关闭。
- [x] **4B.10 `1115 leg_boomerang_galaxy`（`3059`）**: 【飞刃回旋】折返分裂 3 枚小飞刃 — 验收：折返点生成 3 枚子投射物并命中。
- [x] **4B.11 `1116 leg_shadow_dash`（`3060`）**: 【幻影闪】无冷却、改为耗 20% 最大法力（发射 `OnManaSpent`）— 验收：蓝足连放、蓝 <20% 拦截。
- [x] **4B.12 `1120 leg_whirlwind`（`3061`）**: 持剑移动按攻速自动斩击周围、移速 -30% — 验收：持剑移动出斩降速，静止/非剑不触发。

### Stage 5：生产获取闭环、双层存档兼容与性能/压测收口（闭环 B-04 / H-09 / M-03 / M-08）
- [x] **5.1 角色存档 v4 可选字段与黄金夹具（B-04）**: 保持 `CURRENT_CHARACTER_SAVE_VERSION = 4`（`src/game/foundation/data/SaveData.hpp:17`），在 `CharacterSaveData` 新增可选 JSON 字段 `unlocked_aux_skills`；新增旧 v4 缺字段黄金存档夹具回归测试（读档 -> 写回 -> 再加载）。
- [x] **5.2 `ItemSideTableData` 赋技字段与物品二进制 v4（H-09）**: 保持 `static_assert(sizeof(ItemInstance) == 192)`（`ItemStorageTypes.hpp:155`），在 `ItemSideTableData` 新增 `granted_active_skill_id = INVALID_SKILL_ID`；将 `ITEM_STORE_BINARY_VERSION`（`ItemPersistenceCodec.hpp:32`）从 `3` 升至 `4`（保留 `ITEM_STORE_MIN_READABLE_VERSION = 2`），补 v2/v3 旧档读取与卸装按“未解锁且无他件授予”写回 `INVALID_SKILL_ID` 测试。
- [x] **5.3 生产获取与经济闭环（M-03）**: 实现主城技能训练师 NPC 卷轴商店（阶梯定价 500G/1200G/2500G、限购 1 次、重复 50% 退金）、`DropSystem.cpp` 精英/Boss 通用技能卷轴掉落与保底、传奇 `granted_active_skill_id` 投放、训练场不落盘临时试用开关。
- [x] **5.4 实战手感调优与 32 槽压测 / Tracy & RenderDoc 基线**: 实测 `1001..1010` 魔耗/冷却/半径/打击感微调 JSON；定义 32 槽压测场景与采样方法（500 怪 + 32 活跃状态 + 高频事件与 VFX 发射），验证零实体/内存泄漏、守住 `SkillFrameworkV2Benchmark` 阈值（framework mean `< 0.15ms`、attr ratio `<= 1.15`），并用 `%NMD_TRACY%` 与 `%NMD_RENDERDOC%` 实采基线回填 `docs/dev-log.md`。

---

## 4. 测试方法与分级执行命令（闭环 M-01）

遵循 `docs/workflows/testing.md`，全部命令基于 `tests/CMakeLists.txt` 真实标签（`unit`、`integration`、`ci;nonperf`、`gpu;contract`、`gpu;diagnostic`、`SkillFrameworkV2Benchmark`）与 `.\bin\NoMoreDayTests.exe` 精准筛选：

| 级别 | 触发时机 | 真实可执行命令 |
| :--- | :--- | :--- |
| **L0 数据与 UMR 编译门禁** | 每次修改 `assets/data/*.json` 或 modifier 表后 | `python scripts/gen_modifier_runtime_v2.py`；`python scripts/validate_json.py`；`python scripts/validate_canonical_schema.py` |
| **L1 精准单测（RelWithDebInfo）** | 每个原子任务改动 C++ 后 | `.\build.bat RelWithDebInfo`；`.\bin\NoMoreDayTests.exe --test-case="*<目标用例关键词>*"` 或 `ctest --test-dir build --output-on-failure -C RelWithDebInfo -L "unit"` |
| **L2 集成与 GPU/VFX 契约** | Stage 2 与每阶段收尾 | `ctest --test-dir build --output-on-failure -C RelWithDebInfo -L "integration"`；`ctest --test-dir build --output-on-failure -C RelWithDebInfo -L "gpu;contract"`；连续 3 次定向复核：`.\bin\NoMoreDayTests.exe --test-case="*ReleaseGate*"` 与 `.\bin\NoMoreDayTests.exe --test-case="*VFXTierMatrix*"` |
| **L3 全量非性能 CI 与性能基准** | 每个 Stage 合入前与 Stage 5 收口 | `ctest --test-dir build --output-on-failure -C RelWithDebInfo -L "ci;nonperf"`；`ctest --test-dir build --output-on-failure -C RelWithDebInfo -R "SkillFrameworkV2Benchmark"` |
| **L4 实机手测与剖面采样** | Stage 1/2/4A/5 节点 | 启动 `RelWithDebInfo` 实机验证 UI/VFX/传奇掉落/商店/存档；使用 `%NMD_TRACY%` 与 `%NMD_RENDERDOC%` 采集帧基线并记入 `docs/dev-log.md` |

---

## 5. 验证任务完成（Definition of Done 与手测验收）

各 Stage 合入前必须满足对应退出标准（严禁将 Stage 4B 计入 Stage 4A DoD）：

1. **Stage 1 DoD**:
   - `UISkillHub` 与快捷栏右键菜单仅展示合法主动技（`1..99` 与已拥有/授予的 `1001..1010`），`2001..2003` 完全不可见且分页/悬停索引零错位；
   - `2001..2003` 拖入热键栏或专精槽均被 `ExecuteSkillAssign` 拒绝；`1001..1010` 可进专精槽享受 `bonus_levels` 且 UI 明确提示“无专属天赋树”；缺失图标显示统一 UTF-8 首字兜底且无 `2001..2003` 刷屏日志。
2. **Stage 2 DoD**:
   - `.\build.bat RelWithDebInfo` 零新增 warning/error；`nmd.tests.ci.nonperf`、`nmd.tests.gpu.contract` 及 `ReleaseGateIntegrationTest`（`vram_proxy_delta_bytes == 0`）/ `VFXTierMatrixIntegrationTest` 单跑与全量均 **0 failed**；
   - 64 槽零堆预算池与 3 级 `SkillVfxRecipeSelector` 覆盖全部 13 个 `aux_skills.json` `vfx_id`，零新增 RenderGraph Pass；实机释放 `1001..1010` 及 `2001..2003` 特效清晰可见。
3. **Stage 3 DoD**:
   - 设计 §2.3 全部 **30/30** `CombatEventType`（含新增 `OnResourceGained`）均有真实生产发射点并通过正向/负向集成测试；
   - `OnStun` 双向矩阵测试、无 UMR 依赖的 `OnLowHealth`/`OnFullHealth` 迟滞边沿测试、事件深度阻断测试全绿。
4. **Stage 4A DoD**:
   - `scripts/validate_json.py` 与 `scripts/validate_canonical_schema.py` 全绿（50 条 Manifest 校验、命名空间隔离校验通过）；
   - `ItemFactory::rollLegendaryAffix` + `DropSystem` + `CraftingSystem::fuseLegendary` 端到端链路通过测试；
   - **38 条核心传奇词缀**（快轨 5 + Batch 1 25 + Batch 2 8）、`assets/data/profession_talents.json` Core 节点（含 `1032->3006`）与 `RunewordSystem` 均真实生效；32/64 溢出裁剪单测与 Tooltip `descriptionTemplate` 快照测试通过；面板数值、触发特效与 Tooltip 三者一致且长冷却读档保留。
5. **Stage 4B DoD（独立演进）**:
   - Batch 3 12 条强定制/技能变形词缀按任务 `4B.1..4B.12` 逐条独立合入，每条均须通过专属行为单测及存量专精技无回归验证。
6. **Stage 5 DoD**:
   - 城镇训练师商店、精英/Boss 掉落、装备 `granted_active_skill_id` 与训练场试用全部可实机操作；
   - 角色 v4 旧档黄金夹具与物品 v2/v3 -> v4 二进制夹具回归全绿，`static_assert(sizeof(ItemInstance) == 192)` 保持通过；
   - `docs/dev-log.md` 回填 Tracy/RenderDoc 基线数据，32 槽满负载长时压测零实体/内存泄漏，满足 `SkillFrameworkV2Benchmark` 阈值（framework mean `< 0.15ms`、attr ratio `<= 1.15`）。

## 6. 实施完成记录（2026-12-18）

- 阶段 1~5 的原子任务均已落地并按 L0~L3 验证；Stage 4B 独立计，不并入 Stage 4A。
- 最终验证：`build.bat RelWithDebInfo` EXIT=0；全量非性能 1954/1954、134060 条断言、98 skipped；Stage5 19/19、Stage4B 16/16、Stage4A 9/9；UMR 比值 1.115（CI95 [1.111,1.119]）、framework mean 0.0046ms；500 怪压力测试 249 条断言通过、工作集稳定。
- 证据目录：`docs/performance/stage5.4/`（Tracy 实采 `skill_framework_v2.tracy`、主菜单 RenderDoc 帧）；详细结论见 `docs/dev-log.md`。
- 未闭环风险：RenderDoc 进入战斗被环境安全提示拦截，只有主菜单帧；商店/训练场/掉落等实机手测仍建议在可交互环境复验。
