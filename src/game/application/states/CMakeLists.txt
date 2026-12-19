# NoMoreDayGameStates: the game states static library (top layer, M4).
# Owns DimensionalLevelSelectState, GameplayState, HeirloomVaultState,
# LoadingState, MainMenuState, MosaicEditorState,
# NightmareFloorState, PauseState, SettingsState (states/).
# (InventoryState was removed by the U8 inventory takeover: the inventory
# panel is a hosted overlay toggled by GameUiHost, no longer a pushed state.)
# States has the widest dependency fan: combat, skill, world, scene
# (StateManager/SceneManager), persistence (SaveManager), input, render,
# ui, item, physics, ai, vfx, data, contracts. Depends on all top targets
# + data/contracts/stats + engine (design §5.4 top band).

add_library(NoMoreDayGameStates STATIC
    DimensionalLevelSelectState.cpp
    GameplayState.cpp
    GameplayState_Init.cpp
    GameplayState_Rift.cpp
    HeirloomVaultState.cpp
    LoadingState.cpp
    MainMenuState.cpp
    MosaicEditorState.cpp
    SceneRequestProcessor.cpp
    NightmareFloorState.cpp
    PauseState.cpp
    SettingsState.cpp
)

target_link_libraries(NoMoreDayGameStates
    PUBLIC
    NoMoreDayGameAi
    NoMoreDayGameCombat
    NoMoreDayGameContracts
    NoMoreDayGameContractsCore
    NoMoreDayGameData
    NoMoreDayGameInput
    NoMoreDayGameItem
    NoMoreDayGameNemesis
    NoMoreDayGamePersistence
    NoMoreDayGamePhysics
    NoMoreDayGameRender
    NoMoreDayGameScene
    NoMoreDayGameSkill
    NoMoreDayGameUi
    NoMoreDayGameVfx
    NoMoreDayGameWorld
    NoMoreDayEngineRenderCore
    NoMoreDayEngineResource
    NoMoreDayEngineSystems
    NoMoreDayEngineVfx
    NoMoreDayCore
    raylib
    glfw
    spdlog::spdlog
    EnTT::EnTT
    Taskflow
    xsimd
    PRIVATE
    NoMoreDayGameStats
    NoMoreDayGameUiShared
)
target_link_libraries(NoMoreDayGameStates PRIVATE NoMoreDayAnalyzeFlags)

target_link_libraries(NoMoreDayGameStates PUBLIC NoMoreDayCommonCompileOptions)

target_precompile_headers(NoMoreDayGameStates REUSE_FROM NoMoreDayGamePch)
nmd_enable_source_debug_info(NoMoreDayGameStates)
add_dependencies(NoMoreDayGameStates GenerateTags)
