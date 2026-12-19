#pragma once
#include "game/foundation/data/TagRegistry.hpp"

#include <nlohmann/json.hpp>

#include "game/foundation/components/Buff.hpp"

namespace NoMoreDay {

inline void to_json(nlohmann::json& j, const BuffType& e) { j = static_cast<int>(e); }
inline void from_json(const nlohmann::json& j, BuffType& e) { e = static_cast<BuffType>(j.get<int>()); }
inline void to_json(nlohmann::json& j, const BuffEffect& b) {
    j = nlohmann::json{
        {"id", b.id}, {"name", b.name}, {"description", b.description},
        {"type", b.type}, {"duration", b.duration}, {"remaining", b.remaining},
        {"stacks", b.stacks}, {"max_stacks", b.max_stacks}, {"is_debuff", b.is_debuff},
        {"modifiers", b.modifiers},
        {"managed_ailment", b.managed_ailment},
        {"ailment_type", b.ailment_type},
        {"ailment_power", b.ailment_power},
        {"source_skill_id", b.source_skill_id},
        {"kind", b.kind},
        {"resist_cap_suppression", b.resist_cap_suppression},
        {"resist_cap_element", static_cast<uint64_t>(b.resist_cap_element)}
    };
    // source entity is not serialized here as it's runtime transient usually, 
    // or requires UUID mapping which complexifies simple struct serialization.
    // For now, ignore source or set to null on load.
}
inline void from_json(const nlohmann::json& j, BuffEffect& b) {
    j.at("id").get_to(b.id);
    j.at("name").get_to(b.name);
    j.at("description").get_to(b.description);
    j.at("type").get_to(b.type);
    j.at("duration").get_to(b.duration);
    j.at("remaining").get_to(b.remaining);
    j.at("stacks").get_to(b.stacks);
    j.at("max_stacks").get_to(b.max_stacks);
    j.at("is_debuff").get_to(b.is_debuff);
    if (j.contains("modifiers")) j.at("modifiers").get_to(b.modifiers);
    // Managed-ailment fields are optional so that saves written before the
    // structured-identity change load with defaults (managed_ailment=false),
    // which routes them through the legacy "ailment:" id parse fallback.
    if (j.contains("managed_ailment")) j.at("managed_ailment").get_to(b.managed_ailment);
    if (j.contains("ailment_type")) b.ailment_type = j.at("ailment_type").get<uint8_t>();
    if (j.contains("ailment_power")) j.at("ailment_power").get_to(b.ailment_power);
    // 可选字段：旧存档无此字段时默认 source_skill_id=0（无归属，保持旧"全局生效"语义）
    if (j.contains("source_skill_id")) j.at("source_skill_id").get_to(b.source_skill_id);
    // 可选字段：旧存档无此字段时默认 kind=None（无数值类别，热路径查找不命中）
    if (j.contains("kind")) j.at("kind").get_to(b.kind);
    // 可选字段：旧存档无此字段时默认无抗性上限压制 (Type E 默认关闭；element 默认 None=全元素)
    if (j.contains("resist_cap_suppression"))
        j.at("resist_cap_suppression").get_to(b.resist_cap_suppression);
    if (j.contains("resist_cap_element"))
        b.resist_cap_element = static_cast<Tag>(
            j.at("resist_cap_element").get<uint64_t>());
    b.source = entt::null;
    // 快照载体为运行期实体句柄，读档后失效，重置为空。
    b.snapshot_source = entt::null;
}
inline void to_json(nlohmann::json& j, const ActiveEffectsComponent& c) {
    j = nlohmann::json{{"effects", c.effects}};
}
inline void from_json(const nlohmann::json& j, ActiveEffectsComponent& c) {
    j.at("effects").get_to(c.effects);
}
}
