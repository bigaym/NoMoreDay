# App layer: application bootstrap and top-level composition.
add_library(NoMoreDayApp STATIC
    Game.cpp
    GpuGateDriver.cpp
)

nmd_enable_source_debug_info(NoMoreDayApp)
add_dependencies(NoMoreDayApp GenerateTags)

target_precompile_headers(NoMoreDayApp REUSE_FROM NoMoreDayEngineRenderCore)
target_link_libraries(NoMoreDayApp PUBLIC
    NoMoreDayGame
    NoMoreDayGameContractsCore
    NoMoreDayGameContracts
    NoMoreDayGameUiShared
    NoMoreDayGameData
    NoMoreDayGameModifier
    NoMoreDayGameSkill
    NoMoreDayGameWorld
    NoMoreDayGameItem
    NoMoreDayGameScene
    NoMoreDayGamePersistence
    NoMoreDayGameUi
    NoMoreDayGameRender
    NoMoreDayGameStates
)

