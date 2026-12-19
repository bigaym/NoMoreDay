#include "game/systems/skill/DataDrivenSkillExecutor.hpp"

#include "game/foundation/SkillFrameworkConfig.hpp"
#include "game/foundation/components/TransformComponents.hpp"
#include "game/foundation/components/GameplayCommonComponents.hpp"
#include "game/foundation/components/DeliveryArchetypes.hpp"
#include "game/foundation/components/Projectile.hpp"
#include "game/foundation/components/skill/SkillIds.hpp"
#include "game/foundation/components/skill/DamagePool.hpp"
#include "game/foundation/components/skill/SkillProfileDefs.hpp"
#include "game/foundation/components/skill/SummonAndFieldComponents.hpp"
#include "game/foundation/components/CombatStats.hpp"
#include "game/foundation/data/SkillRegistry.hpp"
#include "game/foundation/data/TagRegistry.hpp"
#include "game/contracts/AilmentResolutionHooks.hpp"
#include "game/systems/skill/AreaFieldDeliverySystem.hpp"
#include "game/systems/skill/SkillSpecializationBaker.hpp"
#include "game/systems/skill/SkillStatusService.hpp"
#include "game/systems/skill/SkillSystem.hpp"

#include "raylib.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace NoMoreDay {

namespace {

// 触发深度保护上限，与 ProcEngine::DispatchEvent 的深度约定一致。
constexpr uint8_t kMaxTriggerDepth = 2;

// 数据驱动辅助技能 ID 区间（与 SkillRegistry::LoadAuxSkillsFromJson 约定一致）。
constexpr uint32_t kAuxSkillIdMin = 1000;
constexpr uint32_t kAuxSkillIdMax = 2999;

// 交付参数安全默认值：避免 0 速度 / 0 半径 / 0 寿命导致交付实体原地失效。
constexpr float kDefaultProjectileSpeed = 500.0f;
constexpr float kDefaultProjectileRange = 300.0f;
constexpr float kDefaultNovaRadius = 80.0f;
constexpr float kDefaultNovaLifetime = 0.15f;
constexpr float kDefaultBoomerangRange = 300.0f;
constexpr float kDefaultChainRange = 200.0f;
constexpr float kDefaultSkyfallRadius = 80.0f;
constexpr float kDefaultSkyfallDelay = 0.4f;
constexpr float kDefaultGroundFieldDuration = 3.0f;
constexpr float kDefaultGroundFieldInterval = 0.5f;
constexpr float kDefaultOrbitRadius = 60.0f;
constexpr float kDefaultBeamDuration = 3.0f;
constexpr float kDefaultBeamInterval = 0.2f;
constexpr float kDefaultBeamRadius = 60.0f;

// 数据驱动技能基础伤害兜底值（基础伤害为 0 且无 flat 加成时使用）。
constexpr float kDefaultBaseDamage = 20.0f;

float SafePositive(float value, float default_value) {
    return value > 0.0f ? value : default_value;
}

// 将 base_damage + 伤害倍率/点伤 + 每级成长换算为基础伤害区间。
// 基础伤害取自 SkillRegistry 的 base_damage（设计约定），辅以 safe 兜底。
DamagePayloadContext BuildDamagePayload(entt::registry& registry,
                                        entt::entity owner,
                                        uint32_t skill_id,
                                        const BakedAuxProfile& baked) {
    DamagePayloadContext ctx{};
    ctx.source_skill_id = skill_id;

    const SkillData* skill_data = SkillRegistry::Get().GetSkill(skill_id);
    const float base = (skill_data != nullptr && skill_data->base_damage > 0.0f)
                           ? skill_data->base_damage
                           : 0.0f;

    const int level = std::max(1, baked.effective_level);
    const int level_offset = level - 1;
    const float damage_mult =
        SafePositive(baked.delivery.damage_mult, 1.0f);
    const float per_level_damage_mult = baked.delivery.per_level_damage_mult;
    const float flat_damage = baked.delivery.flat_damage;
    const float per_level_flat_damage = baked.delivery.per_level_flat_damage;

    const float scale =
        damage_mult + per_level_damage_mult * static_cast<float>(level_offset);
    const float flat_total =
        flat_damage + per_level_flat_damage * static_cast<float>(level_offset);

    float dmg = base * scale + flat_total;
    if (dmg <= 0.0f) {
        dmg = kDefaultBaseDamage;
    }
    ctx.base_damage_min = dmg;
    ctx.base_damage_max = dmg;

    // 暴击率归一化到 [0,1]；更多伤害乘区单独记录。
    const CombatStats* stats = registry.try_get<CombatStats>(owner);
    const float stat_crit = stats != nullptr ? stats->crit_chance : 0.05f;
    const float stat_crit_dmg = stats != nullptr ? stats->crit_damage : 1.50f;
    ctx.crit_chance = std::clamp(stat_crit + baked.bonus_crit, 0.0f, 1.0f);
    ctx.crit_multiplier = std::max(1.0f, stat_crit_dmg + baked.bonus_crit_damage);
    ctx.more_damage = SafePositive(baked.more_damage_mult, 1.0f);
    ctx.effective_tags = baked.effective_tags;

    return ctx;
}

// 将烘焙档案中的 ailment 字段挂接到支持命中组件的可选异常配置字段上。
// 返回 true 表示该交付组件自身可承载异常，供测试观察与后续系统消费。
bool HasAilment(const BakedAuxProfile& baked) {
    // 配置了异常类型即生效，缺省层数按 1 层处理。
    return baked.delivery.ailment_type != 0;
}

// 恢复 HP / Mana / Barrier，镜像 ProcEngine 的 RestoreResourceOrShield 语义。
bool RestoreResources(entt::registry& registry, entt::entity owner,
                      const BakedAuxProfile& baked) {
    bool changed = false;
    if (baked.delivery.restore_hp_pct > 0.0f) {
        if (auto* health = registry.try_get<HealthComponent>(owner)) {
            if (health->max > 0.0f) {
                const float restorable = health->max * baked.delivery.restore_hp_pct;
                const float next =
                    std::min(health->max, health->current + restorable);
                if (next != health->current) {
                    health->current = std::max(0.0f, next);
                    changed = true;
                }
            }
        }
    }
    if (baked.delivery.restore_mana_flat > 0.0f) {
        if (auto* stats = registry.try_get<CombatStats>(owner)) {
            const float max_mana =
                stats->max_mana > 0.0f ? stats->max_mana
                                       : stats->mana + baked.delivery.restore_mana_flat;
            const float next =
                std::min(max_mana, stats->mana + baked.delivery.restore_mana_flat);
            if (next != stats->mana) {
                stats->mana = std::max(0.0f, next);
                changed = true;
            }
        }
    }
    if (baked.delivery.restore_barrier_flat > 0.0f) {
        if (auto* stats = registry.try_get<CombatStats>(owner)) {
            const float next = stats->barrier + baked.delivery.restore_barrier_flat;
            stats->barrier = stats->max_barrier > 0.0f
                                 ? std::clamp(next, 0.0f, stats->max_barrier)
                                 : std::max(0.0f, next);
            (void)registry.get_or_emplace<BarrierComponent>(owner);
            changed = true;
        }
    }
    if (changed) {
        (void)registry.get_or_emplace<StatsDirty>(owner);
    }
    return changed;
}

// 计算 owner → target 的归一化方向；重合/零向量时回退为默认向右。
Vector2 ComputeDirection(Vector2 origin, Vector2 target) {
    Vector2 dir = {target.x - origin.x, target.y - origin.y};
    const float len = std::sqrt(dir.x * dir.x + dir.y * dir.y);
    if (len < 1e-4f) {
        return {1.0f, 0.0f};
    }
    return {dir.x / len, dir.y / len};
}

// 将异常字段挂载到即时命中/投射类交付组件（仅当组件支持可选字段时）。
void FillAilmentFields(uint8_t& out_type, int& out_stacks, float& out_duration,
                       float& out_magnitude, const BakedAuxProfile& baked) {
    if (!HasAilment(baked)) {
        return;
    }
    out_type = static_cast<uint8_t>(baked.delivery.ailment_type);
    out_stacks = std::min(std::max(baked.delivery.ailment_stacks, 1), 255);
    out_duration = baked.delivery.ailment_duration > 0.0f
                       ? baked.delivery.ailment_duration
                       : 3.0f;
    out_magnitude = 1.0f;
}

} // namespace

bool DataDrivenSkillExecutor::Execute(entt::registry& registry,
                                      SkillExecution& exec) {
    // 能力开关关闭：完整回退，交由 UpdateStates 保留原有告警路径。
    if (!SkillFrameworkConfig::IsCapabilitySystemEnabled()) {
        return false;
    }

    // 触发深度保护：深度 >= 2 立即阻断，避免递归投递失控。
    if (exec.trigger_depth >= kMaxTriggerDepth) {
        return false;
    }

    if (!registry.valid(exec.owner)) {
        return false;
    }

    const uint32_t skill_id = exec.skill_id;
    if (skill_id < kAuxSkillIdMin || skill_id > kAuxSkillIdMax) {
        return false;
    }

    const SkillData* skill_data = SkillRegistry::Get().GetSkill(skill_id);
    if (skill_data == nullptr ||
        skill_data->execution_mode != SkillExecutionMode::DataDriven) {
        return false;
    }

    const Position* owner_pos = registry.try_get<Position>(exec.owner);
    if (owner_pos == nullptr) {
        return false;
    }

    // 优先读取缓存；未命中时在栈上烘焙（热路径零堆分配）。
    const BakedAuxProfile* baked =
        SkillSystem::GetValidBakedAuxProfile(registry, exec.owner, skill_id);
    BakedAuxProfile stack_profile{};
    if (baked == nullptr) {
        stack_profile = BakedAuxProfile{};
        if (!SkillSpecializationBaker::BakeDataDriven(registry, exec.owner,
                                                      skill_id, stack_profile)) {
            return false;
        }
        baked = &stack_profile;
    }
    if (baked == nullptr || !baked->is_baked) {
        return false;
    }

    const auto& delivery = baked->delivery;
    const Vector2 origin = {owner_pos->x, owner_pos->y};
    // SelfStatus/Restore 早退也必须走公共 VFX 出口，因此以标志位记录处理结果。
    bool self_handled = true;

    switch (delivery.kind) {
    case DataDrivenDeliveryKind::Nova: {
        const float radius = SafePositive(delivery.radius, kDefaultNovaRadius);
        const float lifetime = SafePositive(delivery.duration, kDefaultNovaLifetime);
        const int count = std::max(1, delivery.count);
        DamagePayloadContext payload =
            BuildDamagePayload(registry, exec.owner, skill_id, *baked);
        payload.trigger_depth = exec.trigger_depth;

        for (int i = 0; i < count; ++i) {
            const entt::entity strike = registry.create();
            registry.emplace<Position>(strike, origin.x, origin.y);
            DirectStrikeComponent ds{};
            ds.owner = exec.owner;
            ds.cast_id = exec.cast_id;
            ds.skill_id = skill_id;
            ds.shape = StrikeShape::Radial;
            ds.radius = radius;
            ds.lifetime = lifetime;
            ds.hit_once = true;
            ds.has_payload = true;
            ds.payload_context = payload;
            ds.on_expire_skill_id = delivery.on_expire_skill_id;
            ds.on_arrive_skill_id = delivery.on_arrive_skill_id;
            ds.on_hit_skill_id = delivery.on_hit_skill_id;
            ds.trigger_depth = exec.trigger_depth;
            FillAilmentFields(ds.ailment_type, ds.ailment_stacks, ds.ailment_duration,
                              ds.ailment_magnitude, *baked);
            registry.emplace<DirectStrikeComponent>(strike, ds);
        }
        break;
    }

    case DataDrivenDeliveryKind::Projectile: {
        const float speed = SafePositive(delivery.speed, kDefaultProjectileSpeed);
        const float range = SafePositive(delivery.range, kDefaultProjectileRange);
        const int count = std::max(1, delivery.count);
        const float spread_deg =
            delivery.spread_deg > 0.0f ? delivery.spread_deg : 0.0f;

        DamagePayloadContext payload =
            BuildDamagePayload(registry, exec.owner, skill_id, *baked);
        payload.trigger_depth = exec.trigger_depth;

        const Vector2 base_dir =
            ComputeDirection(origin, exec.target_pos);

        for (int i = 0; i < count; ++i) {
            float angle = 0.0f;
            if (count > 1) {
                const float half = (spread_deg * DEG2RAD) * 0.5f;
                const float t = static_cast<float>(i) / static_cast<float>(count - 1);
                angle = -half + t * (2.0f * half);
            }
            const float cos_a = std::cos(angle);
            const float sin_a = std::sin(angle);
            const Vector2 dir = {base_dir.x * cos_a - base_dir.y * sin_a,
                                 base_dir.x * sin_a + base_dir.y * cos_a};

            const entt::entity proj = registry.create();
            registry.emplace<Position>(proj, origin.x, origin.y);
            registry.emplace<Velocity>(proj, dir.x * speed, dir.y * speed);
            registry.emplace<SkillComponent>(proj, skill_id, exec.owner);

            Projectile p{};
            p.owner = exec.owner;
            p.cast_id = exec.cast_id;
            p.speed = speed;
            p.lifeTime = range / speed;
            p.trigger_depth = exec.trigger_depth;
            p.payload_context = payload;

            if (delivery.pierce_count > 0) {
                p.pierce = true;
                p.pierceCount = std::min(delivery.pierce_count, 255);
                p.max_pierce = std::min(delivery.pierce_count, 255);
            }
            p.wall_bounce_remaining =
                static_cast<uint8_t>(std::min(delivery.wall_bounce_count, 255));
            p.enemy_bounce_remaining =
                static_cast<uint8_t>(std::min(delivery.enemy_chain_bounce_count, 255));
            p.on_hit_skill_id = delivery.on_hit_skill_id;
            p.on_arrive_skill_id = delivery.on_arrive_skill_id;
            FillAilmentFields(p.ailment_type, p.ailment_stacks, p.ailment_duration,
                              p.ailment_magnitude, *baked);

            registry.emplace<Projectile>(proj, p);
            if (const auto* owner_stats = registry.try_get<CombatStats>(exec.owner)) {
                registry.emplace<CombatStats>(proj, *owner_stats);
            }
        }
        break;
    }

    case DataDrivenDeliveryKind::Boomerang: {
        const float speed = SafePositive(delivery.speed, kDefaultProjectileSpeed);
        const float range = SafePositive(delivery.range, kDefaultBoomerangRange);
        const int count = std::max(1, delivery.count);
        const float spread_deg =
            delivery.spread_deg > 0.0f ? delivery.spread_deg : 0.0f;
        DamagePayloadContext payload =
            BuildDamagePayload(registry, exec.owner, skill_id, *baked);
        payload.trigger_depth = exec.trigger_depth;

        const Vector2 base_dir =
            ComputeDirection(origin, exec.target_pos);
        for (int i = 0; i < count; ++i) {
            float angle = 0.0f;
            if (count > 1) {
                const float half = (spread_deg * DEG2RAD) * 0.5f;
                const float t = static_cast<float>(i) / static_cast<float>(count - 1);
                angle = -half + t * (2.0f * half);
            }
            const float cos_a = std::cos(angle);
            const float sin_a = std::sin(angle);
            const Vector2 dir = {base_dir.x * cos_a - base_dir.y * sin_a,
                                 base_dir.x * sin_a + base_dir.y * cos_a};

            const entt::entity proj = registry.create();
            registry.emplace<Position>(proj, origin.x, origin.y);
            registry.emplace<Velocity>(proj, dir.x * speed, dir.y * speed);
            registry.emplace<SkillComponent>(proj, skill_id, exec.owner);

            const float hover_duration = delivery.hover_duration > 0.0f
                                              ? delivery.hover_duration
                                              : 0.3f;
            Projectile p{};
            p.owner = exec.owner;
            p.cast_id = exec.cast_id;
            p.speed = speed;
            // 生命周期覆盖去程、悬停与返程，避免返程途中被弹射物系统提前回收。
            p.lifeTime =
                (range / speed) + hover_duration + (range / (speed * 1.5f));
            p.trigger_depth = exec.trigger_depth;
            p.payload_context = payload;
            // 回旋镖在折返阶段由 BoomerangDeliverySystem 回收，期间不可被穿透耗尽。
            p.pierce = true;
            p.pierceCount = 99;
            p.max_pierce = Projectile::kUnlimitedPiercing;
            p.on_hit_skill_id = delivery.on_hit_skill_id;
            p.on_arrive_skill_id = delivery.on_arrive_skill_id;
            FillAilmentFields(p.ailment_type, p.ailment_stacks,
                              p.ailment_duration, p.ailment_magnitude, *baked);
            registry.emplace<Projectile>(proj, p);

            BoomerangComponent boom{};
            boom.owner = exec.owner;
            boom.cast_id = exec.cast_id;
            boom.skill_id = skill_id;
            boom.max_distance = range;
            boom.hover_duration = hover_duration;
            boom.returning_damage_mult =
                SafePositive(delivery.return_damage_mult, 1.0f);
            boom.phase = BoomerangPhase::Outward;
            boom.returnTimer = 0.5f;
            boom.returnSpeed = speed * 1.5f;
            boom.returnTarget = exec.owner;
            boom.catch_by_owner = true;
            registry.emplace<BoomerangComponent>(proj, boom);

            if (const auto* owner_stats =
                    registry.try_get<CombatStats>(exec.owner)) {
                registry.emplace<CombatStats>(proj, *owner_stats);
            }
        }
        break;
    }

    case DataDrivenDeliveryKind::Chain: {
        const entt::entity chain_ent = registry.create();
        registry.emplace<Position>(chain_ent, origin.x, origin.y);
        registry.emplace<SkillComponent>(chain_ent, skill_id, exec.owner);

        ChainBranchComponent chain{};
        chain.owner = exec.owner;
        chain.cast_id = exec.cast_id;
        chain.skill_id = skill_id;
        chain.remaining_chains =
            static_cast<uint8_t>(std::min(std::max(1, delivery.chain_jumps), 255));
        chain.search_radius = SafePositive(delivery.chain_range, kDefaultChainRange);
        // JSON 缺省与 0 同义，只有显式正数才视为配置值。
        chain.damage_falloff =
            delivery.chain_falloff > 0.0f ? delivery.chain_falloff : 0.1f;
        chain.on_hit_skill_id = delivery.on_hit_skill_id;
        chain.trigger_depth = exec.trigger_depth;
        chain.more_damage_mult = SafePositive(baked->more_damage_mult, 1.0f);
        chain.effective_tags = baked->effective_tags;
        FillAilmentFields(chain.ailment_type, chain.ailment_stacks,
                          chain.ailment_duration, chain.ailment_magnitude, *baked);
        registry.emplace<ChainBranchComponent>(chain_ent, chain);
        break;
    }

    case DataDrivenDeliveryKind::Skyfall: {
        const entt::entity sky = registry.create();
        registry.emplace<Position>(sky, exec.target_pos.x, exec.target_pos.y);
        registry.emplace<SkillComponent>(sky, skill_id, exec.owner);

        SkyfallImpactComponent impact{};
        impact.owner = exec.owner;
        impact.cast_id = exec.cast_id;
        impact.skill_id = skill_id;
        impact.target_center = exec.target_pos;
        // JSON 缺省与 0 同义，只有显式正数才视为配置值。
        impact.delay_before_impact =
            delivery.delay > 0.0f ? delivery.delay : kDefaultSkyfallDelay;
        impact.impact_radius = SafePositive(delivery.radius, kDefaultSkyfallRadius);
        impact.wave_count =
            static_cast<uint8_t>(std::min(std::max(1, delivery.wave_count), 255));
        impact.wave_interval =
            delivery.wave_interval > 0.0f ? delivery.wave_interval : 0.1f;
        impact.spread_radius = delivery.spread_radius;
        impact.leave_field_skill_id = delivery.on_expire_skill_id;
        impact.on_arrive_skill_id = delivery.on_arrive_skill_id;
        impact.trigger_depth = exec.trigger_depth;
        impact.on_hit_skill_id = delivery.on_hit_skill_id;
        FillAilmentFields(impact.ailment_type, impact.ailment_stacks,
                          impact.ailment_duration, impact.ailment_magnitude, *baked);
        registry.emplace<SkyfallImpactComponent>(sky, impact);
        break;
    }

    case DataDrivenDeliveryKind::GroundField: {
        const entt::entity field_ent = registry.create();
        registry.emplace<Position>(field_ent, exec.target_pos.x, exec.target_pos.y);
        registry.emplace<SkillComponent>(field_ent, skill_id, exec.owner);

        AreaFieldComponent field{};
        field.owner = exec.owner;
        field.cast_id = exec.cast_id;
        field.source_skill_id = skill_id;
        field.remaining_duration =
            SafePositive(delivery.duration, kDefaultGroundFieldDuration);
        field.pulse_interval =
            SafePositive(delivery.tick_interval, kDefaultGroundFieldInterval);
        field.radius = SafePositive(delivery.radius, 80.0f);
        field.shape_type = 0; // 圆形

        // DataDriven 区域场通过上下文组件携带完整伤害载荷，避免重复叠乘倍率。
        DamagePayloadContext payload =
            BuildDamagePayload(registry, exec.owner, skill_id, *baked);
        payload.trigger_depth = exec.trigger_depth;

        field.payload_count = 1;
        field.payloads[0].type = PayloadType::Damage;
        field.payloads[0].value_mult = 1.0f;
        field.payloads[0].damage_tags = baked->effective_tags;

        if (HasAilment(*baked) && field.payload_count < AreaFieldComponent::kMaxFieldPayloads) {
            PayloadDefinition& ail = field.payloads[field.payload_count++];
            ail.type = PayloadType::Ailment;
            ail.ailment_id = delivery.ailment_type;
            ail.value_mult = 1.0f;
            ail.duration = delivery.ailment_duration > 0.0f
                               ? delivery.ailment_duration
                               : 3.0f;
            ail.ailment_stacks = std::min(std::max(delivery.ailment_stacks, 1), 255);
        }
        registry.emplace<AreaFieldComponent>(field_ent, field);
        AreaFieldPayloadContextComponent field_ctx{};
        field_ctx.damage = payload;
        field_ctx.has_damage = true;
        field_ctx.skill_id = skill_id;
        field_ctx.on_hit_skill_id = delivery.on_hit_skill_id;
        field_ctx.trigger_depth = exec.trigger_depth;
        registry.emplace<AreaFieldPayloadContextComponent>(field_ent, field_ctx);
        break;
    }

    case DataDrivenDeliveryKind::Orbit: {
        const int count = std::max(1, delivery.count);
        // 刷新：移除同一施法者对同一技能的既有哨兵，避免重复堆积。
        // 逐个回收同施放者同技能的旧哨兵，避免热路径临时堆容器。
        for (;;) {
            entt::entity stale = entt::null;
            registry.view<OrbitingSentinelComponent>().each(
                [&](const entt::entity e, const OrbitingSentinelComponent& sent) {
                    if (stale == entt::null &&
                        sent.anchor_entity == exec.owner && sent.skill_id == skill_id) {
                        stale = e;
                    }
                });
            if (!registry.valid(stale)) {
                break;
            }
            registry.destroy(stale);
        }

        for (int i = 0; i < count; ++i) {
            const entt::entity sent = registry.create();
            registry.emplace<Position>(sent, origin.x, origin.y);
            OrbitingSentinelComponent orb{};
            orb.anchor_entity = exec.owner;
            orb.skill_id = skill_id;
            orb.count = static_cast<uint8_t>(std::min(count, 255));
            orb.orbit_radius = SafePositive(delivery.orbit_radius, kDefaultOrbitRadius);
            orb.angular_velocity =
                delivery.angular_velocity > 0.0f ? delivery.angular_velocity : 180.0f;
            orb.current_angle =
                static_cast<float>(i) * (360.0f / static_cast<float>(count));
            orb.attack_scan_radius = SafePositive(delivery.radius, 80.0f);
            orb.attack_interval =
                delivery.tick_interval > 0.0f ? delivery.tick_interval : 1.0f;
            orb.cast_id = exec.cast_id;
            orb.damage_mult = SafePositive(baked->more_damage_mult, 1.0f);
            orb.damage_tags = baked->effective_tags;
            orb.duration = delivery.duration > 0.0f ? delivery.duration : 0.0f;
            orb.on_hit_skill_id = delivery.on_hit_skill_id;
            orb.trigger_depth = exec.trigger_depth;
            FillAilmentFields(orb.ailment_type, orb.ailment_stacks,
                              orb.ailment_duration, orb.ailment_magnitude, *baked);
            registry.emplace<OrbitingSentinelComponent>(sent, orb);
            if (const auto* owner_stats = registry.try_get<CombatStats>(exec.owner)) {
                registry.emplace<CombatStats>(sent, *owner_stats);
            }
        }
        break;
    }

    case DataDrivenDeliveryKind::Beam: {
        // Beam 组件挂在 owner 实体上，由 BeamChannelDeliverySystem 以 owner 作为
        // 施法实体消费（需 owner 具有 Position，入口已校验）。
        BeamChannelComponent beam{};
        beam.owner = exec.owner;
        beam.cast_id = exec.cast_id;
        beam.skill_id = skill_id;
        beam.mode = BeamChannelMode::ContinuousLaser;
        beam.max_channel_time = SafePositive(delivery.duration, kDefaultBeamDuration);
        beam.current_channel_time = 0.0f;
        beam.tick_interval = SafePositive(delivery.tick_interval, kDefaultBeamInterval);
        beam.turn_rate = delivery.turn_rate > 0.0f ? delivery.turn_rate : 360.0f;
        beam.target_pos = exec.target_pos;
        beam.is_empowered = exec.is_empowered;
        beam.bonus_damage_mult = SafePositive(baked->more_damage_mult, 1.0f);
        beam.conversion_tag = Tag::None;
        beam.damage_tags = baked->effective_tags;
        beam.damage_radius = SafePositive(delivery.radius, kDefaultBeamRadius);
        beam.on_hit_skill_id = delivery.on_hit_skill_id;
        beam.trigger_depth = exec.trigger_depth;
        FillAilmentFields(beam.ailment_type, beam.ailment_stacks,
                          beam.ailment_duration, beam.ailment_magnitude, *baked);
        registry.emplace_or_replace<BeamChannelComponent>(exec.owner, beam);
        break;
    }

    case DataDrivenDeliveryKind::SelfStatus: {
        self_handled = false;
        if (delivery.apply_status_skill_id != 0) {
            SkillStatusApplyParams params{};
            params.status_skill_id = delivery.apply_status_skill_id;
            params.source_kind = TriggerSourceKind::SkillSpec;
            params.source_id = skill_id;
            params.caster = exec.owner;
            params.stacks =
                static_cast<int16_t>(std::min(std::max(delivery.status_stacks, 1), 255));
            params.max_stacks = params.stacks;
            params.duration = delivery.duration > 0.0f ? delivery.duration : -1.0f;
            params.remaining = params.duration;
            params.stack_policy = StatusStackPolicy::AddStackAndRefresh;
                self_handled =
                SkillStatusService::ApplyStatus(registry, exec.owner, params) ||
                self_handled;
        }
        (void)RestoreResources(registry, exec.owner, *baked);
        // SelfStatus 已执行状态施加与通用 VFX，即使无资源恢复也视为已处理。
        self_handled = true;
        break;
    }

    case DataDrivenDeliveryKind::Restore: {
        (void)RestoreResources(registry, exec.owner, *baked);
        // Restore 已执行资源恢复与通用 VFX，无恢复量也视为已处理。
        self_handled = true;
        break;
    }
    }

    // 通用 VFX：携带烘焙档案预计算的 vfx_id_hash（0 表示沿用旧版 skillId 解析）。
    SkillExecutionContext vfx_ctx = BuildSkillVfxContext(registry, exec);
    vfx_ctx.vfx_id_hash = baked->delivery.vfx_id_hash;
    EmitSkillVfxEvent(vfx_ctx, SkillVfxEventType::CastImpact,
                      exec.is_empowered ? 1.2f : 1.0f, 0u);

    return self_handled;
}

} // namespace NoMoreDay
