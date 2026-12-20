#pragma once
#include "game/application/persistence/ProgressionSaveCodec.hpp"
#include "game/systems/item/storage/ItemPersistenceCodec.hpp"
#include "game/systems/item/storage/ItemStorageService.hpp"
#include <entt/entt.hpp>
#include <nlohmann/json.hpp>
#include <future>
#include <memory>
#include <string>

namespace tf { class Executor; }

namespace NoMoreDay {

struct GlobalSaveState;

struct SharedContext;
struct InventoryComponent;

// 将新局待发放的传家宝副本从宝库投影到角色背包，并清除待发放状态。
entt::entity ConsumePendingHeirloomGrant(entt::registry &registry,
                                         SharedContext &context,
                                         InventoryComponent &inventory);

// 将存储层物品实例投影为 ECS 物品实体（含激活传家宝组件）。
entt::entity ProjectStoredItemToEcs(entt::registry &registry,
                                    const ItemStorageService &storage,
                                    ItemHandle handle);

// 将单个 ECS 物品及其 socket 子树完整同步到权威存储，返回稳定句柄。
bool SyncEcsItemToStorage(entt::registry &registry,
                          ItemStorageService &storage,
                          entt::entity itemEntity,
                          ItemHandle &outHandle);

// 将 ECS 背包/装备完整同步回单轨存储（含 sockets、side table 与传家宝快照）。
// 返回 false 表示检测到循环/越界/存储写入失败，调用方应中止保存。
bool SyncRuntimeInventoryAndEquipmentToStorage(entt::registry &registry,
                                               ItemStorageService &storage);

/**
 * @brief Manages the persistence of game saves (Serialization, Asynchronous I/O).
 * 承载二进制单轨持久化 (.nmd)。
 */
class SaveManager {
public:
  SaveManager() = default;

  void Initialize(tf::Executor *executor, ItemStorageService *itemStorage = nullptr) {
    m_executor = executor;
    if (itemStorage != nullptr) {
      m_itemStorage = itemStorage;
    }
  }
  bool IsInitialized() const { return m_executor != nullptr; }

  void SetItemStorageService(ItemStorageService *service) noexcept {
    m_itemStorage = service;
  }

  ItemStorageService *GetItemStorageService(entt::registry *registry = nullptr) noexcept;

  /**
   * @brief Snapshots the current game state and writes it to a file asynchronously (.nmd binary).
   */
  std::future<bool> saveCharacterAsync(entt::registry &registry, int slotIndex);

  /**
   * @brief Loads a character save from a file (.nmd binary, with .bak support) and restores it into the registry.
   */
  bool loadCharacter(entt::registry &registry, int slotIndex);

  /**
   * @brief Creates a deep-copy DTO of the current character state.
   */
  CharacterSaveData createSnapshot(entt::registry &registry);

  /**
   * @brief Restores the ECS world from a SaveData DTO.
   * @param registry ECS 注册表
   * @param data 角色存档数据
   */
  void restoreFromSnapshot(entt::registry &registry,
                           const CharacterSaveData &data);

  static nlohmann::json BuildProgressionJson(const CharacterSaveData &charData) {
    return ProgressionSaveCodec::BuildProgressionJson(charData);
  }
  static CharacterSaveData ParseProgressionJson(const nlohmann::json &progJson) {
    return ProgressionSaveCodec::ParseProgressionJson(progJson);
  }

  // Global Save
  bool loadGlobal(entt::registry &registry);
  std::future<bool> saveGlobalAsync(entt::registry &registry);
  bool flushGlobalSaveSync(entt::registry &registry);

  void SetSaveDirectory(std::string dir) { m_saveDirectory = std::move(dir); }
  const std::string &GetSaveDirectory() const noexcept { return m_saveDirectory; }

  static bool restoreSharedStashFrom(ItemStorageService &target,
                                     const ItemStorageService &source);
  static bool restoreHeirloomVaultFrom(ItemStorageService &target,
                                       const ItemStorageService &source);

private:
  tf::Executor *m_executor = nullptr;
  ItemStorageService *m_itemStorage = nullptr;
  std::string m_saveDirectory = "saves";
  std::atomic<bool> m_isSaving{false};
  std::shared_ptr<GlobalSaveState> m_globalSaveState;
  // 全局档加载失败后进入保护态：在显式重新加载成功前拒绝覆盖原档。
  bool m_globalLoadFailed = false;

  std::string getSavePath(int slotIndex) const;
  std::string getTempPath(int slotIndex) const;
  std::string getBackupPath(int slotIndex) const;
  std::string getGlobalSavePath() const;
  std::string getGlobalBackupPath() const;
  std::string getGlobalTempPath() const;
};

} // namespace NoMoreDay
