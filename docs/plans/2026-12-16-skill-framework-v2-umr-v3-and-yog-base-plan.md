# NoMoreDay 技能框架 v2.1（UMR v3 + 统一状态技能 + YOG 基底包）分阶段实施计划

- **文档状态**：已完成（v1.1 — 已按 2026-12-16 可行性评审报告全量修订，并于 2026-12-17 对照 §5 Definition of Done 复核通过）
- **规划日期**：2026-12-16
- **关联设计**：[2026-12-16-non-spec-skill-extension-and-yog-integration-design.md](file:///D:/PRJ/NoMoreDay/docs/designs/2026-12-16-non-spec-skill-extension-and-yog-integration-design.md)（v2.1）
- **关联评审**：[2026-12-16-skill-framework-v2-feasibility-review.md](file:///D:/PRJ/NoMoreDay/docs/reviews/2026-12-16-skill-framework-v2-feasibility-review.md)
- **参考数据源**：[2026-12-16-yog-skill-parsing-and-template-guide.md](file:///D:/PRJ/NoMoreDay/docs/designs/2026-12-16-yog-skill-parsing-and-template-guide.md)

---

## 1. 实施思路与原理

本计划严格遵循 **`Phase 0 → Phase 1 → Phase 2 → Phase 3 → Phase 4A → Phase 4B`** 单向无环依赖链。**在完成所有前置阶段的基础上，每个阶段均可独立编译并通过本阶段门禁与测试回归，绝不依赖任何后续阶段**。为消除首轮评审指出的反向依赖，已将 `SkillStatusComponent` / `PersistentCooldownComponent` 基础组件前移至 Phase 1，将 `BakedAuxProfileCache` 与 `RebakeAuxProfiles` 前移至 Phase 2，并将 `CapabilityAssembler` 移出 `AttributePipeline::Calculate`。

### 1.1 Phase 0：UMR v3、全仓 v2→v3 迁移与零堆两阶段求值
- **数据流与边界**：
  - 将 [`ModifierRuntimeTypes.hpp`](file:///D:/PRJ/NoMoreDay/src/game/systems/modifier/ModifierRuntimeTypes.hpp) 与 [`ModifierContext.hpp`](file:///D:/PRJ/NoMoreDay/src/game/systems/modifier/ModifierContext.hpp) 升版至 `format_version = 3`（ABI `64B/24B/64B/16B`），扩展 `ModifierOpFlags`（无 `ClampMax`）、`DynamicSourceKind`、OpCode `50..54`、`ModifierOpCategory::DynamicStats` 与 `ModifierEvalContext` 定长状态/快照字段。
  - 编译器升级为主脚本 `scripts/gen_modifier_runtime.py`（输出 `assets/generated/modifier_runtime_v3.bin`，对 `STAT_CONVERT_*` 做 DAG 环报错与 2+ 跳单跳提示），保留 [`scripts/gen_modifier_runtime_v2.py`](file:///D:/PRJ/NoMoreDay/scripts/gen_modifier_runtime_v2.py) 作为薄兼容 shim（透传参数并导出 `OPCODE_VALUES` 供既有 Python gate 引用）。
  - 全仓一次性迁移 v2 `.bin` 消费端、构建脚本与门禁（`CMakeLists.txt`、`build.bat`、`validate_json.py`、`ModifierRuntimeRegistry.hpp/cpp`、`Game.cpp`、`MapModifierAdapter.cpp`、`MonsterModifierAdapter.cpp`、`TestCommon.hpp`、既有 C++/Python 测试），不留 v2 运行时并行分支。
  - [`ModifierEvaluator.cpp`](file:///D:/PRJ/NoMoreDay/src/game/systems/modifier/ModifierEvaluator.cpp) 新增栈上定长 `StatAccumBuffer` 与 `EvaluateStatsInto(...)` 窄入口，供 `AttributePipeline` Pass 1 / Pass 2 实现真正零堆热路径；Pass 2 严格只读 Pass 1 终值快照 `pass1_stats`（单跳确定性）。
  - 新增 `DynamicStatWatchComponent`（仅挂 `watch_mask != 0` 实体）与 `StatsSystem::UpdateDynamicWatches`（5Hz 节流，P0 通过测试夹具直写 `watch_mask` 独立验证同帧置脏）。

### 1.2 Phase 1：基础状态/长冷却组件、触发引擎与统一致死保护
- **数据流与边界**：
  - **基础组件前移（消除 P1/P2→P3 依赖）**：在 P1-1 先行落地纯 POD `SkillStatusComponent`（32 槽，含核心增删/改层/消费/查询 API `SkillStatusService`）与 `PersistentCooldownComponent`（16 槽，key = `(source_kind, source_id, entry_id)`，含 [`SaveData.hpp`](file:///D:/PRJ/NoMoreDay/src/game/foundation/data/SaveData.hpp) DTO）。
  - [`TriggerRuleComponent.hpp`](file:///D:/PRJ/NoMoreDay/src/game/foundation/components/TriggerRuleComponent.hpp) 扩容 `kMaxRules = 32`、复合去重键 `(source_kind, source_id, rule_id)`、`active_event_mask`、全部 8 种 `TriggerActionKind` 与完整动作参数字段。
  - [`SkillSystem.cpp`](file:///D:/PRJ/NoMoreDay/src/game/systems/skill/SkillSystem.cpp) 接入全部 29 种 `CombatEventType` 路由并补齐 `OnSkillCast` 发射点（**19 种已发射事件在 P1 真实集成验收；其余 10 种路由就绪并由合成事件单测覆盖**）。[`ProcEngine.cpp`](file:///D:/PRJ/NoMoreDay/src/game/systems/skill/ProcEngine.cpp) 入口执行 `active_event_mask` O(1) 短路，`pending_actions` 扩至 8 槽（满槽 `LOG_WARN` 并停止收集），阶段二对 `CastSkill`/`ApplyAilment` **先请求 [`ProcBudgetManager`](file:///D:/PRJ/NoMoreDay/src/game/contracts/impl/ProcBudgetManager.cpp) 放行，再锁定 ICD 与消费层数**。
  - [`CombatSystem.cpp`](file:///D:/PRJ/NoMoreDay/src/game/systems/combat/CombatSystem.cpp#L547-L605) 抽出 `EvaluateLethalProtection`：`InterceptLethal` 规则强制设 `listen_event = CombatEventType::Count` 哨值（彻底与 `OnTakeDamage` 隔离），联动 `PersistentCooldownComponent`。

### 1.3 Phase 2：数据驱动烘焙缓存、投递补齐与 `DataDrivenSkillExecutor`
- **数据流与边界**：
  - 扩展 [`SkillRegistry.hpp`](file:///D:/PRJ/NoMoreDay/src/game/foundation/data/SkillRegistry.hpp)（`SkillExecutionMode` + `DataDrivenSkillProfile` + 增量 merge 式 `LoadAuxSkillsFromJson`，不清空 `1..99` 基础表，校验 ID `1000..2999` 唯一并映射 `charge_count -> max_charges`）。
  - 新增独立 POD `BakedAuxProfile`、`BakedAuxProfileCache` 实体组件（16 槽，`to_json` 排除）与 `SkillSpecializationBaker::BakeDataDriven` 重载（映射 UMR `SkillDelivery` `30..42`）；修复既有 `Bake` 禁止对 `DataDriven` 置 `is_baked = true`。在 Phase 2 即提供 `SkillSystem::RebakeAuxProfiles` 与 `GetValidBakedAuxProfile`（未命中退回栈上 `BakeDataDriven`）。
  - 补齐投递缺口：新增 `ChainBranchDeliverySystem` 消费 [`ChainBranchComponent`](file:///D:/PRJ/NoMoreDay/src/game/foundation/components/DeliveryArchetypes.hpp#L118)；`SkyfallImpactComponent::leave_field_skill_id` 升 `uint32_t` 并加 `trigger_depth`；[`Projectile.hpp`](file:///D:/PRJ/NoMoreDay/src/game/foundation/components/Projectile.hpp) 与 `ProjectileSystem` 补齐 `wall_bounce_remaining`、`enemy_bounce_remaining`、`on_hit_skill_id`、`on_arrive_skill_id` 与 `trigger_depth` 继承（`parent_depth + 1`，入口 `>= 2` 阻断）。
  - 实现 `DataDrivenSkillExecutor::Execute` 并接入 [`SkillSystem::UpdateStates`](file:///D:/PRJ/NoMoreDay/src/game/systems/skill/SkillSystem.cpp#L1888)。

### 1.4 Phase 3：状态技能注册表、能力数据模型、`PassiveMechanismSystem` 与 `CapabilityAssembler`
- **数据流与边界**：
  - 新增 `StatusSkillRegistry` 加载 `assets/data/status_skills.json`（`3000..3999`）；实现两阶段安全 `SkillStatusService::Tick`（含失效 `caster` 清理）与 `status_flags` 4 个真实消费端（`Root`/`Silence`/`Invulnerable`/`CannotCrit`）。
  - 落地能力数据所有权：扩展 [`ItemStats.hpp`](file:///D:/PRJ/NoMoreDay/src/game/foundation/components/ItemStats.hpp)（`AffixDefinition::status_skill_ids` / `Affix::status_skill_ids` + `ItemFactory`/`ItemPersistenceCodec` 兼容）、[`ItemComponent.hpp`](file:///D:/PRJ/NoMoreDay/src/game/foundation/components/ItemComponent.hpp#L145-L148)（内联 `SetBonus::status_skill_ids`）与 [`TalentData.hpp`](file:///D:/PRJ/NoMoreDay/src/game/foundation/data/TalentData.hpp#L88-L106)（`StarNode::status_skill_ids`）。
  - 实现 `ActiveMechanismComponent`（16 槽 POD）与 `PassiveMechanismSystem`：删除 [`GameplayState.cpp:376`](file:///D:/PRJ/NoMoreDay/src/game/application/states/GameplayState.cpp#L376) 重复调用并在 `MovementStanceComponent` 加 `stationaryTimer`；`AuraEmitter` 在 `SpatialHashGrid::query` 回调内基于 `PlayerTag`/`EnemyTag` 过滤阵营并施加 `duration = 0.60s` 宽限子状态。
  - 实现 `CapabilityAssembler::ProcessDirtyEntities` 与幂等 `Rebuild`，在 [`GameplayState.cpp`](file:///D:/PRJ/NoMoreDay/src/game/application/states/GameplayState.cpp#L359-L361) 排在 `StatsSystem::UpdateDynamicWatches` 与 `StatsSystem::update` **之前**；完善 [`SaveData.hpp`](file:///D:/PRJ/NoMoreDay/src/game/foundation/data/SaveData.hpp) 5 步读档顺序、[`GameUiSnapshotBuilder.cpp`](file:///D:/PRJ/NoMoreDay/src/game/application/ui/GameUiSnapshotBuilder.cpp#L1044-L1076) 状态栏联合视图与 `SkillFrameworkConfig::capability_system_enabled` 回退开关。

### 1.5 Phase 4A & Phase 4B：YOG 导入工具、只读门禁与 `10 + 3 + 6` 全链路验收
- **Phase 4A（工具链与门禁）**：实现 `scripts/import_yog_skill_template.py`（`--source-root` / `NMD_YOG_EXTRACT`，附 `tests/fixtures/yog_mock/` 脱敏夹具）；扩展 `scripts/validate_json.py`（支持 schema 2/3、表域 ID 唯一性、跨表引用闭合、阻断 `todo_manual_map`、DAG 无环）；保证 `build.bat check` 调用 `gen_modifier_runtime.py --ensure`（已存在产物只读 `--check` 不覆盖，干净检出缺失时确定性生成后再校验）。
- **Phase 4B（`10 + 3 + 6` 基底包与可失败性能基准）**：落地 `1001..1010` + `2001..2003` + `3001..3006`（`3004` 仅命名为凤凰涅槃）及 `3006` 光环子状态 `3008`（`3007` 预留寒冰屏障）；补齐 Tracy `ZoneScopedN` 与硬断言 `SkillFrameworkV2Benchmark.cpp`（1000 怪物 + 满配玩家，`CHECK` `< 0.15ms` 与 `ratio <= 1.15`）。

---

## 2. 伪代码引导

### 2.1 UMR v3 零堆两阶段求值与同帧动态监听（Phase 0）
```text
// ModifierEvaluator::EvaluateStatsInto(reg, requests, ctx, categoryMask, outStatBuf):
// outStatBuf 为栈上定长 POD: float flat[StatType::Count], percent_add[...], percent_mult[...]
for req in requests:
  rec = reg.FindRecord(req.record_id)
  if !rec or !MatchesFilterV3(rec.filter, ctx): continue
  for op in rec.ops:
    if !HasOpCategory(categoryMask, CategoryOfOp(op.opcode)): continue
    float scale = 1.0f
    if op.flags & ScaleByNodePoints:    scale = ctx.ResolveEffectivePoints(rec.node_whitelist)
    if op.flags & ScaleByStatusStacks:  scale = ctx.GetStatusStacks(op.source_u32)
    if op.flags & ScaleByDynamicSource: scale = ctx.GetDynamicSourceValue(op.source_u32)
    if scale == 0.0f: continue
    ApplyStatOpZeroHeap(op, req.override_value, scale, ctx.pass1_stats, outStatBuf)

// StatsSystem::UpdateDynamicWatches(registry, dt): (调度在 StatsSystem::update 之前!)
for entity in registry.view<DynamicStatWatchComponent>():
  watch.check_timer -= dt
  if watch.check_timer > 0.0f: continue
  watch.check_timer = 0.20f // 5Hz 节流
  if CrossedThreshold(registry, entity, watch):
    registry.get_or_emplace<StatsDirty>(entity) // 同帧由紧随其后的 StatsSystem::update 消费

// AttributePipeline::Calculate(registry, entity): (纯计算，绝不在内部增删能力或触发施法)
// Pass 1: 基础 + 装备/套装/星盘 + ActiveEffects + EvaluateStatsInto(..., Stats) -> calcs -> pass1_stats[StatType::Count]
// Pass 2: ctx.pass1_stats = pass1_stats.data(); 填生命/法力/护盾/光环计数
//         EvaluateStatsInto(..., DynamicStats) -> 合入 calcs -> 导出 CombatStats
// 尾段:   SkillSystem::RebakeSkillProfiles(registry, entity)
//         SkillSystem::RebakeAuxProfiles(registry, entity, activeAuxIds)
```

### 2.2 `SkillStatusService::Tick` 两阶段安全生命周期（Phase 3）
```text
// SkillStatusService::Tick(registry, dt): (严格遵守 code_standard.md §5.3)
struct PendingStatusEvent { entt::entity entity; uint32_t status_id; uint32_t expire_skill_id; };
std::array<PendingStatusEvent, 128> pending_events{};
uint32_t pending_count = 0;

// Phase A: 在 view 内仅更新 POD 字段并收集到期事件，禁止修改组件结构或 TriggerCast
for entity in registry.view<SkillStatusComponent>():
  auto& comp = view.get<SkillStatusComponent>(entity)
  bool dirty = false
  for i = comp.count - 1 downto 0:
    auto& inst = comp.instances[i]
    if inst.caster != entt::null and !registry.valid(inst.caster):
      if inst.status_flags & IsAuraChild: inst.remaining = 0.0f // 光环施法者死亡立即消退
      else: inst.caster = entt::null
    if inst.duration >= 0.0f: inst.remaining -= dt
    if inst.duration >= 0.0f and inst.remaining <= 0.0f:
      QueueOrSwapRemove(comp, i, pending_events, pending_count)
      dirty = true
  if dirty: pending_dirty_entities.push_back_bounded(entity)

// Phase B: 完全脱离 view 后执行原子卸载、StatsDirty 置位与派生施法
for evt in pending_events[0..pending_count]:
  if !registry.valid(evt.entity): continue
  AtomicCleanupStatus(registry, evt.entity, evt.status_id) // RemoveBySource(StatusSkill, status_id) + StatsDirty
  if evt.expire_skill_id != 0:
    SkillSystem::TriggerCast(registry, evt.entity, evt.expire_skill_id, evt.entity, pos, depth=1)
```

### 2.3 `CapabilityAssembler::ProcessDirtyEntities` 与幂等重建（Phase 3）
```text
// 调度顺序: MovementStanceSystem -> EffectSystem/SkillStatusTick -> PassiveMechanism -> CapabilityAssembler -> UpdateDynamicWatches -> StatsSystem::update
CapabilityAssembler::ProcessDirtyEntities(registry):
  if !SkillFrameworkConfig::capability_system_enabled: return
  for entity in view<CapabilityDirty>():
    Rebuild(registry, entity)
    registry.remove<CapabilityDirty>(entity)
    registry.get_or_emplace<StatsDirty>(entity) // 本帧随后的 StatsSystem::update 消费

CapabilityAssembler::Rebuild(registry, entity):
  // 1. 快照当前非专精 TriggerRule 与 ActiveMechanism 的未过期冷却，合并 PersistentCooldownComponent
  // 2. 收集激活状态技能 ID 集合 (全仓统一 status_skill_ids):
  //    - 已穿戴装备 Affix::status_skill_ids (含镶嵌符文词缀)
  //    - 已满足件数的内联 SetBonus::status_skill_ids (复用 SetTrack 统计)
  //    - 已激活星盘 StarNode::status_skill_ids
  // 3. 差量同步 SkillStatusComponent 中 duration < 0 的常驻状态 (失效则调用 AtomicCleanupStatus)
  // 4. 清除 TriggerRuleComponent 中 source_kind != SkillSpec 的规则，写入有效状态的触发器 (InterceptLethal 强制 Count 哨值)，回填冷却，重算 active_event_mask
  // 5. 差量同步 ActiveMechanismComponent (保留 timer/cooldown/stacks)
  // 6. 收集状态关联 2000..2999 子技能，调用 SkillSystem::RebakeAuxProfiles(registry, entity, extra_aux_ids)
  // 7. 统计所有激活 UMR v3 记录监听掩码 -> 更新/移除 DynamicStatWatchComponent
```

### 2.4 `ProcEngine::DispatchEvent` 与 `CombatSystem::EvaluateLethalProtection`（Phase 1）
```text
// ProcEngine::DispatchEvent(reg, listener, event):
if !reg.valid(listener) or event.trigger_depth >= 2: return
{
  trig = reg.try_get<TriggerRuleComponent>(listener)
  if !trig or (trig.active_event_mask & (1u << event.type)) == 0: return // O(1) 位掩码短路
  // 阶段一: 匹配规则(rule.listen_event == event.type, 非 Count 哨值) -> 校验 required_status_skill_id & min_stacks -> 掷骰
  // 若 action_count == 8: LOG_WARN("ProcEngine pending_actions overflow") 并 break (不预先写 ICD!)
}
// 阶段二: 脱离组件指针作用域
for act in pending_actions[0..action_count]:
  if !reg.valid(listener): break
  if act.needs_budget: // CastSkill / ApplyAilment
    if !ProcBudgetManager::Get().RequestProc(listener, act.budget_channel, 1.0f):
      continue // 预算拒绝：绝不锁 ICD，绝不扣 consume_status_stacks
  CommitRuleCooldownAndPersistence(reg, listener, act.rule_source_key)
  if act.consume_status_stacks:
    SkillStatusService::ConsumeStacks(reg, listener, act.required_status_skill_id, act.required_min_stacks)
  switch act.action_kind:
    case CastSkill:               SkillSystem::TriggerCast(...)
    case ApplyStatusSkill:        SkillStatusService::ApplyStatus(...)
    case RemoveStatusSkill:       SkillStatusService::RemoveById(...)
    case ModifyStatusStacks:      SkillStatusService::ModifyStacks(...)
    case ApplyAilment:            AilmentApplier::Apply(...)
    case RestoreResourceOrShield: RestoreHpManaBarrier(reg, listener, act)
    case RefundCooldown:          RefundSkillSlotCooldown(reg, listener, act.target_skill_id, act.refund_cd)

// CombatSystem::EvaluateLethalProtection(reg, target, hp): (仅 hp.current <= 0 进入)
// 1. 优先级 1: 技能 9 PhantomTranceComponent::lethal_triggered
// 2. 优先级 2: 技能 3 BladeFormationComponent::immortality_ready
// 3. 优先级 3: 扫描 TriggerRuleComponent 中 action_kind == InterceptLethal (listen_event == Count) 且 current_cooldown <= 0:
//    - 写入 rule.current_cooldown = rule.internal_cooldown 且双写 PersistentCooldownComponent
//    - hp.current = min(hp.max, max(1.0f, hp.max * rule.restore_hp_pct))
//    - 若 rule.cast_skill_id != 0, SkillSystem::TriggerCast(..., depth = 1)
//    - 返回 true (阻断死亡)
```

### 2.5 `DataDrivenSkillExecutor::Execute` 与 `BakeDataDriven`（Phase 2）
```text
DataDrivenSkillExecutor::Execute(reg, exec):
  skillData = SkillRegistry::Get().GetSkill(exec.skill_id)
  if !skillData or skillData.execution_mode != SkillExecutionMode::DataDriven: return false
  baked = SkillSystem::GetValidBakedAuxProfile(reg, exec.owner, exec.skill_id)
  BakedAuxProfile local_fallback{}
  if !baked:
    if !SkillSpecializationBaker::BakeDataDriven(reg, exec.owner, exec.skill_id, local_fallback): return false
    baked = &local_fallback
  ctx = BuildDamagePayloadContext(reg, exec.owner, *baked, skillData->data_driven_profile, exec.trigger_depth)

  switch baked->delivery.kind:
    case Nova:        Spawn DirectStrikeComponent(Radial, baked->delivery.radius, ctx)
    case Projectile:  Spawn Projectile (wall_bounce_remaining, enemy_bounce_remaining, on_hit/on_arrive, trigger_depth=exec.trigger_depth)
    case Boomerang:   Spawn BoomerangComponent + Projectile (hover_duration, return_damage_mult)
    case Chain:       Spawn ChainBranchComponent (jumps, range, falloff, initial_target)
    case Skyfall:     Spawn SkyfallImpactComponent (delay, wave_count, leave_field_skill_id=uint32_t, trigger_depth=exec.trigger_depth)
    case GroundField: Spawn AreaFieldComponent (duration, tick_interval, radius, payload)
    case Orbit:       Spawn OrbitingSentinelComponent (count, orbit_radius, angular_velocity)
    case Beam:        Spawn BeamChannelComponent (duration, tick_interval, turn_rate)
    case SelfStatus:  SkillStatusService::ApplyStatus(reg, exec.owner, baked->delivery.apply_status_skill_id, ...)
    case Restore:     RestoreHpManaBarrier(reg, exec.owner, *baked)
  EmitSkillVfxEvent(..., baked->delivery.vfx_id_hash)
```

---

## 3. 原子任务拆分

### Phase 0：UMR v3、全仓 v2→v3 迁移与零堆两阶段求值

| 任务 ID | 前置依赖 | 状态 | 改动文件与核心范围 | 验收命令 |
| :--- | :--- | :---: | :--- | :--- |
| **P0-1** | 无 | `[x]` | 升级 [`ModifierRuntimeTypes.hpp`](file:///D:/PRJ/NoMoreDay/src/game/systems/modifier/ModifierRuntimeTypes.hpp) 与 [`ModifierContext.hpp`](file:///D:/PRJ/NoMoreDay/src/game/systems/modifier/ModifierContext.hpp)（`64B/24B/64B/16B` ABI、`format_version=3`、OpCode `50..54`、`ModifierOpFlags`（无 `ClampMax`）、`DynamicSourceKind`、`ModifierEvalContext` 定长 POD 扩展 + `static_assert`）。 | `build.bat` & `ctest --test-dir build -C RelWithDebInfo -R ModifierRuntimeTypes -V` |
| **P0-2** | P0-1 | `[x]` | 新增 `scripts/gen_modifier_runtime.py`（输出 `modifier_runtime_v3.bin`、DAG 环报错并打印环路径、2+ 跳提示）并保留 [`scripts/gen_modifier_runtime_v2.py`](file:///D:/PRJ/NoMoreDay/scripts/gen_modifier_runtime_v2.py) 兼容 shim；更新 [`scripts/validate_json.py`](file:///D:/PRJ/NoMoreDay/scripts/validate_json.py) 接受 `schema_version` 2/3。 | `python -m unittest tests/python/ModifierV3CompilerGateTest.py tests/python/SkillSpecBatch1GateTest.py tests/python/SkillSpecBatch2GateTest.py` |
| **P0-3** | P0-1, P0-2 | `[x]` | 全仓 v2→v3 迁移：[`CMakeLists.txt`](file:///D:/PRJ/NoMoreDay/CMakeLists.txt#L229-L243)、[`build.bat`](file:///D:/PRJ/NoMoreDay/build.bat#L321)、[`ModifierRuntimeRegistry.hpp`](file:///D:/PRJ/NoMoreDay/src/game/systems/modifier/ModifierRuntimeRegistry.hpp#L23)/`.cpp`、[`Game.cpp`](file:///D:/PRJ/NoMoreDay/src/app/Game.cpp#L274)、`MapModifierAdapter.cpp`、`MonsterModifierAdapter.cpp`、`tests/TestCommon.hpp`、`ModifierRuntimeBootstrapIntegrationTest.cpp`、`ModifierRuntimeTypesTests.cpp`、`ModifierCompilerDeterminismTests.cpp`、`SkillSpecBatch3GateTest.py`、`SkillSpecBatch4GateTest.py`；升级 [`ModifierEvaluator.cpp`](file:///D:/PRJ/NoMoreDay/src/game/systems/modifier/ModifierEvaluator.cpp) 含 `EvaluateStatsInto` 零堆接口。 | `build.bat` & `ctest --test-dir build -C RelWithDebInfo -R "Modifier" --output-on-failure` & `python -m unittest discover -s tests/python -p "*GateTest.py"` |
| **P0-4** | P0-3 | `[x]` | 改造 [`AttributePipeline.cpp`](file:///D:/PRJ/NoMoreDay/src/game/foundation/stats/AttributePipeline.cpp) 为 Pass 1 / Pass 2 单跳快照（走 `EvaluateStatsInto`）；新增 `DynamicStatWatchComponent` 与 `StatsSystem::UpdateDynamicWatches`（排在 `StatsSystem::update` 之前）。 | `ctest --test-dir build -C RelWithDebInfo -R "ModifierV3Runtime|StatsSystem|AttributePipeline" --output-on-failure` |

### Phase 1：基础状态/长冷却组件、触发引擎与统一致死保护

| 任务 ID | 前置依赖 | 状态 | 改动文件与核心范围 | 验收命令 |
| :--- | :--- | :---: | :--- | :--- |
| **P1-1** | P0-4 | `[x]` | 前移落地纯 POD `SkillStatusComponent`（32 槽、`SkillStatusService` 增删/改层/消费/查询 API、满槽 `LOG_WARN` 拒绝）与 `PersistentCooldownComponent`（16 槽、`SkillSystem::Update` 递减），扩展 [`SaveData.hpp`](file:///D:/PRJ/NoMoreDay/src/game/foundation/data/SaveData.hpp) DTO。 | `ctest --test-dir build -C RelWithDebInfo -R "SkillStatus|PersistentCooldown" --output-on-failure` |
| **P1-2** | P1-1 | `[x]` | 升级 [`TriggerRuleComponent.hpp`](file:///D:/PRJ/NoMoreDay/src/game/foundation/components/TriggerRuleComponent.hpp)（32 槽、`active_event_mask`、复合键 `(source_kind, source_id, rule_id)`、8 动作全字段）；升级 [`SkillSystem.cpp`](file:///D:/PRJ/NoMoreDay/src/game/systems/skill/SkillSystem.cpp)（29 路由 + `OnSkillCast` 发射点）与 [`ProcEngine.cpp`](file:///D:/PRJ/NoMoreDay/src/game/systems/skill/ProcEngine.cpp)（8 槽满告警、8 动作、先 `ProcBudgetManager` 后写 ICD/扣层数）。 | `ctest --test-dir build -C RelWithDebInfo -R "TriggerRuleV2|ProcEngine" --output-on-failure` |
| **P1-3** | P1-2 | `[x]` | 在 [`CombatSystem.cpp`](file:///D:/PRJ/NoMoreDay/src/game/systems/combat/CombatSystem.cpp#L547-L605) 抽出 `EvaluateLethalProtection`，统一技能 9、技能 3 与 `InterceptLethal`（强制 `CombatEventType::Count` 哨值隔离普通 `OnTakeDamage`），接入 `PersistentCooldownComponent`。 | `ctest --test-dir build -C RelWithDebInfo -R "Lethal|PhantomTrance|BladeFormation" --output-on-failure` |

### Phase 2：数据驱动烘焙缓存、投递补齐与 `DataDrivenSkillExecutor`

| 任务 ID | 前置依赖 | 状态 | 改动文件与核心范围 | 验收命令 |
| :--- | :--- | :---: | :--- | :--- |
| **P2-1** | P1-3 | `[x]` | 新增 `ChainBranchDeliverySystem` 消费 `ChainBranchComponent`；[`DeliveryArchetypes.hpp:144`](file:///D:/PRJ/NoMoreDay/src/game/foundation/components/DeliveryArchetypes.hpp#L144) `leave_field_skill_id` 升 `uint32_t` 并加 `trigger_depth`。 | `ctest --test-dir build -C RelWithDebInfo -R "ChainAndBounce" --output-on-failure` |
| **P2-2** | P2-1 | `[x]` | 扩展 [`Projectile.hpp`](file:///D:/PRJ/NoMoreDay/src/game/foundation/components/Projectile.hpp) 与 `ProjectileSystem` 支持 `wall_bounce_remaining`、`enemy_bounce_remaining`、`on_hit_skill_id`、`on_arrive_skill_id` 与 `trigger_depth` 继承（`>= 2` 阻断）。 | `ctest --test-dir build -C RelWithDebInfo -R "ChainAndBounce|Projectile" --output-on-failure` |
| **P2-3** | P2-2 | `[x]` | 扩展 [`SkillRegistry.hpp`](file:///D:/PRJ/NoMoreDay/src/game/foundation/data/SkillRegistry.hpp)/`.cpp`（`DataDrivenSkillProfile` + merge 式 `LoadAuxSkillsFromJson`）；新增 `BakedAuxProfile` + `BakedAuxProfileCache` 组件 + `BakeDataDriven`（及 `Bake` 防假阳性）+ `SkillSystem::RebakeAuxProfiles`；实现 `DataDrivenSkillExecutor` 接入 [`SkillSystem::UpdateStates`](file:///D:/PRJ/NoMoreDay/src/game/systems/skill/SkillSystem.cpp#L1888)。 | `ctest --test-dir build -C RelWithDebInfo -R "DataDrivenExecutor|SkillRegistry" --output-on-failure` |

### Phase 3：状态技能注册表、能力数据模型、`PassiveMechanismSystem` 与 `CapabilityAssembler`

| 任务 ID | 前置依赖 | 状态 | 改动文件与核心范围 | 验收命令 |
| :--- | :--- | :---: | :--- | :--- |
| **P3-1** | P2-3 | `[x]` | 新增 `StatusSkillRegistry`（加载 `status_skills.json`）；补全 `SkillStatusService::Tick` 两阶段安全遍历与失效 `caster` 清理；实现 `status_flags`（`Root`/`Silence`/`Invulnerable`/`CannotCrit`）4 个真实消费端。 | `ctest --test-dir build -C RelWithDebInfo -R "SkillStatusService" --output-on-failure` |
| **P3-2** | P3-1 | `[x]` | 实现 `ActiveMechanismComponent`（16 槽）与 `PassiveMechanismSystem`；删除 [`GameplayState.cpp:376`](file:///D:/PRJ/NoMoreDay/src/game/application/states/GameplayState.cpp#L376) 重复 `MovementStanceSystem::Update` 并加 `stationaryTimer`；`AuraEmitter` 加阵营过滤与 `0.60s` 宽限。 | `ctest --test-dir build -C RelWithDebInfo -R "PassiveMechanism|Aura" --output-on-failure` |
| **P3-3** | P3-2 | `[x]` | 扩展 `AffixDefinition`/`Affix`/`SetBonus`/`StarNode` 的 `status_skill_ids` 与 `ItemFactory`/`ItemPersistenceCodec`；实现 `CapabilityAssembler::ProcessDirtyEntities` 与幂等 `Rebuild`（排在 `StatsSystem::update` 之前），补齐 5 步读档顺序与 `SkillFrameworkConfig::capability_system_enabled`。 | `ctest --test-dir build -C RelWithDebInfo -R "CapabilityAssembler|Save|ItemPersistence" --output-on-failure` |
| **P3-4** | P3-3 | `[x]` | [`EffectSystem.cpp`](file:///D:/PRJ/NoMoreDay/src/game/systems/combat/EffectSystem.cpp) 驱动 `SkillStatusService::Tick` 与 `Root` 同步；[`GameUiSnapshotBuilder.cpp`](file:///D:/PRJ/NoMoreDay/src/game/application/ui/GameUiSnapshotBuilder.cpp#L1044-L1076) 状态栏只读合并展示，零重复。 | `ctest --test-dir build -C RelWithDebInfo -L ci --output-on-failure` |

### Phase 4A & Phase 4B：YOG 工具链、只读门禁与 `10 + 3 + 6` 全链路验收

| 任务 ID | 前置依赖 | 状态 | 改动文件与核心范围 | 验收命令 |
| :--- | :--- | :---: | :--- | :--- |
| **P4A-1** | P3-4 | `[x]` | 编写 `scripts/import_yog_skill_template.py`（`--source-root`/`NMD_YOG_EXTRACT`）与 `tests/fixtures/yog_mock/` 脱敏夹具。 | `python -m unittest tests/python/YogImportMockTest.py` |
| **P4A-2** | P4A-1 | `[x]` | 扩展 `scripts/validate_json.py`（表域 ID 唯一性、跨表引用闭合、`todo_manual_map` 阻断、DAG 无环）；保证 `build.bat check` 调用 `gen_modifier_runtime.py --ensure`（已存在产物只读、不覆盖；干净检出缺失时按需生成后校验）。 | `build.bat check` & `python -m unittest tests/python/YogAssetIntegrityGateTest.py` |
| **P4B-1** | P4A-2 | `[x]` | 正式配置 `1001..1010`、`2001..2003`、`3001..3006`（`3004`=凤凰涅槃）及 `3006` 光环子状态 `3008`（`3007` 预留寒冰屏障）；补齐 Tracy `ZoneScopedN`、`SkillFrameworkV2EndToEndTests.cpp` 与硬断言 `SkillFrameworkV2Benchmark.cpp`（1000 怪 + 满配）。 | `build.bat` & `ctest --test-dir build -C RelWithDebInfo -L "unit|integration|ci" --output-on-failure` & `build.bat release` & `ctest --test-dir build -C Release -R SkillFrameworkV2Benchmark --output-on-failure` |

---

## 4. 测试方法

### 4.1 自动化测试分层规划

| 测试层级 | 新增 / 调整测试文件 | 核心覆盖断言 |
| :--- | :--- | :--- |
| **Python / 工具门禁** | `tests/python/ModifierV3CompilerGateTest.py`<br>`tests/python/YogImportMockTest.py`<br>`tests/python/YogAssetIntegrityGateTest.py` | ① `STAT_CONVERT_*` 自环/互环必拒收并输出环路径，两跳链输出告警；② `format_version == 3` 确定性生成与 `gen_modifier_runtime_v2.py` shim 导入回归；③ 表域 ID 唯一性（`3001..3006` 不与 `runes.json`/`materials.json` 冲突）；④ 悬空引用与 `todo_manual_map` 阻断；⑤ `yog_mock` 离线抽取回归；⑥ `build.bat check` 已存在产物只读不改写，干净检出缺失产物时确定性生成并校验。 |
| **Unit 单元测试** | `tests/unit/ModifierV3RuntimeTests.cpp`<br>`tests/unit/TriggerRuleV2Tests.cpp`<br>`tests/unit/SkillStatusServiceTests.cpp`<br>`tests/unit/DataDrivenExecutorTests.cpp` | ① `64/24/64/16` ABI + v2 `.bin` 拒收；② Pass 2 单跳确定性（`Dex->Phys->Str` 不吃同帧二次增量）、`EvaluateStatsInto` 与 `ModifierDelta` 等价性、`DynamicStatWatch` 5Hz 同帧触发；③ `TriggerRule` 32 槽满告警、8 动作全覆盖、预算拒绝不锁 ICD、`pending_actions` 第 9 条满槽告警、`InterceptLethal` 绝不被普通 `OnTakeDamage` 触发；④ `SkillStatus` 32 槽满告警、`IndependentBySource` 四元组与失效 `caster` 清理、`Tick` 安全遍历、`status_flags` 4 消费端；⑤ `LoadAuxSkillsFromJson` 不清空 1..12、重复 ID 拒收、`Bake` 对 `DataDriven` 置 `is_baked=false`、`BakedAuxProfileCache` 16 槽去重/满槽降级；⑥ `capability_system_enabled=false` 完整回退。 |
| **Integration 集成测试** | `tests/integration/SkillFrameworkV2EndToEndTests.cpp`<br>`tests/integration/ChainAndBounceDeliveryTests.cpp` | ① 19 种已发射事件真实触发回归 + 10 种无发射点事件合成验证；② `trigger_depth == 2` 跨 `on_hit`/`on_arrive`/`on_expire`/`leave_field` 阻断；③ `ChainBranch` + `Projectile` 撞墙/敌间弹射；④ 完整跑通 `1001..1010` + `2001..2003` + `3001..3006`（炼狱之触、静电积蓄、移动堡垒、凤凰涅槃跨换装锁 `120s` CD、狂战士之怒 + 闪避光环及其子状态 `3008`）；⑤ `source_prebaked` 无重复加乘断言；⑥ 旧 v4 存档 100% 兼容、限时状态/`120s` CD round-trip、脱穿装备 10 次幂等；⑦ UI 合并视图无重复与剑修 1..12 零回归。 |
| **Performance 性能基线** | `tests/performance/SkillFrameworkV2Benchmark.cpp` | Release 构建 + 1000 怪物 + 满配玩家（4 光环 + `3001..3006`）+ 10 帧预热 + 300 帧采样，硬 `CHECK`：`CHECK(framework_frame_mean_ms < 0.15)` 且 `CHECK(attr_pipeline_ratio <= 1.15)`。 |

### 4.2 构建与回归命令

```bat
:: 1. 静态校验与 UMR v3 编译门禁检查（已存在产物只读校验，干净检出缺失时按需生成）
build.bat check

:: 2. 全量 RelWithDebInfo 构建（严禁使用 debug）
build.bat
```

```powershell
# 3. 单元测试与集成/CI 回归
ctest --test-dir build -C RelWithDebInfo -L unit --output-on-failure
ctest --test-dir build -C RelWithDebInfo -L integration --output-on-failure
ctest --test-dir build -C RelWithDebInfo -L ci --output-on-failure

# 4. Python 门禁套件
python -m unittest discover -s tests/python -p "*Test.py"

# 5. Release 性能基准（Phase 4B 验收，含硬 CHECK 断言）
build.bat release
ctest --test-dir build -C Release -R SkillFrameworkV2Benchmark --output-on-failure
```

---

## 5. 验证任务完成（Definition of Done）

全部满足以下退出标准方可判定本项目实施完成并进入代码 Review 流程：

1. **工具链与门禁纯洁性**：`build.bat check`（已存在产物不覆盖，干净检出缺失时确定性生成）、`build.bat`（RelWithDebInfo）与全量 Python 门禁测试 100% 通过。
2. **ABI、零堆与架构合规**：
   - `ModifierRuntimeHeader(64B)`、`ModifierRuntimeRecord(24B)`、`ModifierRuntimeFilter(64B)`、`ModifierRuntimeOp(16B)` 与 `SkillStatusComponent`、`TriggerRuleComponent`、`ActiveMechanismComponent`、`BakedAuxProfileCache`、`PersistentCooldownComponent`、`DynamicStatWatchComponent` 全部通过 POD `static_assert`；
   - `StatsSystem` 的 `source_prebaked` 语义断言通过，无 UMR 之外的属性旁路；`capability_system_enabled=false` 回退回归通过。
3. **既有功能与存档零回归**：`ctest --test-dir build -C RelWithDebInfo -L ci --output-on-failure`（含剑修 12 技能、旧 Buff/Ailment）100% 通过；旧 v4 存档 100% 向前兼容，脱穿装备 10 次与读档不重置 `120s` 长冷却。
4. **`10 + 3 + 6` 基底包全链路闭环（含光环子状态 `3008`）**：`10` 个 YOG 投递原型（`1001..1010`）在现有 5 主动槽位可装配、施法、伤害/异常/VFX 正确；`3` 个派生子技能（`2001..2003`）、`6` 个状态技能（`3001..3006`，覆盖 `5` 大主题）及 `3006` 光环子状态 `3008` 全部集成测试断言通过；19 种已发射事件真实触发通过。
5. **可失败性能与安全达标**：`ProcBudgetManager` 先于 ICD 生效、`trigger_depth == 2` 阻断三层嵌套；Release `SkillFrameworkV2Benchmark` 硬 `CHECK` 通过 `< 0.15ms/frame` 与 `AttributePipeline` 增幅 `<= 15%`。
