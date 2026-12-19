# NoMoreDayGameServices: application-level cross-system orchestration (top).
# Owns SkillShopService: Skill/Item remain mutually independent middle-band
# libraries, while this L3 target coordinates their workflows.

add_library(NoMoreDayGameServices STATIC
    SkillShopService.cpp
)

target_link_libraries(NoMoreDayGameServices
    PUBLIC
    NoMoreDayCore
    raylib
    glfw
    spdlog::spdlog
    EnTT::EnTT
    Taskflow
    xsimd
    Tracy
    PRIVATE
    NoMoreDayGameData
    NoMoreDayGameItem
)
target_link_libraries(NoMoreDayGameServices PRIVATE NoMoreDayAnalyzeFlags)

target_link_libraries(NoMoreDayGameServices PUBLIC NoMoreDayCommonCompileOptions)

target_precompile_headers(NoMoreDayGameServices REUSE_FROM NoMoreDayGamePch)
nmd_enable_source_debug_info(NoMoreDayGameServices)
add_dependencies(NoMoreDayGameServices GenerateTags)
