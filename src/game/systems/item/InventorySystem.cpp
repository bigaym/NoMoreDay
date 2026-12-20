#include "game/systems/item/InventorySystem.hpp"
#include "core/logging/Logger.hpp"
#include "engine/resource/AssetLoadingSystem.hpp"
#include "game/systems/item/LootGridSystem.hpp"
#include "game/systems/item/ItemConstants.hpp"
#include "game/foundation/components/TransformComponents.hpp"
#include "game/foundation/components/RenderCommonComponents.hpp"
#include "game/foundation/components/EntityLifecycleComponents.hpp"
#include "game/foundation/components/GameplayCommonComponents.hpp"
#include "game/foundation/components/LabelCacheComponent.hpp"
#include "game/foundation/components/EquipmentComponent.hpp" // ADDED THIS LINE
#include "game/foundation/components/MaterialBankComponent.hpp"
#include "game/foundation/components/SkillStatusComponent.hpp"
#include "game/foundation/data/SkillUnlockService.hpp"
#include "game/foundation/data/StatusSkillRegistry.hpp"
#include "game/systems/item/ItemCurrencyHelper.hpp"
#include "game/systems/item/SkillScrollItem.hpp"
#include "game/foundation/components/MapFragmentComponent.hpp" // ADDED THIS LINE
#include "game/foundation/components/EffectComponent.hpp"
#include "game/contracts/impl/CombatEventDispatcher.hpp"
#include "game/contracts/CombatEvents.hpp"
#include <cmath>
#include <limits>
#include <algorithm>
#include <array>
#include <map>
#include <vector>
#include "game/foundation/SharedContext.hpp"
#include "game/foundation/components/PlayerState.hpp"
#include "game/foundation/components/HeirloomComponent.hpp"
#include "game/systems/item/ItemEquipValidationService.hpp"
#include "game/foundation/components/skill/SkillIds.hpp"
#include "game/foundation/components/skill/SkillProfileDefs.hpp"

using namespace NoMoreDay;

namespace {

Color GetFallbackItemColor(const ItemComponent &itemData)
{
    switch (itemData.type)
    {
    case ItemType::Material:
        return GREEN;
    case ItemType::Consumable:
        if (itemData.id == 101)
            return RED;
        if (itemData.id == 102)
            return BLUE;
        return ORANGE;
    case ItemType::Bag:
        return BROWN;
    default:
        return YELLOW;
    }
}

// 读取槽位上的物品组件；实体非法或缺少 ItemComponent 时返回 nullptr。
const ItemComponent *TryGetEquippedItem(entt::registry &registry,
                                        const EquipmentComponent &equipment,
                                        EquipmentSlot slot)
{
    const entt::entity entity = equipment.get(slot);
    if (!registry.valid(entity))
        return nullptr;
    return registry.try_get<ItemComponent>(entity);
}

// 3051 泰坦之握：专长或激活状态任一存在，即把双手武器视为单手武器。
bool HasTitanGripEquipHook(entt::registry &registry, entt::entity character)
{
    if (registry.all_of<TitanGripTrait>(character))
        return true;
    if (const auto *statuses = registry.try_get<SkillStatusComponent>(character))
        return HasActiveStatusFlag(*statuses, StatusFlags::TitanGrip);
    return false;
}

// 主副手组合合法性：无泰坦之握时双手武器只能占主手，副手槽不接受双手武器，
// 且主手双手武器不得与任何副手物品共存；泰坦之握生效时双手按单手处理。
bool IsHandCombinationLegal(const ItemComponent *mainHand,
                            const ItemComponent *offHand, bool hasTitanGrip)
{
    if (hasTitanGrip)
        return true;
    if (offHand != nullptr && offHand->isTwoHanded)
        return false;
    if (mainHand != nullptr && mainHand->isTwoHanded && offHand != nullptr)
        return false;
    return true;
}

// 预演“卸下指定槽位后”的主副手组合；非手部槽位不会改变组合，直接视为合法。
bool IsHandCombinationLegalAfterUnequip(entt::registry &registry,
                                        const EquipmentComponent &equipment,
                                        entt::entity character,
                                        EquipmentSlot slot)
{
    if (slot != EquipmentSlot::MainHand && slot != EquipmentSlot::OffHand)
        return true;

    const ItemComponent *mainHand =
        (slot == EquipmentSlot::MainHand)
            ? nullptr
            : TryGetEquippedItem(registry, equipment, EquipmentSlot::MainHand);
    const ItemComponent *offHand =
        (slot == EquipmentSlot::OffHand)
            ? nullptr
            : TryGetEquippedItem(registry, equipment, EquipmentSlot::OffHand);
    return IsHandCombinationLegal(mainHand, offHand,
                                  HasTitanGripEquipHook(registry, character));
}

}

entt::entity InventorySystem::createItem(entt::registry &registry, const ItemComponent &itemData, float x, float y)
{
    auto entity = registry.create();
    registry.emplace<ItemComponent>(entity, itemData);
    registry.emplace<Position>(entity, x, y);

    bool hasSprite = false;
    if (itemData.textureId != 0)
    {
        Texture2D tex = AssetLoadingSystem::GetTexture(itemData.textureId);
        if (tex.id > 0)
        {
            const float dropScale = 32.0f / (float)std::max(tex.width, tex.height);
            registry.emplace<SpriteComponent>(entity, tex, dropScale);
            hasSprite = true;
        }
    }

    if (!hasSprite)
    {
        registry.emplace<ColorComponent>(entity, GetFallbackItemColor(itemData));
    }

    return entity;
}

bool InventorySystem::pickUpItem(entt::registry &registry, entt::entity character, entt::entity item)
{
    if (!registry.valid(character) || !registry.valid(item))
    {
        LOG_ERROR("背包: 拾取时角色或物品实体无效");
        return false;
    }

    auto *inventory = registry.try_get<NoMoreDay::InventoryComponent>(character);
    if (!inventory)
    {
        LOG_WARN("背包: 角色 {} 没有 InventoryComponent", (uint32_t)character);
        return false;
    }

    auto *itemComp = registry.try_get<NoMoreDay::ItemComponent>(item);
    if (!itemComp)
        return false;

    // --- Material Storage System ---
    // Exclude Map Fragments from auto-banking (they need to remain as entities for the Mosaic Editor)
    if (itemComp->type == ItemType::Material && !registry.any_of<MapFragmentComponent>(item)) {
        auto *materialBank = registry.try_get<NoMoreDay::MaterialBankComponent>(character);
        if (materialBank) {
            int newCount = materialBank->Add(itemComp->id, itemComp->quantity);
            
            // Visual Effect for Material Pickup
            if (registry.all_of<Position>(item)) {
                const auto& pos = registry.get<Position>(item);
                auto effect = registry.create();
                registry.emplace<Position>(effect, pos.x, pos.y);
                VisualEffect vEffect;
                vEffect.type = VisualEffectType::Pickup;
                using namespace NoMoreDay::Constants::Item;
                vEffect.lifeTime = PICKUP_VISUAL_EFFECT_DURATION;
                vEffect.color = GREEN; // Materials use Green for pickup effect
                registry.emplace<VisualEffect>(effect, vEffect);
            }

            LOG_INFO("Material System: Auto-banked '{}' x{} (Total: {})", itemComp->name, itemComp->quantity, newCount);
            registry.destroy(item);
            systems::LootGridSystem::MarkDirty();
            return true;
        }
    }

    // --- 堆叠逻辑 ---
    if (itemComp->maxStack > 1)
    {
        for (auto existingEntity : inventory->items)
        {
            if (existingEntity == entt::null)
                continue;
            auto *existingItem = registry.try_get<NoMoreDay::ItemComponent>(existingEntity);
            // 检查 ID 相同且未满
            if (existingItem && existingItem->id == itemComp->id && existingItem->quantity < existingItem->maxStack)
            {
                int space = existingItem->maxStack - existingItem->quantity;
                int amountToAdd = std::min(space, itemComp->quantity);

                existingItem->quantity += amountToAdd;
                itemComp->quantity -= amountToAdd;

                LOG_INFO("背包: 堆叠合并 - 现有 {} + 新增 {} = {}", existingItem->quantity - amountToAdd, amountToAdd, existingItem->quantity);

                if (itemComp->quantity <= 0)
                {
                    // Visual Effect
                    if (registry.all_of<Position>(item)) {
                        const auto& pos = registry.get<Position>(item);
                        auto effect = registry.create();
                        registry.emplace<Position>(effect, pos.x, pos.y);
                        VisualEffect vEffect;
                        vEffect.type = VisualEffectType::Pickup;
                        using namespace NoMoreDay::Constants::Item;
                        vEffect.lifeTime = PICKUP_VISUAL_EFFECT_DURATION;
                        vEffect.color = WHITE;
                        registry.emplace<VisualEffect>(effect, vEffect);
                    }

                    registry.destroy(item);
                    systems::LootGridSystem::MarkDirty();
                    return true;
                }
            }
        }
    }

    // 处理堆叠 (如果以后实现)
    // 寻找第一个空槽位
    bool placed = false;
    for (auto &slot : inventory->items)
    {
        if (slot == entt::null)
        {
            slot = item;
            placed = true;
            break;
        }
    }

    if (!placed)
    {
        // 如果没有空位但容量允许（例如尚未resize），则push_back
        if (inventory->items.size() < (size_t)inventory->capacity)
        {
            inventory->items.push_back(item);
        }
        else
        {
            // 真正满了
            return false;
        }
    }

    // 移除世界组件
    if (registry.all_of<Position>(item)) {
        const auto& pos = registry.get<Position>(item);
        
        // Visual Effect
        auto effect = registry.create();
        registry.emplace<Position>(effect, pos.x, pos.y);
        VisualEffect vEffect;
        vEffect.type = VisualEffectType::Pickup;
        using namespace NoMoreDay::Constants::Item;
        vEffect.lifeTime = PICKUP_VISUAL_EFFECT_DURATION;
        vEffect.color = WHITE;
        if (itemComp) {
            switch(itemComp->rarity) {
                 case Rarity::Magic: vEffect.color = SKYBLUE; break;
                 case Rarity::Rare: vEffect.color = YELLOW; break;
                 case Rarity::Legendary: vEffect.color = ORANGE; break;
                 default: vEffect.color = WHITE; break;
            }
        }
        registry.emplace<VisualEffect>(effect, vEffect);
    }

    registry.remove<Position>(item);
    if (registry.any_of<SpriteComponent>(item))
    {
        // 存储精灵信息？ItemComponent 应该定义外观。
        // 我们可以在掉落时直接移除并重新添加它。
        registry.remove<SpriteComponent>(item);
    }
    if (registry.any_of<ColorComponent>(item))
    {
        registry.remove<ColorComponent>(item);
    }

    // 物品进入背包后需要跟随玩家跨场景，替换 LocalLevelTag 为 PersistentTag
    if (registry.any_of<LocalLevelTag>(item))
    {
        registry.remove<LocalLevelTag>(item);
        registry.emplace_or_replace<PersistentTag>(item);
    }

    LOG_INFO("背包: 角色 {} 拾取了物品 '{}' ({})",
             (uint32_t)character, itemComp ? itemComp->name : "未知", (uint32_t)item);

    systems::LootGridSystem::MarkDirty();
    return true;
}

bool InventorySystem::dropItem(entt::registry &registry, entt::entity character, entt::entity item, int quantity)
{
    if (!registry.valid(character) || !registry.valid(item))
        return false;

    auto *inventory = registry.try_get<InventoryComponent>(character);
    auto *pos = registry.try_get<Position>(character);
    auto *itemComp = registry.try_get<ItemComponent>(item);

    if (!inventory || !pos || !itemComp)
        return false;

    // 确定实际丢弃数量
    int dropCount = (quantity < 0 || quantity >= itemComp->quantity) ? itemComp->quantity : quantity;

    if (dropCount < itemComp->quantity)
    {
        // --- 拆分堆叠 ---
        // 1. 减少原物品数量
        itemComp->quantity -= dropCount;

        // 2. 创建新实体作为掉落物
        auto droppedEntity = registry.create();
        ItemComponent newItemComp = *itemComp; // 复制数据
        newItemComp.quantity = dropCount;

        registry.emplace<ItemComponent>(droppedEntity, newItemComp);
        using namespace NoMoreDay::Constants::Item;
        registry.emplace<Position>(droppedEntity, pos->x + DROP_OFFSET_X, pos->y);
        registry.emplace<Radius>(droppedEntity, 15.0f);
        registry.emplace<LocalLevelTag>(droppedEntity); // Ensure it's cleaned up on scene change
        registry.emplace<LootTag>(droppedEntity); // Optimization for spatial grid
        registry.emplace<LabelCacheComponent>(droppedEntity); // Pre-calculate for render
        systems::LootGridSystem::MarkDirty();

        // 恢复视觉效果 (简单处理：根据类型给颜色，或者复制原实体的 Sprite 如果有)
        if (registry.any_of<SpriteComponent>(item))
        {
            registry.emplace<SpriteComponent>(droppedEntity, registry.get<SpriteComponent>(item));
        }
        else
        {
            registry.emplace<ColorComponent>(droppedEntity, registry.any_of<ColorComponent>(item) ? registry.get<ColorComponent>(item).color : YELLOW);
        }

        LOG_INFO("背包: 角色 {} 拆分并丢弃了 {} 个 '{}'", (uint32_t)character, dropCount, itemComp->name);
    }
    else
    {
        // --- 丢弃整个实体 ---
        // 从背包向量中查找并移除
        auto it = std::find(inventory->items.begin(), inventory->items.end(), item);
        if (it == inventory->items.end())
        {
            LOG_ERROR("背包: 物品 {} 未在角色 {} 的背包中找到", (uint32_t)item, (uint32_t)character);
            return false;
        }

        *it = entt::null; // 标记为空槽位，而不是移除

        // 重新添加世界组件
        using namespace NoMoreDay::Constants::Item;
        registry.emplace_or_replace<Position>(item, pos->x + DROP_OFFSET_X, pos->y);
        
        // 物品离开背包后，不再需要跨场景持久化，替换为 LocalLevelTag
        if (registry.any_of<PersistentTag>(item))
        {
            registry.remove<PersistentTag>(item);
        }
        registry.emplace_or_replace<LocalLevelTag>(item);
        registry.emplace_or_replace<Radius>(item, 15.0f);
        registry.emplace_or_replace<LootTag>(item); // Optimization for spatial grid
        registry.get_or_emplace<LabelCacheComponent>(item).Invalidate(); // Ensure re-render
        systems::LootGridSystem::MarkDirty();

        // 恢复视觉效果 (如果之前被移除了)
        if (!registry.any_of<SpriteComponent>(item) && !registry.any_of<ColorComponent>(item))
        {
            // 尝试恢复默认颜色，实际应根据 ItemType
            registry.emplace<ColorComponent>(item, YELLOW);
        }

        LOG_INFO("背包: 角色 {} 丢弃了物品 '{}'", (uint32_t)character, itemComp->name);
    }

    return true;
}

bool InventorySystem::destroyItem(entt::registry &registry, entt::entity character, entt::entity item, int quantity)
{
    if (!registry.valid(character) || !registry.valid(item))
        return false;

    auto *inventory = registry.try_get<InventoryComponent>(character);
    auto *itemComp = registry.try_get<ItemComponent>(item);

    if (!inventory || !itemComp)
        return false;

    int destroyCount = (quantity < 0 || quantity >= itemComp->quantity) ? itemComp->quantity : quantity;

    if (destroyCount < itemComp->quantity)
    {
        // 仅减少数量
        itemComp->quantity -= destroyCount;
        LOG_INFO("背包: 销毁了 {} 个 '{}'", destroyCount, itemComp->name);
    }
    else
    {
        // 销毁整个实体
        auto it = std::find(inventory->items.begin(), inventory->items.end(), item);
        if (it != inventory->items.end())
        {
            *it = entt::null;
        }
        registry.destroy(item);
        LOG_INFO("背包: 彻底销毁了物品 '{}'", itemComp->name);
    }
    return true;
}

bool InventorySystem::equipItem(entt::registry &registry, entt::entity character, entt::entity item, EquipmentSlot targetSlot)
{
    auto *equipment = registry.try_get<EquipmentComponent>(character);
    auto *itemComp = registry.try_get<ItemComponent>(item);

    if (!equipment || !itemComp)
    {
        LOG_ERROR("背包: 装备操作缺少装备或物品组件");
        return false;
    }

    const bool hasTitanGrip = HasTitanGripEquipHook(registry, character);
    auto slotValidation = NoMoreDay::ItemEquipValidationService::ValidateAndResolveSlot(
        *equipment, *itemComp, targetSlot, hasTitanGrip);
    if (!slotValidation.canEquip) {
        LOG_WARN("背包: 物品 '{}' 无法装备到槽位 {}", itemComp->name,
                 (int)slotValidation.resolvedSlot);
        return false;
    }
    EquipmentSlot slot = slotValidation.resolvedSlot;

    // 激活的本轮传家宝豁免等级检查，但每个角色最多穿戴一件激活传家宝。
    const auto *itemHeirloom = registry.try_get<HeirloomComponent>(item);
    const bool isActiveHeirloom =
        itemHeirloom != nullptr && itemHeirloom->is_active_this_run;
    if (isActiveHeirloom) {
        for (uint8_t i = 0; i < static_cast<uint8_t>(EquipmentSlot::Count); ++i) {
            if (static_cast<EquipmentSlot>(i) == slot) {
                continue;
            }
            const entt::entity equipped = equipment->get(static_cast<EquipmentSlot>(i));
            if (!registry.valid(equipped) || equipped == item) {
                continue;
            }
            const auto *otherHeirloom = registry.try_get<HeirloomComponent>(equipped);
            if (otherHeirloom != nullptr && otherHeirloom->is_active_this_run) {
                LOG_WARN("背包: 无法装备传家宝 '{}' - 已穿戴另一件激活传家宝", itemComp->name);
                if (registry.ctx().contains<NoMoreDay::SharedContext *>()) {
                    auto *shared = registry.ctx().get<NoMoreDay::SharedContext *>();
                    if (shared->showMessageBox) {
                        shared->showMessageBox("每名角色只能穿戴一件激活传家宝");
                    }
                }
                return false;
            }
        }
    }

    // [NEW] Level Requirement Check
    if (!isActiveHeirloom && registry.all_of<PlayerStats>(character)) {
        const auto& stats = registry.get<PlayerStats>(character);
        if (stats.level < itemComp->itemLevel) {
            LOG_WARN("背包: 无法装备 - 等级不足 (需 Lv.{}, 当前 Lv.{})", itemComp->itemLevel, stats.level);
            
            // U8: the message box routes through the SharedContext callback
            // (InventorySystem sits below the UI layer and must not include UI
            // headers; Game fills the callback with the host message box API).
            if (registry.ctx().contains<NoMoreDay::SharedContext *>()) {
                auto *shared = registry.ctx().get<NoMoreDay::SharedContext *>();
                if (shared->showMessageBox) {
                    char buffer[64] = {0};
                    utils::FormatToBuffer(buffer, "等级不足 ({})",
                                          itemComp->itemLevel);
                    shared->showMessageBox(buffer);
                }
            }
            return false;
        }
    }

    // 主副手互斥：装备后的主副手不得同时出现双手武器，也不得让主手双手武器与
    // 副手物品共存。冲突时直接拒绝，不隐式卸下副手，避免物品位置被动改变。
    if (slot == EquipmentSlot::MainHand || slot == EquipmentSlot::OffHand) {
        const ItemComponent *mainHandComp =
            (slot == EquipmentSlot::MainHand)
                ? itemComp
                : TryGetEquippedItem(registry, *equipment,
                                     EquipmentSlot::MainHand);
        const ItemComponent *offHandComp =
            (slot == EquipmentSlot::OffHand)
                ? itemComp
                : TryGetEquippedItem(registry, *equipment,
                                     EquipmentSlot::OffHand);
        if (!IsHandCombinationLegal(mainHandComp, offHandComp, hasTitanGrip)) {
            LOG_WARN("背包: 无法装备 '{}' - 主副手组合非法 (双手武器只能占主手且与副手互斥)",
                     itemComp->name);
            return false;
        }
    }

    // 3055 一代宗师：传奇唯一装备限制默认 1 件；激活后放宽到 2 件（额外传奇位 +1）。
    // 判定按“同一传奇基底”计数，交换当前槽位不重复计入。
    if (itemComp->rarity == Rarity::Legendary) {
        bool hasGrandmaster = false;
        if (const auto *statuses = registry.try_get<SkillStatusComponent>(character)) {
            hasGrandmaster = HasActiveStatusFlag(*statuses, StatusFlags::Grandmaster);
        }
        const uint32_t uniqueKey = itemComp->baseId != 0 ? itemComp->baseId
                                                        : itemComp->id;
        int equippedCopies = 0;
        for (uint8_t i = 0; i < static_cast<uint8_t>(EquipmentSlot::Count); ++i) {
            const auto equippedSlot = static_cast<EquipmentSlot>(i);
            if (equippedSlot == slot) {
                continue;
            }
            const entt::entity equipped = equipment->get(equippedSlot);
            if (!registry.valid(equipped)) {
                continue;
            }
            const auto *equippedComp = registry.try_get<ItemComponent>(equipped);
            if (equippedComp == nullptr ||
                equippedComp->rarity != Rarity::Legendary) {
                continue;
            }
            const uint32_t equippedKey = equippedComp->baseId != 0
                                             ? equippedComp->baseId
                                             : equippedComp->id;
            if (equippedKey == uniqueKey) {
                ++equippedCopies;
            }
        }
        const int maxCopies = hasGrandmaster ? 2 : 1;
        if (equippedCopies >= maxCopies) {
            LOG_WARN("背包: 传奇唯一装备 '{}' 已达上限 {}（宗师状态: {}）",
                     itemComp->name, maxCopies, hasGrandmaster);
            return false;
        }
    }

    // 交换装备会先卸下旧件并回收快捷栏；记录快照，待新件落位后恢复仍受授予的槽位。
    std::array<SkillSlot, SkillConstants::MAX_SKILL_SLOTS> hotbarBefore{};
    const bool hasHotbarBefore =
        registry.all_of<ActiveSkillsComponent>(character);
    if (hasHotbarBefore)
    {
        hotbarBefore = registry.get<ActiveSkillsComponent>(character).slots;
    }

    // 检查槽位是否被占用
    entt::entity currentEquipped = equipment->get(slot);
    if (registry.valid(currentEquipped))
    {
        LOG_DEBUG("背包: 槽位被占用，正在交换物品 '{}'", itemComp->name);
        // 首先卸下当前装备 (交换)
        if (!unequipItem(registry, character, slot))
        {
            return false; // 卸下失败 (例如背包已满)
        }
    }

    // 从背包中移除
    auto *inventory = registry.try_get<InventoryComponent>(character);
    if (inventory)
    {
        auto it = std::find(inventory->items.begin(), inventory->items.end(), item);
        if (it != inventory->items.end())
        {
            *it = entt::null;
        }
    }

    // 设置到槽位
    equipment->set(slot, item);

    // 装备变化后按当前装备重算授予的拓展主动技能。
    (void)SkillUnlockService::RebuildFromEquipment(registry, character);

    // 若交换后的新装备仍授予原快捷栏技能，恢复被临时回收的槽位。
    if (hasHotbarBefore)
    {
        if (auto *active = registry.try_get<ActiveSkillsComponent>(character))
        {
            for (size_t i = 0; i < hotbarBefore.size(); ++i)
            {
                const uint32_t savedId = hotbarBefore[i].id;
                if (active->slots[i].id == INVALID_SKILL_ID &&
                    SkillUnlockService::IsValidAuxSkillId(savedId) &&
                    SkillUnlockService::HasAuxSkill(registry, character, savedId))
                {
                    active->slots[i] = hotbarBefore[i];
                }
            }
        }
    }

    // 核心修复：标记属性需要重新烘焙
    (void)registry.get_or_emplace<StatsDirty>(character);

    LOG_INFO("背包: 角色 {} 将 '{}' 装备到槽位 {}", (uint32_t)character, itemComp->name, (int)slot);
    return true;
}

bool InventorySystem::unequipItem(entt::registry &registry, entt::entity character, EquipmentSlot slot)
{
    auto *equipment = registry.try_get<EquipmentComponent>(character);
    auto *inventory = registry.try_get<InventoryComponent>(character);

    if (!equipment || !inventory)
    {
        LOG_ERROR("背包: 卸下操作缺少组件");
        return false;
    }

    // 检查是否有空槽位 (不能仅依赖 isFull，因为 items 可能被 resize 填充了 null)
    bool hasSpace = false;
    for (const auto &slotItem : inventory->items)
    {
        if (slotItem == entt::null)
        {
            hasSpace = true;
            break;
        }
    }

    if (!hasSpace)
    {
        using namespace NoMoreDay::Constants::Item;
        LOG_LIMITED_WARN(POTION_DEFAULT_COOLDOWN, "背包: 无法卸下 - 角色 {} 的背包已满", (uint32_t)character);
        return false;
    }

    entt::entity item = equipment->get(slot);
    if (!registry.valid(item))
    {
        LOG_DEBUG("背包: 在槽位 {} 中没有找到要卸下的物品", (int)slot);
        return false;
    }

    // 卸下手部装备前重新校验主副手组合：例如副手遗留双手武器时，
    // 卸下主手后仍会保留非法组合，因此直接拒绝本次卸下。
    if (!IsHandCombinationLegalAfterUnequip(registry, *equipment, character, slot))
    {
        LOG_WARN("背包: 无法卸下槽位 {} 的物品 - 卸下后主副手组合非法", (int)slot);
        return false;
    }

    // 记录待卸下装备可能授予的拓展主动技能，用于回收快捷栏槽位。
    const std::vector<uint32_t> grantedByItem =
        SkillUnlockService::CollectItemGrantedSkills(registry, item);

    // 从槽位中移除
    equipment->set(slot, entt::null);

    // 卸下后按剩余装备重算授予的拓展主动技能。
    (void)SkillUnlockService::RebuildFromEquipment(registry, character);

    // 设计 :246：仅当技能不再由其他已穿戴装备授予（且不在解锁集合）时，
    // 把对应快捷栏槽位重置为 INVALID_SKILL_ID。
    if (!grantedByItem.empty()) {
        if (auto *active = registry.try_get<ActiveSkillsComponent>(character))
        {
            for (const uint32_t skillId : grantedByItem)
            {
                if (SkillUnlockService::HasAuxSkill(registry, character, skillId))
                {
                    continue;
                }
                for (auto &activeSlot : active->slots)
                {
                    if (activeSlot.id == skillId)
                    {
                        activeSlot.id = INVALID_SKILL_ID;
                        activeSlot.cooldown = 0.0f;
                        activeSlot.current_charges = 0;
                        LOG_INFO("背包: 角色 {} 的快捷栏技能 {} 因卸装回收",
                                 (uint32_t)character, skillId);
                    }
                }
            }
        }
    }

    // 添加到背包
    // 寻找第一个空槽位
    bool placed = false;
    for (auto &slot : inventory->items)
    {
        if (slot == entt::null)
        {
            slot = item;
            placed = true;
            break;
        }
    }
    // 如果没有空槽位但未满（理论上不应发生，因为已检查 isFull），则追加
    if (!placed)
        inventory->items.push_back(item);

    // 核心修复：标记属性需要重新烘焙
    (void)registry.get_or_emplace<StatsDirty>(character);

    const auto *itemComp = registry.try_get<ItemComponent>(item);
    LOG_INFO("背包: 角色 {} 从槽位 {} 卸下了 '{}'", (uint32_t)character, itemComp ? itemComp->name : "未知", (int)slot);
    return true;
}

bool InventorySystem::useItem(entt::registry& registry, entt::entity character, entt::entity item) {
    auto* itemComp = registry.try_get<ItemComponent>(item);
    auto* stats = registry.try_get<CombatStats>(character);
    auto* inv = registry.try_get<InventoryComponent>(character);

    if (!itemComp || !stats || !inv) return false;

    // 只有消耗品可以“使用”
    if (itemComp->type != ItemType::Consumable) return false;

    // 学习卷轴：未持久解锁则解锁技能；已解锁则折算金币。失败不消耗。
    if (const auto* scroll = ResolveSkillScrollData(*itemComp); scroll != nullptr) {
        const uint32_t skill_id = scroll->skill_id;
        bool applied = false;
        if (SkillUnlockService::HasPersistentAuxSkill(registry, character, skill_id)) {
            const int32_t refund = RefundDuplicateSkillScroll(
                    registry, character, skill_id);
            applied = refund > 0;
            if (applied) {
                LOG_INFO("重复卷轴 '{}' 折算为 {} 金币。", itemComp->name, refund);
            }
        } else {
            applied =
                SkillUnlockService::GrantPersistentAuxSkill(registry, character, skill_id);
            if (applied) {
                LOG_INFO("使用卷轴 '{}'，解锁拓展技能 {}。", itemComp->name, skill_id);
            }
        }
        if (!applied) {
            return false;
        }

        if (itemComp->quantity > 1) {
            itemComp->quantity--;
        } else {
            auto it = std::find(inv->items.begin(), inv->items.end(), item);
            if (it != inv->items.end()) {
                *it = entt::null;
            }
            registry.destroy(item);
        }
        return true;
    }

    // 检查药水全局冷却
    if (inv->potionCooldown > 0.0f) {
        LOG_WARN("药水冷却中... ({:.1f}s)", inv->potionCooldown);
        return false;
    }

    bool effectApplied = false;
    float recoverAmount = 0.0f;

    // 根据物品 ID 处理效果 (匹配 ItemFactory 中的 ID)
    if (itemComp->id == 101) { // 生命药水
        if (stats->health >= stats->max_health) {
             LOG_INFO("生命值已满，无需使用生命药水。");
             return false;
        }
        using namespace NoMoreDay::Constants::Item;
        recoverAmount = POTION_HEAL_AMOUNT;
        stats->health = std::min(stats->max_health, stats->health + recoverAmount);
        effectApplied = true;
        LOG_INFO("使用了生命药水，恢复 50 点生命值。当前: {:.0f}/{:.0f}", stats->health, stats->max_health);
    } else if (itemComp->id == 102) { // 法力药水
        if (stats->mana >= stats->max_mana) {
             LOG_INFO("法力值已满，无需使用法力药水。");
             return false;
        }
        using namespace NoMoreDay::Constants::Item;
        recoverAmount = POTION_MANA_AMOUNT;
        stats->mana = std::min(stats->max_mana, stats->mana + recoverAmount);
        effectApplied = true;
        LOG_INFO("使用了法力药水，恢复 50 点法力值。当前: {:.0f}/{:.0f}", stats->mana, stats->max_mana);
    } else if (itemComp->id == 10001) { // Legendary Core
        // Open Legendary Crafting UI (Merging Tab). U7 group 3: the crafting
        // panel is host-owned, so this system routes through the SharedContext
        // callback instead of the legacy static UICrafting panel.
        if (registry.ctx().contains<NoMoreDay::SharedContext *>()) {
            auto *shared = registry.ctx().get<NoMoreDay::SharedContext *>();
            if (shared->openCraftingMergePanel) {
                shared->openCraftingMergePanel();
            }
        }
        LOG_INFO("Opening Legendary Crafting (Merging) Panel via Legendary Core");
        // Do NOT consume the item here. It is used as a reagent inside the UI.
        return false; 
    }

    if (effectApplied) {
        // Dispatch Event for Legendary Affixes
        CombatEventDispatcher::Dispatch(registry, CombatEventFactory::CreateOnUsePotion(character, itemComp->id, recoverAmount));

        // 设置药水冷却 (例如 1 秒)
        using namespace NoMoreDay::Constants::Item;
        inv->potionCooldown = POTION_DEFAULT_COOLDOWN;

        // 减少数量或销毁
        if (itemComp->quantity > 1) {
            itemComp->quantity--;
        } else {
            // 从背包向量中移除
            auto it = std::find(inv->items.begin(), inv->items.end(), item);
            if (it != inv->items.end()) {
                *it = entt::null;
            }
            registry.destroy(item);
        }
        return true;
    }

    return false;
}

bool InventorySystem::equipBag(entt::registry &registry, entt::entity character, entt::entity bagItem, int slotIndex)
{
    auto *inv = registry.try_get<InventoryComponent>(character);
    auto *itemComp = registry.try_get<ItemComponent>(bagItem);

    if (!inv || !itemComp || itemComp->type != ItemType::Bag)
        return false;
    
    if (slotIndex < 0 || slotIndex >= InventoryComponent::MAX_BAG_SLOTS)
        return false;

    // 如果槽位已有背包，先卸下
    if (registry.valid(inv->bag_slots[slotIndex]))
    {
        if (!unequipBag(registry, character, slotIndex))
            return false;
    }

    // 从物品列表中移除该实体 (如果它在背包里)
    auto it = std::find(inv->items.begin(), inv->items.end(), bagItem);
    if (it != inv->items.end())
    {
        *it = entt::null;
    }

    inv->bag_slots[slotIndex] = bagItem;
    recalculateCapacity(registry, character);

    LOG_INFO("背包: 已装备背包 '{}' 到槽位 {}", itemComp->name, slotIndex);
    return true;
}

bool InventorySystem::unequipBag(entt::registry &registry, entt::entity character, int slotIndex, bool putBackInInventory)
{
    auto *inv = registry.try_get<InventoryComponent>(character);
    if (!inv || slotIndex < 0 || slotIndex >= InventoryComponent::MAX_BAG_SLOTS)
        return false;

    entt::entity bagItem = inv->bag_slots[slotIndex];
    if (!registry.valid(bagItem))
        return false;

    auto* bagComp = registry.try_get<ItemComponent>(bagItem);
    if (!bagComp) return false;

    // --- 严谨的卸下检查 ---
    // 1. 计算新容量
    int newCapacity = inv->capacity - bagComp->bagCapacity;
    
    // 2. 统计当前实际持有的物品总数 (不含 null)
    int occupiedCount = 0;
    for (auto entity : inv->items) {
        if (registry.valid(entity)) occupiedCount++;
    }
    
    // 3. 如果物品总数超过了减小后的容量，则禁止卸下
    // 如果我们是要放回背包，我们需要多留一个空位给背包本身
    int requiredCapacity = occupiedCount + (putBackInInventory ? 1 : 0);
    if (requiredCapacity > newCapacity) {
        LOG_WARN("背包: 无法卸下背包！当前物品总数 ({}) 超过了卸下后的容量 ({})。", requiredCapacity, newCapacity);
        return false;
    }

    // 4. 执行卸下
    inv->bag_slots[slotIndex] = entt::null;

    // 将物品紧凑化到数组前端，以确保 resize(newCapacity) 不会截断有效物品
    std::vector<entt::entity> activeItems;
    activeItems.reserve(requiredCapacity);
    for (auto entity : inv->items) {
        if (registry.valid(entity)) activeItems.push_back(entity);
    }
    
    if (putBackInInventory) {
        activeItems.push_back(bagItem);
    }

    // 重填 items
    inv->items.assign(newCapacity, entt::null);
    for (size_t i = 0; i < activeItems.size() && i < (size_t)newCapacity; ++i) {
        inv->items[i] = activeItems[i];
    }

    recalculateCapacity(registry, character);
    LOG_INFO("背包: 从槽位 {} 卸下了背包", slotIndex);
    return true;
}

void InventorySystem::recalculateCapacity(entt::registry &registry, entt::entity character)
{
    auto *inv = registry.try_get<InventoryComponent>(character);
    if (!inv)
        return;

    int total = InventoryComponent::BASE_CAPACITY;
    for (auto entity : inv->bag_slots)
    {
        if (registry.valid(entity))
        {
            if (auto *item = registry.try_get<ItemComponent>(entity))
            {
                total += item->bagCapacity;
            }
        }
    }
    inv->capacity = total;

    // 调整背包大小以匹配容量
    if ((int)inv->items.size() != total) {
        inv->items.resize(total, entt::null);
    }
}

bool InventorySystem::swapInventoryItemIntoEquipment(entt::registry &registry, entt::entity character, int sourceInventoryIndex, NoMoreDay::EquipmentSlot targetSlot)
{
    auto *inv = registry.try_get<InventoryComponent>(character);
    auto *equip = registry.try_get<EquipmentComponent>(character);

    if (!inv || !equip || sourceInventoryIndex < 0 || sourceInventoryIndex >= (int)inv->items.size())
    {
        return false;
    }

    entt::entity itemToEquip = inv->items[sourceInventoryIndex];
    if (!registry.valid(itemToEquip))
    {
        return false;
    }

    const auto inventoryBefore = inv->items;
    const auto equipmentBefore = equip->slots;
    entt::entity previouslyEquipped = equip->get(targetSlot);

    // --- [IMPORTANT] TRANSACTIONAL APPROACH ---
    // 1. Create a "hole" in the inventory by temporarily removing the source item.
    // This allows unequipItem (called during swapping) to find this slot as available.
    inv->items[sourceInventoryIndex] = entt::null;

    // 2. Call the regular equipItem. 
    // Since we just freed inv->items[sourceInventoryIndex], equipItem will use it for swapping.
    if (equipItem(registry, character, itemToEquip, targetSlot)) {
        if (registry.valid(previouslyEquipped)) {
             // Find where the unequipped item landed.
             auto it = std::find(inv->items.begin(), inv->items.end(), previouslyEquipped);
             if (it != inv->items.end() && it != inv->items.begin() + sourceInventoryIndex) {
                  // If it landed in a different empty slot, move it to our target source slot.
                  std::swap(*it, inv->items[sourceInventoryIndex]);
             } else if (it == inv->items.end()) {
                  // Edge case: if it somehow didn't land in inventory, force it into the hole.
              inv->items[sourceInventoryIndex] = previouslyEquipped;
             }
        }
        return true;
    }

    // 3. Rollback if failed (e.g., level requirement not met)
    inv->items = inventoryBefore;
    equip->slots = equipmentBefore;
    return false;
}

bool InventorySystem::moveEquippedItemToInventorySlot(entt::registry &registry, entt::entity character, NoMoreDay::EquipmentSlot sourceSlot, int targetInventoryIndex)
{
    auto *inv = registry.try_get<InventoryComponent>(character);
    auto *equip = registry.try_get<EquipmentComponent>(character);

    if (!inv || !equip || targetInventoryIndex < 0 || targetInventoryIndex >= (int)inv->items.size())
        return false;

    entt::entity itemToUnequip = equip->get(sourceSlot);
    if (!registry.valid(itemToUnequip))
        return false;

    entt::entity itemInTarget = inv->items[targetInventoryIndex];

    if (registry.valid(itemInTarget)) {
        // Targeted Swap Logic: 
        // We want to put itemInTarget into sourceSlot and itemToUnequip into targetInventoryIndex.
        
        // 1. Verify itemInTarget can be equipped in sourceSlot
        auto* itemInTargetComp = registry.try_get<ItemComponent>(itemInTarget);
        if (!itemInTargetComp) return false;

        // Perform transactional swap
        inv->items[targetInventoryIndex] = entt::null;
        equip->set(sourceSlot, entt::null);

        if (equipItem(registry, character, itemInTarget, sourceSlot)) {
            // Success. itemToUnequip is now in SOME inventory slot.
            // Find where it landed and swap with targetInventoryIndex if needed.
            auto it = std::find(inv->items.begin(), inv->items.end(), itemToUnequip);
            if (it != inv->items.end() && it != inv->items.begin() + targetInventoryIndex) {
                 // Move it to the target slot specifically
                 std::swap(*it, inv->items[targetInventoryIndex]);
            } else if (it == inv->items.end()) {
                // This shouldn't happen if equipItem succeeded
                inv->items[targetInventoryIndex] = itemToUnequip;
            }
            return true;
        }

        // Rollback
        inv->items[targetInventoryIndex] = itemInTarget;
        equip->set(sourceSlot, itemToUnequip);
        (void)SkillUnlockService::RebuildFromEquipment(registry, character);
        return false;
    } else {
        // Move to empty target slot: 先校验卸下后主副手组合仍然合法，
        // 避免拖拽卸装绕过 unequipItem 的双手武器检查。
        if (!IsHandCombinationLegalAfterUnequip(registry, *equip, character, sourceSlot))
        {
            LOG_WARN("背包: 无法移动槽位 {} 的装备 - 卸下后主副手组合非法", (int)sourceSlot);
            return false;
        }
        equip->set(sourceSlot, entt::null);
        inv->items[targetInventoryIndex] = itemToUnequip;
        (void)SkillUnlockService::RebuildFromEquipment(registry, character);
        (void)registry.get_or_emplace<StatsDirty>(character);
        return true;
    }
}

bool InventorySystem::moveBagItemToInventorySlot(entt::registry &registry, entt::entity character, int bagSlotIndex, int targetInventoryIndex)
{
    auto *inv = registry.try_get<InventoryComponent>(character);
    if (!inv || bagSlotIndex < 0 || bagSlotIndex >= InventoryComponent::MAX_BAG_SLOTS)
        return false;

    if (targetInventoryIndex < 0 || targetInventoryIndex >= (int)inv->items.size())
        return false;

    entt::entity bagToUnequip = inv->bag_slots[bagSlotIndex];
    if (!registry.valid(bagToUnequip))
        return false;

    entt::entity itemInTarget = inv->items[targetInventoryIndex];
    auto* itemInTargetComp = registry.try_get<ItemComponent>(itemInTarget);

    if (itemInTargetComp && itemInTargetComp->type == ItemType::Bag) {
        // Swap bags!
        // We need to bypass the capacity check in unequipBag for the swap duration
        // because we are adding a bag of similar or larger capacity immediately.
        
        // 1. Record old capacity to verify rollback if needed
        int oldCap = inv->capacity;
        
        // 2. Perform direct swap of entities
        inv->bag_slots[bagSlotIndex] = itemInTarget;
        inv->items[targetInventoryIndex] = bagToUnequip;
        
        // 3. Recalculate
        recalculateCapacity(registry, character);
        
        // 4. Verify if any items were truncated (shouldn't happen if capacities match or increase)
        // If the new bag has LESS capacity and we were full, this might be invalid.
        int occupied = 0;
        for (auto e : inv->items) if (registry.valid(e)) occupied++;
        
        if (occupied > inv->capacity) {
            // Rollback
            inv->bag_slots[bagSlotIndex] = bagToUnequip;
            inv->items[targetInventoryIndex] = itemInTarget;
            recalculateCapacity(registry, character);
            LOG_WARN("InventorySystem: Failed to swap bag - new capacity too low for current items.");
            return false;
        }

        LOG_INFO("InventorySystem: Swapped bags in slot {}.", bagSlotIndex);
        return true;
    } else if (!registry.valid(itemInTarget)) {
        // Move bag to empty slot (Standard unequipBag should handle this, but let's be explicit)
        if (unequipBag(registry, character, bagSlotIndex, false)) {
             inv->items[targetInventoryIndex] = bagToUnequip;
             return true;
        }
        return false;
    }

    return false;
}

bool InventorySystem::hasItem(entt::registry &registry, entt::entity character, uint32_t itemId)
{
    auto *inventory = registry.try_get<InventoryComponent>(character);
    if (!inventory)
        return false;

    for (auto entity : inventory->items)
    {
        auto *item = registry.try_get<ItemComponent>(entity);
        if (item && item->id == itemId)
            return true;
    }
    return false;
}

int InventorySystem::getItemCount(entt::registry &registry, entt::entity character, uint32_t itemId)
{
    auto *inventory = registry.try_get<InventoryComponent>(character);
    if (!inventory)
        return 0;

    int count = 0;
    for (auto entity : inventory->items)
    {
        auto *item = registry.try_get<ItemComponent>(entity);
        if (item && item->id == itemId)
        {
            count += item->quantity;
        }
    }
    return count;
}

void InventorySystem::organize(entt::registry &registry, entt::entity character)
{
    auto *inv = registry.try_get<InventoryComponent>(character);
    if (!inv || inv->items.empty())
        return;

    // 冷却检查
    if (inv->sortCooldown > 0.0f)
    {
        LOG_WARN("背包: 整理冷却中 ({:.1f}s)", inv->sortCooldown);
        return;
    }
    using namespace NoMoreDay::Constants::Item;
    inv->sortCooldown = SORT_COOLDOWN; // 设置1秒冷却

    LOG_INFO("背包: 开始整理角色 {} 的背包 (全局排序)", (uint32_t)character);

    // --- 1. 合并堆叠 (Stacking) ---
    std::map<uint32_t, std::vector<entt::entity>> itemGroups;
    for (entt::entity itemEntity : inv->items)
    {
        if (registry.valid(itemEntity))
        {
            if (auto *itemComp = registry.try_get<ItemComponent>(itemEntity))
            {
                if (itemComp->maxStack > 1)
                {
                    itemGroups[itemComp->id].push_back(itemEntity);
                }
            }
        }
    }

    for (auto &[id, entities] : itemGroups)
    {
        if (entities.size() <= 1)
            continue;

        for (size_t i = 0; i < entities.size(); ++i)
        {
            auto *targetItem = registry.try_get<ItemComponent>(entities[i]);
            if (!targetItem || targetItem->quantity >= targetItem->maxStack)
                continue;

            for (size_t j = i + 1; j < entities.size(); ++j)
            {
                auto *sourceItem = registry.try_get<ItemComponent>(entities[j]);
                if (!sourceItem || sourceItem->quantity <= 0)
                    continue;

                int space = targetItem->maxStack - targetItem->quantity;
                int amountToMove = std::min(space, sourceItem->quantity);

                if (amountToMove > 0)
                {
                    targetItem->quantity += amountToMove;
                    sourceItem->quantity -= amountToMove;
                }
                if (targetItem->quantity >= targetItem->maxStack)
                    break;
            }
        }
    }

    // --- 2. 收集有效物品并预取排序数据 (优化性能) ---
    struct ItemSortData
    {
        entt::entity entity;
        int type;
        int rarity;
        int slot;
        uint32_t id;
        int quantity;
    };

    std::vector<ItemSortData> sortList;
    sortList.reserve(inv->items.size());

    for (entt::entity itemEntity : inv->items)
    {
        if (!registry.valid(itemEntity))
            continue;

        auto *itemComp = registry.try_get<ItemComponent>(itemEntity);
        if (itemComp && itemComp->quantity > 0)
        {
            sortList.push_back({itemEntity,
                                (int)itemComp->type,
                                (int)itemComp->rarity,
                                (int)itemComp->slot,
                                itemComp->id,
                                itemComp->quantity});
        }
        else
        {
            // 销毁空/无效物品
            if (registry.valid(itemEntity))
                registry.destroy(itemEntity);
        }
    }

    // --- 3. 排序 ---
    std::sort(sortList.begin(), sortList.end(), [](const ItemSortData &a, const ItemSortData &b)
              {
        if (a.type != b.type) return a.type < b.type;
        if (a.rarity != b.rarity) return a.rarity > b.rarity; // 稀有度降序
        if (a.slot != b.slot) return a.slot < b.slot;
        if (a.id != b.id) return a.id < b.id;
        return a.quantity > b.quantity; });

    // --- 4. 重建 items 向量 ---
    std::vector<entt::entity> newItems;
    newItems.reserve(inv->capacity);

    for (const auto &data : sortList)
    {
        newItems.push_back(data.entity);
    }

    // 填充剩余的 null
    if (newItems.size() < (size_t)inv->capacity)
    {
        newItems.resize(inv->capacity, entt::null);
    }

    inv->items = std::move(newItems);

    LOG_INFO("背包: 整理完成 ({} 个物品)。", sortList.size());
}

bool InventorySystem::moveItem(entt::registry &registry, entt::entity character, int fromIndex, int toIndex)
{
    auto *inventory = registry.try_get<InventoryComponent>(character);
    if (!inventory || fromIndex < 0 || toIndex < 0 ||
        fromIndex >= (int)inventory->items.size() || toIndex >= (int)inventory->items.size())
    {
        return false;
    }
    if (fromIndex == toIndex || inventory->items[fromIndex] == entt::null)
    {
        return false;
    }
    if (inventory->items[toIndex] != entt::null)
    {
        return false; // 目标槽必须为空
    }
    inventory->items[toIndex] = inventory->items[fromIndex];
    inventory->items[fromIndex] = entt::null;
    LOG_INFO("背包: 移动物品到槽位 {}", toIndex);
    return true;
}

bool InventorySystem::swapItems(entt::registry &registry, entt::entity character, int indexA, int indexB)
{
    auto *inventory = registry.try_get<InventoryComponent>(character);
    if (!inventory || indexA < 0 || indexB < 0 ||
        indexA >= (int)inventory->items.size() || indexB >= (int)inventory->items.size())
    {
        return false;
    }
    if (indexA == indexB || inventory->items[indexA] == entt::null ||
        inventory->items[indexB] == entt::null)
    {
        return false;
    }
    std::swap(inventory->items[indexA], inventory->items[indexB]);
    LOG_INFO("背包: 交换槽位 {} 与 {}", indexA, indexB);
    return true;
}

bool InventorySystem::setItemLocked(entt::registry &registry, entt::entity character, entt::entity item, bool locked)
{
    if (!registry.valid(character) || !registry.valid(item))
    {
        return false;
    }
    auto *inventory = registry.try_get<InventoryComponent>(character);
    auto *equipment = registry.try_get<EquipmentComponent>(character);
    auto *itemComp = registry.try_get<ItemComponent>(item);
    if (!itemComp)
    {
        return false;
    }

    // 所有权校验：物品必须在角色的背包/包槽/装备槽内。
    bool owned = false;
    if (inventory)
    {
        owned = std::find(inventory->items.begin(), inventory->items.end(), item) !=
                    inventory->items.end() ||
                std::find(inventory->bag_slots.begin(), inventory->bag_slots.end(), item) !=
                    inventory->bag_slots.end();
    }
    if (!owned && equipment)
    {
        owned = std::find(equipment->slots.begin(), equipment->slots.end(), item) !=
                equipment->slots.end();
    }
    if (!owned)
    {
        LOG_WARN("背包: 锁定失败 - 物品不属于该角色");
        return false;
    }

    itemComp->isLocked = locked;
    LOG_INFO("背包: {} '{}'", locked ? "锁定" : "解锁", itemComp->name);
    return true;
}

namespace
{
// 拾荒者（3043）标记检查：实例或状态定义携带 Scavenger 均视为生效。
bool PlayerHasScavenger(const entt::registry &registry, entt::entity player)
{
    const auto *statuses = registry.try_get<SkillStatusComponent>(player);
    if (!statuses)
    {
        return false;
    }
    for (uint8_t i = 0; i < statuses->ClampedCount(); ++i)
    {
        const auto &inst = statuses->instances[i];
        if (inst.stacks <= 0)
        {
            continue;
        }
        if (inst.HasFlag(StatusFlags::Scavenger))
        {
            return true;
        }
        const auto *def = StatusSkillRegistry::Get().Get(inst.status_skill_id);
        if (def != nullptr && HasStatusFlag(def->status_flags, StatusFlags::Scavenger))
        {
            return true;
        }
    }
    return false;
}
} // namespace

void InventorySystem::update(entt::registry &registry, float dt)
{
    auto playerView = registry.view<PlayerTag, Position, InventoryComponent, CombatStats>();
    auto goldView = registry.view<GoldComponent, Position>();

    // 拾荒者自动吸附半径：10m，项目世界单位 1m = 100。
    constexpr float kScavengerPickupRange = 1000.0f;

    for (auto playerEntity : playerView)
    {
        const auto &playerPos = playerView.get<Position>(playerEntity);
        auto &inventory = playerView.get<InventoryComponent>(playerEntity);
        const auto &stats = playerView.get<CombatStats>(playerEntity);
        const bool scavenger = PlayerHasScavenger(registry, playerEntity);

        // 更新药水冷却
        if (inventory.potionCooldown > 0.0f)
        {
            inventory.potionCooldown -= dt;
        }
        // 更新整理冷却
        if (inventory.sortCooldown > 0.0f)
        {
            inventory.sortCooldown -= dt;
        }

        // 初始吸附范围：如果属性中的范围较小，则使用默认的 150.0f，方便测试和调整
        using namespace NoMoreDay::Constants::Item;
        float pickupRange = (stats.pickup_range > MIN_EFFECTIVE_PICKUP_RANGE) ? stats.pickup_range : DEFAULT_PICKUP_RANGE;
        if (scavenger)
        {
            pickupRange = std::max(pickupRange, kScavengerPickupRange);
        }
        float pickupRangeSq = pickupRange * pickupRange;

        for (auto goldEntity : goldView)
        {
            auto &goldPos = goldView.get<Position>(goldEntity);
            const auto &goldComp = goldView.get<GoldComponent>(goldEntity);

            float dx = playerPos.x - goldPos.x;
            float dy = playerPos.y - goldPos.y;
            float distSq = dx * dx + dy * dy;

            if (distSq < pickupRangeSq)
            {
                float dist = std::sqrt(distSq);

                // 吸附阈值 (例如 15 像素内自动拾取)
                if (dist < 15.0f)
                {
                    // 增加金币，防止溢出 (int 最大值)
                    long long newGold = (long long)inventory.gold + goldComp.amount;
                    if (newGold > std::numeric_limits<int>::max())
                        inventory.gold = std::numeric_limits<int>::max();
                    else
                        inventory.gold = (int)newGold;

                    // Visual Effect
                    auto effect = registry.create();
                    registry.emplace<Position>(effect, goldPos.x, goldPos.y);
                    VisualEffect vEffect;
                    vEffect.type = VisualEffectType::GoldSparkle;
                    vEffect.lifeTime = 0.3f;
                    vEffect.color = GOLD;
                    registry.emplace<VisualEffect>(effect, vEffect);

                    LOG_DEBUG("InventorySystem: Picked up {} gold. Total: {}", goldComp.amount, inventory.gold);
                    // 金币已入账、实体尚未销毁：此刻发拾取事件，仅正数金额有效。
                    if (goldComp.amount > 0)
                    {
                        CombatEventDispatcher::Dispatch(
                            registry, CombatEventFactory::CreateGoldPickup(
                                          playerEntity,
                                          static_cast<float>(goldComp.amount)));
                    }
                    registry.destroy(goldEntity);
                    systems::LootGridSystem::MarkDirty();
                }
                else
                {
                    // 磁力移动效果：距离越近速度越快
                    // 基础速度 400 + 距离加成
                    float speed = 400.0f + (pickupRange - dist) * 8.0f;
                    float moveX = (dx / dist) * speed * dt;
                    float moveY = (dy / dist) * speed * dt;

                    goldPos.x += moveX;
                    goldPos.y += moveY;
                }
            }
        }

        if (scavenger)
        {
            // 仅吸附材料，装备与其他掉落物仍走原有拾取流程。
            auto materialView = registry.view<ItemComponent, Position>();
            for (auto materialEntity : materialView)
            {
                const auto &itemComp = materialView.get<ItemComponent>(materialEntity);
                if (itemComp.type != ItemType::Material ||
                    registry.any_of<MapFragmentComponent>(materialEntity))
                {
                    continue;
                }
                auto &itemPos = materialView.get<Position>(materialEntity);
                const float dx = playerPos.x - itemPos.x;
                const float dy = playerPos.y - itemPos.y;
                const float distSq = dx * dx + dy * dy;
                if (distSq >= pickupRangeSq)
                {
                    continue;
                }
                const float dist = std::sqrt(distSq);
                if (dist < 15.0f)
                {
                    pickUpItem(registry, playerEntity, materialEntity);
                }
                else
                {
                    const float speed = 400.0f + (pickupRange - dist) * 8.0f;
                    itemPos.x += (dx / dist) * speed * dt;
                    itemPos.y += (dy / dist) * speed * dt;
                }
            }
        }
    }
}
