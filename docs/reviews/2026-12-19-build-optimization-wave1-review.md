# 编译与模块优化 Wave 1 验收审查报告

## 审查目标

- 依据提交 `0be3f2375b7d3f9d4f8c63b29b3d5834ea8de061` 的设计与计划，实施并验证编译优化方案 **Wave 1（T0–T9：S1 + S2 + S3）**。
- 审查对象：当前工作区 Wave 1 实现、构建/测试配置、自动化脚本与验收证据；Wave 2（T10–T19）与 Wave 3（T20–T25）不在本轮实施范围。

## 结论

**修改**

Wave 1 的 T0–T8 已落地，功能与测试主体可用；但 T9 验收指标未全部达成，按设计第 5.3/5.2 节门禁暂停于 Wave 1，不得进入 Wave 2，也不能声称“全部验收通过”。

## 审查轮次

首次审查（2026-12-19）

## 输入

- 设计：`docs/designs/2026-12-18-surgical-build-and-modularity-optimization-design.md`
- 实施计划：`docs/plans/2026-12-18-surgical-build-and-modularity-optimization-plan.md`
- 审查标准：`docs/workflows/review.md`、`conductor/code_standard.md`、`conductor/tech-stack.md`
- 验证证据日志（临时目录，未写入仓库根目录）：`%TEMP%\nmd_final_*.log`、`%TEMP%\nmd_t0_*.log`、`%TEMP%\nmd_int_iter*.log`、`%TEMP%\nmd_vs_rebuild_after_tags.log`

## 变更文件边界

`git status --short` 摘要（写报告前）：共 146 行变更，其中 140 个已跟踪文件、6 个未跟踪文件；本轮仅新增本报告文件。变更分组：

- 构建配置：`CMakeLists.txt`、`src/core/CMakeLists.txt`、`src/engine/CMakeLists.txt`、`src/engine/render/CMakeLists.txt`、`src/game/CMakeLists.txt`、`tests/CMakeLists.txt`、`tests/TestCommon.hpp` 及测试拆分注册。
- 构建入口与脚本：`build.bat`、`scripts/run_prechecks.py`（新增）、`scripts/gen_tags.py`、`scripts/check_legacy_reintroduction.py`、`scripts/gen_skill_mechanics_schema.py`、测试路径适配脚本及 `tests/python/PrecheckRunnerTest.py`（新增）。
- PCH 与测试支持：`src/pch.hpp`、`src/game/pch.hpp`、`tests/test_pch.hpp`（新增）、`src/game/NoMoreDayGamePch.cpp`（新增）、`tests/NoMoreDayTestPch.cpp`（新增）、`tests/TestCommon.cpp`（新增）。
- 显式 include 清理：受 PCH 瘦身和 TestCommon 解耦影响的头文件/源文件/测试文件；不改变运行时玩法逻辑、组件布局、存档格式或 GPU ABI。
- clean build 正确性修复：`assets/data/tags.json`、`scripts/gen_tags.py`、`src/game/foundation/data/TagRegistry.hpp`（恢复 Return/Dexterity 位号 25/26 与 `None` 解析，防止生成物覆盖手工标签）。
- 文档：Wave 1 设计/计划状态与验收表回填，以及本审查报告。

## 范围对齐

- 已实现 T1–T8 对应设计决策：移除全局 `/Z7`/`/FS` 泄露并分级调试信息（主程序默认 FASTLINK/INCREMENTAL、测试默认无调试信息）、PCH 瘦身与三组 `REUSE_FROM`、TestCommon 解耦与 4 测试 exe + CTest 标签矩阵、`build.bat` 默认 Ninja + `build-ninja/` + `NoMoreDay`、11 项 Precheck（2 个串行生成步骤 + 9 个只读检查）及缓存/强校验、`compile_commands.json` 生成与更新、慢脚本语义等价优化、ccache 配置入口与默认 OFF 判定。
- 验证结果：
  - 默认无修改 `build.bat`：热态 6 次 1.013–1.027s（中位 1.024s），满足 `<1.2s`；另记录 1 次冷启动 1.79s 波动。
  - 强校验 Precheck：`python scripts/run_prechecks.py --build-dir build-ninja --force` 1.006s，满足 `<2.0s`。
  - 单 `.cpp` 增量编链：`TilemapCollisionSystem.cpp` 4.04s 满足 2–5s；`SkillSystem.cpp` 13.43s（该 TU 单次编译约 9.7s，ccache 默认 OFF）超出 5s，重型 TU 未达标。
  - 全量冷构建：272.07s `build.bat ninja clean-all all` vs T0 基线 371.76s，降幅 **26.81%**，未达到 **≥45%**。
  - PCH：`build/` 与 `build-ninja/` 共 3 份，总计 624,492,544 B；按基线 PowerShell `/1GB` 口径 0.582 GiB `<0.6`，严格十进制为 0.624 GB，存在口径风险，设计文档已并列标注。
  - 拆分完整性：4 个测试 exe `--list-test-cases` 并集 2061 个，与拆分前旧单体 2061 个完全一致（missing=0 / extra=0）；`ctest -N -L`：unit 32、integration 24、performance 4、ci 8。
  - 回归测试：`run_prechecks.py` 自测 7/7 PASS；边界/契约/Python 编译检查通过；VS 重建后 `ctest -L ci` 8/8、`unit` 32/32、`integration` 24/24 全绿；Ninja 终验同一套 `ci` 8/8、`unit` 32/32、`integration` 24/24 全绿；`build.bat` 参数矩阵与 `fullpdb`/`testdebug`/`vs` 路径已实跑验证；`git diff --check` 无空白错误（仅 CRLF 提示）。
  - 未全绿项：`ctest -L performance` 4 项中 `ParticleTrail` 失败（实测约 0.21–0.34ms vs 阈值 <0.2ms，旧单体二进制同样失败，属于既有性能测试问题）；Ninja `NoMoreDayTests_Integration.exe` 独立连续 10 次 9 次通过、1 次 B2-18 依赖边沿计次失败（该失败在旧代码/测试中亦存在，非本次逻辑改动引入，未在本次范围内修复）。
- 偏差：T8 计划文字将“其 11 项检查”与“2 个生成步骤”分开描述，容易误解为 13 项；实际旧 `build.bat` 清单合计 11 项（9 个只读 + 2 个生成），实现与旧清单逐项一致，建议后续修订计划文字避免歧义。

## 质量与风险评估

- 代码/配置层面：PCH 共享组在 Ninja 与 VS 两种生成器均通过全量构建；`build.bat` 保持旧参数语义并修复 `combat_release_gate.py --build-dir` 透传；Precheck 生成步骤串行前置且失败立即返回，缓存仅保存通过项并采用原子写入，避免部分成功被误缓存；未改变玩法逻辑与数据布局（参照 `code_standard.md` 相关 DOD/ECS 约束）。
- 生成物风险：`TagRegistry.hpp` 由 `assets/data/tags.json` 与 `scripts/gen_tags.py` 生成。VS clean 后曾暴露 HEAD 手工标签与数据源漂移，已修复源数据并验证 Return/Dexterity/None；后续修改标签必须改数据源与生成脚本，不得只手改生成头。
- 性能风险：冷构建并行度受 14 逻辑核限制，272.07s 相比基线仅降 26.81%；重型 TU 编译时间仍主导单文件增量耗时。本次不应把未达标项写成达标，后续需要单独做构建瓶颈分析或修订目标并经评审确认。
- 测试稳定性风险：performance 既有失败和 integration 1/10 偶发失败说明门禁“100% 全绿”目前无法成立；在修复或重新定义门禁前，不能按计划进入 Wave 2/3。

## 发现项

- **Blocker — 冷构建降幅未达标**：`build-ninja/` 清空后 `build.bat ninja all` 实测 272.07s，对比 T0 371.76s 降幅 26.81%，低于设计验收标准 ≥45%（`docs/designs/2026-12-18-surgical-build-and-modularity-optimization-design.md:366`；`docs/plans/2026-12-18-surgical-build-and-modularity-optimization-plan.md:367`）。按 5.3 暂停 Wave 1。修复建议：基于本次冷构建 `.ninja_log`/`/d2cgsummary` 拆解剩余耗时主项（PCH 预编译、重复预处理、链接、测试目标编译），评估并行度、PCH 组成或测试目标按需构建策略，修改方案后重新评审并复测。
- **High — 重型 TU 单文件增量超 5s**：修改 `SkillSystem.cpp` 1 行后默认 `build.bat` 为 13.43s（其中该 TU 编译约 9.7s），超过 2–5s 标准（设计:365；计划:366）。修复建议：为该类型重型 TU 单独建立基线并评估拆分或前置依赖/编译选项优化；验收报告分开列出典型文件与重型 TU，避免用单次小文件结果掩盖。
- **High — 既有测试门禁并非 100% 全绿**：performance 的 `ParticleTrail` 失败及 integration 偶发 1/10 失败不满足设计:374“既有门禁与测试回归 100% 全绿”（计划:368）。修复建议：单独登记既有性能测试基线与随机/顺序敏感用例问题并修复，或经用户确认修订验收门禁；在此之前保持 T9 `[~]`。
- **Medium — PCH 体积口径存在歧义**：3 份 PCH 共 624,492,544 B，按 PowerShell `/1GB` 为 0.582 GiB，按严格十进制为 0.624 GB（设计:370；计划:367）。修复建议：在后续验收中统一采用字节/SI 口径并在设计中明确阈值换算；若按严格 SI 解释，则需继续裁剪 PCH 或调整目标后复审。

## 最佳实践建议

1. 在进入下一波前先复跑冷构建并保存 `.ninja_log`、`/d2cgsummary`、`/Bt+` 采样，建立剩余耗时归因表；避免在没有新证据时重复调参。
2. 为 `build.bat` 热态空跑增加多次取中位数/最小值的报告规则，避免单次磁盘/杀毒扫描抖动影响判断；保留原始日志。
3. 将 `TagRegistry.hpp` 的生成校验纳入 Precheck（生成后与工作区一致校验或 CI 检查），防止再次出现 clean build 覆盖手工标签。
4. 将 integration 偶发失败（2003 边沿计次）与 ParticleTrail 性能失败分开建单跟踪，并记录旧单体二进制同样失败的基线证据。

## 剩余风险

- 冷构建目标、重型 TU 单文件目标及全绿门禁尚未满足，当前只能在 Wave 1 内继续整改；Wave 2/3 的 35 条跨模块 include、Engine 反向依赖和超级头文件拆分均未实施，相关指标仍为基线值。
- PCH 体积严格 SI 口径超过 0.6 GB 的目标边界，存在验收解释风险。
- integration 偶发失败与 performance 既有失败可能在未来回归中继续出现；当前已有日志记录但尚未修复。

## 下一步动作

1. 保持 Wave 2/3 不启动；先针对 Blocker/High 项完成冷构建瓶颈分析、重型 TU 编译评估与既有测试失败归因，并据此修订计划/设计或实现整改。
2. 整改完成后重新执行 T9 全套对比（Ninja/VS 构建、4 exe 测试、ctest 标签、门禁脚本、`git diff --check`），更新本报告后续轮次，再决定是否进入 Wave 2。

## 后续整改记录（2026-12-19 第二轮）

- **integration 偶发失败根因已定位并修复**：`SkillFrameworkV2EndToEndTests.cpp` 的 `MakeEnemy` 夹具未覆盖 `stats.crit_chance`，沿用 `Stats.hpp` 默认 5% 暴击率；单次 1 点伤害暴击时扣血超过 1，使满血目标受伤后低于 `kFullHealthEnterPct=0.999`，随后 `health.current = health.max` 不再触发 `OnFullHealth` 边沿，导致 B2-18 的 2003 执行计次偶发为 0/1。已在夹具中显式设置 `stats.crit_chance = 0.0f` 并重编 `NoMoreDayTests_Integration`；指定用例连续独立进程循环 100 次 0 失败（`%TEMP%\nmd_b218_iter*.log`）。该修复不改变运行时玩法逻辑，仅消除测试夹具随机性。
- **integration 第二轮全量复核暴露第二条随机源并修复**：修复暴击后完整 `NoMoreDayTests_Integration.exe` 10 次循环仍出现 1 次失败，位置为 `SkillFrameworkV2EndToEndTests.cpp:398`（OnBlock 路由，`total_damage` 为 0，2002 计次 0）。根因为 `CombatStats::accuracy` 默认 0.97，离体攻击有 3% 概率未命中，既导致伤害为 0 也跳过 `OnBlock` 发射。已在同一测试夹具 `MakePlayer`/`MakeEnemy` 中显式设置 `stats.accuracy = 1.0f`（中文注释说明），仅固定测试输入、不改运行时规则。
- **修复后验证**：重新编译 `NoMoreDayTests_Integration` 成功；`--test-case=*All 30 event types route from real emitters*` 连续 100 次 0 失败（46.756s）；`ctest --test-dir build-ninja -C RelWithDebInfo -L integration --output-on-failure` **24/24 通过**（17.27s）。两次指定用例循环合计 200 次稳定，原 B2-18 与事件路由随机失败均已消除。
- **ParticleTrail 仍为既有失败**：旧单体测试二进制同样超出 `<0.2ms` 阈值（实测 0.21–0.36ms），不在本次构建优化中擅自放宽阈值。
- **冷构建 / 重型 TU 缺口结论不变**：`.ninja_log` 归因显示剩余主要耗时来自项目头重复解析（测试 TU 合计约 2114s，主程序约 1325s），Wave 1 范围内的 ccache（MSVC PCH 不可缓存）、`/Od`/`/Ob0` 等选项收益不足以达到 45%；`SkillSystem.cpp` 重型 TU 需依赖 Wave 3 的超级头拆分。
- **用户确认门禁修订（2026-12-19）**：用户选择“修订门禁并继续 Wave 2/3”。设计/计划已将 Wave 1 阶段门禁修订为冷构建降幅 ≥25%、典型单 TU 2~5s、integration 稳定；`ParticleTrail` 既有基线失败单列跟踪；45% 冷构建降幅与重型 TU 2~5s 目标保留至 Wave 3 T25 最终验收。Wave 1 阶段验收通过，现进入 Wave 2（T10–T19）实施。

## 最终状态（2026-12-19 收口）

- 本报告为 Wave 1 首次审查历史记录，其首轮“修改/暂停于 Wave 1、不得进入 Wave 2/3”结论已被后续用户确认的门禁修订与 Wave 2/3 实施结果取代。
- Wave 2（T10–T19）与 Wave 3（T20–T25）均已完成；T25 已按用户确认关闭并标记 `[x]`，最终结论 **提交**（见 `docs/reviews/2026-12-19-build-optimization-wave3-review.md` 第 5 节）。
- 用户后续明确：不再以性能数值是否达到预期目标作为阻塞；后续只处理可能影响正常运行逻辑的问题。运行期逻辑只读审计未发现需修复缺陷、未修改源码。冷构建 236.12s / 36.49% 未达 ≥45% 目标及 `ParticleTrail` 既有性能失败均记录为用户确认豁免的非阻塞项；其余验证证据遗留已登记，详见计划 T25 与 Wave 3 报告。
