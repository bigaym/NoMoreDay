#pragma once

#include <entt/entt.hpp>
#include "raylib.h"

// Forward declarations
struct PortalComponent;
enum class PortalType : uint8_t;

namespace NoMoreDay {

class PortalSystem {
public:
    PortalSystem();
    ~PortalSystem();
    
    void Update(entt::registry& registry, float dt);
    void Render(entt::registry& registry, const Camera2D& camera);
    // 场景切换/重建时清空跨场景触发追踪，避免旧实体 ID 影响新场景传送门。
    void ResetTransientState() noexcept { m_lastTriggeredPortal = entt::null; }
    
    // Town Portal API
    static void StartTownPortalCast(entt::registry& registry, entt::entity caster);
    static void CancelTownPortalCast(entt::registry& registry, entt::entity caster);
    
private:
    void UpdatePortalCollision(entt::registry& registry);
    void UpdateTownPortalCasting(entt::registry& registry, float dt);
    void SpawnTownPortal(entt::registry& registry, entt::entity caster);
    void UpdatePortalAnimations(entt::registry& registry, float dt);
    void AdvanceRiftLayer(entt::registry& registry, entt::entity player);
    
    entt::entity m_lastTriggeredPortal = entt::null;

    // VFX Resources
    Shader m_vortexShader;
    Texture2D m_noiseTexture;
    int m_locTime = -1;
    int m_locColor = -1;
    int m_locSwirl = -1;
    int m_locCore = -1;
};

}
