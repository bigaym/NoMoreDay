# NoMoreDayGameScene: the scene / state management static library
# (top layer, M4). Owns SceneManager, StateManager (scene/).
# Depends on world + data (design §5.4 top band).

add_library(NoMoreDayGameScene STATIC
    SceneManager.cpp
    StateManager.cpp
)

target_link_libraries(NoMoreDayGameScene
    PUBLIC
    NoMoreDayGameData
    NoMoreDayGameWorld
    NoMoreDayCore
    raylib
    glfw
    spdlog::spdlog
    EnTT::EnTT
    Taskflow
    xsimd
)
target_link_libraries(NoMoreDayGameScene PRIVATE NoMoreDayAnalyzeFlags)

target_link_libraries(NoMoreDayGameScene PUBLIC NoMoreDayCommonCompileOptions)

target_precompile_headers(NoMoreDayGameScene REUSE_FROM NoMoreDayGamePch)
nmd_enable_source_debug_info(NoMoreDayGameScene)
add_dependencies(NoMoreDayGameScene GenerateTags)
