# 手术级编译速度与模块独立性重构设计方案（MSVC 专用）

- 日期：2026-12-18（定稿修订：2026-12-19；Wave 1 实施/验收记录：2026-12-19）
- 状态：设计已定稿并完成验收关闭（12 项架构决策已锁定并落地；Wave 1 T0–T9、Wave 2 T10–T19、Wave 3 T20–T25 已完成；T25 最终结论“提交”——功能/测试/门禁与运行期逻辑只读审计通过，冷构建 236.12s（降幅 36.49%）未达 ≥45% 的数值目标经用户确认豁免、不作为阻塞项；非阻塞验证证据遗留见设计验收说明与 Wave 3 审查报告）
- 依据标准：`docs/workflows/design.md`
- 适用工具链：Windows x64 + **MSVC（Visual Studio 18 2026 / `cl.exe` 14.51 + `lib.exe` + `link.exe`）** + CMake 4.2 + Ninja / MSBuild
- 配套实施计划：[2026-12-18-surgical-build-and-modularity-optimization-plan.md](../plans/2026-12-18-surgical-build-and-modularity-optimization-plan.md)
- 关联上游设计：
  - [fine-grained-module-split-design.md](./fine-grained-module-split-design.md)（M1–M4 子库拆分与严禁 Unity Build 约定）
  - [2026-09-16-build-incremental-optimization-design.md](./2026-09-16-build-incremental-optimization-design.md)（前期 PCH 去业务化与并发度优化）

---

## 1. 问题定义、量化基线与非目标

### 1.1 现状量化基线（2026-12-18 实测）

当前项目虽已通过 MS-7 / M4 完成 4 层 + 26 个子静态库（5 个 Engine + 21 个 Game）的物理拆分，但**开发体验依然表现为“改少量代码编译极慢”且“模块仅在 CMake 纸面独立、源码层高度纠缠”**。全仓实测数据如下：

| 维度 | 实测基线数据 | 核心病灶 |
|---|---|---|
| 代码体量倒挂 | `src/` 277 `.cpp` vs `tests/` **354 `.cpp`**（占全仓 56%） | 全部 354 个测试塞进单体 `NoMoreDayTests.exe`，且 `build.bat` 默认构建 `ALL_BUILD` |
| 测试编译空转 | `NoMoreDayTests` **无 PCH** + 开启 `/Z7` + 链接 `/DEBUG:NONE` | 354 个测试冷解析全量模板头并生成 GB 级 `/Z7` 调试符号，链接期一刀全丢弃；历史遗留 `bin/NoMoreDayTests.pdb` 曾达 **6.03 GB** |
| 测试公共头爆炸 | `tests/TestCommon.hpp` 被 **169 个**测试 `.cpp` 直接包含，另被 `tests/SkillKeyNodeMatrixTestHelpers.hpp` 包含（后者又被 10 个测试文件引用，合计 **170 个文件**） | Inline 引入 10 个核心业务头（含零引用死包含 `SaveManager.hpp`），改任意核心业务头即引爆 170+ 无 PCH 测试冷重编 |
| 主程序链接瓶颈 | `bin/NoMoreDay.pdb` = **1,050.5 MB**；`.obj` = **14.8 GB**；`.lib` = **4.9 GB** | 全局硬编码 `/Z7` 把重复模板调试信息嵌入每个 `.obj`/`.lib`，`RelWithDebInfo` 未开 `/DEBUG:FASTLINK` |
| PCH 极度肥大重复 | 28 个目标各自编译 1 份 **381.3 MB** `cmake_pch.pch` | `build/` 累计 82 份 `.pch` 达 **31.3 GB**（仅 `RelWithDebInfo` 占 21.0 GB）；`xsimd`（全仓 3 头引用）与 `taskflow`（13 头引用）拖肥全部 PCH |
| 编译器缓存失效 | `ccache -s`：**86.89%（13,809/15,892）Uncacheable** | 85.28% 死于 MSVC PCH 不兼容，13.74% 死于 `/FS` 等不支持参数；且 VS Generator 根本未调用 ccache |
| 固定空转税 | 零修改 `build.bat` 耗时 **10.71 秒** | **11 项**串行 precheck 占 **4.73s**（`check_legacy_reintroduction.py` 2.08s + `gen_skill_mechanics_schema.py` 1.41s）+ MSBuild 空扫 **5.98s** |
| 高频头爆炸半径 | `Common.hpp` **434** / `Stats.hpp` **392** / `SkillDefs.hpp` **359** / `ItemComponent.hpp` **282** / `GPUData.hpp` **205**（总 631 `.cpp`） | 超级头文件打包不相关职责；14 个基础组件头内联 `<nlohmann/json.hpp>` 与上百个序列化宏 |
| 模块独立性穿孔 | **35 条**未在 CMake 声明的跨模块 `#include`；Game 20 个子库构成单一强连通环（SCC）；Engine 存在 3 条反向 include | 全部目标共享 `${CMAKE_SOURCE_DIR}/src` 导致源码偷渡依赖，击穿 M4 `Contracts` 隔离层；12 个 Game 子库粗粒度 `PUBLIC` 链接巨型 `NoMoreDayEngine` |

> 基线缺口已于 2026-12-19 由 T0 补齐：单 `.cpp` 修改增量编链基线为 Ninja **12.65s**（`SkillSystem.cpp`）/ 旧默认 VS `build.bat` **362.51s**（ALL_BUILD）；干净目录全量冷构建 **371.76s**（726 targets）；无修改默认 `build.bat` 复测 **8.36s**（首次采样 10.71s）。完整实测数据与验收结论见第 4 节及 [Wave 1 验收审查报告](../reviews/2026-12-19-build-optimization-wave1-review.md)。

### 1.2 手术目标

1. **编译/链接体验质变（纯 MSVC 工具链）**：
   - 无修改空跑构建耗时：**10.71s → < 1.2s**（Ninja + MSVC 极速路径）；
   - 修改单个业务 `.cpp`（如 `GameplayState.cpp` / `SkillSystem.cpp`）编译+增量链接主程序：典型 TU **→ 2~5 秒**；重型 TU 目标在后续头文件拆分后按最终目标复核；
   - 修改局部业务头文件（如 `Combat.hpp`、`ItemFactory.hpp`、`SaveManager.hpp`、单个技能状态头）：不再波及无关模块与 170+ 测试文件，增量编译收敛至 **5~15 秒**；
   - 全量冷构建（RelWithDebInfo）时间压缩 **≥ 45%**，单配置构建目录磁盘占用削减 **≥ 65%**（PCH 占用从 ~10.7 GB 压缩至 **< 0.6 GB（3 份）**）。
2. **真正的模块独立性（从“纸面拆分”升级为“源码级可验证 DAG”）**：
   - Engine 5 个子库实现严格的 **0 反向 include** 单向 DAG：`RenderCore ← Resource ← Passes ← Systems` 与 `RenderCore ← Vfx`；
   - Game 层 **35 条未声明跨模块 include 清零**，彻底斩断 `Skill ↔ Combat`、`Skill ↔ SkillBehaviors`、`Foundation → Systems`、`Systems → Application`、`Skill ↔ Item` 等结构性环路；
   - 建立自动化棘轮门禁（`check_module_boundaries.py` Schema 3.0），CI/构建期自动拦截任何新增的“未在 CMake 声明的跨模块 include”。
3. **测试工程解耦与可调试性恢复**：
   - 将单体 354 `.cpp` 的 `NoMoreDayTests.exe` 按目录拆分为 4 个独立测试可执行目标，保留 100% 既有 CTest 标签/过滤语义兼容，同时彻底消除 `LNK1140` PDB 上限问题。

### 1.3 明确非目标（Strict Non-Goals）

- **绝不引入 Unity Build / Jumbo Build**（延续既有架构红线，避免符号污染与单文件调试退化）。
- **绝不更换编译器前端/链接器**（不要求安装 Clang/LLVM/LLD，100% 面向 MSVC `cl.exe` + `lib.exe` + `link.exe`）。
- **不改变游戏运行时语义、组件内存布局、SIMD 对齐、存档二进制/JSON 兼容格式或 GPU ABI 契约**。
- **不破坏既有分层契约**：保留 `NoMoreDayTypes`（MS-1 DEFER 守卫）、`NoMoreDayCore`、`NoMoreDayEngine`、`NoMoreDayGame`、`NoMoreDayApp`、`NoMoreDay` 顶层目标名称及 `src/pch.hpp` 的 `EngineOwnedPch` 守卫。

---

## 2. 总体手术架构（六大刀口）

本方案按“**先止血降噪（构建/链接/测试）→ 再拆环立界（模块独立性）→ 最后碎石瘦身（高频超级头文件）**”的顺序组织为 6 个正交手术模块（S1–S6），每个模块均可独立编译验证与量化验收：

```mermaid
flowchart LR
    S1["S1: MSVC 编译/链接/PCH 重塑"] --> S2["S2: 测试体系拆分与 TestCommon 解耦"]
    S2 --> S3["S3: Ninja 主路径与并行 Precheck"]
    S3 --> S4["S4: Engine & Game 跨模块拆环与 DAG 治理"]
    S4 --> S5["S5: CMake 依赖可见性收紧 + 边界门禁 3.0"]
    S5 --> S6["S6: 高频超级头文件与 JSON 序列化剥离"]
```

---

## 3. 详细手术设计

### S1：MSVC 编译、链接与 PCH 深度重塑

#### 1.1 调试信息与链接器策略分级（MSVC 核心提速点）

当前全局无差别 `/Z7` + `/FS` + `/DEBUG:FULL` 是磁盘与链接时间爆炸的根源。改造为按目标与配置分级策略：

| 目标类别 | 配置 | 编译调试标志 | 链接标志 | 理由与效果 |
|---|---|---|---|---|
| `NoMoreDay` 及全部 `src/` 静态库 | `RelWithDebInfo`（默认开发） | `/Z7`（**移除 `/Z7` 下的无效 `/FS`**） | **`/DEBUG:FASTLINK /INCREMENTAL`**（严禁传入 `/OPT:REF`、`/OPT:ICF`、`/GL`） | 增量链接只更新 PDB 索引不再重写 1.05GB 完整 PDB；主程序单文件改动链接耗时压至 1~3s |
| `NoMoreDay` 及全部 `src/` 静态库 | `RelWithDebInfo` + `-DNMD_FULL_PDB=ON`（Tracy / WinDbg / 崩溃归档） | `/Z7` | `/DEBUG:FULL /INCREMENTAL:NO /OPT:REF` | 按需产出独立可迁移完整 PDB，兼顾 Tracy/WinDbg 分析 |
| `NoMoreDay` 及全部 `src/` 静态库 | `Release` | 无调试信息（或按发布需求独立 PDB） | `/LTCG /OPT:REF /OPT:ICF`（仅 `ENABLE_LTO=ON`） | 保持现有发布优化不变 |
| 拆分后的测试可执行文件 | `RelWithDebInfo`（默认） | **无 `/Z7`（关闭测试 `.cpp` 调试符号生成）** | **`/DEBUG:NONE /INCREMENTAL:NO`** | 消除 354 个测试 `.cpp` 既生成 `/Z7` 又被链接器丢弃的双重空转；测试编译速度 +35%~50%，`.obj` 体积 -70%。`/DEBUG:NONE` 下增量链接无效且可能触发 LNK4075，因此必须显式 `/INCREMENTAL:NO` |
| 拆分后的测试可执行文件 | `RelWithDebInfo` + `-DNMD_TEST_DEBUG_INFO=ON` | `/Z7` | **`/DEBUG:FASTLINK /INCREMENTAL`** | 测试拆分为 4 个小 exe 后不再触及 LNK1140 4GB 上限，开发者按需可完整断点调试单个测试 exe |

> **关键核查项（已核查实锤）**：
> 1. **解除全局 `/Z7` 与 `/FS` 泄露**：`CMakeLists.txt:99-100` 全局设置了 `CMAKE_MSVC_DEBUG_INFORMATION_FORMAT "Embedded"` 及 `add_compile_options(... /FS /Z7)`，且 `CMakeLists.txt:140-141` 在 `CMAKE_CXX_FLAGS_RELWITHDEBINFO` / `CMAKE_C_FLAGS_RELWITHDEBINFO` 中硬编码了 `/Z7`。实施 S1 时**必须先移除上述全局 `/Z7` 与 `/FS`**（仅在 `ENABLE_ASAN=ON` 分支保留 `/Zi /FS`），改为在公共编译属性/目标级通过生成器表达式精确分发，否则 `tests/` 无法真正关闭 `/Z7`；
> 2. **防 `/GL` 跨配置污染**：核查 `CMakeLists.txt` 与子目标 CMakeLists，确保 `RelWithDebInfo` 下绝不泄露 `/GL`（`<WholeProgramOptimization>true</WholeProgramOptimization>`）到 `NoMoreDay` 或测试目标（此前扫描 `NoMoreDay.vcxproj:46` 存在 Release 段 `<WholeProgramOptimization>true</WholeProgramOptimization>`，需确保绝不跨配置污染 `RelWithDebInfo`）；
> 3. **决策锁定（决策 3）**：主程序 `RelWithDebInfo` 默认开启 `/DEBUG:FASTLINK /INCREMENTAL`，需要完整可迁移 PDB（Tracy / WinDbg / 崩溃归档）时显式传入 `-DNMD_FULL_PDB=ON`（或 `build.bat fullpdb`）。
> 4. **`NMD_TEST_DEBUG_INFO` 切换代价**：该选项改变测试目标编译标志与 PCH 复用条件，切换 ON/OFF 会触发测试 PCH 及测试目标重编，属于预期行为，需在文档和构建输出中给出的提示中明示。

#### 1.2 双 PCH 瘦身与同层 `REUSE_FROM` 共享

1. **PCH 内容瘦身**：
   - 从 `src/pch.hpp` 和 `src/game/pch.hpp` 移除全仓极少使用的超重模板库：
     - `#include <xsimd/xsimd.hpp>`（全仓仅 3 个头文件使用 → 改为显式包含）
     - `#include <taskflow/taskflow.hpp>` 与 `#include <taskflow/algorithm/for_each.hpp>`（全仓仅 13 个头文件使用 → 改为显式包含）
     - 审查并移除极低频 STL 头（如 `<iostream>`, `<stack>`, `<typeindex>`, `<random>` 等视实测头文件体积裁剪）。
   - 保留真正高频重型依赖：STL 核心容器/字符串/算法、`raylib.h`、`nlohmann/json.hpp`（在 S6 剥离组件 JSON 之后可进一步评估是否留在 Game PCH，若移除需补充受影响的读取点显式 include）、`spdlog/spdlog.h`、`entt/entt.hpp` 及 `core/logging/Logger.hpp` 等极稳工具。
   - **预期效果（需 spike 实测验证）**：单份 `.pch` 体积从 **381 MB → ~140–180 MB**；若实测偏离该区间，以单配置 PCH 总量 **< 0.6 GB** 的硬指标为准并调整裁剪清单。

2. **同层 `REUSE_FROM` 消除 28 份重复编译与落盘**：
   - 严格维持 `scripts/check_module_boundaries.py` 的 `EngineOwnedPch` 守卫（`src/pch.hpp` 不含任何 `game/`、`app/`）：
     - **先移除无源码聚合目标的 PCH**：`src/engine/CMakeLists.txt:32` 的 `NoMoreDayEngine` 与 `src/game/CMakeLists.txt:31` 的 `NoMoreDayGame` 均没有自身源文件，不应设置 `target_precompile_headers`，实施 S1 时一并删除，避免无效 PCH 实例；
     - **Engine/App 层共享组（1 份 PCH）**：以 `NoMoreDayEngineRenderCore` 为 PCH 宿主，其余 4 个 Engine 子库（`Resource`、`Passes`、`Systems`、`Vfx`）及 `NoMoreDayApp` 全部使用 `target_precompile_headers(<t> REUSE_FROM NoMoreDayEngineRenderCore)`（注：`ResourceManager.cpp` 继续保持 `SKIP_PRECOMPILE_HEADERS ON`；该跳过与 `REUSE_FROM` 的组合须在 spike 中验证 CMake/Ninja/MSVC 实际行为，如被拒绝则将该源文件从共享组目标排除其 PCH 使用并记录调整）；
     - **Game 层共享组（1 份 PCH）**：引入极轻量的纯锚点静态库 `NoMoreDayGamePch`（仅 1 个空 `.cpp` + `src/game/pch.hpp` + 统一编译选项），全部 20 个 Game 子库与 `SkillBehaviors` 均 `REUSE_FROM NoMoreDayGamePch`；
     - **测试层共享组（1 份 PCH）**：引入 `NoMoreDayTestPch`（含 `tests/test_pch.hpp`：STL + `doctest.h` + `entt/entt.hpp` + `nlohmann/json.hpp` + `raylib.h` + `Logger.hpp`），`NoMoreDayTestSupport` 与 4 个测试可执行文件全部 `REUSE_FROM NoMoreDayTestPch`。
   - **一致性前提**：所有复用同一 PCH 的目标必须具有完全一致的编译宏与编译选项（`GRAPHICS_API_OPENGL_43`、`WIN32_LEAN_AND_MEAN`、`/arch:AVX2`、`COMBAT_DEFENSE_DEBUG`、`COMBAT_TELEMETRY_ENABLED` 等），由一个公共 `INTERFACE` target（如 `NoMoreDayCommonCompileOptions`，注意绝不挂载到 `NoMoreDayTypes` 以遵守 MS-1 守卫！）统一导出，彻底杜绝子目录 CMakeLists 拷贝 20 份重复宏定义。
   - **收益**：PCH 实例数 **28 → 3**，单配置 `.pch` 磁盘占用 **~10.7 GB → < 0.6 GB**；且 PCH 已零业务化，日常增量编译中 PCH 恒热，不会造成并行串行化瓶颈。

#### 1.3 MSVC + `ccache` 务实决策

实测 `ccache` 在本机 MSVC + PCH 场景下 **86.89% Uncacheable**（主因：MSVC PCH + `/FS`）。方案设定硬性数据门禁：
- 在 Ninja + MSVC 模式下清理 `/FS`，按 `ccache` 4.10+ 官方 MSVC 文档配置 `CCACHE_PCH_EXTSUM=true`，`CCACHE_SLOPPINESS` 仅允许 `pch_defines`（确有必要时）；**禁止开启** `time_macros`、`include_file_mtime`、`include_file_ctime` 等放宽时间戳/宏依赖的 sloppiness，以免缓存返回与真实构建结果不一致的对象；
- **验收门禁**：若实测热缓存命中率 ≥ 75%，则保留 Ninja 下自动启用（由 `NMD_ENABLE_COMPILER_CACHE` 控制，默认 Ninja 下 ON）；若命中率 < 75%，则将 `NMD_ENABLE_COMPILER_CACHE` 默认值改为 `OFF`（保留手动开启选项），避免对每次 `cl.exe` 调用白白增加进程包装开销。

---

### S2：测试体系解耦与单体 `NoMoreDayTests` 拆分

#### 2.1 `tests/TestCommon.hpp` 手术（切断 169 个测试的 10 重业务绑定）

- **现状**：`tests/TestCommon.hpp` 第 5–7、60–66 行在头文件中 inline 包含 10 个核心业务头（其中 `SaveManager.hpp` 为零引用死包含），被 169 个测试 `.cpp` 直接包含，另被 `tests/SkillKeyNodeMatrixTestHelpers.hpp` 包含（该 helper 又被 10 个测试文件引用）。
- **改造**：
  1. 新建静态库 `NoMoreDayTestSupport`（`tests/TestCommon.cpp`），将 `ReloadModifierRuntimeFromAsset()`、`ModifierRuntimeRestoreGuard`、`LoggerScope`、`TestSetupScope` 的全部方法体下沉到 `tests/TestCommon.cpp`；该库链接所需的最小游戏/Core 库并复用 `NoMoreDayTestPch`；
  2. `tests/TestCommon.hpp` 仅保留 `doctest.h`、`<cstdint>`、`<vector>` 和上述结构体/函数的声明——**彻底移除全部 10 个游戏业务头文件 `#include`**；
  3. 对当前包含 `TestCommon.hpp` 但完全未使用 `TestSetupScope`/`LoggerScope`/`ModifierGuard` 的 **34 个测试 `.cpp`**，替换为仅 `#include "doctest.h"`（并补充其自身缺失的最小业务头）；`tests/SkillKeyNodeMatrixTestHelpers.hpp` 同样改为只依赖 `TestCommon.hpp` 的纯声明或直接 include 其所需最小头，且其 10 个引用测试一并纳入编译验证；
  4. 用构建驱动循环补齐所有因移除传递包含而缺失的显式 include，直至 4 个测试目标 + 回归测试全绿。
- **收益**：修改 `ItemFactory.hpp`、`SaveManager.hpp`、`StatsSystem.hpp`、`CombatEventDispatcher.hpp`、`SkillRegistry.hpp`、`SkillMechanicsRegistry.hpp`、`StatusSkillRegistry.hpp`、`ModifierRuntimeRegistry.hpp` 等头文件时，波及的测试 `.cpp` 从 **170~204 个骤降至仅直接测试该模块的 3~20 个**。

#### 2.2 拆分单体 `NoMoreDayTests` 为 4 个分层测试可执行文件

保持 `tests/TestMain.cpp`（`DOCTEST_CONFIG_IMPLEMENT`）由 4 个测试目标共享，并按**源目录**划分为 4 个独立可执行文件（均输出至 `bin/`）：

| 新测试目标 | 收录源目录 | 文件数 | 链接范围 | 适用场景 |
|---|---|---:|---|---|
| `NoMoreDayTests_Unit` | `tests/unit/**/*.cpp` | 208 | `NoMoreDayTestSupport` + `NoMoreDayGame` + `NoMoreDayTestPch` | 日常逻辑回归、高频快速编测 |
| `NoMoreDayTests_Integration` | `tests/integration/**/*.cpp` + `tests/functional/**/*.cpp` + `tests/game/**/*.cpp` | 91 | `NoMoreDayTestSupport` + `NoMoreDayApp` + `NoMoreDayTestPch` | 跨系统集成与功能回归 |
| `NoMoreDayTests_Tech` | `tests/tech/**/*.cpp` | 13 | `NoMoreDayTestSupport` + `NoMoreDayApp` + `NoMoreDayTestPch` | 渲染/UI 宿主/GPU 门禁验证 |
| `NoMoreDayTests_Perf` | `tests/performance/**/*.cpp` | 40 | `NoMoreDayTestSupport` + `NoMoreDayApp` + `NoMoreDayTestPch` | 性能基准（支持 `-DNMD_BUILD_PERF_TESTS=OFF` 在日常开发排除） |

> 链接闭包说明：`NoMoreDayGame` 是聚合库，PUBLIC 链接全部 Game 子库（含 `NoMoreDayGamePersistence`/`States` 等 application 子库）与 `NoMoreDayEngine`，因此 `Unit` 目标通过链接 `NoMoreDayGame` 能解析 47 个 unit 测试引用的 application 头/符号；实施时仍须用链接结果验证闭包，缺失符号优先补最小子库，禁止把 `NoMoreDay` 主程序或 main 入口拖入测试目标。

- **100% 向后兼容 CTest 与外部脚本（决策锁定：按目录拆分 + 全标签矩阵路由）**：
  - 按源目录拆分，**不移动、不拆分、不改名**任何测试用例；现有全部 CTest 命令（`ci`, `nonperf`, `unit`, `integration`, `performance`, `gpu`, `contract`, `diagnostic`, `gpu-hardware`, `module-gate` 及各子模块标签）保持原有 `LABELS` 与原有 doctest 过滤参数**原样不变**；
  - 每条 CTest 命令在注册时**复制到全部 4 个测试可执行文件**上（即每个标签/命令有 4 个注册项，名字带对应 exe 后缀区分），空集合的 exe 收到过滤参数后快速返回，`ctest -L unit`、`ctest -L integration`、`ctest -L performance`、`ctest -L ci` 等语义 100% 不变；注册项数量约 ×4 属于预期代价，须通过 `ctest -N` 与既有标签集合做等价性核对；
  - 兼容性硬验证：拆分前后分别对旧 `NoMoreDayTests.exe` 与 4 个新 exe 执行 `--list-test-cases`，4 个新 exe 的用例并集必须与旧 exe **完全一致**（用例名、数量、标签均不得变化）；`ctest -N` 中各 label 覆盖的 doctest 用例集合拆分前后必须一致；
  - 同步更新 5 个直接调用 `NoMoreDayTests.exe` 的自动化脚本（`scripts/v3_release_gate.py`、`scripts/v3_stability_stress.py`、`scripts/verify_release_lto.py`、`scripts/perf/run_deterministic_p95_baseline.py`、`scripts/perf/run_long_stability.py`）和 `CMakeLists.txt` 里的 3 处引用，按各自实际过滤条件路由到对应 exe（必要处遍历 4 个 exe 合并结果），并以 `rg "NoMoreDayTests" scripts CMakeLists.txt tests` 验证无遗漏旧路径（聚合伪目标名除外）；
  - 同步更新 `CMakeLists.txt:436-481` 的 `_NMD_IPO_REQUIRED_TARGETS` 列表：将聚合伪目标 `NoMoreDayTests` 替换为 4 个真实测试可执行目标（`NoMoreDayTests_Unit`、`NoMoreDayTests_Integration`、`NoMoreDayTests_Tech`、`NoMoreDayTests_Perf`，若开启 `NMD_BUILD_PERF_TESTS`）及 `NoMoreDayTestSupport`，避免对 `add_custom_target` 设置 `INTERPROCEDURAL_OPTIMIZATION_RELEASE` 触发异常；
  - 提供聚合伪目标 `NoMoreDayTests`（`add_custom_target(NoMoreDayTests DEPENDS ...)`）以兼容任何外部 `cmake --build --target NoMoreDayTests` 调用习惯。

---

### S3：Ninja + MSVC 主力极速构建路径与并行增量 Precheck

#### 3.1 `build.bat` 默认最快路径与参数矩阵（决策 2 已锁定）

- **默认无参数运行 `build.bat` 直走最快增量编译路径**：
  - **默认生成器**：自动优先选择 **`Ninja` + MSVC (`cl.exe` + `link.exe`)**，构建目录 `build-ninja/`（若本机未检测到 `ninja.exe`，自动优雅回退到 Visual Studio Generator + `build/` 并打印明确警告）；
  - **默认目标**：仅增量构建主程序 **`NoMoreDay`**（`RelWithDebInfo` + `/DEBUG:FASTLINK /INCREMENTAL`），不再默认拖带 354 `.cpp` 的测试目标；
  - **默认预检**：启用单进程并行 + 指纹缓存的增量 Precheck（`scripts/run_prechecks.py`），无变更输入直接缓存命中跳过；
  - **Ninja 专属调优**：Ninja 模式下自动去除 `/MP`（避免与 Ninja `-j N` 双重并行导致内存抖动），并自动生成/刷新仓库根 `compile_commands.json` 供 `clangd` 与代码分析使用；
  - **目标体感**：无修改空跑 **< 1.2s**，单 `.cpp` 修改编链 **2 ~ 5s**。
- **完整命令矩阵（覆盖测试、CI、IDE、调试与门禁场景）**：

| 命令入口 | 生成器 / 目录 | 构建目标 | Precheck / 特殊选项 | 适用场景 |
|---|---|---|---|---|
| `build.bat`（**默认无参数**） | Ninja (`build-ninja/`) | `NoMoreDay` | 增量缓存并行 Precheck；`/DEBUG:FASTLINK` | 日常高频代码改动与最快增量编译 |
| `build.bat unit` | Ninja (`build-ninja/`) | `NoMoreDayTests_Unit` | 增量缓存并行 Precheck | 日常快速构建单元测试套 |
| `build.bat test`（别名 `tests`） | Ninja (`build-ninja/`) | `NoMoreDayTests`（4 个测试 exe） | 增量缓存并行 Precheck | 构建全部测试套供 CTest 运行 |
| `build.bat all` | Ninja (`build-ninja/`) | `NoMoreDay` + `NoMoreDayTests` | 增量缓存并行 Precheck | 等价原全量构建范围，但走 Ninja 极速 |
| `build.bat ci` | Ninja (`build-ninja/`) | `NoMoreDay` + `NoMoreDayTests` | **`--force` 强制全量 Precheck** | CI / 合并前完整回归构建 |
| `build.bat vs` | VS 17/18 (`build/`) | `NoMoreDay`（可组合 `all`/`test`） | 增量缓存并行 Precheck | 需要 `.sln`/`.vcxproj` 在 Visual Studio IDE 内打开调试 |
| `build.bat fullpdb` | 可与任意模式组合 | 同当前模式 | `-DNMD_FULL_PDB=ON`（`/DEBUG:FULL /INCREMENTAL:NO`） | 为 Tracy / WinDbg / 崩溃归档生成完整独立 PDB |
| `build.bat testdebug` | 可与 `unit`/`test`/`all` 组合 | 同当前模式 | `-DNMD_TEST_DEBUG_INFO=ON`（测试开启 `/Z7` + `/DEBUG:FASTLINK`） | 断点调试单个拆分后的测试可执行文件 |
| `build.bat gate` / `combat-gate` | 默认 Ninja（支持 `vs`） | **自动升级为 `all`**（确保测试二进制就绪） | `--force` Precheck；**修复 `build.bat:693` 硬编码 `--build-dir build`，改为透传 `--build-dir !BUILD_DIR!`** | 发布/战斗门禁验证 |
| 兼容既有参数 | — | `release`、`asan`、`analyze`、`check`、`clean`、`clean-all`、`notest`、`novalidate`、`nocache`、`j=N`、`index`、`RelWithDebInfo`（显式识别） | 与既有语义保持一致（`ninja` 参数保留为幂等兼容别名） | 平滑兼容现有脚本与开发习惯 |

#### 3.2 Precheck 引擎化重构（4.73s → < 0.8s）

当前 `build.bat` 串行启动 11 次 Python 解释器（仅冷启动就耗 ~0.9s），其中两个全仓扫描脚本耗时 3.49s（占 74%）：
1. **统一入口 `scripts/run_prechecks.py`**：
   - 先**串行**执行有写副作用的生成步骤（`tools/render_abi/generate_gpu_abi.py` 会写头文件、`gen_modifier_runtime.py --ensure` 可能写产物），保证后续只读校验看到的是本轮最新输出；生成步骤不纳入缓存跳过（或缓存前必须校验其产物存在且哈希匹配），失败立即中止；
   - 在**单个 Python 进程内**使用 `concurrent.futures.ThreadPoolExecutor / ProcessPoolExecutor` 并行调度其余只读检查（总计 11 项，与 `build.bat:288-324` 清单一一对应，不得漏项或增项）；
   - **增量指纹缓存**：路径随 `!BUILD_DIR!` 决定，存于 `<build_dir>/.precheck_cache.json`（默认 Ninja 即 `build-ninja/.precheck_cache.json`，VS 为 `build/.precheck_cache.json`；严禁放仓库根目录），`clean` / `clean-all` 时同步删除该缓存；每项只读检查的签名必须包含：
     1. 该检查关心的输入文件集合的 `(mtime_ns, size)`；
     2. 检查脚本自身及被 import 的公共模块的内容哈希/版本；
     3. 影响检查结论的配置变量（如 `ENABLE_LTO`、`BUILD_TESTING`、构建配置等）；
     4. 对应生成步骤产物的存在性与哈希（防止生成脚本改写输出后只读检查误命中旧缓存）；
     签名未变直接跳过并打印 `[CACHE HIT]`；支持 `--force` 强制全量执行（CI 默认 `--force`）；聚合各检查退出码，任一失败则整体非零退出并打印失败项。
2. **两项慢脚本算法优化**：
   - `scripts/check_legacy_reintroduction.py`（2.08s → <0.25s）：将多条正则合并为单遍预编译正则扫描，避免对每个文件重复多遍全文遍历；
   - `scripts/gen_skill_mechanics_schema.py`（1.41s → <0.25s）：对未包含 `GetMech`/`GetFloat`/`GetInt`/`MechBinding` 子串的源文件直接跳过字符级 `strip_comments` 状态机解析。

---

### S4：Engine & Game 跨模块拆环与真正 DAG 治理（核心架构手术）

当前全仓存在 **35 条未在 CMake `target_link_libraries` 声明的隐式跨模块 include** 以及 **Engine 内部 3 条反向 include**、**Foundation Components 反向依赖上层**，导致 `Game` 20 个模块构成单一强连通环（SCC）。本阶段按 6 组精准手术彻底清零所有环路。

#### 跨系统 Hook 契约统一约定（适用 S4 全部 Hook）

- Hook（`DamageResolutionHooks`、`AilmentResolutionHooks`、`StatSourceContributor` 等）统一放在 L1 `NoMoreDayGameContracts`，只依赖 L0 的 POD/枚举/常量（`NoMoreDayGameContractsCore`），不依赖任何 L2+ 实现库；
- **显式注册时机**：由 `Game` 初始化路径与测试支撑层（`TestSetupScope` / 测试全局 fixture）显式调用 `Register...` 完成注册；禁止通过全局静态对象构造函数隐式注册；提供对应的 `Reset...` 供测试隔离；
- **未注册语义**：必须确定性且可诊断。默认返回空贡献 / 操作失败（例如 Hook 为空时返回 false 或空列表），Debug 构建打印一次一次性警告或断言；生产构建不得崩溃或读取野指针；
- **线程安全**：注册只发生在世界创建/测试 setup 的单线程阶段；注册完成后表只读，运行期读取无锁并发安全；若实现需要支持延迟注册，则内部用 `std::shared_mutex` 保护并在设计评审中说明，否则维持“初始化后冻结”契约。

#### 4.1 手术 A：修复 Engine 内部 3 条反向 include（实现纯净 4 级 Engine DAG）

目标 DAG：`NoMoreDayEngineRenderCore` ← `NoMoreDayEngineResource` ← `NoMoreDayEnginePasses` ← `NoMoreDayEngineSystems`（以及 `RenderCore ← Vfx`）。

| 违规边 | 具体文件 | 手术手法 |
|---|---|---|
| `RenderCore → Resource` (1) | `src/engine/render/MDIRenderer.hpp` → `engine/resource/ResourceManager.hpp`（`.cpp:52-59,320` 实际调用 `loadShader/loadComputeShader/getEntityTextureArray`） | **决策锁定（D3-A）**：在 `RenderCore` 定义轻量访问接口（如 `IMDIResourceAccess`，含渲染器所需的着色器/纹理数组获取方法），由 `Resource` 或 `Systems` 提供实现并在初始化时注入 `MDIRenderer`（或经由 `RenderContext` 传入）；`MDIRenderer.{hpp,cpp}` 不再 include `ResourceManager.hpp`，仅依赖该接口与渲染句柄/数据 |
| `RenderCore → Systems` (2) | `src/engine/render/validation/GPUHardwareValidationGate.{cpp,Internal.hpp}` → `engine/render/RenderSystem.hpp` | `GPUHardwareValidationGate` 职责是编排完整渲染系统做硬件门禁验证，本就属于上层编排；将其编译归属从 `NoMoreDayEngineRenderCore` 迁至 `NoMoreDayEngineSystems` |
| `Passes → Systems` (1) | `src/engine/render/passes/RadianceCascadesPass.cpp` → `engine/render/GPUParticleSystem.hpp` | 抽取粒子光发射 SSBO 只读视图/句柄至 `RenderContext`（位于 `RenderCore`），由 `RenderSystem` 注入给 `RadianceCascadesPass`，彻底移除 Pass 对 `GPUParticleSystem` 的直接依赖 |

#### 4.2 手术 B：斩断 `Skill ↔ Combat` 双向回流（15 处违规）

M4 设计已引入 `NoMoreDayGameContracts`（含 `DamageResolutionHooks`）来解耦 `Skill` 与 `Combat`，但后续迭代中 `Skill` 新增了 15 处反向 include `Combat`：
- **9 处为 `AilmentEngine.hpp`**（分布在 `AreaFieldDeliverySystem.cpp`、`BeamChannelDeliverySystem.cpp`、`BoomerangDeliverySystem.cpp`、`ChainBranchDeliverySystem.cpp`、`DataDrivenSkillExecutor.cpp`、`OrbitingSentinelDeliverySystem.cpp`、`ProcEngine.cpp`、`ProjectileSystem.cpp`、`SkillSystem.cpp`）
- **6 处为 `CombatSystem.hpp` / `DamagePipeline.hpp` / `DamageInterceptors.hpp` / `DamageSnapshot.hpp`**

**手术手法**：
1. 在 L1 `NoMoreDayGameContracts` 中新增 `AilmentContract.hpp` + `AilmentResolutionHooks`（与现有 `DamageResolutionHooks` 保持完全一致的命名风格与显式注册/未注册语义）；纯 POD `AilmentApplyRequest` 下沉到 L0 `src/game/foundation/contracts/`（归 `NoMoreDayGameContractsCore`）；
2. `NoMoreDayGameCombat` 启动时显式将 `AilmentEngine` 实现注册进 `AilmentResolutionHooks`；上述 9 个 `Skill` `.cpp` 统一改为调用契约 Hook；
3. 将 `ProjectileSystem.cpp`、`SkillSystem.cpp`、`AreaFieldDeliverySystem.cpp`、`BoomerangDeliverySystem.cpp` 对 `DamagePipeline`/`CombatSystem`/`DamageInterceptors`/`DamageSnapshot` 的 6 处直调收口至 `DamageResolutionHooks` 与 `DamagePipelineTypes.hpp`（纯 POD 下沉至 L0 `src/game/foundation/contracts/`，归 `NoMoreDayGameContractsCore`）。
- **结果**：`NoMoreDayGameSkill` 对 `NoMoreDayGameCombat` 依赖数 **15 → 0**！

#### 4.3 手术 C：理顺 `Skill ↔ SkillBehaviors` 归属（21 处 + UI/States/Combat 6 处穿孔）

- **根因**：`src/game/systems/skill/behaviors/` 目录同时混放了“框架共享基类/注册表/状态常量（`SkillBehaviorBase.hpp`、`SkillBehaviorRegistry.hpp`、`BeamChannelShared.hpp`、`SevenStarSlashShared.hpp`、`SevenStarSlashConstants.hpp`、`SwordArrayShared.hpp`、`BladeWardRuntime.hpp`）”与“具体技能行为 `.cpp`”。导致 `NoMoreDayGameSkill`（21处）、`NoMoreDayGameUi`（4处：`BloodSea.hpp` 等）、`NoMoreDayGameStates`（1处）、`NoMoreDayGameCombat`（1处：`DamageInterceptors.hpp -> BladeWardRuntime.hpp`）全部反向穿透 include `SkillBehaviors`。
- **手术手法**：
  1. 将 `SkillBehaviorBase.hpp`、`SkillBehaviorRegistry.hpp` 提升至 `src/game/systems/skill/`（归属 `NoMoreDayGameSkill`）；
  2. 将跨系统读取的纯技能状态组件/常量（`BeamChannelShared`、`SevenStarSlashConstants`、`SwordArrayShared`、`BladeWardRuntime`、`BloodSea` 状态结构等）下沉至 `src/game/foundation/components/skill/`（L0，随 D5-A）；
  3. 对 `SkillSystem.cpp` 中直接调用具体行为头（`FlowingThrust.hpp`、`HeavenlySwordDescent.hpp`、`MindBlade.hpp`、`PhantomTrance.hpp`、`SwordArray.hpp`、`BloodSea.hpp`）的入口，统一收口通过 `SkillBehaviorRegistry` 多态/表驱动分发；
  4. `SkillBehaviors`（OBJECT 库）成为纯粹的**单向叶节点插件层**：仅 `SkillBehaviors → NoMoreDayGameSkill`，全仓零其他模块 include `behaviors/*`！

#### 4.4 手术 D：根治 `Foundation` 倒挂 `Systems` 与 `Engine`

| 违规点 | 根因 | 手术手法 |
|---|---|---|
| `foundation/components/ItemComponent.hpp` → `systems/item/LootTable.hpp` | 零引用死 `#include` | **直接删除** |
| `foundation/stats/AttributePipeline.hpp` → `engine/render/GPUData.hpp` | 非渲染基础头文件包含 1195 行 GPU 数据头 | 核查引用符号，改用轻量常量/句柄或在 `.cpp` 侧做适配（若确需渲染侧类型，把适配移到上层 Application/渲染侧），彻底断开 `Stats → EngineRenderCore` |
| `foundation/stats/AttributePipeline.cpp` → `systems/modifier/*` (5处) + `systems/skill/*` (3处) + `systems/combat/CombatConstants.hpp` (1处) | `AttributePipeline` 混入了装备/天赋/地图/怪物/技能修饰器的业务编排 | **决策锁定（D4-B）**：`AttributePipeline` 保留在 `foundation/stats/`，仅保留纯数据与实体状态计算；在 L1 `NoMoreDayGameContracts` 抽出 `StatSourceContributor` 注册表/Hook（与 `DamageResolutionHooks` 同风格），由 Modifier / Skill 等上层系统显式注册贡献器；`AttributePipeline.cpp` 不再 include `systems/*` 头文件。`NoMoreDayGameStats` 依赖收敛为仅 L0/L1 |
| `foundation/components/DynamicStatWatchComponent.hpp` & `EntityModifierRuntimeComponent.hpp` → `systems/modifier/ModifierContext.hpp` | 通用轻量结构体 `ModifierContext` 放在了 `systems/modifier/` | **决策锁定（D5-A）**：将 `ModifierContext` 等纯 POD 共享结构体下沉到 `src/game/foundation/components/`，同步更新所有引用方 include |
| `foundation/components/EnemyComponent.hpp` → `systems/world/EnemyConstants.hpp` & `contracts/CombatEvents.hpp` | 常量与事件枚举被基础组件依赖 | 纯常量 `EnemyConstants.hpp` 下沉至 `foundation/components/`；从 `CombatEvents.hpp` 拆出纯枚举头 `CombatEventTypes.hpp` 下沉至 L0 `src/game/foundation/contracts/`（归 `NoMoreDayGameContractsCore`），`EnemyComponent.hpp` 仅依赖 L0 枚举/常量 |
| `contracts/CombatFormula.hpp`、`contracts/impl/StatsSystem.cpp`、`foundation/utils/MonsterScaling.cpp` → `systems/combat/CombatConstants.hpp` | 战斗常量放在上层 `systems/combat/` 被下层反复反向包含 | 将无业务依赖的纯常量头文件 `CombatConstants.hpp` 下沉到 L0 `src/game/foundation/contracts/`（归 `NoMoreDayGameContractsCore`） |
| `foundation/data/BuffRegistry.cpp` → `engine/resource/BuffAssetRegistry.hpp` | `Data` 仅需 `EngineResource` | 显式声明 `NoMoreDayGameData PRIVATE NoMoreDayEngineResource`（合规单向 `Game → Engine`） |

#### 4.5 手术 E：切断 `Systems → Application` 反向倒挂（3 处）

| 违规边 | 具体文件 | 手术手法 |
|---|---|---|
| `World → Scene` | `src/game/systems/world/PortalSystem.hpp` → `game/application/scene/SceneManager.hpp` | **决策锁定（D6-A）**：`PortalSystem` 改为向 ECS 写入请求组件 `PendingSceneTransition`（定义在 L0 `foundation/components/`），由 `application/states`（`GameplayState`/`SceneManager`）消费；World 完全不 include/know `SceneManager` |
| `World → Render` | `src/game/systems/world/LevelManager.hpp` → `game/application/render/AirWallRenderer.hpp` | `LevelManager` 不再持有或直接操控渲染器；空气墙数据留在 `World` 数据结构，`AirWallRenderer` 单向只读观测 `LevelManager` 脏标记 |
| `Combat → Scene` | `src/game/systems/combat/CombatSystem.cpp` → `game/application/scene/SceneManager.hpp` | 将 `CombatSystem` 查询当前场景态的需求改为从 `WorldState` / `ActiveSceneContext`（基础组件/上下文）读取，禁止 `Combat` include `SceneManager` |

> **保存解耦同步采用决策 D6-A**：`PortalSystem` 需要存档时改为写入 `PendingSaveRequest` 请求组件（L0 `foundation/components/`），由 `application/states`（`GameplayState`）消费并调用 `SaveManager`。通过移除 `src/game/systems/world/CMakeLists.txt:38` 的 `PUBLIC NoMoreDayGamePersistence`，把 `NoMoreDayGameWorld` 对 `NoMoreDayGamePersistence`（及 `Scene`）的依赖彻底拆除。

#### 4.6 手术 F：剩余显式合法边补齐与跨系统单向排序固化

对其余原本方向合法但遗漏在 CMake 中的边（如 `* → NoMoreDayGamePhysics` 22 处：`SpatialGrid.hpp`/`PhysicsUtils.hpp` 实际是非常底层的无业务依赖空间哈希与几何数学库；`Skill → World` 等）：
1. **确立清晰的分层 DAG 拓扑**（Game 内部由底向上严格分层，严禁同层互指与下层指上层）：
   - **L0 Foundation（数据/组件/常量/纯契约）**：`NoMoreDayGameData`、`NoMoreDayGameUtils`、`NoMoreDayGamePhysics`（纯空间索引与碰撞几何，剥离对 `WorldConstants.hpp` 的 3 处引用改为读取下沉后的 `WorldLayoutConstants.hpp`）、`NoMoreDayGameUiShared`，以及 **`NoMoreDayGameContractsCore`（INTERFACE，归 L0；纯常量/枚举/POD 契约，源文件统一置于 `src/game/foundation/contracts/`，含下沉后的 `CombatConstants.hpp`、`CombatEventTypes.hpp`、`DamagePipelineTypes.hpp`、`AilmentApplyRequest` 等）**；下沉后的纯常量/组件头（`EnemyConstants.hpp`、`ModifierContext.hpp`、技能共享状态结构、`PendingSceneTransition`、`PendingSaveRequest`、`ActiveSceneContext`）同样属于 L0 `foundation/components/`
   - **L1 Contracts（跨系统行为 Hook）**：`NoMoreDayGameContracts`（含 `DamageResolutionHooks`、`AilmentResolutionHooks`、`StatSourceContributor` 等 Hook 注册表）
   - **L2 Domain Services（核心业务域，严格单向）**：
     - `NoMoreDayGameModifier` → L0/L1
     - `NoMoreDayGameItem` → L0/L1（剥离 `FragmentDropSystem.cpp -> LevelManager.hpp` 1处反向引用改为传参数/查询接口；D7-B 后不再依赖 `NoMoreDayGameSkill`）
     - `NoMoreDayGameWorld` → L0/L1（剥离 `EnemyConstants -> AIConstants` 并下沉常量；不再依赖 `Persistence`/`Scene`）
     - `NoMoreDayGameAi` → L0/L1/`World`
     - `NoMoreDayGameVfx` → L0/L1
     - `NoMoreDayGameSkill` → L0/L1/`Modifier`/`World`（**与 Item 互不依赖**：`SkillShopService` 编排上移至 L3 Application）
     - `SkillBehaviors`（OBJECT）→ `NoMoreDayGameSkill`（纯单向叶节点）
     - `NoMoreDayGameStats` → L0/L1（`AttributePipeline` 留驻，系统贡献经 `StatSourceContributor` Hook 显式注册，不 include `Modifier`/`Skill`）
     - `NoMoreDayGameCombat` → L0/L1/`Stats`/`Skill`/`World`/`Modifier`
     - `NoMoreDayGameNemesis` → L0/L1/`Combat`
   - **L3 Application Services**：`NoMoreDayGamePersistence`、`NoMoreDayGameScene`、`NoMoreDayGameRender`、`NoMoreDayGameUi`、`NoMoreDayGameInput`；**技能商店编排归属（决策 D7-B）**：`SkillShopService` 从 `systems/skill/` 上移至 Application 层（`src/game/application/services/`，并入既有 Application 子库或轻量应用服务目标，按最小改动选定），负责训练师距离/会话/金币校验与持久技能解锁编排；原 `RefundDuplicateSkillScroll` 中仅被 `InventorySystem::useItem` 使用的金币返还/`ItemStorageService` 同步逻辑下沉为 Item 内部 helper。因此 `NoMoreDayGameSkill` 与 `NoMoreDayGameItem` 互相零依赖，二者均由上层 Application 调用。
   - **L4 Orchestration**：`NoMoreDayGameStates` → L3/L2/L1/L0 → 汇总导出至 `NoMoreDayGame`

---

### S5：CMake 依赖可见性收紧、小库评估与边界门禁 3.0

#### 5.1 收紧 `Game → Engine` 链接粒度与 `PUBLIC → PRIVATE` 降级

1. **禁止 Game 子库无脑 `PUBLIC` 链接聚合库 `NoMoreDayEngine`**：
   - 将 12 个 Game 子库中对 `NoMoreDayEngine` 的依赖精确替换为实际使用的最小 Engine 子库：
     - 仅用 `RenderCore`（如 `UiShared`）：仅链接 `NoMoreDayEngineRenderCore`；
     - 仅用 `RenderCore + Resource`（如 `Item`、`Ui`）：仅链接 `NoMoreDayEngineRenderCore`、`NoMoreDayEngineResource`；
     - 仅在 `.cpp` 中调用 `EngineSystems`（如 `Contracts`、`Ai`、`Combat`、`Skill`、`World`）：用 **`PRIVATE`** 链接 `NoMoreDayEngineSystems`；
     - 顶层聚合库 `NoMoreDayGame` 仍保持 `PUBLIC NoMoreDayEngine` 以 100% 满足 `scripts/check_core_candidate_contract.py` 的 `LAYER_LINK_EDGES` 契约！
2. **所有子库内部依赖默认 `PRIVATE`**：只有被该库**对外 `.hpp`** 直接引用的依赖才用 `PUBLIC`，`.cpp` 实现依赖全部降级为 `PRIVATE`。
3. **显式 include 与可见性成对执行**：任何 `PUBLIC → PRIVATE` 调整必须在同一原子任务内为受影响 `.hpp`/`.cpp` 补齐直接 `#include`（禁止依赖被收紧的传递包含），并以全目标编译通过为完成条件；同时移除 D7-B 后 `NoMoreDayGameItem` 对 `NoMoreDayGameSkill` 的残留链接（若确认无符号/头依赖）。
4. **极小静态库（1–2 `.cpp`）处理策略**：
   - 本方案优先通过 **S1 的 `REUSE_FROM` PCH 共享 + Ninja 调度** 消除小库的 95% 额外开销（不再生成 381MB 重复 PCH、不再产生 MSBuild 项目遍历延迟）；
   - 因此**无需强行合并目录破坏既有细粒度边界**，只在 `AttributePipeline`（S4.4）等架构分层错位处做精准归位。

#### 5.2 升级 `scripts/check_module_boundaries.py` 到 Schema 3.0（防回潮门禁）

在现有 4 层边界检查基础上新增两个硬门禁：
1. **CMake 声明一致性检查（No Undeclared Cross-Target Includes）**：
   - 自动解析 `src/**/CMakeLists.txt` 的目标源文件归属与 `target_link_libraries` 传递闭包；
   - 扫描全部 `.hpp/.cpp` 的第一方 `#include`，凡是跨越不同 CMake 目标但**不在源目标 `target_link_libraries` 传递闭包中**的 include 一律报错（支持过渡期 baseline 棘轮，仅允许单调递减，S4 完成后锁死为 **0**）。
2. **Game 内部 5 层 DAG + Engine 4 级 DAG 守卫**：
   - 严禁 `foundation/*`（含 `foundation/contracts/`）include `systems/*` 或 `application/*`；
   - 严禁 `systems/*` include `application/*`；
   - 严禁 `SkillBehaviors` 被任何其他模块反向 include；
   - 严禁 `Skill` 与 `Item` 互相 include（D7-B 后双方零依赖）；
   - 严禁 `Engine` 内部出现逆向 include（`RenderCore ← Resource ← Passes ← Systems`）；
   - 明确 `NoMoreDayGameContractsCore` 归属 L0、`NoMoreDayGameContracts` 归属 L1，`foundation/contracts/` 不得 include L1 Hook 实现/上层头文件。

---

### S6：高频超级头文件拆分与 JSON 序列化剥离（终极爆炸半径压缩）

#### 6.1 剥离基础组件头的 `<nlohmann/json.hpp>` 依赖

- **现状**：`src/game/foundation/components/` 下 14 个核心组件头文件直接 `#include <nlohmann/json.hpp>` 并定义上百个 `NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE` 宏（`Common.hpp` 16 处、`Stats.hpp` 14 处、`ItemComponent.hpp` 10 处、`ItemStats.hpp` 10 处、`SkillDefs.hpp` 27 处等）。
- **手术手法**：
  - 新建 `src/game/foundation/serialization/` 目录，按域放置纯序列化适配器头（`CommonSerialization.hpp`、`StatsSerialization.hpp`、`ItemSerialization.hpp`、`SkillSerialization.hpp` 等），保留完全相同的 ADL `to_json`/`from_json` 签名（归属对应 namespace `NoMoreDay` 或全局 namespace，序列化 JSON 格式 **100% 字节等价**）；
  - 仅在 `SaveManager.cpp`、各 JSON Loader `.cpp` 和序列化相关测试中 `#include` 对应 `*Serialization.hpp`；
  - 14 个基础组件头彻底移除 `<nlohmann/json.hpp>`；移除后对所有仍使用 `nlohmann::json`/`NLOHMANN_*` 宏或 json 类型的头/源文件显式补 `#include <nlohmann/json.hpp>`，由全目标+测试编译驱动迭代补齐，禁止假设传递包含；
  - 迁移验证采用编译驱动闭环：符号映射脚本批量改写 include/放置适配器后，循环执行“全量构建全部目标与 4 个测试目标 → 修复编译错误/缺失 include → 复测”，直至零错误，并以存档 roundtrip 测试证明 JSON 字节等价。

#### 6.2 拆分三大超级头文件（决策 4 已锁定：直接拆分并删除旧聚合头）

按“高稳定极薄头”与“低稳定细节头”剥离，配合自动化符号级 Python 迁移脚本**一次性把全仓 `#include` 精准改写至新细粒度头并直接删除旧聚合头**（不保留长期过渡转发头，彻底消除历史包袱与隐式回退风险）；执行顺序固定为 **Batch 1 (`SkillDefs.hpp`) → Batch 2 (`Stats.hpp`) → Batch 3 (`Common.hpp`)**，每批执行“脚本改写 → 全量编译与测试 → 修复缺失 include/依赖 → 回归验证”，通过后再进入下一批：

1. **`SkillDefs.hpp`（1,498 行 → 6 个专注头文件）**：
   - `components/skill/SkillIds.hpp`（常量、ID、`SkillBehaviorId`、`SkillExecutionMode`、`DataDrivenDeliveryKind`）
   - `components/skill/DamagePool.hpp`（`DamagePool`、`DamageModifier`、`DamagePayloadContext`）
   - `components/skill/SkillTreeDefs.hpp`（`TalentPrerequisite`、`TalentDisplayLine`、`TalentNode`、`SkillTreeDefinition`）
   - `components/skill/SkillProfileDefs.hpp`（`DataDrivenSkillProfile`、`Baked*`、`SkillSlot`、`SpecializedSkill`、`ActiveSkillsComponent`、`SkillComponent`）
   - `components/skill/BladeMasteryComponents.hpp`（`BladeMasteryComponent`、`BladeResourceComponent`、`SwordIntentComponent`、`BladeWardComponent`、`PhantomTranceComponent`、`BladeFormationComponent`、`SwordArrayComponent`、`Shadow*`）
   - `components/skill/SummonAndFieldComponents.hpp`（`Summon*`、`SpiritSword*`、`AreaFieldComponent`、`PersistentField*`）
   - **预期效果**：单次修改某专精组件或天赋树结构，波及的 `.cpp` 从 **359 个骤降至 15~45 个（降幅 > 85%）**。

2. **`Common.hpp`（209 行 → 4 个专注头文件）**：
   - `components/TransformComponents.hpp`（`Position`, `PrevPosition`, `Rotation`, `Velocity`, `Radius`, `DirtyTransform` — **零 `raylib.h`、零 `entt`、零 `json`！**）
   - `components/RenderCommonComponents.hpp`（`ColorComponent`, `SpriteComponent`, `TextureIDComponent`, `GPUIndex`）
   - `components/EntityLifecycleComponents.hpp`（`PlayerTag`, `PhaseTag`, `KilledTag`, `XPProcessedTag`, `PersistentTag`, `LocalLevelTag`, `DormantTag`, `LootTag`, `IDComponent`, `DelayedDestroyComponent`）
   - `components/GameplayCommonComponents.hpp`（`InputComponent`, `HealthComponent`, `HealthEdgeStateComponent`, `BarrierComponent`, `MovementAccumulator`, `VisionComponent`, `WeaponComponent`, `GoldComponent`, `ColliderComponent`）

3. **`Stats.hpp`（459 行 → 3 个专注头文件）**：
   - `components/DamageType.hpp`（仅 `DamageType` 枚举与 `GetDamageTypeName`，几乎永不变更）
   - `components/StatModifiers.hpp`（`StatType`, `ModifierMode`, `ModifierSource`, `StatModifier`, `ModifierList`, `StatConversion*`）
   - `components/CombatStats.hpp`（`PrimaryStats`, `CombatStats`, `StatsDirty`, `TitanGripTrait`）

4. **`GPUData.hpp`（1,195 行）非渲染穿透清理**：
   - 通过 S4 拆除 `AttributePipeline.hpp -> GPUData.hpp` 并在 `LabelCacheComponent.hpp` / Game 层仅暴露最小 POD 渲染句柄头，将 `GPUData.hpp` 的波及面进一步压缩至纯渲染模块（~80 `.cpp`）。

---

## 4. 验收标准与量化验证矩阵

每个阶段（S1–S6）及每个 Wave 交付前必须采集**实测数据对比表**（使用纯 MSVC 工具链：`Measure-Command` + MSVC `/d2cgsummary` + `/Bt+` + `scripts/check_module_boundaries.py` + `ctest`），并记录测试与门禁证据：

| 验收指标 | 当前实测基线 | 手术完成目标 | 2026-12-19 Wave 1/基线实测 | 验证命令/方式 | 2026-12-19 Wave 3 T25 实测 |
|---|---:|---:|---|---|---|
| 零修改空跑构建（默认最快路径） | 10.71 s（首次采样）/ 8.36 s（T0 复测） | **< 1.2 s** | 热态 6 次 **1.013–1.027 s**（中位 1.024 s）达标；另有 1 次冷启动 1.79 s 波动 | `build.bat`（无参数默认：Ninja + MSVC + `NoMoreDay` + 增量缓存 Precheck） | 首轮 2.47 s；二次优化后热态 **0.98–1.16 s（最近 1.01 s）**达标，冷启动首测 1.81 s |
| 零修改空跑构建（带强制全量校验） | 10.71 s | **< 2.0 s** | `run_prechecks.py --force` **1.006 s** 达标（`build.bat ci` 含全量构建，不用于此项） | `build.bat ci` 或 `build.bat` 强制 `--force` Precheck | `run_prechecks.py --force` 1.26 s（目标 <2.0s 达标） |
| 单 `.cpp` 修改增量编链主程序 | 12.65 s（Ninja `SkillSystem.cpp`）/ 362.51 s（旧默认 VS ALL_BUILD） | **2 ~ 5 s**（Wave 1 典型 TU；重型 TU 随 Wave 3 头拆分复核） | `TilemapCollisionSystem.cpp` **4.04 s** 达标；`SkillSystem.cpp` **13.43 s**（单 TU 编译约 9.7s）重型 TU 阶段基线与风险已记录，最终在 T25 复核 | 修改 `SkillSystem.cpp` 或典型小文件 1 行后执行 `build.bat` | 首轮重型 `SkillSystem.cpp` 15.39 s；二次拆分后 **4.01 s** 达标（拆分后各 TU 均 <5s）；典型 `TilemapCollisionSystem.cpp` 4.90 s 达标 |
| 全量冷构建（RelWithDebInfo） | 371.76 s（726 targets） | Wave 1 阶段降幅 **≥ 25%**；T25 最终降幅 **≥ 45%** | Wave 1 **272.07 s**，降幅 **26.81%**，阶段门禁达标（2026-12-19 修订）；最终 ≥45% 目标保留至 Wave 3 验收 | 清空 `build-ninja/` 后 `Measure-Command { build.bat all }` | 首轮 **240.79 s**（35.23%）；二次优化后 **236.12 s**，降幅 **36.49%**，仍未达 ≥45%（≤204.47s） |
| 修改 `ItemFactory.hpp` 波及测试数 | 182 个测试 `.cpp` | **< 25 个测试 `.cpp`** | 未验证（Wave 3 T20–T24 未启动） | Ninja dry-run (`ninja -n`) 精确计数编译单元 | **20 个测试 `.cpp`**（<25 达标） |
| 修改 `SaveManager.hpp` 波及测试数 | 171 个测试 `.cpp` | **< 10 个测试 `.cpp`** | 未验证（Wave 3 T20–T24 未启动） | Ninja dry-run 精确计数 | 首轮 11；二次拆分 ProgressionSaveCodec 后 **9 个测试 `.cpp`**（<10 达标） |
| 修改 `SkillDefs` 局部专精结构波及 TU | 359 个 `.cpp` | **< 45 个 `.cpp`** | 未验证（Wave 3 T20–T24 未启动） | 传递闭包脚本 + Ninja dry-run | `BladeWardComponent.hpp` **17 TU（9 tests）**（<45 达标） |
| 单配置 `RelWithDebInfo` PCH 体积 | 10.7 GB（28 份，按基线 PowerShell `/1GB` 口径） | **< 0.6 GB（3 份）** | **3 份，624,492,544 B（0.582 GiB；严格十进制 0.624 GB）**；按基线 `/1GB` 口径达标，SI 口径超 0.6GB 风险已记录 | 统计 `build/` / `build-ninja/` 下 `*.pch` 总大小 | **3 份，624,492,544 B（0.582 GiB；严格十进制 0.624 GB）** |
| Engine 内部反向 include 数 | 3 处 | **0 处** | 3 处（Wave 2 未启动） | `python scripts/check_module_boundaries.py` | **0 处**（Schema 3.0 architecture=0） |
| 未声明跨模块 C++ include 边数 | 35 条 | **0 条** | 35 条（Wave 2 未启动） | Schema 3.0 边界守卫脚本 | **0 条**（Schema 3.0 undeclared=0） |
| 拆分后测试用例完整性 | 单体 4 exe 替换前 `NoMoreDayTests` 全部用例 | 4 exe `--list-test-cases` 并集与拆分前完全一致；所有 CTest 标签覆盖用例集合不变 | 4 exe 并集 **2061/2061**，missing=0 / extra=0；`ctest -N -L` unit 32 / integration 24 / performance 4 / ci 8 | `ctest -N -L <label>` 对比脚本 + 用例清单 diff | T25 `ctest` 标签 unit 32 / integration 24 / ci 8 全绿；4 exe 并集沿用 2061/2061 记录 |
| 既有门禁与测试回归 | 已知基线：`ParticleTrail` 性能失败；其余全绿 | **不新增失败，回归测试全绿**（既有基线失败单列） | 门禁脚本通过；VS/Ninja `ci` 8/8、`unit` 32/32、`integration` 24/24 绿；已修复 integration 夹具默认暴击/命中率导致的随机失败（B2-18 指定用例 100/100、事件路由指定用例 100/100、`integration` 24/24，17.27s）；`ParticleTrail` 为旧单体同样失败的既有基线，另行跟踪 | `check_core_candidate_contract.py`、`check_module_boundaries.py`、`ctest -L ci`、`ctest -L integration`、`ctest -L performance`（既有基线按需） | prechecks/边界/主契约 PASS；`ctest` unit 32/32、integration 24/24、ci 8/8；Save 专项 26/26（455 assertions）全绿；`ParticleTrail` 既有基线未复测 |


> **Wave 3 T25 验收结论（2026-12-19，最终关闭）**：全量构建与测试闭环通过；二次方案内优化后重型 TU 4.01s、SaveManager.hpp 测试波及 9、空跑热态约 1.01s 达标；最终冷构建 236.12s（降幅 36.49%）仍低于 ≥45% 目标，但用户已明确不再以性能数值作为阻塞、后续仅处理可能影响正常运行逻辑的问题。运行期逻辑只读审计未发现需修复缺陷、未修改源码；T25 按用户确认关闭并标记 `[x]`，最终结论 **提交**，详见 [Wave 3 验收审查报告](../reviews/2026-12-19-build-optimization-wave3-review.md)。
> **Wave 1 阶段门禁修订（2026-12-19，经用户确认）**：在 MSVC 工具链、PCH 零业务化、禁止 Unity Build 的约束下，Wave 1 阶段门禁修订为实测可达项：冷构建降幅 **≥25%**、典型单 TU 增量编链 **2~5s**、回归测试稳定；重型 TU 5s 目标与全量冷构建 **≥45%** 目标移至 Wave 3 T25 最终验收。`ParticleTrail` 既有性能失败作为已知基线单列跟踪，不计入“新增失败”，但不得据此宣称 100% 全绿。修订不降低最终目标，仅允许按计划进入 Wave 2/3 实施模块解耦与头文件拆分。

> 每 Wave 完成后必须执行一次回归：Ninja 与 VS Generator 两套生成器配置/编译通过；`ctest -L unit`、`ctest -L integration`（以及受影响模块标签）全绿；`scripts/check_module_boundaries.py` 通过；任何阶段若验收指标不达标，不得进入下一 Wave，必须先回退该阶段改动或调整方案并重新评审设计。

> **最终验证口径说明（2026-12-19）**：Wave 1/Wave 2 验收阶段已执行 Ninja 与 VS Generator 回归；Wave 3/T25 最终验证使用 Ninja 全量构建与测试，未在 T20–T25 后补跑 VS Generator 全量回归（已登记为非阻塞验证证据遗留，不影响运行期逻辑）。T0 临时用例清单未归档、T4 ccache 命中率/Uncacheable 基准未记录、T20 未建立改前存档黄金字节夹具（Build/Parse 实现与旧版一致且 roundtrip 专项通过）、T24 `LabelCacheComponent.hpp` 经 `RenderTypes.hpp` 间接引入 raylib/UI 模板、T13/T16 `BuffRegistry.cpp` 对 `engine/resource/BuffAssetRegistry.hpp` 的既有依赖，均记录为口径/证据遗留，按用户决定不再作为后续处理项。

---

## 5. 风险、回退与工程约束

1. **风险 1：`REUSE_FROM` PCH 编译选项不一致导致 CMake 配置报错或 MSVC C2855/C2859；或 PCH 体积不达预期**
   - 缓解：先抽象统一编译属性 `INTERFACE` target（严格独立于 `NoMoreDayTypes`），确保同一共享组内所有目标的宏、警告屏蔽、优化级别 100% 一致；先做 PCH spike 验证 `NoMoreDayEngineRenderCore` 共享组、`ResourceManager.cpp` 的 `SKIP_PRECOMPILE_HEADERS` 交互、无源码聚合目标移除 PCH 后的配置结果；分别在 VS Generator 与 Ninja Generator 双重验证配置与全量冷编；以单配置 PCH 总量 < 0.6 GB 作为硬指标，必要时扩大裁剪清单。
2. **风险 2：`NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE` 迁移至独立头文件引发 ADL 找不到重载或 json 类型缺失**
   - 缓解：`to_json`/`from_json` 必须定义在被序列化类型所在的同一命名空间（全局或 `NoMoreDay`）；移除组件头 json 依赖后显式补齐所有使用点 include，采用“脚本改写 + 全目标/测试编译驱动闭环”；运行全量存档/读档与 JSON 反序列化单元测试验证 100% 字节一致。
3. **风险 3：`NoMoreDayTests` 拆分后遗漏外部脚本、CTest 过滤语义变化或用例遗漏**
   - 缓解：保留聚合伪目标 `NoMoreDayTests`；CTest 全标签矩阵复用原有 doctest 过滤参数；拆分前后用例清单并集与 `ctest -N` 标签覆盖集合做自动 diff；遍历仓库内所有 `.py`/`.bat`/`.ps1`/`.yml` 对 `NoMoreDayTests` 的引用逐一更新并核查；接受 CTest 注册项约 ×4 与空 exe 启动开销，并在计划中验证可接受。
4. **风险 4：Hook 反转（`Skill → Combat`、`StatSourceContributor`、`AilmentResolutionHooks`）引入静态初始化/注册时序问题**
   - 缓解：严格遵守 S4“跨系统 Hook 契约统一约定”：显式注册（Game 初始化与 `TestSetupScope`），禁止静态构造注册；未注册返回确定性失败/空结果并可诊断；初始化后冻结、运行期只读并发安全；用全量 `unit` + `integration` + `combat` + `skill` 测试兜底。
5. **风险 5：S6 大规模头文件拆分改动面大（涉及数百文件 `#include` 改写）**
   - 缓解：S1–S5 完成后先做里程碑验收与基线固化，S6 编写 AST/符号级 Python 迁移脚本逐个超级头（先 `SkillDefs.hpp`，再 `Stats.hpp`，最后 `Common.hpp`）分批迁移，每批独立编译与测试验证、保持每批可单独回退。
6. **风险 6：`PUBLIC → PRIVATE` 收紧导致传递包含断裂或链接闭包缺失**
   - 缓解：每个子库调整与显式 include 补全在同一原子任务内完成，逐库编译验证（`NoMoreDay`/全部测试目标均需通过）；不跨子库合并提交；边界检查脚本在 S4 完成后再锁死 0 未声明 include。
7. **风险 7：Precheck 缓存陈旧或生成步骤并行竞态**
   - 缓解：生成步骤串行先行且不省略；缓存限定于只读检查，签名覆盖脚本内容、配置变量与生成产物哈希，缓存随构建目录存放并在 `clean`/`clean-all` 删除；`build.bat ci` 强制 `--force`；改动 precheck 脚本后自测“命中/失效/失败传递退出码”三种场景。
8. **风险 8：`/DEBUG:NONE` 下增量链接标志冲突、或 `NMD_TEST_DEBUG_INFO` 切换引发 PCH 失效**
   - 缓解：测试默认链接显式 `/DEBUG:NONE /INCREMENTAL:NO`；`NMD_TEST_DEBUG_INFO=ON` 时切换为 `/Z7 /DEBUG:FASTLINK /INCREMENTAL` 并验证 4 个测试 exe 可断点调试；在构建输出提示切换会重建测试 PCH。
9. **风险 9：`ccache` 放宽 sloppiness 导致缓存错误对象**
   - 缓解：仅允许 `pch_defines`，禁止时间戳类 sloppiness；命中率门禁 < 75% 时默认关闭 `NMD_ENABLE_COMPILER_CACHE`，保留手动开关。
10. **风险 10：Application 层承接 `SkillShopService` 编排后测试/脚本 include 路径与调用点遗漏**
    - 缓解：迁移时用 `rg "SkillShopService|RefundDuplicateSkillScroll"` 全仓列出调用点并同步 include 路径；保持行为等价，补充技能购买/重复卷轴返还的单元或集成回归测试；`grep` 确认 `systems/skill` 与 `systems/item` 互不 include。

---

## 6. 已锁定的 12 项架构决策与波次路线图

以下 12 项架构取舍已于 2026-12-18/19 由用户拍板锁定，并完整固化于本设计文档及配套实施计划 [2026-12-18-surgical-build-and-modularity-optimization-plan.md](../plans/2026-12-18-surgical-build-and-modularity-optimization-plan.md)：

| # | 决策议题 | 锁定结论 | 当前状态 / 约束 |
|---|---|---|---|
| 1 | **执行节奏与实施时机** | 采用 **Wave 1（S1+S2+S3：MSVC 编译/链接/PCH + 测试拆分 + Ninja/Precheck）→ Wave 2（S4+S5：35 条跨模块拆环 + DAG 门禁 3.0）→ Wave 3（S6：JSON 序列化剥离 + 三大超级头文件拆分）** 三波次渐进验收路线 | 用户已启动（2026-12-19）；Wave 1 T0–T8 已落地，T9 首轮未达原门禁后按用户确认修订门禁通过并进入 Wave 2/3；T10–T24 已落地；T25 二次优化后重型 4.01s、SaveManager 9、空跑约 1.01s 达标，冷构建 236.12s（36.49%）未达 45% 但经用户确认不再作为阻塞；运行期逻辑只读审计无缺陷，T25 已关闭 `[x]`，最终结论“提交” |
| 2 | **`build.bat` 无参数默认路径** | 无参数运行 `build.bat` **默认直走最快增量编译路径**：优先 **Ninja + MSVC (`build-ninja/`)** + 仅编主程序 **`NoMoreDay`** + 增量缓存并行 Precheck；缺 `ninja.exe` 时自动回退 VS Generator；通过 `unit` / `test` / `all` / `ci` / `vs` 等参数按需扩展 | 同步保留全部既有参数语义，并修复 `combat_release_gate.py` 的 `--build-dir` 透传 |
| 3 | **主程序 `RelWithDebInfo` PDB 模式** | 默认采用 **`/DEBUG:FASTLINK /INCREMENTAL`**（单文件增量链接 1~3s，本机 VS/WinDbg 正常断点调试）；需要完整可迁移 PDB（Tracy / WinDbg / 崩溃归档）时显式传 `-DNMD_FULL_PDB=ON` 或 `build.bat fullpdb` | 需先剥离 `CMakeLists.txt` 全局 `/Z7` 与 `/FS` 泄露，改由目标级精确控制 |
| 4 | **S6 超级头文件迁移策略** | **直接拆分**：对 `SkillDefs.hpp`、`Stats.hpp`、`Common.hpp` 使用自动化符号映射脚本一次性改写全仓 `#include` 至新细粒度头并**直接删除旧聚合头**（不保留过渡转发头） | 按 `SkillDefs.hpp` → `Stats.hpp` → `Common.hpp` 三批次顺序独立编译回归验证 |
| 5 | **测试拆分与 CTest 路由（D1-A）** | 按源目录拆 4 个测试 exe；**每条既有 CTest 标签/命令注册到全部 4 个 exe**，保留原 doctest 过滤参数与 LABELS，空 exe 快速返回 | `ctest -L` 语义 100% 不变；注册项约 ×4；以用例清单并集等价性验证 |
| 6 | **纯常量/枚举/POD 契约层级（D2-A）** | 纯常量、枚举、POD 契约（`CombatConstants.hpp`、`CombatEventTypes.hpp`、`DamagePipelineTypes.hpp`、`AilmentApplyRequest` 等）下沉 **L0 `src/game/foundation/contracts/`**，归 `NoMoreDayGameContractsCore`（明确属 L0）；跨系统行为 Hook（`NoMoreDayGameContracts`）留 L1 | 对应更新 S4/S5 分层图和边界门禁规则 |
| 7 | **MDIRenderer 反链解耦（D3-A）** | 在 RenderCore 定义轻量接口（如 `IMDIResourceAccess`）/句柄参数，由 Resource 或 Systems 注入实现，`MDIRenderer.{hpp,cpp}` 不再 include `ResourceManager.hpp` | 同步调整 RenderCore/Resource/Systems 的 CMake 与 include |
| 8 | **AttributePipeline 编排归属（D4-B）** | `AttributePipeline` 保留 `foundation/stats/`（纯数据/实体状态），抽出 `StatSourceContributor` 注册表/Hook（L1 Contracts），Modifier/Skill 等上层显式注册贡献器 | 消除 foundation 对 `systems/*` 的 include；Stats 仅依赖 L0/L1 |
| 9 | **共享 POD 结构体下沉（D5-A）** | `ModifierContext` 等纯 POD 共享结构体下沉到 `src/game/foundation/components/` | 同步更新 `DynamicStatWatchComponent.hpp`/`EntityModifierRuntimeComponent.hpp` 等引用 Include |
| 10 | **PortalSystem/World 与 Scene/Persistence 解耦（D6-A）** | `PortalSystem`/World 写入 ECS 请求组件 `PendingSceneTransition`、`PendingSaveRequest`（L0），由 `application/states`（`GameplayState`/`SceneManager`/`SaveManager`）消费 | World 完全不知道 Scene/Persistence，移除 `world` 对 `NoMoreDayGamePersistence` 的 PUBLIC 链接 |
| 11 | **Skill ↔ Item 归属（D7-B）** | 将商店/技能解锁编排 `SkillShopService` 上移至 Application 层；`RefundDuplicateSkillScroll` 的 Item 内部返还逻辑作为 Item helper 供 `InventorySystem::useItem` 使用；**Skill 与 Item 互不依赖** | 同步更新调用点、include 路径、CMake 链接与回归测试 |
| 12 | **配套实施计划文档** | 与设计同步产出完整 `docs/plans/2026-12-18-surgical-build-and-modularity-optimization-plan.md`（5 个章节：实施思路/伪代码引导/原子任务/测试方法/验证任务完成） | 计划覆盖 Wave 1–3 与基线采集任务 T0；T0–T25 已全部回填完成记录，T25 已按用户确认收口为 `[x]`，最终结论“提交” |
