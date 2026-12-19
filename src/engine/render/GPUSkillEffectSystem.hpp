#pragma once
#include <vector>
#include <raylib.h>
#include "engine/render/ComputeBuffer.hpp"
#include "engine/render/RenderAbiAndConstants.hpp"
#include "engine/render/RenderSkillEffectTypes.hpp"
#include "engine/resource/ResourceManager.hpp"
#include "engine/render/SkillVfxBudgetPool.hpp"
#include "engine/render/SkillVfxEvent.hpp"

#include <array>
#include <cstdint>
#include <string>
#include <unordered_set>

namespace NoMoreDay::systems {

class GPUSkillEffectSystem {
public:
    static GPUSkillEffectSystem& Get() {
        static GPUSkillEffectSystem instance;
        return instance;
    }

    void Init(ResourceManager& rm, int maxEffects = 10000);
    
    // Call this every frame to add an effect to be rendered
    void Submit(const components::GPUSkillEffect& effect);

    // Normalize at the event queue boundary so recipe and legacy paths consume
    // the same scalar and emit at most one invalid-value diagnostic.
    static SkillVfxEvent NormalizeSkillVfxEvent(const SkillVfxEvent& event);
    void SubmitSkillEvent(const SkillVfxEvent& event);

    // Read-only test seam: returns a copy of the events currently staged by
    // SubmitSkillEvent before StageSkillEvents consumes them. Lets contract
    // tests observe, through the real submission path, that each event enters
    // the staging queue already normalized (NormalizeSkillVfxEvent). The
    // accessor is side-effect free; no production code path depends on it.
    [[nodiscard]] std::vector<SkillVfxEvent> GetStagedSkillEventsForTesting() const;

    struct DistortionRequest {
        float worldX = 0.0f;
        float worldY = 0.0f;
        float radius = 0.0f;
        float strength = 0.0f;
    };
    void DrainDistortionRequests(std::vector<DistortionRequest>& out);

    struct ResistOverlayRequest {
        Vector2 worldPos = {0.0f, 0.0f};
        uint8_t resistDebuffType = 0u;
        float intensity = 1.0f;
    };
    void DrainResistOverlayRequests(std::vector<ResistOverlayRequest>& out);
    
    // Uploads data to GPU and renders
    void Render(const Camera2D& camera);

    void Shutdown();

    enum class RecipeActionKind : uint8_t {
        Overlay = 0,
        ParticleBurst = 1,
        TrailStroke = 2,
        DistortionPulse = 3,
        ResistOverlay = 4,
    };

    struct SkillVfxRecipeSelector {
        int skillId = -1;            // -1 wildcard
        int eventType = -1;          // -1 wildcard
        int elementType = -1;        // -1 wildcard
        int resistDebuffType = -1;   // -1 wildcard
        uint32_t requiredNodeRoleMask = SkillVfxNodeRoleMask::None;
        // 数据驱动 VFX 标识哈希；0 表示不参与 Tier2 路由。
        uint32_t vfxIdHash = 0;
        // 显式标记为通用回退规则（Tier3）；仍可叠加 elementType/eventType 过滤。
        bool matchAnySkill = false;
    };

    struct SkillVfxRecipeAction {
        RecipeActionKind kind = RecipeActionKind::Overlay;
        int count = 1;
        float radius = 16.0f;
        float angle = 360.0f;
        float softness = 0.35f;
        float type = 1.0f;
        float speed = 140.0f;
        float alpha = 1.0f;
        float spread = 0.0f;
        float distortionStrength = 0.12f;
        float width = 8.0f;
        float lifetime = 0.2f;
        float trailLength = 0.25f;
    };

    struct SkillVfxRecipe {
        std::string name;
        int priority = 0;
        SkillVfxRecipeSelector selector = {};
        std::vector<SkillVfxRecipeAction> actions;
    };

    // 三级路由分类：1 = skillId 精确，2 = vfxIdHash 精确，3 = 通用回退。
    // 纯函数，供 EmitRecipeDrivenVisual 分轮匹配与契约测试复用。
    [[nodiscard]] static int ResolveSelectorTier(const SkillVfxRecipeSelector& selector);

private:
    GPUSkillEffectSystem() = default;

    int m_maxEffects = 0;
    std::vector<components::GPUSkillEffect> m_hostBuffer; // CPU side buffer
    int m_currentCount = 0;
    std::vector<SkillVfxEvent> m_pendingEvents;
    std::vector<DistortionRequest> m_pendingDistortion;
    std::vector<ResistOverlayRequest> m_pendingResistOverlay;
    std::array<int, render::skillfx::kBudgetSlotCapacity> m_skillFrameCounts = {};
    std::array<int, render::skillfx::kBudgetSlotCapacity> m_triggerFrameCounts = {};
    std::array<float, render::skillfx::kBudgetSlotCapacity> m_triggerCarryBlend = {};
    render::skillfx::SkillVfxBudgetPool m_budgetPool;
    std::unordered_set<size_t> m_triggerDedupKeys;
    std::vector<SkillVfxRecipe> m_recipes;

    core::ComputeBuffer m_gpuBuffer; // SSBO
    
    Shader m_shader = { 0 };
    int m_timeLoc = -1;
    unsigned int m_quadVAO = 0;
    unsigned int m_quadVBO = 0;
    
    void InitRender();
    void StageSkillEvents();
    void EmitSkillEventVisual(const SkillVfxEvent& event);
    void EmitLegacySkillEventVisual(const SkillVfxEvent& event);
    bool EmitRecipeDrivenVisual(const SkillVfxEvent& event);
    // append=true 时在既有配方后追加，避免第二次加载清空 blade 配方。
    void LoadSkillVfxRecipes(const std::string& path, bool append = false);
    void LoadBuiltinRecipes();
    bool TrySubmitCapped(uint32_t skillId, int cap, const components::GPUSkillEffect& effect);
    // 把 skillId 解析为固定预算槽；首次触发溢出槽时记录一次告警。
    uint32_t ResolveBudgetSlot(uint32_t skillId);
    int ResolveSkillCap(uint32_t skillId, uint8_t tier) const;
    int ResolveTriggerCap(uint32_t skillId, uint8_t tier) const;
    bool QueueDistortion(float worldX, float worldY, float radius, float strength);
    bool ConsumeTriggerBudget(const SkillVfxEvent& event, uint8_t tier, float& actionScale, float& intensityScale);
    bool ShouldCullDuplicateTrigger(const SkillVfxEvent& event);
};

} // namespace NoMoreDay::systems
