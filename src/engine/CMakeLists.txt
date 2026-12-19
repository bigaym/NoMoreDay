# Engine layer: rendering, GPU, resource, physics, and VFX systems.
#
# NoMoreDayEngine is a source-free aggregate over the five Engine sub-projects.
# It PUBLIC-links every sub-target so the shared compile surface (src include
# root, SYSTEM third-party includes, GRAPHICS_API_OPENGL_43,
# WIN32_LEAN_AND_MEAN/NOGDI/NOUSER/NOMINMAX, /arch:AVX2 /Oi /Ot /Ob2 /GF,
# COMBAT_DEFENSE_DEBUG / COMBAT_TELEMETRY_ENABLED, winmm/opengl32/dbghelp)
# propagates up to the Game, App, and executable targets — the behavioral
# equivalent of the former single NoMoreDayEngine static library.
#
# Sub-project dependency order (bottom-up, acyclic):
#   NoMoreDayEngineRenderCore
#     <- NoMoreDayEngineResource
#       <- NoMoreDayEnginePasses
#         <- NoMoreDayEngineSystems   (R1 scan: RenderSystem drives passes)
#   NoMoreDayEngineVfx                (links RenderCore only)
#     <- NoMoreDayEngine (aggregate)
#
# The subdirectory order below mirrors that dependency order so each
# target_link_libraries references an already-defined target.

add_subdirectory(render)
add_subdirectory(resource)
add_subdirectory(render/passes)
add_subdirectory(render/systems)
add_subdirectory(vfx)

# NoMoreDayEngine 是纯聚合目标，不携带源文件，也不生成单独的 PCH。

add_library(NoMoreDayEngine STATIC)

nmd_enable_source_debug_info(NoMoreDayEngine)
add_dependencies(NoMoreDayEngine GenerateTags)

target_link_libraries(NoMoreDayEngine PUBLIC NoMoreDayCommonCompileOptions)

target_link_libraries(NoMoreDayEngine
    PUBLIC
    NoMoreDayEngineRenderCore
    NoMoreDayEngineResource
    NoMoreDayEnginePasses
    NoMoreDayEngineSystems
    NoMoreDayEngineVfx
    NoMoreDayCore
    raylib
    glfw
    spdlog::spdlog
    EnTT::EnTT
    Taskflow
    xsimd
)
target_link_libraries(NoMoreDayEngine PRIVATE NoMoreDayAnalyzeFlags)

if(WIN32)
    # winmm/opengl32 are also provided by raylib's interface; kernel32/gdi32/
    # user32/shell32 are MSVC default libraries auto-linked after raylib, so
    # listing user32 here would pull its CloseWindow before raylib's and cause
    # an LNK2005 duplicate.
    target_link_libraries(NoMoreDayEngine PUBLIC winmm opengl32 dbghelp)
endif()
