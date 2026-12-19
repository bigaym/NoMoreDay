#pragma once

#include "game/contracts/DamageResolutionHooks.hpp"

namespace NoMoreDay {

// 构造 Combat 域完整的伤害解析 Hook 集；测试可关闭伤害特效探针后替换单项。
DamageResolutionHooks MakeCombatDamageResolutionHooks(bool show_damage_vfx);

// 由 Game 初始化或测试入口显式调用，统一注册 Combat 域向 L1 暴露的 Hook，
// 禁止借静态初始化或日志副作用自动注册，确保初始化顺序和测试隔离可控。
void RegisterCombatDomainHooks();

} // namespace NoMoreDay
