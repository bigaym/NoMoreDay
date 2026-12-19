#include "game/foundation/data/SkillScrollRegistry.hpp"

#include "core/logging/Logger.hpp"
#include "game/foundation/components/skill/SkillIds.hpp"

#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>

namespace NoMoreDay::data {

namespace {

using json = nlohmann::json;

[[nodiscard]] bool ParseTier(const std::string &value, SkillScrollTier &out) {
  if (value == "basic_projectile") {
    out = SkillScrollTier::BasicProjectile;
    return true;
  }
  if (value == "chain_area") {
    out = SkillScrollTier::ChainArea;
    return true;
  }
  if (value == "channel_skyfall") {
    out = SkillScrollTier::ChannelSkyfall;
    return true;
  }
  return false;
}

} // namespace

SkillScrollRegistry &SkillScrollRegistry::Get() {
  static SkillScrollRegistry instance;
  return instance;
}

bool SkillScrollRegistry::LoadFromJson(const std::string &path) {
  namespace fs = std::filesystem;
  if (!fs::exists(path)) {
    LOG_ERROR("SkillScrollRegistry: file not found {}", path);
    return false;
  }

  std::ifstream in(path, std::ios::binary);
  if (!in.is_open()) {
    LOG_ERROR("SkillScrollRegistry: failed to open {}", path);
    return false;
  }

  json doc;
  try {
    in >> doc;
  } catch (const std::exception &e) {
    LOG_ERROR("SkillScrollRegistry: JSON parse failed {}: {}", path, e.what());
    return false;
  }

  if (doc.value("schema_version", 0) != 1) {
    LOG_ERROR("SkillScrollRegistry: unsupported schema_version in {}", path);
    return false;
  }
  if (!doc.contains("scrolls") || !doc.at("scrolls").is_array()) {
    LOG_ERROR("SkillScrollRegistry: missing scrolls array in {}", path);
    return false;
  }

  std::vector<SkillScrollData> loaded;
  std::unordered_map<std::uint32_t, std::size_t> by_id;
  std::unordered_map<std::uint32_t, std::size_t> by_skill;
  loaded.reserve(doc.at("scrolls").size());

  for (const auto &entry : doc.at("scrolls")) {
    if (!entry.is_object()) {
      LOG_ERROR("SkillScrollRegistry: scroll entry is not an object in {}", path);
      return false;
    }

    SkillScrollData scroll;
    scroll.id = entry.value("id", 0u);
    scroll.skill_id = entry.value("skill_id", 0u);
    scroll.price = entry.value("price", 0);
    scroll.name_key = entry.value("name_key", std::string{});
    scroll.desc_key = entry.value("desc_key", std::string{});
    scroll.icon_id = entry.value("icon_id", scroll.id);
    if (!ParseTier(entry.value("tier", std::string{}), scroll.tier)) {
      LOG_ERROR("SkillScrollRegistry: invalid tier for scroll {}", scroll.id);
      return false;
    }

    if (scroll.id == 0 || !IsAuxActiveSkillId(scroll.skill_id) ||
        scroll.price <= 0 || scroll.name_key.empty() || scroll.desc_key.empty()) {
      LOG_ERROR("SkillScrollRegistry: invalid scroll entry id={} skill={} price={}",
                scroll.id, scroll.skill_id, scroll.price);
      return false;
    }
    if (by_id.contains(scroll.id) || by_skill.contains(scroll.skill_id)) {
      LOG_ERROR("SkillScrollRegistry: duplicate scroll id/skill id {} / {}",
                scroll.id, scroll.skill_id);
      return false;
    }

    by_id.emplace(scroll.id, loaded.size());
    by_skill.emplace(scroll.skill_id, loaded.size());
    loaded.push_back(std::move(scroll));
  }

  scrolls_ = std::move(loaded);
  index_by_id_ = std::move(by_id);
  index_by_skill_ = std::move(by_skill);
  LOG_INFO("SkillScrollRegistry: loaded {} skill scrolls from {}", scrolls_.size(),
           path);
  return true;
}

void SkillScrollRegistry::Clear() {
  scrolls_.clear();
  index_by_id_.clear();
  index_by_skill_.clear();
}

const SkillScrollData *
SkillScrollRegistry::GetScrollById(std::uint32_t scroll_id) const {
  const auto it = index_by_id_.find(scroll_id);
  return it == index_by_id_.end() ? nullptr : &scrolls_[it->second];
}

const SkillScrollData *
SkillScrollRegistry::GetScrollBySkillId(std::uint32_t skill_id) const {
  const auto it = index_by_skill_.find(skill_id);
  return it == index_by_skill_.end() ? nullptr : &scrolls_[it->second];
}

} // namespace NoMoreDay::data