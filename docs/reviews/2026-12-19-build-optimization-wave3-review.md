# 编译与模块化优化 Wave 3 验收审查报告

- 日期：2026-12-19
- 范围：Wave 3（T20–T25），并汇总 Wave 1/2/3 最终门禁证据
- 结论：**提交**（最终状态：T20–T25 已实施并通过功能/门禁验证；T25 已按用户确认关闭并标记 `[x]`；运行期逻辑只读审计未发现缺陷、未修改源码；全量冷构建降幅 36.49% 未达 ≥45% 目标的性能项经用户确认豁免、不作为阻塞。首轮及补审的“修改”结论为过程记录，已由第 5 节最终收口取代）

## 1. 实测结果

| 指标 | 基线 | 目标 | T25 首轮实测 | T25 二次优化后实测 | 判定 |
|---|---:|---:|---:|---:|---|
| 全量冷构建 `build.bat all` | 371.76 s | 降幅 ≥45%（≤204.47 s） | 240.79 s（35.23%） | **236.12 s（36.49%）** | 未达标 |
| 典型单 `.cpp` 增量编链（`TilemapCollisionSystem.cpp`） | 12.65 s | 2~5 s | 4.90 s | 4.90 s | 达标 |
| 重型单 TU（`SkillSystem.cpp` touch `build.bat`） | 12.65 s（Wave 1 点测 13.43 s） | 2~5 s | 15.39 s | **4.01 s**（拆分后所有 SkillSystem TU ≤4.87 s） | 达标 |
| `ItemFactory.hpp` 波及测试 `.cpp` | 182 | <25 | 20 | **20** | 达标 |
| `SaveManager.hpp` 波及测试 `.cpp` | 171 | <10 | 11 | **9** | 达标 |
| 局部专精结构 `BladeWardComponent.hpp` 波及 TU | `SkillDefs` 359 | <45 | 17 TU（9 tests） | **17 TU（9 tests）** | 达标 |
| `GPUData.hpp` 波及 TU | 205 | 向纯渲染收敛 | 1 object（仅 ABI 治理测试） | **1 object** | 达标 |
| PCH 体积（RelWithDebInfo） | 10.7 GB / 28 份 | <0.6 GB / 3 份 | 3 份，624,492,544 B（0.582 GiB；SI 0.624 GB） | 同左 | 按 `/1GB` 口径达标，SI 口径风险保留 |
| 未声明跨目标 include | 35 | 0 | 0 | **0** | 达标 |
| Engine 反向 include | 3 | 0 | 0 | **0** | 达标 |
| 无修改空跑 `build.bat` | 8.36~10.71 s | <1.2 s | 2.47 s（单次采样） | **热态 0.98–1.16 s（最近 1.01 s；冷启动首测 1.81 s）** | 热态达标，偶发冷启动波动保留记录 |
| 强制全量 precheck | 10.71 s | <2.0 s | 1.26 s | **1.29 s** | 达标 |

波及 TU 采用自有 include 图/闭包与 Ninja deps 交叉核对；`ninja -t deps` 存在部分中文 locale `#deps 0` 记录，不作为唯一计数依据。冷构建墙钟由日志创建/完成时间与 `.ninja_log`（753 entries、709 objs、max_end 229746 ms、obj 总 CPU 3,075,652 ms）交叉确认。

## 2. 功能与门禁证据

最终二次优化后实测：

- `build.bat all`：构建成功（`[Build] All steps completed successfully`）；清空 `build-ninja/` 后冷构建日志 `%TEMP%
md_t25_cold_final.log`，墙钟 236.12 s。
- `python scripts/run_prechecks.py`：exit=0（1.29 s）。
- `python scripts/check_module_boundaries.py`：Schema 3.0 PASS（37 targets、undeclared=0、architecture=0，Observed/ledger edges 0/0）。
- `python scripts/check_core_candidate_contract.py`：PASS；`python tests/python/ModuleBoundaryCheckerTest.py`：31 tests OK。
- 冷构建后 `ctest --test-dir build-ninja -L unit`：32/32 PASS（28.77 s）。
- 冷构建后 `ctest --test-dir build-ninja -L integration`：24/24 PASS（15.91 s）。
- 冷构建后 `ctest --test-dir build-ninja -L ci`：8/8 PASS（20.53 s）。
- `bin\NoMoreDayTests_Unit.exe --test-case="*Save*"`：首轮记录 26/26 test cases、455/455 assertions PASS（存档 roundtrip/兼容格式回归；二次优化未改存档格式）。
- 空跑复测：连续热态 `build.bat` 1.01 s（0.98–1.16 s 范围内；重建后首测偶发 1.81 s）；touch `SkillSystem.cpp` 后 `build.bat` 4.01 s。
- 构建目录 `build-ninja/` 约 3.62 GiB；PCH 3 份。

## 3. 结论与遗留

- T20（JSON 序列化剥离）、T21（`SkillDefs` 拆分）、T22（`Stats` 拆分）、T23（`Common` 拆分）、T24（`GPUData` 拆分）均已落地并通过编译、测试与边界门禁，计划对应项已回填 `[x]`。
- T25 二次方案内优化落地：重型 `SkillSystem.cpp` 拆为多 TU（主文件 touch 4.01 s，主拆分 TU 均 ≤4.87 s）；新增 `SkillSnapshot.hpp`/细粒度序列化头/`ShadowComponents.hpp`/`PhantomTranceComponents.hpp`/`SwordArrayComponents.hpp`/`ExecutedTag.hpp`/`BladeWardComponent.hpp`；`SaveManager.hpp` 测试波及 11→9；`build.bat` 增加 VS 环境缓存与成功构建标记，空跑进入 <1.2 s。
- 首轮审查结论（历史）：T25 当时未全面达标——全量冷构建 236.12 s，降幅 36.49% 低于 ≥45%（距 ≤204.47 s 约差 31.65 s）；按原计划约定未达标不得标 `[x]`，当时标记 `[~]`、结论为 **修改**。该中间结论已被第 5 节最终收口取代。
- 用户已明确“不要过多做方案之外的优化”；后续用户进一步确认不再以性能目标为阻塞、只处理可能影响正常运行逻辑的问题（见第 5 节），剩余冷构建差距与既有性能基线登记为豁免/遗留项，不继续追加方案外优化。
- 既有 `ParticleTrail` 性能基线失败未纳入本轮新增失败，本轮未复测性能标签。

## 4. 方案完成度补审（2026-12-19，历史过程记录；已由第 5 节收口）

- 审查目标：对照设计与计划，核对 T0–T25 哪些没有做或没有收口；性能数值是否达到预期不再作为本轮阻塞依据。
- 结论（历史补审）：**修改**（T0–T24 的代码/CMake/生成器落地项未发现缺失，但 T4/T0/T20 的必要验证证据、Wave 3 的 VS 回归、T25 的 12 项决策核对与文档收口尚未完成）。下列发现均已作为非阻塞遗留登记并随最终收口关闭。
- 审查轮次：跟进审查（方案完成度核对）。
- 输入：`docs/designs/2026-12-18-surgical-build-and-modularity-optimization-design.md`、`docs/plans/2026-12-18-surgical-build-and-modularity-optimization-plan.md`、`docs/workflows/review.md`、`docs/reviews/2026-12-19-build-optimization-wave1-review.md`、本报告。
- 变更文件边界：`git status --short` 共 763 条变更/未跟踪项；本轮为只读核对，未修改实现代码。

### 4.1 未完成或缺少证据的项（按严重度）

- **High — T4 ccache 决策验证未记录。** 设计基线 Uncacheable 为 86.89%（3,809 / 15,892），计划要求实测两轮基准、记录命中率与 `ccache -s` Uncacheable 变化后再决定默认策略，但仓库文档未找到实测数据；`CMakeLists.txt:29-30` 直接说明 MSVC PCH 无法缓存并将 `NMD_ENABLE_COMPILER_CACHE` 默认关闭，`CMakeLists.txt:122-142` 保留选项。建议补一次清空 ccache 后冷/热基准与 Uncacheable 对比记录并归档，再确认默认 OFF 的结论。
- **High — T20/T25 存档 JSON 字节等价缺少直接证据。** 计划 `docs/plans/2026-12-18-surgical-build-and-modularity-optimization-plan.md:292` 要求“迁移所有 14 类类型并被 SaveManager/Loader 解析的旧档反序列化后重写时与改前字节等价”。现有 `tests/unit/ItemPersistenceCodecTests.cpp`、`ItemSaveRoundTripTests.cpp`、`SaveManagerCapabilityTests.cpp`、`ItemPersistenceStatusSkillIdsTests.cpp`、`tests/integration/SkillV2Stage5UnlockTests.cpp` 只覆盖往返、旧字段兼容与 `unlocked_aux_skills` 缺失夹具，未找到改前/改后序列化输出字节级对比。建议为关键旧档建立改前黄金字节夹具，或补充与改前版本的等价性测试记录。
- **High — T20–T25 后没有 VS Generator 全量回归证据。** 设计 `docs/designs/2026-12-18-surgical-build-and-modularity-optimization-design.md:380` 要求每个 Wave 收尾同时跑 Ninja 与 VS Generator 全量构建/测试。当前最终验证均为 `build-ninja/`；`build/` 的 VS PCH 时间停留在 12:53，晚于它的 Wave 3/T25 改动没有 VS 构建/测试记录。建议补跑 `build.bat vs all` 及关键 ctest 标签并记录结果。
- **Medium — T25 方案完成度核对表未形成，文档未收口。** 计划 `docs/plans/2026-12-18-surgical-build-and-modularity-optimization-plan.md:309-310` 要求核对 12 项决策与验收标准全部满足并记录风险/遗留；当前 T25 仍为 `[~]`、报告结论仍为“修改”，没有逐项 12 项决策核对表。设计决策表 `docs/designs/2026-12-18-surgical-build-and-modularity-optimization-design.md:413-426` 多项状态仍停留在实施前/未来时态。计划 `docs/plans/2026-12-18-surgical-build-and-modularity-optimization-plan.md:403-404` 仍保留“暂停于 Wave 1，Wave 2/3 不执行”的过期结论，与 T20–T24 已落地矛盾。建议补 12 项决策/验收项逐项核对表，按用户新口径关闭或明确豁免性能目标，并清理过期状态表述。
- **Medium — T0 基线未归档到要求的文档/构建证据目录。** 计划 `docs/plans/2026-12-18-surgical-build-and-modularity-optimization-plan.md:196` 要求将改前测试用例与 ctest 标签清单归档，不放在仓库根目录；目前仅发现临时目录 `%TEMP%\nmd_t0_testcases_before.txt`（141,404 B）与 `%TEMP%\nmd_t0_ctest_before.txt`（781 B），未进入 `docs/` 构建证据。建议将两份清单归档到 `docs/reports/` 或计划指定的证据目录并在计划中引用。
- **Medium — T24“最小 POD 渲染句柄头”口径有落差。** 计划 `docs/plans/2026-12-18-surgical-build-and-modularity-optimization-plan.md:305` 要求 `LabelCacheComponent.hpp`/Game 层改用最小 POD 渲染句柄头；实际 `src/game/foundation/components/LabelCacheComponent.hpp:3` 仍包含 `core/render/RenderTypes.hpp`（引入 `<raylib.h>` 及枚举/颜色/UI 模板等）。虽然已脱离 `GPUData.hpp` 且测试/边界通过，仍建议确认 `RenderTypes.hpp` 是否被接受为“最小 GPU 头”，或在设计中明确口径；若要求严格仅 POD 句柄，应进一步拆出真正最小头。
- **Medium — T13/T16 的 foundation→engine 反向 include 结论与例外不一致。** 计划 `docs/plans/2026-12-18-surgical-build-and-modularity-optimization-plan.md:256` 写“foundation 对 systems/engine 反向 include 为 0”，但 `src/game/foundation/data/BuffRegistry.cpp:2` 仍 include `engine/resource/BuffAssetRegistry.hpp`，并在 T13/T16 完成记录中作为既有例外声明。该例外未在设计约束/决策中正式登记；边界脚本只禁止 foundation→systems/application（`scripts/check_module_boundaries.py:1025-1040`），不会自动拦截 engine 依赖。建议把例外写入设计并明确后续收敛条件，或修正验收表述。
- **Medium — T21“<45 TU”验收口径仅覆盖局部头。** 计划 `docs/plans/2026-12-18-surgical-build-and-modularity-optimization-plan.md:297` 记录局部专精/天赋树头已达标（`BladeWardComponent.hpp` 17 TU、`SkillTreeDefs.hpp` 22 TU），但同组 `SkillProfileDefs.hpp` 235、`BladeMasteryComponents.hpp` 107、`SummonAndFieldComponents.hpp` 119 仍高于 45；设计验收表用 `BladeWardComponent.hpp` 代表原 `SkillDefs` 指标。建议明确验收对象是“指定局部专精结构”还是整组 SkillDefs 拆分，避免指标口径漂移。
- **Low — T8 检查项计数与评审流程收口。** 计划 `docs/plans/2026-12-18-surgical-build-and-modularity-optimization-plan.md:230` 的“其余 11 项检查”与前文 2 个生成步骤 + 9 项只读检查合计 11 项的口径不一致（`docs/reviews/2026-12-19-build-optimization-wave1-review.md:48` 已指出但未修）；Wave 1 报告首轮结论仍写“暂停于 Wave 1”，后续记录未按 `docs/workflows/review.md:72-94` 追加明确的最终通过结论；`build.bat gate`/`combat-gate` 的现有输出目录仍是旧日期，未见本轮实跑记录（模式实现存在）。
- **Low — 性能口径遗留（按用户要求不计为阻塞）。** 全量冷构建 236.12 s / 36.49% 未达 45%、`ParticleTrail` 既有性能失败未复测仍记录在案；后续只需在计划/报告中注明已由用户豁免，不再继续追加方案外性能优化。

### 4.2 已确认完成的实现面

- T1–T24 对应的 CMake/PCH/调试信息、模块边界与 Hook、Header 下沉、JSON 序列化剥离、`SkillDefs`/`Stats`/`Common`/`GPUData` 拆分、重 TU 拆分等代码项均已落地；旧聚合头（`SkillDefs.hpp`、`Stats.hpp`、`Common.hpp`、`SkillProfileDefs.hpp`、`BladeMasteryComponents.hpp`、`SummonAndFieldComponents.hpp`）已删除且无实 include 残留。
- 最终 Ninja 冷构建、`ctest -L unit` 32/32、`integration` 24/24、`ci` 8/8、`run_prechecks.py` exit=0、`check_module_boundaries.py` Schema 3.0（37 targets、undeclared=0、architecture=0）、`check_core_candidate_contract.py` PASS、`ModuleBoundaryCheckerTest.py` 31 tests OK 均已验证；`PrecheckRunnerTest.py` 7 个缓存/失效场景测试通过，缓存 precheck 614 ms。

### 4.3 建议下一步

1. 按上列 High/Medium 项补验证证据与文档收口，不需新增性能优化代码。
2. 补跑 VS Generator 全量回归与 T4 ccache 基准记录，归档 T0 临时基线清单。
3. 形成 T25 12 项决策/验收标准逐项核对表，统一 BuffRegistry 例外、LabelCache 最小头、T21 <45 口径，并清理计划过期段落与评审结论；完成后可据此将 `修改` 收口为 `提交`（性能项按用户决定记录为接受风险/豁免）。

## 5. 最终收口（2026-12-19）

- **用户决策**：用户明确性能提升效果不再作为阻塞、不再纠结是否达到预期目标，并要求对照方案审查未做/未做完项（m08830）；随后要求不再处理影响构建时间的项目，只处理可能影响正常运行逻辑的问题（m08965）；最后要求更新相关文档并分类提交工作区修改（m10063）。
- **文档收口**：计划 T25 已更新为 `[x]` 并回填最终验收/关闭记录，修正 T8 检查项计数、清理“暂停于 Wave 1，Wave 2/3 不执行”的过期结论；设计状态、Wave 3 结论与 12 项决策表已同步更新（#1/#12 标记完成）；Wave 1 报告追加最终状态说明。12 项架构决策均已落地，#1/#12 已关闭。
- **运行期逻辑只读审计**：按用户“只处理可能影响正常运行逻辑的问题”的范围，对照 HEAD 与工作区逐文件核对模块拆环、Hook 显式注册/分发、属性管线与 ModifierWatch 数据、ProgressionSaveCodec、Scene/Portal 请求链与 ActiveDimensionalState、SkillSystem 多 TU 拆分与行为/运行时 Hook 静态注册、组件头与序列化适配器搬迁。结论：**未发现需要修复的运行期逻辑缺陷，审计期间未修改任何源码**；既有 unit 32/32、integration 24/24、ci 8/8 测试证据继续有效。
- **非阻塞遗留（已登记、按用户范围不再处理）**：T4 ccache 两轮基准/命中率未记录（默认 OFF 保留）；T20 未建立改前存档黄金字节夹具（Build/Parse 实现与旧版等价且存档 roundtrip 专项 26/26 通过）；Wave 3/T25 后未补跑 VS Generator（T17/T19 已通过 Ninja+VS）；T0 临时用例清单未归档；T24 `LabelCacheComponent.hpp` 经 `RenderTypes.hpp` 间接引入 raylib/UI 模板（口径说明）；T13/T16 `BuffRegistry.cpp` 对 `engine/resource/BuffAssetRegistry.hpp` 的既有依赖已登记为例外；T21 `<45 TU` 指标针对局部专精头（BladeWardComponent 17 TU/9 tests、SkillTreeDefs 22 TU；SkillProfileDefs 235、BladeMasteryComponents 107、SummonAndFieldComponents 119 高于 45）；`ParticleTrail` 既有性能基线失败未复测。
- **最终状态**：T25 标记 `[x]`，最终结论 **提交**；冷构建 236.12s / 36.49% 与既有性能基线作为用户确认豁免项记录。工作区修改按类别提交（构建与测试基础设施、Engine 解耦与渲染头拆分、Game/测试模块化与行为重构、标签数据修复、文档）。
