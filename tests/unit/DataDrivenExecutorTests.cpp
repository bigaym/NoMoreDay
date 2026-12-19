#include "game/foundation/data/TagRegistry.hpp"
#include "TestCommon.hpp"

#include "game/foundation/SkillFrameworkConfig.hpp"
#include "game/foundation/components/AIComponent.hpp"
#include "game/foundation/components/Buff.hpp"
#include "game/foundation/components/TransformComponents.hpp"
#include "game/foundation/components/EntityLifecycleComponents.hpp"
#include "game/foundation/components/GameplayCommonComponents.hpp"
#include "game/foundation/components/DeliveryArchetypes.hpp"
#include "game/foundation/components/Projectile.hpp"
#include "game/foundation/components/skill/SkillIds.hpp"
#include "game/foundation/components/skill/SkillProfileDefs.hpp"
#include "game/foundation/components/skill/SummonAndFieldComponents.hpp"
#include "game/foundation/components/SkillStatusComponent.hpp"
#include "game/foundation/components/CombatStats.hpp"
#include "game/foundation/data/SkillRegistry.hpp"
#include "game/systems/combat/AilmentEngine.hpp"
#include "game/foundation/components/ModifierContext.hpp"
#include "game/systems/modifier/ModifierEvaluator.hpp"
#include "game/systems/modifier/ModifierRuntimeRegistry.hpp"
#include "game/systems/modifier/ModifierRuntimeTypes.hpp"
#include "game/systems/physics/SpatialGrid.hpp"
#include "game/systems/skill/DataDrivenSkillExecutor.hpp"
#include "game/systems/skill/ProjectileSystem.hpp"
#include "game/systems/skill/SkillSpecializationBaker.hpp"
#include "game/systems/skill/SkillStatusService.hpp"
#include "game/systems/skill/SkillSystem.hpp"
#include "game/systems/skill/SkillBehaviorRegistry.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace NoMoreDay {
namespace {

class TempAuxJson {
public:
  TempAuxJson(const std::string &tag, const std::string &content) {
    static std::atomic<uint32_t> counter{0};
    const uint32_t serial = counter.fetch_add(1, std::memory_order_relaxed);
    m_path = std::filesystem::temp_directory_path() /
             ("nmd_aux_" + tag + "_" + std::to_string(serial) + ".json");
    std::ofstream out(m_path, std::ios::binary);
    out << content;
  }
  ~TempAuxJson() {
    std::error_code ec;
    std::filesystem::remove(m_path, ec);
  }
  TempAuxJson(const TempAuxJson &) = delete;
  TempAuxJson &operator=(const TempAuxJson &) = delete;

  std::string Path() const { return m_path.string(); }

private:
  std::filesystem::path m_path;
};

uint32_t Fnv1a32(std::string_view text) {
  uint32_t hash = 2166136261u;
  for (const unsigned char ch : text) {
    hash ^= static_cast<uint32_t>(ch);
    hash *= 16777619u;
  }
  return hash;
}

struct ModifierAssetGuard {
  ~ModifierAssetGuard() { (void)ReloadModifierRuntimeFromAsset(); }
};

template <typename T>
void AppendRuntimeStruct(std::vector<uint8_t> &out, const T &value) {
  const auto *bytes = reinterpret_cast<const uint8_t *>(&value);
  out.insert(out.end(), bytes, bytes + sizeof(T));
}

// 构造单条仅含技能交付 opcode（30..42）的合成 UMR 运行时数据，
// 过滤器只允许目标 skill_id，且不带节点白名单，模拟无专精树的全局修正。
std::vector<uint8_t>
BuildAuxDeliveryRuntimeBlob(uint32_t skill_id,
                            const std::vector<std::pair<uint16_t, float>> &ops) {
  ModifierRuntimeHeader header{};
  header.record_count = 1;
  header.filter_count = 1;
  header.op_count = static_cast<uint32_t>(ops.size());
  header.index_count = 1;
  header.records_offset = sizeof(ModifierRuntimeHeader);
  header.filters_offset =
      header.records_offset + sizeof(ModifierRuntimeRecord);
  header.ops_offset = header.filters_offset + sizeof(ModifierRuntimeFilter);
  header.index_offset =
      header.ops_offset + ops.size() * sizeof(ModifierRuntimeOp);
  header.crc32 = 0;

  ModifierRuntimeRecord record{};
  record.id = 4242u;
  record.filter_index = 0;
  record.op_offset = 0;
  record.op_count = static_cast<uint32_t>(ops.size());

  ModifierRuntimeFilter filter{};
  filter.skill_whitelist_offset = 0;
  filter.skill_whitelist_count = 1;
  filter.node_whitelist_offset = 1;
  filter.node_whitelist_count = 0;

  std::vector<uint8_t> blob;
  blob.reserve(sizeof(header) + sizeof(record) + sizeof(filter) +
               ops.size() * sizeof(ModifierRuntimeOp) + sizeof(uint32_t));
  AppendRuntimeStruct(blob, header);
  AppendRuntimeStruct(blob, record);
  AppendRuntimeStruct(blob, filter);
  for (const auto &[opcode, param] : ops) {
    ModifierRuntimeOp op{};
    op.opcode = opcode;
    op.target_u32 = skill_id;
    op.param_f32 = param;
    AppendRuntimeStruct(blob, op);
  }
  const uint32_t index_value = skill_id;
  AppendRuntimeStruct(blob, index_value);
  NoMoreDay::ModifierRuntimeRegistry::StampBlobCrc32(blob);
  return blob;
}

constexpr const char *kAuxMeteorJson = R"JSON(
{
  "schema_version": 1,
  "skills": [
    {
      "id": 1001,
      "name_key": "skill.aux.meteor",
      "desc_key": "skill.aux.meteor.desc",
      "icon_id": 42,
      "tags": ["Fire", "Projectile"],
      "cooldown": 4.0,
      "mana_cost": 20.0,
      "charge_count": 2,
      "base_damage": 15.0,
      "weapon_damage_mult": 1.2,
      "added_damage_effectiveness": 0.8,
      "execution_mode": "DataDriven",
      "delivery": {
        "kind": "Projectile",
        "damage_mult": 1.5,
        "flat_damage": 7.0,
        "per_level_damage_mult": 0.1,
        "per_level_flat_damage": 2.0,
        "radius": 100.0,
        "range": 300.0,
        "count": 2,
        "spread_deg": 12.0,
        "speed": 400.0,
        "duration": 3.0,
        "tick_interval": 0.5,
        "delay": 0.2,
        "hover_duration": 0.3,
        "return_damage_mult": 0.75,
        "pierce_count": 1,
        "wall_bounce_count": 2,
        "enemy_chain_bounce_count": 3,
        "chain_jumps": 4,
        "chain_range": 80.0,
        "chain_falloff": 0.25,
        "wave_count": 5,
        "wave_interval": 0.4,
        "spread_radius": 55.0,
        "orbit_radius": 70.0,
        "angular_velocity": 180.0,
        "turn_rate": 90.0,
        "ailment_type": 1,
        "ailment_stacks": 2,
        "ailment_duration": 4.0,
        "apply_status_skill_id": 3001,
        "status_stacks": 3,
        "restore_hp_pct": 0.1,
        "restore_mana_flat": 12.0,
        "restore_barrier_flat": 9.0,
        "vfx_id": "vfx_aux_meteor",
        "on_hit_skill_id": 2002,
        "on_arrive_skill_id": 2003,
        "on_expire_skill_id": 2004
      },
      "params": {"num_projectiles": 2, "wave_count": 5}
    },
    {
      "id": 1500,
      "name_key": "skill.aux.field",
      "tags": ["Spell"],
      "cooldown": 2.0,
      "mana_cost": 10.0,
      "max_charges": 1,
      "execution_mode": "DataDriven",
      "delivery": {
        "kind": "GroundField",
        "radius": 110.0,
        "duration": 5.0,
        "vfx_id": "vfx_aux_meteor"
      }
    }
  ]
}
)JSON";

TEST_CASE("[Unit] DataDrivenExecutor - SkillRegistry aux merge keeps hardcoded "
          "skills and parses profile") {
  TestSetupScope scope;
  SkillRegistry &registry = SkillRegistry::Get();
  registry.LoadFromJson("assets/data/skills.json");
  REQUIRE(registry.GetSkill(1) != nullptr);
  for (uint32_t id = 1; id <= 12; ++id) {
    const SkillData *skill = registry.GetSkill(id);
    REQUIRE(skill != nullptr);
    CHECK(skill->execution_mode == SkillExecutionMode::HardcodedBehavior);
  }

  TempAuxJson file("merge", kAuxMeteorJson);
  REQUIRE(registry.LoadAuxSkillsFromJson(file.Path()));

  // 合并式加载不得清空或覆盖既有硬编码技能。
  for (uint32_t id = 1; id <= 12; ++id) {
    REQUIRE(registry.GetSkill(id) != nullptr);
  }

  const SkillData *meteor = registry.GetSkill(1001);
  REQUIRE(meteor != nullptr);
  CHECK(meteor->id == 1001);
  CHECK(meteor->name_key == "skill.aux.meteor");
  CHECK(meteor->desc_key == "skill.aux.meteor.desc");
  CHECK(meteor->icon_id == 42);
  CHECK(meteor->tags == (Tag::Fire | Tag::Projectile));
  CHECK(meteor->cooldown == doctest::Approx(4.0f));
  CHECK(meteor->mana_cost == doctest::Approx(20.0f));
  CHECK(meteor->max_charges == 2); // 兼容旧字段 charge_count
  CHECK(meteor->base_damage == doctest::Approx(15.0f));
  CHECK(meteor->weapon_damage_mult == doctest::Approx(1.2f));
  CHECK(meteor->added_damage_effectiveness == doctest::Approx(0.8f));
  CHECK(meteor->execution_mode == SkillExecutionMode::DataDriven);

  const DataDrivenSkillProfile &p = meteor->data_driven_profile;
  CHECK(p.delivery_kind == DataDrivenDeliveryKind::Projectile);
  CHECK(p.damage_mult == doctest::Approx(1.5f));
  CHECK(p.flat_damage == doctest::Approx(7.0f));
  CHECK(p.per_level_damage_mult == doctest::Approx(0.1f));
  CHECK(p.per_level_flat_damage == doctest::Approx(2.0f));
  CHECK(p.radius == doctest::Approx(100.0f));
  CHECK(p.range == doctest::Approx(300.0f));
  CHECK(p.count == 2);
  CHECK(p.spread_deg == doctest::Approx(12.0f));
  CHECK(p.speed == doctest::Approx(400.0f));
  CHECK(p.duration == doctest::Approx(3.0f));
  CHECK(p.tick_interval == doctest::Approx(0.5f));
  CHECK(p.delay == doctest::Approx(0.2f));
  CHECK(p.hover_duration == doctest::Approx(0.3f));
  CHECK(p.return_damage_mult == doctest::Approx(0.75f));
  CHECK(p.pierce_count == 1);
  CHECK(p.wall_bounce_count == 2);
  CHECK(p.enemy_chain_bounce_count == 3);
  CHECK(p.chain_jumps == 4);
  CHECK(p.chain_range == doctest::Approx(80.0f));
  CHECK(p.chain_falloff == doctest::Approx(0.25f));
  CHECK(p.wave_count == 5);
  CHECK(p.wave_interval == doctest::Approx(0.4f));
  CHECK(p.spread_radius == doctest::Approx(55.0f));
  CHECK(p.orbit_radius == doctest::Approx(70.0f));
  CHECK(p.angular_velocity == doctest::Approx(180.0f));
  CHECK(p.turn_rate == doctest::Approx(90.0f));
  CHECK(p.ailment_type == 1); // Ignite
  CHECK(p.ailment_stacks == 2);
  CHECK(p.ailment_duration == doctest::Approx(4.0f));
  CHECK(p.apply_status_skill_id == 3001);
  CHECK(p.status_stacks == 3);
  CHECK(p.restore_hp_pct == doctest::Approx(0.1f));
  CHECK(p.restore_mana_flat == doctest::Approx(12.0f));
  CHECK(p.restore_barrier_flat == doctest::Approx(9.0f));
  CHECK(p.vfx_id_hash == registry.ComputeVfxIdHash("vfx_aux_meteor"));
  CHECK(p.vfx_id_hash == Fnv1a32("vfx_aux_meteor"));
  CHECK(p.on_hit_skill_id == 2002);
  CHECK(p.on_arrive_skill_id == 2003);
  CHECK(p.on_expire_skill_id == 2004);
  CHECK(meteor->params.count("wave_count") == 1);
  CHECK(meteor->GetParam("wave_count") == doctest::Approx(5.0f));

  const SkillData *field = registry.GetSkill(1500);
  REQUIRE(field != nullptr);
  CHECK(field->max_charges == 1);
  CHECK(field->execution_mode == SkillExecutionMode::DataDriven);
  CHECK(field->data_driven_profile.delivery_kind ==
        DataDrivenDeliveryKind::GroundField);
  CHECK(field->data_driven_profile.radius == doctest::Approx(110.0f));
  CHECK(field->data_driven_profile.duration == doctest::Approx(5.0f));
  CHECK(field->data_driven_profile.vfx_id_hash ==
        meteor->data_driven_profile.vfx_id_hash);
}

TEST_CASE("[Unit] DataDrivenExecutor - SkillRegistry aux rejects invalid, "
          "duplicate and existing ids atomically") {
  TestSetupScope scope;
  SkillRegistry &registry = SkillRegistry::Get();
  registry.LoadFromJson("assets/data/skills.json");
  REQUIRE(registry.GetSkill(1) != nullptr);

  TempAuxJson out_of_range("oor", R"JSON({
    "schema_version": 1,
    "skills": [
      {"id": 1001, "name_key": "a", "execution_mode": "DataDriven"},
      {"id": 999, "name_key": "b", "execution_mode": "DataDriven"}
    ]
  })JSON");
  CHECK_FALSE(registry.LoadAuxSkillsFromJson(out_of_range.Path()));
  CHECK(registry.GetSkill(1001) == nullptr);

  TempAuxJson duplicated("dup", R"JSON({
    "schema_version": 1,
    "skills": [
      {"id": 1001, "name_key": "a", "execution_mode": "DataDriven"},
      {"id": 1001, "name_key": "b", "execution_mode": "DataDriven"}
    ]
  })JSON");
  CHECK_FALSE(registry.LoadAuxSkillsFromJson(duplicated.Path()));
  CHECK(registry.GetSkill(1001) == nullptr);

  TempAuxJson valid("valid", R"JSON({
    "schema_version": 1,
    "skills": [
      {"id": 1001, "name_key": "a", "execution_mode": "DataDriven"}
    ]
  })JSON");
  REQUIRE(registry.LoadAuxSkillsFromJson(valid.Path()));
  REQUIRE(registry.GetSkill(1001) != nullptr);

  TempAuxJson existing_dup("existing", R"JSON({
    "schema_version": 1,
    "skills": [
      {"id": 1001, "name_key": "changed", "execution_mode": "DataDriven"},
      {"id": 1002, "name_key": "new", "execution_mode": "DataDriven"}
    ]
  })JSON");
  CHECK_FALSE(registry.LoadAuxSkillsFromJson(existing_dup.Path()));
  CHECK(registry.GetSkill(1002) == nullptr);
  REQUIRE(registry.GetSkill(1001) != nullptr);
  CHECK(registry.GetSkill(1001)->name_key == "a");
}

TEST_CASE("[Unit] DataDrivenExecutor - SkillRegistry aux vfx hash is "
          "deterministic FNV-1a") {
  TestSetupScope scope;
  SkillRegistry &registry = SkillRegistry::Get();
  registry.LoadFromJson("assets/data/skills.json");
  REQUIRE(registry.GetSkill(1) != nullptr);
  TempAuxJson file("vfx", R"JSON({
    "schema_version": 1,
    "skills": [
      {"id": 1100, "name_key": "a", "execution_mode": "DataDriven",
       "delivery": {"kind": "Nova", "vfx_id": "vfx_same"}},
      {"id": 1101, "name_key": "b", "execution_mode": "DataDriven",
       "delivery": {"kind": "Nova", "vfx_id": "vfx_same"}},
      {"id": 1102, "name_key": "c", "execution_mode": "DataDriven",
       "delivery": {"kind": "Nova", "vfx_id": "vfx_other"}}
    ]
  })JSON");
  REQUIRE(registry.LoadAuxSkillsFromJson(file.Path()));
  const SkillData *a = registry.GetSkill(1100);
  const SkillData *b = registry.GetSkill(1101);
  const SkillData *c = registry.GetSkill(1102);
  REQUIRE(a != nullptr);
  REQUIRE(b != nullptr);
  REQUIRE(c != nullptr);
  CHECK(a->data_driven_profile.vfx_id_hash == Fnv1a32("vfx_same"));
  CHECK(a->data_driven_profile.vfx_id_hash ==
        b->data_driven_profile.vfx_id_hash);
  CHECK(a->data_driven_profile.vfx_id_hash !=
        c->data_driven_profile.vfx_id_hash);
  CHECK(registry.ComputeVfxIdHash("vfx_same") ==
        registry.ComputeVfxIdHash("vfx_same"));
}

TEST_CASE("[Unit] DataDrivenExecutor - Bake never marks DataDriven profile as "
          "baked") {
  TestSetupScope scope;
  SkillRegistry &registry = SkillRegistry::Get();
  registry.LoadFromJson("assets/data/skills.json");
  REQUIRE(registry.GetSkill(1) != nullptr);
  TempAuxJson file("bakeguard", R"JSON({
    "schema_version": 1,
    "skills": [
      {"id": 1001, "name_key": "a", "execution_mode": "DataDriven",
       "delivery": {"kind": "Nova", "radius": 10.0}}
    ]
  })JSON");
  REQUIRE(registry.LoadAuxSkillsFromJson(file.Path()));

  entt::registry ecs;
  const entt::entity caster = ecs.create();
  SpecializedSkill spec;
  spec.skill_id = 1001;
  spec.bonus_levels = 2;
  BakedSkillProfile profile;
  profile.skill_id = 1001;
  profile.is_baked = true;
  profile.effective_level = 9;
  SkillSpecializationBaker::Bake(ecs, caster, 1001, &spec, profile);
  CHECK_FALSE(profile.is_baked);
  CHECK(profile.skill_id == 1001);
  CHECK(profile.effective_level == 1);
}

TEST_CASE("[Unit] DataDrivenExecutor - BakeDataDriven maps profile fields, "
          "tags and UMR delivery deltas") {
  TestSetupScope scope;
  SkillRegistry &registry = SkillRegistry::Get();
  registry.LoadFromJson("assets/data/skills.json");
  REQUIRE(registry.GetSkill(1) != nullptr);
  TempAuxJson file("bakedd", kAuxMeteorJson);
  REQUIRE(registry.LoadAuxSkillsFromJson(file.Path()));

  ModifierAssetGuard asset_guard;
  const std::vector<std::pair<uint16_t, float>> ops = {
      {static_cast<uint16_t>(ModifierOpCode::SKILL_MORE_DAMAGE_MULT), 0.5f},
      {static_cast<uint16_t>(ModifierOpCode::SKILL_COOLDOWN_FLAT), 1.0f},
      {static_cast<uint16_t>(ModifierOpCode::SKILL_COOLDOWN_MULT), 0.5f},
      {static_cast<uint16_t>(ModifierOpCode::SKILL_CHARGES_ADD), 1.0f},
      {static_cast<uint16_t>(ModifierOpCode::SKILL_BONUS_CRIT), 0.1f},
      {static_cast<uint16_t>(ModifierOpCode::SKILL_AREA_MULT), 0.5f},
      {static_cast<uint16_t>(ModifierOpCode::SKILL_MANA_COST_MULT), 0.5f},
      {static_cast<uint16_t>(ModifierOpCode::SKILL_PROJECTILES_ADD), 2.0f},
      {static_cast<uint16_t>(ModifierOpCode::SKILL_MANA_COST_FLAT), -4.0f},
      {static_cast<uint16_t>(ModifierOpCode::SKILL_BONUS_CRIT_DAMAGE), 0.25f},
      {static_cast<uint16_t>(ModifierOpCode::SKILL_RANGE_MULT), 0.5f},
      {static_cast<uint16_t>(ModifierOpCode::SKILL_DURATION_FLAT), 2.0f},
      {static_cast<uint16_t>(ModifierOpCode::SKILL_SPEED_MULT), 0.25f},
  };
  REQUIRE(ModifierRuntimeRegistry::Get().LoadFromBytes(
      BuildAuxDeliveryRuntimeBlob(1001, ops)));

  entt::registry ecs;
  const entt::entity caster = ecs.create();
  ActiveSkillsComponent active{};
  active.specialized_slots[0].skill_id = 1001;
  active.specialized_slots[0].bonus_levels = 2;
  ecs.emplace<ActiveSkillsComponent>(caster, active);

  BakedAuxProfile out{};
  REQUIRE(SkillSpecializationBaker::BakeDataDriven(ecs, caster, 1001, out));
  CHECK(out.skill_id == 1001);
  CHECK(out.is_baked);
  CHECK(out.effective_level == 3);
  CHECK(out.effective_tags == (Tag::Fire | Tag::Projectile));
  CHECK(out.more_damage_mult == doctest::Approx(1.5f));
  // 冷却：(4 + 1) * (1 + 0.5) = 7.5
  CHECK(out.effective_cooldown == doctest::Approx(7.5f));
  CHECK(out.effective_charges == 3);
  CHECK(out.bonus_crit == doctest::Approx(0.1f));
  CHECK(out.bonus_crit_damage == doctest::Approx(0.25f));
  // 法力：(20 - 4) * (1 - 0.5) = 8
  CHECK(out.effective_mana_cost == doctest::Approx(8.0f));

  const BakedDataDrivenDelivery &d = out.delivery;
  CHECK(d.kind == DataDrivenDeliveryKind::Projectile);
  CHECK(d.damage_mult == doctest::Approx(1.5f));
  CHECK(d.flat_damage == doctest::Approx(7.0f));
  CHECK(d.per_level_damage_mult == doctest::Approx(0.1f));
  CHECK(d.per_level_flat_damage == doctest::Approx(2.0f));
  CHECK(d.radius == doctest::Approx(150.0f));
  CHECK(d.range == doctest::Approx(450.0f));
  CHECK(d.count == 4);
  CHECK(d.spread_deg == doctest::Approx(12.0f));
  CHECK(d.speed == doctest::Approx(500.0f));
  CHECK(d.duration == doctest::Approx(5.0f));
  CHECK(d.tick_interval == doctest::Approx(0.5f));
  CHECK(d.delay == doctest::Approx(0.2f));
  CHECK(d.hover_duration == doctest::Approx(0.3f));
  CHECK(d.return_damage_mult == doctest::Approx(0.75f));
  CHECK(d.pierce_count == 1);
  CHECK(d.wall_bounce_count == 2);
  CHECK(d.enemy_chain_bounce_count == 3);
  CHECK(d.chain_jumps == 4);
  CHECK(d.chain_range == doctest::Approx(120.0f));
  CHECK(d.chain_falloff == doctest::Approx(0.25f));
  CHECK(d.wave_count == 5);
  CHECK(d.wave_interval == doctest::Approx(0.4f));
  CHECK(d.spread_radius == doctest::Approx(55.0f));
  CHECK(d.orbit_radius == doctest::Approx(70.0f));
  CHECK(d.angular_velocity == doctest::Approx(180.0f));
  CHECK(d.turn_rate == doctest::Approx(90.0f));
  CHECK(d.ailment_type == 1);
  CHECK(d.ailment_stacks == 2);
  CHECK(d.ailment_duration == doctest::Approx(4.0f));
  CHECK(d.apply_status_skill_id == 3001);
  CHECK(d.status_stacks == 3);
  CHECK(d.restore_hp_pct == doctest::Approx(0.1f));
  CHECK(d.restore_mana_flat == doctest::Approx(12.0f));
  CHECK(d.restore_barrier_flat == doctest::Approx(9.0f));
  CHECK(d.vfx_id_hash == Fnv1a32("vfx_aux_meteor"));
  CHECK(d.on_hit_skill_id == 2002);
  CHECK(d.on_arrive_skill_id == 2003);
  CHECK(d.on_expire_skill_id == 2004);

  // 无专精槽位也能计算：等级回落到 1，未受修正的字段保持原值。
  const entt::entity bare_caster = ecs.create();
  BakedAuxProfile bare{};
  REQUIRE(SkillSpecializationBaker::BakeDataDriven(ecs, bare_caster, 1001,
                                                   bare));
  CHECK(bare.is_baked);
  CHECK(bare.effective_level == 1);
  CHECK(bare.delivery.kind == DataDrivenDeliveryKind::Projectile);

  // 非法技能 ID 或非 DataDriven 技能必须失败且不污染输出。
  BakedAuxProfile untouched = bare;
  CHECK_FALSE(SkillSpecializationBaker::BakeDataDriven(ecs, bare_caster, 1,
                                                       untouched));
  CHECK(untouched.skill_id == bare.skill_id);
  CHECK(untouched.is_baked == bare.is_baked);
  CHECK(untouched.effective_level == bare.effective_level);
  BakedAuxProfile invalid = bare;
  CHECK_FALSE(
      SkillSpecializationBaker::BakeDataDriven(ecs, bare_caster, 2999,
                                               invalid));
  CHECK(invalid.skill_id == bare.skill_id);
}

TEST_CASE("[Unit] DataDrivenExecutor - RebakeAuxProfiles collects slots, "
          "derived hooks and extras, then invalidates cache") {
  TestSetupScope scope;
  SkillRegistry &registry = SkillRegistry::Get();
  registry.LoadFromJson("assets/data/skills.json");
  REQUIRE(registry.GetSkill(1) != nullptr);
  TempAuxJson file("rebake", R"JSON({
    "schema_version": 1,
    "skills": [
      {"id": 1001, "name_key": "active1", "execution_mode": "DataDriven",
       "delivery": {"kind": "Projectile", "on_hit_skill_id": 2002,
                    "on_arrive_skill_id": 2003,
                    "on_expire_skill_id": 2001,
                    "apply_status_skill_id": 3001}},
      {"id": 1002, "name_key": "active2", "execution_mode": "DataDriven",
       "delivery": {"kind": "Nova"}},
      {"id": 1003, "name_key": "hardcoded", "execution_mode": "HardcodedBehavior"},
      {"id": 2001, "name_key": "status", "execution_mode": "DataDriven",
       "delivery": {"kind": "SelfStatus"}},
      {"id": 2002, "name_key": "onhit", "execution_mode": "DataDriven",
       "delivery": {"kind": "Nova"}},
      {"id": 2003, "name_key": "onarrive", "execution_mode": "DataDriven",
       "delivery": {"kind": "Nova"}},
      {"id": 2004, "name_key": "extra", "execution_mode": "DataDriven",
       "delivery": {"kind": "Restore"}}
    ]
  })JSON");
  REQUIRE(registry.LoadAuxSkillsFromJson(file.Path()));

  entt::registry ecs;
  const entt::entity caster = ecs.create();
  ActiveSkillsComponent active{};
  active.slots[0].id = 1001;
  active.slots[1].id = 1002;
  active.slots[2].id = 1003;
  active.specialized_slots[0].skill_id = 1001;
  active.specialized_slots[0].bonus_levels = 1;
  ecs.emplace<ActiveSkillsComponent>(caster, active);

  // 2002/1002 重复、999 越界；最终应为排序去重后的 6 个 ID。
  SkillSystem::RebakeAuxProfiles(ecs, caster, {2004, 1002, 2002, 999});
  const BakedAuxProfileCache *cache =
      ecs.try_get<BakedAuxProfileCache>(caster);
  REQUIRE(cache != nullptr);
  REQUIRE(cache->count == 6);
  const std::array<uint32_t, 6> expected = {1001, 1002, 2001,
                                            2002, 2003, 2004};
  for (size_t i = 0; i < expected.size(); ++i) {
    CHECK(cache->profiles[i].skill_id == expected[i]);
    CHECK(cache->profiles[i].is_baked);
  }
  const BakedAuxProfile *p1001 =
      SkillSystem::GetValidBakedAuxProfile(ecs, caster, 1001);
  REQUIRE(p1001 != nullptr);
  CHECK(p1001->skill_id == 1001);
  CHECK(p1001->effective_level == 2);
  CHECK(p1001->delivery.on_hit_skill_id == 2002);
  CHECK(SkillSystem::GetValidBakedAuxProfile(ecs, caster, 1003) == nullptr);
  CHECK(SkillSystem::GetValidBakedAuxProfile(ecs, caster, 999) == nullptr);
  CHECK(SkillSystem::GetValidBakedAuxProfile(ecs, caster, 2005) == nullptr);
  CHECK(SkillSystem::GetValidBakedAuxProfile(
            ecs, ecs.create(), 1001) == nullptr);

  // 重烘焙替换整个缓存：旧 1001 及其派生技能残留在缓存中的结果必须消失。
  active.slots[0].id = 1002;
  active.slots[1].id = 0;
  active.slots[2].id = 0;
  ecs.emplace_or_replace<ActiveSkillsComponent>(caster, active);
  SkillSystem::RebakeAuxProfiles(ecs, caster);
  cache = ecs.try_get<BakedAuxProfileCache>(caster);
  REQUIRE(cache != nullptr);
  REQUIRE(cache->count == 1);
  CHECK(cache->profiles[0].skill_id == 1002);
  CHECK(cache->profiles[0].is_baked);
  CHECK(SkillSystem::GetValidBakedAuxProfile(ecs, caster, 1001) == nullptr);
  CHECK(SkillSystem::GetValidBakedAuxProfile(ecs, caster, 2002) == nullptr);
  CHECK(SkillSystem::GetValidBakedAuxProfile(ecs, caster, 1002) != nullptr);
}

TEST_CASE("[Unit] DataDrivenExecutor - RebakeAuxProfiles caps cache at 16 "
          "slots in deterministic order") {
  TestSetupScope scope;
  SkillRegistry &registry = SkillRegistry::Get();
  registry.LoadFromJson("assets/data/skills.json");
  REQUIRE(registry.GetSkill(1) != nullptr);
  std::string json = R"JSON({"schema_version":1,"skills":[)JSON";
  for (uint32_t id = 2100; id < 2117; ++id) {
    if (id != 2100) {
      json += ",";
    }
    json += R"JSON({"id":)JSON" + std::to_string(id) +
            R"JSON(,"name_key":"cap","execution_mode":"DataDriven","delivery":{"kind":"Nova"}})JSON";
  }
  json += R"JSON(]})JSON";
  TempAuxJson file("cap", json);
  REQUIRE(registry.LoadAuxSkillsFromJson(file.Path()));

  entt::registry ecs;
  const entt::entity caster = ecs.create();
  std::vector<uint32_t> extras;
  for (uint32_t id = 2116; id >= 2100; --id) {
    extras.push_back(id);
  }
  SkillSystem::RebakeAuxProfiles(ecs, caster, extras);
  const BakedAuxProfileCache *cache =
      ecs.try_get<BakedAuxProfileCache>(caster);
  REQUIRE(cache != nullptr);
  REQUIRE(cache->count == BakedAuxProfileCache::kMaxAuxProfiles);
  CHECK(cache->count == 16);
  for (size_t i = 0; i < cache->count; ++i) {
    CHECK(cache->profiles[i].skill_id == 2100u + i);
    CHECK(cache->profiles[i].is_baked);
  }
  CHECK(SkillSystem::GetValidBakedAuxProfile(ecs, caster, 2115) != nullptr);
  CHECK(SkillSystem::GetValidBakedAuxProfile(ecs, caster, 2116) == nullptr);
}

// ============================================================================
// P2-3B：DataDrivenSkillExecutor 交付分支、执行路由与回退开关测试
// ============================================================================

struct CapabilitySwitchGuard {
  bool previous = SkillFrameworkConfig::IsCapabilitySystemEnabled();
  CapabilitySwitchGuard() {
    SkillFrameworkConfig::SetCapabilitySystemEnabled(true);
  }
  ~CapabilitySwitchGuard() {
    SkillFrameworkConfig::SetCapabilitySystemEnabled(previous);
  }
};

struct SkillCastFuncGuard {
  uint32_t skill_id;
  SkillBehaviorRegistry::CastFunc previous;
  explicit SkillCastFuncGuard(const uint32_t id)
      : skill_id(id), previous(SkillBehaviorRegistry::GetCast(id)) {}
  ~SkillCastFuncGuard() {
    SkillBehaviorRegistry::RegisterCast(skill_id, previous);
  }
};

std::atomic<uint32_t> g_hardcodedCastCount{0};

void HardcodedCastCallback(entt::registry &, entt::entity, SkillExecution &) {
  g_hardcodedCastCount.fetch_add(1, std::memory_order_relaxed);
}

// 覆盖 10 种 DataDrivenDeliveryKind 的辅助技能表（1100 段）。
std::string BuildExecutorAuxJson() {
  return R"JSON({
  "schema_version": 1,
  "skills": [
    {"id": 1101, "name_key": "aux.nova", "execution_mode": "DataDriven",
     "base_damage": 50, "tags": ["Fire"],
     "delivery": {"kind": "Nova", "radius": 90, "duration": 0.25, "count": 2,
                  "ailment_type": 1, "ailment_stacks": 2, "ailment_duration": 4.0,
                  "on_expire_skill_id": 2201}},
    {"id": 1102, "name_key": "aux.projectile", "execution_mode": "DataDriven",
     "base_damage": 40,
     "delivery": {"kind": "Projectile", "speed": 400, "range": 300, "count": 3,
                  "spread_deg": 30, "pierce_count": 2, "wall_bounce_count": 1,
                  "enemy_chain_bounce_count": 2, "on_hit_skill_id": 2202,
                  "on_arrive_skill_id": 2203, "ailment_type": 1,
                  "ailment_stacks": 2, "ailment_duration": 4.0}},
    {"id": 1103, "name_key": "aux.boomerang", "execution_mode": "DataDriven",
     "base_damage": 30,
     "delivery": {"kind": "Boomerang", "speed": 350, "range": 280,
                  "hover_duration": 0.4, "return_damage_mult": 0.6,
                  "on_hit_skill_id": 2202, "on_arrive_skill_id": 2203}},
    {"id": 1104, "name_key": "aux.chain", "execution_mode": "DataDriven",
     "base_damage": 25,
     "delivery": {"kind": "Chain", "chain_jumps": 5, "chain_range": 180,
                  "chain_falloff": 0.2, "ailment_type": 4, "ailment_stacks": 1,
                  "ailment_duration": 4.0}},
    {"id": 1105, "name_key": "aux.skyfall", "execution_mode": "DataDriven",
     "base_damage": 60,
     "delivery": {"kind": "Skyfall", "radius": 95, "delay": 0.6,
                  "wave_count": 4, "wave_interval": 0.2, "spread_radius": 40,
                  "on_expire_skill_id": 2204, "on_arrive_skill_id": 2203}},
    {"id": 1106, "name_key": "aux.field", "execution_mode": "DataDriven",
     "base_damage": 20, "tags": ["Cold"],
     "delivery": {"kind": "GroundField", "radius": 120, "duration": 6.0,
                  "tick_interval": 0.4, "damage_mult": 1.25,
                  "ailment_type": 1, "ailment_stacks": 2, "ailment_duration": 5.0}},
    {"id": 1107, "name_key": "aux.orbit", "execution_mode": "DataDriven",
     "base_damage": 20,
     "delivery": {"kind": "Orbit", "count": 3, "orbit_radius": 70,
                  "angular_velocity": 200, "radius": 90, "tick_interval": 0.8}},
    {"id": 1108, "name_key": "aux.beam", "execution_mode": "DataDriven",
     "base_damage": 30,
     "delivery": {"kind": "Beam", "duration": 4.0, "tick_interval": 0.25,
                  "turn_rate": 120, "radius": 55}},
    {"id": 1109, "name_key": "aux.selfstatus", "execution_mode": "DataDriven",
     "delivery": {"kind": "SelfStatus", "apply_status_skill_id": 3001,
                  "status_stacks": 3, "duration": 5.0}},
    {"id": 1110, "name_key": "aux.restore", "execution_mode": "DataDriven",
     "delivery": {"kind": "Restore", "restore_hp_pct": 0.2,
                  "restore_mana_flat": 15, "restore_barrier_flat": 10}},
    {"id": 1111, "name_key": "aux.selfstatus.none", "execution_mode": "DataDriven",
     "delivery": {"kind": "SelfStatus"}},
    {"id": 1112, "name_key": "aux.nova.single", "execution_mode": "DataDriven",
     "base_damage": 10,
     "delivery": {"kind": "Nova", "radius": 90, "duration": 0.25, "count": 1,
                  "ailment_type": 1, "ailment_stacks": 2, "ailment_duration": 4.0}},
    {"id": 1113, "name_key": "aux.hardcoded", "execution_mode": "HardcodedBehavior",
     "delivery": {"kind": "Nova", "radius": 50, "duration": 0.2}}
  ]
})JSON";
}

bool LoadExecutorAuxSkills(SkillRegistry &registry, const std::string &tag) {
  TempAuxJson file(tag, BuildExecutorAuxJson());
  return registry.LoadAuxSkillsFromJson(file.Path());
}

entt::entity CreateExecOwner(entt::registry &ecs, const float x = 100.0f,
                             const float y = 50.0f) {
  const entt::entity owner = ecs.create();
  ecs.emplace<Position>(owner, x, y);
  ecs.emplace<CombatStats>(owner);
  return owner;
}

SkillExecution MakeExec(const uint32_t skill_id, const entt::entity owner,
                        const Vector2 target_pos, const uint64_t cast_id = 0,
                        const uint8_t trigger_depth = 0) {
  SkillExecution exec{};
  exec.skill_id = skill_id;
  exec.owner = owner;
  exec.target_pos = target_pos;
  exec.cast_id = cast_id;
  exec.trigger_depth = trigger_depth;
  return exec;
}

// 与执行器 BuildDamagePayload 同源的基础伤害期望（测试 JSON 无每级成长项）。
float ExpectedBaseDamage(const BakedAuxProfile &expected) {
  const SkillData *skill = SkillRegistry::Get().GetSkill(expected.skill_id);
  const float base = (skill != nullptr && skill->base_damage > 0.0f)
                         ? skill->base_damage
                         : 0.0f;
  const float dmg =
      base * expected.delivery.damage_mult + expected.delivery.flat_damage;
  return dmg > 0.0f ? dmg : 20.0f;
}

TEST_CASE("[Unit] DataDrivenExecutor - Execute Nova spawns radial DirectStrike") {
  TestSetupScope scope;
  CapabilitySwitchGuard guard;
  SkillRegistry &registry = SkillRegistry::Get();
  REQUIRE(LoadExecutorAuxSkills(registry, "exec_nova"));

  entt::registry ecs;
  const entt::entity owner = CreateExecOwner(ecs);
  BakedAuxProfile expected{};
  REQUIRE(SkillSpecializationBaker::BakeDataDriven(ecs, owner, 1101, expected));

  SkillExecution exec = MakeExec(1101, owner, {200.0f, 50.0f}, 101);
  REQUIRE(DataDrivenSkillExecutor::Execute(ecs, exec));

  int count = 0;
  for (const entt::entity e : ecs.view<DirectStrikeComponent>()) {
    const auto &ds = ecs.get<DirectStrikeComponent>(e);
    const auto &pos = ecs.get<Position>(e);
    CHECK(pos.x == doctest::Approx(100.0f));
    CHECK(pos.y == doctest::Approx(50.0f));
    CHECK(ds.owner == owner);
    CHECK(ds.cast_id == 101u);
    CHECK(ds.skill_id == 1101u);
    CHECK(ds.shape == StrikeShape::Radial);
    CHECK(ds.radius == doctest::Approx(expected.delivery.radius));
    CHECK(ds.lifetime == doctest::Approx(expected.delivery.duration));
    CHECK(ds.hit_once);
    CHECK(ds.has_payload);
    CHECK(ds.on_expire_skill_id == 2201u);
    CHECK(ds.trigger_depth == 0);
    CHECK(ds.ailment_type == 1u);
    CHECK(ds.ailment_stacks == 2);
    CHECK(ds.ailment_duration == doctest::Approx(4.0f));
    CHECK(ds.payload_context.base_damage_min ==
          doctest::Approx(ExpectedBaseDamage(expected)));
    CHECK(ds.payload_context.base_damage_max ==
          doctest::Approx(ds.payload_context.base_damage_min));
    CHECK(ds.payload_context.effective_tags == expected.effective_tags);
    CHECK(ds.payload_context.more_damage ==
          doctest::Approx(expected.more_damage_mult));
    CHECK(ds.payload_context.source_skill_id == 1101u);
    CHECK(ds.payload_context.trigger_depth == 0);
    ++count;
  }
  CHECK(count == std::max(1, expected.delivery.count));
  CHECK(count == 2);
}

TEST_CASE("[Unit] DataDrivenExecutor - Execute Projectile spawns fanned projectiles") {
  TestSetupScope scope;
  CapabilitySwitchGuard guard;
  SkillRegistry &registry = SkillRegistry::Get();
  REQUIRE(LoadExecutorAuxSkills(registry, "exec_projectile"));

  entt::registry ecs;
  const entt::entity owner = CreateExecOwner(ecs);
  BakedAuxProfile expected{};
  REQUIRE(SkillSpecializationBaker::BakeDataDriven(ecs, owner, 1102, expected));

  SkillExecution exec = MakeExec(1102, owner, {200.0f, 50.0f}, 102);
  REQUIRE(DataDrivenSkillExecutor::Execute(ecs, exec));

  const float speed = expected.delivery.speed;
  const float range = expected.delivery.range;
  REQUIRE(speed > 0.0f);
  REQUIRE(range > 0.0f);

  int count = 0;
  bool has_mid = false;
  bool has_pos_y = false;
  bool has_neg_y = false;
  for (const entt::entity e : ecs.view<Projectile, Position, Velocity>()) {
    const auto &p = ecs.get<Projectile>(e);
    const auto &pos = ecs.get<Position>(e);
    const auto &vel = ecs.get<Velocity>(e);
    CHECK(pos.x == doctest::Approx(100.0f));
    CHECK(pos.y == doctest::Approx(50.0f));
    CHECK(ecs.all_of<SkillComponent>(e));
    CHECK(ecs.all_of<CombatStats>(e));
    CHECK(ecs.get<SkillComponent>(e).skill_id == 1102u);
    CHECK(p.owner == owner);
    CHECK(p.cast_id == 102u);
    CHECK(p.speed == doctest::Approx(speed));
    CHECK(p.lifeTime == doctest::Approx(range / speed));
    CHECK(p.trigger_depth == 0);
    CHECK(p.pierce);
    CHECK(p.pierceCount == std::min(expected.delivery.pierce_count, 255));
    CHECK(p.max_pierce == std::min(expected.delivery.pierce_count, 255));
    CHECK(p.wall_bounce_remaining ==
          static_cast<uint8_t>(std::min(expected.delivery.wall_bounce_count, 255)));
    CHECK(p.enemy_bounce_remaining ==
          static_cast<uint8_t>(
              std::min(expected.delivery.enemy_chain_bounce_count, 255)));
    CHECK(p.on_hit_skill_id == 2202u);
    CHECK(p.on_arrive_skill_id == 2203u);
    CHECK(p.ailment_type == 1u);
    CHECK(p.ailment_stacks == 2);
    CHECK(p.ailment_duration == doctest::Approx(4.0f));
    REQUIRE(p.payload_context.has_value());
    CHECK(p.payload_context->source_skill_id == 1102u);
    CHECK(p.payload_context->trigger_depth == 0);
    CHECK(p.payload_context->effective_tags == expected.effective_tags);
    CHECK(p.payload_context->more_damage ==
          doctest::Approx(expected.more_damage_mult));
    CHECK(p.payload_context->base_damage_min ==
          doctest::Approx(ExpectedBaseDamage(expected)));

    const float speed_len = std::sqrt(vel.vx * vel.vx + vel.vy * vel.vy);
    CHECK(speed_len == doctest::Approx(speed));
    if (std::abs(vel.vy) < 1e-3f) {
      has_mid = true;
      CHECK(vel.vx == doctest::Approx(speed));
    }
    if (vel.vy > 1e-3f) {
      has_pos_y = true;
    }
    if (vel.vy < -1e-3f) {
      has_neg_y = true;
    }
    ++count;
  }
  CHECK(count == std::max(1, expected.delivery.count));
  CHECK(count == 3);
  CHECK(has_mid);
  CHECK(has_pos_y);
  CHECK(has_neg_y);
}

TEST_CASE("[Unit] DataDrivenExecutor - Execute Boomerang spawns returning projectile") {
  TestSetupScope scope;
  CapabilitySwitchGuard guard;
  SkillRegistry &registry = SkillRegistry::Get();
  REQUIRE(LoadExecutorAuxSkills(registry, "exec_boomerang"));

  entt::registry ecs;
  const entt::entity owner = CreateExecOwner(ecs);
  BakedAuxProfile expected{};
  REQUIRE(SkillSpecializationBaker::BakeDataDriven(ecs, owner, 1103, expected));

  SkillExecution exec = MakeExec(1103, owner, {200.0f, 50.0f}, 103);
  REQUIRE(DataDrivenSkillExecutor::Execute(ecs, exec));

  int count = 0;
  for (const entt::entity e : ecs.view<BoomerangComponent, Projectile>()) {
    const auto &boom = ecs.get<BoomerangComponent>(e);
    const auto &p = ecs.get<Projectile>(e);
    const auto &pos = ecs.get<Position>(e);
    const auto &vel = ecs.get<Velocity>(e);
    CHECK(pos.x == doctest::Approx(100.0f));
    CHECK(pos.y == doctest::Approx(50.0f));
    CHECK(ecs.all_of<SkillComponent>(e));
    CHECK(ecs.all_of<CombatStats>(e));
    CHECK(boom.owner == owner);
    CHECK(boom.cast_id == 103u);
    CHECK(boom.skill_id == 1103u);
    CHECK(boom.phase == BoomerangPhase::Outward);
    CHECK(boom.max_distance == doctest::Approx(expected.delivery.range));
    CHECK(boom.hover_duration == doctest::Approx(expected.delivery.hover_duration));
    CHECK(boom.returning_damage_mult ==
          doctest::Approx(expected.delivery.return_damage_mult));
    CHECK(boom.returnTarget == owner);
    CHECK(boom.catch_by_owner);
    CHECK(boom.returnSpeed == doctest::Approx(expected.delivery.speed * 1.5f));
    CHECK(p.owner == owner);
    CHECK(p.cast_id == 103u);
    CHECK(p.pierce);
    CHECK(p.max_pierce == Projectile::kUnlimitedPiercing);
    CHECK(p.on_hit_skill_id == 2202u);
    CHECK(p.on_arrive_skill_id == 2203u);
    CHECK(p.trigger_depth == 0);
    CHECK(vel.vx == doctest::Approx(expected.delivery.speed));
    CHECK(vel.vy == doctest::Approx(0.0f));
    REQUIRE(p.payload_context.has_value());
    CHECK(p.payload_context->source_skill_id == 1103u);
    ++count;
  }
  CHECK(count == 1);
}

TEST_CASE("[Unit] DataDrivenExecutor - Execute Chain spawns ChainBranchComponent") {
  TestSetupScope scope;
  CapabilitySwitchGuard guard;
  SkillRegistry &registry = SkillRegistry::Get();
  REQUIRE(LoadExecutorAuxSkills(registry, "exec_chain"));

  entt::registry ecs;
  const entt::entity owner = CreateExecOwner(ecs, 40.0f, 60.0f);
  BakedAuxProfile expected{};
  REQUIRE(SkillSpecializationBaker::BakeDataDriven(ecs, owner, 1104, expected));

  SkillExecution exec = MakeExec(1104, owner, {140.0f, 60.0f}, 104);
  REQUIRE(DataDrivenSkillExecutor::Execute(ecs, exec));

  int count = 0;
  for (const entt::entity e : ecs.view<ChainBranchComponent>()) {
    const auto &chain = ecs.get<ChainBranchComponent>(e);
    const auto &pos = ecs.get<Position>(e);
    CHECK(pos.x == doctest::Approx(40.0f));
    CHECK(pos.y == doctest::Approx(60.0f));
    CHECK(ecs.all_of<SkillComponent>(e));
    CHECK(chain.owner == owner);
    CHECK(chain.cast_id == 104u);
    CHECK(chain.skill_id == 1104u);
    CHECK(static_cast<int>(chain.remaining_chains) ==
          std::min(std::max(1, expected.delivery.chain_jumps), 255));
    CHECK(chain.search_radius == doctest::Approx(expected.delivery.chain_range));
    CHECK(chain.damage_falloff == doctest::Approx(expected.delivery.chain_falloff));
    CHECK(chain.more_damage_mult == doctest::Approx(expected.more_damage_mult));
    CHECK(chain.effective_tags == expected.effective_tags);
    CHECK(chain.ailment_type == 4u);
    CHECK(chain.ailment_stacks == 1);
    CHECK(chain.ailment_duration == doctest::Approx(4.0f));
    ++count;
  }
  CHECK(count == 1);
}

TEST_CASE("[Unit] DataDrivenExecutor - Execute Skyfall spawns delayed waves") {
  TestSetupScope scope;
  CapabilitySwitchGuard guard;
  SkillRegistry &registry = SkillRegistry::Get();
  REQUIRE(LoadExecutorAuxSkills(registry, "exec_skyfall"));

  entt::registry ecs;
  const entt::entity owner = CreateExecOwner(ecs, 0.0f, 0.0f);
  BakedAuxProfile expected{};
  REQUIRE(SkillSpecializationBaker::BakeDataDriven(ecs, owner, 1105, expected));

  SkillExecution exec = MakeExec(1105, owner, {250.0f, 180.0f}, 105);
  REQUIRE(DataDrivenSkillExecutor::Execute(ecs, exec));

  int count = 0;
  for (const entt::entity e : ecs.view<SkyfallImpactComponent>()) {
    const auto &impact = ecs.get<SkyfallImpactComponent>(e);
    const auto &pos = ecs.get<Position>(e);
    CHECK(pos.x == doctest::Approx(250.0f));
    CHECK(pos.y == doctest::Approx(180.0f));
    CHECK(ecs.all_of<SkillComponent>(e));
    CHECK(impact.owner == owner);
    CHECK(impact.cast_id == 105u);
    CHECK(impact.skill_id == 1105u);
    CHECK(impact.target_center.x == doctest::Approx(250.0f));
    CHECK(impact.target_center.y == doctest::Approx(180.0f));
    CHECK(impact.delay_before_impact == doctest::Approx(expected.delivery.delay));
    CHECK(impact.impact_radius == doctest::Approx(expected.delivery.radius));
    CHECK(static_cast<int>(impact.wave_count) ==
          std::min(std::max(1, expected.delivery.wave_count), 255));
    CHECK(impact.wave_interval == doctest::Approx(expected.delivery.wave_interval));
    CHECK(impact.spread_radius == doctest::Approx(expected.delivery.spread_radius));
    CHECK(impact.leave_field_skill_id == expected.delivery.on_expire_skill_id);
    CHECK(impact.leave_field_skill_id == 2204u);
    CHECK(impact.trigger_depth == 0);
    ++count;
  }
  CHECK(count == 1);
}

TEST_CASE("[Unit] DataDrivenExecutor - Execute GroundField spawns area field payloads") {
  TestSetupScope scope;
  CapabilitySwitchGuard guard;
  SkillRegistry &registry = SkillRegistry::Get();
  REQUIRE(LoadExecutorAuxSkills(registry, "exec_field"));

  entt::registry ecs;
  const entt::entity owner = CreateExecOwner(ecs, 0.0f, 0.0f);
  BakedAuxProfile expected{};
  REQUIRE(SkillSpecializationBaker::BakeDataDriven(ecs, owner, 1106, expected));

  SkillExecution exec = MakeExec(1106, owner, {300.0f, 200.0f}, 106);
  REQUIRE(DataDrivenSkillExecutor::Execute(ecs, exec));

  int count = 0;
  for (const entt::entity e : ecs.view<AreaFieldComponent>()) {
    const auto &field = ecs.get<AreaFieldComponent>(e);
    const auto &pos = ecs.get<Position>(e);
    CHECK(pos.x == doctest::Approx(300.0f));
    CHECK(pos.y == doctest::Approx(200.0f));
    CHECK(ecs.all_of<SkillComponent>(e));
    CHECK(field.owner == owner);
    CHECK(field.cast_id == 106u);
    CHECK(field.source_skill_id == 1106u);
    CHECK(field.remaining_duration == doctest::Approx(expected.delivery.duration));
    CHECK(field.pulse_interval == doctest::Approx(expected.delivery.tick_interval));
    CHECK(field.radius == doctest::Approx(expected.delivery.radius));
    CHECK(field.shape_type == 0);
    REQUIRE(field.payload_count == 2);
    CHECK(field.payloads[0].type == PayloadType::Damage);
    CHECK(field.payloads[0].value_mult == doctest::Approx(1.0f));
    CHECK(field.payloads[0].damage_tags == expected.effective_tags);
    CHECK(field.payloads[1].type == PayloadType::Ailment);
    CHECK(field.payloads[1].ailment_id == 1u);
    CHECK(field.payloads[1].ailment_stacks == 2);
    CHECK(field.payloads[1].duration == doctest::Approx(5.0f));
    ++count;
  }
  CHECK(count == 1);
}

TEST_CASE("[Unit] DataDrivenExecutor - Execute Orbit spawns sentinels and refreshes") {
  TestSetupScope scope;
  CapabilitySwitchGuard guard;
  SkillRegistry &registry = SkillRegistry::Get();
  REQUIRE(LoadExecutorAuxSkills(registry, "exec_orbit"));

  entt::registry ecs;
  const entt::entity owner = CreateExecOwner(ecs);
  BakedAuxProfile expected{};
  REQUIRE(SkillSpecializationBaker::BakeDataDriven(ecs, owner, 1107, expected));

  SkillExecution exec = MakeExec(1107, owner, {200.0f, 50.0f}, 107);
  REQUIRE(DataDrivenSkillExecutor::Execute(ecs, exec));

  int count = 0;
  for (const entt::entity e : ecs.view<OrbitingSentinelComponent>()) {
    const auto &orb = ecs.get<OrbitingSentinelComponent>(e);
    CHECK(ecs.all_of<Position>(e));
    CHECK(ecs.all_of<CombatStats>(e));
    CHECK(orb.anchor_entity == owner);
    CHECK(orb.skill_id == 1107u);
    CHECK(static_cast<int>(orb.count) ==
          std::min(std::max(1, expected.delivery.count), 255));
    CHECK(orb.orbit_radius == doctest::Approx(expected.delivery.orbit_radius));
    CHECK(orb.angular_velocity == doctest::Approx(expected.delivery.angular_velocity));
    CHECK(orb.attack_scan_radius == doctest::Approx(expected.delivery.radius));
    CHECK(orb.attack_interval == doctest::Approx(expected.delivery.tick_interval));
    CHECK(orb.cast_id == 107u);
    CHECK(orb.damage_mult == doctest::Approx(expected.more_damage_mult));
    CHECK(orb.damage_tags == expected.effective_tags);
    ++count;
  }
  CHECK(count == std::max(1, expected.delivery.count));

  // 二次执行应刷新而非重复堆积
  REQUIRE(DataDrivenSkillExecutor::Execute(ecs, exec));
  int after = 0;
  for (const entt::entity e : ecs.view<OrbitingSentinelComponent>()) {
    (void)e;
    ++after;
  }
  CHECK(after == std::max(1, expected.delivery.count));
}

TEST_CASE("[Unit] DataDrivenExecutor - Execute Beam attaches BeamChannel to owner") {
  TestSetupScope scope;
  CapabilitySwitchGuard guard;
  SkillRegistry &registry = SkillRegistry::Get();
  REQUIRE(LoadExecutorAuxSkills(registry, "exec_beam"));

  entt::registry ecs;
  const entt::entity owner = CreateExecOwner(ecs);
  BakedAuxProfile expected{};
  REQUIRE(SkillSpecializationBaker::BakeDataDriven(ecs, owner, 1108, expected));

  SkillExecution exec = MakeExec(1108, owner, {260.0f, 120.0f}, 108);
  exec.is_empowered = true;
  REQUIRE(DataDrivenSkillExecutor::Execute(ecs, exec));

  REQUIRE(ecs.all_of<BeamChannelComponent>(owner));
  const auto &beam = ecs.get<BeamChannelComponent>(owner);
  CHECK(beam.owner == owner);
  CHECK(beam.cast_id == 108u);
  CHECK(beam.skill_id == 1108u);
  CHECK(beam.mode == BeamChannelMode::ContinuousLaser);
  CHECK(beam.max_channel_time == doctest::Approx(expected.delivery.duration));
  CHECK(beam.tick_interval == doctest::Approx(expected.delivery.tick_interval));
  CHECK(beam.turn_rate == doctest::Approx(expected.delivery.turn_rate));
  CHECK(beam.target_pos.x == doctest::Approx(260.0f));
  CHECK(beam.target_pos.y == doctest::Approx(120.0f));
  CHECK(beam.is_empowered);
  CHECK(beam.bonus_damage_mult == doctest::Approx(expected.more_damage_mult));
  CHECK(beam.damage_tags == expected.effective_tags);
  CHECK(beam.damage_radius == doctest::Approx(expected.delivery.radius));
}

TEST_CASE("[Unit] DataDrivenExecutor - Execute SelfStatus applies status to owner") {
  TestSetupScope scope;
  CapabilitySwitchGuard guard;
  SkillRegistry &registry = SkillRegistry::Get();
  REQUIRE(LoadExecutorAuxSkills(registry, "exec_selfstatus"));

  entt::registry ecs;
  const entt::entity owner = CreateExecOwner(ecs);

  SkillExecution exec = MakeExec(1109, owner, {100.0f, 50.0f}, 109);
  REQUIRE(DataDrivenSkillExecutor::Execute(ecs, exec));

  const auto *statuses = ecs.try_get<SkillStatusComponent>(owner);
  REQUIRE(statuses != nullptr);
  const auto *inst = statuses->FindById(3001);
  REQUIRE(inst != nullptr);
  CHECK(inst->status_skill_id == 3001u);
  CHECK(inst->caster == owner);
  CHECK(inst->stacks == 3);
  CHECK(inst->max_stacks == 3);
  CHECK(inst->duration == doctest::Approx(5.0f));
  CHECK(inst->remaining == doctest::Approx(5.0f));

  // 空 status_skill_id 且无 restore 字段的 SelfStatus 仍视为已处理。
  SkillExecution empty_exec = MakeExec(1111, owner, {100.0f, 50.0f}, 110);
  CHECK(DataDrivenSkillExecutor::Execute(ecs, empty_exec));
}

TEST_CASE("[Unit] DataDrivenExecutor - Execute Restore restores HP Mana Barrier") {
  TestSetupScope scope;
  CapabilitySwitchGuard guard;
  SkillRegistry &registry = SkillRegistry::Get();
  REQUIRE(LoadExecutorAuxSkills(registry, "exec_restore"));

  entt::registry ecs;
  const entt::entity owner = ecs.create();
  ecs.emplace<Position>(owner, 100.0f, 50.0f);
  CombatStats stats{};
  stats.mana = 30.0f;
  stats.max_mana = 100.0f;
  stats.barrier = 5.0f;
  stats.max_barrier = 12.0f;
  ecs.emplace<CombatStats>(owner, stats);
  ecs.emplace<HealthComponent>(owner, 60.0f, 100.0f);

  SkillExecution exec = MakeExec(1110, owner, {100.0f, 50.0f}, 111);
  REQUIRE(DataDrivenSkillExecutor::Execute(ecs, exec));

  CHECK(ecs.get<HealthComponent>(owner).current == doctest::Approx(80.0f));
  CHECK(ecs.get<HealthComponent>(owner).max == doctest::Approx(100.0f));
  CHECK(ecs.get<CombatStats>(owner).mana == doctest::Approx(45.0f));
  CHECK(ecs.get<CombatStats>(owner).barrier == doctest::Approx(12.0f));
  CHECK(ecs.all_of<BarrierComponent>(owner));
  CHECK(ecs.all_of<StatsDirty>(owner));

  // 再次执行受上限钳制（HP 100、Mana 60、Barrier 12）
  REQUIRE(DataDrivenSkillExecutor::Execute(ecs, exec));
  CHECK(ecs.get<HealthComponent>(owner).current == doctest::Approx(100.0f));
  CHECK(ecs.get<CombatStats>(owner).mana == doctest::Approx(60.0f));
  CHECK(ecs.get<CombatStats>(owner).barrier == doctest::Approx(12.0f));
}

TEST_CASE("[Unit] DataDrivenExecutor - Execute blocks recursion and invalid inputs") {
  TestSetupScope scope;
  CapabilitySwitchGuard guard;
  SkillRegistry &registry = SkillRegistry::Get();
  REQUIRE(LoadExecutorAuxSkills(registry, "exec_guard"));

  entt::registry ecs;
  const entt::entity owner = CreateExecOwner(ecs);

  // 深度 >= 2 立即阻断
  SkillExecution deep = MakeExec(1101, owner, {200.0f, 50.0f}, 1, 2);
  CHECK_FALSE(DataDrivenSkillExecutor::Execute(ecs, deep));
  int strikes = 0;
  for (const entt::entity e : ecs.view<DirectStrikeComponent>()) {
    (void)e;
    ++strikes;
  }
  CHECK(strikes == 0);

  // 深度 1 允许
  SkillExecution shallow = MakeExec(1101, owner, {200.0f, 50.0f}, 2, 1);
  CHECK(DataDrivenSkillExecutor::Execute(ecs, shallow));
  CHECK(ecs.view<DirectStrikeComponent>().begin() !=
        ecs.view<DirectStrikeComponent>().end());

  const entt::entity no_pos_owner = ecs.create();
  ecs.emplace<CombatStats>(no_pos_owner);

  SkillExecution exec = MakeExec(1101, owner, {200.0f, 50.0f}, 3);

  // 越界 / 缺失 / 非 DataDriven 技能
  SkillExecution out_of_range = exec;
  out_of_range.skill_id = 3000;
  CHECK_FALSE(DataDrivenSkillExecutor::Execute(ecs, out_of_range));
  SkillExecution below_range = exec;
  below_range.skill_id = 999;
  CHECK_FALSE(DataDrivenSkillExecutor::Execute(ecs, below_range));
  SkillExecution missing = exec;
  missing.skill_id = 1199;
  CHECK_FALSE(DataDrivenSkillExecutor::Execute(ecs, missing));
  SkillExecution hardcoded = exec;
  hardcoded.skill_id = 1113;
  CHECK_FALSE(DataDrivenSkillExecutor::Execute(ecs, hardcoded));

  // owner 无效 / 缺 Position
  SkillExecution invalid_owner = exec;
  invalid_owner.owner = entt::null;
  CHECK_FALSE(DataDrivenSkillExecutor::Execute(ecs, invalid_owner));
  SkillExecution no_pos = exec;
  no_pos.owner = no_pos_owner;
  CHECK_FALSE(DataDrivenSkillExecutor::Execute(ecs, no_pos));

  // 空 registry 不崩溃
  entt::registry empty;
  SkillExecution empty_exec = MakeExec(1101, entt::null, {0.0f, 0.0f});
  CHECK_FALSE(DataDrivenSkillExecutor::Execute(empty, empty_exec));
}

TEST_CASE("[Unit] DataDrivenExecutor - Execute uses baked cache or stack fallback") {
  TestSetupScope scope;
  CapabilitySwitchGuard guard;
  SkillRegistry &registry = SkillRegistry::Get();
  REQUIRE(LoadExecutorAuxSkills(registry, "exec_cache"));

  // 1) 缓存缺失：栈上 fallback 烘焙成功，不写缓存
  {
    entt::registry ecs;
    const entt::entity owner = CreateExecOwner(ecs);
    SkillExecution exec = MakeExec(1101, owner, {200.0f, 50.0f}, 1);
    REQUIRE(DataDrivenSkillExecutor::Execute(ecs, exec));
    CHECK_FALSE(ecs.all_of<BakedAuxProfileCache>(owner));
    int strikes = 0;
    for (const entt::entity e : ecs.view<DirectStrikeComponent>()) {
      (void)e;
      ++strikes;
    }
    CHECK(strikes == 2);
  }

  // 2) 缓存命中：篡改缓存内容后执行器使用缓存值
  BakedAuxProfile expected1101{};
  {
    entt::registry ecs;
    const entt::entity owner = CreateExecOwner(ecs);
    REQUIRE(SkillSpecializationBaker::BakeDataDriven(ecs, owner, 1101,
                                                     expected1101));
    SkillSystem::RebakeAuxProfiles(ecs, owner, {1101});
    auto *cache = ecs.try_get<BakedAuxProfileCache>(owner);
    REQUIRE(cache != nullptr);
    BakedAuxProfile *cached = nullptr;
    for (size_t i = 0; i < cache->count; ++i) {
      if (cache->profiles[i].skill_id == 1101) {
        cached = &cache->profiles[i];
      }
    }
    REQUIRE(cached != nullptr);
    cached->delivery.radius = 777.0f;
    cached->delivery.duration = 0.5f;
    cached->delivery.count = 1;

    SkillExecution exec = MakeExec(1101, owner, {200.0f, 50.0f}, 2);
    REQUIRE(DataDrivenSkillExecutor::Execute(ecs, exec));
    int tampered = 0;
    for (const entt::entity e : ecs.view<DirectStrikeComponent>()) {
      const auto &ds = ecs.get<DirectStrikeComponent>(e);
      if (std::abs(ds.radius - 777.0f) < 1e-3f) {
        ++tampered;
        CHECK(ds.lifetime == doctest::Approx(0.5f));
      }
    }
    CHECK(tampered == 1);
  }

  // 3) 缓存满 16 槽且未命中该技能：仍回退到栈上烘焙
  {
    std::string cap_json = R"JSON({"schema_version":1,"skills":[)JSON";
    for (uint32_t id = 2300; id < 2316; ++id) {
      if (id != 2300) {
        cap_json += ",";
      }
      cap_json +=
          R"JSON({"id":)JSON" + std::to_string(id) +
          R"JSON(,"name_key":"cap_exec","execution_mode":"DataDriven","delivery":{"kind":"Nova","radius":30}})JSON";
    }
    cap_json += R"JSON(]})JSON";
    TempAuxJson cap_file("exec_cache_cap", cap_json);
    REQUIRE(registry.LoadAuxSkillsFromJson(cap_file.Path()));

    entt::registry ecs;
    const entt::entity owner = CreateExecOwner(ecs);
    std::vector<uint32_t> extras;
    for (uint32_t id = 2315; id >= 2300; --id) {
      extras.push_back(id);
    }
    SkillSystem::RebakeAuxProfiles(ecs, owner, extras);
    const auto *cache = ecs.try_get<BakedAuxProfileCache>(owner);
    REQUIRE(cache != nullptr);
    CHECK(cache->count == BakedAuxProfileCache::kMaxAuxProfiles);
    CHECK(SkillSystem::GetValidBakedAuxProfile(ecs, owner, 1101) == nullptr);

    SkillExecution exec = MakeExec(1101, owner, {200.0f, 50.0f}, 3);
    REQUIRE(DataDrivenSkillExecutor::Execute(ecs, exec));
    int strikes = 0;
    for (const entt::entity e : ecs.view<DirectStrikeComponent>()) {
      const auto &ds = ecs.get<DirectStrikeComponent>(e);
      CHECK(ds.radius == doctest::Approx(expected1101.delivery.radius));
      ++strikes;
    }
    CHECK(strikes == std::max(1, expected1101.delivery.count));
  }
}

TEST_CASE("[Unit] DataDrivenExecutor - UpdateStates routes DataDriven skill") {
  TestSetupScope scope;
  CapabilitySwitchGuard guard;
  SkillFrameworkConfig::SetCapabilitySystemEnabled(true);
  SkillRegistry &registry = SkillRegistry::Get();
  REQUIRE(LoadExecutorAuxSkills(registry, "exec_route"));

  entt::registry ecs;
  const entt::entity owner = CreateExecOwner(ecs);
  BakedAuxProfile expected{};
  REQUIRE(SkillSpecializationBaker::BakeDataDriven(ecs, owner, 1101, expected));

  // 确保无硬编码 cast 回调，路由必须落到数据驱动执行器
  SkillCastFuncGuard cast_guard(1101);
  SkillBehaviorRegistry::RegisterCast(1101, nullptr);

  SkillExecution exec = MakeExec(1101, owner, {200.0f, 50.0f}, 7);
  exec.state = SkillState::Preparing;
  exec.timer = 0.0f;
  ecs.emplace<SkillExecution>(owner, exec);

  SkillSystem::UpdateStates(ecs, 0.1f);

  CHECK(ecs.get<SkillExecution>(owner).state == SkillState::Casting);
  int strikes = 0;
  for (const entt::entity e : ecs.view<DirectStrikeComponent>()) {
    const auto &ds = ecs.get<DirectStrikeComponent>(e);
    CHECK(ds.owner == owner);
    CHECK(ds.skill_id == 1101u);
    ++strikes;
  }
  CHECK(strikes == std::max(1, expected.delivery.count));
}

TEST_CASE("[Unit] DataDrivenExecutor - capability switch off disables routing") {
  TestSetupScope scope;
  CapabilitySwitchGuard guard;
  SkillFrameworkConfig::SetCapabilitySystemEnabled(false);
  SkillRegistry &registry = SkillRegistry::Get();
  REQUIRE(LoadExecutorAuxSkills(registry, "exec_route_off"));

  entt::registry ecs;
  const entt::entity owner = CreateExecOwner(ecs);
  SkillCastFuncGuard cast_guard(1101);
  SkillBehaviorRegistry::RegisterCast(1101, nullptr);

  SkillExecution exec = MakeExec(1101, owner, {200.0f, 50.0f}, 8);
  exec.state = SkillState::Preparing;
  exec.timer = 0.0f;
  ecs.emplace<SkillExecution>(owner, exec);

  // 开关关闭：UpdateStates 不调用执行器，不生成任何投递实体
  SkillSystem::UpdateStates(ecs, 0.1f);

  CHECK(ecs.get<SkillExecution>(owner).state == SkillState::Casting);
  int strikes = 0;
  for (const entt::entity e : ecs.view<DirectStrikeComponent>()) {
    (void)e;
    ++strikes;
  }
  CHECK(strikes == 0);

  // 直接调用执行器同样被开关阻断
  SkillExecution direct = MakeExec(1101, owner, {200.0f, 50.0f}, 9);
  CHECK_FALSE(DataDrivenSkillExecutor::Execute(ecs, direct));
}

TEST_CASE("[Unit] DataDrivenExecutor - UpdateStates keeps behavior registry priority") {
  TestSetupScope scope;
  CapabilitySwitchGuard guard;
  SkillFrameworkConfig::SetCapabilitySystemEnabled(true);
  SkillRegistry &registry = SkillRegistry::Get();
  REQUIRE(LoadExecutorAuxSkills(registry, "exec_route_prio"));

  g_hardcodedCastCount.store(0, std::memory_order_relaxed);
  SkillCastFuncGuard data_guard(1101);
  SkillBehaviorRegistry::RegisterCast(1101, &HardcodedCastCallback);
  SkillCastFuncGuard hard_guard(1113);
  SkillBehaviorRegistry::RegisterCast(1113, &HardcodedCastCallback);

  entt::registry ecs;
  const entt::entity owner = CreateExecOwner(ecs);
  SkillExecution exec = MakeExec(1101, owner, {200.0f, 50.0f}, 10);
  exec.state = SkillState::Preparing;
  exec.timer = 0.0f;
  ecs.emplace<SkillExecution>(owner, exec);
  SkillSystem::UpdateStates(ecs, 0.1f);

  // 数据驱动技能有硬编码回调时优先走回调，不调用执行器
  CHECK(g_hardcodedCastCount.load() == 1);
  int strikes = 0;
  for (const entt::entity e : ecs.view<DirectStrikeComponent>()) {
    (void)e;
    ++strikes;
  }
  CHECK(strikes == 0);

  // 非 DataDriven 硬编码辅助技能仍走 SkillBehaviorRegistry
  const entt::entity hard_owner = CreateExecOwner(ecs);
  SkillExecution hard_exec = MakeExec(1113, hard_owner, {200.0f, 50.0f}, 11);
  hard_exec.state = SkillState::Preparing;
  hard_exec.timer = 0.0f;
  ecs.emplace<SkillExecution>(hard_owner, hard_exec);
  SkillSystem::UpdateStates(ecs, 0.1f);

  CHECK(g_hardcodedCastCount.load() == 2);
  CHECK(ecs.get<SkillExecution>(hard_owner).state == SkillState::Casting);
}

TEST_CASE("[Unit] DataDrivenExecutor - Execute Nova applies ailment via ProjectileSystem") {
  TestSetupScope scope;
  CapabilitySwitchGuard guard;
  systems::AilmentRegistry::Get().ResetForTests();
  REQUIRE(systems::AilmentRegistry::Get().EnsureLoaded());
  SkillRegistry &registry = SkillRegistry::Get();
  REQUIRE(LoadExecutorAuxSkills(registry, "exec_ailment"));

  entt::registry ecs;
  const entt::entity player = ecs.create();
  ecs.emplace<PlayerTag>(player);
  ecs.emplace<Position>(player, 100.0f, 50.0f);
  ecs.emplace<CombatStats>(player);

  const entt::entity enemy = ecs.create();
  ecs.emplace<EnemyTag>(enemy);
  ecs.emplace<Position>(enemy, 130.0f, 50.0f);
  CombatStats enemy_stats{};
  enemy_stats.health = 100000.0f;
  enemy_stats.max_health = 100000.0f;
  ecs.emplace<CombatStats>(enemy, enemy_stats);

  SkillExecution exec = MakeExec(1112, player, {130.0f, 50.0f}, 21);
  REQUIRE(DataDrivenSkillExecutor::Execute(ecs, exec));

  int strike_count = 0;
  for (const entt::entity e : ecs.view<DirectStrikeComponent>()) {
    const auto &ds = ecs.get<DirectStrikeComponent>(e);
    CHECK(ds.ailment_type == 1u);
    CHECK(ds.ailment_stacks == 2);
    CHECK(ds.ailment_duration == doctest::Approx(4.0f));
    ++strike_count;
  }
  CHECK(strike_count == 1);

  systems::SpatialHashGrid grid(128, 128, 32.0f);
  ProjectileSystem::Update(ecs, grid, 0.05f);

  const auto *effects = ecs.try_get<ActiveEffectsComponent>(enemy);
  REQUIRE(effects != nullptr);
  bool found_ignite = false;
  int ignite_stacks = 0;
  for (const auto &effect : effects->effects) {
    const auto mapped = systems::AilmentAdapter::TryMapLegacyBuff(effect);
    if (mapped && *mapped == AilmentType::Ignite) {
      found_ignite = true;
      ignite_stacks = effect.stacks;
    }
  }
  CHECK(found_ignite);
  CHECK(ignite_stacks == 2);
}

} // namespace
} // namespace NoMoreDay
