#pragma once

// 无法选中：带持续时间的通用状态，用于把实体暂时移出“可被选中/命中”集合。
// 本仓库以 EnemyTag 作为统一的索敌与可命中标记（战斗、AI、血条、掉落等约 40 处
// 直接依赖它），因此该状态通过抑制 EnemyTag 生效：生效期间实体不再被任何系统
// 选中，到期后按需恢复其敌对身份。
//
// 与 InvulnerableComponent 约定一致：duration == 0 表示永久。
// 应仅施加于敌对实体；对非敌对实体施加不会产生副作用（见 ApplyUntargetable）。
struct UntargetableComponent {
    float duration = 0.0f;        // 持续时间（秒），0 = 永久
    float elapsed = 0.0f;         // 已持续时间
    bool restoreEnemyTag = false; // 施加时是否移除了 EnemyTag，用于到期恢复
};
