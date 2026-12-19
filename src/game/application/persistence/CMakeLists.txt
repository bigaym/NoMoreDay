# NoMoreDayGamePersistence: the persistence static library (top layer, M4).
# Owns SaveManager (persistence/). SharedStash moved to systems/item in M4
# (ring 1 break) — SaveManager reaches into skill (BladeMasteryService/
# BladeResourceService) and item (ItemFactory/SharedStash).
# Depends on skill/item/data (design §5.4 top band).

add_library(NoMoreDayGamePersistence STATIC
    SaveManager.cpp
    ProgressionSaveCodec.cpp
)

target_link_libraries(NoMoreDayGamePersistence
    PUBLIC
    NoMoreDayGameData
    NoMoreDayGameItem
    NoMoreDayCore
    raylib
    glfw
    spdlog::spdlog
    EnTT::EnTT
    Taskflow
    xsimd
    Tracy
    PRIVATE
    NoMoreDayGameSkill
    NoMoreDayEngineResource
)
target_link_libraries(NoMoreDayGamePersistence PRIVATE NoMoreDayAnalyzeFlags)

target_link_libraries(NoMoreDayGamePersistence PUBLIC NoMoreDayCommonCompileOptions)

target_precompile_headers(NoMoreDayGamePersistence REUSE_FROM NoMoreDayGamePch)
nmd_enable_source_debug_info(NoMoreDayGamePersistence)
add_dependencies(NoMoreDayGamePersistence GenerateTags)
