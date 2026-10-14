# 技能 3~12 修复代码跨视角审计（2026-10-14）

- 审计对象：本轮针对技能 3~12 专精审计结论落地的六项修复（M2/M3/M4/L1/L3/M6）及其测试改动。
- 审计方式：并行派发 5 个独立只读子代理，从不同视角交叉审计，再由主代理逐条复核，最后以编译 + 定向测试作为运行证据。
- 审计视角：
  - A1 语义正确性（对照 `设计文档/职业设计草案_剑修.md`）
  - A2 回归与副作用（调用方、数据结构、并行/线程安全）
  - A3 数据与管线（是否存在重复交付、schema/manifest、README、其他消费点）
  - A4 代码质量（命名、注释、内存布局、规范）
  - A5 测试质量（断言强度、敏感性、覆盖缺口、偶然覆盖率）
- 结论：**修改**（本轮审计发现 1 项 High 级静态缺陷与若干中低项，已就地修复并复验；另登记 2 项需实机复现的留置项）。

---

## 1. 变更清单（审计对象）

| 项 | 节点 | 文件 | 变更 |
|---|---|---|---|
| M2 | 技能4 434 完全招架 | `src/game/systems/skill/ProjectileSystem.cpp:27-37`、`:518-546`、`:740-746` | `DeferredAction` 增 `bool perfect_parry`；拦截块新增 perfect-parry 优先分支；消费者不再扣飞剑 |
| M3 | 技能7 710 | `src/game/systems/skill/BeamChannelDeliverySystem.cpp:255-259` | `more` 按 `pts710 × charge_stacks` 缩放 |
| M4 | 技能3 311 | `src/game/systems/skill/behaviors/BladeFormation.cpp:157-163` | `damage_penalty` 改读数据键并加 `std::clamp` |
| L1 | 技能3 334 | `src/game/systems/skill/behaviors/BladeFormation.cpp:170-174` | 击晕几率改读数据键 × 点数，`std::min(1.0f, …)` 封顶 |
| L3 | 技能7 750 | `src/game/systems/skill/BeamChannelDeliverySystem.cpp:860-865` | 牵引冲量改按本 tick 间隔折算 |
| M6 | 技能5 巨剑范围 | `src/game/systems/skill/BeamChannelDeliverySystem.cpp:1176-1180`、`:1213-1215` | 解析档案的 `skill_id` 提取为 `barrageSkillId`，巨剑门禁加 `== 5u` |
| 附带 | — | `assets/data/skill_mechanics_schema.json` | 新增 311/334 消费点后重生成 manifest |
| 测试 | — | `tests/functional/BladeFormationNodes.cpp`、`tests/functional/MindBladeNodes.cpp`、`tests/integration/SkillSystemTests.cpp` | 1 处断言更新 + 4 个新用例 |

---

## 2. 本轮审计新发现

### 2.1 High：节点 750 引力坍缩冲量量纲错误（已修复）

- 发现方：A1（M1 误判为量纲）、A2（H1 判为帧长依赖）。
- 事实：`src/game/systems/skill/BeamChannelDeliverySystem.cpp` 的牵引块位于 **每-tick** 处理内（tick 门约 `:775-779`），`dt` 为帧长。原实现 `vel->vx += to.x * pullStrength * dt`（`pull_strength` 默认 150）使冲量既随帧率变化，量级也与同文件节点 712 的逐帧加速度不一致。
- 修复：改为 `* beam.tick_interval`（`BeamChannelDeliverySystem.cpp:860-865`），与 712（`:644-648`）量纲一致且帧率无关。`tick_interval` 默认 0.3s（`MindBlade.cpp:33/71`）。
- 测试：`tests/functional/MindBladeNodes.cpp:808-844` 断言「dt 翻倍冲量不变」且「幅度 = `pullStrength`(150) × `tick_interval`」。

### 2.2 Medium：注释漂移（已修复）

- 发现方：A3（L-4）、A4（#6）。
- `src/game/systems/skill/behaviors/BladeFormation.cpp:153` 旧注释仍写「Node 311: 0.6f 衰减」，与数据驱动实现不符 → 改为数据键说明。
- `src/game/systems/skill/BeamChannelDeliverySystem.cpp:256` 注释「最高 4 层」对每点缩放有歧义 → 改为「层数上限由数据键 `max_stacks` 决定」。
- A3 L-4 提到的 `SkillSpecializationBaker.cpp:826-874` 技能7 大块 `feature_flags` 写入、`BladeFormation.cpp` 内「311 附加 chunk」注释：经复核均未被本轮改动影响，未变更。

### 2.3 Medium：M4 防御性 clamp（已采纳）

- 发现方：A4（#8）。
- `damage_penalty` 现为 `std::clamp(1.0f - mech.GetFloat(…, "damage_penalty", 0.40f), 0.0f, 1.0f)`（`BladeFormation.cpp:157-163`），避免数据越界放大。
- 同时复核 A1 指出的「Doc 措辞 vs 数据」问题：设计文档 `设计文档/职业设计草案_剑修.md` 对 311 写「降低 40%」（对应数据乘子 0.6），非「降至 40%」；`damage_penalty=0.40` 与旧硬编码 0.6 数值等价——**M4 是「消除硬编码」而非修数值**，行为对玩家不变。

### 2.4 Low：测试敏感性不足（已加强）

- 发现方：A5（H1/H2、M2/M3）。
- 334 断言原为 `== Approx(1.0f)`，掩盖「数据 33.33 × 3 = 0.9999」（会被 `min` 与旧硬编码同时满足）→ 改为精确 `Approx(0.9999f)`（`tests/functional/BladeFormationNodes.cpp:707`），钉住数据驱动值。
- 311 用例 0.6 与旧硬编码 `0.6f` 数值相同，无突变敏感性 → 在用例内加 characterization 说明（`BladeFormationNodes.cpp:729-733`）；数据驱动性由 schema 键名门禁（`SkillMechanicsKeySchemaTests`）保障。
- 750 用例改为断言帧率无关 + 幅度换算（见 2.1），避免「只验方向不验量级」。
- 710 用例（`MindBladeNodes.cpp:778-807`）以 pts710=5 vs 1、固定 `charge_stacks=4`、`crit_chance=0`、`tick_timer=0` 比较伤害，比值 `2.0/1.2 ≈ 1.6667`，具备突变敏感性。
- 新增 434 集成用例（`tests/integration/SkillSystemTests.cpp`）覆盖「充能就绪 + 几率 0」的完全招架路径。

---

## 3. 已确认但留置 / 上报（不在本轮范围或需前置条件）

| 编号 | 级别 | 内容 | 证据 | 处置 |
|---|---|---|---|---|
| H-并行 | Medium（并行化后 High） | 434 分支在模拟阶段写 `ward` 状态（消耗充能）；若 `ProjectileSystem` 接入 taskflow executor，同帧多投射物命中同一 ward 会数据竞争且一次充能触发两次招架。当前生产与测试均传 `nullptr`（`GameplayState.cpp:377`），暂不可达。 | `ProjectileSystem.cpp:518-546` | 上报，建议将充能消费移入串行 `DeferredAction` 阶段 |
| 表现型投射物 | Low | `visual_only` 投射物命中也会消耗唯一充能 | `ProjectileSystem.cpp:520-535` | 上报，需设计口径 |
| RNG 次序 | Low | 434 就绪时跳过几率 roll，改变 RNG 消费序列，可能影响依赖序列的回放/确定性测试 | `ProjectileSystem.cpp:520-535` | 已注释说明，可接受 |
| 同类硬编码残留 | Medium | 「数据键存在而代码硬编码」的横向残留：`BladeFormation.cpp:154`（330 巨剑伤害）、`:193`（攻速）、`:196`（313 攻速折算）、`:1020-1022`（501 频率/ramp）、`:1042-1047`（531 层数/时长） | 见 A3 | 上报，建议专项收口 |
| A4 #1 | Low | `DeferredAction` 构造样板可提取 lambda | `ProjectileSystem.cpp` | 未采纳（改动面 > 收益） |
| A4 #3 | 误报 | 曾判 `DeferredAction` 由 32→36 字节；实测 `perfect_parry` 置于 `bool flag` 之后复用尾部填充，`sizeof` 仍为 32 | `ProjectileSystem.cpp:29-37` | 无需处理 |
| A4 #4 | Low | `parryAct.value` 未显式初始化（无功能影响） | `ProjectileSystem.cpp:518-535` | 未采纳（保持一致风格） |
| A4 #7 | Low | `:1190` 未复用 `barrageSkillId`（同文件 :1213 已复用） | `BeamChannelDeliverySystem.cpp:1190` | 未采纳（该分支本身已限定技能5） |
| A4 #9 | Low | `BladeFormation.cpp:465/:631` 热路径构造 `std::string` | 见 A4 | 上报（既有问题，非本 diff） |
| A4 #2 | Low | `.clang-format` 配置（Allman）与实际 K&R 不符 | — | 上报，全局性问题，建议单独处理 |
| A5 H3 | Low | M6 弹幕门禁无负向回归测试（构造非技能5 且带位 4096 的档案较难） | `BeamChannelDeliverySystem.cpp:1176-1180` | 上报（易碎，不纳入本轮） |

---

## 4. 判定为误报 / 可接受

- **A1**：311/334/710/750 概率/4096 门禁/434「不耗剑」与双路径互斥、均**语义正确**；无 UMR 或烘焙层重复交付（`assets/data/modifier_v2/skill_spec_modifiers.json` 不含这 5 个节点记录，`SkillSpecializationBaker` 仅置 `feature_flags` 位）。
- **334 满点 99.99% vs 描述 100%**：数据精度问题，功能可忽略；且正常配点不可达，`std::min` 只是防御。
- **A2 其余**：未发现本轮改动对技能 1/2 修复引入真实回归。
- **A3 其余**：schema manifest 重生成属必要附带产物，`--check` 已恢复通过。

---

## 5. 验证证据

- 构建：`build.bat`（RelWithDebInfo / VS18）→ `EXIT=0`，含 `Checking skill mechanics schema... OK`。
- 定向测试（RelWithDebInfo）：
  - `--test-case="*BladeFormation*,*MindBlade*,*BladeWard*"` → **35 / 35 passed，293 assertions，0 failed**
  - `--test-case="*BladeWard*,*BeamChannel*,*SkillSpec*"` → **61 / 61 passed，795 assertions，0 failed**
- 说明：本轮仅做定向回归，未跑全量 ctest。

---

## 6. 限制与后续

1. 5 个子代理均**只有 glob/grep/read 三件套**（无 MCP 图谱工具、无 shell、无写工具），未编译、未运行测试，其结论均为静态读码；`check_index_coverage` 未执行。以上结论已由主代理逐条复核并辅以编译/测试证据。
2. 留置项 H1（技能10/11/12 节点 1011/1111/1211 自触发双轨）、M1（节点 575 单位错误）按用户裁定需实机复现后再处理。
3. 建议补测：M6 负向用例、表现型投射物消耗充能口径、节点 434 在并行执行器下的行为（若 ProjectileSystem 后续并行化）。
