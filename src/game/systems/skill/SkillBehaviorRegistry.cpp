#include "game/systems/skill/SkillBehaviorRegistry.hpp"
#include "core/logging/Logger.hpp"

#include <algorithm>
#include <vector>
#include "game/foundation/components/skill/BladeMasteryComponents.hpp"

namespace NoMoreDay {

namespace {

struct SkillBehaviorRuntimeHooks {
    SkillBehaviorRegistry::LinkedHitFunc heavenly_linked_hit = nullptr;
    SkillBehaviorRegistry::LinkedHitFunc blood_sea_linked_hit = nullptr;
    SkillBehaviorRegistry::HeavenlyFieldUpdateFunc heavenly_field_update = nullptr;
    SkillBehaviorRegistry::BloodSeaFieldUpdateFunc blood_sea_field_update = nullptr;
    SkillBehaviorRegistry::HeavenlyCleanupFunc heavenly_mastery_cleanup = nullptr;
    SkillBehaviorRegistry::SwordArrayUpdateFunc sword_array_update = nullptr;
    SkillBehaviorRegistry::FlowingThrustEmbersFunc flowing_thrust_embers = nullptr;
    SkillBehaviorRegistry::FlowingThrustShieldFunc flowing_thrust_shield = nullptr;
    SkillBehaviorRegistry::PhantomTranceUpdateFunc phantom_trance_update = nullptr;
    SkillBehaviorRegistry::BloodSeaHudQueryFunc blood_sea_hud_query = nullptr;
    SkillBehaviorRegistry::HeavenlyFieldHudQueryFunc heavenly_field_hud_query = nullptr;
};

SkillBehaviorRuntimeHooks& GetRuntimeHooks() {
    static SkillBehaviorRuntimeHooks hooks;
    return hooks;
}

std::vector<SkillBehaviorRegistry::InitializeCallback>& GetInitializeCallbacks() {
    static std::vector<SkillBehaviorRegistry::InitializeCallback> callbacks;
    return callbacks;
}

} // namespace

std::unordered_map<uint32_t, SkillBehaviorRegistry::CastFunc>& SkillBehaviorRegistry::GetCastMap() {
    static std::unordered_map<uint32_t, CastFunc> s_cast_map;
    return s_cast_map;
}

std::unordered_map<uint32_t, SkillBehaviorRegistry::HitFunc>& SkillBehaviorRegistry::GetHitMap() {
    static std::unordered_map<uint32_t, HitFunc> s_hit_map;
    return s_hit_map;
}

void SkillBehaviorRegistry::RegisterCast(uint32_t skill_id, CastFunc func) {
    GetCastMap()[skill_id] = func;
    LOG_DEBUG("SkillBehaviorRegistry: Registered OnCast for skill {}", skill_id);
}

void SkillBehaviorRegistry::RegisterHit(uint32_t skill_id, HitFunc func) {
    GetHitMap()[skill_id] = func;
    LOG_DEBUG("SkillBehaviorRegistry: Registered OnHit for skill {}", skill_id);
}

SkillBehaviorRegistry::CastFunc SkillBehaviorRegistry::GetCast(uint32_t skill_id) {
    auto& map = GetCastMap();
    auto it = map.find(skill_id);
    return (it != map.end()) ? it->second : nullptr;
}

SkillBehaviorRegistry::HitFunc SkillBehaviorRegistry::GetHit(uint32_t skill_id) {
    auto& map = GetHitMap();
    auto it = map.find(skill_id);
    return (it != map.end()) ? it->second : nullptr;
}

void SkillBehaviorRegistry::RegisterInitializeCallback(InitializeCallback callback) {
    if (callback == nullptr) {
        return;
    }
    auto& callbacks = GetInitializeCallbacks();
    if (std::find(callbacks.begin(), callbacks.end(), callback) == callbacks.end()) {
        callbacks.push_back(callback);
    }
}

void SkillBehaviorRegistry::RegisterBloodSeaHooks(LinkedHitFunc linked_hit,
                                                   BloodSeaFieldUpdateFunc update_field,
                                                   BloodSeaHudQueryFunc query_hud) {
    auto& hooks = GetRuntimeHooks();
    hooks.blood_sea_linked_hit = linked_hit;
    hooks.blood_sea_field_update = update_field;
    hooks.blood_sea_hud_query = query_hud;
}

void SkillBehaviorRegistry::RegisterHeavenlySwordHooks(
    LinkedHitFunc linked_hit, HeavenlyFieldUpdateFunc update_field,
    HeavenlyCleanupFunc cleanup_mastery, HeavenlyFieldHudQueryFunc query_hud) {
    auto& hooks = GetRuntimeHooks();
    hooks.heavenly_linked_hit = linked_hit;
    hooks.heavenly_field_update = update_field;
    hooks.heavenly_mastery_cleanup = cleanup_mastery;
    hooks.heavenly_field_hud_query = query_hud;
}

void SkillBehaviorRegistry::RegisterSwordArrayUpdateHook(SwordArrayUpdateFunc update) {
    GetRuntimeHooks().sword_array_update = update;
}

void SkillBehaviorRegistry::RegisterFlowingThrustHooks(
    FlowingThrustEmbersFunc update_embers, FlowingThrustShieldFunc update_shield) {
    auto& hooks = GetRuntimeHooks();
    hooks.flowing_thrust_embers = update_embers;
    hooks.flowing_thrust_shield = update_shield;
}

void SkillBehaviorRegistry::RegisterPhantomTranceUpdateHook(PhantomTranceUpdateFunc update) {
    GetRuntimeHooks().phantom_trance_update = update;
}

void SkillBehaviorRegistry::DispatchLinkedHit(entt::registry& registry,
                                               const CombatEvent& evt) {
    auto& hooks = GetRuntimeHooks();
    if (hooks.heavenly_linked_hit != nullptr) {
        hooks.heavenly_linked_hit(registry, evt);
    }
    if (hooks.blood_sea_linked_hit != nullptr) {
        hooks.blood_sea_linked_hit(registry, evt);
    }
}

void SkillBehaviorRegistry::UpdateHeavenlyField(
    entt::registry& registry, entt::entity entity,
    HeavenlySwordFieldComponent& field, float dt,
    const systems::SpatialHashGrid& grid) {
    if (auto& hooks = GetRuntimeHooks(); hooks.heavenly_field_update != nullptr) {
        hooks.heavenly_field_update(registry, entity, field, dt, grid);
    }
}

void SkillBehaviorRegistry::UpdateBloodSeaField(
    entt::registry& registry, entt::entity entity, BloodSeaFieldComponent& field,
    float dt, const systems::SpatialHashGrid& grid) {
    if (auto& hooks = GetRuntimeHooks(); hooks.blood_sea_field_update != nullptr) {
        hooks.blood_sea_field_update(registry, entity, field, dt, grid);
    }
}

void SkillBehaviorRegistry::CleanupHeavenlyMastery(entt::registry& registry,
                                                    entt::entity owner) {
    if (auto& hooks = GetRuntimeHooks(); hooks.heavenly_mastery_cleanup != nullptr) {
        hooks.heavenly_mastery_cleanup(registry, owner);
    }
}

void SkillBehaviorRegistry::UpdateSwordArray(entt::registry& registry,
                                             entt::entity entity,
                                             SwordArrayComponent& array, float dt,
                                             const systems::SpatialHashGrid& grid) {
    if (auto& hooks = GetRuntimeHooks(); hooks.sword_array_update != nullptr) {
        hooks.sword_array_update(registry, entity, array, dt, grid);
    }
}

void SkillBehaviorRegistry::UpdateFlowingThrustEmbers(entt::registry& registry,
                                                       systems::SpatialHashGrid& grid,
                                                       float dt) {
    if (auto& hooks = GetRuntimeHooks(); hooks.flowing_thrust_embers != nullptr) {
        hooks.flowing_thrust_embers(registry, grid, dt);
    }
}

void SkillBehaviorRegistry::UpdateFlowingThrustPhantomShield(
    entt::registry& registry, float dt) {
    if (auto& hooks = GetRuntimeHooks(); hooks.flowing_thrust_shield != nullptr) {
        hooks.flowing_thrust_shield(registry, dt);
    }
}

bool SkillBehaviorRegistry::UpdatePhantomTrance(entt::registry& registry,
                                                 entt::entity entity,
                                                 PhantomTranceComponent& pt,
                                                 float dt) {
    if (auto& hooks = GetRuntimeHooks(); hooks.phantom_trance_update != nullptr) {
        return hooks.phantom_trance_update(registry, entity, pt, dt);
    }
    return false;
}

skills::BloodSeaHudSnapshot SkillBehaviorRegistry::QueryBloodSeaHud(
    const entt::registry& registry, entt::entity player) {
    if (auto& hooks = GetRuntimeHooks(); hooks.blood_sea_hud_query != nullptr) {
        return hooks.blood_sea_hud_query(registry, player);
    }
    return {};
}

skills::HeavenlyFieldHudSnapshot SkillBehaviorRegistry::QueryHeavenlyFieldHud(
    const entt::registry& registry, entt::entity player) {
    if (auto& hooks = GetRuntimeHooks(); hooks.heavenly_field_hud_query != nullptr) {
        return hooks.heavenly_field_hud_query(registry, player);
    }
    return {};
}

void SkillBehaviorRegistry::Initialize() {
    LOG_INFO("SkillBehaviorRegistry: Initializing skill behavior system...");

    // 具体行为的施法/命中回调通过静态初始化注册；这里只执行需要等待所有行为
    // 注册完成后的组合回调（例如天剑对剑阵/无限剑的链路包装）。
    const auto callbacks = GetInitializeCallbacks();
    for (const auto callback : callbacks) {
        if (callback != nullptr) {
            callback();
        }
    }

    LOG_INFO("SkillBehaviorRegistry: Handshake completed for all skill behaviors.");
}

void SkillBehaviorRegistry::Clear() {
    GetCastMap().clear();
    GetHitMap().clear();
    LOG_INFO("SkillBehaviorRegistry: All skill behaviors cleared");
}

bool SkillBehaviorRegistry::HasBehavior(uint32_t skill_id) {
    return GetCastMap().count(skill_id) > 0 ||
           GetHitMap().count(skill_id) > 0;
}

} // namespace NoMoreDay
