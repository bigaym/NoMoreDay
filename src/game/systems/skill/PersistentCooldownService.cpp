#include "game/systems/skill/PersistentCooldownService.hpp"

#include "core/logging/Logger.hpp"

namespace NoMoreDay {

bool PersistentCooldownService::SetCooldown(
    entt::registry &registry, const entt::entity target,
    const TriggerSourceKind source_kind, const uint32_t source_id,
    const uint32_t entry_id, const float remaining) {
    if (!registry.valid(target)) {
        return false;
    }
    auto &component =
        registry.get_or_emplace<PersistentCooldownComponent>(target);
    if (!component.SetOrUpdate(source_kind, source_id, entry_id, remaining)) {
        LOG_WARN("PersistentCooldownService: slot full ({}), reject entity {} "
                 "key ({}, {}, {}) remaining {}",
                 component.ClampedCount(), static_cast<uint32_t>(target),
                 static_cast<uint32_t>(source_kind), source_id, entry_id,
                 remaining);
        return false;
    }
    return true;
}

bool PersistentCooldownService::RemoveCooldown(
    entt::registry &registry, const entt::entity target,
    const TriggerSourceKind source_kind, const uint32_t source_id,
    const uint32_t entry_id) {
    if (!registry.valid(target)) {
        return false;
    }
    auto *component = registry.try_get<PersistentCooldownComponent>(target);
    if (component == nullptr) {
        return false;
    }
    return component->Remove(source_kind, source_id, entry_id);
}

bool PersistentCooldownService::GetRemaining(
    const entt::registry &registry, const entt::entity target,
    const TriggerSourceKind source_kind, const uint32_t source_id,
    const uint32_t entry_id, float &out_remaining) {
    if (!registry.valid(target)) {
        return false;
    }
    const auto *component =
        registry.try_get<PersistentCooldownComponent>(target);
    if (component == nullptr) {
        return false;
    }
    return component->GetRemaining(source_kind, source_id, entry_id,
                                   out_remaining);
}

bool PersistentCooldownService::HasCooldown(
    const entt::registry &registry, const entt::entity target,
    const TriggerSourceKind source_kind, const uint32_t source_id,
    const uint32_t entry_id) {
    float remaining = 0.0f;
    if (!GetRemaining(registry, target, source_kind, source_id, entry_id,
                      remaining)) {
        return false;
    }
    return remaining > 0.0f;
}

uint32_t PersistentCooldownService::PruneExpired(entt::registry &registry,
                                                 const entt::entity target) {
    if (!registry.valid(target)) {
        return 0;
    }
    auto *component = registry.try_get<PersistentCooldownComponent>(target);
    if (component == nullptr) {
        return 0;
    }
    return component->PruneExpired();
}

void PersistentCooldownService::Update(entt::registry &registry, const float dt) {
    if (dt <= 0.0f) {
        return;
    }
    auto view = registry.view<PersistentCooldownComponent>();
    for (const auto entity : view) {
        auto &component = view.get<PersistentCooldownComponent>(entity);
        component.Tick(dt);
    }
}

} // namespace NoMoreDay
