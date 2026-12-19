#pragma once
#include <array>
#include <vector>
#include <cstdint>
#include "raylib.h"
#include "../data/MapAffix.hpp"
#include "../data/MosaicData.hpp" 
#include "game/foundation/data/BiomeTypes.hpp"

namespace NoMoreDay {

// Serialization for BiomeID

// Serialization for ResonanceResult (as it was missing in MosaicData.hpp)

struct ActiveDimensionalState {
    // Identity
    bool isActive = false;
    uint32_t seed = 0;         // Map Generation Seed (Crucial for consistent terrain)
    
    // Configuration
    BiomeID biome = BiomeID::None;
    int depthLevel = 1;
    int selectedBaseLevel = 1; // User-selected base level from Town (Max: Player+10)
    
    // The Calculated Affixes and Rewards
    ResonanceResult resonance; 
    std::vector<MapAffix> explicitAffixes; // Specific Gameplay Modifiers (Decaying)
    std::vector<AggregatedAffix> aggregatedAffixes; // Cached aggregated view for UI
    
    // Derived Rewards (Calculated once upon activation)
    int difficultyScore = 0;
    float calculatedRarity = 0.0f;   // 1.0 = +100%
    float calculatedQuantity = 0.0f; // 1.0 = +100%

    // Dungeon Structure
    int maxDepth = 3;          // Standard Mosaic = 3 Levels
    int currentDepth = 1;

    // State Tracking
    int killCounter = 0;
    bool isBossKilled = false;
    bool isCompleted = false;
    Vector2 lastExitPosition{0.0f, 0.0f}; // Last known position before returning to town

    // Source Data (for UI viewing and Persistence)
    // gridSnapshots stores the POD data of fragments for decay calculation after reload.
    std::array<FragmentSnapshot, 9> gridSnapshots;
    
    // Runtime only grid (stores entities)
    MosaicGrid sourceGrid;
};

// JSON Serialization

struct RiftCompletionPromptState {
    bool isPending = false;
};

// 梦魇层间过渡触发标签：由传送门系统写入，GameplayState 消费并推入模态层间界面。
struct PendingNightmareFloorTag {};

// 短时玩法通知（死亡结算、层间推进等），由 HUD 绘制并随 OnUpdate 倒计时移除。
struct GameplayNoticeState {
    std::string text;
    float remaining = 0.0f;
};

// 死亡结算请求：由 CombatSystem 写入，GameplayState 在场景切换前统一消费落盘。
struct PendingDeathSettlement {
    uint32_t floorReached = 0;
    uint32_t corruption = 0;
    float peakDps = 0.0f;
    bool wasNightmare = false;
};

// 梦魇运行时只读快照：置于 registry.ctx()，避免 L2 系统反向依赖 CorruptionSystem 或 States。
struct NightmareRuntimeSnapshot {
    bool isActive = false;
    uint32_t currentFloor = 0;
    uint32_t corruption = 0;
    float statMultiplier = 1.0f;
    float healthMultiplier = 1.0f;
    float dropRateBonus = 0.0f;
    float xpMultiplier = 1.0f;
    float doubleT7Chance = 0.0f;
    bool isBossFloor = false;
    float peakDps = 0.0f;
};

inline bool HasInProgressRift(const ActiveDimensionalState& state) noexcept {
    return state.isActive && !state.isCompleted;
}

inline void ClearRiftInstanceData(ActiveDimensionalState& state) {
    state.isActive = false;
    state.isCompleted = true;
    state.seed = 0;
    state.biome = BiomeID::None;
    state.depthLevel = 1;
    state.maxDepth = 3;
    state.currentDepth = 1;
    state.killCounter = 0;
    state.isBossKilled = false;
    state.lastExitPosition = {0.0f, 0.0f};
    state.difficultyScore = 0;
    state.calculatedRarity = 0.0f;
    state.calculatedQuantity = 0.0f;
    state.resonance = ResonanceResult{};
    state.explicitAffixes.clear();
    state.aggregatedAffixes.clear();

    for (auto& snap : state.gridSnapshots) {
        snap = FragmentSnapshot{};
    }
    state.sourceGrid.Clear();
}

} // namespace NoMoreDay
