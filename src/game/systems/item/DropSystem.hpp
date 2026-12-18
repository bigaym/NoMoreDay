#pragma once
#include <cstdint>
#include <entt/entity/registry.hpp>
#include <functional>
#include <mutex>
#include <queue>
#include <string>
#include <vector>
#include "raylib.h"
#include "game/foundation/components/Common.hpp"
#include "game/foundation/data/BiomeTypes.hpp"

namespace NoMoreDay {

// 精英/首领学习卷轴掉落请求（事件线程入队，主线程生成实体）。
struct PendingSkillScrollDrop {
    entt::entity player = entt::null;
    uint32_t scrollId = 0;
    Vector2 pos{};
    bool boss = false;
    int previousMisses = 0;
};

struct PendingDrop {
    entt::entity killer;
    entt::entity victim_snapshot; // We store data needed for drop instead of the entity itself
    Vector2 pos;
    NoMoreDay::BiomeID biome = NoMoreDay::BiomeID::None;
    uint32_t poolId;
    int tableMinRolls;
    int tableMaxRolls;
    float dropChance;
    int areaLevel;
    float magicFind = 0.0f;
    float goldBonus = 0.0f;
};

class DropSystem {
public:
    /**
     * @brief 处理被击杀的实体并根据其 DropTableComponent 生成掉落物。
     * 同时结算精英/首领学习卷轴的延迟生成请求。
     */
    static void update(entt::registry& registry, int areaLevel = 1);

    /**
     * @brief 计算特定实体掉落物的核心逻辑。
     */
    static void GenerateDrops(entt::registry& registry, entt::entity killer, entt::entity victim, int areaLevel = 0);

    // 注册/注销敌人死亡监听；加载 assets/data/skill_scroll_drops.json。
    static void Init();
    static void Shutdown();

    // 读取并校验卷轴掉落配置；失败时保留上一次有效配置并返回 false。
    static bool LoadSkillScrollDropConfig(const std::string& path);

    // --- 测试注入：只影响后续骰点/抽表 ---
    static void ResetPityForTests();
    static void SetRngForTests(std::function<double()> rng);
    static void SetDropChancesForTests(float eliteChance, float bossChance);
    static void SetPityForTests(int elitePity, int bossPity);
    static void ClearTestOverrides();
    [[nodiscard]] static int GetPityMissesForTests(entt::entity player, bool boss);
    [[nodiscard]] static uint32_t GetLastSpawnedScrollIdForTests();

private:
    static void OnEnemyKilled(entt::registry& registry, entt::entity killer, entt::entity victim);
    static void ProcessPendingSkillScrollDrops(entt::registry& registry);

    static std::queue<PendingDrop> s_pendingDrops;
    static constexpr int MAX_DROPS_PER_FRAME = 8; // Process max 8 drop tables per frame to avoid lag
};

} // namespace NoMoreDay
