# NoMoreDayGameContracts: the game contract-layer static library.
#
# Owns the contract implementations that gameplay domains depend on through
# headers only: CombatEventDispatcher, CombatTelemetry, ProcBudgetManager,
# CombatAntiMeta, StatsSystem, and DamageResolutionHooks (M3.2/M3.3). The
# contract headers themselves (CombatEvents.hpp, CombatFormula.hpp,
# DamagePipelineTypes.hpp, DamageResolutionHooks.hpp) are carried by the
# NoMoreDayGameContractsCore INTERFACE target in contracts/.
#
# This directory is added AFTER data/utils/stats by the parent so it
# can PUBLIC-link those bottom sub-targets (design §5.3 Phase A, R3: the
# contract layer sits above data). StatsSystem.cpp additionally references
# engine render symbols (GPUParticleSystem) and registry/GroupRegistry.hpp from
# the aggregate; NoMoreDayEngine is linked PRIVATE so the symbol resolves at
# final link without exposing engine APIs through the contract interface.

add_library(NoMoreDayGameContracts STATIC
    AilmentResolutionHooks.cpp
    ModifierWatchHooks.cpp
    StatSourceContributor.cpp
    CombatAntiMeta.cpp
    CombatEventDispatcher.cpp
    CombatTelemetry.cpp
    ProcBudgetManager.cpp
    StatsSystem.cpp
    DamageResolutionHooks.cpp
)

target_link_libraries(NoMoreDayGameContracts
    PUBLIC
    NoMoreDayGameContractsCore
    NoMoreDayGameData
    NoMoreDayCore
    raylib
    glfw
    spdlog::spdlog
    EnTT::EnTT
    Taskflow
    xsimd
    PRIVATE
    NoMoreDayGameStats
    NoMoreDayGameUtils
    NoMoreDayEngineSystems
)

target_link_libraries(NoMoreDayGameContracts PRIVATE NoMoreDayAnalyzeFlags)

target_link_libraries(NoMoreDayGameContracts PUBLIC NoMoreDayCommonCompileOptions)

target_precompile_headers(NoMoreDayGameContracts REUSE_FROM NoMoreDayGamePch)
nmd_enable_source_debug_info(NoMoreDayGameContracts)
add_dependencies(NoMoreDayGameContracts GenerateTags)
