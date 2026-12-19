#pragma once
#include "game/foundation/data/TagRegistry.hpp"

#include "game/foundation/contracts/AilmentContractTypes.hpp"

#include <entt/entt.hpp>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

namespace NoMoreDay {

// 异常状态跨域 Hook 契约：Combat 在应用初始化时显式注册，Skill 只通过此接口调用。
struct AilmentResolutionHooks {
  std::function<bool(entt::registry &, entt::entity,
                     const AilmentApplyRequest &)>
      apply;
  std::function<const AilmentContract *(AilmentType)> findContract;
  std::function<std::optional<AilmentType>(const BuffEffect &)> mapLegacyBuff;
  std::function<BuffType(AilmentType)> toLegacyBuffType;
  std::function<BuffEffect(AilmentType, std::string, std::string, std::string,
                           BuffKind, float, float)>
      buildMoveSpeedDebuff;
  std::function<Tag(AilmentType, const BuffEffect &)> resolveDamageTag;
  std::function<std::string_view(AilmentType)> speciesId;
  std::function<bool(std::string_view, AilmentType *)> isManagedAilmentId;
};

void RegisterAilmentResolutionHooks(const AilmentResolutionHooks &hooks);
void ClearAilmentResolutionHooks();

// 未注册时返回确定的失败/空结果并记录告警，禁止调用方直接触碰 Combat 实现。
bool ResolveAilmentApply(entt::registry &registry, entt::entity target,
                         const AilmentApplyRequest &request);
const AilmentContract *FindAilmentContract(AilmentType ailment);
std::optional<AilmentType> MapLegacyBuffToAilment(const BuffEffect &effect);
BuffType ToLegacyAilmentBuffType(AilmentType ailment);
BuffEffect BuildAilmentMoveSpeedDebuff(AilmentType identity, std::string id,
                                       std::string name,
                                       std::string description, BuffKind kind,
                                       float slowFraction, float duration);
Tag ResolveAilmentDamageTag(AilmentType ailment, const BuffEffect &effect);
bool IsManagedAilmentId(std::string_view id,
                        AilmentType *parsed = nullptr);

} // namespace NoMoreDay
