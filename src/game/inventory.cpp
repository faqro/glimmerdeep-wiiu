#include "game/inventory.hpp"
#include "core/save.hpp"
#include "data/items.hpp"
#include "data/weapons.hpp"
#include <algorithm>
#include <cstdio>
#include <cstdlib>

namespace Inventory {

static int s_nextSeq = 1;

InventoryItem createItemInstance(const std::string& itemId) {
    InventoryItem out;
    char uid[48];
    std::snprintf(uid, sizeof(uid), "itm_%d_%d", s_nextSeq++, std::rand() % 9999);

    if (const auto* w = Data::findWeapon(itemId)) {
        out.instanceId = uid;
        out.id = w->id;
        out.name = w->name;
        out.category = ItemCategory::Weapon;
        out.rarity = w->rarity;
        out.description = w->description;
        out.uses = w->maxUses;
        out.maxUses = w->maxUses;
        out.iconKey = w->iconKey;
        out.valid = true;
        return out;
    }
    if (const auto* c = Data::findConsumable(itemId)) {
        out.instanceId = uid;
        out.id = c->id;
        out.name = c->name;
        out.category = ItemCategory::Consumable;
        out.rarity = c->rarity;
        out.description = c->description;
        out.uses = c->maxUses;
        out.maxUses = c->maxUses;
        out.iconKey = c->iconKey;
        out.valid = true;
        return out;
    }
    if (const auto* a = Data::findArtifact(itemId)) {
        out.instanceId = uid;
        out.id = a->id;
        out.name = a->name;
        out.category = ItemCategory::Artifact;
        out.rarity = a->rarity;
        out.description = a->description;
        out.uses = a->maxUses;
        out.maxUses = a->maxUses;
        out.iconKey = a->iconKey;
        out.valid = true;
        return out;
    }
    return out;
}

std::string rollRandomItemId(SeededRandom& rng, bool includeWeapons) {
    std::vector<std::string> pool;
    for (int i = 0; i < Data::CONSUMABLE_COUNT; ++i) {
        const auto& c = Data::CONSUMABLES[i];
        if (!c.merchantOnly && c.rarity != ItemRarity::Secret) pool.emplace_back(c.id);
    }
    for (int i = 0; i < Data::ARTIFACT_COUNT; ++i) {
        const auto& a = Data::ARTIFACTS[i];
        if (!a.merchantOnly && a.rarity != ItemRarity::Secret) pool.emplace_back(a.id);
    }
    if (includeWeapons) {
        for (int i = 0; i < Data::WEAPON_COUNT; ++i) {
            const auto& w = Data::WEAPONS[i];
            if (std::string(w.id) != "moonblade" && !w.merchantOnly && w.rarity != ItemRarity::Secret) {
                pool.emplace_back(w.id);
            }
        }
    }
    return rng.pick(pool);
}

std::string rollItemIdByRarities(SeededRandom& rng, const std::vector<ItemRarity>& rarities, bool includeWeapons) {
    auto hasRarity = [&](ItemRarity r) {
        return std::find(rarities.begin(), rarities.end(), r) != rarities.end();
    };
    std::vector<std::string> pool;
    for (int i = 0; i < Data::CONSUMABLE_COUNT; ++i) {
        const auto& c = Data::CONSUMABLES[i];
        if (!c.merchantOnly && hasRarity(c.rarity)) pool.emplace_back(c.id);
    }
    for (int i = 0; i < Data::ARTIFACT_COUNT; ++i) {
        const auto& a = Data::ARTIFACTS[i];
        if (!a.merchantOnly && hasRarity(a.rarity)) pool.emplace_back(a.id);
    }
    if (includeWeapons) {
        for (int i = 0; i < Data::WEAPON_COUNT; ++i) {
            const auto& w = Data::WEAPONS[i];
            if (std::string(w.id) != "moonblade" && !w.merchantOnly && hasRarity(w.rarity)) {
                pool.emplace_back(w.id);
            }
        }
    }
    if (pool.empty()) return rollRandomItemId(rng, includeWeapons);
    return rng.pick(pool);
}

std::string rollSecretChestItemId(SeededRandom& rng) {
    std::vector<std::string> secretPool;
    std::vector<std::string> superRarePool;
    for (int i = 0; i < Data::WEAPON_COUNT; ++i) {
        if (Data::WEAPONS[i].rarity == ItemRarity::Secret) secretPool.emplace_back(Data::WEAPONS[i].id);
        else if (Data::WEAPONS[i].rarity == ItemRarity::SuperRare) superRarePool.emplace_back(Data::WEAPONS[i].id);
    }
    for (int i = 0; i < Data::CONSUMABLE_COUNT; ++i) {
        if (Data::CONSUMABLES[i].rarity == ItemRarity::Secret) secretPool.emplace_back(Data::CONSUMABLES[i].id);
        else if (Data::CONSUMABLES[i].rarity == ItemRarity::SuperRare) superRarePool.emplace_back(Data::CONSUMABLES[i].id);
    }
    for (int i = 0; i < Data::ARTIFACT_COUNT; ++i) {
        if (Data::ARTIFACTS[i].rarity == ItemRarity::Secret) secretPool.emplace_back(Data::ARTIFACTS[i].id);
        else if (Data::ARTIFACTS[i].rarity == ItemRarity::SuperRare) superRarePool.emplace_back(Data::ARTIFACTS[i].id);
    }
    if (!secretPool.empty() && rng.chance(1.0 / 7.0)) return rng.pick(secretPool);
    if (!superRarePool.empty()) return rng.pick(superRarePool);
    return rollRandomItemId(rng);
}

std::string rollBossCombatItemId(SeededRandom& rng) {
    auto isNonCombat = [](const char* id) {
        std::string s(id);
        return s == "wandering_eye" || s == "lucky_acorn" || s == "moth_crown" || s == "starseed";
    };
    auto isAllowedRarity = [](ItemRarity r) {
        return r == ItemRarity::Common || r == ItemRarity::Uncommon || r == ItemRarity::Rare;
    };
    std::vector<std::string> pool;
    for (int i = 0; i < Data::CONSUMABLE_COUNT; ++i) {
        const auto& c = Data::CONSUMABLES[i];
        if (!c.merchantOnly && isAllowedRarity(c.rarity) && !isNonCombat(c.id)) {
            for (int w = 0; w < 4; ++w) pool.emplace_back(c.id);
        }
    }
    for (int i = 0; i < Data::ARTIFACT_COUNT; ++i) {
        const auto& a = Data::ARTIFACTS[i];
        if (!a.merchantOnly && isAllowedRarity(a.rarity) && !isNonCombat(a.id)) {
            for (int w = 0; w < 2; ++w) pool.emplace_back(a.id);
        }
    }
    for (int i = 0; i < Data::WEAPON_COUNT; ++i) {
        const auto& wp = Data::WEAPONS[i];
        if (std::string(wp.id) != "moonblade" && !wp.merchantOnly && isAllowedRarity(wp.rarity) && !isNonCombat(wp.id)) {
            int weight = Data::isMeleeStyle(wp.style) ? 1 : 5;
            for (int w = 0; w < weight; ++w) pool.emplace_back(wp.id);
        }
    }
    return rng.pick(pool);
}

std::string rollBossSupplyItemId(SeededRandom& rng) {
    auto excluded = [](const char* id) {
        std::string s(id);
        return s == "lucky_acorn" || s == "heartdew_potion" || s == "star_bomb";
    };
    std::vector<std::string> pool;
    for (int i = 0; i < Data::CONSUMABLE_COUNT; ++i) {
        const auto& c = Data::CONSUMABLES[i];
        if (!c.merchantOnly && c.rarity == ItemRarity::Common && !excluded(c.id)) pool.emplace_back(c.id);
    }
    for (int i = 0; i < Data::ARTIFACT_COUNT; ++i) {
        const auto& a = Data::ARTIFACTS[i];
        if (!a.merchantOnly && a.rarity == ItemRarity::Common && !excluded(a.id)) pool.emplace_back(a.id);
    }
    for (int i = 0; i < Data::WEAPON_COUNT; ++i) {
        const auto& w = Data::WEAPONS[i];
        if (std::string(w.id) != "moonblade" && !w.merchantOnly && w.rarity == ItemRarity::Common && !excluded(w.id)) {
            pool.emplace_back(w.id);
        }
    }
    return rng.pick(pool);
}

InventoryItem addItemToSlots(std::array<InventoryItem, 3>& slots, int activeSlot, const InventoryItem& item) {
    g_save.discoverItem(item.id);
    if (activeSlot >= 0 && activeSlot < 3 && !slots[activeSlot].valid) {
        slots[activeSlot] = item;
        return InventoryItem{};
    }
    for (int i = 0; i < 3; ++i) {
        if (!slots[i].valid) {
            slots[i] = item;
            return InventoryItem{};
        }
    }
    int idx = (activeSlot >= 0 && activeSlot < 3) ? activeSlot : 0;
    InventoryItem replaced = slots[idx];
    slots[idx] = item;
    return replaced;
}

bool consumeUse(std::array<InventoryItem, 3>& slots, int slotIdx, int amount) {
    if (slotIdx < 0 || slotIdx >= 3 || !slots[slotIdx].valid) return false;
    slots[slotIdx].uses -= amount;
    if (slots[slotIdx].uses <= 0) {
        slots[slotIdx] = InventoryItem{};
        return true;
    }
    return false;
}

int hasArtifact(const std::array<InventoryItem, 3>& slots, const std::string& artifactId) {
    for (int i = 0; i < 3; ++i) {
        if (slots[i].valid && slots[i].category == ItemCategory::Artifact && slots[i].id == artifactId && slots[i].uses > 0) {
            return i;
        }
    }
    return -1;
}

int scaleShardAmount(int oldAmount) {
    if (oldAmount <= 0) return 0;
    const int whole = oldAmount / SHARD_YIELD_DIVISOR;
    const int rem = oldAmount % SHARD_YIELD_DIVISOR;
    return whole + (rem > 0 && (std::rand() % SHARD_YIELD_DIVISOR) < rem ? 1 : 0);
}

} // namespace Inventory
