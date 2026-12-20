# NoMoreDayGameItem: the item / inventory static library (middle layer, M4).
# Owns CraftingSystem, DropSystem, FragmentDropSystem, InventorySystem,
# ItemEquipValidationService, ItemFactory, LootFilter, LootGridSystem,
# MaterialRegistry, RunewordSystem, SalvageSystem, StashSystem, plus
# SharedStash (moved from persistence/ in M4 ring 1: breaks item<->persistence,
# design §5.3 Phase C). Depends on contracts/data + engine (design §5.4 middle
# band). Reverse edges to ui/render/world are intentionally omitted; those
# symbols resolve through the aggregate.

add_library(NoMoreDayGameItem STATIC
    CraftingSystem.cpp
    DropSystem.cpp
    FragmentDropSystem.cpp
    HeirloomVault.cpp
    InventorySystem.cpp
    ItemCurrencyHelper.cpp
    ItemEquipValidationService.cpp
    ItemFactory.cpp
    LootFilter.cpp
    LootGridSystem.cpp
    MaterialRegistry.cpp
    RunewordSystem.cpp
    SalvageSystem.cpp
    SharedStash.cpp
    SkillScrollItem.cpp
    StashSystem.cpp
    storage/ItemTemplateRegistry.cpp
    storage/ItemStore.cpp
    storage/ItemStorageService.cpp
    storage/ItemPersistenceCodec.cpp
)

target_link_libraries(NoMoreDayGameItem
    PUBLIC
    NoMoreDayGameData
    NoMoreDayCore
    raylib
    glfw
    spdlog::spdlog
    EnTT::EnTT
    Taskflow
    xsimd
    Tracy
    PRIVATE
    NoMoreDayGameContracts
    NoMoreDayGameContractsCore
    NoMoreDayGameUiShared
    NoMoreDayEngineRenderCore
    NoMoreDayEngineResource
)
target_link_libraries(NoMoreDayGameItem PRIVATE NoMoreDayAnalyzeFlags)

target_link_libraries(NoMoreDayGameItem PUBLIC NoMoreDayCommonCompileOptions)

target_precompile_headers(NoMoreDayGameItem REUSE_FROM NoMoreDayGamePch)
nmd_enable_source_debug_info(NoMoreDayGameItem)
add_dependencies(NoMoreDayGameItem GenerateTags)
