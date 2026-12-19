#include "game/foundation/components/skill/SkillTreeDefs.hpp"
#include "game/systems/skill/SkillDisplayPreviewService.hpp"
#include "game/foundation/data/SkillRegistry.hpp"
#include "game/foundation/data/TagRegistry.hpp"
#include "game/foundation/components/StatModifiers.hpp"
#include "game/foundation/components/CombatStats.hpp"
#include "game/foundation/components/skill/SkillProfileDefs.hpp"
#include "game/systems/modifier/EquipmentModifierAdapter.hpp"
#include "game/systems/modifier/SkillSpecModifierAdapter.hpp"
#include "game/systems/skill/SkillSystem.hpp"

namespace NoMoreDay {

SkillDisplayPreview
SkillDisplayPreviewService::Build(entt::registry& registry,
                                  entt::entity player,
                                  uint32_t skillId)
{
    SkillDisplayPreview preview;

    const SkillData* skillData = SkillRegistry::Get().GetSkill(skillId);
    if (!skillData)
    {
        return preview;
    }

    const auto *bakedProfile = SkillSystem::GetValidBakedSkillProfile(registry, player, skillId);
    if (bakedProfile) {
        // 烘焙档案已含专精与装备降耗，直接采用。
        preview.display_mana_cost = bakedProfile->effective_mana_cost;
        preview.display_cooldown = bakedProfile->effective_cooldown;
        preview.display_projectiles = bakedProfile->projectile_count;
        preview.display_tags = bakedProfile->effective_tags;
    } else {
        // 未烘焙（如未入槽技能）时回退静态值，并在此结算装备降耗乘算：
        // 仅依赖 EquipmentComponent 与运行时词缀表，故在 CombatStats 提前
        // 返回之前结算，缺属性角色也能显示正确消耗。
        preview.display_mana_cost =
            skillData->mana_cost *
            EquipmentModifierAdapter::GetEquippedManaCostMultiplier(
                registry, player, skillId, skillData->tags);
        preview.display_cooldown = skillData->cooldown;
        preview.display_projectiles = static_cast<int>(skillData->GetParam("projectile_count", 1.0f));
        if (preview.display_projectiles <= 0) preview.display_projectiles = 1;
        preview.display_tags = skillData->tags;
    }

    const auto* combatStats = registry.try_get<CombatStats>(player);
    if (!combatStats)
    {
        return preview;
    }

    // 1. Duration logic
    float baseDuration = skillData->GetParam("field_duration", 0.0f);
    if (baseDuration <= 0.0f) {
        baseDuration = skillData->GetParam("summon_lifetime", 0.0f);
    }
    if (baseDuration <= 0.0f) {
        baseDuration = skillData->GetParam("channel_window", 0.0f);
    }

    if (baseDuration > 0.0f)
    {
        preview.has_duration = true;
        preview.display_duration_seconds = baseDuration * combatStats->duration_scale;

        // Overlay specialization-specific duration modifiers if any
        const auto* activeSkills = registry.try_get<ActiveSkillsComponent>(player);
        if (activeSkills)
        {
            for (const auto& slot : activeSkills->specialized_slots)
            {
                if (slot.skill_id == skillId)
                {
                    const auto* tree = SkillRegistry::Get().GetSkillTree(skillId);
                    if (tree)
                    {
                        for (const auto& [nodeId, points] : slot.allocated_points)
                        {
                            if (points <= 0)
                                continue;
                            auto it = tree->nodes.find(nodeId);
                            if (it != tree->nodes.end())
                            {
                                for (const auto& mod : it->second.stat_modifiers)
                                {
                                    if (mod.type == StatType::DurationScale)
                                    {
                                        const float scaledValue = mod.value * static_cast<float>(points);
                                        if (mod.mode == ModifierMode::PercentAdd)
                                        {
                                            preview.display_duration_seconds +=
                                                baseDuration * (scaledValue / 100.0f);
                                        }
                                        else if (mod.mode == ModifierMode::PercentMult)
                                        {
                                            preview.display_duration_seconds *=
                                                (1.0f + scaledValue / 100.0f);
                                        }
                                    }
                                }
                            }
                        }
                    }
                    break;
                }
            }
        }
    }

    // 2. Estimated Damage logic
    preview.has_estimated_damage = true;
    
    // Calculate total base damage including weapon and flat additions
    float baseDamage = (combatStats->min_weapon_damage + combatStats->max_weapon_damage) / 2.0f;
    for (float flat : combatStats->flat_damage) {
        baseDamage += flat;
    }

    // Apply global character multipliers (Strength/Intelligence/etc.)
    // We average the elemental multipliers as a build-comparison baseline
    float globalMultSum = 0.0f;
    for (float m : combatStats->damage_multipliers) {
        globalMultSum += m;
    }
    float avgGlobalMult = globalMultSum / static_cast<float>(combatStats->damage_multipliers.size());
    
    float totalDamage = baseDamage * avgGlobalMult;

    // Apply specialization-node modifiers
    float specMult = 1.0f;
    const auto* activeSkills = registry.try_get<ActiveSkillsComponent>(player);
    if (activeSkills)
    {
        for (const auto& slot : activeSkills->specialized_slots)
        {
            if (slot.skill_id == skillId)
            {
                const auto nodeIds = SkillSpecModifierAdapter::CollectAllocatedNodeIds(slot);
                specMult = SkillSpecModifierAdapter::EvaluateDamageMultiplier(skillId, skillData->tags, nodeIds);
                break;
            }
        }
    }

    preview.estimated_damage_value = totalDamage * specMult;
    
    // Determine damage mode based on skill tags
    if (HasTag(skillData->tags, Tag::DamageOverTime))
    {
        preview.estimated_damage_mode = SkillDisplayDamageMode::PerSecond;
    }
    else if (HasTag(skillData->tags, Tag::Channeled))
    {
        preview.estimated_damage_mode = SkillDisplayDamageMode::ChannelWindow;
    }
    else
    {
        preview.estimated_damage_mode = SkillDisplayDamageMode::Hit;
    }

    return preview;
}

} // namespace NoMoreDay
