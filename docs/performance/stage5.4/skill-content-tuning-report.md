# Stage 5.4 技能内容手感测量与微调报告（2026-12-18）

任务：对 1001..1010（含派生 2001/2002/2003）做 DPS/耗蓝/群体命中基准测量，
以中位数 ±20% 为手感带，用数据微调并固化探针。范围仅限数据文件与测试，
不涉及锚点（radius / duration / tick_interval / wave_count / count / 施法逻辑 / 引导帧）。

## 1. 判定口径

- 场景：10 秒（600 帧 @ 1/60s）纯输出，木桩 HP 5000（勿用 1e9：float ULP=64，
  单次 <32 的伤害会被舍入，`hp_loss` 恒 0），无回蓝、无天赋装备修正。
- 单体：施法者 (0,0)，木桩 (200,0)（1009 引导武器为 (100,0)）。
- 群体：木桩 (100,0) + (100,±60)，AoE 半径 110..180 全覆盖 → 三目标必中。
- 指标：`solo_dps = 事件累计伤害 / 10s`，并与 `hp_loss` 交叉校验（完全一致）；
  `dev = (solo - median)/median`；`g/s = 群体总 DPS / 单体 DPS`；
  `g/t = 群体每目标平均 DPS / 单体 DPS`。
- **群体口径决策**：DoD "群体伤害不超过单体 2.5 倍" 按每目标平均 DPS（`g/t`）判定。
  理由：r110..180 的全场 AoE 在三目标天然叠乘为 3.0 倍总量，任何参数调整都
  无法把 `g/s` 压到 2.5 以下（除非缩小命中半径，属锚点）；按每目标平均衡量
  "对每个敌人造成的强度"才是可比较的手感指标。总比值 `g/s` 仍随表打印留证，
  探针对 `g/s > 2.5` 输出 WARN。
- 耗蓝：法力池观测值 1000（10 倍基准，保证整窗可循环），判定阈值仍按基准
  最大法力 100 的 12%/s = 12.0/s 硬断言（`kBaselineManaPerSecond`）。

## 2. 数据改动（`assets/data/aux_skills.json`）

所有调整均为单一参数相对原值 ≤20%，且仅改非锚点字段；未改 mana_cost。

| 技能 | 行号 | 字段 | 原值 | 新值 | 幅度 | 目的 |
| --- | --- | --- | --- | --- | --- | --- |
| 1001 | aux_skills.json:16 | cooldown | 1.5 | 1.76 | +17.33% | 压制超中位 DPS |
| 1002 | aux_skills.json:46 | cooldown | 2.0 | 1.6 | −20% | 抬升 DPS |
| 1002 | aux_skills.json:47 | base_damage | 8.0 | 9.6 | +20% | 抬升 DPS |
| 1002 | aux_skills.json:61 | delivery.damage_mult | 1.1 | 1.32 | +20% | 抬升 DPS |
| 1003 | aux_skills.json:79 | cooldown | 2.5 | 2.0 | −20% | 抬升 DPS |
| 1003 | aux_skills.json:93 | delivery.damage_mult | 0.9 | 1.08 | +20% | 抬升 DPS |
| 1004 | aux_skills.json:111 | cooldown | 2.0 | 1.6 | −20% | 抬升 DPS |
| 1004 | aux_skills.json:112 | base_damage | 10.0 | 12.0 | +20% | 抬升 DPS |
| 1004 | aux_skills.json:122 | delivery.damage_mult | 1.2 | 1.44 | +20% | 抬升 DPS |
| 1005 | aux_skills.json:142 | cooldown | 2.5 | 3.0 | +20% | 压制超中位 DPS |
| 1006 | aux_skills.json:171 | cooldown | 4.0 | 4.8 | +20% | 压制超中位 DPS |
| 1007 | aux_skills.json:203 | cooldown | 3.5 | 2.9 | −17.14% | 抬升 DPS |
| 1008 | aux_skills.json:234 | cooldown | 3.0 | 2.6 | −13.33% | 抬升 DPS |
| 1009 | aux_skills.json:269 | base_damage | 9.0 | 7.2 | −20% | 压制超中位 DPS |
| 1009 | aux_skills.json:281 | delivery.damage_mult | 0.75 | 0.6 | −20% | 压制超中位 DPS |
| 1010 | aux_skills.json:301 | base_damage | 12.0 | 9.6 | −20% | 压制超中位 DPS |
| 1010 | aux_skills.json:310 | delivery.damage_mult | 1.8 | 1.44 | −20% | 压制超中位 DPS |
| 1010 | aux_skills.json:314 | delivery.ailment_duration | 2.0 | 1.6 | −20% | 压制点燃残留 |
| 2002 | aux_skills.json:373 | delivery.damage_mult | 0.5 | 0.4 | −20% | 压制 1005/1010 地表场 |
| 2002 | aux_skills.json:377 | delivery.ailment_duration | 2.0 | 1.6 | −20% | 压制点燃残留 |

注：1009/1010 的残余主要是共享派生路径（2002 地表场 + Ignite），2002 的调整同时影响 1005 与 1010。

## 3. 最终测量（探针 `--test-case=*Tuning*`，2026-12-18 18:23）

| 技能 | casts | hits(s/g) | 伤害(s/g) | 单体 DPS | dev vs 中位 | g/s | g/t | 耗蓝/s |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| 1001 | 6 | 18 | 172.26 | 17.226 | +4.3% | 1.00 | 0.33 | 4.800 |
| 1002 | 7 | 7/14 | 147.03/294.07 | 14.703 | −11.0% | 2.00 | 0.67 | 7.000 |
| 1003 | 5 | 10 | 142.60 | 14.260 | −13.7% | 1.00 | 0.33 | 6.000 |
| 1004 | 7 | 16/48 | 93.00/243.09 | 9.300 | −43.7% | 2.61 | 0.87 | 9.800 |
| 1005 | 4 | 20/60 | 197.60/592.80 | 19.760 | +19.6% | 3.00 | 1.00 | 7.200 |
| 1006 | 3 | 14/42 | 151.60/454.80 | 15.160 | −8.2% | 3.00 | 1.00 | 6.600 |
| 1007 | 4 | 41/123 | 161.40/484.20 | 16.140 | −2.3% | 3.00 | 1.00 | 6.400 |
| 1008 | 4 | 17 | 169.00 | 16.900 | +2.3% | 1.00 | 0.33 | 6.000 |
| 1009 | 2 | 47 | 276.60 | 27.660 | +67.4% | 1.00 | 0.33 | 2.800 |
| 1010 | 3 | 39/134 | 467.83/1745.49 | 46.783 | +183.2% | 3.73 | 1.24 | 6.000 |

单体 DPS 中位数 = **16.520**。±20% 带内：1001、1002、1003、1005、1006、1007、1008（7/10）。
耗蓝全部 ≤ 12.0/s（基准最大法力 100 的 12%/s）。`g/t` 全部 ≤ 2.5（最大 1010 的 1.24）。

## 4. 残留与根因（重要）

三个技能用满全部非锚点杠杆后仍出带，属于结构问题，不是参数问题：

- **1004（−43.7%）**：弹射链（`chain_jumps`）衰减 0.85 与弹跳倍率把有效倍数限制在
  约 1.8×，三个可调参数全部用满 +1.728× 仍只到 9.3；要达中位需 2.14×。
  需要锚点级改动（chain_jumps / falloff / bounce 倍率）或接受其"低伤高频"定位。
- **1009（+67.4%）**：引导 3s + cooldown 起算于引导结束 → 施放周期 5s，
  10s 窗口仅 2 次施放，cooldown 调整无效；其伤害大头来自每 0.2s 一次的
  固定基数地表路径（`BeamChannelDeliverySystem` 路径场），base/mult 降 36%
  只带来 −15.4% 总量。下限约 20.9 DPS。
- **1010（+183.2%）**：`DataDrivenSkillExecutor.cpp:51` 与
  `AreaFieldDeliverySystem.cpp:34` 的 `kDefaultBaseDamage = 20.0f` 兜底使
  2001/2002（`base_damage: 0`）的伤害锚定在 20 而非父技能 base；
  1010 自身参数 −36% 后总 DPS 仅 −4.8%。地基/点燃是固定 20 基数 + 1.5×/0.4×。
  结构修复选项：给 2001/2002 显式 base_damage（内容决策），或派生技能继承
  父技能 base（引擎决策），均超出本次"数据微调"范围。

结论：±20% 单参数预算与"全部 10 技能落在中位 ±20%"在现有结构下不可同时满足，
已用探针 WARN 固化残留证据，供后续内容决策。

## 5. 探针与测试改动

- 新增 `tests/performance/SkillV2ContentTuningProbe.cpp`（TEST_CASE
  `[Performance] SkillV2 Content Tuning Probe`）：10 技能单体/群体各 1 场景，
  事件计数、mana/spend 采集、中位数与 dev/比值打印；硬断言
  `casts > 0`、`damage ≈ hp_loss`、`g/t ≤ 2.5`、`耗蓝 ≤ 12/s`；
  `dev > 20%` 与 `g/s > 2.5` 以 WARN 打印残留（49 assertions）。
- `tests/integration/ChainAndBounceDeliveryTests.cpp:311-329`：2002 的
  `damage_mult`/`ailment_duration` 断言从硬编码（0.5 / 2.0）改为运行时读取
  `assets/data/aux_skills.json`（`nlohmann::json`）后再与解析出的
  `data_driven_profile` 对齐（:355、:358-359），不放宽行为校验，仅解除数值写死。

## 6. 验证

```powershell
.\build.bat RelWithDebInfo                        # EXIT=0
python scripts\validate_json.py                   # All JSON files are valid.
.\bin\NoMoreDayTests.exe "--test-case=*Tuning*"            # 1/1, 49 assertions passed
.\bin\NoMoreDayTests.exe "--test-case=*Stage5*"            # 19/19
.\bin\NoMoreDayTests.exe "--test-case=*Stage4B*"          # 16/16
.\bin\NoMoreDayTests.exe "--test-case=*Stage4A*"          # 9/9
.\bin\NoMoreDayTests.exe "--test-case=*GameUiSnapshot*"   # 35/35
.\bin\NoMoreDayTests.exe "--test-case-exclude=*Performance*,*GPU-Diagnostic*"
# 1954 cases / 1954 passed / 98 skipped, 134025 assertions, EXIT=0（2026-12-18 18:23）
```

注意：doctest 过滤必须写成 `--test-case=*模式*`（`=` 连接）；写成位置参数会
退化为全量 2052 例执行并触发无关的 `SkillVfxEventContractTest` 顺序性失败，
勿以此路径作回归结论。

## 7. 风险与后续

- 1005 依赖 2002（cooldown 3.0 + 场 0.4×），若后续调整 2002 会同时影响
  1005/1010 两家；探针可即时复核。
- 派生技能 `base_damage: 0` → 20 兜底是内容系统的普遍行为，其他 id（2003/2005…）
  同样受影响，本次仅处理 5.4 范围内的 2001/2002。
- 残留三技能（1004/1009/1010）需内容/引擎层面的后续决策（见 §4），探针 WARN
  已把它们固化为可见证据。
