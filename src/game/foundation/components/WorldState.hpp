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
