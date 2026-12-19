#include "TestCommon.hpp"

#include "core/logging/Logger.hpp"
#include "game/contracts/impl/CombatEventDispatcher.hpp"
#include "game/contracts/CombatHooks.hpp"
#include "game/contracts/ModifierWatchHooks.hpp"
#include "game/contracts/SkillStatSourceContributor.hpp"
#include "game/contracts/DamageResolutionHooks.hpp"
#include "game/contracts/AilmentResolutionHooks.hpp"
#include "game/contracts/impl/CombatTelemetry.hpp"
#include "game/contracts/impl/ProcBudgetManager.hpp"
#include "game/contracts/impl/StatsSystem.hpp"
#include "game/foundation/data/SkillMechanicsRegistry.hpp"
#include "game/foundation/data/SkillRegistry.hpp"
#include "game/foundation/data/StatusSkillRegistry.hpp"
#include "game/systems/item/ItemFactory.hpp"
#include "game/systems/modifier/ModifierRuntimeRegistry.hpp"

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <span>
#include <system_error>
#include <utility>
#include <vector>

// 从构建产物强制重载 Modifier Runtime V3 registry。
// 该 registry 是进程级单例，可能被其它用例注入的合成数据覆盖；
// 依赖真实生成数据的用例（地图/怪物适配器、AttributePipeline、怪物词缀行为）
// 应在用例开始时显式重载，避免受执行顺序影响。
//
// 失败原因区分“资产缺失”与“解析失败”并各自 WARN 输出，便于在未生成 .bin
// 的机器上定位；资产缺失时提示先运行生成脚本。
bool ReloadModifierRuntimeFromAsset() {
  constexpr const char *kAssetPath = "assets/generated/modifier_runtime_v3.bin";
  NoMoreDay::ModifierRuntimeRegistry &registry =
      NoMoreDay::ModifierRuntimeRegistry::Get();

  std::error_code ec;
  if (!std::filesystem::exists(kAssetPath, ec)) {
    DOCTEST_WARN_MESSAGE(
        false, "modifier runtime asset missing: " << kAssetPath
               << " (run: python scripts/gen_modifier_runtime.py --build)");
    return false;
  }

  if (!registry.Reload(kAssetPath)) {
    DOCTEST_WARN_MESSAGE(
        false, "modifier runtime asset failed to parse: " << kAssetPath);
    return false;
  }

  return true;
}

ModifierRuntimeRestoreGuard::ModifierRuntimeRestoreGuard() {
  (void)ReloadModifierRuntimeFromAsset();
}

ModifierRuntimeRestoreGuard::~ModifierRuntimeRestoreGuard() {
  (void)ReloadModifierRuntimeFromAsset();
}

LoggerScope::LoggerScope() { tools::Logger::Init(); }

LoggerScope::~LoggerScope() { /* tools::Logger::Shutdown(); */ }

TestSetupScope::TestSetupScope() {
  SnapshotSettingsFile();
  tools::Logger::Init();
  ItemFactory::initialize();
  ProcBudgetManager::Get().ResetForTests();
  CombatEventDispatcher::Init();
  RegisterCombatDomainHooks();
  RegisterSkillStatSourceContributor();
  RegisterModifierRuntimeWatchHooks();
  CombatTelemetry::Get().ResetForTests();
  CombatTelemetry::Get().SetRuntimeEnabled(false);
  StatsSystem::Reset(); // Clear static cache from previous tests
  ResetSkillRegistries();
  (void)ReloadModifierRuntimeFromAsset();
}

TestSetupScope::~TestSetupScope() {
  ProcBudgetManager::Get().ResetForTests();
  CombatTelemetry::Get().ResetForTests();
  CombatTelemetry::Get().SetRuntimeEnabled(false);
  StatsSystem::Reset(); // Clean up
  ResetSkillRegistries();
  (void)ReloadModifierRuntimeFromAsset();
  RestoreSettingsFileIfChanged();
  // 测试用例可能主动清空 Hook 验证未注册降级路径，作用域结束时恢复显式注册，
  // 避免后续未创建夹具的用例继承空注册状态。
  RegisterCombatDomainHooks();
  RegisterSkillStatSourceContributor();
  RegisterModifierRuntimeWatchHooks();
  // tools::Logger::Shutdown();
}

void TestSetupScope::SnapshotSettingsFile() {
  std::error_code ec;
  if (!std::filesystem::exists(kSettingsFilePath, ec)) {
    return; // 原本不存在：析构时清理用例新建的文件。
  }
  m_settingsFileExisted = true;
  const std::uintmax_t expectedSize =
      std::filesystem::file_size(kSettingsFilePath, ec);
  if (ec) {
    m_settingsSnapshotAbandoned = true; // 无法取得大小：放弃快照（原文件保持不动）。
    return;
  }
  std::ifstream in(kSettingsFilePath, std::ios::binary);
  if (!in.is_open()) {
    m_settingsSnapshotAbandoned = true; // 存在但不可读：放弃快照（原文件保持不动）。
    return;
  }
  m_settingsFileBytes.assign(std::istreambuf_iterator<char>(in),
                             std::istreambuf_iterator<char>());
  // istreambuf_iterator 遇 I/O 错误会静默结束，可能只读到半截；必须按文件大小
  // 校验完整性，否则析构时会用残缺快照覆盖原文件（正是本守卫要防的损坏）。
  if (in.bad() || m_settingsFileBytes.size() != expectedSize) {
    m_settingsFileBytes.clear();
    m_settingsSnapshotAbandoned = true;
    return;
  }
  in.close();
}

void TestSetupScope::RestoreSettingsFileIfChanged() const {
  if (!m_settingsFileExisted) {
    std::error_code ec;
    std::filesystem::remove(kSettingsFilePath, ec);
    if (ec) {
      DOCTEST_WARN_MESSAGE(false, "settings.json cleanup failed: "
                                      << ec.message()
                                      << "; remove it manually");
    }
    return;
  }
  if (m_settingsSnapshotAbandoned) {
    DOCTEST_WARN_MESSAGE(
        false, "settings.json snapshot unavailable; run: git checkout -- "
               << kSettingsFilePath);
    return;
  }
  std::vector<char> currentBytes;
  std::ifstream in(kSettingsFilePath, std::ios::binary);
  if (in.is_open()) {
    currentBytes.assign(std::istreambuf_iterator<char>(in),
                        std::istreambuf_iterator<char>());
    if (currentBytes == m_settingsFileBytes) {
      return; // 内容未变：保持文件原样，避免刷新 mtime 并掩盖真实改动。
    }
  }
  // 内容被用例改写（或文件已被删除）时恢复快照字节。
  std::ofstream out(kSettingsFilePath, std::ios::binary | std::ios::trunc);
  if (!out.is_open()) {
    DOCTEST_WARN_MESSAGE(
        false, "settings.json restore failed to open; run: git checkout -- "
               << kSettingsFilePath);
    return;
  }
  out.write(m_settingsFileBytes.data(),
            static_cast<std::streamsize>(m_settingsFileBytes.size()));
  out.flush();
  if (!out.good()) {
    DOCTEST_WARN_MESSAGE(false, "settings.json restore failed; run: git checkout -- "
                                    << kSettingsFilePath);
  }
}

void TestSetupScope::ResetSkillRegistries() {
  // 机制数值表提供专用测试复位接口；技能行为表仅由静态初始化注册，
  // 无按用例可变数据，故无需（也不可）在此清空。
  data::SkillMechanicsRegistry::Get().ResetForTests();
  // 技能数据表没有独立清空接口，用权威数据重载以清除用例注册的临时技能与技能树。
  // LoadFromJson 无返回值：加载失败会静默清空数据表，故显式断言非空防止空跑。
  SkillRegistry::Get().LoadFromJson("assets/data/skills.json");
  CHECK_FALSE(SkillRegistry::Get().GetAllSkills().empty());
  // 重载权威主动技能表后追加正式扩展技能（1001..2003），保证全量测试可用。
  std::error_code aux_ec;
  if (std::filesystem::exists("assets/data/aux_skills.json", aux_ec)) {
    CHECK(SkillRegistry::Get().LoadAuxSkillsFromJson(
        "assets/data/aux_skills.json"));
  }
  // 状态技能注册表同样为进程级单例，测试注入的 fixture 必须显式清除。
  StatusSkillRegistry::Get().Clear();
  std::error_code status_ec;
  if (std::filesystem::exists("assets/data/status_skills.json", status_ec)) {
    CHECK(StatusSkillRegistry::Get().LoadFromJson(
        "assets/data/status_skills.json"));
  }
}
