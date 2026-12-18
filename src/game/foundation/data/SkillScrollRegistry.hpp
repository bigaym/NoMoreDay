#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace NoMoreDay::data {

// 学习卷轴价格阶梯：价格由数据表给出，代码只负责归类语义（不在代码里写死金额）。
enum class SkillScrollTier : std::uint8_t {
  BasicProjectile = 0, // 基础投射/位移
  ChainArea = 1,       // 连锁/区域
  ChannelSkyfall = 2,  // 引导/天降
};

// 城镇训练师出售的一条学习卷轴定义（assets/data/skill_scrolls.json）。
struct SkillScrollData {
  std::uint32_t id = 0;       // 卷轴 id（与本阶段技能 id 一一对应，便于存档/测试定位）
  std::uint32_t skill_id = 0; // 解锁的拓展主动技能 id（1000..1999）
  SkillScrollTier tier = SkillScrollTier::BasicProjectile;
  std::int32_t price = 0; // 购买价（金币）；返还价恒为其一半
  std::string name_key;   // 显示名（当前项目无 i18n 系统，字段直接存放本地化文本）
  std::string desc_key;   // 显示描述
  std::uint32_t icon_id = 0;

  // 重复卷轴折金：50% 售价向下取整（设计 §3.5.3 的经济闭环）。
  [[nodiscard]] std::int32_t RefundPrice() const noexcept { return price / 2; }
};

// 学习卷轴注册表。数据表缺失或解析失败时 LoadFromJson 返回 false，由调用方阻断启动。
class SkillScrollRegistry {
public:
  static SkillScrollRegistry &Get();

  bool LoadFromJson(const std::string &path);
  void Clear();

  [[nodiscard]] const SkillScrollData *GetScrollById(std::uint32_t scroll_id) const;
  [[nodiscard]] const SkillScrollData *
  GetScrollBySkillId(std::uint32_t skill_id) const;
  [[nodiscard]] const std::vector<SkillScrollData> &GetAllScrolls() const {
    return scrolls_;
  }
  [[nodiscard]] std::size_t Size() const noexcept { return scrolls_.size(); }

private:
  std::vector<SkillScrollData> scrolls_;
  std::unordered_map<std::uint32_t, std::size_t> index_by_id_;
  std::unordered_map<std::uint32_t, std::size_t> index_by_skill_;
};

} // namespace NoMoreDay::data