#pragma once
#include "entt/entt.hpp"
#include <functional>
#include <vector>
#include "raylib.h"
#include "game/foundation/data/TagRegistry.hpp"
#include "game/foundation/components/skill/SkillSnapshot.hpp"
#include "engine/render/SkillVfxEvent.hpp"

namespace tf { class Executor; }

namespace NoMoreDay {
struct CombatEvent;
struct SkillData;
struct PreCastShadowDuplicationResult;
enum class ScopePolicy : uint8_t;
struct SpecializedSkill;
struct SkillSlot;
struct BakedSkillProfile;
struct BakedAuxProfile;
namespace systems { class SpatialHashGrid; }

enum class SkillState : uint8_t {
    Ready,
    Preparing, // Wind-up / Animation start
    Casting,   // Active / Projectile spawn
    Settle,    // Wind-down / Recovery
};

struct SkillExecution {
    uint32_t skill_id;
    SkillState state = SkillState::Ready;
    float timer = 0.0f;
    entt::entity owner;
    int slot_index = -1;
    Vector2 target_pos = {0, 0};
    uint64_t cast_id = 0; // Unique ID for this cast instance
    
    // Optional snapshot for shadow casts or delayed effects
    bool has_snapshot = false;
    SkillSnapshot snapshot;

    bool is_empowered = false;
    uint8_t trigger_depth = 0;
    float trigger_effectiveness = 1.0f;
    std::bitset<128> active_nodes;
    Tag cast_tags = Tag::None;
    float cast_mana_cost = 0.0f;
    entt::entity target_entity = entt::null;
};

// 统一有效技能档案快照：合并 BakedSkillProfile/BakedAuxProfile 与原始数据回退。
struct EffectiveSkillProfile {
    bool valid = false;
    bool data_driven = false;
    int effective_level = 1;
    float effective_cooldown = 0.0f;
    float effective_mana_cost = 0.0f;
    int effective_charges = 0;
    Tag effective_tags = Tag::None;
    float more_damage_mult = 1.0f;
};

struct SkillExecutionContext {
    uint32_t skill_id = 0;
    uint64_t cast_id = 0;
    bool is_empowered = false;
    bool is_shadow_cast = false;
    Tag effective_tags = Tag::None;
    uint32_t node_role_mask = SkillVfxNodeRoleMask::None;
    uint8_t element_type = static_cast<uint8_t>(SkillVfxElementType::Physical);
    uint8_t resist_debuff_type =
        static_cast<uint8_t>(SkillVfxResistDebuffType::None);
    entt::entity caster = entt::null;
    Vector2 origin{0, 0};
    Vector2 target{0, 0};
    uint32_t vfx_id_hash = 0;
};

SkillExecutionContext BuildSkillVfxContext(entt::registry& registry,
                                           const SkillExecution& exec);
void EmitSkillVfxEvent(const SkillExecutionContext& context,
                       SkillVfxEventType type, float intensity = 1.0f,
                       uint32_t nodeRoleMask = 0u);

struct TriggerBudget {
    uint8_t depth = 0;
    uint8_t max_depth = 2;
    bool exhausted = false;
};

class SkillSystem {
public:
    using SkillHook = std::function<void(entt::registry&, entt::entity, SkillExecution&)>;

    static void Update(entt::registry& registry, systems::SpatialHashGrid& grid, float dt, tf::Executor* executor = nullptr);

    // 1120 旋风：维护状态 3061 的持剑移动自动斩击（也可由测试单独驱动）。
    static void UpdateWhirlwindAuras(entt::registry& registry, systems::SpatialHashGrid& grid, float dt);
    
    /**
     * @brief Attempt to cast a skill from a specific slot.
     */
    static bool TryCast(entt::registry& registry, entt::entity entity, int slot_index, Vector2 target_pos = {0, 0});

    /**
     * @brief Handles input for a skill slot. Starts casting if idle, or maintains channeling if active.
     */
    static void HandleSkillInput(entt::registry& registry, entt::entity entity, int slot_index, Vector2 target_pos);

    /**
     * @brief Trigger a shadow cast of a skill.
     */
    static bool ShadowCast(entt::registry& registry, entt::entity owner, uint32_t skill_id, Vector2 position, Vector2 target_pos = {0,0}, float override_damage_scale = -1.0f);

    /**
     * @brief Spawn a fully assembled shadow echo entity.
     */
    static entt::entity SpawnShadowEcho(entt::registry &registry, entt::entity owner,
                                        uint32_t skill_id, const Vector2 &startPos,
                                        const Vector2 &targetPos, const struct CombatStats *stats,
                                        float damageScale, float delay, float lifetime,
                                        Color tint, const std::bitset<128> &activeNodes = {});

    /**
     * @brief 3050 影分身：在指定位置召唤复刻本体下一次施法的分身体。
     */
    static entt::entity SpawnShadowClone(entt::registry &registry,
                                         entt::entity owner,
                                         const Vector2 &position,
                                         float damageScale, float lifetime);

    /**
     * @brief 3050 影分身：把本体下一次真实施放绑定到存活的分身体。
     */
    static bool TryBindShadowCloneMimic(entt::registry &registry,
                                        entt::entity owner, uint32_t skill_id,
                                        const Vector2 &targetPos);

    /**
     * @brief Safely trigger derived cast for procs, talents, and equipment.
     */
    static bool TriggerCast(entt::registry& registry, entt::entity caster,
                            uint32_t skill_id,
                            entt::entity target_entity = entt::null,
                            Vector2 target_pos = {0, 0},
                            uint8_t depth = 1,
                            float effectiveness = 1.0f);

    /**
     * @brief Register a hook called before the skill effect is triggered (during Preparing state).
     */
    static void AddPreCastHook(SkillHook hook);

    /**
     * @brief Clear all registered hooks (mainly for testing).
     */
    static void ClearHooks();

    /**
     * @brief Initialize default skill hooks (Flowing Thrust, etc.).
     */
    static void InitHooks();
    static void ShutdownHooks();

    /**
     * @brief Called when a skill hit occurs to process interactions like Sword Intent.
     */


    /**
     * @brief Allocate a talent point to a specific skill's talent node.
     */
    static bool AddTalentPoint(entt::registry& registry, entt::entity entity, uint32_t skill_id, uint32_t node_id);

    /**
     * @brief Reset all talent points for a specific skill and refund them.
     */
    static bool ResetTalents(entt::registry& registry, entt::entity entity, uint32_t skill_id);

    static int SpawnTriggeredSkillExecution(
        entt::registry &registry, entt::entity caster,
        uint32_t source_skill_id, uint64_t source_cast_id, Tag source_tags,
        entt::entity target, uint32_t trigger_skill_id,
        const SkillData *trigger_skill, bool consumes_mana,
        float effectiveness, uint32_t node_id, uint8_t parent_depth,
        Vector2 trigger_target, uint8_t &out_trigger_depth);

    /**
     * @brief Reset all talent points for ALL skills and refund them.
     */
    static bool ClearAllTalents(entt::registry& registry, entt::entity entity);

    static void UpdateSwordIntent(entt::registry& registry, float dt);
    static void UpdateCooldowns(entt::registry& registry, float dt);
    static void UpdateStates(entt::registry& registry, float dt);

    /**
     * @brief Rebake pure POD skill profiles for an entity based on talents and equipped item modifiers.
     */
    static void RebakeSkillProfiles(entt::registry& registry, entt::entity entity);

    /**
     * @brief Lookup baked skill profile for a specific skill on an entity.
     */
    static const BakedSkillProfile* GetBakedSkillProfile(const entt::registry& registry, entt::entity entity, uint32_t skill_id);

    /**
     * @brief 只返回完整成功烘焙的技能档案；哨兵档案（is_baked == false）视为不存在。
     * 生产取值路径应优先使用本接口，避免消费未烘焙档案的默认零值（法力/冷却/层数）。
     */
    [[nodiscard]] static const BakedSkillProfile*
    GetValidBakedSkillProfile(const entt::registry& registry, entt::entity entity,
                              uint32_t skill_id);

    /**
     * @brief 重烘焙实体的数据驱动辅助技能缓存（整体替换 BakedAuxProfileCache）。
     * 收集已装配 1000..1999 DataDriven 主动技、其直接派生 2000..2999 子技能
     * 以及 extra_aux_ids，按 skill_id 去重后最多写入 16 槽，满槽告警停止。
     */
    static void RebakeAuxProfiles(entt::registry& registry, entt::entity entity,
                                  const std::vector<uint32_t>& extra_aux_ids = {});

    /**
     * @brief 查询实体已烘焙的辅助技能档案；命中且 is_baked 才返回指针，否则 nullptr。
     */
    [[nodiscard]] static const BakedAuxProfile*
    GetValidBakedAuxProfile(const entt::registry& registry, entt::entity entity,
                            uint32_t skill_id);

    // 统一有效档案查询入口：优先已烘焙缓存，DataDriven 缺失时以栈上烘焙兜底。
    [[nodiscard]] static EffectiveSkillProfile
    GetEffectiveSkillProfile(const entt::registry& registry, entt::entity entity,
                             uint32_t skill_id);

    /**
     * @brief Get the effective tags for a skill after talent modifications.
     * 
     * Talents can add or remove tags from a skill. This function computes
     * the final tag mask by applying all allocated talent nodes' tag modifications.
     * 
     * @param registry The ECS registry
     * @param entity The player entity
     * @param skill_id The skill ID to get effective tags for
     * @return Tag The combined tag mask with talent modifications applied
     */
    static Tag GetEffectiveSkillTags(entt::registry& registry, entt::entity entity, uint32_t skill_id);
    // Converts gameplay tags into the renderer-owned scalar element contract.
    static uint8_t EncodeSkillVfxElementType(Tag tags);
    static uint8_t ResolveSkillVfxElementTypeFromTags(Tag effectiveTags,
                                                      Tag transmuterTags);
    static uint32_t GetActiveTransmuterNode(const entt::registry& registry,
                                            entt::entity entity,
                                            uint32_t skill_id);
    static bool NodeAffectsSwordIntent(const entt::registry& registry,
                                       uint32_t skill_id, uint32_t node_id);
    static bool NodeAffectsSwordStep(const entt::registry& registry,
                                     uint32_t skill_id, uint32_t node_id);
    static bool CanApplyScopePolicy(const entt::registry& registry,
                                    entt::entity entity,
                                    uint32_t context_skill_id,
                                    uint32_t source_skill_id,
                                    ScopePolicy scope);
    static bool IsNodeExcludedByMutualKeystone(const entt::registry& registry,
                                               entt::entity entity,
                                               uint32_t skill_id,
                                               uint32_t node_id);
    /**
     * @brief 施法者是否在指定技能上点出（分配点数 > 0）了某个专精节点。
     *
     * 供 ProcEngine 触发前置校验使用：如技能8 855 巨剑共鸣要求施法者已在
     * 技能3 点出 330 巨剑降临后才允许触发。
     */
    static bool HasAllocatedNode(const entt::registry& registry,
                                 entt::entity entity,
                                 uint32_t skill_id,
                                 uint32_t node_id);
    static bool GainSwordIntent(entt::registry& registry,
                                entt::entity entity,
                                int amount,
                                uint32_t source_skill_id);
    static bool ConsumeSwordIntent(entt::registry& registry,
                                   entt::entity entity,
                                   int amount,
                                   uint32_t source_skill_id);
    static float GetTriggerEffectivenessForCast(uint64_t cast_id);
    static uint8_t QueryCastDepth(uint64_t cast_id);

private:
    struct CastTrackingContext;
    static CastTrackingContext &GetCastTrackingContext();
    static void RememberCastDepth(uint64_t cast_id, uint8_t depth,
                                  float trigger_effectiveness = -1.0f);
    static float QueryTriggerEffectiveness(uint64_t cast_id);
    static uint64_t NextCastId();
    static bool FinalizeTryCast(entt::registry& registry, entt::entity entity,
                                int slot_index, SkillSlot& slot,
                                const SkillData* data,
                                const SpecializedSkill* specialized,
                                bool has_contract, Tag effective_tags,
                                float raw_cooldown, float final_mana_cost,
                                const PreCastShadowDuplicationResult& shadowHook,
                                bool isSwordArrayRelocate, bool flowingRiver,
                                bool shadowDashCast, int maxCharges,
                                CombatStats* stats, Vector2 target_pos,
                                const std::vector<uint32_t>& allocated_transmuters);

    static void RegisterSkillHitHookInternal(uint32_t &handler_id);
    static void HandleContractTriggerOnHit(entt::registry &registry,
                                           const CombatEvent &evt,
                                           entt::entity caster);

    static inline std::vector<SkillHook> s_pre_cast_hooks;
    static inline uint32_t s_onSkillHitHandlerId = 0;
    static inline uint32_t s_onTakeDamageHandlerId = 0;
    static inline bool s_hooksInitialized = false;
};

}
