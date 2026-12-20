#include "TestCommon.hpp"
#include "game/contracts/impl/CombatEventDispatcher.hpp"
#include "game/contracts/impl/StatsSystem.hpp"
#include "game/foundation/components/AIComponent.hpp"
#include "game/foundation/components/CombatStats.hpp"
#include "game/foundation/components/EndgameModifiers.hpp"
#include "game/foundation/components/EnemyComponent.hpp"
#include "game/foundation/components/EntityLifecycleComponents.hpp"
#include "game/foundation/components/EquipmentComponent.hpp"
#include "game/foundation/components/FactionComponent.hpp"
#include "game/foundation/components/GameplayCommonComponents.hpp"
#include "game/foundation/components/HeirloomComponent.hpp"
#include "game/foundation/components/InventoryComponent.hpp"
#include "game/foundation/components/ItemComponent.hpp"
#include "game/foundation/components/PlayerState.hpp"
#include "game/foundation/components/TransformComponents.hpp"
#include "game/foundation/components/WorldState.hpp"
#include "game/foundation/data/NemesisDataStore.hpp"
#include "game/systems/combat/EndgameModifierContract.hpp"
#include "game/systems/combat/XPAwardingSystem.hpp"
#include "game/systems/item/DropSystem.hpp"
#include "game/systems/item/InventorySystem.hpp"
#include "game/systems/item/ItemFactory.hpp"
#include "game/systems/item/storage/ItemTemplateRegistry.hpp"
#include "game/systems/nemesis/FactionAggroSystem.hpp"
#include "game/application/ui/GameUiHost.hpp"
#include "game/application/states/AchievementSystem.hpp"
#include "game/systems/world/CorruptionSystem.hpp"
#include "game/foundation/components/HeirloomScaling.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <new>
#include <string_view>
#include <vector>

#if defined(_MSC_VER)
#include <malloc.h>
#endif

namespace {

// 仅在性能测试可执行文件内启用线程局部堆分配计数，默认关闭零语义侵入。
thread_local bool g_trackHeapAllocs = false;
thread_local std::size_t g_heapAllocCount = 0;

void RecordAlloc() noexcept {
  if (g_trackHeapAllocs) {
    ++g_heapAllocCount;
  }
}

void *AllocUnaligned(std::size_t size) {
  RecordAlloc();
  if (size == 0) {
    size = 1;
  }
  return std::malloc(size);
}

void FreeUnaligned(void *ptr) noexcept { std::free(ptr); }

void *AllocAligned(std::size_t size, std::size_t alignment) {
  RecordAlloc();
  if (size == 0) {
    size = 1;
  }
#if defined(_MSC_VER)
  return _aligned_malloc(size, alignment);
#else
  void *ptr = nullptr;
  if (posix_memalign(&ptr, alignment, size) != 0) {
    return nullptr;
  }
  return ptr;
#endif
}

void FreeAligned(void *ptr) noexcept {
#if defined(_MSC_VER)
  _aligned_free(ptr);
#else
  std::free(ptr);
#endif
}

struct HeapAllocScope {
  HeapAllocScope() noexcept {
    g_heapAllocCount = 0;
    g_trackHeapAllocs = true;
  }
  ~HeapAllocScope() noexcept { g_trackHeapAllocs = false; }
  [[nodiscard]] std::size_t count() const noexcept { return g_heapAllocCount; }
};

struct FrameStats {
  double meanMs = 0.0;
  double p95Ms = 0.0;
  double p99Ms = 0.0;
};

FrameStats ComputeStats(std::vector<double> samples) {
  std::sort(samples.begin(), samples.end());
  double sum = 0.0;
  for (double s : samples) {
    sum += s;
  }
  const std::size_t n = samples.size();
  const auto idx = [n](double q) -> std::size_t {
    const std::size_t i = static_cast<std::size_t>(q * static_cast<double>(n - 1));
    return std::min(i, n - 1);
  };
  return FrameStats{sum / static_cast<double>(n), samples[idx(0.95)],
                    samples[idx(0.99)]};
}

double MedianOf3(double a, double b, double c) {
  std::array<double, 3> vals{a, b, c};
  std::sort(vals.begin(), vals.end());
  return vals[1];
}

} // namespace

// 全局 new/delete 计数钩子（仅链接进 NoMoreDayTests_Perf，不影响生产二进制）。
void *operator new(std::size_t size) {
  if (void *ptr = AllocUnaligned(size)) {
    return ptr;
  }
  throw std::bad_alloc();
}
void *operator new[](std::size_t size) {
  if (void *ptr = AllocUnaligned(size)) {
    return ptr;
  }
  throw std::bad_alloc();
}
void *operator new(std::size_t size, const std::nothrow_t &) noexcept {
  return AllocUnaligned(size);
}
void *operator new[](std::size_t size, const std::nothrow_t &) noexcept {
  return AllocUnaligned(size);
}
void *operator new(std::size_t size, std::align_val_t align) {
  if (void *ptr = AllocAligned(size, static_cast<std::size_t>(align))) {
    return ptr;
  }
  throw std::bad_alloc();
}
void *operator new[](std::size_t size, std::align_val_t align) {
  if (void *ptr = AllocAligned(size, static_cast<std::size_t>(align))) {
    return ptr;
  }
  throw std::bad_alloc();
}
void *operator new(std::size_t size, std::align_val_t align,
                   const std::nothrow_t &) noexcept {
  return AllocAligned(size, static_cast<std::size_t>(align));
}
void *operator new[](std::size_t size, std::align_val_t align,
                   const std::nothrow_t &) noexcept {
  return AllocAligned(size, static_cast<std::size_t>(align));
}
void operator delete(void *ptr) noexcept { FreeUnaligned(ptr); }
void operator delete[](void *ptr) noexcept { FreeUnaligned(ptr); }
void operator delete(void *ptr, std::size_t) noexcept { FreeUnaligned(ptr); }
void operator delete[](void *ptr, std::size_t) noexcept { FreeUnaligned(ptr); }
void operator delete(void *ptr, const std::nothrow_t &) noexcept {
  FreeUnaligned(ptr);
}
void operator delete[](void *ptr, const std::nothrow_t &) noexcept {
  FreeUnaligned(ptr);
}
void operator delete(void *ptr, std::align_val_t) noexcept { FreeAligned(ptr); }
void operator delete[](void *ptr, std::align_val_t) noexcept {
  FreeAligned(ptr);
}
void operator delete(void *ptr, std::size_t, std::align_val_t) noexcept {
  FreeAligned(ptr);
}
void operator delete[](void *ptr, std::size_t, std::align_val_t) noexcept {
  FreeAligned(ptr);
}
void operator delete(void *ptr, std::align_val_t,
                     const std::nothrow_t &) noexcept {
  FreeAligned(ptr);
}
void operator delete[](void *ptr, std::align_val_t,
                       const std::nothrow_t &) noexcept {
  FreeAligned(ptr);
}

namespace NoMoreDay {

TEST_CASE("[Performance] GameLoopClosure - 200 enemies 3600 frames baseline") {
  TestSetupScope scope;
  REQUIRE(systems::EndgameModifierRegistry::Get().EnsureLoaded());

  // 确认全局分配钩子生效（避免编译器优化掉直接用 volatile 指针）。
  {
    HeapAllocScope probe;
    int *volatile p = new int(42);
    REQUIRE(probe.count() >= 1);
    delete p;
  }

  constexpr int kEnemyCount = 200;
  constexpr int kWarmupFrames = 180;
  constexpr int kMeasureFrames = 3600;
  constexpr int kRuns = 3;

  std::array<FrameStats, kRuns> runStats{};
  for (int run = 0; run < kRuns; ++run) {
    entt::registry registry;
    auto player = registry.create();
    registry.emplace<PlayerTag>(player);
    registry.emplace<CombatStats>(player);
    registry.emplace<PlayerStats>(player);
    registry.emplace<PlayerLevel>(player, 30);
    registry.emplace<Position>(player, 0.0f, 0.0f);
    registry.emplace<EndgameModifierRuntimeComponent>(player);

    std::vector<entt::entity> enemies;
    enemies.reserve(kEnemyCount);
    for (int i = 0; i < kEnemyCount; ++i) {
      auto e = registry.create();
      registry.emplace<EnemyTag>(e);
      auto &esc = registry.emplace<EnemyStateComponent>(
          e, EnemyRace::UNDEAD, EnemyArchetype::FODDER);
      esc.level = 20 + (i % 10);
      registry.emplace<EnemyRarityComponent>(
          e, (i % 20 == 0) ? EnemyRarityComponent::ELITE
                           : EnemyRarityComponent::NORMAL);
      registry.emplace<CombatStats>(e);
      registry.emplace<HealthComponent>(e, 1000.0f, 1000.0f);
      registry.emplace<Position>(e, static_cast<float>(i * 10), 0.0f);
      registry.emplace<Velocity>(e, 0.0f, 0.0f);
      registry.emplace<Radius>(e, 16.0f);
      registry.emplace<FactionComponent>(e, FactionType::Undead);
      registry.emplace<DropTableComponent>(e, 0, 0.25f, 1, 1);
      registry.emplace<EndgameModifierRuntimeComponent>(e);
      registry.emplace<StatsDirty>(e);
      enemies.push_back(e);
    }

    // 首次建表预热，确保 EnTT 存储池和属性管线已初始化。
    StatsSystem::update(registry);

    auto runFrame = [&](int frameIdx) {
      // 每帧模拟 10% 敌人（20 个）触发属性重算，加上 200 次终局合同解析与空掉落/经验轮询。
      const int start = (frameIdx * 20) % kEnemyCount;
      for (int k = 0; k < 20; ++k) {
        registry.emplace_or_replace<StatsDirty>(enemies[(start + k) % kEnemyCount]);
      }
      StatsSystem::update(registry);
      volatile float sink = 0.0f;
      for (int k = 0; k < kEnemyCount; ++k) {
        const auto res = systems::EndgameModifierRegistry::Get().ResolveForEntities(
            registry, enemies[k], player);
        sink += res.aggregate.outgoing_damage_more;
      }
      DropSystem::update(registry);
      XPAwardingSystem::update(registry);
    };

    for (int f = 0; f < kWarmupFrames; ++f) {
      runFrame(f);
    }

    std::vector<double> frameMs;
    frameMs.reserve(kMeasureFrames);
    for (int f = 0; f < kMeasureFrames; ++f) {
      const auto t0 = std::chrono::steady_clock::now();
      runFrame(f);
      const auto t1 = std::chrono::steady_clock::now();
      frameMs.push_back(
          std::chrono::duration<double, std::milli>(t1 - t0).count());
    }

    runStats[run] = ComputeStats(std::move(frameMs));
    std::cout << "[GameLoopClosure][Baseline] run=" << (run + 1)
              << " mean_ms=" << runStats[run].meanMs
              << " p95_ms=" << runStats[run].p95Ms
              << " p99_ms=" << runStats[run].p99Ms << std::endl;
  }

  const double medMean =
      MedianOf3(runStats[0].meanMs, runStats[1].meanMs, runStats[2].meanMs);
  const double medP95 =
      MedianOf3(runStats[0].p95Ms, runStats[1].p95Ms, runStats[2].p95Ms);
  const double medP99 =
      MedianOf3(runStats[0].p99Ms, runStats[1].p99Ms, runStats[2].p99Ms);
  std::cout << "[GameLoopClosure][Baseline] median mean_ms=" << medMean
            << " p95_ms=" << medP95 << " p99_ms=" << medP99 << std::endl;

  // D-4 第一层：绝对 P95/P99 天花板（无头确定性场景，防灾难性退化）。
  CHECK(medP95 <= 4.0);
  CHECK(medP99 <= 6.0);

  // D-4 第二层：相对 W1-T0 同机基线（docs/dev-log.md 记录的改动前 3 次中位数）：
  // 平均帧耗不得超过基线 +10%，P99 不得超过基线 +15%。
  constexpr double kBaselineMeanMs = 0.0399137;
  constexpr double kBaselineP99Ms = 0.0714;
  std::cout << "[GameLoopClosure][Baseline] relative mean_ratio="
            << (medMean / kBaselineMeanMs)
            << " p99_ratio=" << (medP99 / kBaselineP99Ms) << std::endl;
  CHECK(medMean <= kBaselineMeanMs * 1.10);
  CHECK(medP99 <= kBaselineP99Ms * 1.15);
}

TEST_CASE("[Performance] GameLoopClosure - Hot path zero heap allocations") {
  TestSetupScope scope;
  REQUIRE(systems::EndgameModifierRegistry::Get().EnsureLoaded());
  DropSystem::ClearPendingDropsForTests();
  DropSystem::Init();
  CorruptionSystem::Get().reset();
  NemesisDataStore::Get().Reset();
  FactionAggroSystem::Shutdown();
  FactionAggroSystem::Init();

  entt::registry registry;
  NightmareRuntimeSnapshot snap;
  snap.isActive = true;
  snap.currentFloor = 12;
  snap.corruption = 55;
  snap.statMultiplier = 1.8f;
  snap.healthMultiplier = 2.4f;
  snap.dropRateBonus = 0.25f;
  snap.xpMultiplier = 1.6f;
  registry.ctx().emplace<NightmareRuntimeSnapshot>(snap);

  auto player = registry.create();
  registry.emplace<PlayerTag>(player);
  registry.emplace<CombatStats>(player);
  registry.emplace<PlayerStats>(player);
  registry.emplace<PlayerLevel>(player, 30);
  registry.emplace<Position>(player, 0.0f, 0.0f);
  registry.emplace<PlayerFactionAggro>(player);
  registry.emplace<EndgameModifierRuntimeComponent>(player);

  auto enemy = registry.create();
  registry.emplace<EnemyTag>(enemy);
  auto &esc = registry.emplace<EnemyStateComponent>(enemy, EnemyRace::UNDEAD,
                                                    EnemyArchetype::FODDER);
  esc.level = 25;
  registry.emplace<EnemyRarityComponent>(enemy, EnemyRarityComponent::ELITE);
  registry.emplace<FactionComponent>(enemy, FactionType::Undead);
  registry.emplace<CombatStats>(enemy);
  registry.emplace<HealthComponent>(enemy, 500.0f, 500.0f);
  registry.emplace<Position>(enemy, 10.0f, 10.0f);
  registry.emplace<Velocity>(enemy, 0.0f, 0.0f);
  registry.emplace<Radius>(enemy, 16.0f);
  auto &mods = registry.emplace<EndgameModifierRuntimeComponent>(enemy);
  (void)mods.AddOutgoing(EndgameModifierIds::ExtraDamage);
  (void)mods.AddIncoming(EndgameModifierIds::EnduringWard);
  registry.emplace<StatsDirty>(enemy);

  // 预热 EnTT 存储池（含掉落相关组件池）、DropSystem 静态状态与 DPS 窗口。
  StatsSystem::update(registry);
  {
    auto warmupDrop = registry.create();
    registry.emplace<EnemyTag>(warmupDrop);
    registry.emplace<Position>(warmupDrop, 0.0f, 0.0f);
    registry.emplace<KilledTag>(warmupDrop);
    registry.emplace<DropTableComponent>(warmupDrop, 0u, 0.0f, 0, 0);
    DropSystem::update(registry, 25);
    registry.destroy(warmupDrop);
  }
  CorruptionSystem::Get().startRun(1);
  CorruptionSystem::Get().recordDamageSample(100.0f);
  CorruptionSystem::Get().advanceDpsWindow(0.25f);

  // 1) 梦魇敌方属性重算：零堆分配
  registry.emplace_or_replace<StatsDirty>(enemy);
  {
    HeapAllocScope alloc;
    StatsSystem::update(registry);
    CHECK(alloc.count() == 0);
  }

  // 2) 终局合同解析：零堆分配
  volatile float sink = 0.0f;
  {
    HeapAllocScope alloc;
    const auto res = systems::EndgameModifierRegistry::Get().ResolveForEntities(
        registry, enemy, player);
    sink += res.aggregate.outgoing_damage_more;
    CHECK(alloc.count() == 0);
  }

  // 3) DropSystem 固定环形队列入队与空队列处理（切回 NORMAL 使 minRolls=maxRolls=0，隔离实体创建与名称字符串）
  registry.get<EnemyRarityComponent>(enemy).rarity = EnemyRarityComponent::NORMAL;
  registry.emplace<KilledTag>(enemy);
  registry.emplace<DropTableComponent>(enemy, 0u, 0.0f, 0, 0);
  {
    HeapAllocScope alloc;
    DropSystem::update(registry, 25);
    CHECK(alloc.count() == 0);
  }

  // 4) 仇恨击杀回调（经真实事件分发路径，普通怪无精英词缀记录）
  CombatEvent killEvt;
  killEvt.type = CombatEventType::OnKill;
  killEvt.source = player;
  killEvt.target = enemy;
  {
    HeapAllocScope alloc;
    CombatEventDispatcher::Dispatch(registry, killEvt);
    CHECK(alloc.count() == 0);
  }

  // 5) DPS 环形桶采样与推进：零堆分配
  {
    HeapAllocScope alloc;
    CorruptionSystem::Get().recordDamageSample(250.0f);
    CorruptionSystem::Get().advanceDpsWindow(0.25f);
    CHECK(alloc.count() == 0);
  }

  FactionAggroSystem::Shutdown();
  DropSystem::ClearPendingDropsForTests();
  DropSystem::Shutdown();
  CorruptionSystem::Get().reset();
  NemesisDataStore::Get().Reset();
}

TEST_CASE("[Performance] GameLoopClosure - Wave2 hot paths zero allocations") {
  TestSetupScope scope;

  auto &achievements = AchievementSystem::Get();
  achievements.ClearAll();
  achievements.RegisterDefaultAchievements();
  const AchievementHandle kill100 =
      achievements.GetDefaultHandle(AchievementId::Kill100Enemies);
  REQUIRE(kill100 != kInvalidAchievementHandle);
  {
    HeapAllocScope alloc;
    for (int i = 0; i < 90; ++i) {
      achievements.UpdateProgress(kill100, 1);
    }
    CHECK(alloc.count() == 0);
  }

  volatile float scalingSink = 0.0f;
  {
    HeapAllocScope alloc;
    for (uint8_t level = 1; level < 50; level += 3) {
      scalingSink += HeirloomScaling::calculateScalingFactor(level, 50);
      scalingSink += HeirloomScaling::calculateEffectivePowerPercent(level, 50);
    }
    CHECK(alloc.count() == 0);
  }

  // 激活传家宝后的玩家 StatsSystem 重算：初始化/预热在断言外，
  // 测量仅包含一次真实重算（含动态 HeirloomScaling 与词缀贡献）。
  ItemTemplateRegistry::Instance().initializeDefaults();
  {
    entt::registry registry;
    const entt::entity player = registry.create();
    registry.emplace<PlayerTag>(player);
    auto &playerStats = registry.emplace<PlayerStats>(player);
    playerStats.level = 10;
    registry.emplace<PlayerLevel>(player, 10);
    registry.emplace<CombatStats>(player);
    registry.emplace<PrimaryStats>(player);
    registry.emplace<Position>(player, 0.0f, 0.0f);
    registry.emplace<InventoryComponent>(player);
    registry.emplace<EquipmentComponent>(player);
    registry.emplace<EndgameModifierRuntimeComponent>(player);
    StatsSystem::Initialize(registry);

    const entt::entity weapon =
        ItemFactory::createWeapon(registry, 50, Rarity::Legendary);
    auto &weaponComp = registry.get<ItemComponent>(weapon);
    auto &heirloom = registry.emplace<HeirloomComponent>(weapon);
    heirloom.tier = 2;
    heirloom.original_level_requirement = 50;
    heirloom.is_active_this_run = true;
    heirloom.display_name = weaponComp.name;
    heirloom.original_rarity = static_cast<uint8_t>(Rarity::Legendary);
    REQUIRE(InventorySystem::equipItem(registry, player, weapon,
                                       EquipmentSlot::MainHand));
    StatsSystem::Recalculate(registry, player);
    // 预热 ECS 分组与属性求值缓存：首次调用建立分组索引/缓存属于初始化成本，
    // 稳态单帧重算不得发生堆分配。
    registry.emplace_or_replace<StatsDirty>(player);
    StatsSystem::update(registry);
    REQUIRE(registry.get<CombatStats>(player).max_weapon_damage > 0.0f);

    registry.emplace_or_replace<StatsDirty>(player);
    {
      HeapAllocScope alloc;
      StatsSystem::update(registry);
      CHECK(alloc.count() == 0);
    }
    StatsSystem::Shutdown(registry);
  }

  // 真实 OnKill 事件分发 -> 成就进度/解锁 -> 解锁回调栈缓冲拼接 -> Toast 入队。
  ui::GameUiHost host;
  host.ClearToasts();
  achievements.ClearAll();
  achievements.RegisterDefaultAchievements();
  achievements.SetUnlockCallback([&host](const Achievement &achievement) {
    char toastText[160] = {};
    const int written = std::snprintf(toastText, sizeof(toastText),
                                      "成就解锁：%s",
                                      achievement.name.c_str());
    if (written <= 0) {
      return;
    }
    const size_t length =
        std::min(static_cast<size_t>(written), sizeof(toastText) - 1);
    host.PushToast(std::string_view(toastText, length));
  });

  CombatEventDispatcher::Clear();
  const uint32_t killHandler = CombatEventDispatcher::Register(
      CombatEventType::OnKill,
      [](entt::registry &registry, const CombatEvent &event) {
        if (!registry.valid(event.source) ||
            !registry.any_of<PlayerTag>(event.source) ||
            !registry.valid(event.target)) {
          return;
        }
        auto &system = AchievementSystem::Get();
        system.UpdateProgress(AchievementId::FirstBlood, 1);
        system.UpdateProgress(AchievementId::Kill100Enemies, 1);
        system.UpdateProgress(AchievementId::Kill1000Enemies, 1);
      },
      50);
  REQUIRE(killHandler != 0);

  entt::registry eventRegistry;
  const entt::entity player = eventRegistry.create();
  eventRegistry.emplace<PlayerTag>(player);
  const entt::entity enemy = eventRegistry.create();
  CombatEvent killEvent;
  killEvent.type = CombatEventType::OnKill;
  killEvent.source = player;
  killEvent.target = enemy;
  // 预热首杀解锁并消费 Drop/Proc 相关惰性状态，再布置百杀临界进度。
  CombatEventDispatcher::Dispatch(eventRegistry, killEvent);
  REQUIRE(achievements.GetAchievement(AchievementId::FirstBlood)->unlocked);
  host.ClearToasts();
  achievements.SetProgress(AchievementId::Kill100Enemies, 99);
  {
    HeapAllocScope alloc;
    CombatEventDispatcher::Dispatch(eventRegistry, killEvent);
    CHECK(alloc.count() == 0);
  }
  const Achievement *kill100State =
      achievements.GetAchievement(AchievementId::Kill100Enemies);
  REQUIRE(kill100State != nullptr);
  REQUIRE(kill100State->unlocked);
  const std::string expectedToast = "成就解锁：" + kill100State->name;
  CHECK(host.ActiveToastCount() == 1);
  CHECK(host.HasToast(expectedToast));

  // Toast 渲染滑入/计时/过期完全独立于模态状态更新。
  bool hasToast = false;
  bool toastExpired = false;
  {
    HeapAllocScope alloc;
    host.TickToasts(0.016f);
    hasToast = host.HasToast(expectedToast);
    host.TickToasts(4.0f);
    toastExpired = host.ActiveToastCount() == 0;
    CHECK(alloc.count() == 0);
  }
  CHECK(hasToast);
  CHECK(toastExpired);

  host.ClearToasts();
  bool pushed = false;
  std::size_t toastCount = 0;
  {
    HeapAllocScope alloc;
    host.PushToast("Wave2 toast");
    pushed = host.HasToast("Wave2 toast");
    toastCount = host.ActiveToastCount();
    host.ClearToasts();
    CHECK(alloc.count() == 0);
  }
  CHECK(pushed);
  CHECK(toastCount == 1);

  CombatEventDispatcher::Unregister(CombatEventType::OnKill, killHandler);
  CombatEventDispatcher::Clear();
  achievements.ClearUnlockCallback();
  achievements.ClearAll();
}

} // namespace NoMoreDay
