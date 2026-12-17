#pragma once

#include <cstdint>

namespace NoMoreDay {

// 触发规则、状态技能与持久化长冷却共用的来源分类。
// 复合去重键均以 source_kind + source_id 定位来源；底层使用 uint8_t 保持 POD 紧凑，
// 后续新增来源类别时仅追加枚举值，不改动字段宽度与存档格式。
enum class TriggerSourceKind : uint8_t {
    None = 0,
    SkillSpec = 1,        // 技能专精规格
    Equipment = 2,        // 装备词缀/符文
    EquipmentAffix = Equipment,
    SetBonus = 3,         // 套装效果
    Astrolabe = 4,        // 星盘天赋
    StatusSkill = 5,      // 状态技能
    Mechanism = 6,        // 被动机制
    Aura = 7,             // 光环来源
    Runtime = 8,          // 运行时临时来源
    Capability = 9,       // 能力装配授予的常驻状态
};

} // namespace NoMoreDay
