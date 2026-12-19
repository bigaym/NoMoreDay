# Game layer: gameplay systems, states, UI, world, item, combat, and skill logic.
#
# M4 completes the bottom-up split (design §5.3 Phase C): every physical
# subdirectory is now its own standalone static sub-target, and the aggregate
# NoMoreDayGame becomes a source-less library that PUBLIC-links all of them.
# NoMoreDayGame remains the target name referenced by check_module_boundaries.py
# and CTest. The contract STATIC library (contracts/impl) is added early so it
# can link the bottom sub-targets it sits above; the middle band comes next,
# then combat (depends on skill/world/stats), then the top band
# (scene/persistence/input/render/states/ui), which is the widest dependency fan.
#
# Skill behaviors 是独立的 OBJECT 叶子插件，由各可执行目标直接链接，
# 确保静态注册对象始终进入最终链接（不要收入聚合静态库，否则会被按需丢弃）。

add_subdirectory(contracts)      # NoMoreDayGameContractsCore (INTERFACE)
add_subdirectory(foundation)     # band: foundation (ui_shared/data/utils/stats)
add_subdirectory(contracts/impl) # NoMoreDayGameContracts (STATIC)
add_subdirectory(systems/physics)    # NoMoreDayGamePhysics (L0)
add_subdirectory(systems/modifier)   # NoMoreDayGameModifier (middle)
add_subdirectory(systems/skill)      # NoMoreDayGameSkill (middle)
add_subdirectory(systems/world)      # NoMoreDayGameWorld (middle)
add_subdirectory(systems/item)       # NoMoreDayGameItem (middle)
add_subdirectory(systems/ai)         # NoMoreDayGameAi (middle)
add_subdirectory(systems/vfx)        # NoMoreDayGameVfx (middle)
add_subdirectory(systems/nemesis)    # NoMoreDayGameNemesis (middle)
add_subdirectory(systems/combat)     # NoMoreDayGameCombat (upper)
add_subdirectory(application)      # band: application (scene/persistence/ui/input/render/states)

add_library(NoMoreDayGame STATIC NoMoreDayGamePch.cpp)

nmd_enable_source_debug_info(NoMoreDayGame)
add_dependencies(NoMoreDayGame GenerateTags)

# 聚合目标不重复生成 PCH，各 Game 子库统一复用 NoMoreDayGamePch。

# PUBLIC bottom-up order mirrors the add_subdirectory order: contracts above
# data/utils/stats, middle band above combat, top band last,
# aggregate above engine/skill behaviors.
target_link_libraries(NoMoreDayGame PUBLIC
    NoMoreDayGameContractsCore
    NoMoreDayGameContracts
    NoMoreDayGameUiShared
    NoMoreDayGameData
    NoMoreDayGameUtils
    NoMoreDayGameStats
    NoMoreDayGamePhysics
    NoMoreDayGameModifier
    NoMoreDayGameSkill
    NoMoreDayGameWorld
    NoMoreDayGameItem
    NoMoreDayGameAi
    NoMoreDayGameVfx
    NoMoreDayGameNemesis
    NoMoreDayGameCombat
    NoMoreDayGameScene
    NoMoreDayGamePersistence
    NoMoreDayGameServices
    NoMoreDayGameUi
    NoMoreDayGameInput
    NoMoreDayGameRender
    NoMoreDayGameStates
    NoMoreDayEngine
)
