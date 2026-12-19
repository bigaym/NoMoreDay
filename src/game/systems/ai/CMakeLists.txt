# NoMoreDayGameAi: the AI static library (middle layer, M4).
# Owns AISystem, EnemyAIBehaviors, EnemyBehavior (systems/ai).
# Depends on world + engine (design §5.4 middle band).

add_library(NoMoreDayGameAi STATIC
    AISystem.cpp
    EnemyAIBehaviors.cpp
    EnemyBehavior.cpp
)

target_link_libraries(NoMoreDayGameAi
    PUBLIC
    NoMoreDayGamePhysics
    NoMoreDayGameWorld
    NoMoreDayCore
    raylib
    glfw
    spdlog::spdlog
    EnTT::EnTT
    Taskflow
    xsimd
    PRIVATE
    NoMoreDayEngineSystems
)
target_link_libraries(NoMoreDayGameAi PRIVATE NoMoreDayAnalyzeFlags)

target_link_libraries(NoMoreDayGameAi PUBLIC NoMoreDayCommonCompileOptions)

target_precompile_headers(NoMoreDayGameAi REUSE_FROM NoMoreDayGamePch)
nmd_enable_source_debug_info(NoMoreDayGameAi)
add_dependencies(NoMoreDayGameAi GenerateTags)
