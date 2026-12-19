# NoMoreDayGameModifier: the modifier adapter / evaluator static library
# (middle layer, M4). Owns EquipmentModifierAdapter, MapModifierAdapter,
# ModifierEvaluator, ModifierRuntimeRegistry, ModifierSchemaV2Validation,
# MonsterModifierAdapter, SkillSpecModifierAdapter, TalentModifierAdapter.
# Depends only on the data sub-target below it (design §5.4 middle band).

add_library(NoMoreDayGameModifier STATIC
    EquipmentModifierAdapter.cpp
    MapModifierAdapter.cpp
    ModifierEvaluator.cpp
    ModifierRuntimeRegistry.cpp
    ModifierSchemaV2Validation.cpp
    MonsterModifierAdapter.cpp
    SkillSpecModifierAdapter.cpp
    TalentModifierAdapter.cpp
)

target_link_libraries(NoMoreDayGameModifier
    PUBLIC
    NoMoreDayGameData
    NoMoreDayCore
    raylib
    glfw
    spdlog::spdlog
    EnTT::EnTT
    Taskflow
    xsimd
    PRIVATE
    NoMoreDayGameContractsCore
    NoMoreDayGameStats
)
target_link_libraries(NoMoreDayGameModifier PRIVATE NoMoreDayAnalyzeFlags)

target_link_libraries(NoMoreDayGameModifier PUBLIC NoMoreDayCommonCompileOptions)

target_precompile_headers(NoMoreDayGameModifier REUSE_FROM NoMoreDayGamePch)
nmd_enable_source_debug_info(NoMoreDayGameModifier)
add_dependencies(NoMoreDayGameModifier GenerateTags)
