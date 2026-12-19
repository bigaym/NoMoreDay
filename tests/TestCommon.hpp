#pragma once

#include "doctest.h"

#include <cstdint>
#include <vector>

using namespace NoMoreDay;

// 测试公共夹具仅暴露声明；业务依赖与实现集中在 TestCommon.cpp，
// 避免所有测试翻译单元经由本头传递包含核心游戏模块。
bool ReloadModifierRuntimeFromAsset();

// 测试隔离：构造与析构都重载正式 UMR 运行时，避免合成记录污染后续用例。
struct ModifierRuntimeRestoreGuard {
  ModifierRuntimeRestoreGuard();
  ~ModifierRuntimeRestoreGuard();
};

// RAII Helper for Logger
struct LoggerScope {
  LoggerScope();
  ~LoggerScope();
};

// 进程级测试状态初始化与隔离夹具。
struct TestSetupScope {
  TestSetupScope();
  ~TestSetupScope();

private:
  static constexpr const char *kSettingsFilePath = "settings.json";

  void SnapshotSettingsFile();
  void RestoreSettingsFileIfChanged() const;
  static void ResetSkillRegistries();

  bool m_settingsFileExisted = false;
  bool m_settingsSnapshotAbandoned = false;
  std::vector<char> m_settingsFileBytes;
};
