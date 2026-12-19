# === Test Runners ===

# 按测试目录拆分可执行文件，避免单个测试二进制在每次链接时搬运全部用例。
file(GLOB_RECURSE TEST_SOURCES_UNIT CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/unit/*.cpp"
)
file(GLOB_RECURSE TEST_SOURCES_INTEGRATION CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/integration/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/functional/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/game/*.cpp"
)
file(GLOB_RECURSE TEST_SOURCES_TECH CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/tech/*.cpp"
)
file(GLOB_RECURSE TEST_SOURCES_PERF CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/performance/*.cpp"
)
set(TEST_MAIN_SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/main.cpp")

# 测试共享 PCH 宿主：所有测试目标复用同一份精简 PCH 与测试编译选项。
add_library(NoMoreDayTestPch STATIC NoMoreDayTestPch.cpp)
target_include_directories(NoMoreDayTestPch PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_include_directories(NoMoreDayTestPch SYSTEM PRIVATE
    ${CMAKE_SOURCE_DIR}/third_party/doctest
    ${CMAKE_SOURCE_DIR}/third_party/entt
)
target_link_libraries(NoMoreDayTestPch PRIVATE
    NoMoreDayCommonCompileOptions
    NoMoreDayCore
    NoMoreDayEngine
    NoMoreDayGame
    NoMoreDayApp
)
if(MSVC)
    target_compile_options(NoMoreDayTestPch PRIVATE /bigobj /GR-)
    if(NMD_TEST_DEBUG_INFO AND NOT ENABLE_ASAN)
        set_property(TARGET NoMoreDayTestPch PROPERTY MSVC_DEBUG_INFORMATION_FORMAT
            "$<$<CONFIG:RelWithDebInfo>:Embedded>"
        )
    endif()
endif()
target_precompile_headers(NoMoreDayTestPch PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/test_pch.hpp)

# 测试公共夹具独立成库，业务依赖只在 TestCommon.cpp 中编译。
add_library(NoMoreDayTestSupport STATIC TestCommon.cpp)
target_include_directories(NoMoreDayTestSupport PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
set_target_properties(NoMoreDayTestSupport PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL"
)
target_include_directories(NoMoreDayTestSupport SYSTEM PRIVATE ${CMAKE_SOURCE_DIR}/third_party/doctest)
target_link_libraries(NoMoreDayTestSupport PRIVATE
    NoMoreDayTestPch
    NoMoreDayCommonCompileOptions
    NoMoreDayCore
    NoMoreDayGame
)
if(MSVC)
    target_compile_options(NoMoreDayTestSupport PRIVATE /bigobj /GR-)
    if(NMD_TEST_DEBUG_INFO AND NOT ENABLE_ASAN)
        set_property(TARGET NoMoreDayTestSupport PROPERTY MSVC_DEBUG_INFORMATION_FORMAT
            "$<$<CONFIG:RelWithDebInfo>:Embedded>"
        )
    endif()
endif()
if(MSVC)
    if(NMD_TEST_DEBUG_INFO)
        if(ENABLE_ASAN)
            target_link_options(NoMoreDayTestSupport PRIVATE
                $<$<CONFIG:RelWithDebInfo>:/DEBUG:FULL /INCREMENTAL:NO>
            )
        else()
            target_link_options(NoMoreDayTestSupport PRIVATE
                $<$<CONFIG:RelWithDebInfo>:/DEBUG:FASTLINK /INCREMENTAL>
            )
        endif()
    else()
        target_link_options(NoMoreDayTestSupport PRIVATE
            $<$<CONFIG:RelWithDebInfo>:/DEBUG:NONE /INCREMENTAL:NO>
        )
    endif()
endif()
target_precompile_headers(NoMoreDayTestSupport REUSE_FROM NoMoreDayTestPch)

option(NMD_BUILD_PERF_TESTS "Build the performance test executable" ON)

set(NMD_TEST_EXECUTABLE_TARGETS)
set(NMD_TEST_EXECUTABLE_SUFFIXES)

# 统一测试可执行文件配置，保证四个目标与 PCH 宿主使用一致的编译参数。
function(nmd_add_test_executable target)
    add_executable(${target} ${TEST_MAIN_SOURCE} ${ARGN})
    target_include_directories(${target} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_include_directories(${target} SYSTEM PRIVATE
        ${CMAKE_SOURCE_DIR}/third_party/doctest
        ${CMAKE_SOURCE_DIR}/third_party/entt
    )
    target_link_libraries(${target} PRIVATE
        NoMoreDayTestSupport
        NoMoreDayTestPch
        NoMoreDayCommonCompileOptions
        SkillBehaviors
    )
    target_precompile_headers(${target} REUSE_FROM NoMoreDayTestPch)

    set_target_properties(${target} PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${OUTPUT_BIN_DIR}"
        RUNTIME_OUTPUT_DIRECTORY_DEBUG "${OUTPUT_BIN_DIR}"
        RUNTIME_OUTPUT_DIRECTORY_RELEASE "${OUTPUT_BIN_DIR}"
        RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO "${OUTPUT_BIN_DIR}"
        RUNTIME_OUTPUT_DIRECTORY_MINSIZEREL "${OUTPUT_BIN_DIR}"
    )

    if(MSVC)
        target_compile_options(${target} PRIVATE /bigobj /GR-)
        if(NMD_TEST_DEBUG_INFO AND NOT ENABLE_ASAN)
            set_property(TARGET ${target} PROPERTY MSVC_DEBUG_INFORMATION_FORMAT
                "$<$<CONFIG:RelWithDebInfo>:Embedded>"
            )
        endif()
    endif()

    if(MSVC AND ENABLE_RUNTIME_OPT)
        target_link_options(${target} PRIVATE
            $<$<CONFIG:Release>:/OPT:REF /OPT:ICF>
        )
    endif()

    if(MSVC)
        if(NMD_TEST_DEBUG_INFO)
            if(ENABLE_ASAN)
                target_link_options(${target} PRIVATE
                    $<$<CONFIG:RelWithDebInfo>:/DEBUG:FULL /INCREMENTAL:NO>
                )
            else()
                target_link_options(${target} PRIVATE
                    $<$<CONFIG:RelWithDebInfo>:/DEBUG:FASTLINK /INCREMENTAL>
                )
            endif()
        else()
            target_link_options(${target} PRIVATE
                $<$<CONFIG:RelWithDebInfo>:/DEBUG:NONE /INCREMENTAL:NO>
            )
        endif()
    endif()
endfunction()

nmd_add_test_executable(NoMoreDayTests_Unit ${TEST_SOURCES_UNIT})
target_link_libraries(NoMoreDayTests_Unit PRIVATE NoMoreDayGame)
list(APPEND NMD_TEST_EXECUTABLE_TARGETS NoMoreDayTests_Unit)
list(APPEND NMD_TEST_EXECUTABLE_SUFFIXES Unit)

nmd_add_test_executable(NoMoreDayTests_Integration ${TEST_SOURCES_INTEGRATION})
target_link_libraries(NoMoreDayTests_Integration PRIVATE NoMoreDayApp)
list(APPEND NMD_TEST_EXECUTABLE_TARGETS NoMoreDayTests_Integration)
list(APPEND NMD_TEST_EXECUTABLE_SUFFIXES Integration)

nmd_add_test_executable(NoMoreDayTests_Tech ${TEST_SOURCES_TECH})
target_link_libraries(NoMoreDayTests_Tech PRIVATE NoMoreDayApp)
list(APPEND NMD_TEST_EXECUTABLE_TARGETS NoMoreDayTests_Tech)
list(APPEND NMD_TEST_EXECUTABLE_SUFFIXES Tech)

if(NMD_BUILD_PERF_TESTS)
    nmd_add_test_executable(NoMoreDayTests_Perf ${TEST_SOURCES_PERF})
    target_link_libraries(NoMoreDayTests_Perf PRIVATE NoMoreDayApp)
    list(APPEND NMD_TEST_EXECUTABLE_TARGETS NoMoreDayTests_Perf)
    list(APPEND NMD_TEST_EXECUTABLE_SUFFIXES Perf)
endif()

# 保留聚合目标，旧的构建脚本可以继续按 NoMoreDayTests 目标构建全部测试。
add_custom_target(NoMoreDayTests DEPENDS ${NMD_TEST_EXECUTABLE_TARGETS})

# 每条 doctest 命令按可执行文件复制到 CTest；名称追加对应后缀以便区分。
function(nmd_add_test_matrix name)
    cmake_parse_arguments(ARG "RUN_SERIAL"
        "TIMEOUT;WORKING_DIRECTORY;RESOURCE_LOCK;ENVIRONMENT;CONFIGURATIONS;LABELS"
        "" ${ARGN}
    )
    list(LENGTH NMD_TEST_EXECUTABLE_TARGETS _nmd_test_count)
    math(EXPR _nmd_test_last "${_nmd_test_count} - 1")
    foreach(_nmd_test_index RANGE ${_nmd_test_last})
        list(GET NMD_TEST_EXECUTABLE_TARGETS ${_nmd_test_index} _nmd_test_target)
        list(GET NMD_TEST_EXECUTABLE_SUFFIXES ${_nmd_test_index} _nmd_test_suffix)
        set(_nmd_test_ctest_name "${name}.${_nmd_test_suffix}")
        add_test(NAME "${_nmd_test_ctest_name}"
            COMMAND ${_nmd_test_target} ${ARG_UNPARSED_ARGUMENTS}
        )
        set_tests_properties("${_nmd_test_ctest_name}" PROPERTIES
            LABELS "${ARG_LABELS}"
            WORKING_DIRECTORY "${ARG_WORKING_DIRECTORY}"
            TIMEOUT "${ARG_TIMEOUT}"
        )
        if(ARG_RUN_SERIAL)
            set_tests_properties("${_nmd_test_ctest_name}" PROPERTIES RUN_SERIAL ON)
        endif()
        if(DEFINED ARG_RESOURCE_LOCK)
            set_tests_properties("${_nmd_test_ctest_name}" PROPERTIES RESOURCE_LOCK "${ARG_RESOURCE_LOCK}")
        endif()
        if(DEFINED ARG_ENVIRONMENT)
            set_tests_properties("${_nmd_test_ctest_name}" PROPERTIES ENVIRONMENT "${ARG_ENVIRONMENT}")
        endif()
        if(DEFINED ARG_CONFIGURATIONS)
            set_tests_properties("${_nmd_test_ctest_name}" PROPERTIES CONFIGURATIONS "${ARG_CONFIGURATIONS}")
        endif()
    endforeach()
endfunction()

option(NMD_ENABLE_CTEST_INTEGRATION "Register doctest groups into CTest" ON)
if(BUILD_TESTING AND NMD_ENABLE_CTEST_INTEGRATION)
    nmd_add_test_matrix(nmd.tests.ci.nonperf
        --test-case-exclude=*Performance*,*GPU-Diagnostic*
        LABELS "ci;nonperf"
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
        TIMEOUT 900
    )

    nmd_add_test_matrix(nmd.tests.performance
        --test-case=*Performance*
        LABELS "performance"
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
        TIMEOUT 1200
    )

    nmd_add_test_matrix(SkillFrameworkV2Benchmark
        --test-case=*SkillFrameworkV2Benchmark*
        LABELS "ci;performance"
        CONFIGURATIONS "Release;RelWithDebInfo"
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
        TIMEOUT 300
    )

    nmd_add_test_matrix(nmd.tests.unit
        --test-case=[Unit]*
        LABELS "unit"
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
        TIMEOUT 600
    )

    nmd_add_test_matrix(nmd.tests.integration
        --test-case=[Integration]*
        LABELS "integration"
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
        TIMEOUT 900
    )

    # --- W6 (M0-C): GPU gate test stratification ---
    # The RunGate offscreen matrix and S7b paired capture are contract/diagnostic
    # only: they run against a 1x1 hidden context + GameplayRuntimeHarness and
    # are NOT production evidence (production gate = NoMoreDay.exe --gpu-gate,
    # see nmd.tests.gpu.hardware below). They are removed from broad
    # ci;nonperf and generic integration via the [GPU-Diagnostic] prefix.

    nmd_add_test_matrix(nmd.tests.gpu.contract
        --test-case=*GPU Hardware Validation Gate*,*S7a*
        --test-case-exclude=*GPU-Diagnostic*
        LABELS "gpu;contract"
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
        TIMEOUT 600
    )

    # Diagnostic matrix/S7b with a minimal non-exhaustive sample budget.
    nmd_add_test_matrix(nmd.tests.gpu.diagnostic
        --test-case=*GPU-Diagnostic*
        LABELS "gpu;diagnostic"
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
        TIMEOUT 300
        ENVIRONMENT "NMD_GATE_SAMPLES=3;NMD_GATE_TOGGLE_LOOPS=1;NMD_GATE_STRESS=0"
    )

    # W6.6 (M0-C): opt-in production hardware gate job. Runs the real game
    # binary (NoMoreDay.exe --gpu-gate) through the Python runner; the runner
    # only passes on return_code==0 AND schema valid AND exact status=="GO".
    # Serial + resource-locked; NOT part of the default ci/integration/unit
    # label sets. Requires a real GPU - registered here so the job exists even
    # when no machine with hardware gate conditions is attached; it must not be
    # faked as a local run. 该测试启动正式游戏可执行文件，不复制到测试 exe 矩阵。
    add_test(NAME nmd.tests.gpu.hardware
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/scripts/gpu_hardware_validation_gate.py
                --test-exe $<TARGET_FILE:NoMoreDay>
                --revision local-gpu-hardware
    )
    set_tests_properties(nmd.tests.gpu.hardware PROPERTIES
        LABELS "gpu-hardware"
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
        TIMEOUT 900
        RUN_SERIAL ON
        RESOURCE_LOCK gpu-hardware
    )

    nmd_add_test_matrix(nmd.tests.progression.unit
        --test-case=[Unit]*Progression*
        LABELS "unit;progression;module-gate"
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
        TIMEOUT 600
    )

    nmd_add_test_matrix(nmd.tests.progression.integration
        --test-case=[Integration]*Progression*
        LABELS "integration;progression;module-gate"
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
        TIMEOUT 900
    )

    nmd_add_test_matrix(nmd.tests.ui.unit
        --test-case=[Unit]*UI*
        LABELS "unit;ui;module-gate"
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
        TIMEOUT 600
    )

    nmd_add_test_matrix(nmd.tests.ui.integration
        --test-case=[Integration]*UI*
        LABELS "integration;ui;module-gate"
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
        TIMEOUT 900
    )

    nmd_add_test_matrix(nmd.tests.item.unit
        --test-case=[Unit]*Item*
        LABELS "unit;item;module-gate"
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
        TIMEOUT 600
    )

    nmd_add_test_matrix(nmd.tests.combat.unit
        --test-case=[Unit]*Combat*
        LABELS "unit;combat;module-gate"
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
        TIMEOUT 600
    )

    nmd_add_test_matrix(nmd.tests.combat.integration
        --test-case=[Integration]*Combat*
        LABELS "integration;combat;module-gate"
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
        TIMEOUT 900
    )

    nmd_add_test_matrix(nmd.tests.skill.unit
        --test-case=[Unit]*Skill*
        LABELS "unit;skill;module-gate"
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
        TIMEOUT 600
    )

    nmd_add_test_matrix(nmd.tests.skill.integration
        --test-case=[Integration]*Skill*
        LABELS "integration;skill;module-gate"
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
        TIMEOUT 900
    )

    nmd_add_test_matrix(nmd.tests.world.unit
        --test-case=[Unit]*World*
        LABELS "unit;world;module-gate"
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
        TIMEOUT 600
    )

    nmd_add_test_matrix(nmd.tests.ai.unit
        --test-case=[Unit]*AI*
        LABELS "unit;ai;module-gate"
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
        TIMEOUT 600
    )

    nmd_add_test_matrix(nmd.tests.ai.integration
        --test-case=[Integration]*AI*
        LABELS "integration;ai;module-gate"
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
        TIMEOUT 900
    )

    # 游戏闭环完善 Wave 1：直注册到对应可执行文件，避免复制到无关测试矩阵。
    add_test(NAME nmd.tests.closure.Unit
        COMMAND NoMoreDayTests_Unit --test-case=[Unit]*GameLoopClosure*
    )
    set_tests_properties(nmd.tests.closure.Unit PROPERTIES
        LABELS "unit;closure"
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
        TIMEOUT 600
    )

    if(NMD_BUILD_PERF_TESTS)
        add_test(NAME nmd.tests.closure.Performance
            COMMAND NoMoreDayTests_Perf --test-case=[Performance]*GameLoopClosure*
        )
        set_tests_properties(nmd.tests.closure.Performance PROPERTIES
            LABELS "performance;closure"
            WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
            TIMEOUT 600
        )
    endif()
endif()
