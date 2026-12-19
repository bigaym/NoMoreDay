#pragma once

#include <entt/entt.hpp>

namespace NoMoreDay {

// 上层系统向属性管线注入计算贡献；注册只在初始化阶段进行，运行期只读。
using StatSourceContributorFn = void (*)(entt::registry &, entt::entity);

// 注册失败返回 false（空函数或注册表已满）。
bool RegisterStatSourceContributor(StatSourceContributorFn contributor);
void ClearStatSourceContributors();

// 未注册贡献器时返回 false，由工厂层保留降级语义并输出诊断。
bool ApplyStatSourceContributors(entt::registry &registry, entt::entity entity);

} // namespace NoMoreDay
