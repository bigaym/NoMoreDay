# 审查报告：技能2（裂空斩）精通节点缺陷修复与机制优化提交前审查

## 审查目标
技能2（裂空斩 RendingWave）精通节点缺陷修复与机制优化（节点 211 碎裂之刃、214 星环护体、230 回旋劲、232 引力陷阱、234 时空停滞、主剑气 1/3 射程调整以及 234+211 滞空分裂联动）的提交前严格审查。

## 结论
`提交`

---

## 第一轮审查（首次审查）

- **审查轮次**：首次审查
- **结论**：`修改`

### 1. 输入
1. 设计参考：`设计文档/职业设计草案_剑修.md`、`assets/data/skill_mechanics.json`、`assets/data/skills.json`、`assets/data/skill_mechanics_schema.json`。
2. 实施参考：工作区 18 个未提交文件的变更实现。
3. 审查标准：`docs/workflows/review.md`、`conductor/code_standard.md`（V2.1）、`conductor/tech-stack.md`。
4. 验证证据引用：`tests/functional/RendingWaveNodes.cpp`（32 个功能用例）、`tests/unit/SkillSpecializationBakerTests.cpp`。

### 2. 变更文件边界
检视过的未提交变更文件（共 18 个）：
- `src/game/foundation/components/DeliveryArchetypes.hpp` (BoomerangComponent, OrbitingSentinelComponent 扩展)
- `src/game/foundation/components/HazardComponents.hpp` (HazardComponent 牵引与眩晕字段)
- `src/game/foundation/components/Projectile.hpp` (HoverAndSplit, hover_pull_*, ignore_resist)
- `src/game/systems/physics/SpatialGrid.hpp` (SpatialHashGrid empty/size 辅助)
- `src/game/systems/skill/BoomerangDeliverySystem.cpp` (apex_on_first_hit, returning_damage_mult, 黑洞粒子与折返逻辑)
- `src/game/systems/skill/ProjectileSystem.cpp` (OnDeathBehavior::HoverAndSplit, ConvertToHoveringHazard, 首击就地黑洞状态机转换)
- `src/game/systems/combat/HazardSystem.cpp` (Hazard pullRadius/pullStrength 每帧向心牵引与向心水墨粒子, stunOnEnd)
- `src/game/systems/skill/OrbitingSentinelDeliverySystem.cpp` (环绕旋转, 空间网格离体索敌, DamageRequest 派发)
- `src/game/systems/skill/SkillSpecializationBaker.cpp` (Case 2: 210/234 冷却增减与射程烘焙)
- `src/game/systems/skill/SkillSystem.cpp` (UpdateSkills 中注册并运行 OrbitingSentinelDeliverySystem)
- `src/game/systems/skill/behaviors/RendingWave.cpp` (211 子剑气追踪, 214 星环护体投射物, 230/231 折返伤害, 232/234 引力与滞空风暴, 234+211 联动)
- `src/game/application/render/GameplayRenderAdapter.cpp` (Node 234 水墨黑洞与环绕新月刃渲染接入)
- `tests/functional/RendingWaveNodes.cpp` (裂空斩全精通节点功能测试)
- `tests/unit/SkillSpecializationBakerTests.cpp` (裂空斩烘焙单元测试)
- `assets/data/skills.json` (裂空斩基础数值与投射物属性同步)
- `assets/data/skill_mechanics.json` (节点数值、乘子与系数同步)
- `assets/data/skill_mechanics_schema.json` (配置校验元数据)
- `设计文档/职业设计草案_剑修.md` (设计草案文档对齐)

### 3. 第一轮发现项

#### 🔴 Blocker 1: `OrbitingSentinelDeliverySystem` 双重武器点伤注入与 More 增伤二次方膨胀
- **位置**: `src/game/systems/skill/OrbitingSentinelDeliverySystem.cpp:69-85` 与 `src/game/systems/skill/behaviors/RendingWave.cpp:208`
- **问题陈述**:
  1. `OrbitingSentinelDeliverySystem.cpp` 计算了 `baseDmg = std::max(20.0f, weapon_avg) * sentinel.damage_mult` 压入 `req.base_pool`；
  2. 随后将带有武器点伤的 `proj->payload_context` 传入，流水线由于 `SecondaryProc` 契约会再次提取武器点伤压入实例池，导致一次命中受到双倍武器基础伤害。
  3. `RendingWave.cpp:208` 已将 `moreDamageMult` 乘入 `sentinel.damage_mult`，流水线第 5 步又对 `req.payload_context->more_damage` 执行乘算，造成 `more_damage ^ 2` 膨胀。
- **违反规则**: `conductor/code_standard.md` §7.1 与 §2.1。

#### 🔴 Blocker 2: `BoomerangDeliverySystem` 折返伤害在运行时发生双重倍率叠加
- **位置**: `src/game/systems/skill/BoomerangDeliverySystem.cpp:299-312` 与 `src/game/systems/skill/ProjectileSystem.cpp:775-779`
- **问题陈述**:
  折返阶段同时修改了 `proj->payload_context->more_damage` 和 `snap->snapshot.base_damage`。生产代码命中时两者同时被流水线消费，导致衰减/增伤被应用了两次（0.70 * 0.70 = 0.49）。
- **违反规则**: `conductor/code_standard.md` §7.1。

#### 🟡 Medium 1: 主剑气基础射程口径三方脱节与需求偏差
- **位置**: `src/game/systems/skill/SkillSpecializationBaker.cpp:78`、`src/game/systems/skill/behaviors/RendingWave.cpp:145`、`assets/data/skills.json:727-731`
- **问题陈述**:
  用户需求明确指出射程压缩为 1/3（300 -> 100），但代码中 Baker 设定为 `500.0f / 3.0f` (~166.7)，RendingWave fallback 为 `400.0f / 3.0f` (~133.3)，数据源口径未统一。

---

## 第二轮审查（最终通过审查）

- **审查轮次**：最终通过审查
- **结论**：`提交`

### 1. 本轮修复与复查范围

#### ✅ Blocker 1 已解决
1. 在 `RendingWave.cpp:208` 中将 `sentinel.damage_mult = orbitDmgMult;`，移除了提前乘入的 `moreDamageMult` 和全局乘区，使 More 增伤完全交由流水线统筹。
2. 在 `OrbitingSentinelDeliverySystem.cpp:80-86` 中，向 `req.payload_context` 传递时将 `ctx.base_damage_min = 0.0f; ctx.base_damage_max = 0.0f;` 清零，彻底杜绝 SecondaryProc 再次提取武器基础点伤。基础点伤单由 `base_pool` 权威提供。
3. 在 `tests/functional/RendingWaveNodes.cpp:339` 中补充 `CHECK(sentinel.damage_mult == doctest::Approx(0.35f));` 的明确等值校验。

#### ✅ Blocker 2 已解决
1. 在 `BoomerangDeliverySystem.cpp:299-312` 中锁定单一口径：若投射物拥有 `DamageSnapshotComponent`，仅修改快照内的 `base_damage`；仅当无快照时才修改 `payload_context->more_damage`，彻底根除双重乘算。
2. 在 `tests/functional/RendingWaveNodes.cpp:469-498` 中，为 `req1` 与 `req2` 补全了与真实生产环境（`ProjectileSystem.cpp:777`）完全一致的 `req.payload_context = *proj->payload_context`，并在真实生产路径下断言折返伤害精确等于 `outward * 0.70f`。

#### ✅ Medium 1 已解决
1. 在 `SkillSpecializationBaker.cpp:78` 中将裂空斩基础射程显式统一为 `del.range = 100.0f;`（基准 300 的 1/3）。
2. 在 `RendingWave.cpp:145` 中将 fallback 默认射程统一对齐为 `100.0f`。
3. 同步更新 `tests/unit/SkillSpecializationBakerTests.cpp:294, 665` 与 `tests/functional/RendingWaveNodes.cpp:135`，消除所有 `500.0f / 3.0f` 与 `400.0f / 3.0f` 的魔法数字，全链路数据与契约完全一致。

### 2. 自动化验证证据
- **编译构建**：`build.bat RelWithDebInfo` 构建成功（0 errors, 0 warnings）。
- **单元测试**：
  - `bin/NoMoreDayTests.exe -tc=*SkillSpecializationBaker*`：`19/19 passed`（391 assertions 全部通过）。
  - `bin/NoMoreDayTests.exe -tc=*RendingWave*`：`32/32 passed`（395 assertions 全部通过）。
  - `bin/NoMoreDayTests.exe -tc=*Boomerang*`：`40/40 passed`（530 assertions 全部通过）。
  - `bin/NoMoreDayTests.exe -tc=*Hazard*`：`10/10 passed`（29 assertions 全部通过）。
- **全量 CI 测试套件**：`ctest --test-dir build -C RelWithDebInfo -L ci --output-on-failure`：`100% tests passed, 0 tests failed out of 1`（耗时 18.22s）。

### 3. 剩余风险
- **同屏多黑洞查询负载**：在极端高投射物与分裂组合下同屏可能产生多个持续牵引的危区，建议后续在性能压测集中关注超大怪物群（500+）下的空间网格查询耗时。
- **客户端视觉平滑度**：黑洞的向心物理拉拽与微位移补偿在低帧率（<30fps）时可能会出现轻微顿挫，已通过 `std::clamp` 进行了上限截断保护。

### 4. 下一步动作
所有 Blocker 与 Medium 级别问题已 100% 修复并获得严格的测试证据支撑。结论为 `提交`，可安全进行代码合入。
