#pragma once

#include "game/foundation/components/ItemComponent.hpp"
#include "game/foundation/data/SkillScrollRegistry.hpp"
#include "game/systems/item/storage/ItemStorageTypes.hpp"

namespace NoMoreDay {

// 卷轴物品与拓展技能解锁的桥接工具。
// 卷轴的技能身份统一存放在 ItemComponent::granted_active_skill_id 与
// ItemSideTableData::granted_active_skill_id，二者由持久化编解码往返。
[[nodiscard]] bool IsSkillScrollItem(const ItemComponent &item) noexcept;

// 返回卷轴对应的数据表定义；非卷轴或技能未注册时返回 nullptr。
[[nodiscard]] const data::SkillScrollData *
ResolveSkillScrollData(const ItemComponent &item) noexcept;

// 按数据表构造可拾取/可入包的卷轴组件（名称、描述、图标、价格均来自数据表）。
[[nodiscard]] ItemComponent
MakeSkillScrollItemComponent(const data::SkillScrollData &scroll);

// 将卷轴技能 ID 写入存储轨实例与旁表（192B 实例本身不增加字段）。
void ApplySkillScrollToInstance(const data::SkillScrollData &scroll,
                                ItemInstance &instance,
                                ItemSideTableData &side_table);

} // namespace NoMoreDay
