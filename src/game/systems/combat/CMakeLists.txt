# NoMoreDayGameCombat: the combat static library (upper layer, M4).
# Owns the remaining systems/combat sources: AilmentEngine,
# BossFrameworkSystem, CombatHistorySystem, CombatSystem,
# DamageMitigationService, DamagePipeline, EffectSystem, EliteModifierSystem,
# EndgameModifierContract, HazardSystem, MovementStanceSystem,
# ProgressionSystem, VisualFXSystem, XPAwardingSystem.
# The combat-domain hooks already sunk into contracts
# (CombatAntiMeta/CombatEventDispatcher/CombatTelemetry/ProcBudgetManager/
# StatsSystem/DamageResolutionHooks) are NOT compiled here — they live in
# NoMoreDayGameContracts (contracts/impl). DamagePipeline/CombatSystem go
# through skill via hooks; hazard damage resolves against world.
# Depends on skill/world/stats/contracts/data/utils + engine.

add_library(NoMoreDayGameCombat STATIC
    AilmentEngine.cpp
    BossFrameworkSystem.cpp
    CombatHistorySystem.cpp
    CombatHooks.cpp
    CombatSystem.cpp
    DamageMitigationService.cpp
    DamagePipeline.cpp
    damage/DamageConditions.cpp
    damage/DamageInterceptors.cpp
    EffectSystem.cpp
    EliteModifierSystem.cpp
    EndgameModifierContract.cpp
    HazardSystem.cpp
    MovementStanceSystem.cpp
    ProgressionSystem.cpp
    VisualFXSystem.cpp
    XPAwardingSystem.cpp
)

target_link_libraries(NoMoreDayGameCombat
    PUBLIC
    NoMoreDayGameContracts
    NoMoreDayGameContractsCore
    NoMoreDayGameData
    NoMoreDayGameModifier
    NoMoreDayGamePhysics
    NoMoreDayGameUtils
    NoMoreDayGameWorld
    NoMoreDayEngineRenderCore
    NoMoreDayEngineSystems
    NoMoreDayCore
    raylib
    glfw
    spdlog::spdlog
    EnTT::EnTT
    Taskflow
    xsimd
    PRIVATE
    NoMoreDayGameSkill
    NoMoreDayGameStats
    NoMoreDayEngineVfx
)
target_link_libraries(NoMoreDayGameCombat PRIVATE NoMoreDayAnalyzeFlags)

target_link_libraries(NoMoreDayGameCombat PUBLIC NoMoreDayCommonCompileOptions)

target_precompile_headers(NoMoreDayGameCombat REUSE_FROM NoMoreDayGamePch)
nmd_enable_source_debug_info(NoMoreDayGameCombat)
add_dependencies(NoMoreDayGameCombat GenerateTags)
