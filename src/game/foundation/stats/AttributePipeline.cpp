#include "game/foundation/stats/AttributePipeline.hpp"
#include "game/contracts/StatSourceContributor.hpp"

namespace NoMoreDay {

void AttributePipeline::Calculate(entt::registry &registry,
                                  entt::entity entity) {
  // 属性来源由上层显式注册；未注册时保持确定的空贡献降级。
  (void)ApplyStatSourceContributors(registry, entity);
}

} // namespace NoMoreDay
