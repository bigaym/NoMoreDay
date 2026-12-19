#include "game/systems/item/DropSystem.hpp"
#include "core/logging/Logger.hpp"
#include "game/systems/item/LootGridSystem.hpp"
#include "game/foundation/components/TransformComponents.hpp"
#include "game/foundation/components/RenderCommonComponents.hpp"
#include "game/foundation/components/EntityLifecycleComponents.hpp"
#include "game/foundation/components/GameplayCommonComponents.hpp"
#include "game/foundation/components/LabelCacheComponent.hpp"
#include "game/foundation/data/BiomeTypes.hpp"
#include "game/foundation/components/WorldState.hpp"
#include "game/foundation/components/EffectComponent.hpp"
#include "game/foundation/components/EnemyComponent.hpp"
#include "game/foundation/components/ItemComponent.hpp"
#include "game/foundation/components/NemesisComponent.hpp"
#include "game/foundation/components/PlayerState.hpp"
#include "game/foundation/components/Progression.hpp"
#include "game/foundation/components/CombatStats.hpp"
#include "game/foundation/data/TalentData.hpp"
#include "core/math/ThreadSafeRandom.hpp"
#include "game/contracts/CombatEvents.hpp"
#include "game/contracts/impl/CombatEventDispatcher.hpp"
#include "game/foundation/data/SkillScrollRegistry.hpp"
#include "game/systems/item/FragmentDropSystem.hpp"
#include "game/systems/item/InventorySystem.hpp"
#include "game/systems/item/ItemFactory.hpp"
#include "game/systems/item/LootTable.hpp"
#include "game/systems/item/LootFilter.hpp"
#include "game/systems/item/SkillScrollItem.hpp"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <nlohmann/json.hpp>
#include <random>
#include <unordered_map>

namespace NoMoreDay {

static thread_local std::mt19937 g_drop_rng(std::random_device{}());

namespace {
struct MaterialDropBonus {
  uint32_t materialId = 0;
  float chance = 0.0f;
  uint32_t minAmount = 1;
  uint32_t maxAmount = 1;
};

constexpr uint32_t kMaterialIdDimensionMapFragment = 2001u;

struct BiomeLootModifier {
  float dropChanceMultiplier = 1.0f;
  int bonusRolls = 0;
  float magicFindBonus = 0.0f;
  std::vector<MaterialDropBonus> bonusMaterials;
};

const BiomeLootModifier &GetBiomeLootModifier(BiomeID biome) {
  static const BiomeLootModifier kDefault{};
  static const BiomeLootModifier kJadeMine{
      1.08f, 0, 10.0f, {{1002, 0.18f, 1, 2}}};
  static const BiomeLootModifier kMagmaVeins{
      1.05f, 0, 0.0f, {{1001, 0.22f, 1, 2}, {1002, 0.08f, 1, 1}}};
  static const BiomeLootModifier kClockCore{
      1.04f, 0, 5.0f, {{3002, 0.05f, 1, 1}}};
  static const BiomeLootModifier kHolyArena{
      1.06f, 1, 15.0f, {{3001, 0.06f, 1, 1}}};
  static const BiomeLootModifier kAbyssalGap{
      1.03f, 0, 0.0f, {{2002, 0.10f, 1, 1}}};
  static const BiomeLootModifier kCrystalLab{
      1.03f, 0, 5.0f, {{2001, 0.12f, 1, 2}}};

  switch (biome) {
  case BiomeID::JadeMine:
    return kJadeMine;
  case BiomeID::MagmaVeins:
    return kMagmaVeins;
  case BiomeID::ClockCore:
    return kClockCore;
  case BiomeID::HolyArena:
    return kHolyArena;
  case BiomeID::AbyssalGap:
    return kAbyssalGap;
  case BiomeID::CrystalLab:
    return kCrystalLab;
  default:
    return kDefault;
  }
}

BiomeID ResolveCurrentBiome(entt::registry &registry) {
  if (registry.ctx().contains<NoMoreDay::ActiveDimensionalState>()) {
    const auto &state = registry.ctx().get<NoMoreDay::ActiveDimensionalState>();
    if (state.isActive) {
      return state.biome;
    }
  }
  return BiomeID::None;
}

FragmentElement ResolveCurrentFragmentElement(entt::registry &registry) {
  if (!registry.ctx().contains<NoMoreDay::ActiveDimensionalState>()) {
    return FragmentElement::None;
  }
  const auto &state = registry.ctx().get<NoMoreDay::ActiveDimensionalState>();
  if (!state.isActive) {
    return FragmentElement::None;
  }
  return state.resonance.dominantElement;
}

void SpawnBiomeMaterialBonus(entt::registry &registry, const PendingDrop &pending) {
  const auto &modifier = GetBiomeLootModifier(pending.biome);
  if (modifier.bonusMaterials.empty()) {
    return;
  }

  std::uniform_real_distribution<float> chanceDist(0.0f, 1.0f);
  const FragmentElement areaElement = ResolveCurrentFragmentElement(registry);
  for (const auto &bonus : modifier.bonusMaterials) {
    if (chanceDist(g_drop_rng) > bonus.chance) {
      continue;
    }

    std::uniform_int_distribution<uint32_t> amountDist(bonus.minAmount,
                                                        std::max(bonus.minAmount, bonus.maxAmount));
    const uint32_t amount = amountDist(g_drop_rng);

    if (bonus.materialId == kMaterialIdDimensionMapFragment) {
      for (uint32_t i = 0; i < amount; ++i) {
        auto fragment = FragmentDropSystem::CreateRandomFragment(
            registry, std::max(1, pending.areaLevel), pending.magicFind,
            areaElement);
        if (fragment == entt::null) {
          continue;
        }

        registry.emplace_or_replace<Position>(fragment, pending.pos.x,
                                              pending.pos.y);
        registry.emplace<Radius>(fragment, 15.0f);
        registry.emplace<LocalLevelTag>(fragment);
        registry.emplace<LootTag>(fragment);
        registry.emplace_or_replace<LabelCacheComponent>(fragment);
        systems::LootGridSystem::MarkDirty();
      }
      continue;
    }

    auto material = ItemFactory::createMaterial(
        registry, bonus.materialId, static_cast<int>(amount));
    if (material == entt::null) {
      continue;
    }

    registry.emplace_or_replace<Position>(material, pending.pos.x, pending.pos.y);
    registry.emplace<Radius>(material, 15.0f);
    registry.emplace<LocalLevelTag>(material);
    registry.emplace<LootTag>(material);
    registry.emplace<LabelCacheComponent>(material);
    systems::LootGridSystem::MarkDirty();
  }
}

// 传奇词缀的职业掩码: 取击杀者主修职业对应的位, 无星盘或职业未知时返回 0,
// 此时只生成通用传奇词缀, 不会因为缺少组件而中断掉落。
uint64_t ResolveLegendaryClassMask(entt::registry &registry,
                                   entt::entity killer) {
  if (killer == entt::null || !registry.valid(killer)) {
    return 0;
  }
  const auto *astrolabe = registry.try_get<AstrolabeComponent>(killer);
  if (!astrolabe) {
    return 0;
  }
  const int profession = astrolabe->mainProfession;
  if (profession < 0 || profession >= static_cast<int>(ProfessionID::COUNT)) {
    return 0;
  }
  return 1ull << static_cast<uint8_t>(profession);
}

// 传奇装备出口补齐传奇词缀。只在物品品质已确定为传奇时写入,
// 普通/魔法/稀有掉落保持原有词缀; rollLegendaryAffix 自带已有传奇词缀去重。
void ApplyLegendaryAffixForDrop(entt::registry &registry, entt::entity item,
                                entt::entity killer) {
  if (item == entt::null || !registry.valid(item)) {
    return;
  }
  auto *itemComponent = registry.try_get<ItemComponent>(item);
  if (!itemComponent || itemComponent->rarity != Rarity::Legendary) {
    return;
  }
  ItemFactory::rollLegendaryAffix(*itemComponent,
                                  ResolveLegendaryClassMask(registry, killer));
}

} // namespace

// Static member initialization
std::queue<PendingDrop> DropSystem::s_pendingDrops;

void DropSystem::update(entt::registry &registry, int areaLevel) {
  auto view = registry.view<KilledTag, DropTableComponent, Position>();
  const BiomeID currentBiome = ResolveCurrentBiome(registry);
  const auto &biomeModifier = GetBiomeLootModifier(currentBiome);

  // 1. Move killed entities into the pending queue and remove the tags so they
  // don't get processed twice
  for (auto entity : view) {
    const auto &killedTag = view.get<KilledTag>(entity);
    const auto &table = view.get<DropTableComponent>(entity);
    const auto &pos = view.get<Position>(entity);

    PendingDrop pending;
    pending.killer = killedTag.killer;
    pending.pos = {pos.x, pos.y};
    pending.biome = currentBiome;
    pending.poolId = table.poolId;
    pending.tableMinRolls = table.minRolls;
    pending.tableMaxRolls = table.maxRolls;
    pending.dropChance = table.dropChance;
    pending.areaLevel = areaLevel;

    // Snapshot killer's bonuses
    if (registry.valid(killedTag.killer) &&
        registry.all_of<PlayerTag>(killedTag.killer)) {
      if (auto *combat = registry.try_get<CombatStats>(killedTag.killer)) {
        pending.magicFind = combat->magic_find;
        pending.goldBonus = combat->gold_bonus;
      }
    }

    pending.dropChance =
        std::clamp(pending.dropChance * biomeModifier.dropChanceMultiplier, 0.0f,
                   1.0f);
    pending.tableMinRolls =
        std::max(0, pending.tableMinRolls + biomeModifier.bonusRolls);
    pending.tableMaxRolls = std::max(
        pending.tableMinRolls, pending.tableMaxRolls + biomeModifier.bonusRolls);
    pending.magicFind += biomeModifier.magicFindBonus;

    // If victim has extra rarity, we should ideally snapshot it too.
    // For simplicity, we add rarity bonus rolls if it's an elite/boss here.
    if (auto *rarityComp = registry.try_get<EnemyRarityComponent>(entity)) {
      if (rarityComp->rarity == EnemyRarityComponent::ELITE)
        pending.tableMaxRolls += 1;
      else if (rarityComp->rarity == EnemyRarityComponent::BOSS)
        pending.tableMaxRolls += 3;
    }

    s_pendingDrops.push(pending);

    // Remove the DropTableComponent so we don't enqueue it again next frame
    registry.remove<DropTableComponent>(entity);
  }

  // 2. Process a limited number of drops from the queue
  int processedCount = 0;
  while (!s_pendingDrops.empty() && processedCount < MAX_DROPS_PER_FRAME) {
    const auto &pending = s_pendingDrops.front();

    // Find pool
    const LootPool *pool = ItemFactory::getLootPool(pending.poolId);
    if (!pool)
      pool = ItemFactory::getLootPool(0);

    if (pool && !pool->entries.empty()) {
      // Roll on the pool (simplified GenerateDrops logic)
      std::uniform_int_distribution<int> rollDist(pending.tableMinRolls,
                                                  std::max(pending.tableMinRolls, pending.tableMaxRolls));
      int rolls = rollDist(g_drop_rng);

      for (int i = 0; i < rolls; ++i) {
        std::uniform_real_distribution<float> chanceDist(0.0f, 1.0f);
        if (chanceDist(g_drop_rng) > pending.dropChance)
          continue;

        std::uniform_real_distribution<float> weightDist(0.0f,
                                                         pool->totalWeight);
        float roll = weightDist(g_drop_rng);
        float currentWeight = 0.0f;

        for (const auto &entry : pool->entries) {
          currentWeight += entry.weight;
          if (roll <= currentWeight) {
            if (entry.type == LootEntryType::Item) {
              // Create item via factory
              auto item = ItemFactory::createRandomLoot(
                  registry, pending.areaLevel, pending.magicFind);
              // 传奇掉落出口: 品质/词缀已由工厂初始化完成, 此处补传奇词缀
              ApplyLegendaryAffixForDrop(registry, item, pending.killer);
              registry.emplace_or_replace<Position>(item, pending.pos.x,
                                                    pending.pos.y);
              registry.emplace<Radius>(item, 15.0f);
              registry.emplace<LocalLevelTag>(item);
              registry.emplace<LootTag>(item); // Optimization for spatial grid

              // Visual Effect & Filter
              auto effect = registry.create();
              registry.emplace<Position>(effect, pending.pos.x, pending.pos.y);
              VisualEffect vEffect;
              vEffect.type = VisualEffectType::DropPillar;
              vEffect.lifeTime = 0.5f;
              vEffect.color = WHITE;

              if (auto *ic = registry.try_get<ItemComponent>(item)) {
                switch (ic->rarity) {
                case Rarity::Magic:
                  vEffect.color = SKYBLUE;
                  break;
                case Rarity::Rare:
                  vEffect.color = YELLOW;
                  break;
                case Rarity::Legendary:
                  vEffect.color = ORANGE;
                  vEffect.lifeTime = 1.0f;
                  break;
                default:
                  vEffect.color = WHITE;
                  break;
                }

                auto filterAction =
                    LootFilter::evaluate(*ic, pending.areaLevel);
                if (filterAction.type == FilterActionType::HIDE) {
                  registry.emplace<LootFilterResultComponent>(item).visible =
                      false;
                } else if (filterAction.type == FilterActionType::EMPHASIZE) {
                  auto &res = registry.emplace<LootFilterResultComponent>(item);
                  res.color = filterAction.colorOverride.value_or(RED);
                  vEffect.color = res.color;
                }
              }
              registry.emplace<VisualEffect>(effect, vEffect);
              systems::LootGridSystem::MarkDirty();
            } else if (entry.type == LootEntryType::Gold) {
              std::uniform_int_distribution<uint32_t> amountDist(
                  entry.minAmount, std::max(entry.minAmount, entry.maxAmount));
              uint32_t amount = amountDist(g_drop_rng);
              amount =
                  (uint32_t)((float)amount *
                             (1.0f + pending.goldBonus)); // Apply gold bonus
              if (amount > 0) {
                auto gold = registry.create();
                registry.emplace<Position>(gold, pending.pos.x, pending.pos.y);
                registry.emplace<GoldComponent>(gold, amount);
                registry.emplace<ColorComponent>(gold, GOLD);
                registry.emplace<Radius>(gold, 10.0f);
                registry.emplace<LocalLevelTag>(
                    gold); // Ensure gold is cleaned up on scene change
                registry.emplace<LootTag>(gold); // Optimization for spatial grid
                systems::LootGridSystem::MarkDirty();
              }
            }
            break;
          }
        }
      }
    }

    SpawnBiomeMaterialBonus(registry, pending);
    s_pendingDrops.pop();
    processedCount++;
  }

  // 3. 精英/首领学习卷轴：主线程统一生成可拾取卷轴实体。
  ProcessPendingSkillScrollDrops(registry);
}

void DropSystem::GenerateDrops(entt::registry &registry, entt::entity killer,
                               entt::entity victim, int areaLevel) {
  if (!registry.all_of<DropTableComponent, Position>(victim))
    return;

  const auto &table = registry.get<DropTableComponent>(victim);
  const auto &pos = registry.get<Position>(victim);
  const BiomeID currentBiome = ResolveCurrentBiome(registry);
  const auto &biomeModifier = GetBiomeLootModifier(currentBiome);

  // 获取玩家的魔法寻宝率和金币加成
  float mf = 0.0f;
  float goldBonus = 0.0f;
  int dropLevel = areaLevel;
  float dropChance = std::clamp(table.dropChance * biomeModifier.dropChanceMultiplier,
                                0.0f, 1.0f);
  int minRolls = std::max(0, table.minRolls + biomeModifier.bonusRolls);
  int maxRolls = std::max(minRolls, table.maxRolls + biomeModifier.bonusRolls);

  // 1. 获取基础掉落等级 (如果敌人等级更高，则使用敌人等级)
  if (registry.all_of<EnemyStateComponent>(victim)) {
    int enemyLevel = registry.get<EnemyStateComponent>(victim).level;
    if (enemyLevel > dropLevel)
      dropLevel = enemyLevel;
  }

  // 2. 获取玩家加成 (MF, 金币)
  if (registry.valid(killer) && registry.all_of<PlayerTag>(killer)) {
    if (registry.all_of<CombatStats>(killer)) {
      const auto &combat = registry.get<CombatStats>(killer);
      mf = combat.magic_find;
      goldBonus = combat.gold_bonus;
    }
  }
  mf += biomeModifier.magicFindBonus;

  // 3. 稀有度对掉落质量的额外影响
  float rarityMFBoost = 0.0f;
  int extraRolls = 0;
  if (registry.all_of<EnemyRarityComponent>(victim)) {
    auto rarity = registry.get<EnemyRarityComponent>(victim).rarity;
    if (rarity == EnemyRarityComponent::ELITE) {
      rarityMFBoost = 50.0f; // +50 MF
      extraRolls = 1;
    } else if (rarity == EnemyRarityComponent::BOSS) {
      rarityMFBoost = 200.0f; // +200 MF
      extraRolls = 3;
    }
  }

  const LootPool *pool = ItemFactory::getLootPool(table.poolId);
  if (!pool) {
    // 如果未找到特定掉落池，则回退到全局掉落池
    pool = ItemFactory::getLootPool(0);
  }

  if (!pool || pool->entries.empty())
    return;

  // Determine roll count
  std::uniform_int_distribution<int> rollDist(minRolls, maxRolls + extraRolls);
  int rolls = rollDist(g_drop_rng);

  // Apply Dimensional Quantity
  if (registry.ctx().contains<NoMoreDay::ActiveDimensionalState>()) {
      float quantMult = 1.0f + registry.ctx().get<NoMoreDay::ActiveDimensionalState>().calculatedQuantity;
      int oldRolls = rolls;
      rolls = static_cast<int>(rolls * quantMult);
      // Ensure at least 1 roll if original was > 0 and mult > 0? Standard truncation is fine.
      if (oldRolls > 0 && rolls == 0) rolls = 1;
      
      LOG_DEBUG("DropSystem: Quantity Bonus {:.1f}% ({} -> {} rolls)", 
          (quantMult-1.0f)*100.0f, oldRolls, rolls);
  }

  for (int i = 0; i < rolls; ++i) {
    // 检查掉落几率
    std::uniform_real_distribution<float> chanceDist(0.0f, 1.0f);
    if (chanceDist(g_drop_rng) > dropChance)
      continue;

    // Roll on the pool
    std::uniform_real_distribution<float> weightDist(0.0f, pool->totalWeight);
    float roll = weightDist(g_drop_rng);
    float currentWeight = 0.0f;

    for (const auto &entry : pool->entries) {
      currentWeight += entry.weight;
      if (roll <= currentWeight) {
        // 生成掉落物
        if (entry.type == LootEntryType::Item) {
          auto item = ItemFactory::createRandomLoot(registry, dropLevel,
                                                    mf + rarityMFBoost);
          // 传奇掉落出口: 与 update 路径保持一致, 品质判定后补传奇词缀
          ApplyLegendaryAffixForDrop(registry, item, killer);
          registry.emplace_or_replace<Position>(item, pos.x, pos.y);
          registry.emplace<Radius>(item, 15.0f);
          registry.emplace<LocalLevelTag>(item);
          registry.emplace<LootTag>(item); // Optimization for spatial grid

          // Spawn Visual Effect
          auto effect = registry.create();
          registry.emplace<Position>(effect, pos.x, pos.y);
          registry.emplace<LocalLevelTag>(effect);
          VisualEffect vEffect;
          vEffect.type = VisualEffectType::DropPillar;
          vEffect.lifeTime = 0.5f;
          vEffect.startScale = 0.2f;
          vEffect.endScale = 1.0f;
          vEffect.color = WHITE;

          if (registry.all_of<ItemComponent>(item)) {
            const auto &ic = registry.get<ItemComponent>(item);
            switch (ic.rarity) {
            case Rarity::Magic:
              vEffect.color = SKYBLUE;
              break;
            case Rarity::Rare:
              vEffect.color = YELLOW;
              break;
            case Rarity::Legendary:
              vEffect.color = ORANGE;
              vEffect.lifeTime = 1.0f;
              vEffect.endScale = 1.5f;
              break;
            default:
              vEffect.color = WHITE;
              break;
            }
          }
          registry.emplace<VisualEffect>(effect, vEffect);
          registry.emplace<LabelCacheComponent>(item); // Pre-attach for rendering
          systems::LootGridSystem::MarkDirty();

          // Apply Loot Filter
          if (registry.all_of<ItemComponent>(item)) {
            const auto &itemComp = registry.get<ItemComponent>(item);
            auto action = LootFilter::evaluate(itemComp, dropLevel);

            auto &result = registry.emplace<LootFilterResultComponent>(item);

            if (action.type == FilterActionType::HIDE) {
              result.visible = false;
            } else if (action.type == FilterActionType::EMPHASIZE) {
              if (action.colorOverride.has_value()) {
                result.color = action.colorOverride.value();
              } else {
                result.color = RED;
              }
              result.scale = action.scale;
              result.showOnMinimap = action.minimapIcon;

              // 过滤器高亮时，特效颜色也跟随
              registry.get<VisualEffect>(effect).color = result.color;
              registry.get<VisualEffect>(effect).lifeTime = 1.2f; // 更持久
            }
          }

          LOG_DEBUG("DropSystem: Dropped item level {} at ({}, {})", dropLevel,
                    pos.x, pos.y);
        } else if (entry.type == LootEntryType::Gold) {
          std::uniform_int_distribution<uint32_t> amountDist(entry.minAmount,
                                                             entry.maxAmount);
          uint32_t amount = amountDist(g_drop_rng); // 随机金币数量
          amount =
              (uint32_t)((float)amount * (1.0f + goldBonus)); // 应用金币加成

          if (amount > 0) {
            auto gold = registry.create();
            registry.emplace<Position>(gold, pos.x, pos.y);
            registry.emplace<GoldComponent>(gold, amount);
            registry.emplace<ColorComponent>(gold, GOLD);
            registry.emplace<Radius>(gold, 10.0f);
            registry.emplace<LocalLevelTag>(
                gold); // Ensure gold is cleaned up on scene change
            registry.emplace<LootTag>(gold); // Optimization for spatial grid
            registry.emplace<LabelCacheComponent>(gold); // Pre-attach for rendering
            systems::LootGridSystem::MarkDirty();

            // Spawn Gold Effect
            auto effect = registry.create();
            registry.emplace<Position>(effect, pos.x, pos.y);
            VisualEffect vEffect;
            vEffect.type = VisualEffectType::GoldSparkle;
            vEffect.lifeTime = 0.4f;
            vEffect.color = GOLD;
            registry.emplace<VisualEffect>(effect, vEffect);

            LOG_DEBUG("DropSystem: Dropped {} gold at ({}, {})", amount, pos.x,
                      pos.y);
          }
        }
        break;
      }
    }

    // 4. 特殊掉落：Nemesis 金币掉落
    if (auto *nemesis = registry.try_get<NemesisComponent>(victim)) {
      if (nemesis->gold_value > 0) {
        uint32_t amount =
            (uint32_t)((float)nemesis->gold_value * (1.0f + goldBonus));
        auto gold = registry.create();
        registry.emplace<Position>(gold, pos.x, pos.y);
        registry.emplace<GoldComponent>(gold, amount);
        registry.emplace<LocalLevelTag>(gold);
        registry.emplace<LootTag>(gold); // Optimization for spatial grid
        registry.emplace<LabelCacheComponent>(gold); // Pre-attach for rendering
        systems::LootGridSystem::MarkDirty();

        // Spawn Gold Effect
        auto effect = registry.create();
        registry.emplace<Position>(effect, pos.x, pos.y);
        VisualEffect vEffect;
        vEffect.type = VisualEffectType::GoldSparkle;
        vEffect.lifeTime = 0.8f; // 更持久的闪烁
        vEffect.color = GOLD;
        vEffect.endScale = 2.0f;
        registry.emplace<VisualEffect>(effect, vEffect);

        LOG_INFO("DropSystem: Nemesis dropped bonus {} gold", amount);
      }
    }
  }

  PendingDrop pending{};
  pending.pos = {pos.x, pos.y};
  pending.biome = currentBiome;
  pending.areaLevel = dropLevel;
  pending.magicFind = mf + rarityMFBoost;
  SpawnBiomeMaterialBonus(registry, pending);
}

namespace {

// --- 精英/首领学习卷轴掉落（数据驱动，不在此处写死概率与权重） ---
struct ScrollTierWeight {
  data::SkillScrollTier tier = data::SkillScrollTier::BasicProjectile;
  int weight = 0;
};

struct SkillScrollDropConfig {
  float eliteChance = 0.0f;
  float bossChance = 0.0f;
  int pityElite = 0;
  int pityBoss = 0;
  std::vector<ScrollTierWeight> tierWeights;
};

struct ScrollPityState {
  int eliteMisses = 0;
  int bossMisses = 0;
};

std::mutex g_scroll_drop_mutex;
std::queue<PendingSkillScrollDrop> g_scroll_drop_queue;
std::unordered_map<uint32_t, ScrollPityState> g_scroll_pity;
SkillScrollDropConfig g_scroll_config;
bool g_scroll_config_loaded = false;
bool g_scroll_initialized = false;
uint32_t g_scroll_kill_handler_id = 0;
std::function<double()> g_scroll_test_rng;
bool g_scroll_has_chance_override = false;
float g_scroll_elite_chance_override = 0.0f;
float g_scroll_boss_chance_override = 0.0f;
bool g_scroll_has_pity_override = false;
int g_scroll_elite_pity_override = 0;
int g_scroll_boss_pity_override = 0;
uint32_t g_scroll_last_spawned_id = 0;
uint32_t g_scroll_spawn_sequence = 0;

bool ParseScrollTier(std::string_view text, data::SkillScrollTier &out) {
  if (text == "basic_projectile") {
    out = data::SkillScrollTier::BasicProjectile;
    return true;
  }
  if (text == "chain_area") {
    out = data::SkillScrollTier::ChainArea;
    return true;
  }
  if (text == "channel_skyfall") {
    out = data::SkillScrollTier::ChannelSkyfall;
    return true;
  }
  return false;
}

double RollScroll01(const std::function<double()> &rng) {
  double value = rng ? rng() : utils::ThreadSafeRandom::GetFloat01();
  if (!std::isfinite(value)) {
    return 0.0;
  }
  return std::clamp(value, 0.0, 0.999999);
}

// 调用方需持有 g_scroll_drop_mutex。
const data::SkillScrollData *ChooseSkillScrollLocked(
    const std::function<double()> &rng) {
  const auto &scrolls = data::SkillScrollRegistry::Get().GetAllScrolls();
  if (scrolls.empty()) {
    return nullptr;
  }

  int totalWeight = 0;
  for (const auto &entry : g_scroll_config.tierWeights) {
    totalWeight += entry.weight;
  }
  if (totalWeight <= 0) {
    return nullptr;
  }

  int pick = static_cast<int>(RollScroll01(rng) *
                              static_cast<double>(totalWeight));
  data::SkillScrollTier tier = data::SkillScrollTier::BasicProjectile;
  for (const auto &entry : g_scroll_config.tierWeights) {
    if (pick < entry.weight) {
      tier = entry.tier;
      break;
    }
    pick -= entry.weight;
  }

  std::vector<const data::SkillScrollData *> candidates;
  for (const auto &scroll : scrolls) {
    if (scroll.tier == tier) {
      candidates.push_back(&scroll);
    }
  }
  if (candidates.empty()) {
    return nullptr;
  }
  const size_t index = std::min<size_t>(
      static_cast<size_t>(RollScroll01(rng) *
                          static_cast<double>(candidates.size())),
      candidates.size() - 1);
  return candidates[index];
}

} // namespace

void DropSystem::Init() {
  if (!LoadSkillScrollDropConfig("assets/data/skill_scroll_drops.json")) {
    LOG_ERROR("DropSystem: failed to load assets/data/skill_scroll_drops.json");
  }
  if (g_scroll_initialized) {
    return;
  }

  {
    std::lock_guard<std::mutex> lock(g_scroll_drop_mutex);
    g_scroll_pity.clear();
    std::queue<PendingSkillScrollDrop> empty;
    g_scroll_drop_queue.swap(empty);
  }

  g_scroll_kill_handler_id = CombatEventDispatcher::Register(
      CombatEventType::OnKill,
      [](entt::registry &registry, const CombatEvent &evt) {
        DropSystem::OnEnemyKilled(registry, evt.source, evt.target);
      },
      45);
  g_scroll_initialized = true;
  LOG_INFO("DropSystem: skill scroll drops initialized");
}

void DropSystem::Shutdown() {
  if (!g_scroll_initialized) {
    return;
  }
  if (g_scroll_kill_handler_id != 0) {
    CombatEventDispatcher::Unregister(CombatEventType::OnKill,
                                      g_scroll_kill_handler_id);
    g_scroll_kill_handler_id = 0;
  }
  {
    std::lock_guard<std::mutex> lock(g_scroll_drop_mutex);
    g_scroll_pity.clear();
    std::queue<PendingSkillScrollDrop> empty;
    g_scroll_drop_queue.swap(empty);
  }
  g_scroll_initialized = false;
  LOG_INFO("DropSystem: skill scroll drops shutdown");
}

bool DropSystem::LoadSkillScrollDropConfig(const std::string &path) {
  std::ifstream file(path);
  if (!file.is_open()) {
    return false;
  }

  nlohmann::json json;
  try {
    file >> json;
  } catch (const std::exception &e) {
    LOG_ERROR("DropSystem: scroll drop config parse error: {}", e.what());
    return false;
  }
  if (!json.is_object() || json.value("schema_version", 0) != 1) {
    return false;
  }

  SkillScrollDropConfig candidate;
  candidate.eliteChance = json.value("elite_chance", -1.0f);
  candidate.bossChance = json.value("boss_chance", -1.0f);
  candidate.pityElite = json.value("pity_elite", -1);
  candidate.pityBoss = json.value("pity_boss", -1);
  if (candidate.eliteChance < 0.0f || candidate.eliteChance > 1.0f ||
      candidate.bossChance < 0.0f || candidate.bossChance > 1.0f ||
      candidate.pityElite < 0 || candidate.pityBoss < 0) {
    return false;
  }
  if (!json.contains("tier_weights") || !json["tier_weights"].is_array() ||
      json["tier_weights"].empty()) {
    return false;
  }
  for (const auto &entry : json["tier_weights"]) {
    if (!entry.is_object()) {
      return false;
    }
    ScrollTierWeight weight;
    if (!ParseScrollTier(entry.value("tier", std::string{}), weight.tier)) {
      return false;
    }
    weight.weight = entry.value("weight", 0);
    if (weight.weight <= 0) {
      return false;
    }
    candidate.tierWeights.push_back(weight);
  }

  {
    std::lock_guard<std::mutex> lock(g_scroll_drop_mutex);
    g_scroll_config = std::move(candidate);
    g_scroll_config_loaded = true;
  }
  return true;
}

void DropSystem::OnEnemyKilled(entt::registry &registry, entt::entity killer,
                               entt::entity victim) {
  if (!g_scroll_config_loaded || !registry.valid(victim)) {
    return;
  }
  const auto *rarity = registry.try_get<EnemyRarityComponent>(victim);
  if (rarity == nullptr) {
    return;
  }
  const bool boss = rarity->rarity == EnemyRarityComponent::BOSS;
  const bool elite = rarity->rarity == EnemyRarityComponent::ELITE;
  if (!boss && !elite) {
    return;
  }
  if (!registry.valid(killer) || !registry.all_of<PlayerTag>(killer)) {
    return;
  }
  const auto *position = registry.try_get<Position>(victim);
  if (position == nullptr) {
    return;
  }

  std::function<double()> rng;
  {
    std::lock_guard<std::mutex> lock(g_scroll_drop_mutex);
    rng = g_scroll_test_rng;
  }
  const double roll = RollScroll01(rng);
  const uint32_t playerKey = entt::to_integral(killer);

  std::lock_guard<std::mutex> lock(g_scroll_drop_mutex);
  const float chance =
      boss ? (g_scroll_has_chance_override ? g_scroll_boss_chance_override
                                           : g_scroll_config.bossChance)
           : (g_scroll_has_chance_override ? g_scroll_elite_chance_override
                                           : g_scroll_config.eliteChance);
  const int pityLimit =
      boss ? (g_scroll_has_pity_override ? g_scroll_boss_pity_override
                                         : g_scroll_config.pityBoss)
           : (g_scroll_has_pity_override ? g_scroll_elite_pity_override
                                         : g_scroll_config.pityElite);

  ScrollPityState &pity = g_scroll_pity[playerKey];
  int &misses = boss ? pity.bossMisses : pity.eliteMisses;
  const bool guaranteed = pityLimit > 0 && misses >= pityLimit;
  if (!guaranteed && roll >= static_cast<double>(chance)) {
    ++misses;
    return;
  }

  const data::SkillScrollData *scroll = ChooseSkillScrollLocked(rng);
  if (scroll == nullptr) {
    return;
  }

  PendingSkillScrollDrop request;
  request.player = killer;
  request.scrollId = scroll->id;
  request.pos = {position->x, position->y};
  request.boss = boss;
  request.previousMisses = misses;
  g_scroll_drop_queue.push(request);
  misses = 0;
}

void DropSystem::ProcessPendingSkillScrollDrops(entt::registry &registry) {
  std::queue<PendingSkillScrollDrop> pending;
  {
    std::lock_guard<std::mutex> lock(g_scroll_drop_mutex);
    g_scroll_drop_queue.swap(pending);
  }

  static constexpr float kOffsets[4][2] = {
      {0.0f, 0.0f}, {18.0f, 8.0f}, {-16.0f, 12.0f}, {10.0f, -18.0f}};

  while (!pending.empty()) {
    const PendingSkillScrollDrop request = pending.front();
    pending.pop();

    const auto *scroll =
        data::SkillScrollRegistry::Get().GetScrollById(request.scrollId);
    if (scroll == nullptr) {
      continue;
    }
    const auto &offset = kOffsets[g_scroll_spawn_sequence++ % 4];
    const entt::entity item = InventorySystem::createItem(
        registry, MakeSkillScrollItemComponent(*scroll),
        request.pos.x + offset[0], request.pos.y + offset[1]);
    if (item == entt::null) {
      // 只有确实生成卷轴才清零：生成失败时退回保底计数。
      std::lock_guard<std::mutex> lock(g_scroll_drop_mutex);
      ScrollPityState &pity = g_scroll_pity[entt::to_integral(request.player)];
      int &misses = request.boss ? pity.bossMisses : pity.eliteMisses;
      if (misses == 0) {
        misses = request.previousMisses + 1;
      }
      continue;
    }

    registry.emplace_or_replace<LootTag>(item);
    registry.emplace_or_replace<Radius>(item, 15.0f);
    registry.emplace_or_replace<LocalLevelTag>(item);
    systems::LootGridSystem::MarkDirty();
    g_scroll_last_spawned_id = request.scrollId;
  }
}

void DropSystem::ResetPityForTests() {
  std::lock_guard<std::mutex> lock(g_scroll_drop_mutex);
  g_scroll_pity.clear();
}

void DropSystem::SetRngForTests(std::function<double()> rng) {
  std::lock_guard<std::mutex> lock(g_scroll_drop_mutex);
  g_scroll_test_rng = std::move(rng);
}

void DropSystem::SetDropChancesForTests(float eliteChance, float bossChance) {
  std::lock_guard<std::mutex> lock(g_scroll_drop_mutex);
  g_scroll_has_chance_override = true;
  g_scroll_elite_chance_override = std::clamp(eliteChance, 0.0f, 1.0f);
  g_scroll_boss_chance_override = std::clamp(bossChance, 0.0f, 1.0f);
}

void DropSystem::SetPityForTests(int elitePity, int bossPity) {
  std::lock_guard<std::mutex> lock(g_scroll_drop_mutex);
  g_scroll_has_pity_override = true;
  g_scroll_elite_pity_override = std::max(0, elitePity);
  g_scroll_boss_pity_override = std::max(0, bossPity);
}

void DropSystem::ClearTestOverrides() {
  std::lock_guard<std::mutex> lock(g_scroll_drop_mutex);
  g_scroll_test_rng = nullptr;
  g_scroll_has_chance_override = false;
  g_scroll_has_pity_override = false;
  g_scroll_elite_chance_override = 0.0f;
  g_scroll_boss_chance_override = 0.0f;
  g_scroll_elite_pity_override = 0;
  g_scroll_boss_pity_override = 0;
}

int DropSystem::GetPityMissesForTests(entt::entity player, bool boss) {
  std::lock_guard<std::mutex> lock(g_scroll_drop_mutex);
  const auto it = g_scroll_pity.find(entt::to_integral(player));
  if (it == g_scroll_pity.end()) {
    return 0;
  }
  return boss ? it->second.bossMisses : it->second.eliteMisses;
}

uint32_t DropSystem::GetLastSpawnedScrollIdForTests() {
  return g_scroll_last_spawned_id;
}

} // namespace NoMoreDay
