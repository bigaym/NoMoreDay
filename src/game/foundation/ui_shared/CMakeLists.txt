# NoMoreDayGameUiShared: cross-layer shared UI/render state (M4, middle band).
# Owns the loot spatial grid flags (item writes / render reads), the visible
# loot label cache (render writes / ui reads), and the UI theme/state consumed
# by the render adapter (ui writes / render reads). Breaks the item->render,
# render->ui and ui->render direct edges (design §5.3 ring 2). Only static
# state and thin accessors; no game logic. Sits directly above the engine
# layer (design §5.4 middle band).

add_library(NoMoreDayGameUiShared STATIC
    UiShared.cpp
    WorldUiFrame.cpp
)

target_link_libraries(NoMoreDayGameUiShared
    PUBLIC
    NoMoreDayEngineRenderCore
    NoMoreDayCore
    raylib
    glfw
    spdlog::spdlog
    EnTT::EnTT
    Taskflow
    xsimd
)
target_link_libraries(NoMoreDayGameUiShared PRIVATE NoMoreDayAnalyzeFlags)

target_link_libraries(NoMoreDayGameUiShared PUBLIC NoMoreDayCommonCompileOptions)

target_precompile_headers(NoMoreDayGameUiShared REUSE_FROM NoMoreDayGamePch)
nmd_enable_source_debug_info(NoMoreDayGameUiShared)
add_dependencies(NoMoreDayGameUiShared GenerateTags)
