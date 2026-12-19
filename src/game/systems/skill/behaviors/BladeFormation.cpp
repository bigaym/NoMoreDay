#include "game/foundation/data/TagRegistry.hpp"
/**
 * @file BladeFormation.cpp
 * @brief 灵剑决 (ID 3) - 模块化环绕守护与灵剑召唤实现
 */
#include "game/systems/skill/SkillBehaviorBase.hpp"
#include "game/systems/skill/SkillBehaviorRegistry.hpp"
#include "game/foundation/components/Buff.hpp"
#include "game/foundation/components/TransformComponents.hpp"
#include "game/foundation/components/EntityLifecycleComponents.hpp"
#include "game/foundation/data/BuffIds.hpp"
#include "game/foundation/components/DeliveryArchetypes.hpp"
#include "game/foundation/components/skill/DamagePool.hpp"
#include "game/foundation/components/skill/SkillProfileDefs.hpp"
#include "game/foundation/components/skill/BladeMasteryComponents.hpp"
#include "game/foundation/components/skill/SummonAndFieldComponents.hpp"
#include "game/foundation/data/SkillMechanicsRegistry.hpp"
#include "game/foundation/components/SkillStatusComponent.hpp"
#include "game/foundation/data/StatusSkillRegistry.hpp"
#include "game/systems/skill/BladeResourceService.hpp"
#include "game/systems/skill/SkillProfileResolve.hpp"
#include "game/systems/skill/SkillSystem.hpp"
#include "game/systems/skill/generated/BladeFormationSpecState.gen.hpp"
#include "game/contracts/DamageResolutionHooks.hpp"
#include "game/contracts/CombatEvents.hpp"
#include "game/contracts/impl/CombatEventDispatcher.hpp"
#include "game/foundation/components/EnemyComponent.hpp"
#include "game/foundation/components/AIComponent.hpp"
#include "game/foundation/SharedContext.hpp"
#include "game/contracts/AilmentResolutionHooks.hpp"
#include "game/systems/physics/SpatialGrid.hpp"
#include "core/math/ThreadSafeRandom.hpp"
#include "raymath.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace NoMoreDay::skills {

// 节点常量随 A-01 Phase 4b 信封化迁移至生成头，此处以别名保持既有机制读取引用不变。
namespace BladeFormationNodes = BladeFormationNodesGen;

struct BladeFormation : SkillBehaviorBase<BladeFormation> {
  static constexpr uint32_t kSkillId = 3;

  // 技能 3 的节点点数/点亮统一经生成 SpecState 读取（A-01 D-A1）。
  [[nodiscard]] static BladeFormationSpecStateGen ResolveState(entt::registry &registry,
                                                               entt::entity owner) {
    return ResolveSpecState(registry, owner, kSkillId, kBladeFormationTableGen);
  }

  // 节点点亮的判定：生产路径必定已 Bake（RebakeSkillProfiles 预热，或 DoCast
  // 就地烘焙），故以生成 SpecState 还原的节点点亮状态为准（A-01 D6）。
  // profile 为空时回退 SkillExecution.active_nodes，仅用于兼容绕过 TryCast 的
  // 直接行为调用（行为层/集成测试依赖此路径，见 SkillSystemTests
  // "Blade Ascendant key branches run"），生产不可达。
  [[nodiscard]] static bool HasNodeFlag(const BakedSkillProfile *profile, bool active,
                                        const SkillExecution &exec, uint32_t node_id) {
    return profile != nullptr ? active : exec.active_nodes.test(node_id % 100);
  }

  static void DoCast(entt::registry &registry, entt::entity owner,
                     SkillExecution &exec) {
    auto &formation = registry.get_or_emplace<BladeFormationComponent>(owner);
    BakedSkillProfile localProfile;
    const auto *profile =
        ResolveBakedProfile(registry, owner, kSkillId, localProfile);

    // 节点点数统一经生成 SpecState 读取（A-01 D-A1 / D6）。
    const BladeFormationSpecStateGen specState = ResolveState(registry, owner);
    const int pts300 = specState.swordPoolPoints;
    const int pts301 = specState.swiftIntentPoints;
    const int pts302 = specState.edgedSpiritPoints;
    const int pts303 = specState.elementalCorePoints;
    const int pts310 = specState.searchRadiusPoints;
    const int pts312 = specState.networkPoints;
    const int pts315 = specState.swordStepResonancePoints;
    const int pts331 = specState.weakPointCritPoints;
    const int pts332 = specState.deadlyEdgePoints;
    const int pts333 = specState.swordPressurePoints;
    const int pts334 = specState.crushPoints;
    const int pts350 = specState.wardPoints;
    const int pts352 = specState.retaliationWebPoints;
    const int pts371 = specState.blazingDancePoints;
    const int pts373 = specState.arcChainPoints;
    const int pts374 = specState.spiritCorrosionPoints;
    const int pts375 = specState.chargePoints;

    const auto &mech = data::SkillMechanicsRegistry::Get();

    // 标志位与天赋状态装配
    formation.has_giant_sword = HasNodeFlag(profile, specState.giantSword, exec, BladeFormationNodes::GiantSword);
    formation.melee_orbit = HasNodeFlag(profile, specState.bladeOrbit, exec, BladeFormationNodes::BladeOrbit);
    formation.has_immortality = HasNodeFlag(profile, specState.immortality, exec, BladeFormationNodes::Immortality);
    if (formation.has_immortality && formation.immortality_cooldown <= 0.0f) {
      formation.immortality_ready = true;
    }
    formation.has_godspeed = HasNodeFlag(profile, specState.godspeed, exec, BladeFormationNodes::Godspeed);
    formation.has_concentrate = HasNodeFlag(profile, specState.concentrate, exec, BladeFormationNodes::Concentrate);
    formation.has_spell_echo = HasNodeFlag(profile, specState.spellEcho, exec, BladeFormationNodes::SpellEcho);

    formation.pts303 = pts303;
    formation.pts333 = pts333;
    formation.pts334 = pts334;
    formation.has_array_resonance = HasNodeFlag(profile, specState.arrayResonance, exec, BladeFormationNodes::ArrayResonance);
    formation.has_fire = profile != nullptr
        ? HasTag(profile->effective_tags, Tag::Fire)
        : exec.active_nodes.test(BladeFormationNodes::ElementFire % 100);
    formation.pts371 = pts371;
    formation.has_lightning = profile != nullptr
        ? HasTag(profile->effective_tags, Tag::Lightning)
        : exec.active_nodes.test(BladeFormationNodes::ElementLightning % 100);
    formation.pts373 = pts373;
    formation.pts374 = pts374;
    formation.pts375 = pts375;

    // 索敌半径 (Node 310)：统一 200 基准，与无 profile 路径一致 (Baker 同公式 200*(1+0.2p))
    formation.search_radius = (profile && profile->delivery.range > 0.0f)
        ? profile->delivery.range
        : (200.0f * (1.0f + 0.20f * static_cast<float>(pts310)));

    // 灵力网络 (Node 312)
    formation.mana_regen_per_sword = HasNodeFlag(profile, specState.networkPoints > 0, exec, BladeFormationNodes::Network)
        ? mech.GetFloat(kSkillId, BladeFormationNodes::Network, "mana_regen_per_sword_per_point", 3.0f) * static_cast<float>(pts312)
        : 0.0f;

    // 御剑共振 (Node 315)
    const bool hasSwordStepResonance =
        HasNodeFlag(profile, specState.swordStepResonancePoints > 0, exec, BladeFormationNodes::SwordStepResonance);
    formation.sword_step_haste = hasSwordStepResonance
        ? (mech.GetFloat(kSkillId, BladeFormationNodes::SwordStepResonance, "resonance_freq_pct_per_point", 20.0f) / 100.0f) * static_cast<float>(pts315)
        : 0.0f;
    formation.sword_step_intent_chance = hasSwordStepResonance
        ? (mech.GetFloat(kSkillId, BladeFormationNodes::SwordStepResonance, "intent_gain_chance_pct_per_point", 10.0f) / 100.0f) * static_cast<float>(pts315)
        : 0.0f;

    // 灵剑护体减伤比例 (Node 350)
    formation.ward_dr_per_sword = HasNodeFlag(profile, specState.wardPoints > 0, exec, BladeFormationNodes::Ward)
        ? (mech.GetFloat(kSkillId, BladeFormationNodes::Ward, "ward_dr_pct_per_sword_per_point", 1.0f) / 100.0f) * static_cast<float>(pts350)
        : 0.0f;

    // 反击剑网格挡率 (Node 352)
    formation.block_chance_per_sword = HasNodeFlag(profile, specState.retaliationWebPoints > 0, exec, BladeFormationNodes::RetaliationWeb)
        ? (mech.GetFloat(kSkillId, BladeFormationNodes::RetaliationWeb, "block_chance_per_sword_per_point", 2.0f) / 100.0f) * static_cast<float>(pts352)
        : 0.0f;

    // 灵剑数量上限（巨剑强制为 1；无尽剑匣翻倍）
    if (formation.has_giant_sword) {
      formation.max_swords = 1;
    } else if (profile) {
      formation.max_swords = (profile->projectile_count > 0) ? profile->projectile_count : 3;
    } else {
      // 未 Bake 兼容回退：无专精槽时 pts300 必为 0，无尽剑匣位仅可经 active_nodes 置位
      int count = 3 + pts300;
      if (exec.active_nodes.test(BladeFormationNodes::InfiniteSheath % 100)) {
        count *= 2;
      }
      formation.max_swords = count;
    }
    formation.current_swords = formation.max_swords;

    // 伤害与单发倍率 (Node 330 巨剑: 1.25f 即基底 0.5f 的 2.5 倍 / +150% 伤害; Node 311: 由数据键 damage_penalty 决定衰减; Node 302: 锋灵 moreMult)
    const float baseDamageScale = formation.has_giant_sword ? 1.25f : 0.5f;
    const bool hasInfiniteSheath =
        HasNodeFlag(profile, specState.infiniteSheath, exec, BladeFormationNodes::InfiniteSheath);
    // 311 无尽剑匣：单发伤害降低 N%；数据键为「罚值比例」，故伤害乘子取 1 - 罚值
    formation.damage_penalty =
        hasInfiniteSheath
            ? std::clamp(
                  1.0f - mech.GetFloat(kSkillId, BladeFormationNodes::InfiniteSheath, "damage_penalty", 0.40f),
                  0.0f, 1.0f)
            : 1.0f;
    const float moreMult = profile ? profile->more_damage_mult : (1.0f + 0.10f * static_cast<float>(pts302));
    const float finalDamageScale = baseDamageScale * formation.damage_penalty * moreMult;

    // DoHit 热路径预烘焙缓存：DoCast 一次性读取 mechanics，命中时零 GetFloat、零 std::string 构造
    formation.final_damage_scale = finalDamageScale;
    formation.taken_phys_pct = (pts333 > 0)
        ? mech.GetFloat(kSkillId, BladeFormationNodes::SwordPressure, "taken_phys_pct_per_point", 5.0f) * static_cast<float>(pts333)
        : 0.0f;
    // 334 碎岩：每点 X% 眩晕几率，累计以 100% 封顶（数据 33.33%/点 × 3 点 ≈ 99.99%）
    formation.crush_stun_chance = std::min(
        1.0f, (mech.GetFloat(kSkillId, BladeFormationNodes::Crush, "stun_chance_pct_per_point", 33.33f) / 100.0f) *
                  static_cast<float>(pts334));
    formation.crush_stun_duration = mech.GetFloat(kSkillId, BladeFormationNodes::Crush, "stun_duration", 0.5f);
    formation.ignite_base_duration = mech.GetFloat(kSkillId, BladeFormationNodes::ElementFire, "ignite_duration", 3.0f);
    formation.ignite_duration_mult = 1.0f + (mech.GetFloat(kSkillId, BladeFormationNodes::BlazingDance, "ignite_duration_pct_per_point", 20.0f) / 100.0f) * static_cast<float>(pts371);
    // 每剑点燃持续伤害加成：由 371 启用，固定每剑 10.0（与历史语义一致，不随点数缩放）
    formation.ignite_dot_per_sword = (pts371 > 0)
        ? mech.GetFloat(kSkillId, BladeFormationNodes::BlazingDance, "dot_per_sword", 10.0f)
        : 0.0f;
    formation.ignite_base_magnitude = 15.0f;
    formation.chain_damage_pct = (mech.GetFloat(kSkillId, BladeFormationNodes::ArcChain, "chain_damage_pct_per_point", 15.0f) / 100.0f) * static_cast<float>(pts373);
    formation.chain_radius = mech.GetFloat(kSkillId, BladeFormationNodes::ArcChain, "chain_radius", 200.0f);
    formation.shred_per_stack = (pts374 > 0)
        ? mech.GetFloat(kSkillId, BladeFormationNodes::SpiritCorrosion, "shred_per_stack_per_point", 2.0f) * static_cast<float>(pts374)
        : 0.0f;
    formation.shred_max_stacks = mech.GetFloat(kSkillId, BladeFormationNodes::SpiritCorrosion, "max_stacks", 8.0f);
    formation.shred_duration = mech.GetFloat(kSkillId, BladeFormationNodes::SpiritCorrosion, "duration", 4.0f);
    formation.burst_mult = (pts375 > 0) ? mech.GetFloat(kSkillId, BladeFormationNodes::Charge, "elemental_damage_mult", 2.0f) : 0.0f;

    // 攻击频率计算（疾风意 301 提升频率；巨剑 330 频率减半；神速 313 受攻速加成）
    const float freqInc = profile ? profile->delivery.sub_interval : (0.08f * static_cast<float>(pts301));
    float attackInterval = (1.0f / (1.0f + freqInc)) * (formation.has_giant_sword ? 2.0f : 1.0f);
    if (formation.has_godspeed) {
      if (const auto *stats = registry.try_get<CombatStats>(owner)) {
        const float asBonus = (std::max)(0.0f, (stats->attack_speed - 100.0f) * 0.75f / 100.0f);
        attackInterval /= (1.0f + asBonus);
      }
    }
    formation.attack_interval = attackInterval;

    // 1114 万剑归宗：激活该状态时灵剑决取消持续时间，转为持续开启形态。
    // 法力维持由 SkillSystem 的形态更新块按秒扣减；每秒消耗在此施放时一次性烘焙，
    // 避免 tick 热路径按字符串键查状态表（B-08）。无状态组件时回落默认 10.0f。
    const auto *castStatuses = registry.try_get<SkillStatusComponent>(owner);
    formation.continuous =
        castStatuses != nullptr &&
        HasActiveStatusFlag(*castStatuses, StatusFlags::InfiniteFormation);
    formation.mana_upkeep_per_second =
        castStatuses != nullptr
            ? GetActiveStatusParam(*castStatuses, StatusFlags::InfiniteFormation,
                                   "mana_per_second", 10.0f)
            : 10.0f;
    formation.mana_upkeep_accum = 0.0f;

    // 近战环绕 (Node 351) 半径与近战接触参数统一从 skill_mechanics 读取；
    // 角速度 (360/180 度/秒) 无对应机制键，沿用历史常量，不臆造新键。
    const float meleeOrbitRadius =
        mech.GetFloat(kSkillId, BladeFormationNodes::BladeOrbit, "melee_orbit_radius", 50.0f);
    const float meleeOrbitHitRadius =
        mech.GetFloat(kSkillId, BladeFormationNodes::BladeOrbit, "melee_orbit_hit_radius", 30.0f);
    const float meleeOrbitBaseDamage =
        mech.GetFloat(kSkillId, BladeFormationNodes::BladeOrbit, "melee_orbit_base_damage", 25.0f);

    // 环绕哨兵组件装配
    auto &sentinel = registry.emplace_or_replace<OrbitingSentinelComponent>(owner);
    sentinel.anchor_entity = owner;
    sentinel.skill_id = kSkillId;
    sentinel.count = formation.max_swords;
    sentinel.angular_velocity = formation.melee_orbit ? 360.0f : 180.0f;
    sentinel.orbit_radius = formation.melee_orbit ? meleeOrbitRadius : 60.0f;
    sentinel.attack_interval = formation.attack_interval;

    // 元素附魔与转质确定
    Tag element = Tag::None;
    float convRatio = 0.5f;
    if (formation.has_fire) {
      element = Tag::Fire;
      convRatio = 1.0f;
    } else if (formation.has_lightning) {
      element = Tag::Lightning;
      convRatio = 1.0f;
    } else {
      element = systems::BladeResourceService::GetHeavenlyAttunementElementTag(registry, owner);
      const float convBonus = (pts303 > 0)
          ? (mech.GetFloat(kSkillId, BladeFormationNodes::ElementalCore, "conv_efficiency_pct_per_point", 10.0f) / 100.0f) * static_cast<float>(pts303)
          : ((profile != nullptr && specState.elementalCorePoints > 0) ? 0.10f : 0.0f);
      convRatio = std::min(1.0f, 0.5f + convBonus);
    }

    // 灵剑实体生命周期与组件装配
    std::vector<entt::entity> existing;
    auto view = registry.view<SpiritSwordTag, SummonComponent>();
    for (auto e : view) {
      if (view.get<SummonComponent>(e).owner == owner) {
        existing.push_back(e);
      }
    }

    const float bonusCrit = profile ? profile->delivery.bonus_crit : (0.05f * static_cast<float>(pts331));
    const float bonusCritDamage = profile ? profile->delivery.bonus_crit_damage : (0.25f * static_cast<float>(pts332));

    // 灵剑限时化 (D4)：召唤持续 duration 秒后自动消散；重复施放仅刷新时长，不叠加数量。
    // 时长键缺失时回退 8.0s，避免灵剑退化为永久召唤。
    const float summonDuration =
        mech.GetFloat(kSkillId, BladeFormationNodes::SwordPool, "duration", 8.0f);

    for (auto e : existing) {
      // 重复施放：将存活时长刷新至满额（刷新而非叠加）
      if (auto *summon = registry.try_get<SummonComponent>(e)) {
        summon->lifetime = summon->max_lifetime = summonDuration;
      }
      auto &cb = registry.get_or_emplace<SummonCombatProfile>(e);
      cb.damage_scale = finalDamageScale;
      cb.bonus_crit = bonusCrit;
      cb.bonus_crit_damage = bonusCritDamage;
      auto &ai = registry.get_or_emplace<SpiritSwordAI>(e);
      ai.attack_interval = formation.attack_interval;
      ai.state = formation.melee_orbit ? SpiritSwordAI::State::MeleeOrbit : SpiritSwordAI::State::Idle;

      auto &aiProf = registry.get_or_emplace<SummonAIProfile>(e);
      aiProf.role = formation.melee_orbit ? SummonRole::Melee : SummonRole::Orbit;
      aiProf.command_mode = formation.mode == SpiritSwordMode::Elite ? SummonCommandMode::Aggressive : SummonCommandMode::Assist;
      aiProf.leash_radius = formation.search_radius;

      auto &rt = registry.get_or_emplace<SummonRuntimeState>(e);
      if (rt.proc_budget < cb.proc_budget_cap) {
        rt.proc_budget = cb.proc_budget_cap;
      }

      if (element != Tag::None) {
        auto &m = registry.emplace_or_replace<SkillModifierComponent>(e);
        m.damage_modifiers.clear();
        m.damage_modifiers.push_back({Tag::Physical, element, convRatio, ModifierType::Convert});
      }
    }

    const int cur = static_cast<int>(existing.size());
    if (cur > formation.max_swords) {
      for (int i = formation.max_swords; i < cur; ++i) {
        registry.destroy(existing[i]);
      }
    } else if (cur < formation.max_swords) {
      auto *pos = registry.try_get<Position>(owner);
      for (int i = cur; i < formation.max_swords; ++i) {
        auto sword = registry.create();
        registry.emplace<LocalLevelTag>(sword);
        registry.emplace<SpiritSwordTag>(sword);
        registry.emplace<Position>(sword, pos ? pos->x : 0.0f, pos ? pos->y : 0.0f);
        registry.emplace<Velocity>(sword, 0.0f, 0.0f);

        auto &sm = registry.emplace<SummonComponent>(sword);
        sm.owner = owner;
        sm.skill_id = kSkillId;
        sm.archetype_id = SummonArchetype::SpiritSword;
        sm.lifetime = sm.max_lifetime = summonDuration; // 限时召唤 (D4)

        auto &aiProf = registry.emplace<SummonAIProfile>(sword);
        aiProf.role = formation.melee_orbit ? SummonRole::Melee : SummonRole::Orbit;
        aiProf.command_mode = formation.mode == SpiritSwordMode::Elite ? SummonCommandMode::Aggressive : SummonCommandMode::Assist;
        aiProf.leash_radius = formation.search_radius;
        aiProf.retarget_interval = 0.2f;

        auto &rt = registry.emplace<SummonRuntimeState>(sword);
        rt.proc_budget = 6.0f;

        auto &ai = registry.emplace<SpiritSwordAI>(sword);
        ai.orbit_angle = (360.0f / static_cast<float>(formation.max_swords)) * static_cast<float>(i);
        ai.attack_interval = formation.attack_interval;
        ai.state = formation.melee_orbit ? SpiritSwordAI::State::MeleeOrbit : SpiritSwordAI::State::Idle;

        auto &cb = registry.emplace<SummonCombatProfile>(sword);
        cb.damage_scale = finalDamageScale;
        cb.bonus_crit = bonusCrit;
        cb.bonus_crit_damage = bonusCritDamage;
        cb.melee_orbit_hit_radius = meleeOrbitHitRadius;
        cb.melee_orbit_base_damage = meleeOrbitBaseDamage;

        if (element != Tag::None) {
          auto &m = registry.emplace_or_replace<SkillModifierComponent>(sword);
          m.damage_modifiers.clear();
          m.damage_modifiers.push_back({Tag::Physical, element, convRatio, ModifierType::Convert});
        }

        // 新召唤剑的组件已就绪：发 OnSummon；达到上限后销毁的旧剑不走此分支。
        CombatEvent summonEvent =
            CombatEventFactory::CreateOnSummon(owner, sword, kSkillId);
        summonEvent.trigger_depth = exec.trigger_depth;
        CombatEventDispatcher::Dispatch(registry, summonEvent);
      }
    }

    // 紫电紫雷 (Node 372) 转质形态：施法瞬间瞬移至目标点并发起攻击；按 GDD L276
    // 「瞬移攻击，击中后...释放静电场」，落雷结算与静电场释放延后到命中 (DoHit)，
    // 未命中则不放场。场参数与瞬移落点在此一次性缓存，避免 DoHit 热路径 GetFloat。
    if (formation.has_lightning) {
      formation.static_field_radius = mech.GetFloat(
          kSkillId, BladeFormationNodes::ElementLightning, "static_field_radius", 60.0f);
      formation.static_field_duration = mech.GetFloat(
          kSkillId, BladeFormationNodes::ElementLightning, "static_field_duration", 2.0f);
      formation.static_field_pending = true;

      // 瞬移落点：以施法者为圆心收敛到索敌半径内（防越界瞬移），位置不同才写入
      formation.static_field_center = exec.target_pos;
      if (auto *pos = registry.try_get<Position>(owner)) {
        Vector2 from{pos->x, pos->y};
        Vector2 to{exec.target_pos.x, exec.target_pos.y};
        const float dist = Vector2Distance(from, to);
        if (dist > formation.search_radius && dist > 0.0f) {
          const float scale = formation.search_radius / dist;
          to.x = from.x + (to.x - from.x) * scale;
          to.y = from.y + (to.y - from.y) * scale;
        }
        formation.static_field_center = to;
        if (pos->x != to.x || pos->y != to.y) {
          pos->x = to.x;
          pos->y = to.y;
        }
      }
    }
  }

  // 373 雷弧连锁候选枚举：优先复用 gameplay 注入的空间网格 (SharedContext::spatialGrid)
  // 缩小搜索范围；单测等无 SharedContext 的场景回退为旧的线性遍历，保证命中集合一致。
  // 网格只做粗筛（不保证精确半径），由本 helper 基于网格帧初缓存位置做精确距离过滤
  // （帧内快速位移有固有偏差，线性回退用活体位置）。
  // onCandidate 返回 false 表示停止枚举；网格回调不支持中断，此时仅忽略其结果。
  template <typename Func>
  static void ForEachChainCandidate(entt::registry &reg, entt::entity victim,
                                    const Position &center, float radiusSqr,
                                    Func &&onCandidate) {
    const SharedContext *shared = GetSharedContext(reg);
    const systems::SpatialHashGrid *grid = shared ? shared->spatialGrid : nullptr;
    if (grid != nullptr) {
      grid->query(center, std::sqrt(radiusSqr), [&](entt::entity e, const Position &pos) {
        // 网格在帧初重建，可能残留本帧已销毁或已标记死亡的实体，需逐项复核
        if (!reg.valid(e) || e == victim) return;
        if (!reg.all_of<EnemyTag>(e) || reg.any_of<KilledTag>(e)) return;
        if (Vector2DistanceSqr({center.x, center.y}, {pos.x, pos.y}) <= radiusSqr) {
          (void)onCandidate(e);
        }
      });
      return;
    }
    auto enemyView = reg.view<EnemyTag, Position>();
    for (auto e : enemyView) {
      // 与网格路径口径一致：SpatialGrid 帧初 rebuild 已排除 DormantTag，回退路径同样跳过休眠敌人
      if (e == victim || reg.any_of<KilledTag>(e) || reg.any_of<DormantTag>(e)) continue;
      const auto &pos = enemyView.get<Position>(e);
      if (Vector2DistanceSqr({center.x, center.y}, {pos.x, pos.y}) <= radiusSqr) {
        if (!onCandidate(e)) break;
      }
    }
  }

  static void DoHit(entt::registry &reg, entt::entity attacker, entt::entity victim, Tag,
                    bool is_crit) {
    if (!reg.valid(attacker)) return;
    auto *formation = reg.try_get<BladeFormationComponent>(attacker);
    if (!formation) return;

    const auto &mech = data::SkillMechanicsRegistry::Get();

    // 命中回蓝 (Legacy Talent 321 / 兼容验证)
    if (formation->mana_on_hit) {
      if (auto *stats = reg.try_get<CombatStats>(attacker)) {
        stats->mana = std::min(stats->max_mana, stats->mana + 2.0f);
        reg.get_or_emplace<StatsDirty>(attacker);
      }
    }

    // 御剑共振 (Node 315)：御剑步期间灵剑命中有 10%...30% 几率回复 1 层剑意
    if (formation->sword_step_intent_chance > 0.0f) {
      if (auto *effects = reg.try_get<ActiveEffectsComponent>(attacker)) {
        if (effects->Get(BuffId::SwordStep) != nullptr) {
          const float roll = utils::ThreadSafeRandom::GetFloat01();
          if (roll <= formation->sword_step_intent_chance) {
            systems::BladeResourceService::Gain(reg, attacker, 1, kSkillId);
          }
        }
      }
    }

    if (!reg.valid(victim)) return;

    // 373/375 伤害基数：灵剑单发攻击等效伤害（武器均值 × 最终伤害缩放）
    float baseHit = 0.0f;
    if (const auto *stats = reg.try_get<CombatStats>(attacker)) {
      baseHit = ((stats->min_weapon_damage + stats->max_weapon_damage) * 0.5f) * formation->final_damage_scale;
    }

    // 剑压 (Node 333)：巨剑命中时使敌人受到的所有物理伤害增加 (Taken) 5%...15%
    if (formation->has_giant_sword && formation->taken_phys_pct > 0.0f) {
      const float takenPct = formation->taken_phys_pct;
      BuffEffect debuff{
        .id = "SwordPressure",
        .name = "Sword Pressure",
        .type = BuffType::DefenseDown,
        .duration = 4.0f,
        .remaining = 4.0f,
        .is_debuff = true
      };
      debuff.modifiers.push_back({
        .value = -takenPct,
        .type = StatType::ResistPhysical,
        .mode = ModifierMode::Flat
      });
      reg.get_or_emplace<ActiveEffectsComponent>(victim).AddOrRefresh(debuff);
      reg.get_or_emplace<StatsDirty>(victim);
    }

    // 碎岩 (Node 334)：巨剑命中时有 33%...100% 几率击晕普通敌人 0.5s，并施加 1 层护甲击碎
    if (formation->has_giant_sword && formation->crush_stun_chance > 0.0f) {
      const float stunChance = formation->crush_stun_chance;
      if (utils::ThreadSafeRandom::GetFloat01() <= stunChance) {
        AilmentApplyRequest stunReq{
          .ailment = AilmentType::Stun,
          .source = attacker,
          .duration = formation->crush_stun_duration
        };
        (void)ResolveAilmentApply(reg, victim, stunReq);
      }
      // modifier 已承载全额破甲，max_stacks 取当前 stacks 仅作展示冻结，无钳制语义
      BuffEffect shred{
        .id = std::string(BuffIdToString(BuffId::ArmorShred)),
        .name = "Armor Shred",
        .type = BuffType::DefenseDown,
        .duration = 4.0f,
        .remaining = 4.0f,
        .stacks = 1,
        .max_stacks = 1,
        .is_debuff = true
      };
      shred.modifiers.push_back({
        .value = -10.0f,
        .type = StatType::Armor,
        .mode = ModifierMode::Flat
      });
      reg.get_or_emplace<ActiveEffectsComponent>(victim).AddOrRefresh(shred);
      reg.get_or_emplace<StatsDirty>(victim);
    }

    // 地火明夷 (Node 370) & 灼魂剑舞 (Node 371)：命中必点燃，点燃持续与伤害按活跃灵剑缩放
    if (formation->has_fire) {
      const float durMult = formation->ignite_duration_mult;
      const float baseDur = formation->ignite_base_duration;
      const float dotExtra = (formation->ignite_dot_per_sword > 0.0f)
          ? formation->ignite_dot_per_sword * static_cast<float>(formation->current_swords)
          : 0.0f;
      AilmentApplyRequest fireReq{
        .ailment = AilmentType::Ignite,
        .source = attacker,
        .magnitude = formation->ignite_base_magnitude + dotExtra,
        .duration = baseDur * durMult,
        .stacks = 1
      };
      (void)ResolveAilmentApply(reg, victim, fireReq);
    }

    // 紫电紫雷 (Node 372) & 雷弧连锁 (Node 373)
    if (formation->has_lightning) {
      AilmentApplyRequest shockReq{
        .ailment = AilmentType::Shock,
        .source = attacker,
        .magnitude = 1.0f,
        .duration = 4.0f,
        .stacks = 1
      };
      (void)ResolveAilmentApply(reg, victim, shockReq);

      // 雷弧连锁 (Node 373)：若敌人已感电，产生闪电弧向 1...3 名附近敌人连锁
      if (formation->pts373 > 0 && reg.all_of<Position>(victim)) {
        bool victimShocked = false;
        if (const auto *fx = reg.try_get<ActiveEffectsComponent>(victim)) {
          for (const auto &b : fx->effects) {
            // 托管感电由 AilmentEngine 写入 type=Shock (id 为大写 "Shock")，无需子串匹配
            if (b.remaining > 0.0f && b.type == BuffType::Shock) {
              victimShocked = true;
              break;
            }
          }
        }
        if (victimShocked) {
          const auto &vPos = reg.get<Position>(victim);
          // 候选数超过链上限时，实际命中子集取决于遍历序（网格路径为桶哈希序、
          // 线性回退为 EnTT view 序），如需确定性可按距离排序后截取
          int chainsLeft = std::min(3, formation->pts373);
          const float chainRadiusSqr = formation->chain_radius * formation->chain_radius;
          // 空间网格的哈希桶存在跨单元格碰撞，同一实体可能被重复返回，
          // 用小数组去重以保持旧线性遍历“每个目标至多命中一次”的语义
          std::array<entt::entity, 3> hitTargets{};
          int hitCount = 0;
          ForEachChainCandidate(reg, victim, vPos, chainRadiusSqr, [&](entt::entity eEnt) {
            if (chainsLeft <= 0) return false;
            for (int i = 0; i < hitCount; ++i) {
              if (hitTargets[static_cast<size_t>(i)] == eEnt) return chainsLeft > 0;
            }
            DamagePool pool;
            pool.Add(Tag::Lightning, baseHit * formation->chain_damage_pct);
            DamageRequest req;
            req.origin = DamageOrigin::SecondaryProc;
            req.attacker = attacker;
            req.defender = eEnt;
            req.skill_id = kSkillId;
            req.base_pool = pool;
            req.additional_tags = Tag::Lightning | Tag::SecondaryHit;
            (void)ResolveDamage(reg, req, attacker);
            hitTargets[static_cast<size_t>(hitCount++)] = eEnt;
            chainsLeft--;
            return chainsLeft > 0;
          });
        }
      }

      // 落雷本体与静电场释放：仅本次施法后的首次命中触发（裁决②）。落雷伤害
      // 复用 DoHit 已算出的 baseHit，静电场落在瞬移落点且零伤害（裁决①）。
      if (formation->static_field_pending) {
        formation->static_field_pending = false;
        DamagePool strikePool;
        strikePool.Add(Tag::Lightning, baseHit);
        DamageRequest strikeReq;
        strikeReq.origin = DamageOrigin::SecondaryProc;
        strikeReq.attacker = attacker;
        strikeReq.defender = victim;
        strikeReq.skill_id = kSkillId;
        strikeReq.base_pool = strikePool;
        strikeReq.additional_tags = Tag::Lightning | Tag::SecondaryHit;
        (void)ResolveDamage(reg, strikeReq, attacker);

        auto fieldEnt = reg.create();
        reg.emplace<LocalLevelTag>(fieldEnt);
        reg.emplace<Position>(fieldEnt, formation->static_field_center.x,
                              formation->static_field_center.y);
        auto &field = reg.emplace<ShockFieldComponent>(fieldEnt);
        field.owner = attacker;
        field.skill_id = kSkillId;
        field.center = formation->static_field_center;
        field.radius = formation->static_field_radius;
        field.remaining = formation->static_field_duration;
        field.tick_interval = 0.5f;
        field.tick_timer = 0.5f;
        // field.damage 保持 NSDMI 0：静电场零伤害，仅周期性施加零强度感电
      }
    }

    // 灵剑蚀甲 (Node 374)：攻击带有对应元素异常（点燃/感电）的敌人，降低对应元素抗性 2...8 点（最多 8 层），持续 4 秒
    if (formation->shred_per_stack > 0.0f) {
      bool victimHasAilment = false;
      Tag shredElement = Tag::None;
      if (const auto *fx = reg.try_get<ActiveEffectsComponent>(victim)) {
        for (const auto &b : fx->effects) {
          if (b.remaining > 0.0f) {
            if (formation->has_fire && (b.type == BuffType::Burn || b.kind == BuffKind::Ignite)) {
              victimHasAilment = true;
              shredElement = Tag::Fire;
              break;
            }
            if (formation->has_lightning && b.type == BuffType::Shock) {
              victimHasAilment = true;
              shredElement = Tag::Lightning;
              break;
            }
          }
        }
      }
      if (victimHasAilment && shredElement != Tag::None) {
        const float shredPerStack = formation->shred_per_stack;
        const float maxStacks = formation->shred_max_stacks;
        const float dur = formation->shred_duration;
        const BuffId debuffId = (shredElement == Tag::Fire)
            ? BuffId::SpiritCorrosionFire
            : BuffId::SpiritCorrosionLightning;
        auto &fx = reg.get_or_emplace<ActiveEffectsComponent>(victim);
        // 走零分配 string_view 重载，避免构造临时 std::string（code_standard §2.1/§7.2）
        BuffEffect *existing = fx.Get(BuffIdToString(debuffId));
        if (existing) {
          existing->duration = dur;
          existing->remaining = dur;
          if (existing->stacks < static_cast<int>(maxStacks)) {
            existing->stacks++;
          }
          existing->max_stacks = static_cast<int>(maxStacks);
          existing->modifiers.clear();
          existing->modifiers.push_back({
            .value = -shredPerStack * static_cast<float>(existing->stacks),
            .type = (shredElement == Tag::Fire) ? StatType::ResistFire : StatType::ResistLightning,
            .mode = ModifierMode::Flat
          });
        } else {
          BuffEffect debuff{
            .id = std::string(BuffIdToString(debuffId)),
            .name = "Spirit Corrosion",
            .type = BuffType::DefenseDown,
            .duration = dur,
            .remaining = dur,
            .stacks = 1,
            .max_stacks = static_cast<int>(maxStacks),
            .is_debuff = true
          };
          debuff.modifiers.push_back({
            .value = -shredPerStack,
            .type = (shredElement == Tag::Fire) ? StatType::ResistFire : StatType::ResistLightning,
            .mode = ModifierMode::Flat
          });
          fx.AddOrRefresh(debuff);
        }
        reg.get_or_emplace<StatsDirty>(victim);
      }
    }

    // 灵剑充能 (Node 375)：每攻击 N 次，下一次造成双倍元素伤害并引爆范围内该元素异常。
    // 触发阈值与引爆半径均来自 skill_mechanics (hits_required_base / hits_reduction_per_point /
    // detonate_radius)，禁止硬编码。
    if (formation->pts375 > 0 && (formation->has_fire || formation->has_lightning)) {
      const int hitsBase = static_cast<int>(
          mech.GetFloat(kSkillId, BladeFormationNodes::Charge, "hits_required_base", 5.0f));
      const int hitsReduction = static_cast<int>(
          mech.GetFloat(kSkillId, BladeFormationNodes::Charge, "hits_reduction_per_point", 1.0f));
      const int hitsRequired = std::max(1, hitsBase - hitsReduction * formation->pts375);
      formation->charge_attack_counter++;
      if (formation->charge_attack_counter >= hitsRequired) {
        formation->charge_attack_counter = 0;
        const Tag elemTag = formation->has_fire ? Tag::Fire : Tag::Lightning;
        const float detonateRadius = mech.GetFloat(
            kSkillId, BladeFormationNodes::Charge, "detonate_radius", 80.0f);

        // 引爆结算：先消费目标身上对应的元素异常栈（GDD L279「引爆范围内的该元素
        // 异常」），再与半径内其他敌人同享一次双倍元素伤害。先移除可避免目标被本次
        // 爆发击杀后组件已销毁而无法拔除。
        const auto detonate = [&](entt::entity target) {
          if (auto *fx = reg.try_get<ActiveEffectsComponent>(target)) {
            const auto removed = std::erase_if(
                fx->effects, [&](const BuffEffect &b) {
                  return (elemTag == Tag::Fire)
                             ? (b.type == BuffType::Burn || b.kind == BuffKind::Ignite)
                             : (b.type == BuffType::Shock);
                });
            if (removed > 0) {
              reg.get_or_emplace<StatsDirty>(target);
            }
          }
          DamagePool pool;
          pool.Add(elemTag, baseHit * formation->burst_mult);
          DamageRequest detReq;
          detReq.origin = DamageOrigin::SecondaryProc;
          detReq.attacker = attacker;
          detReq.defender = target;
          detReq.skill_id = kSkillId;
          detReq.base_pool = pool;
          detReq.additional_tags = elemTag | Tag::SecondaryHit;
          (void)ResolveDamage(reg, detReq, attacker);
        };
        detonate(victim);
        if (reg.all_of<Position>(victim)) {
          const auto &vPos = reg.get<Position>(victim);
          const float detonateRadiusSqr = detonateRadius * detonateRadius;
          ForEachChainCandidate(reg, victim, vPos, detonateRadiusSqr,
                                [&](entt::entity e) {
            detonate(e);
            return true;
          });
        }
      }
    }

    // 弱点锁定 (Node 331)：巨剑暴击时对周围造成范围伤害（半径来自 splash_radius）。
    // GDD L257 明文限定巨剑形态，与同分支 333/334 一致加 has_giant_sword 门控；
    // 点亮判定按需从活跃技能槽读取，仅暴击时付出读取成本。
    if (formation->has_giant_sword && is_crit && reg.all_of<Position>(victim)
        && ResolveState(reg, attacker).weakPointCritPoints > 0) {
      const float splashRadius = mech.GetFloat(
          kSkillId, BladeFormationNodes::WeakPointCrit, "splash_radius", 60.0f);
      const auto &vPos = reg.get<Position>(victim);
      const float splashRadiusSqr = splashRadius * splashRadius;
      ForEachChainCandidate(reg, victim, vPos, splashRadiusSqr, [&](entt::entity e) {
        DamagePool pool;
        pool.Add(Tag::Physical, baseHit);
        DamageRequest splashReq;
        splashReq.origin = DamageOrigin::SecondaryProc;
        splashReq.attacker = attacker;
        splashReq.defender = e;
        splashReq.skill_id = kSkillId;
        splashReq.base_pool = pool;
        splashReq.additional_tags = Tag::Physical | Tag::SecondaryHit;
        (void)ResolveDamage(reg, splashReq, attacker);
        return true;
      });
    }
  }
};

REGISTER_SKILL_BEHAVIOR(BladeFormation)
void RegisterBladeFormation() {}
} // namespace NoMoreDay::skills
