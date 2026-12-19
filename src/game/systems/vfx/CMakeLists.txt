# NoMoreDayGameVfx: the VFX static library (middle layer, M4).
# Owns GhostSystem, HoloBladeRenderSystem, SwordIntentVisualSystem,
# TrailSystem (systems/vfx) plus VFXSequencerSystem.cpp (systems/vfx).
# Depends on engine only (design §5.4).

add_library(NoMoreDayGameVfx STATIC
    GhostSystem.cpp
    HoloBladeRenderSystem.cpp
    SwordIntentVisualSystem.cpp
    TrailSystem.cpp
    VFXSequencerSystem.cpp
)

target_link_libraries(NoMoreDayGameVfx
    PUBLIC
    NoMoreDayEngineVfx
    NoMoreDayCore
    raylib
    glfw
    spdlog::spdlog
    EnTT::EnTT
    Taskflow
    xsimd
    PRIVATE
    NoMoreDayEnginePasses
    NoMoreDayEngineRenderCore
    NoMoreDayEngineResource
    NoMoreDayEngineSystems
)
target_link_libraries(NoMoreDayGameVfx PRIVATE NoMoreDayAnalyzeFlags)

target_link_libraries(NoMoreDayGameVfx PUBLIC NoMoreDayCommonCompileOptions)

target_precompile_headers(NoMoreDayGameVfx REUSE_FROM NoMoreDayGamePch)
nmd_enable_source_debug_info(NoMoreDayGameVfx)
add_dependencies(NoMoreDayGameVfx GenerateTags)
