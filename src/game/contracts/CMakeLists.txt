# NoMoreDayGameContractsCore: the game contract-headers INTERFACE target.
#
# Pure header contract surface: CombatEvents.hpp, CombatFormula.hpp,
# DamagePipelineTypes.hpp, and DamageResolutionHooks.hpp (physically located
# in contracts/ after M1 convergence, reached via the src include root). It
# carries the shared compile surface (src include root,
# SYSTEM third-party includes, GRAPHICS_API_OPENGL_43,
# WIN32_LEAN_AND_MEAN/NOGDI/NOUSER/NOMINMAX, /arch:AVX2 /Oi /Ot /Ob2 /GF,
# COMBAT_DEFENSE_DEBUG / COMBAT_TELEMETRY_ENABLED) so bottom sub-targets and
# gameplay consumers compile identically to the pre-split game library.
#
# INTERFACE libraries cannot contain sources: the DamageResolutionHooks.cpp
# implementation lives in the NoMoreDayGameContracts STATIC library defined in
# contracts/impl (added after data/utils/stats so it can link them).

add_library(NoMoreDayGameContractsCore INTERFACE)

target_link_libraries(NoMoreDayGameContractsCore INTERFACE
    NoMoreDayCore
    raylib
    glfw
    spdlog::spdlog
    EnTT::EnTT
    Taskflow
    xsimd
)

target_link_libraries(NoMoreDayGameContractsCore INTERFACE NoMoreDayCommonCompileOptions)

add_dependencies(NoMoreDayGameContractsCore GenerateTags)
