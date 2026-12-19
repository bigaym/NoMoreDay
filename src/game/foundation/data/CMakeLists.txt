# NoMoreDayGameData: the game data-registry static library (bottom layer).
#
# Owns the data registries (Astrolabe, Biome, BladeMastery, Buff, MonsterAffix,
# Resonance, Skill, TalentLoader) plus TalentLayoutService, which was moved
# here from systems/skill in M3.5 to break the data<->skill cycle. Data uses only L0 contracts headers and has no
# contract-header dependency and does not reference combat or skill systems.

add_library(NoMoreDayGameData STATIC
    AstrolabeRegistry.cpp
    BiomeRegistry.cpp
    BladeMasteryRegistry.cpp
    BuffRegistry.cpp
    MonsterAffixRegistry.cpp
    ResonanceCalculator.cpp
    SkillRegistry.cpp
    SkillMechanicsRegistry.cpp
    SkillScrollRegistry.cpp
    StatusSkillRegistry.cpp
    TalentLayoutService.cpp
    TalentLoader.cpp
)

target_link_libraries(NoMoreDayGameData
    PUBLIC
    NoMoreDayCore
    raylib
    glfw
    spdlog::spdlog
    EnTT::EnTT
    Taskflow
    xsimd
    PRIVATE
    NoMoreDayGameContractsCore
    NoMoreDayEngineResource
)


target_link_libraries(NoMoreDayGameData PRIVATE NoMoreDayAnalyzeFlags)

target_link_libraries(NoMoreDayGameData PUBLIC NoMoreDayCommonCompileOptions)

target_precompile_headers(NoMoreDayGameData REUSE_FROM NoMoreDayGamePch)
nmd_enable_source_debug_info(NoMoreDayGameData)
add_dependencies(NoMoreDayGameData GenerateTags)
