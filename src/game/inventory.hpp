#pragma once
#include "core/rng.hpp"
#include "core/types.hpp"
#include <array>
#include <string>
#include <vector>

namespace Inventory {

InventoryItem createItemInstance(const std::string& itemId);
std::string rollRandomItemId(SeededRandom& rng, bool includeWeapons = true);
std::string rollItemIdByRarities(SeededRandom& rng, const std::vector<ItemRarity>& rarities, bool includeWeapons = true);
std::string rollSecretChestItemId(SeededRandom& rng);
std::string rollBossCombatItemId(SeededRandom& rng);
std::string rollBossSupplyItemId(SeededRandom& rng);

// Returns replaced item (valid == true) if inventory was full, else valid == false.
InventoryItem addItemToSlots(std::array<InventoryItem, 3>& slots, int activeSlot, const InventoryItem& item);

// Returns true if item broke / was consumed (slot cleared).
bool consumeUse(std::array<InventoryItem, 3>& slots, int slotIdx, int amount = 1);

// Crystal Shard income is tuned to 1/3 of its original value.
constexpr int SHARD_YIELD_DIVISOR = 3;

// Scales an old Crystal Shard amount to 1/3 of its value. The whole part is always given and the
// fraction becomes a chance for one more shard, so the average equals oldAmount / 3.
int scaleShardAmount(int oldAmount);

int hasArtifact(const std::array<InventoryItem, 3>& slots, const std::string& artifactId);

} // namespace Inventory
