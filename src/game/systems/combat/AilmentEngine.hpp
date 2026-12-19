#pragma once
#include "game/foundation/data/TagRegistry.hpp"

#include "game/contracts/AilmentResolutionHooks.hpp"
#include "game/foundation/contracts/AilmentContractTypes.hpp"

#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>

namespace NoMoreDay::systems {

// 兼容旧调用方的类型别名；类型定义已下沉到 foundation 契约层。
using ::NoMoreDay::AilmentApplyRequest;
using ::NoMoreDay::AilmentContract;
using ::NoMoreDay::AilmentType;
using ::NoMoreDay::AilmentTypeHash;
using ::NoMoreDay::DamagePoolPolicy;
using ::NoMoreDay::OverwritePolicy;
using ::NoMoreDay::RefreshPolicy;

class AilmentRegistry {
public:
  static AilmentRegistry &Get();

  [[nodiscard]] const AilmentContract *Find(AilmentType ailment) const;
  [[nodiscard]] bool EnsureLoaded();
  [[nodiscard]] bool
  LoadFromFile(const std::string &path = "assets/data/ailment_contracts.json");

  void ResetForTests();
  [[nodiscard]] size_t Size() const noexcept { return m_contracts.size(); }

private:
  void LoadBuiltins();

  std::unordered_map<AilmentType, AilmentContract, AilmentTypeHash> m_contracts;
  bool m_loaded = false;
};

class AilmentAdapter {
public:
  [[nodiscard]] static std::optional<AilmentType>
  TryMapLegacyBuff(const BuffEffect &effect);
  [[nodiscard]] static BuffType ToLegacyBuffType(AilmentType ailment);
  // B2-18：冰缓/减速统一构造器，slowFraction 为 0..1 小数；
  // 传入 0.3f 在 modifiers 中生成 -30% MoveSpeed PercentAdd，并保持 legacy
  // BuffType（Slow/Chill 与 SpeedDown），不写入 tick_damage，避免 DoT。
  [[nodiscard]] static BuffEffect
  BuildMoveSpeedDebuff(AilmentType identity, std::string id, std::string name,
                       std::string description, BuffKind kind,
                       float slowFraction, float duration);
  [[nodiscard]] static Tag ResolveDamageTag(AilmentType ailment,
                                            const BuffEffect &effect);

  [[nodiscard]] static std::string BuildRuntimeId(AilmentType ailment,
                                                  uint64_t instance = 0);
  [[nodiscard]] static bool IsManagedAilmentId(std::string_view id,
                                               AilmentType *parsed = nullptr);
};

class AilmentApplier {
public:
  [[nodiscard]] static bool Apply(entt::registry &registry, entt::entity target,
                                  const AilmentApplyRequest &request);
};

class AilmentTickDriver {
public:
  static void Tick(entt::registry &registry, float dt);
};

} // namespace NoMoreDay::systems
