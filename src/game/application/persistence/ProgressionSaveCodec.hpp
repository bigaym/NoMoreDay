#pragma once
#include "game/foundation/data/SaveData.hpp"
#include <nlohmann/json.hpp>

namespace NoMoreDay {

// 进度存档 JSON 编解码，与 SaveManager 的异步 IO 依赖解耦。
class ProgressionSaveCodec {
public:
  static nlohmann::json BuildProgressionJson(const CharacterSaveData &charData);
  static CharacterSaveData ParseProgressionJson(const nlohmann::json &progJson);
};

} // namespace NoMoreDay
