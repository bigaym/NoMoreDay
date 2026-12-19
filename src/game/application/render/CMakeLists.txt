# NoMoreDayGameRender: the rendering static library (top layer, M4).
# Owns EmissiveStampAdapter, GameplayRenderAdapter, GPUEntitySync,
# GPULootAdapter, HeightFieldAdapter, LightAdapter, OccluderProjector
# (render/) plus render/AirWallRenderer.cpp.
# GameplayRenderAdapter talks to combat (MonsterAffixSystem), item
# (LootFilter / LootGridSystem), ui_shared (UiShared: rarity colors only;
# the loot grid / font / hovered item static slots were removed in U8),
# vfx (HoloBladeRenderSystem/SwordIntent/TrailSystem), world
# (FogOfWarSystem/LevelManager), stats (AttributePipeline) and data
# (BiomeRegistry). Depends on combat/item/ui_shared/vfx/world/stats/data
# + engine (design §5.4 top band). The former render->ui edge is replaced by
# render->ui_shared (design §5.3 ring 2 break).

add_library(NoMoreDayGameRender STATIC
    EmissiveStampAdapter.cpp
    GameplayRenderAdapter.cpp
    GPUEntitySync.cpp
    GPULootAdapter.cpp
    HeightFieldAdapter.cpp
    LightAdapter.cpp
    OccluderProjector.cpp
    AirWallRenderer.cpp
)

target_link_libraries(NoMoreDayGameRender
    PUBLIC
    NoMoreDayGameData
    NoMoreDayGameUiShared
    NoMoreDayGameWorld
    NoMoreDayEngineRenderCore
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
    NoMoreDayGameItem
    NoMoreDayGameStats
    NoMoreDayGameVfx
    NoMoreDayEngineVfx
)
target_link_libraries(NoMoreDayGameRender PRIVATE NoMoreDayAnalyzeFlags)

target_link_libraries(NoMoreDayGameRender PUBLIC NoMoreDayCommonCompileOptions)

target_precompile_headers(NoMoreDayGameRender REUSE_FROM NoMoreDayGamePch)
nmd_enable_source_debug_info(NoMoreDayGameRender)
add_dependencies(NoMoreDayGameRender GenerateTags)
