# NoMoreDayGameWorld: the world / map static library (middle layer, M4).
# Owns BiomeMapGenerator, EnemySpawnSystem, FogOfWarSystem, LevelManager,
# MapAffixCalculator, MapAffixRegistry, MapSystem, MazeBiomeStrategy,
# MosaicMapGenerator, OpenBiomeStrategy, PortalSystem, SpecialBiomeStrategy,
# TilemapCollisionSystem. MovementStanceSystem lives in systems/combat.
# PortalSystem emits L0 scene/save requests consumed by the application layer.
# Depends on data/utils/contracts + engine (design §5.4 middle band).

add_library(NoMoreDayGameWorld STATIC
    BiomeMapGenerator.cpp
    EnemySpawnSystem.cpp
    FogOfWarSystem.cpp
    LevelManager.cpp
    MapAffixCalculator.cpp
    MapAffixRegistry.cpp
    MapSystem.cpp
    MazeBiomeStrategy.cpp
    MosaicMapGenerator.cpp
    OpenBiomeStrategy.cpp
    PortalSystem.cpp
    SpecialBiomeStrategy.cpp
    TilemapCollisionSystem.cpp
)

target_link_libraries(NoMoreDayGameWorld
    PUBLIC
    NoMoreDayGameData
    NoMoreDayGamePhysics
    NoMoreDayEngineRenderCore
    NoMoreDayCore
    raylib
    glfw
    spdlog::spdlog
    EnTT::EnTT
    Taskflow
    xsimd
    PRIVATE
    NoMoreDayGameContracts
    NoMoreDayGameUtils
    NoMoreDayEngineResource
    NoMoreDayEngineSystems
)
target_link_libraries(NoMoreDayGameWorld PRIVATE NoMoreDayAnalyzeFlags)

target_link_libraries(NoMoreDayGameWorld PUBLIC NoMoreDayCommonCompileOptions)

target_precompile_headers(NoMoreDayGameWorld REUSE_FROM NoMoreDayGamePch)
nmd_enable_source_debug_info(NoMoreDayGameWorld)
add_dependencies(NoMoreDayGameWorld GenerateTags)
