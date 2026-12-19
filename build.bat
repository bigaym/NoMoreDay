@echo off
chcp 65001 >nul
REM ============================================================================
REM NoMoreDay Build Script
REM ============================================================================
REM Usage: build.bat [options]
REM
REM Default:
REM   Ninja + MSVC, build-ninja/, target NoMoreDay only, cached prechecks.
REM   Falls back to the Visual Studio generator (build/) when ninja.exe is missing.
REM
REM Options:
REM   unit        - Build NoMoreDayTests_Unit only
REM   test/tests  - Build all tests through NoMoreDayTests
REM   all         - Build NoMoreDay and NoMoreDayTests
REM   ci          - Build all and force a full precheck run
REM   vs          - Use the Visual Studio generator (build/)
REM   ninja       - Use the Ninja generator (build-ninja/, default)
REM   clean       - Clean CMake cache and precheck cache (preserves object files)
REM   clean-all   - Clean entire build directory
REM   notest      - Skip building tests
REM   release     - Build in Release mode (with LTO)
REM   debug       - Build in Debug mode
REM   analyze     - Enable MSVC Static Analysis (/analyze)
REM   asan        - Enable Address Sanitizer (ASan)
REM   gate        - Build all and run V3 release gate runner after build/test
REM   combat-gate - Build all and run combat release gate runner after build/test
REM   check       - Run prechecks only (no compilation)
REM   includes    - Build with /showIncludes to analyze dependencies
REM   nofastbuild - Disable fast MSVC build options
REM   noruntimeopt- Disable extra runtime optimization flags
REM   fullpdb     - Generate full RelWithDebInfo PDBs for source targets
REM   testdebug   - Generate RelWithDebInfo debug info for test executables
REM   nocache     - Disable compiler cache launcher
REM   novalidate  - Skip pre-build prechecks
REM   nostaleclean- Skip stale build-process cleanup before build
REM   cache=TOOL  - Enable compiler cache and select tool: auto/sccache/ccache/clcache
REM   j=N         - Set parallel jobs (default: logical cores minus 2)
REM   index       - Generate index.yaml for clangd-graph-rag
REM
REM Examples:
REM   build.bat                    - Default fast build of NoMoreDay
REM   build.bat unit               - Build unit test executable
REM   build.bat test               - Build all test executables
REM   build.bat all                - Build application and all tests
REM   build.bat vs all             - Visual Studio generator equivalent
REM   build.bat testdebug unit     - Build debuggable unit tests
REM   build.bat check              - Run prechecks only
REM
REM Default generator priority: Ninja if available, otherwise Visual Studio 2022/2026.
REM ============================================================================

setlocal enabledelayedexpansion
cd /d "%~dp0"

set "BUILD_DIR=build"
set "BUILD_TYPE=RelWithDebInfo"
set "BUILD_TESTS=ON"
set "BUILD_TEST_TARGET=ON"
set "BUILD_TARGET=app"
set "FORCE_PRECHECK=OFF"
set "RUN_GATE=OFF"
set "RUN_COMBAT_GATE=OFF"
set "COMBAT_GATE_MODE=release"
set "ENABLE_LTO=OFF"
set "ENABLE_ANALYZE=OFF"
set "ENABLE_ASAN=OFF"
set "SHOW_INCLUDES=OFF"
set "ENABLE_FAST_BUILD=ON"
set "ENABLE_RUNTIME_OPT=ON"
set "ENABLE_FULL_PDB=OFF"
set "ENABLE_TEST_DEBUG_INFO=OFF"
set "ENABLE_COMPILER_CACHE=OFF"
set "ENABLE_PRECHECKS=ON"
set "ENABLE_STALE_CLEAN=ON"
set "COMPILER_CACHE_TOOL=AUTO"
set "CCACHE_FALLBACK_EXE=C:/Users/yuminao/AppData/Local/Microsoft/WinGet/Packages/Ccache.Ccache_Microsoft.Winget.Source_8wekyb3d8bbwe/ccache-4.12.2-windows-x86_64/ccache.exe"
set "ONLY_CHECK=OFF"
set "GENERATOR_NAME="
if defined NUMBER_OF_PROCESSORS (
    REM 逻辑核 >= 4：视为开启 SMT，预留 1 个物理核心（2 个逻辑线程）
    if !NUMBER_OF_PROCESSORS! GEQ 4 (
        set /a "PARALLEL_JOBS=!NUMBER_OF_PROCESSORS! - 2"
    ) else (
        set /a "PARALLEL_JOBS=!NUMBER_OF_PROCESSORS! - 1"
    )
) else (
    set "PARALLEL_JOBS=6"
)
if !PARALLEL_JOBS! LSS 1 set "PARALLEL_JOBS=1"
set "GENERATE_CLANGD_INDEX=OFF"
set "CLANGD_INDEXER_EXE=D:\Program Files\LLVM\bin\clangd-indexer.exe"
set "CLANGD_INDEX_FILE=index.yaml"
set "NEED_CONFIG=0"
set "VS_INSTALL_DIR="
set "VS_SELECTED_GENERATOR="
set "SUPPORTED_GENERATOR_A=Visual Studio 17 2022"
set "SUPPORTED_GENERATOR_B=Visual Studio 18 2026"
set "BUILD_LOG_DIR=%TEMP%"

REM ============================================================================
REM Visual Studio Environment Setup
REM ============================================================================
set "VSWHERE_PATH=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE_PATH%" set "VSWHERE_PATH=%ProgramFiles%\Microsoft Visual Studio\Installer\vswhere.exe"

set "VS_DEV_CMD_ACTIVE=0"
set "VS_ENV_ACTIVE=0"
where cl.exe >nul 2>nul
if %errorlevel%==0 (
    where rc.exe >nul 2>nul
    if !errorlevel! equ 0 (
        set "VS_DEV_CMD_ACTIVE=1"
        set "VS_ENV_ACTIVE=1"
    )
)

if "!VS_DEV_CMD_ACTIVE!"=="0" (
    echo [Build] Searching for Visual Studio installation...

    REM Prefer VS 2022 (v17)
    for %%E in (Community Professional Enterprise BuildTools) do (
        if not defined VS_INSTALL_DIR if exist "%ProgramFiles%\Microsoft Visual Studio\2022\%%E\VC\Auxiliary\Build\vcvars64.bat" (
            set "VS_INSTALL_DIR=%ProgramFiles%\Microsoft Visual Studio\2022\%%E"
            set "VS_SELECTED_GENERATOR=Visual Studio 17 2022"
        )
    )

    REM Then VS 2026 (v18)
    if not defined VS_INSTALL_DIR (
        for %%E in (Community Professional Enterprise BuildTools) do (
            if not defined VS_INSTALL_DIR if exist "%ProgramFiles%\Microsoft Visual Studio\18\%%E\VC\Auxiliary\Build\vcvars64.bat" (
                set "VS_INSTALL_DIR=%ProgramFiles%\Microsoft Visual Studio\18\%%E"
                set "VS_SELECTED_GENERATOR=Visual Studio 18 2026"
            )
        )
    )

    REM Final fallback: whatever vswhere reports
    if not defined VS_INSTALL_DIR if exist "%VSWHERE_PATH%" (
        for /f "usebackq tokens=*" %%i in (`"%VSWHERE_PATH%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do (
            set "VS_INSTALL_DIR=%%i"
        )
        for /f "usebackq tokens=*" %%i in (`"%VSWHERE_PATH%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationVersion`) do (
            set "VS_INSTALL_VERSION=%%i"
        )
        if defined VS_INSTALL_VERSION (
            for /f "tokens=1 delims=." %%v in ("!VS_INSTALL_VERSION!") do (
                if "%%v"=="17" set "VS_SELECTED_GENERATOR=!SUPPORTED_GENERATOR_A!"
                if "%%v"=="18" set "VS_SELECTED_GENERATOR=!SUPPORTED_GENERATOR_B!"
            )
        )
    )

    if defined VS_INSTALL_DIR (
        echo [Build] Found Visual Studio at: !VS_INSTALL_DIR!
        if defined VS_SELECTED_GENERATOR echo [Build] Visual Studio installation detected ^(fallback generator: !VS_SELECTED_GENERATOR!^)
        if not exist "!VS_INSTALL_DIR!\VC\Auxiliary\Build\vcvars64.bat" (
            echo [Build] Warning: vcvars64.bat not found.
        )
    ) else (
        echo [Build] Warning: No supported Visual Studio installation found.
    )
) else (
    echo [Build] Visual Studio environment already active.
    if defined VisualStudioVersion (
        for /f "tokens=1 delims=." %%v in ("!VisualStudioVersion!") do (
            if "%%v"=="17" set "VS_SELECTED_GENERATOR=!SUPPORTED_GENERATOR_A!"
            if "%%v"=="18" set "VS_SELECTED_GENERATOR=!SUPPORTED_GENERATOR_B!"
        )
        if defined VS_SELECTED_GENERATOR echo [Build] Active VS maps to generator: !VS_SELECTED_GENERATOR!
    )
)

if not defined VS_SELECTED_GENERATOR (
    if defined VSINSTALLDIR (
        echo(!VSINSTALLDIR! | findstr /i /c:"\2022\" >nul
        if !errorlevel! equ 0 set "VS_SELECTED_GENERATOR=!SUPPORTED_GENERATOR_A!"
        echo(!VSINSTALLDIR! | findstr /i /c:"\18\" >nul
        if !errorlevel! equ 0 set "VS_SELECTED_GENERATOR=!SUPPORTED_GENERATOR_B!"
    )
)

if not defined VS_SELECTED_GENERATOR (
    echo [Build] ERROR: No supported Visual Studio generator detected.
    echo [Build] Supported generators: "!SUPPORTED_GENERATOR_A!" or "!SUPPORTED_GENERATOR_B!".
    echo [Build] Install MSVC C++ build tools and rerun from a VS Developer Command Prompt.
    exit /b 1
)

REM 无参数默认 Ninja；显式 vs/ninja 覆盖默认选择。
set "GEN_FROM_ARGS="
for %%A in (%*) do (
    if /i "%%~A"=="vs" (
        set "GEN_FROM_ARGS=VS"
        set "GENERATOR_NAME=!VS_SELECTED_GENERATOR!"
        set "BUILD_DIR=build"
    )
    if /i "%%~A"=="ninja" (
        set "GEN_FROM_ARGS=NINJA"
        set "GENERATOR_NAME=Ninja"
        set "BUILD_DIR=build-ninja"
    )
)
if not defined GEN_FROM_ARGS (
    where /q ninja
    if !errorlevel! equ 0 (
        set "GENERATOR_NAME=Ninja"
        set "BUILD_DIR=build-ninja"
    ) else (
        echo [Build] Warning: ninja.exe not found in PATH; falling back to "!VS_SELECTED_GENERATOR!" ^(build/^).
        set "GENERATOR_NAME=!VS_SELECTED_GENERATOR!"
        set "BUILD_DIR=build"
    )
)
if /i "!GENERATOR_NAME!"=="Ninja" (
    where /q ninja
    if errorlevel 1 (
        echo [Build] ERROR: Ninja generator requested but ninja.exe was not found in PATH.
        exit /b 1
    )
)

:ARGS_LOOP
if "%~1"=="" goto :ARGS_DONE

if /i "%~1"=="ninja" (
    set "GENERATOR_NAME=Ninja"
    set "BUILD_DIR=build-ninja"
)
if /i "%~1"=="vs" (
    set "GENERATOR_NAME=!VS_SELECTED_GENERATOR!"
    set "BUILD_DIR=build"
)
if /i "%~1"=="clean" (
    echo [Build] Cleaning CMake cache...
    if exist "!BUILD_DIR!\CMakeCache.txt" del /f /q "!BUILD_DIR!\CMakeCache.txt"
    if exist "!BUILD_DIR!\.precheck_cache.json" del /f /q "!BUILD_DIR!\.precheck_cache.json"
    set "NEED_CONFIG=1"
)
if /i "%~1"=="clean-all" (
    echo [Build] Cleaning full build directory...
    if exist "!BUILD_DIR!" rmdir /s /q "!BUILD_DIR!"
    set "NEED_CONFIG=1"
)
if /i "%~1"=="notest" (
    set "BUILD_TEST_TARGET=OFF"
)
if /i "%~1"=="unit" (
    set "BUILD_TARGET=unit"
)
if /i "%~1"=="test" (
    set "BUILD_TARGET=test"
)
if /i "%~1"=="tests" (
    set "BUILD_TARGET=test"
)
if /i "%~1"=="all" (
    set "BUILD_TARGET=all"
)
if /i "%~1"=="ci" (
    set "BUILD_TARGET=all"
    set "FORCE_PRECHECK=ON"
)
if /i "%~1"=="RelWithDebInfo" (
    set "BUILD_TYPE=RelWithDebInfo"
)
if /i "%~1"=="analyze" (
    set "ENABLE_ANALYZE=ON"
    set "NEED_CONFIG=1"
)
if /i "%~1"=="asan" (
    set "ENABLE_ASAN=ON"
    set "NEED_CONFIG=1"
)
if /i "%~1"=="includes" (
    set "SHOW_INCLUDES=ON"
    set "NEED_CONFIG=1"
)
if /i "%~1"=="nofastbuild" (
    set "ENABLE_FAST_BUILD=OFF"
    set "NEED_CONFIG=1"
)
if /i "%~1"=="noruntimeopt" (
    set "ENABLE_RUNTIME_OPT=OFF"
    set "NEED_CONFIG=1"
)
if /i "%~1"=="fullpdb" (
    set "ENABLE_FULL_PDB=ON"
    set "NEED_CONFIG=1"
)
if /i "%~1"=="testdebug" (
    set "ENABLE_TEST_DEBUG_INFO=ON"
    set "NEED_CONFIG=1"
)
if /i "%~1"=="check" (
    set "ONLY_CHECK=ON"
)
if /i "%~1"=="index" (
    set "GENERATE_CLANGD_INDEX=ON"
)
if /i "%~1"=="perf" (
    echo [Build] ERROR: 'perf' option is deprecated.
    echo [Build] Use CTest directly: ctest --test-dir build -C Release -L performance --output-on-failure
    exit /b 1
)
if /i "%~1"=="gate" (
    set "RUN_GATE=ON"
)
if /i "%~1"=="combat-gate" (
    set "RUN_COMBAT_GATE=ON"
    set "COMBAT_GATE_MODE=release"
)
if /i "%~1"=="release" (
    set "BUILD_TYPE=Release"
    set "ENABLE_LTO=ON"
    set "NEED_CONFIG=1"
)
if /i "%~1"=="debug" (
    set "BUILD_TYPE=Debug"
    set "NEED_CONFIG=1"
)
if /i "%~1"=="nocache" (
    set "ENABLE_COMPILER_CACHE=OFF"
    set "NEED_CONFIG=1"
)
if /i "%~1"=="novalidate" (
    set "ENABLE_PRECHECKS=OFF"
)
if /i "%~1"=="nostaleclean" (
    set "ENABLE_STALE_CLEAN=OFF"
)
echo %~1 | findstr /i /r "^cache=.*$" >nul
if not errorlevel 1 (
    for /f "tokens=2 delims==" %%a in ("%~1") do set "COMPILER_CACHE_TOOL=%%a"
    set "ENABLE_COMPILER_CACHE=ON"
    set "NEED_CONFIG=1"
)
REM Parse j=N or --jobs=N parameter for parallel jobs
echo %~1 | findstr /i /r "^--jobs=[0-9]*$" >nul
if not errorlevel 1 (
    for /f "tokens=2 delims==" %%a in ("%~1") do set "PARALLEL_JOBS=%%a"
)
echo %~1 | findstr /i /r "^j=[0-9]*$" >nul
if not errorlevel 1 (
    for /f "tokens=2 delims==" %%a in ("%~1") do set "PARALLEL_JOBS=%%a"
)

shift
goto :ARGS_LOOP

:ARGS_DONE
set "VS_ENV_CACHE="
for %%I in ("!BUILD_DIR!") do set "VS_ENV_CACHE=%%~fI\vs_env.cmd"
set "BUILD_DONE_MARKER="
for %%I in ("!BUILD_DIR!") do set "BUILD_DONE_MARKER=%%~fI\.build_done"

REM 目标矩阵：默认仅主程序；unit/test/all 显式扩展；门禁自动升级 all 并强制 Precheck。
if /i "!BUILD_TEST_TARGET!"=="OFF" (
    if /i not "!BUILD_TARGET!"=="app" (
        echo [Build] notest: skipping test targets ^(mode !BUILD_TARGET! -^> app^).
        set "BUILD_TARGET=app"
    )
)
if /i "!RUN_GATE!"=="ON" (
    set "BUILD_TARGET=all"
    set "FORCE_PRECHECK=ON"
)
if /i "!RUN_COMBAT_GATE!"=="ON" (
    set "BUILD_TARGET=all"
    set "FORCE_PRECHECK=ON"
)
set "CMAKE_BUILD_TARGETS=NoMoreDay"
if /i "!BUILD_TARGET!"=="unit" set "CMAKE_BUILD_TARGETS=NoMoreDayTests_Unit"
if /i "!BUILD_TARGET!"=="test" set "CMAKE_BUILD_TARGETS=NoMoreDayTests"
if /i "!BUILD_TARGET!"=="all" set "CMAKE_BUILD_TARGETS=NoMoreDay NoMoreDayTests"
echo [Build] Selected CMake generator: !GENERATOR_NAME! ^(!BUILD_DIR!^)

REM ============================================================================
REM 1. Pre-build Validation (JSON)
REM ============================================================================
if /i "!ENABLE_STALE_CLEAN!"=="ON" if not exist "!BUILD_DONE_MARKER!" (
    set "CLEAN_LOG=!BUILD_LOG_DIR!\nomoreday_cleanup_%RANDOM%_%RANDOM%.log"
    powershell -NoProfile -ExecutionPolicy Bypass -File "scripts\cleanup_stale_build_processes.ps1" -RepoRoot "%CD%" -MinAgeSeconds 30 > "!CLEAN_LOG!" 2>&1
    set "CLEAN_EXIT=!errorlevel!"
    if not "!CLEAN_EXIT!"=="0" (
        type "!CLEAN_LOG!"
        echo [Build] Warning: stale process cleanup failed, continuing.
    )
    if exist "!CLEAN_LOG!" del /f /q "!CLEAN_LOG!" >nul 2>nul
)

if /i "!ENABLE_PRECHECKS!"=="ON" (
    set "PRECHECK_ARGS=--build-dir !BUILD_DIR!"
    set "PRECHECK_ARGS=!PRECHECK_ARGS! --config BUILD_TYPE=!BUILD_TYPE! --config BUILD_TARGET=!BUILD_TARGET!"
    set "PRECHECK_ARGS=!PRECHECK_ARGS! --config ENABLE_LTO=!ENABLE_LTO! --config ENABLE_ANALYZE=!ENABLE_ANALYZE! --config ENABLE_ASAN=!ENABLE_ASAN!"
    set "PRECHECK_ARGS=!PRECHECK_ARGS! --config ENABLE_FAST_BUILD=!ENABLE_FAST_BUILD! --config ENABLE_RUNTIME_OPT=!ENABLE_RUNTIME_OPT!"
    set "PRECHECK_ARGS=!PRECHECK_ARGS! --config ENABLE_FULL_PDB=!ENABLE_FULL_PDB! --config ENABLE_TEST_DEBUG_INFO=!ENABLE_TEST_DEBUG_INFO!"
    set "PRECHECK_ARGS=!PRECHECK_ARGS! --config ENABLE_COMPILER_CACHE=!ENABLE_COMPILER_CACHE! --config COMPILER_CACHE_TOOL=!COMPILER_CACHE_TOOL!"
    if /i "!FORCE_PRECHECK!"=="ON" set "PRECHECK_ARGS=!PRECHECK_ARGS! --force"
    call :run_quiet_step "Running prechecks for !BUILD_DIR!" "Precheck validation failed - Aborting." "python scripts\run_prechecks.py !PRECHECK_ARGS!"
    if errorlevel 1 exit /b 1
) else (
    echo [Build] Pre-check scripts skipped ^(novalidate^).
)

if /i "!ONLY_CHECK!"=="ON" (
    echo [Build] Check mode: Skipping compilation.
    exit /b 0
)

REM Create build directory if needed
if not exist "!BUILD_DIR!" mkdir "!BUILD_DIR!"
cd "!BUILD_DIR!"

if exist CMakeCache.txt (
    set "CACHE_GENERATOR="
    set "CACHE_CXX_COMPILER="
    set "CACHE_ENABLE_ANALYZE="
    set "CACHE_ENABLE_ASAN="
    set "CACHE_ENABLE_SHOW_INCLUDES="
    set "CACHE_ENABLE_FAST_BUILD="
    set "CACHE_ENABLE_RUNTIME_OPT="
    set "CACHE_NMD_FULL_PDB="
    set "CACHE_NMD_TEST_DEBUG_INFO="
    set "CACHE_ENABLE_COMPILER_CACHE="
    set "CACHE_COMPILER_CACHE_TOOL="
    set "CACHE_CCACHE_FALLBACK_PATH="
    set "CACHE_BUILD_TESTING="
    set "CACHE_EXPORT_COMPILE_COMMANDS="

    for /f "tokens=1,* delims==" %%A in ('findstr /b /c:"CMAKE_GENERATOR:INTERNAL=" CMakeCache.txt') do (
        set "CACHE_GENERATOR=%%B"
    )
    for /f "tokens=1,* delims==" %%A in ('findstr /b /c:"CMAKE_CXX_COMPILER:FILEPATH=" CMakeCache.txt') do (
        set "CACHE_CXX_COMPILER=%%B"
    )
    for /f "tokens=1,* delims==" %%A in ('findstr /b /c:"ENABLE_ANALYZE:BOOL=" CMakeCache.txt') do (
        set "CACHE_ENABLE_ANALYZE=%%B"
    )
    for /f "tokens=1,* delims==" %%A in ('findstr /b /c:"ENABLE_ASAN:BOOL=" CMakeCache.txt') do (
        set "CACHE_ENABLE_ASAN=%%B"
    )
    for /f "tokens=1,* delims==" %%A in ('findstr /b /c:"ENABLE_SHOW_INCLUDES:BOOL=" CMakeCache.txt') do (
        set "CACHE_ENABLE_SHOW_INCLUDES=%%B"
    )
    for /f "tokens=1,* delims==" %%A in ('findstr /b /c:"ENABLE_FAST_BUILD:BOOL=" CMakeCache.txt') do (
        set "CACHE_ENABLE_FAST_BUILD=%%B"
    )
    for /f "tokens=1,* delims==" %%A in ('findstr /b /c:"ENABLE_RUNTIME_OPT:BOOL=" CMakeCache.txt') do (
        set "CACHE_ENABLE_RUNTIME_OPT=%%B"
    )
    for /f "tokens=1,* delims==" %%A in ('findstr /b /c:"NMD_FULL_PDB:BOOL=" CMakeCache.txt') do (
        set "CACHE_NMD_FULL_PDB=%%B"
    )
    for /f "tokens=1,* delims==" %%A in ('findstr /b /c:"NMD_TEST_DEBUG_INFO:BOOL=" CMakeCache.txt') do (
        set "CACHE_NMD_TEST_DEBUG_INFO=%%B"
    )
    for /f "tokens=1,* delims==" %%A in ('findstr /b /c:"NMD_ENABLE_COMPILER_CACHE:BOOL=" CMakeCache.txt') do (
        set "CACHE_ENABLE_COMPILER_CACHE=%%B"
    )
    for /f "tokens=1,* delims==" %%A in ('findstr /b /c:"NMD_COMPILER_CACHE_TOOL:STRING=" CMakeCache.txt') do (
        set "CACHE_COMPILER_CACHE_TOOL=%%B"
    )
    for /f "tokens=1,* delims==" %%A in ('findstr /b /c:"NMD_CCACHE_DEFAULT_PATH:FILEPATH=" CMakeCache.txt') do (
        set "CACHE_CCACHE_FALLBACK_PATH=%%B"
    )
    for /f "tokens=1,* delims==" %%A in ('findstr /b /c:"BUILD_TESTING:BOOL=" CMakeCache.txt') do (
        set "CACHE_BUILD_TESTING=%%B"
    )
    for /f "tokens=1,* delims==" %%A in ('findstr /b /c:"CMAKE_EXPORT_COMPILE_COMMANDS:BOOL=" CMakeCache.txt') do (
        set "CACHE_EXPORT_COMPILE_COMMANDS=%%B"
    )

    if defined CACHE_GENERATOR (
        if /i "!GENERATOR_NAME!"=="Ninja" (
            if /i not "!CACHE_GENERATOR!"=="Ninja" (
                echo [Build] ERROR: Cached generator "!CACHE_GENERATOR!" conflicts with requested "Ninja".
                echo [Build] Run "build.bat ninja clean-all" and configure again.
                exit /b 1
            )
        ) else (
            if /i not "!CACHE_GENERATOR!"=="!SUPPORTED_GENERATOR_A!" if /i not "!CACHE_GENERATOR!"=="!SUPPORTED_GENERATOR_B!" (
                echo [Build] ERROR: Existing CMake generator "!CACHE_GENERATOR!" is unsupported.
                echo [Build] This project is MSVC-only. Remove build cache with: build.bat clean-all
                exit /b 1
            )

            if /i not "!CACHE_GENERATOR!"=="!VS_SELECTED_GENERATOR!" (
                echo [Build] ERROR: Cached generator "!CACHE_GENERATOR!" conflicts with selected "!VS_SELECTED_GENERATOR!".
                echo [Build] Run "build.bat clean-all" and configure again with a supported MSVC generator.
                exit /b 1
            )
        )
    )

    if defined CACHE_CXX_COMPILER (
        echo(!CACHE_CXX_COMPILER! | findstr /i /c:"cl.exe" >nul
        if !errorlevel! neq 0 (
            echo [Build] ERROR: Cached C++ compiler is non-MSVC: !CACHE_CXX_COMPILER!
            echo [Build] Run "build.bat clean-all" before rebuilding with MSVC.
            exit /b 1
        )
    )

    if defined CACHE_ENABLE_ANALYZE (
        if /i not "!CACHE_ENABLE_ANALYZE!"=="!ENABLE_ANALYZE!" (
            echo [Build] Reconfigure required: ENABLE_ANALYZE !CACHE_ENABLE_ANALYZE! -> !ENABLE_ANALYZE!
            set "NEED_CONFIG=1"
        )
    )

    if defined CACHE_ENABLE_ASAN (
        if /i not "!CACHE_ENABLE_ASAN!"=="!ENABLE_ASAN!" (
            echo [Build] Reconfigure required: ENABLE_ASAN !CACHE_ENABLE_ASAN! -> !ENABLE_ASAN!
            set "NEED_CONFIG=1"
        )
    )

    if defined CACHE_ENABLE_SHOW_INCLUDES (
        if /i not "!CACHE_ENABLE_SHOW_INCLUDES!"=="!SHOW_INCLUDES!" (
            echo [Build] Reconfigure required: ENABLE_SHOW_INCLUDES !CACHE_ENABLE_SHOW_INCLUDES! -> !SHOW_INCLUDES!
            set "NEED_CONFIG=1"
        )
    )

    if defined CACHE_ENABLE_FAST_BUILD (
        if /i not "!CACHE_ENABLE_FAST_BUILD!"=="!ENABLE_FAST_BUILD!" (
            echo [Build] Reconfigure required: ENABLE_FAST_BUILD !CACHE_ENABLE_FAST_BUILD! -> !ENABLE_FAST_BUILD!
            set "NEED_CONFIG=1"
        )
    )

    if defined CACHE_ENABLE_RUNTIME_OPT (
        if /i not "!CACHE_ENABLE_RUNTIME_OPT!"=="!ENABLE_RUNTIME_OPT!" (
            echo [Build] Reconfigure required: ENABLE_RUNTIME_OPT !CACHE_ENABLE_RUNTIME_OPT! -^> !ENABLE_RUNTIME_OPT!
            set "NEED_CONFIG=1"
        )
    )
    if defined CACHE_NMD_FULL_PDB (
        if /i not "!CACHE_NMD_FULL_PDB!"=="!ENABLE_FULL_PDB!" (
            echo [Build] Reconfigure required: NMD_FULL_PDB !CACHE_NMD_FULL_PDB! -^> !ENABLE_FULL_PDB!
            set "NEED_CONFIG=1"
        )
    )
    if defined CACHE_NMD_TEST_DEBUG_INFO (
        if /i not "!CACHE_NMD_TEST_DEBUG_INFO!"=="!ENABLE_TEST_DEBUG_INFO!" (
            echo [Build] Reconfigure required: NMD_TEST_DEBUG_INFO !CACHE_NMD_TEST_DEBUG_INFO! -^> !ENABLE_TEST_DEBUG_INFO!
            set "NEED_CONFIG=1"
        )
    )
    if defined CACHE_ENABLE_COMPILER_CACHE (
        if /i not "!CACHE_ENABLE_COMPILER_CACHE!"=="!ENABLE_COMPILER_CACHE!" (
            echo [Build] Reconfigure required: NMD_ENABLE_COMPILER_CACHE !CACHE_ENABLE_COMPILER_CACHE! -> !ENABLE_COMPILER_CACHE!
            set "NEED_CONFIG=1"
        )
    )
    if defined CACHE_COMPILER_CACHE_TOOL (
        if /i not "!CACHE_COMPILER_CACHE_TOOL!"=="!COMPILER_CACHE_TOOL!" (
            echo [Build] Reconfigure required: NMD_COMPILER_CACHE_TOOL !CACHE_COMPILER_CACHE_TOOL! -> !COMPILER_CACHE_TOOL!
            set "NEED_CONFIG=1"
        )
    )
    if defined CACHE_CCACHE_FALLBACK_PATH (
        if /i not "!CACHE_CCACHE_FALLBACK_PATH!"=="!CCACHE_FALLBACK_EXE!" (
            echo [Build] Reconfigure required: NMD_CCACHE_DEFAULT_PATH !CACHE_CCACHE_FALLBACK_PATH! -> !CCACHE_FALLBACK_EXE!
            set "NEED_CONFIG=1"
        )
    )

    if defined CACHE_BUILD_TESTING (
        if /i not "!CACHE_BUILD_TESTING!"=="!BUILD_TESTS!" (
            echo [Build] Reconfigure required: BUILD_TESTING !CACHE_BUILD_TESTING! -> !BUILD_TESTS!
            set "NEED_CONFIG=1"
        )
    )
    if defined CACHE_EXPORT_COMPILE_COMMANDS (
        if /i not "!CACHE_EXPORT_COMPILE_COMMANDS!"=="ON" (
            echo [Build] Reconfigure required: CMAKE_EXPORT_COMPILE_COMMANDS !CACHE_EXPORT_COMPILE_COMMANDS! -> ON
            set "NEED_CONFIG=1"
        )
    )
)

REM ============================================================================
REM 2. CMake Configuration
REM ============================================================================
if not exist CMakeCache.txt set "NEED_CONFIG=1"

if "!NEED_CONFIG!"=="1" (
    if not defined GENERATOR_NAME (
        set "GENERATOR_NAME=!VS_SELECTED_GENERATOR!"
    )

    if /i "!GENERATOR_NAME!"=="Ninja" (
        where /q ninja
        if errorlevel 1 (
            echo [Build] ERROR: Ninja generator requested but ninja.exe not found in PATH.
            exit /b 1
        )
    ) else if /i not "!GENERATOR_NAME!"=="!SUPPORTED_GENERATOR_A!" if /i not "!GENERATOR_NAME!"=="!SUPPORTED_GENERATOR_B!" (
        echo [Build] ERROR: Unsupported generator "!GENERATOR_NAME!".
        echo [Build] Supported generators: "!SUPPORTED_GENERATOR_A!", "!SUPPORTED_GENERATOR_B!", or "Ninja".
        exit /b 1
    )

    call :ensure_vs_env
    if errorlevel 1 exit /b 1

    echo.
    echo ============================================================
    echo [Build] Configuring project...
    echo   Build Type:    !BUILD_TYPE!
    echo   Tests:         !BUILD_TESTS!
    echo   Analyze:       !ENABLE_ANALYZE!
    echo   ASan:          !ENABLE_ASAN!
    echo   ShowIncludes:  !SHOW_INCLUDES!
    echo   FastBuild:     !ENABLE_FAST_BUILD!
    echo   RuntimeOpt:    !ENABLE_RUNTIME_OPT!
    echo   FullPdb:       !ENABLE_FULL_PDB!
    echo   TestDebugInfo: !ENABLE_TEST_DEBUG_INFO!
    echo   CompilerCache: !ENABLE_COMPILER_CACHE! ^(!COMPILER_CACHE_TOOL!^)
    echo   CcacheFallback: !CCACHE_FALLBACK_EXE!
    echo   LTO:           !ENABLE_LTO!
    echo   Generator:     !GENERATOR_NAME!
    echo   Targets:       !CMAKE_BUILD_TARGETS!
    echo   ForcePrecheck: !FORCE_PRECHECK!
    echo ============================================================
    echo.
    
    set "CMAKE_OPTS="
    set "CMAKE_OPTS=!CMAKE_OPTS! -DENABLE_ANALYZE=!ENABLE_ANALYZE!"
    set "CMAKE_OPTS=!CMAKE_OPTS! -DENABLE_ASAN=!ENABLE_ASAN!"
    set "CMAKE_OPTS=!CMAKE_OPTS! -DENABLE_SHOW_INCLUDES=!SHOW_INCLUDES!"
    set "CMAKE_OPTS=!CMAKE_OPTS! -DENABLE_FAST_BUILD=!ENABLE_FAST_BUILD!"
    set "CMAKE_OPTS=!CMAKE_OPTS! -DENABLE_RUNTIME_OPT=!ENABLE_RUNTIME_OPT!"
    set "CMAKE_OPTS=!CMAKE_OPTS! -DNMD_FULL_PDB=!ENABLE_FULL_PDB!"
    set "CMAKE_OPTS=!CMAKE_OPTS! -DNMD_TEST_DEBUG_INFO=!ENABLE_TEST_DEBUG_INFO!"
    set "CMAKE_OPTS=!CMAKE_OPTS! -DNMD_ENABLE_COMPILER_CACHE=!ENABLE_COMPILER_CACHE!"
    set "CMAKE_OPTS=!CMAKE_OPTS! -DNMD_COMPILER_CACHE_TOOL=!COMPILER_CACHE_TOOL!"
    set "CMAKE_OPTS=!CMAKE_OPTS! -DNMD_CCACHE_DEFAULT_PATH:FILEPATH=!CCACHE_FALLBACK_EXE!"
    set "CMAKE_OPTS=!CMAKE_OPTS! -DCMAKE_EXPORT_COMPILE_COMMANDS=ON"

    set "CONFIG_LOG=!BUILD_LOG_DIR!\nomoreday_config_%RANDOM%_%RANDOM%.log"
    echo [Build] Configuring CMake project...
    if /i "!GENERATOR_NAME!"=="Ninja" (
        cmake -G "Ninja" !CMAKE_OPTS! ^
            -DCMAKE_POLICY_VERSION_MINIMUM=3.5 ^
            -DCMAKE_BUILD_TYPE=!BUILD_TYPE! ^
            -DBUILD_TESTING=!BUILD_TESTS! ^
            -DENABLE_LTO=!ENABLE_LTO! ^
            .. > "!CONFIG_LOG!" 2>&1
    ) else (
        cmake -G "!GENERATOR_NAME!" -A x64 !CMAKE_OPTS! ^
            -DCMAKE_POLICY_VERSION_MINIMUM=3.5 ^
            -DCMAKE_BUILD_TYPE=!BUILD_TYPE! ^
            -DBUILD_TESTING=!BUILD_TESTS! ^
            -DENABLE_LTO=!ENABLE_LTO! ^
            .. > "!CONFIG_LOG!" 2>&1
    )

    if errorlevel 1 (
        type "!CONFIG_LOG!"
        if exist "!CONFIG_LOG!" del /f /q "!CONFIG_LOG!" >nul 2>nul
        exit /b 1
    )
    if exist "!CONFIG_LOG!" del /f /q "!CONFIG_LOG!" >nul 2>nul
    echo [Build] CMake configure complete.

    REM 刷新仓库根目录 compile_commands.json，优先使用硬链接
    if exist compile_commands.json (
        echo [Build] Exporting compile_commands.json to repo root...
        if exist "..\compile_commands.json" del /f /q "..\compile_commands.json" >nul 2>nul
        mklink /H "..\compile_commands.json" "compile_commands.json" >nul 2>nul
        if errorlevel 1 copy /y "compile_commands.json" "..\compile_commands.json" >nul
    )
)

REM ============================================================================
REM 4. Build
REM ============================================================================
set "BUILD_LOG=!BUILD_LOG_DIR!\nomoreday_build_%RANDOM%_%RANDOM%.log"
echo [Build] Building !CMAKE_BUILD_TARGETS! ^(!BUILD_TYPE!, j=!PARALLEL_JOBS!^)...
REM 首次构建前主动激活 VS 环境，避免依赖失败后的重试路径
if "!VS_ENV_ACTIVE!"=="0" (
    call :ensure_vs_env
    if errorlevel 1 exit /b 1
)
set "BUILD_ATTEMPT=1"

:RUN_BUILD
if exist "!BUILD_DONE_MARKER!" del /f /q "!BUILD_DONE_MARKER!" >nul 2>nul
if /i "!GENERATOR_NAME!"=="Ninja" (
    cmake --build . --target !CMAKE_BUILD_TARGETS! --parallel !PARALLEL_JOBS! > "!BUILD_LOG!" 2>&1
) else if /i "!ENABLE_FAST_BUILD!"=="ON" (
    cmake --build . --target !CMAKE_BUILD_TARGETS! --config !BUILD_TYPE! --parallel !PARALLEL_JOBS! -- /m:!PARALLEL_JOBS! /p:UseMultiToolTask=true /p:CL_MPCount=!PARALLEL_JOBS! > "!BUILD_LOG!" 2>&1
) else (
    cmake --build . --target !CMAKE_BUILD_TARGETS! --config !BUILD_TYPE! --parallel !PARALLEL_JOBS! -- /m:!PARALLEL_JOBS! > "!BUILD_LOG!" 2>&1
)
set "BUILD_EXIT=!errorlevel!"

REM 无修改时无需激活 VS 环境；若首次构建因缺少编译器环境失败，则激活后重试一次
if not "!BUILD_EXIT!"=="0" if "!BUILD_ATTEMPT!"=="1" if "!VS_ENV_ACTIVE!"=="0" (
    set "BUILD_ATTEMPT=2"
    echo [Build] Activating Visual Studio environment and retrying build...
    call :ensure_vs_env
    if errorlevel 1 exit /b 1
    goto :RUN_BUILD
)

:BUILD_DONE
if not "!BUILD_EXIT!"=="0" (
    type "!BUILD_LOG!" | findstr /v /i /c:"third_party"
) else (
    echo [Build] Build completed successfully.
)
if exist "!BUILD_LOG!" del /f /q "!BUILD_LOG!" >nul 2>nul

if not "!BUILD_EXIT!"=="0" exit /b !BUILD_EXIT!
echo ok> "!BUILD_DONE_MARKER!"

REM ==========================================================================
REM 5. Export compile_commands.json and optional clangd index
REM ==========================================================================
if exist "compile_commands.json" (
    if exist "..\compile_commands.json" del /f /q "..\compile_commands.json" >nul 2>nul
    mklink /H "..\compile_commands.json" "compile_commands.json" >nul 2>nul
    if errorlevel 1 (
        echo [Build] Hardlink unavailable, copying compile_commands.json...
        copy /y "compile_commands.json" "..\compile_commands.json" >nul
        if errorlevel 1 (
            echo [Build] ERROR: Failed to export compile_commands.json
            exit /b 1
        )
    )
) else (
    echo [Build] Warning: compile_commands.json not found in build directory.
    if /i "!GENERATE_CLANGD_INDEX!"=="ON" (
        where /q ninja
        if errorlevel 1 (
            echo [Build] ERROR: Missing compile_commands.json and Ninja is not available.
            echo [Build] Install Ninja or use a generator that emits compile_commands.json.
            exit /b 1
        )

        echo [Build] Generating compile_commands.json via fallback Ninja configure...
        cmake -S .. -B ..\build_clangd_index -G Ninja -DCMAKE_BUILD_TYPE=!BUILD_TYPE! -DCMAKE_EXPORT_COMPILE_COMMANDS=ON -DCMAKE_POLICY_VERSION_MINIMUM=3.5 -DBUILD_TESTING=OFF -DNMD_FULL_PDB=!ENABLE_FULL_PDB! -DNMD_ENABLE_COMPILER_CACHE=!ENABLE_COMPILER_CACHE! -DNMD_COMPILER_CACHE_TOOL=!COMPILER_CACHE_TOOL! -DNMD_CCACHE_DEFAULT_PATH:FILEPATH=!CCACHE_FALLBACK_EXE!
        if errorlevel 1 (
            echo [Build] ERROR: Fallback Ninja configure failed.
            exit /b 1
        )
        if not exist "..\build_clangd_index\compile_commands.json" (
            echo [Build] ERROR: Fallback build did not produce compile_commands.json.
            exit /b 1
        )

        copy /y "..\build_clangd_index\compile_commands.json" "..\compile_commands.json" >nul
        if errorlevel 1 (
            echo [Build] ERROR: Failed to export fallback compile_commands.json
            exit /b 1
        )
        echo [Build] Exported fallback compile_commands.json to repo root.
    )
)

if /i "!GENERATE_CLANGD_INDEX!"=="ON" (
    if not exist "!CLANGD_INDEXER_EXE!" (
        echo [Build] ERROR: clangd-indexer not found: !CLANGD_INDEXER_EXE!
        echo [Build] Install LLVM to D:\Program Files\LLVM or update CLANGD_INDEXER_EXE in build.bat.
        exit /b 1
    )
    if not exist "..\compile_commands.json" (
        echo [Build] ERROR: Missing ..\compile_commands.json for clangd-indexer.
        exit /b 1
    )

    echo [Build] Generating !CLANGD_INDEX_FILE! with guarded clangd-indexer flow...
    python "..\scripts\guard_clangd_index.py" --indexer "!CLANGD_INDEXER_EXE!" --compile-commands "..\compile_commands.json" --output "..\!CLANGD_INDEX_FILE!"
    if errorlevel 1 (
        echo [Build] ERROR: Guarded clangd index generation failed.
        exit /b 1
    )
    echo [Build] Wrote ..\!CLANGD_INDEX_FILE!
)

REM ============================================================================
REM 6. Post-Build Notes (Tests via CTest only)
REM ============================================================================
echo [Test] Test execution is managed separately via CTest.
echo [Test] Examples:
echo [Test]   ctest --test-dir !BUILD_DIR! -C RelWithDebInfo -L ci --output-on-failure
echo [Test]   ctest --test-dir !BUILD_DIR! -C RelWithDebInfo -L integration --output-on-failure
echo [Test]   ctest --test-dir !BUILD_DIR! -C Release -L performance --output-on-failure

if "!RUN_GATE!"=="ON" (
    echo.
    echo ============================================================
    echo [Gate] Running V3 release gate runner...
    echo ============================================================
    pushd ..
    set "GATE_ARGS=--build-dir !BUILD_DIR! --config !BUILD_TYPE! --output-dir bin/release_gate --allow-missing-screenshots"
    python scripts\v3_release_gate.py !GATE_ARGS!
    set "GATE_EXIT=!errorlevel!"
    popd
    if not "!GATE_EXIT!"=="0" (
        echo [Gate] V3 release gate FAILED!
        exit /b 1
    )
)

if "!RUN_COMBAT_GATE!"=="ON" (
    echo.
    echo ============================================================
    echo [Gate] Running Combat release gate runner...
    echo ============================================================
    pushd ..
    set "COMBAT_GATE_ARGS=--mode !COMBAT_GATE_MODE! --build-dir !BUILD_DIR! --ctest-config !BUILD_TYPE! --performance-config Release --output-dir bin/combat_gate"
    python scripts\combat_release_gate.py !COMBAT_GATE_ARGS!
    set "COMBAT_GATE_EXIT=!errorlevel!"
    popd
    if not "!COMBAT_GATE_EXIT!"=="0" (
        echo [Gate] Combat release gate FAILED!
        exit /b 1
    )
)

echo.
echo [Build] All steps completed successfully!
cd ..
goto :eof

:ensure_vs_env
if "!VS_ENV_ACTIVE!"=="1" exit /b 0
if not defined VS_INSTALL_DIR (
    echo [Build] Warning: No supported Visual Studio installation found.
    exit /b 1
)
if not exist "!VS_INSTALL_DIR!\VC\Auxiliary\Build\vcvars64.bat" (
    echo [Build] Warning: vcvars64.bat not found.
    exit /b 1
)
if defined VS_ENV_CACHE if exist "!VS_ENV_CACHE!" (
    call "!VS_ENV_CACHE!" >nul 2>&1
    where cl.exe >nul 2>&1
    if not errorlevel 1 (
        set "VS_ENV_ACTIVE=1"
        exit /b 0
    )
)
echo [Build] Activating Visual Studio x64 environment...
call "!VS_INSTALL_DIR!\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 (
    echo [Build] Warning: Failed to run vcvars64.bat.
    exit /b 1
)
if defined VS_ENV_CACHE (
    for %%D in ("!VS_ENV_CACHE!") do set "VS_ENV_CACHE_DIR=%%~dpD"
    if not exist "!VS_ENV_CACHE_DIR!" mkdir "!VS_ENV_CACHE_DIR!" >nul 2>nul
    > "!VS_ENV_CACHE!" (
        echo @echo off
        echo set "PATH=!PATH!"
        echo set "INCLUDE=!INCLUDE!"
        echo set "LIB=!LIB!"
        echo set "LIBPATH=!LIBPATH!"
        echo set "VCINSTALLDIR=!VCINSTALLDIR!"
        echo set "VCToolsInstallDir=!VCToolsInstallDir!"
        echo set "VCToolsVersion=!VCToolsVersion!"
        echo set "VSINSTALLDIR=!VSINSTALLDIR!"
        echo set "VisualStudioVersion=!VisualStudioVersion!"
        echo set "WindowsSdkDir=!WindowsSdkDir!"
        echo set "WindowsSDKVersion=!WindowsSDKVersion!"
        echo set "UniversalCRTSdkDir=!UniversalCRTSdkDir!"
        echo set "UCRTVersion=!UCRTVersion!"
        echo set "Platform=!Platform!"
        echo set "VSCMD_ARG_TGT_ARCH=!VSCMD_ARG_TGT_ARCH!"
    )
)
set "VS_ENV_ACTIVE=1"
exit /b 0

:run_quiet_step
setlocal
set "STEP_LABEL=%~1"
set "STEP_FAIL=%~2"
set "STEP_LOG=%BUILD_LOG_DIR%\nomoreday_step_%RANDOM%_%RANDOM%.log"
echo [Build] %STEP_LABEL%...
cmd /c "%~3" > "%STEP_LOG%" 2>&1
set "STEP_EXIT=%errorlevel%"
if not "%STEP_EXIT%"=="0" (
    type "%STEP_LOG%"
    if exist "%STEP_LOG%" del /f /q "%STEP_LOG%" >nul 2>nul
    echo [Build] %STEP_FAIL%
    endlocal & exit /b %STEP_EXIT%
)
if exist "%STEP_LOG%" del /f /q "%STEP_LOG%" >nul 2>nul
echo [Build] OK: %STEP_LABEL%.
endlocal & exit /b 0
