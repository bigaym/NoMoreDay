# NoMoreDayGameUi: the UI static library (top layer, M4).
# Owns GameUiHost, AstrolabeController, AstrolabeRenderer, BladeMasteryUITheme,
# MonsterHealthBarSystem, PlayerHUD, SwordIntentWidget, UIAnimationSystem,
# UIPanelDragService, UIRenderer, UISkillHub, UISkillSpecRenderer,
# UISkillTalentTree, UISystem.
# (The legacy static panels UIStash/UICrafting/UICharacter/UIMinimap and the
# legacy UISystem::State / UIContext static context were removed by the U8
# final wave; every panel draws through its hosted instance controller.)
# UI is the widest dependency fan: combat (DamagePipeline/ProgressionSystem),
# item, skill, world, data, persistence (SharedStash), stats (AttributePipeline),
# contracts (CombatAntiMeta), ui_shared (UiShared: rarity colors). Depends on
# skill/item/world/combat/data/persistence/contracts/stats/ui_shared + engine
# (design §5.4 top band).
# The former ui<->render edges are both replaced by ui_shared (design §5.3
# ring 2 break): ui writes UiShared state, render reads it.

add_library(NoMoreDayGameUi STATIC
    AstrolabeController.cpp
    AstrolabeRenderer.cpp
    BladeMasteryUITheme.cpp
    GameUiCommandHandler.cpp
    GameUiCommandHandler_Crafting.cpp
    GameUiCommandHandler_Item.cpp
    GameUiCommandHandler_SkillAstrolabe.cpp
    GameUiCommandHandler_SkillShop.cpp
    GameUiCommandHandler_Stash.cpp
    GameUiHost.cpp
    GameUiSnapshotBuilder.cpp
    MonsterHealthBarController.cpp
    MonsterHealthBarSystem.cpp
    MinimapController.cpp
    OverlayController.cpp
    PlayerHUD.cpp
    PlayerHudController.cpp
    SkillHotbarController.cpp
    SkillHubViewModel.cpp
    SkillIconFallback.cpp
    SkillTreeController.cpp
    SwordIntentWidget.cpp
    TooltipController.cpp
    UIAnimationSystem.cpp
    UICharacterController.cpp
    UICraftingController.cpp
    UIInventoryController.cpp
    UIPanelDragService.cpp
    UIRenderer.cpp
    UISkillHub.cpp
    UISkillSpecRenderer.cpp
    UISkillTalentTree.cpp
    UISkillShopController.cpp
    UIStashController.cpp
    UISystem.cpp
    UiDrawList.cpp
    UiLayout.cpp
    UiRaylibBackend.cpp
    UiRuntime.cpp
    UiTooltipController.cpp
    UiViewport.cpp
)

target_link_libraries(NoMoreDayGameUi
    PUBLIC
    NoMoreDayGameData
    NoMoreDayGameItem
    NoMoreDayGameUiShared
    NoMoreDayEngineRenderCore
    NoMoreDayEngineResource
    NoMoreDayEngineSystems
    NoMoreDayCore
    raylib
    glfw
    spdlog::spdlog
    EnTT::EnTT
    Taskflow
    xsimd
    Tracy
    PRIVATE
    NoMoreDayGameCombat
    NoMoreDayGameContracts
    NoMoreDayGameContractsCore
    NoMoreDayGamePersistence
    NoMoreDayGamePhysics
    NoMoreDayGameServices
    NoMoreDayGameSkill
    NoMoreDayGameStats
    NoMoreDayGameUtils
    NoMoreDayGameWorld
)
target_link_libraries(NoMoreDayGameUi PRIVATE NoMoreDayAnalyzeFlags)

target_link_libraries(NoMoreDayGameUi PUBLIC NoMoreDayCommonCompileOptions)

target_precompile_headers(NoMoreDayGameUi REUSE_FROM NoMoreDayGamePch)
nmd_enable_source_debug_info(NoMoreDayGameUi)
add_dependencies(NoMoreDayGameUi GenerateTags)
