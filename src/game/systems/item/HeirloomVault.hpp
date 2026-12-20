// src/game/systems/item/HeirloomVault.hpp
// 传家宝宝库管理系统 - 处理跨存档的传家宝存储与加载
#pragma once

#include "game/foundation/components/HeirloomComponent.hpp"
#include "game/foundation/components/ItemComponent.hpp"
#include "game/foundation/components/HeirloomScaling.hpp"
#include <concepts>
#include <string>
#include <string_view>
#include <vector>
#include <span>

namespace NoMoreDay {

/// @brief 传家宝数据结构
/// @details 包含 ItemComponent 的核心数据和 HeirloomComponent 的元数据
struct HeirloomData {
  ItemComponent item;
  HeirloomComponent heirloom;
  /// 权威存储槽位索引（供封存/移除/发放按槽位回写）
  uint16_t slot_index{0};

  // 用于 UI 显示的预计算字段
  float effective_power_at_level_1{0.0f};
  float effective_power_at_level_50{0.0f};
};

/// @brief 传家宝宝库管理器
/// @details 管理传家宝内存数据（持久化由 ItemStorageService 二进制单轨统一接管）
class HeirloomVault {
public:
  HeirloomVault() = default;

  /// 最大传家宝数量
  static constexpr size_t kMaxHeirlooms = 20;

  /// 获取所有传家宝 (只读)
  [[nodiscard]] std::span<const HeirloomData> getHeirlooms() const noexcept {
    return m_heirlooms;
  }

  /// 获取传家宝数量
  [[nodiscard]] size_t size() const noexcept { return m_heirlooms.size(); }

  /// 检查宝库是否已满
  [[nodiscard]] bool isFull() const noexcept {
    return m_heirlooms.size() >= kMaxHeirlooms;
  }

  /// 清空视图（重建只读缓存前调用）
  void clear() noexcept { m_heirlooms.clear(); }

  /// 整体替换视图数据（仅供权威存储重建函数使用）
  void replaceAll(std::vector<HeirloomData> heirlooms) {
    m_heirlooms = std::move(heirlooms);
  }

  /// 获取指定传家宝
  [[nodiscard]] const HeirloomData *getHeirloom(size_t index) const noexcept {
    if (index >= m_heirlooms.size()) {
      return nullptr;
    }
    return &m_heirlooms[index];
  }

private:
  std::vector<HeirloomData> m_heirlooms;
};

class ItemStorageService;

/// 从 ItemStorageService 权威存储重建传家宝宝库只读视图。
HeirloomVault BuildHeirloomVaultView(const ItemStorageService &storage);

} // namespace NoMoreDay
