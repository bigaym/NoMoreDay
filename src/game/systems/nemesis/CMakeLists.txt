# NoMoreDayGameNemesis: the nemesis static library (middle layer, M4).
# Owns FactionAggroSystem, NemesisGenerator (systems/nemesis).
# Depends on data + contracts (design §5.4 middle band).

add_library(NoMoreDayGameNemesis STATIC
    FactionAggroSystem.cpp
    NemesisGenerator.cpp
)

target_link_libraries(NoMoreDayGameNemesis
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
    NoMoreDayGameContracts
)
target_link_libraries(NoMoreDayGameNemesis PRIVATE NoMoreDayAnalyzeFlags)

target_link_libraries(NoMoreDayGameNemesis PUBLIC NoMoreDayCommonCompileOptions)

target_precompile_headers(NoMoreDayGameNemesis REUSE_FROM NoMoreDayGamePch)
nmd_enable_source_debug_info(NoMoreDayGameNemesis)
add_dependencies(NoMoreDayGameNemesis GenerateTags)
