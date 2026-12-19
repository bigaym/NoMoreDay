# NoMoreDayGamePhysics: the physics static library (L0 pure collision/spatial layer).
# Owns PhysicsSystem (systems/physics). Depends only on foundation data + core.

add_library(NoMoreDayGamePhysics STATIC
    PhysicsSystem.cpp
)

target_link_libraries(NoMoreDayGamePhysics
    PUBLIC
    NoMoreDayCore
    raylib
    glfw
    spdlog::spdlog
    EnTT::EnTT
    Taskflow
    xsimd
    PRIVATE
    NoMoreDayGameData
)
target_link_libraries(NoMoreDayGamePhysics PRIVATE NoMoreDayAnalyzeFlags)

target_link_libraries(NoMoreDayGamePhysics PUBLIC NoMoreDayCommonCompileOptions)

target_precompile_headers(NoMoreDayGamePhysics REUSE_FROM NoMoreDayGamePch)
nmd_enable_source_debug_info(NoMoreDayGamePhysics)
add_dependencies(NoMoreDayGamePhysics GenerateTags)
