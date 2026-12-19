#include "game/foundation/data/TagRegistry.hpp"
#include "TestCommon.hpp"
#include "game/foundation/components/skill/BladeWardComponent.hpp"
#include "game/foundation/components/Progression.hpp"

#include <nlohmann/json.hpp>

#include "engine/render/GPUSkillEffectSystem.hpp"
#include "game/application/persistence/SaveManager.hpp"
#include "game/application/ui/GameUiSnapshotBuilder.hpp"
#include "game/contracts/CombatEvents.hpp"
#include "game/contracts/impl/CombatEventDispatcher.hpp"
#include "game/contracts/impl/ProcBudgetManager.hpp"
#include "game/contracts/impl/StatsSystem.hpp"
#include "game/foundation/SkillFrameworkConfig.hpp"
#include "game/foundation/components/AIComponent.hpp"
#include "game/foundation/components/ActiveMechanismComponent.hpp"
#include "game/foundation/components/AdvancedAffixComponents.hpp"
#include "game/foundation/components/TransformComponents.hpp"
#include "game/foundation/components/EntityLifecycleComponents.hpp"
#include "game/foundation/components/GameplayCommonComponents.hpp"
#include "game/foundation/components/DeliveryArchetypes.hpp"
#include "game/foundation/components/DynamicStatWatchComponent.hpp"
#include "game/foundation/components/EntityModifierRuntimeComponent.hpp"
#include "game/foundation/components/Buff.hpp"
#include "game/foundation/components/EquipmentComponent.hpp"
#include "game/foundation/components/InventoryComponent.hpp"
#include "game/foundation/components/ItemComponent.hpp"
#include "game/foundation/components/PersistentCooldownComponent.hpp"
#include "game/foundation/components/PlayerState.hpp"
#include "game/foundation/components/Projectile.hpp"
#include "game/foundation/components/skill/SkillIds.hpp"
#include "game/foundation/components/skill/DamagePool.hpp"
#include "game/foundation/components/skill/SkillProfileDefs.hpp"
#include "game/foundation/components/skill/BladeMasteryComponents.hpp"
#include "game/foundation/components/skill/SummonAndFieldComponents.hpp"
#include "game/foundation/components/SkillStatusComponent.hpp"
#include "game/foundation/components/StatModifiers.hpp"
#include "game/foundation/components/CombatStats.hpp"
#include "game/foundation/components/skill/PersistentFieldComponents.hpp"
#include "game/foundation/components/TriggerRuleComponent.hpp"
#include "game/foundation/data/AstrolabeRegistry.hpp"
#include "game/foundation/data/SaveData.hpp"
#include "game/foundation/data/SkillMechanicsRegistry.hpp"
#include "game/foundation/data/SkillRegistry.hpp"
#include "game/foundation/data/StatusSkillRegistry.hpp"
#include "game/systems/combat/AilmentEngine.hpp"
#include "game/systems/combat/CombatSystem.hpp"
#include "game/systems/combat/DamagePipeline.hpp"
#include "game/contracts/impl/HealthEdgeEvents.hpp"
#include "game/systems/item/InventorySystem.hpp"
#include "game/systems/combat/MovementStanceSystem.hpp"
#include "game/systems/physics/PhysicsSystem.hpp"
#include "game/systems/physics/SpatialGrid.hpp"
#include "game/foundation/stats/AttributePipeline.hpp"
#include "game/systems/skill/AreaFieldDeliverySystem.hpp"
#include "game/systems/skill/BeamChannelDeliverySystem.hpp"
#include "game/systems/skill/BoomerangDeliverySystem.hpp"
#include "game/systems/skill/CapabilityAssembler.hpp"
#include "game/systems/skill/ChainBranchDeliverySystem.hpp"
#include "game/systems/skill/DataDrivenSkillExecutor.hpp"
#include "game/systems/skill/MobilityDeliverySystem.hpp"
#include "game/systems/skill/OrbitingSentinelDeliverySystem.hpp"
#include "game/systems/skill/PassiveMechanismSystem.hpp"
#include "game/systems/skill/PersistentCooldownService.hpp"
#include "game/systems/skill/ProcEngine.hpp"
#include "game/systems/skill/ProjectileSystem.hpp"
#include "game/systems/skill/SkillStatusService.hpp"
#include "game/systems/skill/SkillSystem.hpp"
#include "game/systems/skill/SummonCombatBridge.hpp"
#include "game/systems/skill/SummonLifecycleSystem.hpp"
#include "game/systems/skill/SkillBehaviorRegistry.hpp"
#include "game/systems/world/MapSystem.hpp"

#include <algorithm>
#include <cstdio>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace NoMoreDay {
namespace {

constexpr float kDt = 1.0f / 60.0f;

int FindSkillSlotInActive(const ActiveSkillsComponent &active,
                          uint32_t skill_id) {
  for (size_t i = 0; i < active.slots.size(); ++i) {
    if (active.slots[i].id == skill_id) {
      return static_cast<int>(i);
    }
  }
  return -1;
}

void LoadFormalData() {
  SkillRegistry::Get().LoadFromJson("assets/data/skills.json");
  REQUIRE(SkillRegistry::Get().LoadAuxSkillsFromJson(
      "assets/data/aux_skills.json"));
  REQUIRE(StatusSkillRegistry::Get().LoadFromJson(
      "assets/data/status_skills.json"));
  SkillBehaviorRegistry::Initialize();
  CombatEventDispatcher::Init();
  SkillSystem::InitHooks();
  REQUIRE(ReloadModifierRuntimeFromAsset());
  ProcBudgetManager::Get().ResetForTests();
  ProcBudgetManager::Get().BeginFrame(kDt);
}

entt::entity MakePlayer(entt::registry &registry, float x = 0.0f,
                        float y = 0.0f, float hp = 1000.0f,
                        float mana = 500.0f) {
  const entt::entity entity = registry.create();
  registry.emplace<PlayerTag>(entity);
  registry.emplace<Position>(entity, x, y);
  auto &stats = registry.emplace<CombatStats>(entity);
  stats.max_health = hp;
  stats.health = hp;
  stats.max_mana = mana;
  stats.mana = mana;
  stats.crit_chance = 0.0f;
  // 固定夹具命中率，避免默认 3% 未命中使事件路由用例随机丢失事件。
  stats.accuracy = 1.0f;
  auto &health = registry.emplace<HealthComponent>(entity);
  health.max = hp;
  health.current = hp;
  registry.emplace<PrimaryStats>(entity, 20.0f, 20.0f, 20.0f, 20.0f);
  auto &equipment = registry.emplace<EquipmentComponent>(entity);
  equipment.slots.fill(entt::null);
  registry.emplace<AstrolabeComponent>(entity);
  registry.emplace<ActiveSkillsComponent>(entity);
  registry.emplace<GlobalModifierComponent>(entity);
  registry.emplace<StatsDirty>(entity);
  return entity;
}

entt::entity MakeEnemy(entt::registry &registry, float x, float y,
                       float hp = 500.0f) {
  const entt::entity entity = registry.create();
  registry.emplace<EnemyTag>(entity);
  registry.emplace<Position>(entity, x, y);
  auto &stats = registry.emplace<CombatStats>(entity);
  stats.max_health = hp;
  stats.health = hp;
  stats.mana = 0.0f;
  stats.max_mana = 0.0f;
  // 固定夹具伤害，避免默认 5% 暴击使单次扣血越过满血边沿阈值。
  stats.crit_chance = 0.0f;
  // 固定夹具命中率，避免默认 3% 未命中使事件路由用例随机丢失事件。
  stats.accuracy = 1.0f;
  auto &health = registry.emplace<HealthComponent>(entity);
  health.max = hp;
  health.current = hp;
  return entity;
}

void SetSlot(entt::registry &registry, entt::entity player, int slot,
             uint32_t skill_id) {
  auto &skills = registry.get<ActiveSkillsComponent>(player);
  auto &s = skills.slots[static_cast<size_t>(slot)];
  s.id = skill_id;
  s.cooldown = 0.0f;
  s.current_charges = 1;
}

void ApplyStatus(entt::registry &registry, entt::entity target,
                 uint32_t status_id, TriggerSourceKind source_kind =
                                             TriggerSourceKind::StatusSkill,
                 uint32_t source_id = 0, int16_t stacks = 1) {
  const auto *def = StatusSkillRegistry::Get().Get(status_id);
  REQUIRE(def != nullptr);
  SkillStatusApplyParams params;
  params.status_skill_id = status_id;
  params.source_kind = source_kind;
  params.source_id = source_id == 0 ? status_id : source_id;
  params.caster = target;
  params.stacks = stacks;
  params.max_stacks = def->max_stacks > 0 ? def->max_stacks : stacks;
  params.duration = def->default_duration;
  params.remaining = def->default_duration;
  params.status_flags = def->status_flags;
  params.stack_policy = def->stack_policy;
  REQUIRE(SkillStatusService::ApplyStatus(registry, target, params));
}

DamageRequest MakeDamageRequest(entt::entity attacker, entt::entity defender,
                                uint32_t skill_id, float damage = 50.0f) {
  DamageRequest request;
  request.attacker = attacker;
  request.defender = defender;
  request.skill_id = skill_id;
  request.base_pool = DamagePool{};
  request.base_pool.Add(Tag::Physical, damage);
  request.additional_tags = Tag::Hit;
  return request;
}

const SkillStatusInstance *FindStatus(const entt::registry &registry,
                                      entt::entity entity,
                                      uint32_t status_id) {
  const auto *component = registry.try_get<SkillStatusComponent>(entity);
  if (component == nullptr) {
    return nullptr;
  }
  for (uint8_t i = 0; i < component->ClampedCount(); ++i) {
    if (component->instances[i].status_skill_id == status_id) {
      return &component->instances[i];
    }
  }
  return nullptr;
}

int CountAilmentStacks(const entt::registry &registry, entt::entity entity,
                       AilmentType type) {
  const auto *effects = registry.try_get<ActiveEffectsComponent>(entity);
  if (effects == nullptr) {
    return 0;
  }
  int stacks = 0;
  for (const auto &buff : effects->effects) {
    if (buff.managed_ailment &&
        buff.ailment_type == static_cast<uint8_t>(type)) {
      stacks += buff.stacks;
    }
  }
  return stacks;
}

int CountRules(const entt::registry &registry, entt::entity entity,
               TriggerSourceKind kind, uint32_t source_id) {
  const auto *component = registry.try_get<TriggerRuleComponent>(entity);
  if (component == nullptr) {
    return 0;
  }
  int count = 0;
  for (uint8_t i = 0; i < component->rule_count; ++i) {
    const auto &rule = component->rules[i];
    if (rule.source_kind == kind && rule.source_id == source_id) {
      ++count;
    }
  }
  return count;
}

TriggerRule MakeTempRule(uint32_t rule_id, CombatEventType event,
                         TriggerActionKind action, uint32_t source_id = 7777) {
  TriggerRule rule;
  rule.rule_id = rule_id;
  rule.listen_event = event;
  rule.action_kind = action;
  rule.source_kind = TriggerSourceKind::StatusSkill;
  rule.source_id = source_id;
  rule.base_chance = 1.0f;
  rule.use_proc_scaling = false;
  rule.internal_cooldown = 0.0f;
  return rule;
}

void AddTempRule(entt::registry &registry, entt::entity entity,
                 const TriggerRule &rule) {
  auto &component = registry.get_or_emplace<TriggerRuleComponent>(entity);
  REQUIRE(component.AddRule(rule));
}

const PersistentCooldownSlot *
FindPersistentCooldown(const entt::registry &registry, entt::entity entity,
                       uint32_t entry_id) {
  const auto *component = registry.try_get<PersistentCooldownComponent>(entity);
  if (component == nullptr) {
    return nullptr;
  }
  for (uint8_t i = 0; i < component->ClampedCount(); ++i) {
    if (component->slots[i].entry_id == entry_id) {
      return &component->slots[i];
    }
  }
  return nullptr;
}

// 测试专用阻挡地图：10 号瓦片及右侧为墙，左侧可走。
struct TestBlockingMap : public MapSystem {
  bool isWalkable(int x, int y) const override {
    if (x < 0 || y < 0 || x >= 16 || y >= 16) {
      return false;
    }
    return x < 10;
  }
};

int CountExecutions(const entt::registry &registry, uint32_t skill_id) {
  int count = 0;
  for (auto e : registry.view<SkillExecution>()) {
    if (registry.get<SkillExecution>(e).skill_id == skill_id) {
      ++count;
    }
  }
  return count;
}

int CountExecutionsAtDepth(const entt::registry &registry, uint32_t skill_id,
                           uint8_t depth) {
  int count = 0;
  for (auto e : registry.view<SkillExecution>()) {
    const auto &exec = registry.get<SkillExecution>(e);
    if (exec.skill_id == skill_id && exec.trigger_depth == depth) {
      ++count;
    }
  }
  return count;
}

struct EventProbe {
  entt::registry registry;
  systems::SpatialHashGrid grid{128, 128, 32.0f};
  entt::entity player = entt::null;
  entt::entity enemy = entt::null;
};

void InitProbe(EventProbe &probe) {
  StatsSystem::Reset();
  ProcBudgetManager::Get().ResetForTests();
  ProcBudgetManager::Get().BeginFrame(kDt);
  probe.player = MakePlayer(probe.registry);
  probe.enemy = MakeEnemy(probe.registry, 50.0f, 0.0f, 5000.0f);
  probe.grid.rebuild(probe.registry.view<Position>(), probe.registry);
}

} // namespace

TEST_CASE("[Integration] SkillFrameworkV2 - All 30 event types route from real emitters") {
  TestSetupScope scope;
  LoadFormalData();

  // 规则由临时 TriggerRuleComponent 承载，事件必须来自真实游戏系统。
  auto probeAndExpect = [](CombatEventType event, uint32_t rule_id,
                           auto &&emitAndVerify, int expected_count = 1) {
    EventProbe w;
    InitProbe(w);
    auto probe_rule =
        MakeTempRule(rule_id, event, TriggerActionKind::CastSkill);
    probe_rule.cast_skill_id = 2002;
    AddTempRule(w.registry, w.player, probe_rule);
    emitAndVerify(w);
    CHECK(CountExecutions(w.registry, 2002) == expected_count);
  };

  // --- 19 种真实发射事件 ---
  // 命中系：OnSkillHit / OnDealDamage / OnMeleeHit / OnProjectileHit /
  // OnAreaHit / OnCrit
  probeAndExpect(CombatEventType::OnSkillHit, 9101, [](EventProbe &w) {
    CHECK(DamagePipeline::Execute(
              w.registry, MakeDamageRequest(w.player, w.enemy, 1001, 20.0f)).damage.total_damage > 0.0f);
  });
  probeAndExpect(CombatEventType::OnDealDamage, 9102, [](EventProbe &w) {
    CHECK(DamagePipeline::Execute(
              w.registry, MakeDamageRequest(w.player, w.enemy, 1001, 20.0f)).damage.total_damage > 0.0f);
  });
  probeAndExpect(CombatEventType::OnMeleeHit, 9103, [](EventProbe &w) {
    auto request = MakeDamageRequest(w.player, w.enemy, 1001, 20.0f);
    request.additional_tags = Tag::Hit | Tag::Melee;
    CHECK(DamagePipeline::Execute(w.registry, request).damage.total_damage > 0.0f);
  });
  probeAndExpect(CombatEventType::OnProjectileHit, 9104, [](EventProbe &w) {
    auto request = MakeDamageRequest(w.player, w.enemy, 1001, 20.0f);
    request.additional_tags = Tag::Hit | Tag::Projectile;
    CHECK(DamagePipeline::Execute(w.registry, request).damage.total_damage > 0.0f);
  });
  probeAndExpect(CombatEventType::OnAreaHit, 9105, [](EventProbe &w) {
    auto request = MakeDamageRequest(w.player, w.enemy, 1001, 20.0f);
    request.additional_tags = Tag::Hit | Tag::Area;
    CHECK(DamagePipeline::Execute(w.registry, request).damage.total_damage > 0.0f);
  });
  probeAndExpect(CombatEventType::OnCrit, 9106, [](EventProbe &w) {
    w.registry.get<CombatStats>(w.player).crit_chance = 1.0f;
    CHECK(DamagePipeline::Execute(
              w.registry, MakeDamageRequest(w.player, w.enemy, 1001, 20.0f)).damage.total_damage > 0.0f);
  });

  // 击杀系：OnKill / OnOverkill
  probeAndExpect(CombatEventType::OnKill, 9107, [](EventProbe &w) {
    w.registry.get<HealthComponent>(w.enemy).current = 10.0f;
    w.registry.get<CombatStats>(w.enemy).health = 10.0f;
    CHECK(DamagePipeline::Execute(
              w.registry, MakeDamageRequest(w.player, w.enemy, 1001, 200.0f)).damage.total_damage > 0.0f);
  });
  probeAndExpect(CombatEventType::OnOverkill, 9108, [](EventProbe &w) {
    w.registry.get<HealthComponent>(w.enemy).current = 10.0f;
    w.registry.get<CombatStats>(w.enemy).health = 10.0f;
    CHECK(DamagePipeline::Execute(
              w.registry, MakeDamageRequest(w.player, w.enemy, 1001, 200.0f)).damage.total_damage > 0.0f);
  });

  // 受击/闪避/格挡系：规则挂在事件源（受击方 player）上。
  probeAndExpect(CombatEventType::OnTakeDamage, 9109, [](EventProbe &w) {
    CHECK(DamagePipeline::Execute(
              w.registry, MakeDamageRequest(w.enemy, w.player, 0, 10.0f)).damage.total_damage > 0.0f);
  });
  probeAndExpect(CombatEventType::OnDodge, 9110, [](EventProbe &w) {
    w.registry.get<CombatStats>(w.player).dodge_chance = 1.0f;
    const auto result = DamagePipeline::Execute(
        w.registry, MakeDamageRequest(w.enemy, w.player, 0, 10.0f));
    CHECK(result.damage.was_dodged);
    CHECK(result.damage.total_damage == doctest::Approx(0.0f));
  });
  probeAndExpect(CombatEventType::OnBlock, 9111, [](EventProbe &w) {
    w.registry.get<CombatStats>(w.player).block_chance = 1.0f;
    CHECK(DamagePipeline::Execute(
              w.registry, MakeDamageRequest(w.enemy, w.player, 0, 10.0f)).damage.total_damage > 0.0f);
  });

  // 施法系：OnSkillCast 由真实 TryCast + UpdateStates 完成准备阶段后发射。
  probeAndExpect(CombatEventType::OnSkillCast, 9112, [](EventProbe &w) {
    SetSlot(w.registry, w.player, 0, 1001);
    REQUIRE(SkillSystem::TryCast(w.registry, w.player, 0,
                                 Vector2{200.0f, 0.0f}));
    SkillSystem::UpdateStates(w.registry, 2.0f);
  });

  // OnHeal：真实流血 tick + 剑修 1 技能节点 153 吸血路径。
  probeAndExpect(CombatEventType::OnHeal, 9113, [](EventProbe &w) {
    REQUIRE(data::SkillMechanicsRegistry::Get().LoadFromFile(
        "assets/data/skill_mechanics.json"));
    REQUIRE(systems::AilmentRegistry::Get().EnsureLoaded());
    auto &active = w.registry.get<ActiveSkillsComponent>(w.player);
    active.specialized_slots[0].skill_id = 1;
    active.specialized_slots[0].allocated_points[153] = 1;
    auto &stats = w.registry.get<CombatStats>(w.player);
    stats.health = 100.0f;
    w.registry.get<HealthComponent>(w.player).current = 100.0f;
    systems::AilmentApplyRequest request{};
    request.ailment = AilmentType::Bleed;
    request.source = w.player;
    request.magnitude = 20.0f;
    request.duration = 4.0f;
    request.stacks = 1;
    request.source_skill_id = 1;
    REQUIRE(systems::AilmentApplier::Apply(w.registry, w.enemy, request));
    systems::AilmentTickDriver::Tick(w.registry, 1.0f);
    CHECK(w.registry.get<CombatStats>(w.player).health > 100.0f);
  }, 2);

  // OnUsePotion：真实 InventorySystem::useItem 消耗治疗药水。
  probeAndExpect(CombatEventType::OnUsePotion, 9114, [](EventProbe &w) {
    w.registry.emplace<InventoryComponent>(w.player);
    auto &stats = w.registry.get<CombatStats>(w.player);
    stats.health = 400.0f;
    w.registry.get<HealthComponent>(w.player).current = 400.0f;
    const entt::entity potion = w.registry.create();
    auto &item = w.registry.emplace<ItemComponent>(potion);
    item.id = 101;
    item.type = ItemType::Consumable;
    item.quantity = 1;
    REQUIRE(InventorySystem::useItem(w.registry, w.player, potion));
    CHECK(stats.health > 400.0f);
  });

  // OnResourceConsumed：真实剑意消耗接口。
  probeAndExpect(CombatEventType::OnResourceConsumed, 9115, [](EventProbe &w) {
    w.registry.emplace<SwordIntentComponent>(w.player).stacks = 5;
    CHECK(SkillSystem::ConsumeSwordIntent(w.registry, w.player, 2, 1001));
  });

  // OnChannelEnd：真实引导光束超时收尾。
  probeAndExpect(CombatEventType::OnChannelEnd, 9116, [](EventProbe &w) {
    auto &beam = w.registry.emplace<BeamChannelComponent>(w.player);
    beam.owner = w.player;
    beam.skill_id = 7;
    beam.current_channel_time = 0.05f;
    beam.max_channel_time = 0.1f;
    beam.channel_timer = 1.0f;
    w.grid.rebuild(w.registry.view<Position>(), w.registry);
    BeamChannelDeliverySystem::Update(w.registry, w.grid, 0.2f);
    CHECK_FALSE(w.registry.all_of<BeamChannelComponent>(w.player));
  });

  // OnMoveDistance：真实移动累积达到阈值后发射。
  probeAndExpect(CombatEventType::OnMoveDistance, 9117, [](EventProbe &w) {
    w.registry.emplace<Velocity>(w.player, 400.0f, 0.0f);
    w.registry.emplace<MovementAccumulator>(w.player);
    for (int i = 0; i < 20; ++i) {
      MovementStanceSystem::Update(w.registry, 0.05f);
    }
  }, 4);

  // OnMinionDeath：真实召唤物生命周期超时销毁。
  probeAndExpect(CombatEventType::OnMinionDeath, 9118, [](EventProbe &w) {
    const entt::entity minion = w.registry.create();
    w.registry.emplace<Position>(minion, 10.0f, 0.0f);
    auto &summon = w.registry.emplace<SummonComponent>(minion);
    summon.owner = w.player;
    summon.skill_id = 1008;
    summon.max_lifetime = 1.0f;
    summon.lifetime = 0.01f;
    systems::SummonLifecycleSystem::Update(w.registry, 0.1f);
    CHECK_FALSE(w.registry.valid(minion));
  });

  // OnMinionHit：真实召唤物近战环绕命中桥接。
  probeAndExpect(CombatEventType::OnMinionHit, 9119, [](EventProbe &w) {
    const entt::entity minion = w.registry.create();
    w.registry.emplace<Position>(minion, 0.0f, 0.0f);
    auto &summon = w.registry.emplace<SummonComponent>(minion);
    summon.owner = w.player;
    summon.skill_id = 1008;
    w.registry.get<Position>(w.enemy) = {10.0f, 0.0f};
    w.registry.get<Position>(minion) = {10.0f, 0.0f};
    w.grid.rebuild(w.registry.view<Position>(), w.registry);
    systems::SummonCombatBridge::ApplyMeleeOrbitContact(
        w.registry, minion, w.grid, Position{0.0f, 0.0f});
    CHECK(w.registry.get<HealthComponent>(w.enemy).current < 5000.0f);
  });

  // --- Stage 3：11 种新增/接线事件从真实发射点验证（含关键负向断言） ---
  // 规则挂在 pick_listener 指定的实体上；分派语义见 ProcEngine 的 evt.source 约定。
  auto probeOn = [](CombatEventType event, uint32_t rule_id, auto &&pick_listener,
                    auto &&emit_and_verify, int expected_count = 1) {
    EventProbe w;
    InitProbe(w);
    auto probe_rule =
        MakeTempRule(rule_id, event, TriggerActionKind::CastSkill);
    probe_rule.cast_skill_id = 2002;
    AddTempRule(w.registry, pick_listener(w), probe_rule);
    emit_and_verify(w);
    CHECK(CountExecutions(w.registry, 2002) == expected_count);
  };
  const auto listener_player = [](EventProbe &w) { return w.player; };
  const auto listener_enemy = [](EventProbe &w) { return w.enemy; };

  const auto apply_ailment = [](EventProbe &w, AilmentType type) {
    REQUIRE(systems::AilmentRegistry::Get().EnsureLoaded());
    systems::AilmentApplyRequest request{};
    request.ailment = type;
    request.source = w.player;
    request.magnitude = 10.0f;
    request.duration = 3.0f;
    request.stacks = 1;
    request.source_skill_id = 1001;
    REQUIRE(systems::AilmentApplier::Apply(w.registry, w.enemy, request));
  };

  // OnResourceGained：真实剑意获取出口；满值增量 0 时不发射。
  probeAndExpect(CombatEventType::OnResourceGained, 9201, [](EventProbe &w) {
    auto &intent = w.registry.emplace<SwordIntentComponent>(w.player);
    intent.stacks = 0;
    intent.max_stacks = 5;
    REQUIRE(SkillSystem::GainSwordIntent(w.registry, w.player, 3, 1001));
  });
  probeAndExpect(CombatEventType::OnResourceGained, 9211, [](EventProbe &w) {
    auto &intent = w.registry.emplace<SwordIntentComponent>(w.player);
    intent.stacks = 5;
    intent.max_stacks = 5;
    CHECK_FALSE(SkillSystem::GainSwordIntent(w.registry, w.player, 3, 1001));
  }, 0);

  // OnApplyAilment：真实异常施加出口，source=施加者、规则挂在施加者上。
  probeAndExpect(CombatEventType::OnApplyAilment, 9202, [&](EventProbe &w) {
    apply_ailment(w, AilmentType::Ignite);
  });
  // OnReceiveAilment：source=受害者，规则挂在受害者上。
  probeOn(CombatEventType::OnReceiveAilment, 9203, listener_enemy,
          [&](EventProbe &w) { apply_ailment(w, AilmentType::Ignite); });
  // 负向：非眩晕异常不得产生 OnStun。
  probeOn(CombatEventType::OnStun, 9204, listener_enemy,
          [&](EventProbe &w) { apply_ailment(w, AilmentType::Ignite); }, 0);

  // OnManaSpent：真实 TryCast 扣蓝出口；蓝不足时不发射。
  probeAndExpect(CombatEventType::OnManaSpent, 9205, [](EventProbe &w) {
    SetSlot(w.registry, w.player, 0, 1001);
    REQUIRE(SkillSystem::TryCast(w.registry, w.player, 0, Vector2{200.0f, 0.0f}));
    CHECK(w.registry.get<CombatStats>(w.player).mana < 500.0f);
  });
  probeAndExpect(CombatEventType::OnManaSpent, 9206, [](EventProbe &w) {
    w.registry.get<CombatStats>(w.player).mana = 0.0f;
    SetSlot(w.registry, w.player, 0, 1001);
    CHECK_FALSE(
        SkillSystem::TryCast(w.registry, w.player, 0, Vector2{200.0f, 0.0f}));
  }, 0);

  // OnChannelTick：引导固定周期结算点；同一周期重复 Update 不得重复发射。
  probeAndExpect(CombatEventType::OnChannelTick, 9207, [](EventProbe &w) {
    auto &beam = w.registry.emplace<BeamChannelComponent>(w.player);
    beam.skill_id = 5;
    beam.target_pos = Vector2{300.0f, 0.0f};
    beam.current_channel_time = 0.0f;
    beam.max_channel_time = 1.0f;
    beam.tick_interval = 0.5f;
    beam.tick_timer = 0.0f;
    beam.trigger_depth = 0;
    BeamChannelDeliverySystem::Update(w.registry, w.grid, kDt);
    // 第二帧 tick_timer 已复位，不应再发。
    BeamChannelDeliverySystem::Update(w.registry, w.grid, kDt);
  });

  // OnDash：位移起手发一次；逐帧步进不重复。
  probeAndExpect(CombatEventType::OnDash, 9208, [](EventProbe &w) {
    auto &mob = w.registry.emplace<MobilityComponent>(w.player);
    mob.target_entity = w.enemy;
    mob.speed = 600.0f;
    mob.duration = 0.2f;
    mob.timer = 0.0f;
    mob.owner = w.player;
    mob.skill_id = 1001;
    MobilityDeliverySystem::Update(w.registry, kDt);
    MobilityDeliverySystem::Update(w.registry, kDt);
  });

  // OnGoldPickup：金币入账后、销毁实体前；amount=0 与超出拾取范围不发射。
  probeAndExpect(CombatEventType::OnGoldPickup, 9209, [](EventProbe &w) {
    w.registry.emplace<InventoryComponent>(w.player);
    auto gold = w.registry.create();
    w.registry.emplace<GoldComponent>(gold).amount = 7;
    w.registry.emplace<Position>(gold, 0.0f, 0.0f);
    InventorySystem::update(w.registry, kDt);
    CHECK_FALSE(w.registry.valid(gold));
  });
  probeAndExpect(CombatEventType::OnGoldPickup, 9210, [](EventProbe &w) {
    w.registry.emplace<InventoryComponent>(w.player);
    auto gold = w.registry.create();
    w.registry.emplace<GoldComponent>(gold).amount = 0;
    w.registry.emplace<Position>(gold, 0.0f, 0.0f);
    InventorySystem::update(w.registry, kDt);
  }, 0);
  probeAndExpect(CombatEventType::OnGoldPickup, 9212, [](EventProbe &w) {
    w.registry.emplace<InventoryComponent>(w.player);
    auto gold = w.registry.create();
    w.registry.emplace<GoldComponent>(gold).amount = 7;
    w.registry.emplace<Position>(gold, 5000.0f, 5000.0f);
    InventorySystem::update(w.registry, kDt);
    CHECK(w.registry.valid(gold));
  }, 0);

  // OnSummon：真实召唤物创建出口；普通实体创建不发射。
  probeAndExpect(CombatEventType::OnSummon, 9213, [](EventProbe &w) {
    const auto *stats = w.registry.try_get<CombatStats>(w.player);
    const entt::entity echo =
        SkillSystem::SpawnShadowEcho(w.registry, w.player, 1008,
                                     Vector2{0.0f, 0.0f}, Vector2{100.0f, 0.0f},
                                     stats, 1.0f, 0.1f, 3.0f,
                                     Color{255, 255, 255, 255});
    REQUIRE(echo != entt::null);
  });
  probeAndExpect(CombatEventType::OnSummon, 9214, [](EventProbe &w) {
    auto plain = w.registry.create();
    w.registry.emplace<Position>(plain, 0.0f, 0.0f);
  }, 0);

  // OnLowHealth：真实伤害结算出口，跌破 35% 即触发；满血附近不误触发。
  probeAndExpect(CombatEventType::OnLowHealth, 9215, [](EventProbe &w) {
    w.registry.get<HealthComponent>(w.player).current = 360.0f;
    (void)DamagePipeline::Execute(w.registry,
                                  MakeDamageRequest(w.enemy, w.player, 0, 40.0f));
    CHECK(w.registry.get<HealthComponent>(w.player).current <=
          w.registry.get<HealthComponent>(w.player).max * 0.35f);
  });
  probeAndExpect(CombatEventType::OnLowHealth, 9216, [](EventProbe &w) {
    w.registry.get<HealthComponent>(w.player).current = 900.0f;
    (void)DamagePipeline::Execute(w.registry,
                                  MakeDamageRequest(w.enemy, w.player, 0, 40.0f));
  }, 0);

  // OnFullHealth：StatsSystem 动态监视兜底出口（真实 HP 已达满值）。
  probeAndExpect(CombatEventType::OnFullHealth, 9217, [](EventProbe &w) {
    auto &hp = w.registry.get<HealthComponent>(w.player);
    hp.current = hp.max;
    w.registry.emplace<DynamicStatWatchComponent>(w.player).watch_mask =
        DynamicStatWatch::kWatchFullHealth;
    StatsSystem::UpdateDynamicWatches(w.registry, 0.2f);
  });
  probeAndExpect(CombatEventType::OnFullHealth, 9218, [](EventProbe &w) {
    auto &hp = w.registry.get<HealthComponent>(w.player);
    hp.current = hp.max * 0.5f;
    w.registry.emplace<DynamicStatWatchComponent>(w.player).watch_mask =
        DynamicStatWatch::kWatchFullHealth;
    StatsSystem::UpdateDynamicWatches(w.registry, 0.2f);
  }, 0);
}

TEST_CASE("[Integration] SkillFrameworkV2 - Active slots cast all 1001..1010") {
  TestSetupScope scope;
  LoadFormalData();

  const std::vector<uint32_t> aux_ids = {1001, 1002, 1003, 1004, 1005,
                                         1006, 1007, 1008, 1009, 1010};
  for (const uint32_t skill_id : aux_ids) {
    {
      entt::registry registry;
      systems::SpatialHashGrid grid(128, 128, 32.0f);
      const entt::entity player = MakePlayer(registry);
      SetSlot(registry, player, 0, skill_id);
      const entt::entity enemy = MakeEnemy(registry, 100.0f, 0.0f, 5000.0f);
      const float mana_before = registry.get<CombatStats>(player).mana;
      const auto *data = SkillRegistry::Get().GetSkill(skill_id);
      REQUIRE(data != nullptr);
      CHECK(data->execution_mode == SkillExecutionMode::DataDriven);

      const Vector2 cast_target =
          (skill_id == 1009) ? Vector2{100.0f, 0.0f} : Vector2{200.0f, 0.0f};
      const bool cast =
          SkillSystem::TryCast(registry, player, 0, cast_target);
      REQUIRE(cast);
      const auto &slot = registry.get<ActiveSkillsComponent>(player).slots[0];
      CHECK(slot.cooldown > 0.0f);
      CHECK(registry.get<CombatStats>(player).mana ==
            doctest::Approx(mana_before - data->mana_cost));

      SkillSystem::UpdateStates(registry, 0.11f);

      auto run_projectile_frames = [&](int frames, float dt) {
        grid.rebuild(registry.view<Position>(), registry);
        for (int i = 0; i < frames; ++i) {
          PhysicsSystem::updateAll(registry, dt, 1280, 720, grid);
          grid.rebuild(registry.view<Position>(), registry);
          ProjectileSystem::Update(registry, grid, dt);
        }
      };

      switch (skill_id) {
      case 1001: {
        int projectiles = 0;
        for (auto e : registry.view<Projectile>()) {
          if (registry.get<Projectile>(e).owner == player) {
            ++projectiles;
          }
        }
        CHECK(projectiles == 5);
        run_projectile_frames(12, 0.02f);
        CHECK(registry.get<HealthComponent>(enemy).current < 5000.0f);
        break;
      }
      case 1002: {
        int projectiles = 0;
        for (auto e : registry.view<Projectile>()) {
          if (registry.get<Projectile>(e).owner == player) {
            const auto &p = registry.get<Projectile>(e);
            ++projectiles;
            CHECK(p.wall_bounce_remaining == 2);
            CHECK(p.enemy_bounce_remaining == 2);
          }
        }
        REQUIRE(projectiles == 1);
        run_projectile_frames(12, 0.02f);
        CHECK(registry.get<HealthComponent>(enemy).current < 5000.0f);
        break;
      }
      case 1003: {
        int boomerangs = 0;
        for (auto e : registry.view<BoomerangComponent>()) {
          if (registry.get<BoomerangComponent>(e).owner == player) {
            ++boomerangs;
          }
        }
        REQUIRE(boomerangs == 3);
        run_projectile_frames(25, 0.02f);
        CHECK(registry.get<HealthComponent>(enemy).current < 5000.0f);
        break;
      }
      case 1004: {
        const entt::entity second = MakeEnemy(registry, 190.0f, 0.0f, 5000.0f);
        const entt::entity third = MakeEnemy(registry, 280.0f, 0.0f, 5000.0f);
        int chains = 0;
        std::vector<entt::entity> carriers;
        for (auto e : registry.view<ChainBranchComponent>()) {
          if (registry.get<ChainBranchComponent>(e).owner == player) {
            ++chains;
            CHECK(registry.get<ChainBranchComponent>(e).remaining_chains == 5);
            carriers.push_back(e);
          }
        }
        REQUIRE(chains == 1);
        grid.rebuild(registry.view<Position>(), registry);
        ChainBranchDeliverySystem::Update(registry, grid, 0.02f);
        CHECK(registry.get<HealthComponent>(enemy).current < 5000.0f);
        CHECK(registry.get<HealthComponent>(second).current < 5000.0f);
        CHECK(registry.get<HealthComponent>(third).current < 5000.0f);
        CHECK(CountAilmentStacks(registry, enemy, AilmentType::Shock) > 0);
        CHECK(CountAilmentStacks(registry, second, AilmentType::Shock) > 0);
        CHECK(CountAilmentStacks(registry, third, AilmentType::Shock) > 0);
        for (const entt::entity carrier : carriers) {
          CHECK_FALSE(registry.valid(carrier));
        }
        break;
      }
      case 1005: {
        int skyfalls = 0;
        for (auto e : registry.view<SkyfallImpactComponent>()) {
          if (registry.get<SkyfallImpactComponent>(e).owner == player) {
            ++skyfalls;
            CHECK(registry.get<SkyfallImpactComponent>(e).on_arrive_skill_id ==
                  2001);
          }
        }
        REQUIRE(skyfalls == 1);
        const float hp_before = registry.get<HealthComponent>(enemy).current;
        grid.rebuild(registry.view<Position>(), registry);
        AreaFieldDeliverySystem::Update(registry, grid, 0.51f);
        const float hp_after_skyfall =
            registry.get<HealthComponent>(enemy).current;
        CHECK(hp_after_skyfall < hp_before);
        // 1005 首击不附带异常，点燃由随后派生的 2001 施加。
        CHECK(CountAilmentStacks(registry, enemy, AilmentType::Ignite) == 0);
        CHECK(registry.view<SkyfallImpactComponent>().size() == 0u);
        CHECK(CountExecutionsAtDepth(registry, 2001, 1) == 1);

        SkillSystem::UpdateStates(registry, 0.11f);
        grid.rebuild(registry.view<Position>(), registry);
        ProjectileSystem::Update(registry, grid, 0.01f);
        CHECK(registry.get<HealthComponent>(enemy).current < hp_after_skyfall);
        CHECK(CountAilmentStacks(registry, enemy, AilmentType::Ignite) > 0);
        // 2001 的 on_expire 派生 2002 属于第 3 层（depth=2），必须被拒绝。
        ProjectileSystem::Update(registry, grid, 1.0f);
        SkillSystem::UpdateStates(registry, 0.11f);
        CHECK(CountExecutions(registry, 2002) == 0);
        break;
      }
      case 1006: {
        int skyfalls = 0;
        for (auto e : registry.view<SkyfallImpactComponent>()) {
          if (registry.get<SkyfallImpactComponent>(e).owner == player) {
            const auto &s = registry.get<SkyfallImpactComponent>(e);
            ++skyfalls;
            CHECK(s.wave_count == 4);
            CHECK(s.impact_radius == doctest::Approx(130.0f));
          }
        }
        REQUIRE(skyfalls == 1);
        const float hp_before = registry.get<HealthComponent>(enemy).current;
        grid.rebuild(registry.view<Position>(), registry);
        AreaFieldDeliverySystem::Update(registry, grid, 0.51f);
        const float hp_after_first = registry.get<HealthComponent>(enemy).current;
        CHECK(hp_after_first < hp_before);
        CHECK(CountAilmentStacks(registry, enemy, AilmentType::Shock) > 0);
        AreaFieldDeliverySystem::Update(registry, grid, 0.2f);
        AreaFieldDeliverySystem::Update(registry, grid, 0.2f);
        AreaFieldDeliverySystem::Update(registry, grid, 0.2f);
        CHECK(registry.get<HealthComponent>(enemy).current < hp_after_first);
        CHECK(registry.view<SkyfallImpactComponent>().size() == 0u);
        break;
      }
      case 1007: {
        int fields = 0;
        for (auto e : registry.view<AreaFieldComponent>()) {
          const auto &f = registry.get<AreaFieldComponent>(e);
          if (f.owner == player) {
            ++fields;
            CHECK(f.source_skill_id == 1007);
            CHECK(f.radius == doctest::Approx(150.0f));
          }
        }
        REQUIRE(fields == 1);
        grid.rebuild(registry.view<Position>(), registry);
        AreaFieldDeliverySystem::Update(registry, grid, 0.41f);
        CHECK(registry.get<HealthComponent>(enemy).current < 5000.0f);
        CHECK(CountAilmentStacks(registry, enemy, AilmentType::Chill) > 0);
        AreaFieldDeliverySystem::Update(registry, grid, 4.1f);
        CHECK(registry.view<AreaFieldComponent>().size() == 0u);
        break;
      }
      case 1008: {
        int sentinels = 0;
        for (auto e : registry.view<OrbitingSentinelComponent>()) {
          if (registry.get<OrbitingSentinelComponent>(e).anchor_entity == player) {
            ++sentinels;
          }
        }
        REQUIRE(sentinels == 3);
        grid.rebuild(registry.view<Position>(), registry);
        OrbitingSentinelDeliverySystem::Update(registry, grid, 0.01f);
        CHECK(registry.get<HealthComponent>(enemy).current < 5000.0f);
        CHECK(CountAilmentStacks(registry, enemy, AilmentType::Shock) > 0);
        OrbitingSentinelDeliverySystem::Update(registry, grid, 5.1f);
        CHECK(registry.view<OrbitingSentinelComponent>().size() == 0u);
        break;
      }
      case 1009: {
        REQUIRE(registry.all_of<BeamChannelComponent>(player));
        auto &beam = registry.get<BeamChannelComponent>(player);
        CHECK(beam.skill_id == 1009);
        CHECK(beam.max_channel_time == doctest::Approx(3.0f));
        grid.rebuild(registry.view<Position>(), registry);
        BeamChannelDeliverySystem::Update(registry, grid, 0.21f);
        CHECK(registry.get<HealthComponent>(enemy).current < 5000.0f);
        CHECK(CountAilmentStacks(registry, enemy, AilmentType::Ignite) > 0);
        BeamChannelDeliverySystem::Update(registry, grid, 3.1f);
        CHECK_FALSE(registry.all_of<BeamChannelComponent>(player));
        break;
      }
      case 1010: {
        int strikes = 0;
        for (auto e : registry.view<DirectStrikeComponent>()) {
          if (registry.get<DirectStrikeComponent>(e).owner == player) {
            ++strikes;
            CHECK(registry.get<DirectStrikeComponent>(e).on_arrive_skill_id ==
                  2002);
          }
        }
        REQUIRE(strikes == 1);
        grid.rebuild(registry.view<Position>(), registry);
        ProjectileSystem::Update(registry, grid, 0.01f);
        const float hp_after_nova =
            registry.get<HealthComponent>(enemy).current;
        CHECK(hp_after_nova < 5000.0f);
        CHECK(CountAilmentStacks(registry, enemy, AilmentType::Ignite) > 0);
        // 1010 Nova 到期派生 2002 GroundField（depth=1）。
        ProjectileSystem::Update(registry, grid, 1.0f);
        CHECK(CountExecutionsAtDepth(registry, 2002, 1) == 1);
        SkillSystem::UpdateStates(registry, 0.11f);
        int fields = 0;
        for (auto e : registry.view<AreaFieldComponent>()) {
          const auto &f = registry.get<AreaFieldComponent>(e);
          if (f.owner == player) {
            ++fields;
            CHECK(f.source_skill_id == 2002);
            CHECK(f.radius == doctest::Approx(120.0f));
          }
        }
        REQUIRE(fields == 1);
        grid.rebuild(registry.view<Position>(), registry);
        AreaFieldDeliverySystem::Update(registry, grid, 0.51f);
        CHECK(registry.get<HealthComponent>(enemy).current < hp_after_nova);
        CHECK(CountAilmentStacks(registry, enemy, AilmentType::Ignite) > 0);
        break;
      }
      default:
        FAIL("unexpected skill id");
      }

      // 通过真实 VFX 事件队列观察烘焙后的 VFX 标识，避免依赖 GPU。
      bool saw_vfx_event = false;
      for (const auto &event :
           systems::GPUSkillEffectSystem::Get()
               .GetStagedSkillEventsForTesting()) {
        if (event.skillId == skill_id && event.vfxIdHash != 0) {
          saw_vfx_event = true;
          break;
        }
      }
      CHECK(saw_vfx_event);
      CHECK(slot.cooldown > 0.0f);
    }
  }

  // 子技能 2001..2003 为触发投递子技能，不占用主动技能槽位。
  {
    entt::registry registry;
    systems::SpatialHashGrid grid(128, 128, 32.0f);
    const entt::entity player = MakePlayer(registry);
    SetSlot(registry, player, 0, 1005);
    REQUIRE(SkillSystem::TryCast(registry, player, 0, Vector2{200.0f, 0.0f}));
    SkillSystem::UpdateStates(registry, 0.11f);
    const auto &skills = registry.get<ActiveSkillsComponent>(player);
    for (const uint32_t sub_id : {2001u, 2002u, 2003u}) {
      REQUIRE(SkillRegistry::Get().GetSkill(sub_id) != nullptr);
      CHECK(FindSkillSlotInActive(skills, sub_id) == -1);
    }
    for (size_t i = 1; i < skills.slots.size(); ++i) {
      CHECK(skills.slots[i].id == 0);
    }
    for (size_t i = 0; i < skills.slots.size(); ++i) {
      const uint32_t id = skills.slots[i].id;
      CHECK(id != 2001u);
      CHECK(id != 2002u);
      CHECK(id != 2003u);
    }
  }
}

TEST_CASE("[Integration] SkillFrameworkV2 - Status 3001 crit triggers nova") {
  TestSetupScope scope;
  LoadFormalData();

  entt::registry registry;
  const entt::entity player = MakePlayer(registry);
  const entt::entity enemy = MakeEnemy(registry, 100.0f, 0.0f, 5000.0f);
  ApplyStatus(registry, player, 3001);
  CapabilityAssembler::Rebuild(registry, player);
  REQUIRE(CountRules(registry, player, TriggerSourceKind::StatusSkill, 3001) ==
          1);

  // 真实暴击伤害路径：OnCrit 经 CombatEventDispatcher -> ProcEngine ->
  // CastSkill 2001 -> 子技能准备 -> Nova 命中并施加点燃。
  auto &combat = registry.get<CombatStats>(player);
  combat.crit_chance = 1.0f;
  DamageRequest request = MakeDamageRequest(player, enemy, 1001, 60.0f);
  DamagePipeline::Execute(registry, request);
  const auto *rule = [&]() -> const TriggerRule * {
    const auto &comp = registry.get<TriggerRuleComponent>(player);
    for (uint8_t i = 0; i < comp.rule_count; ++i) {
      if (comp.rules[i].rule_id == 9001) {
        return &comp.rules[i];
      }
    }
    return nullptr;
  }();
  REQUIRE(rule != nullptr);
  CHECK(rule->current_cooldown == doctest::Approx(4.0f));

  int casts = 0;
  for (auto e : registry.view<SkillExecution>()) {
    if (registry.get<SkillExecution>(e).skill_id == 2001) {
      ++casts;
    }
  }
  CHECK(casts == 1);
  SkillSystem::UpdateStates(registry, 0.11f);
  // 2001 的 Nova 已经结算；2002 地面场生成并施加点燃。
  CHECK(registry.get<HealthComponent>(enemy).current < 5000.0f);
  CHECK_FALSE(registry.all_of<SkillExecution>(enemy));

  // 预算拒绝时不得写入 ICD，也不得派发子技能。
  ProcBudgetConfig config = ProcBudgetManager::Get().GetConfig();
  config.trigger_proc_per_sec = 0.0f;
  ProcBudgetManager::Get().ResetForTests();
  ProcBudgetManager::Get().SetConfigForTests(config);
  ProcBudgetManager::Get().BeginFrame(kDt);
  entt::registry registry2;
  const entt::entity player2 = MakePlayer(registry2);
  const entt::entity enemy2 = MakeEnemy(registry2, 100.0f, 0.0f, 5000.0f);
  ApplyStatus(registry2, player2, 3001);
  CapabilityAssembler::Rebuild(registry2, player2);
  registry2.get<CombatStats>(player2).crit_chance = 1.0f;
  DamagePipeline::Execute(registry2, MakeDamageRequest(player2, enemy2, 1001, 60.0f));
  const auto &comp2 = registry2.get<TriggerRuleComponent>(player2);
  bool found2 = false;
  for (uint8_t i = 0; i < comp2.rule_count; ++i) {
    if (comp2.rules[i].rule_id == 9001) {
      found2 = true;
      CHECK(comp2.rules[i].current_cooldown == doctest::Approx(0.0f));
    }
  }
  CHECK(found2);
  int casts2 = 0;
  for (auto e : registry2.view<SkillExecution>()) {
    if (registry2.get<SkillExecution>(e).skill_id == 2001) {
      ++casts2;
    }
  }
  CHECK(casts2 == 0);
  (void)ProcBudgetManager::Get().LoadConfigFromFile();
  ProcBudgetManager::Get().ResetForTests();
  ProcBudgetManager::Get().BeginFrame(kDt);
}

TEST_CASE("[Integration] SkillFrameworkV2 - Status 3002 static charge chain") {
  TestSetupScope scope;
  LoadFormalData();

  entt::registry registry;
  systems::SpatialHashGrid grid(128, 128, 32.0f);
  const entt::entity player = MakePlayer(registry);
  const entt::entity enemy = MakeEnemy(registry, 100.0f, 0.0f, 5000.0f);
  const entt::entity second = MakeEnemy(registry, 190.0f, 0.0f, 5000.0f);
  const entt::entity third = MakeEnemy(registry, 280.0f, 0.0f, 5000.0f);
  ApplyStatus(registry, player, 3002);
  CapabilityAssembler::Rebuild(registry, player);
  REQUIRE(FindStatus(registry, player, 3002) != nullptr);
  CHECK(FindStatus(registry, player, 3002)->stacks == 1);

  // 真实移动累加器以 100 距离/步触发 OnMoveDistance（共 10 次）。
  registry.emplace<Velocity>(player, 100.0f, 0.0f);
  registry.emplace<MovementAccumulator>(player);
  for (int i = 0; i < 10; ++i) {
    ProcBudgetManager::Get().ResetForTests();
    ProcBudgetManager::Get().BeginFrame(kDt);
    MovementStanceSystem::Update(registry, 1.0f);
  }
  const auto *charged = FindStatus(registry, player, 3002);
  REQUIRE(charged != nullptr);
  CHECK(charged->stacks == 100);

  // 真实技能命中触发 OnSkillHit：消耗 100 层并释放 1004 连锁。
  CombatSystem::ApplyDamage(registry, enemy, 10.0f, player, false, false);
  DamagePipeline::Execute(registry, MakeDamageRequest(player, enemy, 1001, 10.0f));
  const SkillStatusInstance *after = FindStatus(registry, player, 3002);
  CHECK(after == nullptr);
  // 1004 由 CastSkill 进入准备队列，需要技能状态机推进后才生成连锁载体。
  SkillSystem::UpdateStates(registry, 0.11f);
  int chains = 0;
  std::vector<entt::entity> carriers;
  for (auto e : registry.view<ChainBranchComponent>()) {
    if (registry.get<ChainBranchComponent>(e).owner == player) {
      ++chains;
      carriers.push_back(e);
    }
  }
  CHECK(chains == 1);
  grid.rebuild(registry.view<Position>(), registry);
  for (const entt::entity carrier : carriers) {
    if (registry.valid(carrier)) {
      ChainBranchDeliverySystem::Update(registry, grid, kDt);
    }
  }
  // 连锁后续跳转在若干帧内完成，不要求一次更新全部结束。
  for (int i = 0; i < 8; ++i) {
    SkillSystem::UpdateStates(registry, kDt);
    grid.rebuild(registry.view<Position>(), registry);
    ChainBranchDeliverySystem::Update(registry, grid, kDt);
  }
  CHECK(registry.get<HealthComponent>(enemy).current < 5000.0f);
  CHECK(registry.get<HealthComponent>(second).current < 5000.0f);
  CHECK(registry.get<HealthComponent>(third).current < 5000.0f);
  CHECK(CountAilmentStacks(registry, enemy, AilmentType::Shock) > 0);
  CHECK(CountAilmentStacks(registry, second, AilmentType::Shock) > 0);
  CHECK(CountAilmentStacks(registry, third, AilmentType::Shock) > 0);
  for (const entt::entity carrier : carriers) {
    CHECK_FALSE(registry.valid(carrier));
  }
}

TEST_CASE("[Integration] SkillFrameworkV2 - Status 3003 fortress stance") {
  TestSetupScope scope;
  LoadFormalData();

  entt::registry registry;
  const entt::entity player = MakePlayer(registry);
  MakeEnemy(registry, 100.0f, 0.0f, 5000.0f);
  registry.emplace<Velocity>(player, 0.0f, 0.0f);
  registry.emplace<MovementStanceComponent>(player);
  // 先记录无 3003 时的基础属性，避免初始 1 层状态污染基线。
  StatsSystem::Recalculate(registry, player);
  const float base_armor =
      StatsSystem::GetStatWithTags(registry, player, StatType::Armor, Tag::None);
  const float base_resist = registry.get<CombatStats>(player).raw_resistances[0];
  ApplyStatus(registry, player, 3003);
  CapabilityAssembler::Rebuild(registry, player);
  StatsSystem::Recalculate(registry, player);
  const auto *s0 = FindStatus(registry, player, 3003);
  REQUIRE(s0 != nullptr);
  CHECK(s0->stacks == 1);
  // 静止 1 秒叠 1 层，上限 5 层。
  for (int i = 0; i < 5; ++i) {
    MovementStanceSystem::Update(registry, 1.0f);
    systems::PassiveMechanismSystem::Update(registry, 1.0f);
  }
  const auto *s5 = FindStatus(registry, player, 3003);
  REQUIRE(s5 != nullptr);
  CHECK(s5->stacks == 5);
  // 继续静止不应超过上限。
  MovementStanceSystem::Update(registry, 1.0f);
  systems::PassiveMechanismSystem::Update(registry, 1.0f);
  CHECK(FindStatus(registry, player, 3003)->stacks == 5);

  // UMR 记录 5003003：每层 Armor +10%，ResistAll +10。
  CapabilityAssembler::Rebuild(registry, player);
  StatsSystem::Recalculate(registry, player);
  const float stacked_armor =
      StatsSystem::GetStatWithTags(registry, player, StatType::Armor, Tag::None);
  // ResistAll 为 Flat +10/层，属性管线将其换算为 0.01/点并入 raw_resistances。
  const float stacked_resist =
      registry.get<CombatStats>(player).raw_resistances[0];
  CHECK(stacked_armor == doctest::Approx(base_armor * 1.5f).epsilon(0.02));
  CHECK(stacked_resist == doctest::Approx(base_resist + 0.5f));

  // 移动超过 decay_delay（2 秒）后层数衰减并回退属性。
  registry.get<Velocity>(player).vx = 500.0f;
  for (int i = 0; i < 5; ++i) {
    MovementStanceSystem::Update(registry, 0.5f);
    systems::PassiveMechanismSystem::Update(registry, 0.5f);
  }
  const auto *decayed = FindStatus(registry, player, 3003);
  const int stacks = decayed != nullptr ? decayed->stacks : 0;
  CHECK(stacks < 5);
  CapabilityAssembler::Rebuild(registry, player);
  StatsSystem::Recalculate(registry, player);
  const float decayed_resist =
      registry.get<CombatStats>(player).raw_resistances[0];
  CHECK(decayed_resist < stacked_resist);
  CHECK(decayed_resist >= base_resist);
}

TEST_CASE("[Integration] SkillFrameworkV2 - Status 3004 phoenix rebirth") {
  TestSetupScope scope;
  LoadFormalData();

  entt::registry registry;
  systems::SpatialHashGrid grid(128, 128, 32.0f);
  const entt::entity player = MakePlayer(registry, 0.0f, 0.0f, 1000.0f);
  const entt::entity enemy = MakeEnemy(registry, 100.0f, 0.0f, 5000.0f);
  ApplyStatus(registry, player, 3004);
  CapabilityAssembler::Rebuild(registry, player);
  REQUIRE(CountRules(registry, player, TriggerSourceKind::StatusSkill, 3004) ==
          1);

  // 普通非致死伤害不触发重生。
  CHECK_FALSE(CombatSystem::ApplyDamage(registry, player, 100.0f, enemy,
                                        false, false));
  CHECK(registry.get<HealthComponent>(player).current ==
        doctest::Approx(900.0f));
  CHECK(FindPersistentCooldown(registry, player, 9004) == nullptr);

  // 走真实致死伤害入口：ApplyDamage 将 HP 打至 0 后进入致死保护并派生 2003。
  CHECK_FALSE(CombatSystem::ApplyDamage(registry, player, 2000.0f, enemy,
                                        false, false));
  CHECK(registry.get<HealthComponent>(player).current == doctest::Approx(500.0f));
  CHECK(registry.get<CombatStats>(player).health == doctest::Approx(500.0f));
  const auto *cd = FindPersistentCooldown(registry, player, 9004);
  REQUIRE(cd != nullptr);
  CHECK(cd->remaining == doctest::Approx(120.0f));
  float remaining = 0.0f;
  CHECK(PersistentCooldownService::GetRemaining(
      registry, player, TriggerSourceKind::StatusSkill, 3004, 9004, remaining));
  CHECK(remaining == doctest::Approx(120.0f));
  CHECK(CountExecutions(registry, 2003) == 1);

  // 2003 实际交付并命中敌人，造成伤害与点燃。
  SkillSystem::UpdateStates(registry, 0.11f);
  grid.rebuild(registry.view<Position>(), registry);
  ProjectileSystem::Update(registry, grid, 0.01f);
  CHECK(registry.get<HealthComponent>(enemy).current < 5000.0f);
  CHECK(CountAilmentStacks(registry, enemy, AilmentType::Ignite) > 0);
  // 完成首次执行体生命周期，避免残留执行干扰冷却期断言。
  SkillSystem::UpdateStates(registry, 0.11f);
  SkillSystem::UpdateStates(registry, 0.11f);
  CHECK(CountExecutions(registry, 2003) == 0);

  // 冷却期重建能力不会清除持久化冷却。
  for (int i = 0; i < 3; ++i) {
    CapabilityAssembler::Rebuild(registry, player);
  }
  CHECK(PersistentCooldownService::GetRemaining(
      registry, player, TriggerSourceKind::StatusSkill, 3004, 9004, remaining));
  CHECK(remaining == doctest::Approx(120.0f));
  CHECK(remaining > 100.0f);

  // 冷却期内再次承受致死伤害不会重生，也不会再次派生 2003；本次走真实死亡回城。
  CHECK(CombatSystem::ApplyDamage(registry, player, 2000.0f, enemy, false,
                                  false));
  CHECK(registry.get<HealthComponent>(player).current ==
        doctest::Approx(1000.0f));
  CHECK(CountExecutions(registry, 2003) == 0);
}
TEST_CASE("[Integration] SkillFrameworkV2 - Status 3005 berserker rage") {
  TestSetupScope scope;
  LoadFormalData();

  auto build = [](entt::registry &registry, bool with_status) {
    const entt::entity player = MakePlayer(registry, 0.0f, 0.0f, 1000.0f);
    registry.get<PrimaryStats>(player).dexterity = 20.0f;
    if (with_status) {
      ApplyStatus(registry, player, 3005);
      CapabilityAssembler::Rebuild(registry, player);
      REQUIRE(registry.all_of<DynamicStatWatchComponent>(player));
    }
    StatsSystem::Recalculate(registry, player);
    return player;
  };

  entt::registry r1;
  const entt::entity with = build(r1, true);
  const float full_with = r1.get<CombatStats>(with).damage_multipliers[0];
  entt::registry r0;
  const entt::entity without = build(r0, false);
  const float full_without = r0.get<CombatStats>(without).damage_multipliers[0];
  // Dexterity->PhysicalDamage 1:1 转换：基础物理 100 上追加 20 点 Flat，
  // 面板倍率增量为 20/100 * (1 + 力量百分比加成) = 0.2 * full_without。
  CHECK(full_with > full_without);
  CHECK(full_with - full_without ==
        doctest::Approx(0.2f * full_without).epsilon(0.01));

  // 50% 缺失生命：+50% 物理伤害（0.01 * MissingHpPercent）。
  // 物理基础 100 + 转换 20 = 120，百分比 +50% 对应倍率增量 0.6。
  auto &health = r1.get<HealthComponent>(with);
  auto &combat = r1.get<CombatStats>(with);
  const float max_hp = health.max;
  health.current = max_hp * 0.5f;
  combat.health = health.current;
  StatsSystem::UpdateDynamicWatches(r1, 0.2f);
  StatsSystem::update(r1);
  const float half_with = r1.get<CombatStats>(with).damage_multipliers[0];
  CHECK(half_with == doctest::Approx(full_with + 0.6f).epsilon(0.01));

  // 5Hz 内再次变化（75% 缺失生命）应同帧重算，倍率再增加 0.3。
  health.current = max_hp * 0.25f;
  combat.health = health.current;
  StatsSystem::UpdateDynamicWatches(r1, 0.2f);
  StatsSystem::update(r1);
  const float low_with = r1.get<CombatStats>(with).damage_multipliers[0];
  CHECK(low_with == doctest::Approx(full_with + 0.9f).epsilon(0.01));
}

TEST_CASE("[Integration] SkillFrameworkV2 - Status 3006 dodge aura child 3008") {
  TestSetupScope scope;
  LoadFormalData();
  const auto *aura_def = StatusSkillRegistry::Get().Get(3006);
  REQUIRE(aura_def != nullptr);
  REQUIRE(!aura_def->mechanisms.empty());
  const uint32_t child_id = aura_def->mechanisms[0].target_status_skill_id;
  REQUIRE(child_id == 3008);

  entt::registry registry;
  systems::SpatialHashGrid grid(128, 128, 32.0f);
  const entt::entity owner = MakePlayer(registry, 0.0f, 0.0f);
  const entt::entity ally = MakePlayer(registry, 100.0f, 0.0f);
  const entt::entity far_ally = MakePlayer(registry, 600.0f, 0.0f);
  const entt::entity enemy = MakeEnemy(registry, 50.0f, 0.0f, 5000.0f);
  ApplyStatus(registry, owner, 3006);
  CapabilityAssembler::Rebuild(registry, owner);
  StatsSystem::Recalculate(registry, owner);
  StatsSystem::Recalculate(registry, ally);
  const float ally_dodge_before = StatsSystem::GetStatWithTags(
      registry, ally, StatType::DodgeChance, Tag::None);

  // 0.25 秒间隔通过空间网格向范围内友方施加 3008。
  grid.rebuild(registry.view<Position>(), registry);
  systems::PassiveMechanismSystem::Update(registry, 0.25f, &grid);
  const auto *ally_child = FindStatus(registry, ally, child_id);
  REQUIRE(ally_child != nullptr);
  CHECK(ally_child->remaining == doctest::Approx(0.6f));
  CHECK(FindStatus(registry, owner, child_id) != nullptr);
  CHECK(FindStatus(registry, far_ally, child_id) == nullptr);
  CHECK(FindStatus(registry, enemy, child_id) == nullptr);
  // 3006 永久本体不被误删。
  CHECK(FindStatus(registry, owner, 3006) != nullptr);

  CapabilityAssembler::Rebuild(registry, ally);
  StatsSystem::Recalculate(registry, ally);
  const float ally_dodge_after = StatsSystem::GetStatWithTags(
      registry, ally, StatType::DodgeChance, Tag::None);
  CHECK(ally_dodge_after > ally_dodge_before);

  // 停止光环（移除 3006 并重建），0.6 秒后 3008 自然过期并回退属性。
  SkillStatusService::RemoveById(registry, owner, 3006);
  CapabilityAssembler::Rebuild(registry, owner);
  for (int i = 0; i < 10; ++i) {
    SkillStatusService::Tick(registry, 0.1f);
  }
  CHECK(FindStatus(registry, ally, child_id) == nullptr);
  CapabilityAssembler::Rebuild(registry, ally);
  StatsSystem::Recalculate(registry, ally);
  const float ally_dodge_expired = StatsSystem::GetStatWithTags(
      registry, ally, StatType::DodgeChance, Tag::None);
  CHECK(ally_dodge_expired == doctest::Approx(ally_dodge_before));
}

TEST_CASE("[Integration] SkillFrameworkV2 - Trigger depth 2 blocks third nested layer") {
  TestSetupScope scope;
  LoadFormalData();

  // on_expire：正式 1005 -> 2001 ->（1005 到期派生）2002，第三层被深度上限阻断。
  {
    ProcBudgetManager::Get().ResetForTests();
    ProcBudgetManager::Get().BeginFrame(kDt);
    entt::registry registry;
    systems::SpatialHashGrid grid(128, 128, 32.0f);
    const entt::entity player = MakePlayer(registry);
    const entt::entity enemy = MakeEnemy(registry, 100.0f, 0.0f, 5000.0f);
    SetSlot(registry, player, 0, 1005);
    REQUIRE(SkillSystem::TryCast(registry, player, 0, Vector2{100.0f, 0.0f}));
    SkillSystem::UpdateStates(registry, 0.11f);

    int skyfalls = 0;
    for (auto e : registry.view<SkyfallImpactComponent>()) {
      const auto &skyfall = registry.get<SkyfallImpactComponent>(e);
      if (skyfall.owner == player) {
        ++skyfalls;
        CHECK(skyfall.trigger_depth == 0);
      }
    }
    REQUIRE(skyfalls == 1);

    // 陨落命中后，落地派生 2001 以 depth=1 进入执行队列。
    grid.rebuild(registry.view<Position>(), registry);
    AreaFieldDeliverySystem::Update(registry, grid, 0.51f);
    CHECK(CountExecutionsAtDepth(registry, 2001, 1) == 1);
    SkillSystem::UpdateStates(registry, 0.11f);

    // 2001 的 DirectStrike 携带 depth=1，到期时派生 2002 depth=2 被统一门禁阻断。
    int strikes = 0;
    for (auto e : registry.view<DirectStrikeComponent>()) {
      const auto &strike = registry.get<DirectStrikeComponent>(e);
      if (strike.owner == player) {
        ++strikes;
        CHECK(strike.trigger_depth == 1);
      }
    }
    CHECK(strikes == 1);
    grid.rebuild(registry.view<Position>(), registry);
    ProjectileSystem::Update(registry, grid, 1.0f);
    CHECK(CountExecutionsAtDepth(registry, 2002, 2) == 0);
    CHECK(CountExecutionsAtDepth(registry, 2002, 3) == 0);

    // 2002 未进入执行队列，因此不产生地面场。
    SkillSystem::UpdateStates(registry, 0.11f);
    int fields_2002 = 0;
    for (auto e : registry.view<AreaFieldComponent>()) {
      if (registry.get<AreaFieldComponent>(e).source_skill_id == 2002) {
        ++fields_2002;
      }
    }
    CHECK(fields_2002 == 0);
    CHECK(registry.get<HealthComponent>(enemy).current <= 5000.0f);
  }

  // on_hit / on_arrive：OnSkillHit 规则派生 1005（depth=1），其落地再派生 2001
  // 时进入 depth=2 被统一门禁阻断，阻止第三层嵌套。
  {
    ProcBudgetManager::Get().ResetForTests();
    ProcBudgetManager::Get().BeginFrame(kDt);
    entt::registry registry;
    systems::SpatialHashGrid grid(128, 128, 32.0f);
    const entt::entity player = MakePlayer(registry);
    const entt::entity enemy = MakeEnemy(registry, 100.0f, 0.0f, 5000.0f);
    TriggerRule rule = MakeTempRule(9301, CombatEventType::OnSkillHit,
                                    TriggerActionKind::CastSkill);
    rule.cast_skill_id = 1005;
    AddTempRule(registry, player, rule);

    DamagePipeline::Execute(registry, MakeDamageRequest(player, enemy, 1001, 10.0f));
    CHECK(CountExecutionsAtDepth(registry, 1005, 1) == 1);
    SkillSystem::UpdateStates(registry, 0.11f);

    int skyfalls = 0;
    for (auto e : registry.view<SkyfallImpactComponent>()) {
      const auto &skyfall = registry.get<SkyfallImpactComponent>(e);
      if (skyfall.owner == player) {
        ++skyfalls;
        CHECK(skyfall.trigger_depth == 1);
      }
    }
    REQUIRE(skyfalls == 1);

    grid.rebuild(registry.view<Position>(), registry);
    AreaFieldDeliverySystem::Update(registry, grid, 0.51f);
    CHECK(CountExecutionsAtDepth(registry, 2001, 2) == 0);
    SkillSystem::UpdateStates(registry, 0.11f);
    int direct_strikes = 0;
    int fields_2002 = 0;
    for (auto e : registry.view<DirectStrikeComponent>()) {
      if (registry.get<DirectStrikeComponent>(e).owner == player) {
        ++direct_strikes;
      }
    }
    for (auto e : registry.view<AreaFieldComponent>()) {
      if (registry.get<AreaFieldComponent>(e).source_skill_id == 2002) {
        ++fields_2002;
      }
    }
    CHECK(direct_strikes == 0);
    CHECK(fields_2002 == 0);
  }

  // leave_field / on_arrive：depth=2 的陨落陨石在结束时派生的子技能 depth=3
  // 均被统一门禁拒绝，不产生执行或残留地面场。
  {
    ProcBudgetManager::Get().ResetForTests();
    ProcBudgetManager::Get().BeginFrame(kDt);
    entt::registry registry;
    systems::SpatialHashGrid grid(128, 128, 32.0f);
    const entt::entity player = MakePlayer(registry);
    const entt::entity enemy = MakeEnemy(registry, 100.0f, 0.0f, 5000.0f);
    const entt::entity sky = registry.create();
    registry.emplace<Position>(sky, 100.0f, 0.0f);
    auto &impact = registry.emplace<SkyfallImpactComponent>(sky);
    impact.owner = player;
    impact.skill_id = 1005;
    impact.target_center = {100.0f, 0.0f};
    impact.delay_before_impact = 0.0f;
    impact.impact_radius = 60.0f;
    impact.wave_count = 1;
    impact.wave_interval = 0.1f;
    impact.leave_field_skill_id = 2002;
    impact.on_arrive_skill_id = 2001;
    impact.trigger_depth = 2;

    grid.rebuild(registry.view<Position>(), registry);
    AreaFieldDeliverySystem::Update(registry, grid, 0.5f);
    CHECK_FALSE(registry.all_of<SkyfallImpactComponent>(sky));
    CHECK(CountExecutions(registry, 2001) == 0);
    CHECK(CountExecutions(registry, 2002) == 0);

    int field_2002 = 0;
    for (auto e : registry.view<AreaFieldComponent>()) {
      const auto &field = registry.get<AreaFieldComponent>(e);
      if (field.owner == player && field.source_skill_id == 2002) {
        ++field_2002;
      }
    }
    CHECK(field_2002 == 0);
    CHECK(registry.get<HealthComponent>(enemy).current <= 5000.0f);
  }
}

TEST_CASE("[Integration] SkillFrameworkV2 - Delivery chains bounce and boomerangs from formal skills") {
  TestSetupScope scope;
  LoadFormalData();

  // 1004：正式施放后只生成一个连锁实例并真实跳到首个目标。
  {
    ProcBudgetManager::Get().ResetForTests();
    ProcBudgetManager::Get().BeginFrame(kDt);
    entt::registry registry;
    systems::SpatialHashGrid grid(128, 128, 32.0f);
    const entt::entity player = MakePlayer(registry, 0.0f, 0.0f);
    const entt::entity e1 = MakeEnemy(registry, 100.0f, 0.0f, 5000.0f);
    MakeEnemy(registry, 220.0f, 0.0f, 5000.0f);
    MakeEnemy(registry, 340.0f, 0.0f, 5000.0f);
    SetSlot(registry, player, 0, 1004);
    REQUIRE(SkillSystem::TryCast(registry, player, 0, Vector2{100.0f, 0.0f}));
    SkillSystem::UpdateStates(registry, 0.11f);

    int chains = 0;
    for (auto e : registry.view<ChainBranchComponent>()) {
      if (registry.get<ChainBranchComponent>(e).owner == player) {
        ++chains;
        CHECK(registry.get<ChainBranchComponent>(e).remaining_chains == 5);
      }
    }
    REQUIRE(chains == 1);

    grid.rebuild(registry.view<Position>(), registry);
    for (int i = 0; i < 20; ++i) {
      ChainBranchDeliverySystem::Update(registry, grid, 0.02f);
    }
    CHECK(registry.get<HealthComponent>(e1).current < 5000.0f);
    bool chain_done = true;
    for (auto e : registry.view<ChainBranchComponent>()) {
      if (registry.get<ChainBranchComponent>(e).owner == player) {
        chain_done = chain_done && (registry.get<ChainBranchComponent>(e).remaining_chains < 5);
      }
    }
    CHECK(chain_done);
  }

  // 1002：穿透/撞墙反弹/敌间弹射。
  {
    ProcBudgetManager::Get().ResetForTests();
    ProcBudgetManager::Get().BeginFrame(kDt);
    entt::registry registry;
    systems::SpatialHashGrid grid(128, 128, 32.0f);
    TestBlockingMap map;
    const entt::entity player = MakePlayer(registry, 0.0f, 0.0f);
    MakeEnemy(registry, 100.0f, 0.0f, 5000.0f);
    const entt::entity second_enemy = MakeEnemy(registry, 160.0f, 60.0f, 5000.0f);
    SetSlot(registry, player, 0, 1002);
    REQUIRE(SkillSystem::TryCast(registry, player, 0, Vector2{400.0f, 0.0f}));
    SkillSystem::UpdateStates(registry, 0.11f);

    entt::entity proj_ent = entt::null;
    for (auto e : registry.view<Projectile>()) {
      if (registry.get<Projectile>(e).owner == player) {
        proj_ent = e;
        break;
      }
    }
    REQUIRE(proj_ent != entt::null);
    auto &proj = registry.get<Projectile>(proj_ent);
    CHECK(proj.pierce);
    CHECK(proj.wall_bounce_remaining == 2);
    CHECK(proj.enemy_bounce_remaining == 2);

    // 人为把正式生成的投射物放到首个敌人身前，保持其真实速度方向驱动命中。
    registry.get<Position>(proj_ent) = {95.0f, 0.0f};
    registry.get<Velocity>(proj_ent) = {500.0f, 0.0f};
    grid.rebuild(registry.view<Position>(), registry);
    ProjectileSystem::Update(registry, grid, 0.016f);
    CHECK(registry.valid(proj_ent));
    CHECK(proj.enemy_bounce_remaining == 1);
    const auto &vel = registry.get<Velocity>(proj_ent);
    const auto &proj_pos = registry.get<Position>(proj_ent);
    const auto &target_pos = registry.get<Position>(second_enemy);
    const float dx = target_pos.x - proj_pos.x;
    const float dy = target_pos.y - proj_pos.y;
    const float len = std::sqrt(dx * dx + dy * dy);
    CHECK(vel.vx == doctest::Approx(dx / len * 500.0f).epsilon(0.05));
    CHECK(vel.vy == doctest::Approx(dy / len * 500.0f).epsilon(0.05));

    // 撞墙反弹：把正式投射物放到墙前并向右推进，地图碰撞将速度反射并扣减次数。
    registry.get<Position>(proj_ent) = {310.0f, 48.0f};
    registry.get<Velocity>(proj_ent) = {500.0f, 0.0f};
    const int wall_before = proj.wall_bounce_remaining;
    grid.rebuild(registry.view<Position>(), registry);
    ProjectileSystem::Update(registry, grid, 0.05f, nullptr, &map);
    CHECK(proj.wall_bounce_remaining == wall_before - 1);
    CHECK(registry.get<Velocity>(proj_ent).vx < 0.0f);
  }

  // 1003：正式施放生成 3 发回旋镖，速度方向张角 45 度（spread）。
  {
    ProcBudgetManager::Get().ResetForTests();
    ProcBudgetManager::Get().BeginFrame(kDt);
    entt::registry registry;
    systems::SpatialHashGrid grid(128, 128, 32.0f);
    const entt::entity player = MakePlayer(registry, 0.0f, 0.0f);
    SetSlot(registry, player, 0, 1003);
    REQUIRE(SkillSystem::TryCast(registry, player, 0, Vector2{400.0f, 0.0f}));
    SkillSystem::UpdateStates(registry, 0.11f);

    std::vector<float> angles;
    for (auto e : registry.view<BoomerangComponent>()) {
      if (registry.get<BoomerangComponent>(e).owner == player) {
        const auto *vel = registry.try_get<Velocity>(e);
        REQUIRE(vel != nullptr);
        angles.push_back(std::atan2(vel->vy, vel->vx) * 180.0f / 3.14159265f);
      }
    }
    REQUIRE(angles.size() == 3);
    std::sort(angles.begin(), angles.end());
    CHECK(angles.front() == doctest::Approx(-22.5f).epsilon(0.02));
    CHECK(angles.back() == doctest::Approx(22.5f).epsilon(0.02));
  }
}

TEST_CASE("[Integration] SkillFrameworkV2 - Idempotency save round trip and v4 compatibility") {
  TestSetupScope scope;
  LoadFormalData();

  ProcBudgetManager::Get().ResetForTests();
  ProcBudgetManager::Get().BeginFrame(kDt);

  entt::registry registry;
  const entt::entity player = MakePlayer(registry, 0.0f, 0.0f, 1000.0f);
  const entt::entity enemy = MakeEnemy(registry, 100.0f, 0.0f, 5000.0f);
  for (uint32_t id : {3001u, 3002u, 3003u, 3004u, 3005u, 3006u}) {
    ApplyStatus(registry, player, id);
  }
  // 通过正式装备词缀授予 3005，用于脱穿装备的幂等检查。
  const entt::entity weapon = registry.create();
  auto &item = registry.emplace<ItemComponent>(weapon);
  Affix affix;
  affix.status_skill_ids = {3005};
  item.affixes.push_back(affix);
  auto &equipment = registry.get<EquipmentComponent>(player);
  equipment.Set(EquipmentSlot::MainHand, weapon);

  CapabilityAssembler::Rebuild(registry, player);
  StatsSystem::Recalculate(registry, player);
  const auto &umr = registry.get<EntityModifierRuntimeComponent>(player);
  const int umr_before = umr.count;
  const float armor_before =
      StatsSystem::GetStatWithTags(registry, player, StatType::Armor, Tag::None);
  CHECK(CountRules(registry, player, TriggerSourceKind::StatusSkill, 3001) == 1);
  CHECK(CountRules(registry, player, TriggerSourceKind::StatusSkill, 3004) == 1);

  for (int i = 0; i < 10; ++i) {
    CapabilityAssembler::Rebuild(registry, player);
    equipment.Set(EquipmentSlot::MainHand, entt::null);
    CapabilityAssembler::Rebuild(registry, player);
    equipment.Set(EquipmentSlot::MainHand, weapon);
    CapabilityAssembler::Rebuild(registry, player);
  }
  StatsSystem::Recalculate(registry, player);
  CHECK(registry.get<EntityModifierRuntimeComponent>(player).count == umr_before);
  CHECK(CountRules(registry, player, TriggerSourceKind::StatusSkill, 3001) == 1);
  CHECK(CountRules(registry, player, TriggerSourceKind::StatusSkill, 3004) == 1);
  CHECK(StatsSystem::GetStatWithTags(registry, player, StatType::Armor, Tag::None) ==
        doctest::Approx(armor_before).epsilon(0.001));

  // 触发 3004 的 120 秒持久化冷却，随后验证存档往返与旧 v4 字段缺失兼容。
  registry.get<HealthComponent>(player).current = 0.0f;
  registry.get<CombatStats>(player).health = 0.0f;
  REQUIRE(CombatSystem::EvaluateLethalProtection(registry, player, enemy));
  CHECK(FindPersistentCooldown(registry, player, 9004) != nullptr);
  // 追加一个独立来源的限时状态用于 round-trip（3001..3006 本体均为永久状态）。
  SkillStatusApplyParams timed_params;
  timed_params.status_skill_id = 3001;
  timed_params.source_kind = TriggerSourceKind::StatusSkill;
  timed_params.source_id = 9999;
  timed_params.caster = player;
  timed_params.stacks = 2;
  timed_params.max_stacks = 3;
  timed_params.duration = 10.0f;
  timed_params.remaining = 7.5f;
  timed_params.stack_policy = StatusStackPolicy::RefreshOnly;
  REQUIRE(SkillStatusService::ApplyStatus(registry, player, timed_params));
  const auto find_timed = [](const entt::registry &reg, entt::entity target) {
    const auto *component = reg.try_get<SkillStatusComponent>(target);
    if (component == nullptr) {
      return static_cast<const SkillStatusInstance *>(nullptr);
    }
    for (uint8_t i = 0; i < component->ClampedCount(); ++i) {
      const auto &inst = component->instances[i];
      if (inst.status_skill_id == 3001 && inst.source_id == 9999) {
        return &inst;
      }
    }
    return static_cast<const SkillStatusInstance *>(nullptr);
  };
  const SkillStatusInstance *timed_before = find_timed(registry, player);
  REQUIRE(timed_before != nullptr);
  const int timed_stacks = timed_before->stacks;
  const float timed_remaining = timed_before->remaining;

  SaveManager saveManager;
  CharacterSaveData snapshot = saveManager.createSnapshot(registry);
  const nlohmann::json encoded = ProgressionSaveCodec::BuildProgressionJson(snapshot);
  const CharacterSaveData decoded = ProgressionSaveCodec::ParseProgressionJson(encoded);

  // 旧 v4 存档缺失新字段时按空列表解析，不抛异常且可恢复。
  nlohmann::json legacy = encoded;
  legacy.erase("persistent_cooldowns");
  legacy.erase("timed_skill_statuses");
  CharacterSaveData legacy_data;
  REQUIRE_NOTHROW(legacy_data = ProgressionSaveCodec::ParseProgressionJson(legacy));
  CHECK(legacy_data.persistent_cooldowns.empty());
  CHECK(legacy_data.timed_skill_statuses.empty());
  entt::registry legacy_registry;
  REQUIRE_NOTHROW(saveManager.restoreFromSnapshot(legacy_registry, legacy_data));
  CHECK(legacy_registry.view<PlayerTag>().size() == 1);

  // 新存档恢复：120s 冷却不归零、限时状态保留、能力与动态监听恢复。
  entt::registry restored;
  saveManager.restoreFromSnapshot(restored, decoded);
  REQUIRE(restored.view<PlayerTag>().size() == 1);
  const entt::entity restored_player = restored.view<PlayerTag>().front();
  float remaining = 0.0f;
  CHECK(PersistentCooldownService::GetRemaining(
      restored, restored_player, TriggerSourceKind::StatusSkill, 3004, 9004,
      remaining));
  CHECK(remaining == doctest::Approx(120.0f));
  const SkillStatusInstance *restored_timed =
      find_timed(restored, restored_player);
  REQUIRE(restored_timed != nullptr);
  CHECK(restored_timed->stacks == timed_stacks);
  CHECK(restored_timed->remaining == doctest::Approx(timed_remaining));

  CapabilityAssembler::Rebuild(restored, restored_player);
  StatsSystem::Recalculate(restored, restored_player);
  CHECK(CountRules(restored, restored_player, TriggerSourceKind::StatusSkill,
                   3001) == 1);
  SkillStatusService::Tick(restored, 0.5f);
  CHECK(FindPersistentCooldown(restored, restored_player, 9004) != nullptr);
}

TEST_CASE("[Integration] SkillFrameworkV2 - UI buff merge and blade skills regression") {
  TestSetupScope scope;
  LoadFormalData();

  entt::registry registry;
  const entt::entity player = MakePlayer(registry, 0.0f, 0.0f);
  ApplyStatus(registry, player, 3003);
  ApplyStatus(registry, player, 3006);
  ApplyStatus(registry, player, 3008);
  // 正式 legacy buff 与 SkillStatus 同屏显示，legacy 顺序在前。
  auto &effects = registry.get_or_emplace<ActiveEffectsComponent>(player);
  BuffEffect legacy_buff;
  legacy_buff.id = "legacy_test_buff";
  legacy_buff.name = "Legacy Buff";
  legacy_buff.description = "legacy";
  legacy_buff.type = BuffType::AttackUp;
  legacy_buff.duration = 10.0f;
  legacy_buff.remaining = 8.0f;
  legacy_buff.stacks = 2;
  effects.effects.push_back(legacy_buff);

  const auto *fortress_def = StatusSkillRegistry::Get().Get(3003);
  const auto *aura_def = StatusSkillRegistry::Get().Get(3006);
  REQUIRE(fortress_def != nullptr);
  REQUIRE(aura_def != nullptr);
  ui::GameUiSnapshotBuilder builder;
  const ui::GameUiSnapshot first = builder.Build(registry);
  REQUIRE(first.buffs.size() == 3);
  CHECK(std::string(first.buffs[0].name.data()) == "Legacy Buff");
  CHECK(std::string(first.buffs[1].name.data()) ==
        std::string(fortress_def->name_key.data()));
  CHECK(std::string(first.buffs[2].name.data()) ==
        std::string(aura_def->name_key.data()));
  const ui::GameUiSnapshot second = builder.Build(registry);
  REQUIRE(second.buffs.size() == first.buffs.size());
  for (size_t i = 0; i < first.buffs.size(); ++i) {
    CHECK(std::string(second.buffs[i].name.data()) ==
          std::string(first.buffs[i].name.data()));
    CHECK(second.buffs[i].stacks == first.buffs[i].stacks);
  }

  SetSlot(registry, player, 0, 1);
  ProcBudgetManager::Get().ResetForTests();
  ProcBudgetManager::Get().BeginFrame(kDt);
  const bool cast = SkillSystem::TryCast(registry, player, 0, Vector2{300.0f, 0.0f});
  CHECK(cast);
  if (cast) {
    SkillSystem::UpdateStates(registry, 0.11f);
  }
}

TEST_CASE("[Integration] SkillFrameworkV2 - legacy skills 1..12 real casts") {
  TestSetupScope scope;
  LoadFormalData();

  for (uint32_t id = 1; id <= 12; ++id) {
    entt::registry registry;
    systems::SpatialHashGrid grid(128, 128, 32.0f);
    const entt::entity player = MakePlayer(registry, 0.0f, 0.0f, 1000.0f, 500.0f);
    const entt::entity enemy = MakeEnemy(registry, 100.0f, 0.0f, 5000.0f);
    SetSlot(registry, player, 0, id);
    ProcBudgetManager::Get().ResetForTests();
    ProcBudgetManager::Get().BeginFrame(kDt);

    const auto *data = SkillRegistry::Get().GetSkill(id);
    REQUIRE_MESSAGE(data != nullptr, "legacy skill def missing: " << id);
    if (id >= 10 && id <= 12) {
      auto &signature = registry.emplace<BladeSignatureSkillComponent>(player);
      signature.skill_id = id;
      signature.unlocked = true;
    }
    auto &slot = registry.get<ActiveSkillsComponent>(player).slots[0];
    if (data->max_charges > 0) {
      slot.current_charges = data->max_charges;
    }
    const float mana_before = registry.get<CombatStats>(player).mana;
    const bool cast =
        SkillSystem::TryCast(registry, player, 0, Vector2{100.0f, 0.0f});
    REQUIRE_MESSAGE(cast, "legacy skill cast failed: " << id);
    CHECK(registry.get<CombatStats>(player).mana ==
          doctest::Approx(mana_before - data->mana_cost).epsilon(0.001));
    CHECK(slot.cooldown == doctest::Approx(data->cooldown).epsilon(0.001));

    SkillSystem::UpdateStates(registry, 0.11f);
    grid.rebuild(registry.view<Position>(), registry);

    auto run_projectile_frames = [&](int frames, float dt) {
      for (int i = 0; i < frames; ++i) {
        PhysicsSystem::updateAll(registry, dt, 1280, 720, grid);
        grid.rebuild(registry.view<Position>(), registry);
        ProjectileSystem::Update(registry, grid, dt);
      }
    };

    switch (id) {
      case 1: {
        int projectiles = 0;
        for (auto e : registry.view<Projectile, SkillComponent>()) {
          const auto &sc = registry.get<SkillComponent>(e);
          if (sc.owner == player && sc.skill_id == id) {
            ++projectiles;
          }
        }
        CHECK(projectiles >= 1);
        run_projectile_frames(12, 0.02f);
        CHECK(registry.get<HealthComponent>(enemy).current < 5000.0f);
        break;
      }
      case 2: {
        int projectiles = 0;
        for (auto e : registry.view<Projectile, SkillComponent>()) {
          const auto &sc = registry.get<SkillComponent>(e);
          if (sc.owner == player && sc.skill_id == id) {
            ++projectiles;
          }
        }
        CHECK(projectiles >= 1);
        run_projectile_frames(12, 0.02f);
        CHECK(registry.get<HealthComponent>(enemy).current < 5000.0f);
        break;
      }
      case 3: {
        const auto *formation = registry.try_get<BladeFormationComponent>(player);
        REQUIRE(formation != nullptr);
        CHECK(formation->max_swords > 0);
        CHECK(formation->current_swords == formation->max_swords);
        int summons = 0;
        for (auto e : registry.view<SpiritSwordTag, SummonComponent>()) {
          const auto &summon = registry.get<SummonComponent>(e);
          if (summon.owner == player) {
            ++summons;
            CHECK(summon.skill_id == id);
            CHECK(summon.lifetime > 0.0f);
          }
        }
        CHECK(summons == formation->max_swords);
        const auto *sentinel = registry.try_get<OrbitingSentinelComponent>(player);
        REQUIRE(sentinel != nullptr);
        CHECK(sentinel->skill_id == id);
        CHECK(sentinel->count == formation->max_swords);
        break;
      }
      case 4: {
        const auto *ward = registry.try_get<BladeWardComponent>(player);
        REQUIRE(ward != nullptr);
        CHECK(ward->duration > 0.0f);
        CHECK(ward->sword_count == 3);
        const auto *sentinel = registry.try_get<OrbitingSentinelComponent>(player);
        REQUIRE(sentinel != nullptr);
        CHECK(sentinel->skill_id == id);
        CHECK(sentinel->count == 3);
        break;
      }
      case 5: {
        const auto *beam = registry.try_get<BeamChannelComponent>(player);
        REQUIRE(beam != nullptr);
        CHECK(beam->skill_id == id);
        CHECK(beam->mode == BeamChannelMode::BarrageEmitter);
        CHECK(beam->max_channel_time > 0.0f);
        break;
      }
      case 6: {
        int arrays = 0;
        for (auto e : registry.view<SwordArrayComponent, AreaFieldComponent>()) {
          const auto &arr = registry.get<SwordArrayComponent>(e);
          if (arr.owner == player) {
            ++arrays;
            const auto &field = registry.get<AreaFieldComponent>(e);
            CHECK(field.radius > 0.0f);
            CHECK(field.remaining_duration > 0.0f);
          }
        }
        CHECK(arrays == 1);
        break;
      }
      case 7: {
        const auto *beam = registry.try_get<BeamChannelComponent>(player);
        REQUIRE(beam != nullptr);
        CHECK(beam->skill_id == id);
        CHECK(beam->mode == BeamChannelMode::ContinuousLaser);
        CHECK(beam->max_channel_time > 0.0f);
        BeamChannelDeliverySystem::Update(registry, grid, 0.21f);
        CHECK(registry.get<HealthComponent>(enemy).current < 5000.0f);
        break;
      }
      case 8: {
        int boomerangs = 0;
        for (auto e : registry.view<BoomerangComponent>()) {
          if (registry.get<BoomerangComponent>(e).owner == player) {
            ++boomerangs;
          }
        }
        CHECK(boomerangs >= 1);
        run_projectile_frames(25, 0.02f);
        CHECK(registry.get<HealthComponent>(enemy).current < 5000.0f);
        break;
      }
      case 9: {
        const auto *trance = registry.try_get<PhantomTranceComponent>(player);
        REQUIRE(trance != nullptr);
        CHECK(trance->duration > 0.0f);
        CHECK(trance->remaining > 0.0f);
        CHECK(trance->remaining <= trance->duration);
        break;
      }
      case 10: {
        CHECK(registry.any_of<InvulnerableComponent>(player));
        CHECK(registry.get<HealthComponent>(enemy).current < 5000.0f);
        break;
      }
      case 11: {
        int fields = 0;
        for (auto e : registry.view<HeavenlySwordFieldComponent, PersistentFieldTag,
                                     AreaFieldComponent>()) {
          ++fields;
          CHECK(registry.get<HeavenlySwordFieldComponent>(e).header.radius > 0.0f);
          CHECK(registry.get<AreaFieldComponent>(e).radius > 0.0f);
        }
        CHECK(fields == 1);
        break;
      }
      case 12: {
        int fields = 0;
        for (auto e : registry.view<BloodSeaFieldComponent, PersistentFieldTag,
                                     AreaFieldComponent>()) {
          ++fields;
          CHECK(registry.get<BloodSeaFieldComponent>(e).header.radius > 0.0f);
          CHECK(registry.get<AreaFieldComponent>(e).radius > 0.0f);
        }
        CHECK(fields == 1);
        break;
      }
      default:
        FAIL("unexpected legacy skill id");
        break;
    }
  }
}
TEST_CASE("[Integration] SkillFrameworkV2 - source_prebaked two-phase attrs apply once") {
  TestSetupScope scope;
  LoadFormalData();

  auto build = [](entt::registry &registry, bool with_status,
                  int rebuild_times) {
    const entt::entity player = MakePlayer(registry, 0.0f, 0.0f, 1000.0f);
    registry.get<PrimaryStats>(player).dexterity = 20.0f;
    // 先跑一次管线让 HealthComponent 上限与 CombatStats 对齐并补满，
    // 避免初始夹具生命上限与管线默认值不一致引入缺失生命缩放。
    AttributePipeline::Calculate(registry, player);
    auto &health = registry.get<HealthComponent>(player);
    health.current = health.max;
    registry.get<CombatStats>(player).health = health.max;
    if (with_status) {
      ApplyStatus(registry, player, 3005);
    }
    for (int i = 0; i < rebuild_times; ++i) {
      CapabilityAssembler::Rebuild(registry, player);
      AttributePipeline::Calculate(registry, player);
    }
    return player;
  };

  entt::registry r_once;
  const entt::entity once = build(r_once, true, 1);
  entt::registry r_many;
  const entt::entity many = build(r_many, true, 10);
  entt::registry r_base;
  const entt::entity base = build(r_base, false, 1);

  const float once_dmg = r_once.get<CombatStats>(once).damage_multipliers[0];
  const float many_dmg = r_many.get<CombatStats>(many).damage_multipliers[0];
  const float base_dmg = r_base.get<CombatStats>(base).damage_multipliers[0];
  // 两阶段管线重复计算不叠加：Dex 转伤只生效一次（20% 相对增幅）。
  CHECK(many_dmg == doctest::Approx(once_dmg).epsilon(0.001));
  CHECK(once_dmg - base_dmg == doctest::Approx(0.2f * base_dmg).epsilon(0.01));

  // 再次显式调用属性管线，已折叠来源不会作为独立来源二次累加。
  AttributePipeline::Calculate(r_many, many);
  CHECK(r_many.get<CombatStats>(many).damage_multipliers[0] ==
        doctest::Approx(once_dmg).epsilon(0.001));
}

// OnStun 双向矩阵：被晕者收到 OnStun，施晕者只收到 OnApplyAilment(Stun)。
TEST_CASE("[Integration] SkillFrameworkV2 - OnStun directional matrix") {
  LoadFormalData();
  EventProbe w;
  InitProbe(w);
  REQUIRE(systems::AilmentRegistry::Get().EnsureLoaded());

  auto player_apply_rule =
      MakeTempRule(9301, CombatEventType::OnApplyAilment,
                   TriggerActionKind::CastSkill);
  // 注意：CastSkill 必须指向已加载的真实技能 ID（aux_skills.json 中的 2001..2003、1002..1005），
  // 否则 TriggerCast 因技能不存在提前失败，无法观测到规则执行记录。
  player_apply_rule.cast_skill_id = 1002;
  AddTempRule(w.registry, w.player, player_apply_rule);
  auto player_stun_rule =
      MakeTempRule(9302, CombatEventType::OnStun, TriggerActionKind::CastSkill);
  player_stun_rule.cast_skill_id = 1003;
  AddTempRule(w.registry, w.player, player_stun_rule);
  auto enemy_receive_rule =
      MakeTempRule(9303, CombatEventType::OnReceiveAilment,
                   TriggerActionKind::CastSkill);
  enemy_receive_rule.cast_skill_id = 1004;
  AddTempRule(w.registry, w.enemy, enemy_receive_rule);
  auto enemy_stun_rule =
      MakeTempRule(9304, CombatEventType::OnStun, TriggerActionKind::CastSkill);
  enemy_stun_rule.cast_skill_id = 1005;
  AddTempRule(w.registry, w.enemy, enemy_stun_rule);

  systems::AilmentApplyRequest request{};
  request.ailment = AilmentType::Stun;
  request.source = w.player;
  request.magnitude = 1.0f;
  request.duration = 1.0f;
  request.stacks = 1;
  request.source_skill_id = 1001;
  REQUIRE(systems::AilmentApplier::Apply(w.registry, w.enemy, request));

  CHECK(CountExecutions(w.registry, 1002) == 1); // 施晕者：OnApplyAilment
  CHECK(CountExecutions(w.registry, 1003) == 0); // 施晕者：不收 OnStun
  CHECK(CountExecutions(w.registry, 1004) == 1); // 被晕者：OnReceiveAilment
  CHECK(CountExecutions(w.registry, 1005) == 1); // 被晕者：OnStun
}

// 无 UMR 的状态技监听也应维持 DynamicStatWatch；低血/满血边沿带迟滞防抖。
TEST_CASE("[Integration] SkillFrameworkV2 - Health edge hysteresis without UMR") {
  LoadFormalData();
  EventProbe w;
  InitProbe(w);

  auto low_rule = MakeTempRule(9311, CombatEventType::OnLowHealth,
                               TriggerActionKind::CastSkill);
  low_rule.cast_skill_id = 2002;
  // 用 SkillSpec 来源，避免 CapabilityAssembler::Rebuild 按状态技重建时清除该规则；
  // 场景等价于「仅技能规格监听、无 UMR」。
  low_rule.source_kind = TriggerSourceKind::SkillSpec;
  AddTempRule(w.registry, w.player, low_rule);
  auto full_rule = MakeTempRule(9312, CombatEventType::OnFullHealth,
                                TriggerActionKind::CastSkill);
  full_rule.cast_skill_id = 2003;
  full_rule.source_kind = TriggerSourceKind::SkillSpec;
  AddTempRule(w.registry, w.player, full_rule);

  // 纯状态技监听（无 UMR）也必须挂载并保留动态监视位。
  CapabilityAssembler::Rebuild(w.registry, w.player);
  REQUIRE(w.registry.all_of<DynamicStatWatchComponent>(w.player));
  CHECK((w.registry.get<DynamicStatWatchComponent>(w.player).watch_mask &
         (DynamicStatWatch::kWatchLowHealth |
          DynamicStatWatch::kWatchFullHealth)) != 0u);

  auto &hp = w.registry.get<HealthComponent>(w.player);
  const auto tick_damage = [&]() {
    (void)DamagePipeline::Execute(w.registry,
                                  MakeDamageRequest(w.enemy, w.player, 0, 1.0f));
  };

  // 1) 跌破 35% 触发一次。
  hp.current = 340.0f;
  tick_damage();
  CHECK(CountExecutions(w.registry, 2002) == 1);

  // 2) 迟滞带内震荡（30%→38%→30%）不重复触发。
  hp.current = 380.0f;
  tick_damage();
  hp.current = 340.0f;
  tick_damage();
  CHECK(CountExecutions(w.registry, 2002) == 1);

  // 3) 升至 45% 复位后再次跌破，才允许第二次触发。
  hp.current = 450.0f;
  tick_damage();
  hp.current = 340.0f;
  tick_damage();
  CHECK(CountExecutions(w.registry, 2002) == 2);

  // 4) 满血边沿：99.8% 不触发；100% 受伤后在 99.9% 触发；95% 以下复位。
  hp.current = 998.0f;
  tick_damage();
  CHECK(CountExecutions(w.registry, 2003) == 0);
  hp.current = hp.max;
  tick_damage();
  CHECK(CountExecutions(w.registry, 2003) == 1);
  hp.current = 998.0f;
  tick_damage();
  CHECK(CountExecutions(w.registry, 2003) == 1);
  hp.current = 900.0f;
  tick_damage();
  hp.current = hp.max;
  tick_damage();
  CHECK(CountExecutions(w.registry, 2003) == 2);
}

// 新事件同样受触发深度上限约束：depth=2 时不再派生事件。
TEST_CASE("[Integration] SkillFrameworkV2 - New events respect trigger depth") {
  LoadFormalData();
  EventProbe w;
  InitProbe(w);
  REQUIRE(systems::AilmentRegistry::Get().EnsureLoaded());

  auto stun_rule =
      MakeTempRule(9313, CombatEventType::OnStun, TriggerActionKind::CastSkill);
  stun_rule.cast_skill_id = 2002;
  AddTempRule(w.registry, w.enemy, stun_rule);

  systems::AilmentApplyRequest request{};
  request.ailment = AilmentType::Stun;
  request.source = w.player;
  request.magnitude = 1.0f;
  request.duration = 1.0f;
  request.stacks = 1;
  request.source_skill_id = 1001;
  request.trigger_depth = 2;
  REQUIRE(systems::AilmentApplier::Apply(w.registry, w.enemy, request));
  CHECK(CountExecutions(w.registry, 2002) == 0); // 深度阻断

  request.trigger_depth = 0;
  REQUIRE(systems::AilmentApplier::Apply(w.registry, w.enemy, request));
  CHECK(CountExecutions(w.registry, 2002) == 1); // 正常深度仍可触发
}

} // namespace NoMoreDay
