#pragma once
// 破军霸体 (ID 4) 运行时扩展：动态节点效果渲染、反击飞剑与元素反馈。
// 本头文件只提供声明与函数指针注册表，使用方仅需前向声明即可调用，
// 具体实现位于技能行为实现文件中并在静态初始化阶段注册。
#include <cstdint>
#include <entt/entt.hpp>

namespace NoMoreDay {
struct BladeWardComponent;
namespace systems {
class SpatialHashGrid;
}
namespace skills {

using UpdateBladeWardRuntimeFunc = void(*)(
    entt::registry &registry, systems::SpatialHashGrid &grid,
    entt::entity entity, BladeWardComponent &ward, float dt);
using SpawnBladeWardCounterSwordsFunc = void(*)(
    entt::registry &registry, entt::entity owner, uint64_t cast_id, uint8_t count);
using ApplyBladeWardCounterOnHitFunc = void(*)(
    entt::registry &registry, entt::entity owner, entt::entity target,
    const BladeWardComponent &ward);

struct BladeWardRuntimeHooks {
    UpdateBladeWardRuntimeFunc update_runtime = nullptr;
    SpawnBladeWardCounterSwordsFunc spawn_counter_swords = nullptr;
    ApplyBladeWardCounterOnHitFunc apply_counter_on_hit = nullptr;
};

inline BladeWardRuntimeHooks &GetBladeWardRuntimeHooks() {
    static BladeWardRuntimeHooks hooks;
    return hooks;
}

inline void RegisterBladeWardRuntimeHooks(
    UpdateBladeWardRuntimeFunc update_runtime,
    SpawnBladeWardCounterSwordsFunc spawn_counter_swords,
    ApplyBladeWardCounterOnHitFunc apply_counter_on_hit) {
    auto &hooks = GetBladeWardRuntimeHooks();
    hooks.update_runtime = update_runtime;
    hooks.spawn_counter_swords = spawn_counter_swords;
    hooks.apply_counter_on_hit = apply_counter_on_hit;
}

// 破军霸体运行时动态节点效果，包含 410、413、415、433、434、472 等触发点。
inline void UpdateBladeWardRuntime(entt::registry &registry,
                                   systems::SpatialHashGrid &grid,
                                   entt::entity entity,
                                   BladeWardComponent &ward, float dt) {
    if (const auto &hooks = GetBladeWardRuntimeHooks();
        hooks.update_runtime != nullptr) {
        hooks.update_runtime(registry, grid, entity, ward, dt);
    }
}

// 运行时按 count 生成反击飞剑实体，供 ResolveSkill4Counter 统一调用。
inline void SpawnBladeWardCounterSwords(entt::registry &registry,
                                        entt::entity owner, uint64_t cast_id,
                                        uint8_t count) {
    if (const auto &hooks = GetBladeWardRuntimeHooks();
        hooks.spawn_counter_swords != nullptr) {
        hooks.spawn_counter_swords(registry, owner, cast_id, count);
    }
}

// 运行时施加霜冻、冰霜风暴与元素曝光等反馈效果。
inline void ApplyBladeWardCounterOnHit(entt::registry &registry,
                                       entt::entity owner, entt::entity target,
                                       const BladeWardComponent &ward) {
    if (const auto &hooks = GetBladeWardRuntimeHooks();
        hooks.apply_counter_on_hit != nullptr) {
        hooks.apply_counter_on_hit(registry, owner, target, ward);
    }
}

} // namespace skills
} // namespace NoMoreDay
