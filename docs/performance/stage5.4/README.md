# Stage 5.4 性能基线产物（2026-12-18）

本目录保存 Stage 5.4「技能 V2 集成」性能闭环节点的实测产物与复现命令。
基准二进制为默认配置（`build/`，`RelWithDebInfo`，`TRACY_PROFILING=OFF`），
Tracy 构建（`build/tracy`，`TRACY_PROFILING=ON`）仅用于仪表化采样，不作为基准数字来源。

## 1. 基准用例数字（默认构建）

复现命令（仓库根目录）：

```powershell
.\bin\NoMoreDayTests.exe "-tc=*UMR*v3*ratio*"
.\bin\NoMoreDayTests.exe "-tc=*Framework frame mean*"
.\bin\NoMoreDayTests.exe "-tc=*status 32 slot stress*"
```

属性管线比值（阈值 `round_median_ratio <= 1.15`），连续三次：

| 轮次 | umr_mean | base_mean | overall_ratio | round_median_ratio | CI95 |
| --- | --- | --- | --- | --- | --- |
| 1 | 0.0025ms | 0.0023ms | 1.117 | 1.116 | [1.112, 1.120] |
| 2 | 0.0025ms | 0.0023ms | 1.103 | 1.101 | [1.097, 1.106] |
| 3 | 0.0025ms | 0.0023ms | 1.103 | 1.113 | [1.098, 1.128] |

优化前同机同用例：`overall_ratio=1.257`，`round_median_ratio=1.262`，CI95 [1.251, 1.274]（umr_mean 0.0029ms / base_mean 0.0023ms）。

框架帧均值：`mean=0.0046ms median=0.0028ms p95=0.0110ms p99=0.0227ms`（硬预算 `< 0.15ms`；
多次运行 `mean` 在 0.0043~0.0056ms 间波动，均远低于阈值）。

32 槽压测（500 只怪物 + 32 活跃状态 + 高频事件，`kStressMonsterCount=500`）：
`frames=1800 casts=900 vfx_submits=360 events=1800 peak_vfx=10/64
steady_entities=[632,644] transient_alive=97 entities=644 status_storage=1
execution_storage=5 vfx_storage=9 working_set_delta_kb=3412 peak_working_set_delta_kb=3412`；
末段实体/工作集无增长，249 条断言通过。

本次复测属性比值：`overall_ratio=1.114 round_median_ratio=1.115 CI95=[1.111,1.119]`。

回归：`-tc=*Stage5*` 19/19、`-tc=*Stage4B*` 16/16、`-tc=*Stage4A*` 9/9；
全量非性能（`--test-case-exclude=*Performance*,*GPU-Diagnostic*`）1954/1954、134060 条断言、98 skipped、exit 0。

## 2. RenderDoc capture

- 文件：`nmd_stage54_frame_frame134.rdc`（56,554,359 字节，2026-12-18 16:49）
- 采集命令：`F:\devtools\renderdoc\renderdoccmd.exe capture -w -c docs\performance\stage5.4\nmd_stage54_frame .\bin\NoMoreDay.exe`，
  窗口就绪后向前台窗口发送 `{F12}`，第 134 帧落盘，`rdoc_exit=0`。
- 帧统计（`rdoc_frame134_stats.txt`，脚本 `rdoc_stats_headless.py` 经 `qrenderdoc --python` 无头回放导出）：
  OpenGL，25 个 action，13 次 DrawCall，3 次 Dispatch，2 次 Clear，3 个调试标记
  （`ParticleUpdate` / `ParticleEmit` / `ParticleFinalize`），实例总数 17。
- 尝试补采战斗内 VFX：`vfx_frame_frame471.rdc`（55,981,909 字节，2026-12-18 18:29），
  注入后进入战斗时被游戏环境安全提示拦截（“检测到不兼容程序 RenderDoc，请关闭并重启机器后再试”），
  该帧统计与主菜单帧一致（25 action / 13 draw / 3 dispatch / 实例 15），仍非战斗帧。
- 限制：可用的 RenderDoc 帧只有主菜单帧，未包含 1001..1010 / 2001..2003 的 VFX 发射；64 槽预算
  使用峰值以压测的 `peak_vfx=10/64` 作为证据（见遗留风险 R1）。

## 3. Tracy

已用 Tracy 0.14.1 与服务端实采落盘：`skill_framework_v2.tracy`（59,075 字节，2026-12-18 19:52）。

- 客户端：`build/tracy`（`TRACY_PROFILING=ON`），`third_party/tracy/public/common/TracyProtocol.hpp:12`
  `ProtocolVersion = 82`，`TracyVersion.hpp` 0.14.1；`build/tracy/tests/NoMoreDayTests.vcxproj:119/:183`
  定义 `TRACY_ENABLE;TRACY_ENABLE_ALLOCATORS`。
- 服务端：Tracy 0.14.1 的 `tracy-capture.exe`（`docs` 中记录的旧 2025-12-11 抓帧器协议不兼容，
  换用 0.14.1 后握手成功），连接 `127.0.0.1:8086`。
- 采集对象：`-tc=*status 32 slot stress*`，1 个用例 / 1835 条断言；采样期间 Tracy 插桩开销会抬高
  计时，因此基准数字仍以默认 OFF 构建为准。

## 4. 遗留风险

- R1：RenderDoc 仅采到主菜单帧（第 134 帧）；进入战斗的注入被环境安全提示拦截
  （“检测到不兼容程序 RenderDoc”），未获得 1001..1010 / 2001..2003 的 VFX 发射帧。
  后续需换兼容抓帧环境/剥离冲突注入，或增加调试入口后补采。
- R2（已缓解）：已用 Tracy 0.14.1 落盘 `skill_framework_v2.tracy`；默认构建仍为 OFF，
  基准数字不采用插桩采样值。
- R3：构建期 `GenerateTags` 目标会重写 `src/game/foundation/data/TagRegistry.hpp`，与 HEAD
  内容漂移（会丢掉 `TagFromString("None")` 与 `Tag::Return`/`Tag::Dexterity`），导致
  `tests/unit/AilmentEngineTests.cpp:313` 失败。2026-12-18 已用 HEAD 内容还原该文件；
  再次触发标签生成仍会复发。