# NoMoreDayGameSkill: the skill / summon static library (middle layer, M4).
# Owns AstrolabeSystem, BehaviorInjectionRegistry, BladeMasteryService,
# BladeResourceService, ProjectileSystem, ShadowSystem,
# SkillCastConstraintService, SkillDisplayPreviewService, SkillSystem,
# SummonAISystem, SummonCombatBridge, SummonLifecycleSystem, SummonSystem.
# TalentLayoutService lives in data. Skill talks to combat only through the
# contract layer (design §5.4 middle band, hook inversion).
# Depends on contracts-core/contracts/data/modifier + engine.

add_library(NoMoreDayGameSkill STATIC
    AreaFieldDeliverySystem.cpp
    CapabilityAssembler.cpp
    AstrolabeSystem.cpp
    BeamChannelDeliverySystem.cpp
    BehaviorInjectionRegistry.cpp
    BladeMasteryService.cpp
    BladeResourceService.cpp
    BoomerangDeliverySystem.cpp
    ChainBranchDeliverySystem.cpp
    DataDrivenSkillExecutor.cpp
    ElementPathSystem.cpp
    MobilityDeliverySystem.cpp
    OrbitingSentinelDeliverySystem.cpp
    PassiveMechanismSystem.cpp
    PersistentCooldownService.cpp
    PersistentFieldSystem.cpp
    ProcEngine.cpp
    ProjectileSystem.cpp
    ShadowDuplicationHook.cpp
    ShadowSystem.cpp
    SkillCastConstraintService.cpp
    SkillDisplayPreviewService.cpp
    SkillProfileResolve.cpp
    SkillBehaviorRegistry.cpp
    SkillSpecializationBaker.cpp
    SkillStatusService.cpp
    SkillSystem.cpp
    SkillSystemCast.cpp
    SkillSystemInput.cpp
    SkillSystemCastCost.cpp
    SkillSystemCastFinalize.cpp
    SkillSystemShadow.cpp
    SkillSystemShadowSetup.cpp
    SkillSystemBladeUtils.cpp
    SkillSystemCastHelpers.cpp
    SkillSystemShadowEcho.cpp
    SkillSystemShadowClone.cpp
    SkillSystemHooks.cpp
    SkillSystemHitHook.cpp
    SkillSystemHitTrigger.cpp
    SkillSystemHitTriggerDispatch.cpp
    SkillSystemProcHooks.cpp
    SkillSystemState.cpp
    SkillSystemCooldown.cpp
    SkillSystemWhirlwind.cpp
    SkillSystemTalents.cpp
    SkillSystemUpdate.cpp
    SkillSystemUpdateFormation.cpp
    SkillSystemUpdateDelivery.cpp
    StatSourceContributor.cpp
    SkillTrialService.cpp
    SummonAISystem.cpp
    SummonCombatBridge.cpp
    SummonLifecycleSystem.cpp
    SummonSystem.cpp
)

target_link_libraries(NoMoreDayGameSkill
    PUBLIC
    NoMoreDayGameContracts
    NoMoreDayGameContractsCore
    NoMoreDayGameData
    NoMoreDayGamePhysics
    NoMoreDayEngineRenderCore
    NoMoreDayEngineSystems
    NoMoreDayCore
    raylib
    glfw
    spdlog::spdlog
    EnTT::EnTT
    Taskflow
    xsimd
    Tracy
    PRIVATE
    NoMoreDayGameModifier
    NoMoreDayGameStats
    NoMoreDayGameUtils
    NoMoreDayGameWorld
)
target_link_libraries(NoMoreDayGameSkill PRIVATE NoMoreDayAnalyzeFlags)

target_link_libraries(NoMoreDayGameSkill PUBLIC NoMoreDayCommonCompileOptions)

target_precompile_headers(NoMoreDayGameSkill REUSE_FROM NoMoreDayGamePch)
nmd_enable_source_debug_info(NoMoreDayGameSkill)
add_dependencies(NoMoreDayGameSkill GenerateTags)
