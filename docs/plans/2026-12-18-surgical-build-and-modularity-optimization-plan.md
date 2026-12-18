# 手术级编译速度与模块独立性重构实施计划

- 日期：2026-12-19
- 状态：待启动（设计已定稿，12 项决策已锁定；**当前暂不进入实施**，等待用户显式启动指令）
- 对应设计：[2026-12-18-surgical-build-and-modularity-optimization-design.md](../designs/2026-12-18-surgical-build-and-modularity-optimization-design.md)
- 依据流程：`docs/workflows/planning.md`
- 执行范围：T0 基线采集 + Wave 1（S1/S2/S3）+ Wave 2（S4/S5）+ Wave 3（S6）
- 硬约束：纯 MSVC 工具链，不引入 Unity/Jumbo Build，不改变运行时语义/组件布局/存档格式/GPU ABI，不创建 worktree，不修改无关内容，中文注释、英文标识符/日志。

---

## 1. 实施思路与原理

### 1.1 总体路线

采用三波次渐进交付，每一波可独立编译与回归，未通过验收门禁不得进入下一波：

1. **Wave 1（S1 + S2 + S3）——构建与测试止血**：
   - S1 把全局 `/Z7` + `/FS` 从 CMake 根配置剥离，改为按目标类别/配置分发；主程序默认 `/DEBUG:FASTLINK /INCREMENTAL`，测试默认无调试信息且链接 `/DEBUG:NONE /INCREMENTAL:NO`；PCH 内容去重（移除 xsimd/taskflow/低频 STL），并通过统一 `INTERFACE` 选项库 + `REUSE_FROM` 将 28 份目标级 PCH 合并为 Engine/Game/Test 三组各 1 份；同时删除无源码聚合目标（`NoMoreDayEngine`、`NoMoreDayGame`）上的 PCH 配置。
   - S2 先把 `tests/TestCommon.hpp` 的业务头依赖降为零，下沉到 `NoMoreDayTestSupport`，并同步处理 `tests/SkillKeyNodeMatrixTestHelpers.hpp` 与 34 个仅需 doctest 的测试；再按目录把单体 `NoMoreDayTests` 拆成 Unit/Integration/Tech/Perf 四个 exe。CTest 路由采用“按目录拆 exe + 每条既有命令注册到全部 4 个 exe”的矩阵方式：保留原 doctest 过滤参数与 LABELS，某 exe 无匹配用例时快速退出，从而保证 `ctest -L` 语义 100% 不变；同步更新 5 个自动化脚本、IPO 目标列表并保留聚合伪目标。
   - S3 改造 `build.bat`：无参数默认走 Ninja + MSVC、`build-ninja/`、仅构建 `NoMoreDay`、并行增量 Precheck；新增 `scripts/run_prechecks.py`，将有写副作用的生成步骤串行前置，其余只读检查在单进程内并行（11 项），并以随 `!BUILD_DIR!` 存放的指纹缓存加速（签名覆盖输入 mtime/size、脚本内容哈希、配置变量与生成产物哈希）。同步修复 `combat_release_gate.py` 的 `--build-dir` 透传并优化两个慢脚本。
2. **Wave 2（S4 + S5）——模块拆环与边界固化**：
   - S4 按 6 组手术清零 Game/Engine 跨模块隐式 include 与反向依赖：Engine 用接口注入解耦 `MDIRenderer → ResourceManager`、迁移 `GPUHardwareValidationGate`、抽取粒子发射只读句柄；Game 用 L1 Hook 契约（`DamageResolutionHooks` / `AilmentResolutionHooks` / `StatSourceContributor`）打破 `Skill ↔ Combat` 与 `Foundation → Systems`，用 L0 `foundation/contracts/` 承载纯常量/枚举/POD（`ContractsCore` 归 L0），用 `foundation/components/` 承载共享 POD（`ModifierContext`、`EnemyConstants`、`PendingSceneTransition`、`PendingSaveRequest` 等），用 ECS 请求组件解耦 `World → Scene/Persistence`，用 Application 层服务承接 `SkillShopService` 编排以切断 `Skill ↔ Item`；`SkillBehaviors` 收敛为纯叶节点。
   - S5 收紧 CMake 可见性（Game 子库精确链接 Engine 子库、内部依赖默认 `PRIVATE`、补齐显式 include），并将 `scripts/check_module_boundaries.py` 升级到 Schema 3.0，加入“未声明跨目标 include”与“Game 5 层 DAG + Engine 4 级 DAG + Skill/Item 互斥 + SkillBehaviors 叶节点”硬门禁，过渡期 baseline 单调递减、S4 完成后锁死为 0。
3. **Wave 3（S6）——爆炸半径压缩**：
   - 将 14 个基础组件头的 `<nlohmann/json.hpp>` 与 `NLOHMANN_*` 宏剥离至 `src/game/foundation/serialization/` 下的域级适配器头，保持 ADL 重载位于类型同一命名空间、JSON 字节等价；随后按 `SkillDefs.hpp` → `Stats.hpp` → `Common.hpp` 顺序直接拆分并删除旧聚合头，每批用符号映射脚本改写全仓 include 后以“编译驱动闭环”修复缺失 include，最后收敛 `GPUData.hpp` 影响面。

### 1.2 系统边界与数据流

- **分层边界（Game）**：L0 Foundation（Data/Utils/Physics/UiShared/`ContractsCore`（纯常量/枚举/POD，`foundation/contracts/`）/共享组件与请求组件）← L1 Contracts（`NoMoreDayGameContracts` 行为 Hook）← L2 Domain Services（Modifier/Item/World/Ai/Vfx/Skill/SkillBehaviors/Stats/Combat/Nemesis）← L3 Application（Persistence/Scene/Render/Ui/Input/`SkillShopService`）← L4 States。
- **Hook 数据流**：Combat/Skill/Modifier 等实现方在 Game 初始化与测试 setup 阶段显式注册函数表 → `AttributePipeline` / Skill 调用点从 Hook 表读取 → 未注册时返回空贡献或失败并给可诊断日志/断言 → 初始化后表冻结只读、运行期无锁并发读。
- **请求组件数据流**：World/PortalSystem 写 ECS 请求组件（`PendingSceneTransition`/`PendingSaveRequest`）→ `GameplayState` 等 states 消费并调用 `SceneManager`/`SaveManager`；World 不直接依赖 Application。
- **技能商店数据流**：UI 命令 → Application 层 `SkillShopService` 校验训练师距离/会话/金币/是否已拥有 → 扣款/授予持久技能；Item 内 `InventorySystem::useItem` 处理重复卷轴时调用 Item 内部退款 helper；Skill 与 Item 目标互不 include。
- **CMake 依赖可见性**：子库头文件所需依赖用 `PUBLIC`，仅 `.cpp` 所需用 `PRIVATE`；收紧可见性时同任务补齐显式 include，以全目标编译通过为依据；顶层 `NoMoreDayGame` 保留 `PUBLIC NoMoreDayEngine` 满足 `LAYER_LINK_EDGES`。
- **构建缓存边界**：PCH 共享组内所有目标编译宏/选项完全一致；Precheck 缓存按构建目录隔离、生成步骤先行且不省略，缓存仅用于只读检查；ccache sloppiness 仅允许必要项。

### 1.3 实施顺序理由

- 先改构建/测试（Wave 1），可以立刻缩短后续 Wave 2/3 大范围重构的编译验证周期，并拿到 T0 基线用于量化归因。
- Wave 2 先拆环与收紧可见性，再在 Wave 3 拆分超级头文件，避免头文件重命名/迁移与 CMake 边界重构相互干扰导致定位困难。
- 每个原子任务保持可单独编译、可回退；每波结束生成实测对比表与回归证据。

---

## 2. 伪代码 / 接口草图

> 以下为关键逻辑骨架与接口草图，仅用于引导实现，不是完整可编译代码。

### 2.1 CMake 编译选项与 PCH 分组

```cmake
# 顶层：移除全局 /Z7 与 /FS（ENABLE_ASAN 保留 /Zi /FS）
add_library(NoMoreDayCommonCompileOptions INTERFACE)
target_compile_options(NoMoreDayCommonCompileOptions INTERFACE
    ...统一宏/警告/优化选项...)
target_compile_definitions(NoMoreDayCommonCompileOptions INTERFACE
    GRAPHICS_API_OPENGL_43 WIN32_LEAN_AND_MEAN ...)

# 目标级调试标志分发（示意）
target_compile_options(t PRIVATE
    $<$<CONFIG:RelWithDebInfo>:/Z7>  # src 库与主程序
)
# 测试 exe 默认：
#   compile: 无 /Z7；link: /DEBUG:NONE /INCREMENTAL:NO
#   NMD_TEST_DEBUG_INFO=ON: compile /Z7；link /DEBUG:FASTLINK /INCREMENTAL

# PCH 共享组
target_precompile_headers(NoMoreDayEngineRenderCore PRIVATE ${CMAKE_SOURCE_DIR}/src/pch.hpp)
foreach(t NoMoreDayEngineResource NoMoreDayEnginePasses NoMoreDayEngineSystems NoMoreDayApp)
  target_precompile_headers(${t} REUSE_FROM NoMoreDayEngineRenderCore)
endforeach()
# 从 NoMoreDayEngine / NoMoreDayGame 聚合目标移除 PCH

add_library(NoMoreDayGamePch STATIC anchor.cpp)
target_precompile_headers(NoMoreDayGamePch PRIVATE ${CMAKE_SOURCE_DIR}/src/game/pch.hpp)
# 20 个 Game 子库 + SkillBehaviors: REUSE_FROM NoMoreDayGamePch

add_library(NoMoreDayTestPch STATIC anchor.cpp)
target_precompile_headers(NoMoreDayTestPch PRIVATE tests/test_pch.hpp)
# TestSupport 与 4 个测试 exe: REUSE_FROM NoMoreDayTestPch
# ResourceManager.cpp: SKIP_PRECOMPILE_HEADERS ON（与 REUSE_FROM 的兼容性由 spike 验证）
```

### 2.2 CTest 测试拆分与全标签矩阵路由

```python
# scripts/test_ctest_matrix_common.cmake 或测试 CMake 辅助函数（示意）
TEST_EXES = [NoMoreDayTests_Unit, NoMoreDayTests_Integration, NoMoreDayTests_Tech, NoMoreDayTests_Perf]
CTEST_COMMANDS = [
  # (name, doctest_args, labels) 与拆分前逐条一一对应，参数原样保留
  ("nmd.tests.ci.nonperf", "--test-case-exclude=*Performance*,*GPU-Diagnostic*", "ci;nonperf"),
  ("nmd.tests.unit", "--test-case=[Unit]*", "ci;nonperf;unit"),
  ("nmd.tests.integration", "--test-case=[Integration]*", "ci;nonperf;integration"),
  ("nmd.tests.performance", "--test-case=*Performance*", "performance"),
  # ... module-gate / gpu / contract / diagnostic 全部保持原参数与标签
]
foreach((name, args, labels) in CTEST_COMMANDS):
  foreach(exe in TEST_EXES):
    add_test(NAME "${name}/${exe}" COMMAND ${exe} ${args})
    set_tests_properties("${name}/${exe}" PROPERTIES LABELS "${labels}")
# 伪目标 NoMoreDayTests:
add_custom_target(NoMoreDayTests DEPENDS NoMoreDayTests_Unit NoMoreDayTests_Integration
                  NoMoreDayTests_Tech [NoMoreDayTests_Perf if NMD_BUILD_PERF_TESTS])
```

验证逻辑：拆分前导出的用例清单 `old_cases` 与拆分后四 exe 的 `--list-test-cases` 并集 `union(new_cases)` 必须逐项相等；对每个 `ctest -L <label>` 解析匹配到的 doctest 用例集合，拆分前后必须相等。

### 2.3 Precheck 统一入口与缓存

```python
# scripts/run_prechecks.py（逻辑骨架）
GENERATORS = [generate_gpu_abi, gen_modifier_runtime_ensure]   # 串行、不缓存/校验产物哈希
READONLY_CHECKS = [legacy_check, module_boundaries, no_manual_abi, validate_json,
                   monster_modifier_check, dispatch_check, skill_spec_modifiers,
                   skill_schema_check, gen_modifier_runtime_check, ... ]  # 共 11 项清单全量对齐

for g in GENERATORS:
    run_sync_or_fail(g)

cache_path = BUILD_DIR / ".precheck_cache.json"
cache = load(cache_path) if not args.force else {}
with ThreadPoolExecutor() as pool:
    futures = {check.name: pool.submit(run_check, check) for check in READONLY_CHECKS}
for name, fut in futures.items():
    sig = hash(inputs_mtime_size(check) + script_content_hash(check)
               + relevant_config_vars + generated_output_hashes)
    if not args.force and cache.get(name) == sig and check passed:
        print("[CACHE HIT]", name); continue
    ok, output = fut.result()
    if ok: cache[name] = sig
    else: errors.append(name)
save(cache_path, cache)
return 1 if errors else 0
```

`build.bat` 集成：每次传 `--build-dir !BUILD_DIR!`，`ci`/`gate`/`combat-gate` 强制 `--force`；`clean`/`clean-all` 删除 `<BUILD_DIR>/.precheck_cache.json`；修正 `build.bat:693` 的 `--build-dir build` 为 `!BUILD_DIR!`。

### 2.4 Hook 契约草图（L0 POD + L1 Hook）

```cpp
// L0: src/game/foundation/contracts/AilmentApplyRequest.hpp
struct AilmentApplyRequest { /* 纯 POD 字段，不含业务实现依赖 */ };

// L1: NoMoreDayGameContracts/AilmentContract.hpp
struct AilmentResolutionHooks {
  using ApplyFn = bool (*)(entt::registry&, const AilmentApplyRequest&);
  static void Register(ApplyFn fn);   // 仅在初始化/setup 阶段调用
  static void Reset();                // 测试隔离
  static bool Apply(entt::registry&, const AilmentApplyRequest&); // 未注册返回 false
};

// L1: StatSourceContributor 注册表（同一模式）
// 注册由 Modifier/Skill 等 L2 系统在 Game 初始化与 TestSetupScope 中显式完成；
// 表在初始化后只读，未注册时返回空贡献，Debug 下给一次性断言/警告。
```

### 2.5 World 请求组件与 Shop 归属

```cpp
// L0 foundation/components/WorldRequests.hpp（示意）
struct PendingSceneTransition { /* 目标场景/入口参数 */ };
struct PendingSaveRequest { /* 触发原因 */ };
// World/PortalSystem: registry.emplace_or_replace<PendingSceneTransition>(...)
// GameplayState: 消费请求并调用 SceneManager / SaveManager

// L3 Application: src/game/application/services/SkillShopService.{hpp,cpp}
// - 迁移原 systems/skill/SkillShopService 的训练师校验/购买编排
// L2 Item 内部 helper: 供 InventorySystem::useItem 的重复卷轴退款逻辑调用
// 断言/门禁：systems/skill 与 systems/item 互相零 include、零链接依赖
```

### 2.6 序列化适配器与超级头拆分脚本

```python
# scripts/split_super_headers.py（逻辑骨架，每批运行）
mapping = parse_symbol_map(batch_spec)        # 旧头符号 -> 新细粒度头
for file in all_src_and_test_cpp_hpp:
    rewrite_includes(file, old_header, mapping)
delete_old_aggregate_header(old_header)       # 直接删除，不留转发头
# 之后进入编译驱动闭环：
while build_all_targets_and_tests() has errors:
    fix_missing_explicit_includes_and_dependencies()
# 验收：受影响 .cpp 数量、全量构建、ctest 回归、序列化 roundtrip 测试
```

---

## 3. 原子任务拆分

> 状态标记：`[ ]` 未开始、`[~]` 进行中、`[x]` 已完成。依赖按编号列出，同一 Wave 内未特别说明的任务按顺序执行，禁止并发编译/测试互相干扰。

### Wave 0：基线与前置 spike

- [ ] **T0 基线采集与 PCH/构建 spike**（依赖：无）
  - 记录当前干净工作区基线：无修改 `build.bat` 耗时、单 `.cpp`（如 `SkillSystem.cpp` 加注释）增量编链耗时、清空目录后 `RelWithDebInfo` 全量冷构建耗时、单配置 `build/` PCH 总数/总量、`.obj`/`.lib`/`.pdb` 体积、`ccache -s`。
  - 导出拆分前 `NoMoreDayTests.exe --list-test-cases` 清单与 `ctest -N` 各标签匹配用例集合作为对照基线（存文档/构建证据目录，不放仓库根）。
  - Spike 验证：CMake 4.2 + Ninja/MSVC 下 `REUSE_FROM` 与 `ResourceManager.cpp` `SKIP_PRECOMPILE_HEADERS` 组合行为；PCH 瘦身单份体积预估；`/DEBUG:FASTLINK /INCREMENTAL` 与 `/DEBUG:NONE /INCREMENTAL:NO` 的实际链接输出。
  - 将实测基线回填设计文档第 1.1/4 节占位项。

### Wave 1（S1 + S2 + S3）

- [ ] **T1 S1-1 调试信息与链接器策略分级**（依赖：T0）
  - 移除 `CMakeLists.txt:99-100` 全局 `/Z7`/`/FS` 与 `:140-141` RelWithDebInfo 硬编码 `/Z7`（`ENABLE_ASAN` 分支保留 `/Zi /FS`）；确认 RelWithDebInfo 不泄露 `/GL`。
  - 实施目标级选项：src 库与主程序 RelWithDebInfo `/Z7` + `/DEBUG:FASTLINK /INCREMENTAL`；`NMD_FULL_PDB=ON` 时 `/DEBUG:FULL /INCREMENTAL:NO /OPT:REF`；测试 exe 默认无 `/Z7` + `/DEBUG:NONE /INCREMENTAL:NO`；`NMD_TEST_DEBUG_INFO=ON` 时 `/Z7` + `/DEBUG:FASTLINK /INCREMENTAL`；`build.bat fullpdb`/`testdebug` 入口接通。
  - 验证：VS 与 Ninja 配置成功；主程序与测试链接无 LNK4075/LNK1140；`NMD_TEST_DEBUG_INFO` 切换可断点调试测试 exe。
- [ ] **T2 S1-2 PCH 瘦身与统一编译选项接口**（依赖：T1）
  - 清理 `src/pch.hpp`、`src/game/pch.hpp` 中 xsimd/taskflow/低频 STL 头，按编译错误补齐显式 include。
  - 新建公共 `INTERFACE` 选项目标 `NoMoreDayCommonCompileOptions`（不挂 `NoMoreDayTypes`），统一共享组宏/选项；删除 `NoMoreDayEngine`/`NoMoreDayGame` 聚合目标上的无效 PCH。
  - 验证：全目标编译通过，PCH 内容体积明显下降（进入 T3 统一量化）。
- [ ] **T3 S1-3 三组 `REUSE_FROM` PCH 共享**（依赖：T2）
  - 建立 Engine/App 共享组（宿主 `NoMoreDayEngineRenderCore`）、Game 共享组（锚点 `NoMoreDayGamePch`）、Test 共享组（`NoMoreDayTestPch` + `test_pch.hpp`），全部相关目标 `REUSE_FROM`；处理 `ResourceManager.cpp` skip 兼容性（若不可行则按 T0 spike 方案调整并记录）。
  - 验证：Ninja 与 VS Generator 冷构建均成功；`build/`/`build-ninja/` 中 PCH 数量为 3 份且总量 < 0.6 GB（记实测值）；若单份体积或总量不达标，扩大 PCH 裁剪清单直至达标。
- [ ] **T4 S1-4 ccache 配置与命中率门禁**（依赖：T1）
  - Ninja 模式下设置 `CCACHE_PCH_EXTSUM=true`，`CCACHE_SLOPPINESS` 仅允许 `pch_defines`（禁用 `time_macros`/`include_file_mtime`/`include_file_ctime`）；接通 `NMD_ENABLE_COMPILER_CACHE` 默认策略逻辑。
  - 清空 ccache 后做两轮冷/热构建基准：命中率 ≥75% 保持 Ninja 默认启用，否则默认 OFF 并记录数据；确认 `ccache -s` 中 Uncacheable 显著下降。
- [ ] **T5 S2-1 TestCommon 解耦**（依赖：T0）
  - 新建 `tests/TestCommon.cpp` 与 `NoMoreDayTestSupport`，下沉 `ReloadModifierRuntimeFromAsset`/`ModifierRuntimeRestoreGuard`/`LoggerScope`/`TestSetupScope`；`TestCommon.hpp` 仅留 doctest/基础 STL/声明，移除 10 个业务头（含 `SaveManager.hpp` 死包含）。
  - 处理 34 个未使用 scope 的测试 `.cpp` 改为最小 include；同步 `tests/SkillKeyNodeMatrixTestHelpers.hpp` 及其 10 个引用测试；编译驱动循环补齐缺失 include，直至测试目标编译通过。
  - 验证：`rg "SaveManager.hpp" tests/TestCommon.hpp` 为空；4 个测试目标（T6 后）或现单体构建通过；相关测试全绿。
- [ ] **T6 S2-2 拆分为 4 个测试可执行目标 + CTest 全标签矩阵**（依赖：T3、T5）
  - 新建 `NoMoreDayTests_Unit/Integration/Tech/Perf`（按目录收录，共享 `TestMain.cpp`，输出 `bin/`），链接闭包按设计表并实测补齐；`NMD_BUILD_PERF_TESTS` 开关可选排除 Perf；保留聚合伪目标 `NoMoreDayTests`。
  - 全部既有 CTest 命令按“每条命令 × 4 exe、原过滤参数、原 LABELS、带 exe 后缀名称”注册；核对 `ctest -N` 各 label 覆盖用例集合与 T0 基线一致；4 exe 的 `--list-test-cases` 并集与旧清单一致。
  - 更新 5 个调用 `NoMoreDayTests.exe` 的脚本（v3_release_gate.py、v3_stability_stress.py、verify_release_lto.py、perf/run_deterministic_p95_baseline.py、perf/run_long_stability.py）与 `CMakeLists.txt` 3 处引用；更新 `_NMD_IPO_REQUIRED_TARGETS`（移除伪目标，加入真实 exe 目标与 `NoMoreDayTestSupport`），以 `rg` 复查无遗漏旧路径。
  - 验证：`ctest -L unit`、`-L integration`、`-L performance`、`-L ci` 结果与拆分前等价；全部测试 exe 可独立运行与调试（`testdebug`）；无 LNK1140。
- [ ] **T7 S3-1 `build.bat` Ninja 默认路径与参数矩阵**（依赖：T1、T6）
  - 无参数默认选择 Ninja + `build-ninja/` + `NoMoreDay`，缺 `ninja.exe` 自动回退 VS `build/` 并警告；实现 `unit`/`test`/`all`/`ci`/`vs`/`fullpdb`/`testdebug`/`gate`/`combat-gate` 矩阵与既有兼容参数语义。
  - 移除 Ninja 下 `/MP` 与双重并行；生成/刷新根 `compile_commands.json`；`gate`/`combat-gate` 自动升级 all，修复 `build.bat:693` 硬编码 `--build-dir build` 透传 `--build-dir !BUILD_DIR!`。
  - 验证：各矩阵命令 dry-run/实跑通过；无修改空跑 `< 1.2s`、单 `.cpp` 修改编链 `2~5s`（在 W1 验收统一测量）。
- [ ] **T8 S3-2 Precheck 引擎与慢脚本优化**（依赖：T7）
  - 新建 `scripts/run_prechecks.py`：串行生成步骤（generate_gpu_abi.py、gen_modifier_runtime.py --ensure）前置且不省略；其余 11 项检查在单进程并行执行；缓存存放 `<BUILD_DIR>/.precheck_cache.json`，签名含输入 `(mtime_ns,size)`、脚本内容哈希、配置变量、生成产物存在性/哈希；支持 `--force` 与失败聚合非零退出；`clean`/`clean-all` 清理缓存。
  - 优化 `check_legacy_reintroduction.py`（合并单遍预编译正则）与 `gen_skill_mechanics_schema.py`（子串过滤跳过 strip_comments 状态机），保持检查结果与旧脚本一致。
  - 验证：11 项清单与旧 `build.bat` 完全一致；缓存命中/输入变更失效/生成输出变更失效/`--force`/失败退出码五类场景自测通过；无修改 precheck 总耗时 `< 0.8s`。
- [ ] **T9 Wave 1 验收**（依赖：T1–T8）
  - 采集实测对比表（无修改空跑、单 `.cpp` 增量、全量冷构建、PCH 数量/体积、测试拆分完整性、ccache 命中率）；执行 `ctest -L ci`、`-L integration`、边界脚本与门禁回归（Ninja + VS 双生成器编译）；全部达标后进入 Wave 2。

### Wave 2（S4 + S5）

- [ ] **T10 S4-A Engine 反向 include 清零**（依赖：T9）
  - RenderCore 定义 `IMDIResourceAccess`/句柄访问接口，Resource/Systems 注入给 `MDIRenderer`，移除 `MDIRenderer.{hpp,cpp}` 对 `ResourceManager.hpp` 依赖；将 `GPUHardwareValidationGate.{cpp,Internal.hpp}` 编译归属迁至 `NoMoreDayEngineSystems`；抽取粒子发射只读视图/句柄至 `RenderContext` 供 `RadianceCascadesPass` 使用，移除对 `GPUParticleSystem.hpp` 的直接 include。
  - 验证：`rg`/边界脚本确认 Engine 内部 0 反向 include；Engine 目标编译通过。
- [ ] **T11 S4-B Hook 契约基础设施与 Skill→Combat 清零**（依赖：T10）
  - 新建 L0 `src/game/foundation/contracts/`，将纯常量/枚举/POD（`CombatConstants.hpp`、`CombatEventTypes.hpp`、`DamagePipelineTypes.hpp`、`AilmentApplyRequest` 等）迁入并归 `NoMoreDayGameContractsCore`（L0）；
  - 在 `NoMoreDayGameContracts`（L1）实现统一 Hook 约定与 `AilmentResolutionHooks`（含显式 `Register`/`Reset`、未注册确定性失败/空结果与 Debug 警告、初始化后只读并发安全）；`Combat` 初始化注册 `AilmentEngine`；将 9 处 `AilmentEngine.hpp` 与 6 处 Combat 直调收口至 Hook/POD 契约；同步 `TestSetupScope` 注册与测试隔离。
  - 验证：`NoMoreDayGameSkill → NoMoreDayGameCombat` 依赖为 0；新增未注册 Hook 行为单测（返回失败/空结果、不崩溃）通过；相关 skill/combat 测试全绿。
- [ ] **T12 S4-C SkillBehaviors 归属收敛**（依赖：T11）
  - `SkillBehaviorBase.hpp`、`SkillBehaviorRegistry.hpp` 提升至 `src/game/systems/skill/`；跨系统纯状态/常量（`BeamChannelShared`、`SevenStarSlashConstants`、`SwordArrayShared`、`BladeWardRuntime`、`BloodSea` 状态等）下沉 `src/game/foundation/components/skill/`；`SkillSystem.cpp` 具体行为直调改为经 `SkillBehaviorRegistry` 分发。
  - 验证：除 `SkillBehaviors` 内部与其自身链接关系外，全仓零 `include` `systems/skill/behaviors/*`；相关测试全绿。
- [ ] **T13 S4-D Foundation 倒挂清理**（依赖：T11）
  - 删除 `ItemComponent.hpp -> LootTable.hpp` 死 include；断开 `AttributePipeline.hpp -> GPUData.hpp`（轻量常量/句柄或 cpp/上层适配）；
  - 实施 `StatSourceContributor` Hook（L1）：`AttributePipeline.cpp` 不再 include `systems/modifier/*`、`systems/skill/*`、`systems/combat/*`，改为由 Modifier/Skill 等显式注册贡献器；`NoMoreDayGameStats` 仅依赖 L0/L1；
  - `ModifierContext` 等 POD 下沉 `foundation/components/`；`EnemyConstants.hpp` 下沉 `foundation/components/`；`CombatEvents.hpp` 拆出 `CombatEventTypes.hpp` 下沉 `foundation/contracts/`；`CombatConstants.hpp` 下沉 `foundation/contracts/`；补齐 `NoMoreDayGameData PRIVATE NoMoreDayEngineResource`（BuffRegistry 相关）。
  - 验证：`foundation` 对 `systems/*`/`engine/*` 的反向 include 为 0；`AttributePipeline` 数值回归测试（属性汇总快照/既有单测/集成测试）与旧行为一致。
- [ ] **T14 S4-E Systems→Application 解耦**（依赖：T11）
  - `PortalSystem` 改为写 `PendingSceneTransition` / `PendingSaveRequest` 请求组件（L0 `foundation/components/`）；`application/states` 消费并调用 `SceneManager`/`SaveManager`；移除 `systems/world/CMakeLists.txt` 的 `PUBLIC NoMoreDayGamePersistence`。
  - `LevelManager` 移除渲染器持有/直控，`AirWallRenderer` 单向只读观测脏标记；`CombatSystem.cpp` 场景查询改为 `WorldState`/`ActiveSceneContext`（L0 组件/上下文）。
  - 验证：`systems/world` 与 `systems/combat` 对 `application/*` include 为 0；场景切换/存档/空气墙/战斗场景状态相关测试全绿。
- [ ] **T15 S4-F Skill ↔ Item 拆环（D7-B）**（依赖：T11）
  - `SkillShopService` 迁移至 Application 层（`src/game/application/services/`，并入合适 Application 目标/新轻量应用服务目标），保留购买/距离/会话/金币/已拥有校验行为；`GameUiCommandHandler_SkillShop.cpp` 与测试同步更新 include/命名空间路径；
  - 将 `RefundDuplicateSkillScroll` 中仅被 `InventorySystem::useItem` 使用的金币返还/`ItemStorageService` 同步逻辑下沉为 Item 内部 helper；移除 `InventorySystem.cpp` 对 `SkillShopService.hpp` 的 include；清理 `NoMoreDayGameItem` 对 `NoMoreDayGameSkill` 的链接依赖（以编译/链接通过为准）；
  - 新增/复用技能商店购买与重复卷轴返还回归测试。
  - 验证：`systems/skill` 与 `systems/item` 互相 0 include；相关 item/skill/ui 测试全绿。
- [ ] **T16 S4-G 剩余合法边声明与 35 条未声明 include 清零**（依赖：T10–T15）
  - 为 `* → NoMoreDayGamePhysics`（SpatialGrid/PhysicsUtils）、`Skill → World` 等合法边补齐 CMake 声明；`Physics` 剥离 `WorldConstants.hpp` 引用改用下沉的 `WorldLayoutConstants.hpp`；`Item` 修复 `FragmentDropSystem.cpp -> LevelManager.hpp`；`World` 剥离 `EnemyConstants -> AIConstants`；核对分层表 `L0–L4` 所有依赖声明与头文件 include 一致。
  - 验证：全仓未声明跨模块 include 计数从 35 降到 0；`check_module_boundaries.py` 2.0 既有检查不报新增违规。
- [ ] **T17 S5-1 CMake 依赖可见性收紧**（依赖：T16）
  - 将 12 个 Game 子库对 `NoMoreDayEngine` 的链接替换为最小 Engine 子库（UiShared 仅 RenderCore；Item/Ui 用 RenderCore+Resource；`.cpp` 使用 Systems 时 `PRIVATE NoMoreDayEngineSystems`）；顶层 `NoMoreDayGame` 保留 `PUBLIC NoMoreDayEngine`；
  - 各子库内部依赖按“头文件直接依赖才 PUBLIC，否则 PRIVATE”细化；每个子库变更同任务补齐受影响 `.hpp/.cpp` 显式 include；移除 D7-B 后残余跨层链接；
  - 验证：所有目标（`NoMoreDay` + 4 测试目标 + SkillBehaviors）在 Ninja/VS 下编译链接通过；`check_core_candidate_contract.py` 通过。
- [ ] **T18 S5-2 边界门禁 Schema 3.0**（依赖：T17）
  - 升级 `scripts/check_module_boundaries.py`：解析 CMake 目标源文件归属与 `target_link_libraries` 传递闭包，检测未声明跨目标 include（baseline 棘轮 → 最终 0）；加入 L0/L1 归属（ContractsCore/L0、Contracts/L1、foundation/contracts 规则）、`foundation→systems/application`、`systems→application`、`SkillBehaviors` 叶节点、`Skill↔Item` 互斥、Engine DAG 硬检查；
  - 增加脚本自测/负例（临时违规片段应报错）或在门禁回归中验证拦截能力。
  - 验证：Schema 3.0 在当前代码上通过且未声明 include baseline 可递减至 0；`build.bat`/CI 门禁调用成功。
- [ ] **T19 Wave 2 验收**（依赖：T10–T18）
  - 采集未声明跨模块 include=0、Engine 反向 include=0、各层依赖与门禁通过证据；运行 `ctest -L ci`、`-L integration`、各 module-gate 回归；Ninja/VS 双生成器全量构建。通过后进入 Wave 3。

### Wave 3（S6）

- [ ] **T20 S6-1 JSON 序列化剥离**（依赖：T19）
  - 新建 `src/game/foundation/serialization/` 适配器头（Common/Stats/Item/Skill/...），迁移 14 个组件头的 `to_json`/`from_json` 宏到同命名空间适配器头；组件头移除 `<nlohmann/json.hpp>`；为 SaveManager、Loader、测试与虚函数/模板调用点显式 include 所需 json/适配器头；
  - 编译驱动闭环补齐全部缺失 include 与序列化依赖，直至所有目标与测试编译通过；
  - 验证：存档/读档 roundtrip 测试与 JSON 反序列化单测与改动前字节等价（全绿）；14 个组件头不再包含 `<nlohmann/json.hpp>`；序列化相关测试通过。
- [ ] **T21 S6-2 拆分 `SkillDefs.hpp`（Batch 1）**（依赖：T20）
  - 按设计生成 6 个专注头，编写并运行符号映射脚本改写全仓 include，删除旧 `SkillDefs.hpp`（不留转发头），编译驱动修复依赖；
  - 验证：全量构建与 4 测试目标通过；`rg` 无残留旧头 include；`ctest -L ci` 全绿；统计变更波及 `.cpp` 数量对比 `< 45` 目标（用 ninja dry-run/闭包脚本）。
- [ ] **T22 S6-3 拆分 `Stats.hpp`（Batch 2）**（依赖：T21）
  - 生成 `DamageType.hpp`、`StatModifiers.hpp`、`CombatStats.hpp`，符号映射改写并删除旧头，编译闭环修复；验证同上。
- [ ] **T23 S6-4 拆分 `Common.hpp`（Batch 3）**（依赖：T22）
  - 生成 4 个专注头，确保 `TransformComponents.hpp` 零 raylib/entt/json；符号映射改写并删除旧头，编译闭环修复；验证同上。
- [ ] **T24 S6-5 `GPUData.hpp` 影响面收敛**（依赖：T23）
  - 验证 `AttributePipeline.hpp` 不再包含 `GPUData.hpp`；`LabelCacheComponent.hpp`/Game 层改用最小 POD 渲染句柄头，减少 `GPUData.hpp` 的 Game 侧穿透；
  - 验证：`GPUData.hpp` 波及 `.cpp` 数量向纯渲染模块收敛（记录实测）；全量测试通过。
- [ ] **T25 Wave 3 验收与总结**（依赖：T20–T24）
  - 采集最终全量指标对比表（编译耗时、PCH 体积、波及 TU、未声明 include=0、边界门禁通过、ctest 全绿、存档字节等价）；
  - 核对 12 项决策与验收标准全部满足；记录风险/遗留；如出现设计偏差先修订设计文档再继续。完成标准达成后可通知用户并保持“暂不进入实施”或按用户指令推进。

---

## 4. 测试方法

### 4.1 受影响测试层级

- **单元测试**：`NoMoreDayTests_Unit`（`ctest -L unit`）；重点覆盖 Hook 未注册/注册后行为、属性贡献器汇总回归、序列化 roundtrip、技能商店/物品返还、技能行为注册分发、World 请求组件被 states 消费。
- **集成/功能测试**：`NoMoreDayTests_Integration`（`-L integration`），含 functional/game 用例；覆盖场景切换与存档链路、战斗/技能/物品交互、UI 命令调用 Application 服务。
- **性能测试**：`NoMoreDayTests_Perf`（`-L performance`）；仅在改动触及性能敏感路径（Hook 间接调用、属性管线、序列化、头拆分引发的内联变化）时按需回归并对关键基准做对比，避免无关全跑。
- **手动/构建验证**：Ninja 与 VS Generator 双配置构建；`build.bat` 各模式（默认/unit/test/all/ci/vs/fullpdb/testdebug/gate/combat-gate）；断点调试测试 exe（`NMD_TEST_DEBUG_INFO=ON`）；`ctest -N -L <label>` 用例集合对比；测试 exe `--list-test-cases` 并集对比。
- **边界门禁测试**：`python scripts/check_module_boundaries.py`、`check_core_candidate_contract.py` 及 Schema 3.0 负例自测。

### 4.2 关键命令

```powershell
# Wave 1 构建与验证（示意；按实际参数矩阵调整）
.\build.bat
.\build.bat unit
.\build.bat test
.\build.bat ci
.\build.bat vs all
.\build.bat testdebug unit
.\build.bat fullpdb

# 测试回归
ctest --test-dir build-ninja -L unit --output-on-failure
ctest --test-dir build-ninja -L integration --output-on-failure
ctest --test-dir build-ninja -L ci --output-on-failure
ctest --test-dir build-ninja -L performance --output-on-failure   # 性能相关波次
ctest --test-dir build-ninja -N -L unit                            # 核对注册项/标签覆盖

# 测试用例清单等价性
bin\NoMoreDayTests_Unit.exe --list-test-cases
bin\NoMoreDayTests_Integration.exe --list-test-cases
bin\NoMoreDayTests_Tech.exe --list-test-cases
bin\NoMoreDayTests_Perf.exe --list-test-cases
# 与 T0 保存的旧 NoMoreDayTests.exe 清单做并集 diff

# 边界与门禁
python scripts\run_prechecks.py --build-dir build-ninja
python scripts\run_prechecks.py --build-dir build-ninja --force
python scripts\check_module_boundaries.py
python scripts\check_core_candidate_contract.py
```

### 4.3 回归测试点（新增/调整）

- CTest 路由等价性：4 exe 用例并集 = 旧单体；`ctest -L unit/integration/performance/ci` 匹配用例集合一致；各 module-gate 标签不丢。
- Hook 契约：未注册返回确定性失败/空贡献且不崩溃；注册后生效；重复注册/重置行为符合约定；Debug 警告路径可测；`TestSetupScope` 自动注册后相关测试通过。
- Precheck：缓存命中跳过、输入变更失效、脚本变更失效、生成产物变更失效、`--force` 全量执行、任一检查失败整体非零退出、11 项清单完整性。
- 属性管线：`StatSourceContributor` 迁移后属性汇总快照与旧实现一致（装备/天赋/地图/怪物/技能来源逐项覆盖）。
- 技能商店/物品：购买成功/金币不足/已拥有/距离不足/会话关闭/无效卷轴；重复卷轴返还金币数与 `ItemStorageService` 金币同步。
- 场景/存档请求：Portal 切场景请求被消费一次；保存请求触发异步保存且数据一致。
- 序列化：14 类组件/存档 JSON roundtrip 字节等价；旧存档读取兼容。
- 头拆分每批：受影响的 `.cpp` 编译编译数下降、无旧聚合头 include 残留、相关功能测试全绿。

---

## 5. 验证任务完成（完成定义与退出标准）

### 5.1 各原子任务完成定义（DoD）

- 代码/CMake/脚本改动仅覆盖该任务范围，且有中文注释（如涉及代码逻辑）；无关文件零改动。
- 对应受影响目标在 Ninja 与 VS 生成器下编译通过；相关测试层级与门禁通过并保留证据（命令输出摘要/日志文件置于构建或文档约定位置，不写入仓库根目录）。
- 涉及 `PUBLIC→PRIVATE`/链接调整的任务：所有目标编译链接通过，无新增未声明 include。
- 涉及量化指标的任务：实测数据记录在验收记录或设计文档回填处，未达标不得标记 `[x]`。

### 5.2 Wave 退出标准

- **Wave 1 退出标准**：
  - 无修改默认 `build.bat` < 1.2s；强制全量 precheck 版本 < 2.0s；单 `.cpp` 增量编链 2~5s（用 T0 同法测量）。
  - 单配置 PCH 为 3 份且总量 < 0.6 GB；全量冷构建耗时较 T0 降幅 ≥ 45%。
  - `NoMoreDayTests` 4 exe 拆分完成，用例并集与拆分前逐项一致，`ctest -L unit/integration/ci` 全绿且标签语义不变；`TestCommon.hpp` 零业务头。
  - ccache 门禁判定已执行并固化默认值；Precheck 11 项齐全、缓存语义与失败传递验证通过。
  - 主程序 `RelWithDebInfo` 默认增量链接，`fullpdb` 可产出完整 PDB，`testdebug` 可断点调试测试 exe。
- **Wave 2 退出标准**：
  - Engine 内部反向 include 0；全仓未声明跨模块 include 0；`foundation/*` 无 `systems/*`/`application/*` include；`systems/*` 无 `application/*` include；`SkillBehaviors` 零被其他模块反向 include；`Skill` 与 `Item` 互不依赖。
  - `check_module_boundaries.py` Schema 3.0 上线并通过（含负例拦截自测）；`check_core_candidate_contract.py` 通过；顶层 `NoMoreDayGame` 仍保持 `PUBLIC NoMoreDayEngine`。
  - 所有原 35 条隐式跨模块 include 与相关反向依赖清零，相关测试（含 combat/skill/item/module-gate）全绿；Ninja/VS 双生成器全量构建通过。
  - `AttributePipeline` 留在 `foundation/stats` 且通过 `StatSourceContributor` Hook 工作，行为回归一致。
- **Wave 3 退出标准**：
  - 14 个基础组件头移除 `<nlohmann/json.hpp>`；`foundation/serialization/` 适配器生效；存档 JSON 字节等价与 roundtrip 测试通过。
  - `SkillDefs.hpp`、`Stats.hpp`、`Common.hpp` 已完成拆分并从仓库删除旧聚合头；对应符号映射无残留旧 include；`TransformComponents.hpp` 零 raylib/entt/json。
  - 拆分后指标达标：修改 `SkillDefs` 局部专精结构波及 TU `< 45`、修改 `ItemFactory.hpp` 波及测试 `< 25`、修改 `SaveManager.hpp` 波及测试 `< 10`（Ninja dry-run 实测）。
  - `GPUData.hpp` 影响面收敛至纯渲染模块；最终全量量化对比表与 `ctest -L ci` 全绿证据归档。

### 5.3 回退与暂停条件

- 任一阶段出现指标不达标且无法在任务内修复，或设计合同需要变更（如 PCH 共享组、Hook 契约、头拆分映射、分层表调整）时，暂停实施并先更新设计文档（`docs/designs/...`）再重新评估计划；每波改动保持可独立回退到上一波验收状态。
- 未收到用户显式启动指令前，本计划所有任务保持 `[ ]`，不执行编译、不修改源码/构建配置。
