# NoMoreDayGameStats: the game stats/attribute static library.
#
# Owns stats/AttributePipeline.cpp. It depends on the contract headers
# (CombatFormula.hpp via NoMoreDayGameContractsCore) and on the data/utility
# layers (SkillRegistry, MonsterScaling). Modifier- and blade-service symbols
# it references live in the NoMoreDayGame aggregate and resolve at final link.

add_library(NoMoreDayGameStats STATIC
    AttributePipeline.cpp
)

target_link_libraries(NoMoreDayGameStats
    PUBLIC
    NoMoreDayGameData
    NoMoreDayCore
    raylib
    glfw
    spdlog::spdlog
    EnTT::EnTT
    Taskflow
    xsimd
    Tracy
    PRIVATE
    NoMoreDayGameContractsCore
    NoMoreDayGameUtils
)
target_link_libraries(NoMoreDayGameStats PRIVATE NoMoreDayAnalyzeFlags)

target_link_libraries(NoMoreDayGameStats PUBLIC NoMoreDayCommonCompileOptions)

target_precompile_headers(NoMoreDayGameStats REUSE_FROM NoMoreDayGamePch)
nmd_enable_source_debug_info(NoMoreDayGameStats)
add_dependencies(NoMoreDayGameStats GenerateTags)
