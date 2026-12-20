#pragma once

#include "game/application/states/AchievementSystem.hpp"
#include "game/application/ui/GameUiHost.hpp"
#include "game/contracts/impl/CombatEventDispatcher.hpp"
#include "game/foundation/components/EnemyComponent.hpp"
#include "game/foundation/components/EntityLifecycleComponents.hpp"
#include "game/foundation/components/NemesisComponent.hpp"

#include <algorithm>
#include <cstdio>
#include <string_view>

namespace NoMoreDay {

// 生产成就击杀钩子与解锁 Toast 回调拆为可复用入口，确保真实派发链可被测试直接驱动。
inline void HandleGameplayAchievementKillEvent(entt::registry &registry,
                                               const CombatEvent &evt) {
  if (!registry.valid(evt.source) ||
      !registry.any_of<PlayerTag>(evt.source) ||
      !registry.valid(evt.target)) {
    return;
  }
  auto &achievements = AchievementSystem::Get();
  achievements.UpdateProgress(AchievementId::FirstBlood, 1);
  achievements.UpdateProgress(AchievementId::Kill100Enemies, 1);
  achievements.UpdateProgress(AchievementId::Kill1000Enemies, 1);
  if (registry.all_of<NemesisComponent, NemesisTag>(evt.target)) {
    achievements.Unlock(AchievementId::NemesisSlayer);
  }
  if (const auto *rarity = registry.try_get<EnemyRarityComponent>(evt.target);
      rarity != nullptr && rarity->rarity == EnemyRarityComponent::BOSS) {
    achievements.Unlock(AchievementId::FirstBoss);
  }
}

// 使用栈缓冲拼接且只上传 string_view，避免解锁瞬间在热路径构造额外临时字符串。
inline void InstallGameplayAchievementToastCallback(ui::GameUiHost &host) {
  AchievementSystem::Get().SetUnlockCallback(
      [&host](const Achievement &achievement) {
        char toastText[160] = {};
        const int written = std::snprintf(toastText, sizeof(toastText),
                                          "成就解锁：%s",
                                          achievement.name.c_str());
        if (written <= 0) {
          return;
        }
        const size_t length = std::min(static_cast<size_t>(written),
                                       sizeof(toastText) - 1);
        host.PushToast(std::string_view(toastText, length));
      });
}

} // namespace NoMoreDay
