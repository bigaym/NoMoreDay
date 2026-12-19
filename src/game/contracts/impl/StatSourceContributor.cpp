#include "game/contracts/StatSourceContributor.hpp"

#include "core/logging/Logger.hpp"

#include <array>
#include <atomic>
#include <cstdint>

namespace NoMoreDay {
namespace {

constexpr uint32_t kMaxStatSourceContributors = 16;
std::array<std::atomic<StatSourceContributorFn>, kMaxStatSourceContributors> g_contributors{};
std::atomic<uint32_t> g_contributorCount{0};
std::atomic<bool> g_missingHookWarned{false};

} // namespace

bool RegisterStatSourceContributor(StatSourceContributorFn contributor) {
  if (contributor == nullptr) {
    return false;
  }
  const uint32_t count = g_contributorCount.load(std::memory_order_acquire);
  // 重复注册保持幂等，测试夹具可反复恢复注册状态。
  for (uint32_t i = 0; i < count; ++i) {
    if (g_contributors[i].load(std::memory_order_relaxed) == contributor) {
      return true;
    }
  }
  if (count >= kMaxStatSourceContributors) {
    return false;
  }
  g_contributors[count].store(contributor, std::memory_order_relaxed);
  g_contributorCount.store(count + 1, std::memory_order_release);
  g_missingHookWarned.store(false, std::memory_order_release);
  return true;
}

void ClearStatSourceContributors() {
  g_contributorCount.store(0, std::memory_order_release);
  for (auto &slot : g_contributors) {
    slot.store(nullptr, std::memory_order_relaxed);
  }
  g_missingHookWarned.store(false, std::memory_order_release);
}

bool ApplyStatSourceContributors(entt::registry &registry,
                                 entt::entity entity) {
  const uint32_t count = g_contributorCount.load(std::memory_order_acquire);
  if (count == 0) {
    if (!g_missingHookWarned.exchange(true, std::memory_order_acq_rel)) {
      LOG_WARN("[StatSourceContributor] No stat source contributors registered; "
               "keeping reset attributes.");
    }
    return false;
  }
  for (uint32_t i = 0; i < count; ++i) {
    const StatSourceContributorFn contributor =
        g_contributors[i].load(std::memory_order_relaxed);
    if (contributor != nullptr) {
      contributor(registry, entity);
    }
  }
  return true;
}

} // namespace NoMoreDay
