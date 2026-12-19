#pragma once
#include <cstdint>
#include <entt/entity/entity.hpp>
#include "game/foundation/contracts/AilmentContractTypes.hpp"

namespace NoMoreDay {

enum class Tag : uint64_t;

enum class CombatEventType : uint8_t {
    // === Combat (Core) ===
    OnSkillCast,      // 技能释放时
    OnSkillHit,       // 技能命中时
    OnCrit,           // 暴击时
    OnDodge,          // 闪避时
    OnBlock,          // 格挡时
    OnTakeDamage,     // 受到伤害时
    OnDealDamage,     // 造成伤害时
    OnKill,           // 击杀时
    OnHeal,           // 治疗时
    
    // === Combat (Extended) ===
    OnOverkill,       // 超杀时 (伤害超过目标剩余生命)
    OnMeleeHit,       // 近战命中时
    OnProjectileHit,  // 投射物命中时
    OnAreaHit,        // 范围技能命中时
    
    // === Status Effects ===
    OnApplyAilment,   // 施加异常状态时 (点燃/冰冻/感电等)
    OnReceiveAilment, // 受到异常状态时
    OnStun,           // 眩晕时
    
    // === Resources ===
    OnLowHealth,      // 低血量时 (<30%)
    OnFullHealth,     // 满血时
    OnManaSpent,      // 消耗魔力时
    OnUsePotion,      // 使用药水时
    OnResourceConsumed, // 消耗特殊资源时 (如剑意)
    OnResourceGained, // 获得特殊资源时 (与消耗对称，满值/溢出增量为 0 时不发)
    
    // === Skills ===
    OnChannelTick,    // 引导技能每跳时
    OnChannelEnd,     // 引导结束时
    OnDash,           // 冲刺/位移技能时
    
    // === World & Exploration ===
    OnMoveDistance,   // 移动一定距离时
    OnGoldPickup,     // 拾取金币时

    // === Minions ===
    OnSummon,         // 召唤物生成时
    OnMinionDeath,    // 召唤物死亡时
    OnMinionHit,      // 召唤物命中时
    
    Count // 30 total
};

/**
 * @brief POD structure containing combat event data.
 * 
 * Designed for cache efficiency - all commonly accessed fields
 * are placed together. Extended data uses optional fields.
 */
struct CombatEvent {
    CombatEventType type = CombatEventType::OnSkillHit;
    
    entt::entity source = entt::null;  // 事件来源实体 (攻击者/施法者)
    entt::entity target = entt::null;  // 目标实体 (受击者)
    
    uint32_t skill_id = 0;             // 相关技能ID (0表示非技能触发)
    Tag tags = static_cast<Tag>(0);    // 技能/伤害标签组合
    
    float value = 0.0f;                // 主数值 (伤害量/治疗量/消耗量等)
    float value2 = 0.0f;               // 辅数值 (超杀量/血量百分比等)
    // Incremental event contract migration:
    // keep value/value2 for legacy consumers, add explicit damage payload fields.
    float reported_damage = 0.0f;      // damage reported by pipeline before settlement
    float final_applied_damage = 0.0f; // actual HP damage applied after settlement
    
    bool isCrit = false;              // 是否暴击
    bool isBlocked = false;           // 是否被格挡
    bool isDodged = false;            // 是否被闪避
    
    AilmentType ailment = AilmentType::None;  // 异常状态类型
    
    // Optional: source entity for projectiles/summons
    entt::entity source_entity = entt::null;
    entt::entity minion = entt::null;  // 召唤物实体

    // Optional: normalized summon attribution tuple
    entt::entity summon_owner = entt::null;
    entt::entity summon_entity = entt::null;
    uint32_t summon_source_skill = 0;
    
    // NEW: Unique cast ID for hit tracking
    uint64_t castId = 0;

    // Proc & trigger tracking
    uint8_t trigger_depth = 0;
    float parent_skill_cd = 0.0f;
};

} // namespace NoMoreDay
