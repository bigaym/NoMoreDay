#pragma once

#include <array>
#include <cstdint>

namespace NoMoreDay::render::skillfx {

// 技能 VFX 预算槽布局：
// - 0..9          旧版专精技快速路，保持原有按 skillId 直接索引的语义；
// - 10..73        64 槽固定容量映射池，承载 1000..2999 等数据驱动技能；
// - 74            独立溢出兜底槽，池满后所有新技能共享，避免事件被静默吞掉。
inline constexpr uint32_t kLegacyBudgetSlots = 10u;
inline constexpr uint32_t kMappedBudgetSlots = 64u;
inline constexpr uint32_t kOverflowBudgetSlot =
    kLegacyBudgetSlots + kMappedBudgetSlots;
inline constexpr uint32_t kBudgetSlotCapacity = kOverflowBudgetSlot + 1u;

// 零堆、固定容量的技能到预算槽映射表。所有状态内联在对象中，
// 运行期只做两次长度固定的线性扫描，不分配内存。
class SkillVfxBudgetPool {
public:
  // 解析技能对应的预算槽位：
  // - skillId < 10 直接返回原值（快速路，保持既有索引）；
  // - 已登记技能返回其固定槽位；
  // - 未登记技能占用第一个空槽；
  // - 池满时返回溢出兜底槽。
  // 返回值恒小于 kBudgetSlotCapacity，因此调用方不会因越界而丢弃事件。
  [[nodiscard]] uint32_t ResolveSlot(const uint32_t skillId) {
    if (skillId < kLegacyBudgetSlots) {
      return skillId;
    }
    for (uint32_t i = 0; i < kMappedBudgetSlots; ++i) {
      if (m_mappedSkillIds[i] == skillId) {
        return kLegacyBudgetSlots + i;
      }
    }
    for (uint32_t i = 0; i < kMappedBudgetSlots; ++i) {
      if (m_mappedSkillIds[i] == 0u) {
        m_mappedSkillIds[i] = skillId;
        return kLegacyBudgetSlots + i;
      }
    }
    m_overflowUsed = true;
    return kOverflowBudgetSlot;
  }

  // 读取并清除溢出告警标志，保证调用方只记录一次 LOG_WARN。
  [[nodiscard]] bool TakeOverflowNotice() {
    const bool noticed = m_overflowUsed;
    m_overflowUsed = false;
    return noticed;
  }

  void Reset() {
    m_mappedSkillIds.fill(0u);
    m_overflowUsed = false;
  }

  [[nodiscard]] uint32_t MappedSkillCount() const {
    uint32_t count = 0u;
    for (const uint32_t skillId : m_mappedSkillIds) {
      if (skillId != 0u) {
        ++count;
      }
    }
    return count;
  }

private:
  // 0 表示空槽；skillId == 0 的事件在提交边界已被拦截，不会进入此表。
  std::array<uint32_t, kMappedBudgetSlots> m_mappedSkillIds = {};
  bool m_overflowUsed = false;
};

} // namespace NoMoreDay::render::skillfx
