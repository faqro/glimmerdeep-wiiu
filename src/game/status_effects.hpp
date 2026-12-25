#pragma once
#include "core/types.hpp"
#include "data/items.hpp"
#include <algorithm>
#include <vector>

namespace StatusEffects {

inline bool has(const std::vector<ActiveStatusEffect>& effects, StatusEffectId id) {
    for (const auto& e : effects) {
        if (e.id == id && e.remainingMs > 0.0f) return true;
    }
    return false;
}

inline void add(std::vector<ActiveStatusEffect>& effects, StatusEffectId id, float durationMs) {
    const bool isBurn = id == StatusEffectId::Burning || id == StatusEffectId::AcidBurning;
    if (isBurn && (has(effects, StatusEffectId::Giant) || has(effects, StatusEffectId::Fireproof))) return;
    // Fire and acid burns are mutually exclusive: the most recent one replaces the other
    if (isBurn) {
        const StatusEffectId other = id == StatusEffectId::Burning ? StatusEffectId::AcidBurning : StatusEffectId::Burning;
        effects.erase(std::remove_if(effects.begin(), effects.end(), [other](const ActiveStatusEffect& e) { return e.id == other; }), effects.end());
    }
    const auto& meta = Data::statusMeta(id);
    for (auto& e : effects) {
        if (e.id == id) {
            e.remainingMs = std::max(e.remainingMs, durationMs);
            return;
        }
    }
    effects.push_back({ id, durationMs, meta.isPositive });
}

inline void tick(std::vector<ActiveStatusEffect>& effects, float deltaMs) {
    for (auto& e : effects) {
        e.remainingMs -= deltaMs;
    }
    effects.erase(
        std::remove_if(effects.begin(), effects.end(), [](const ActiveStatusEffect& e) {
            return e.remainingMs <= 0.0f;
        }),
        effects.end()
    );
}

inline float getSpeedMultiplier(const std::vector<ActiveStatusEffect>& effects) {
    float mult = 1.0f;
    if (has(effects, StatusEffectId::Moonblessed)) mult *= 1.2f;
    if (has(effects, StatusEffectId::Giant)) mult *= 1.25f;
    if (has(effects, StatusEffectId::Sluggish)) mult *= 0.72f;
    return mult;
}

inline float getDodgeDistanceMultiplier(const std::vector<ActiveStatusEffect>& effects) {
    return has(effects, StatusEffectId::Featherlight) ? 1.3f : 1.0f;
}

inline float getProjectileSpeedMultiplier(const std::vector<ActiveStatusEffect>& effects) {
    return has(effects, StatusEffectId::Sparkling) ? 1.35f : 1.0f;
}

} // namespace StatusEffects
