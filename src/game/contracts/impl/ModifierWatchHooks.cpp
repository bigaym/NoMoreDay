#include "game/contracts/ModifierWatchHooks.hpp"

#include <atomic>

namespace NoMoreDay {
namespace {

std::atomic<ModifierWatchProviderFn> g_provider{nullptr};

} // namespace

bool RegisterModifierWatchProvider(const ModifierWatchProviderFn provider) {
  if (provider == nullptr) {
    return false;
  }
  g_provider.store(provider, std::memory_order_release);
  return true;
}

void ClearModifierWatchProvider() {
  g_provider.store(nullptr, std::memory_order_release);
}

bool QueryModifierWatchData(const uint32_t record_id, ModifierWatchData &out) {
  const ModifierWatchProviderFn provider =
      g_provider.load(std::memory_order_acquire);
  if (provider == nullptr) {
    return false;
  }
  ModifierWatchData data{};
  if (!provider(record_id, data)) {
    return false;
  }
  out = data;
  return true;
}

} // namespace NoMoreDay
