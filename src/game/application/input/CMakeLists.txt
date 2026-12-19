# NoMoreDayGameInput: the input static library (top layer, M4).
# Owns InputSystem (systems/input). InputSystem routes skill input to
# SkillSystem and consumes the UI input capture for gameplay gating.
# Depends on skill + ui (design §5.4 top band).

add_library(NoMoreDayGameInput STATIC
    InputSystem.cpp
)

target_link_libraries(NoMoreDayGameInput
    PUBLIC
    NoMoreDayGameUi
    NoMoreDayCore
    raylib
    glfw
    spdlog::spdlog
    EnTT::EnTT
    Taskflow
    xsimd
    PRIVATE
    NoMoreDayGameData
    NoMoreDayGameSkill
    NoMoreDayEngineRenderCore
)
target_link_libraries(NoMoreDayGameInput PRIVATE NoMoreDayAnalyzeFlags)

target_link_libraries(NoMoreDayGameInput PUBLIC NoMoreDayCommonCompileOptions)

target_precompile_headers(NoMoreDayGameInput REUSE_FROM NoMoreDayGamePch)
nmd_enable_source_debug_info(NoMoreDayGameInput)
add_dependencies(NoMoreDayGameInput GenerateTags)
