#pragma once

#include "game/foundation/components/TriggerSourceKind.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <entt/entity/entity.hpp>
#include <type_traits>

namespace NoMoreDay {

// 持久化长冷却条目：key = (source_kind, source_id, entry_id)。
struct PersistentCooldownSlot {
    TriggerSourceKind source_kind = TriggerSourceKind::None;
    uint32_t source_id = 0;
    uint32_t entry_id = 0;
    float remaining = 0.0f;
};

static_assert(std::is_trivially_copyable_v<PersistentCooldownSlot>,
              "PersistentCooldownSlot must be trivially copyable");
static_assert(std::is_standard_layout_v<PersistentCooldownSlot>,
              "PersistentCooldownSlot must be standard layout");

// 纯 POD 持久化长冷却组件：固定 16 槽，零堆分配。
// 满槽时由服务层记录 LOG_WARN 并拒绝新增/重置；remaining 递减下限为 0，
// 到期条目在后续 Set 前由 PruneExpired 回收槽位。
struct PersistentCooldownComponent {
    static constexpr uint8_t kMaxEntries = 16;
    static constexpr uint8_t kMaxSlots = kMaxEntries;

    std::array<PersistentCooldownSlot, kMaxEntries> slots{};
    uint8_t count = 0;

    void Clear() { count = 0; }

    [[nodiscard]] uint8_t ClampedCount() const {
        return count > kMaxEntries ? kMaxEntries : count;
    }

    [[nodiscard]] PersistentCooldownSlot *
    Find(const TriggerSourceKind source_kind, const uint32_t source_id,
         const uint32_t entry_id) {
        const uint8_t n = ClampedCount();
        for (uint8_t i = 0; i < n; ++i) {
            const auto &slot = slots[i];
            if (slot.source_kind == source_kind && slot.source_id == source_id &&
                slot.entry_id == entry_id) {
                return &slots[i];
            }
        }
        return nullptr;
    }

    [[nodiscard]] const PersistentCooldownSlot *
    Find(const TriggerSourceKind source_kind, const uint32_t source_id,
         const uint32_t entry_id) const {
        const uint8_t n = ClampedCount();
        for (uint8_t i = 0; i < n; ++i) {
            const auto &slot = slots[i];
            if (slot.source_kind == source_kind && slot.source_id == source_id &&
                slot.entry_id == entry_id) {
                return &slots[i];
            }
        }
        return nullptr;
    }

    [[nodiscard]] bool GetRemaining(const TriggerSourceKind source_kind,
                                    const uint32_t source_id,
                                    const uint32_t entry_id,
                                    float &out_remaining) const {
        const auto *slot = Find(source_kind, source_id, entry_id);
        if (slot == nullptr) {
            return false;
        }
        out_remaining = slot->remaining;
        return true;
    }

    // 移除 remaining <= 0 的到期条目，回收槽位；返回移除数量。
    uint32_t PruneExpired() {
        const uint8_t n = ClampedCount();
        uint8_t write = 0;
        uint32_t removed = 0;
        for (uint8_t i = 0; i < n; ++i) {
            if (slots[i].remaining <= 0.0f) {
                ++removed;
                continue;
            }
            if (write != i) {
                slots[write] = slots[i];
            }
            ++write;
        }
        count = write;
        return removed;
    }

    // 写入或更新冷却。满槽时拒绝（包含对既有条目的重置），既有数据不变。
    bool SetOrUpdate(const TriggerSourceKind source_kind,
                     const uint32_t source_id, const uint32_t entry_id,
                     const float remaining) {
        PruneExpired();
        const uint8_t n = ClampedCount();
        if (n >= kMaxEntries) {
            return false;
        }
        const float clamped = std::max(0.0f, remaining);
        for (uint8_t i = 0; i < n; ++i) {
            auto &slot = slots[i];
            if (slot.source_kind == source_kind && slot.source_id == source_id &&
                slot.entry_id == entry_id) {
                slot.remaining = clamped;
                return true;
            }
        }
        slots[n] = PersistentCooldownSlot{
            .source_kind = source_kind,
            .source_id = source_id,
            .entry_id = entry_id,
            .remaining = clamped,
        };
        count = static_cast<uint8_t>(n + 1);
        return true;
    }

    bool Remove(const TriggerSourceKind source_kind, const uint32_t source_id,
                const uint32_t entry_id) {
        const uint8_t n = ClampedCount();
        for (uint8_t i = 0; i < n; ++i) {
            const auto &slot = slots[i];
            if (slot.source_kind == source_kind && slot.source_id == source_id &&
                slot.entry_id == entry_id) {
                for (uint8_t j = i; j + 1 < n; ++j) {
                    slots[j] = slots[j + 1];
                }
                --count;
                return true;
            }
        }
        return false;
    }

    // 递减所有冷却，remaining 下限钳制为 0；返回剩余时间发生变化的条目数。
    uint32_t Tick(const float dt) {
        const uint8_t n = ClampedCount();
        if (dt <= 0.0f) {
            return 0;
        }
        uint32_t changed = 0;
        for (uint8_t i = 0; i < n; ++i) {
            auto &remaining = slots[i].remaining;
            if (remaining > 0.0f) {
                remaining = std::max(0.0f, remaining - dt);
                ++changed;
            }
        }
        return changed;
    }
};

static_assert(std::is_trivially_copyable_v<PersistentCooldownComponent>,
              "PersistentCooldownComponent must be trivially copyable");
static_assert(std::is_standard_layout_v<PersistentCooldownComponent>,
              "PersistentCooldownComponent must be standard layout");

} // namespace NoMoreDay
