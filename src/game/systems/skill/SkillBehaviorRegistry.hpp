#pragma once

#include "game/foundation/data/TagRegistry.hpp"

#include <cstdint>
#include <unordered_map>
#include <entt/entt.hpp>
#include "game/foundation/components/skill/SkillBehaviorHud.hpp"

namespace NoMoreDay {

// Forward declarations
struct SkillExecution;
struct CombatEvent;
struct HeavenlySwordFieldComponent;
struct BloodSeaFieldComponent;
struct SwordArrayComponent;
struct PhantomTranceComponent;

namespace systems {
class SpatialHashGrid;
}

/**
 * @brief Registry for skill behavior functions and runtime hooks.
 *
 * 行为层通过静态初始化向本注册表写入施法/命中回调和运行时钩子；
 * 技能领域库只依赖本注册表，不反向引用具体行为类的实现符号。
 * 所有函数指针均为静态存储，避免 std::function 的额外开销。
 */
class SkillBehaviorRegistry {
public:
    using CastFunc = void(*)(entt::registry&, entt::entity, SkillExecution&);
    using HitFunc = void(*)(entt::registry&, entt::entity, entt::entity, Tag, bool);
    using LinkedHitFunc = void(*)(entt::registry&, const CombatEvent&);
    using HeavenlyFieldUpdateFunc = void(*)(
        entt::registry&, entt::entity, HeavenlySwordFieldComponent&, float,
        const systems::SpatialHashGrid&);
    using BloodSeaFieldUpdateFunc = void(*)(
        entt::registry&, entt::entity, BloodSeaFieldComponent&, float,
        const systems::SpatialHashGrid&);
    using HeavenlyCleanupFunc = void(*)(entt::registry&, entt::entity);
    using SwordArrayUpdateFunc = void(*)(
        entt::registry&, entt::entity, SwordArrayComponent&, float,
        const systems::SpatialHashGrid&);
    using FlowingThrustEmbersFunc = void(*)(
        entt::registry&, systems::SpatialHashGrid&, float);
    using FlowingThrustShieldFunc = void(*)(entt::registry&, float);
    using PhantomTranceUpdateFunc = bool(*)(
        entt::registry&, entt::entity, PhantomTranceComponent&, float);
    using BloodSeaHudQueryFunc = skills::BloodSeaHudSnapshot(*)(
        const entt::registry&, entt::entity);
    using HeavenlyFieldHudQueryFunc = skills::HeavenlyFieldHudSnapshot(*)(
        const entt::registry&, entt::entity);
    using InitializeCallback = void(*)();

    static constexpr uint32_t kPhantomTranceSkillId = 9;

    /**
     * @brief Register a skill's OnCast callback.
     */
    static void RegisterCast(uint32_t skill_id, CastFunc func);

    /**
     * @brief Register a skill's OnHit callback.
     */
    static void RegisterHit(uint32_t skill_id, HitFunc func);

    /**
     * @brief Get the OnCast callback for a skill.
     * @return The callback, or nullptr if not registered.
     */
    static CastFunc GetCast(uint32_t skill_id);

    /**
     * @brief Get the OnHit callback for a skill.
     * @return The callback, or nullptr if not registered.
     */
    static HitFunc GetHit(uint32_t skill_id);

    /**
     * @brief Register callbacks that run after all behavior registration is complete.
     */
    static void RegisterInitializeCallback(InitializeCallback callback);

    static void RegisterBloodSeaHooks(LinkedHitFunc linked_hit,
                                      BloodSeaFieldUpdateFunc update_field,
                                      BloodSeaHudQueryFunc query_hud);
    static void RegisterHeavenlySwordHooks(LinkedHitFunc linked_hit,
                                           HeavenlyFieldUpdateFunc update_field,
                                           HeavenlyCleanupFunc cleanup_mastery,
                                           HeavenlyFieldHudQueryFunc query_hud);
    static void RegisterSwordArrayUpdateHook(SwordArrayUpdateFunc update);
    static void RegisterFlowingThrustHooks(FlowingThrustEmbersFunc update_embers,
                                           FlowingThrustShieldFunc update_shield);
    static void RegisterPhantomTranceUpdateHook(PhantomTranceUpdateFunc update);

    static void DispatchLinkedHit(entt::registry& registry, const CombatEvent& evt);
    static void UpdateHeavenlyField(entt::registry& registry, entt::entity entity,
                                    HeavenlySwordFieldComponent& field, float dt,
                                    const systems::SpatialHashGrid& grid);
    static void UpdateBloodSeaField(entt::registry& registry, entt::entity entity,
                                    BloodSeaFieldComponent& field, float dt,
                                    const systems::SpatialHashGrid& grid);
    static void CleanupHeavenlyMastery(entt::registry& registry, entt::entity owner);
    static void UpdateSwordArray(entt::registry& registry, entt::entity entity,
                                 SwordArrayComponent& array, float dt,
                                 const systems::SpatialHashGrid& grid);
    static void UpdateFlowingThrustEmbers(entt::registry& registry,
                                          systems::SpatialHashGrid& grid, float dt);
    static void UpdateFlowingThrustPhantomShield(entt::registry& registry, float dt);
    static bool UpdatePhantomTrance(entt::registry& registry, entt::entity entity,
                                    PhantomTranceComponent& pt, float dt);
    [[nodiscard]] static skills::BloodSeaHudSnapshot QueryBloodSeaHud(
        const entt::registry& registry, entt::entity player);
    [[nodiscard]] static skills::HeavenlyFieldHudSnapshot QueryHeavenlyFieldHud(
        const entt::registry& registry, entt::entity player);

    /**
     * @brief Clear all registered callbacks (for testing).
     */
    static void Clear();

    /**
     * @brief Run behavior initialization callbacks after all static registration is complete.
     */
    static void Initialize();

    /**
     * @brief Check if a skill has any registered behaviors.
     */
    static bool HasBehavior(uint32_t skill_id);

private:
    static std::unordered_map<uint32_t, CastFunc>& GetCastMap();
    static std::unordered_map<uint32_t, HitFunc>& GetHitMap();
};

/**
 * @brief Helper macro for auto-registering skill behaviors.
 *
 * Usage:
 *   REGISTER_SKILL_BEHAVIOR(FlowingThrust);
 */
#define REGISTER_SKILL_BEHAVIOR(SkillClass) \
    namespace { \
        static const int s_register_##SkillClass = []{ \
            NoMoreDay::SkillBehaviorRegistry::RegisterCast( \
                SkillClass::kSkillId, &SkillClass::OnCast); \
            NoMoreDay::SkillBehaviorRegistry::RegisterHit( \
                SkillClass::kSkillId, &SkillClass::OnHit); \
            return 0; \
        }(); \
    }

} // namespace NoMoreDay
