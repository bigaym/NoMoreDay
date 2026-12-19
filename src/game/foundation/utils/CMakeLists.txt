# NoMoreDayGameUtils: the game utility static library (bottom layer).
#
# Currently owns utils/MonsterScaling.cpp, which has no dependency on any other
# game layer. Additional game utilities land here in later milestones.

add_library(NoMoreDayGameUtils STATIC
    MonsterScaling.cpp
)

target_link_libraries(NoMoreDayGameUtils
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
)
target_link_libraries(NoMoreDayGameUtils PRIVATE NoMoreDayAnalyzeFlags)

target_link_libraries(NoMoreDayGameUtils PUBLIC NoMoreDayCommonCompileOptions)

target_precompile_headers(NoMoreDayGameUtils REUSE_FROM NoMoreDayGamePch)
nmd_enable_source_debug_info(NoMoreDayGameUtils)
add_dependencies(NoMoreDayGameUtils GenerateTags)
