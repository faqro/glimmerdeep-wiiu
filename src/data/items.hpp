#pragma once
#include "core/types.hpp"
#include <string>

namespace Data {

inline constexpr uint32_t rarityColor(ItemRarity r) {
    switch (r) {
        case ItemRarity::Common:    return 0xffffff;
        case ItemRarity::Uncommon:  return 0x55ff88;
        case ItemRarity::Rare:      return 0x5eb8ff;
        case ItemRarity::SuperRare: return 0xc084fc;
        case ItemRarity::Secret:    return 0xffb326;
    }
    return 0xffffff;
}

inline constexpr const char* rarityName(ItemRarity r) {
    switch (r) {
        case ItemRarity::Common:    return "COMMON";
        case ItemRarity::Uncommon:  return "UNCOMMON";
        case ItemRarity::Rare:      return "RARE";
        case ItemRarity::SuperRare: return "SUPER_RARE";
        case ItemRarity::Secret:    return "SECRET";
    }
    return "COMMON";
}

inline constexpr ConsumableDef CONSUMABLES[] = {
    { "heartdew_potion",  "Heartdew Potion",  ItemRarity::Common,    "Restores 4 HP. One use.",                                  1,  "item_heartdew_potion",  16, false },
    { "syringe",          "Syringe",          ItemRarity::Common,    "Shoot to heal an ally 1.5 hearts (alone: heals self).",     1,  "item_syringe",          12, false },
    { "star_bomb",        "Star Bomb",        ItemRarity::Common,    "Explodes for 10 AoE dmg & opens secret walls.",            1,  "item_star_bomb",        14, false },
    { "fairy_dust",       "Fairy Dust",       ItemRarity::Common,    "Restores 2 stamina & grants Moonblessed.",                 1,  "item_fairy_dust",       12, false },
    { "revive_totem",     "Revive Totem",     ItemRarity::Rare,      "Revives a downed ally (or saves you once).",               1,  "item_revive_totem",     28, false },
    { "pocket_fireworks", "Pocket Fireworks", ItemRarity::Uncommon,  "Fires 16 sparkling bolts around you.",                     1,  "item_pocket_fireworks", 18, false },
    { "moonmilk",         "Moonmilk",         ItemRarity::Uncommon,  "Grants a 3-damage shield.",                                1,  "item_moonmilk",         20, false },
    { "starlight_brew",   "Starlight Brew",   ItemRarity::Uncommon,  "Deflects bolts 15s",                                       1,  "item_starlight_brew",   20, false },
    { "everheart_elixir", "Everheart Elixir", ItemRarity::Rare,      "+2 max hearts 2m",                                         1,  "item_everheart_elixir", 24, false },
    { "blink_scroll",     "Blink Scroll",     ItemRarity::Uncommon,  "Teleport forward through danger (2 uses).",                2,  "item_blink_scroll",     20, false },
    { "grappling_hook",   "Grappling Hook",   ItemRarity::Rare,      "Yank yourself to an enemy or wall (10 uses).",             10, "item_grappling_hook",   22, false },
    { "gravity_jar",      "Gravity Jar",      ItemRarity::Uncommon,  "Pulls all enemies inward & slows them.",                   1,  "item_gravity_jar",      20, false },
    { "chaos_dice",       "Chaos Dice",       ItemRarity::Uncommon,  "Triggers a wild random arcane effect (2 uses).",           2,  "item_chaos_dice",       18, false },
    { "decoy_plush",      "Decoy Plush",      ItemRarity::Uncommon,  "Drops a ticking bomb plush + Featherlight (2 uses).",      2,  "item_decoy_plush",      20, false },
    { "titan_shroom",     "Titan Shroom",     ItemRarity::Rare,      "Grow giant for 8s and stomp enemies on contact!",          1,  "item_titan_shroom",     30, false },
    { "chrono_hourglass", "Chrono Hourglass", ItemRarity::Rare,      "Freezes enemies for 5s & boosts your speed.",              1,  "item_chrono_hourglass", 32, false },
    { "swap_orb",         "Swap Orb",         ItemRarity::Rare,      "Swap places with the nearest enemy & shock it (2 uses).",  2,  "item_swap_orb",         26, false },
    { "disco_prism",      "Disco Prism",      ItemRarity::Rare,      "Fires 16 bouncing rainbow bolts around you.",              1,  "item_disco_prism",      28, false },
    { "meteor_whistle",   "Meteor Whistle",   ItemRarity::Rare,      "Calls down 3 explosive arcane meteors on foes.",           1,  "item_meteor_whistle",   30, false },
    { "starlight_flask",  "Starlight Flask",  ItemRarity::SuperRare, "Full heal + 15s ward",                                     2,  "item_starlight_flask",  46, true },
    { "necromancy_altar", "Necromancy Altar", ItemRarity::SuperRare, "Revives all allies/self",                                  1,  "item_necromancy_altar", 52, true },
    { "lucky_backpack",   "Lucky Backpack",   ItemRarity::SuperRare, "Gives you what you need most.",                            1,  "item_lucky_backpack",   48, true },
    { "pocket_watch",     "Pocket Watch",     ItemRarity::Rare,      "Enemies and all projectiles move at quarter speed for 5s.",   1,  "item_pocket_watch",     28, false },
    { "firebreathing",    "Firebreathing",    ItemRarity::Uncommon,  "Immune to lava, acid & burns 5m",                          1,  "item_heartdew_potion",  20, false },
};
inline constexpr int CONSUMABLE_COUNT = sizeof(CONSUMABLES) / sizeof(CONSUMABLES[0]);

inline constexpr ArtifactDef ARTIFACTS[] = {
    { "tiny_comet",     "Tiny Comet",     ItemRarity::Uncommon,  "Dodging leaves a damaging star trail (5 dodges).",       5, ArtifactTrigger::Dodge,    "item_tiny_comet",     24, false },
    { "glass_heart",    "Glass Heart",    ItemRarity::Rare,      "Negates the next hit completely (1 hit).",                1, ArtifactTrigger::Hit,      "item_glass_heart",    26, false },
    { "wandering_eye",  "Wandering Eye",  ItemRarity::Uncommon,  "Reveals secret rooms & opens cracked walls (2 uses).",    2, ArtifactTrigger::Level,    "item_wandering_eye",  22, false },
    { "lucky_acorn",    "Lucky Acorn",    ItemRarity::Common,    "Bonus shards on room clears (5 rooms).",                  5, ArtifactTrigger::RoomClear,"item_lucky_acorn",    18, false },
    { "moth_crown",     "Moth Crown",     ItemRarity::Uncommon,  "Attracts shards & hearts; more crate hearts (5 rooms).",  5, ArtifactTrigger::RoomClear,"item_moth_crown",     20, false },
    { "starseed",       "Starseed",       ItemRarity::Rare,      "Heals 1 HP after elite/boss kills (3 triggers).",         3, ArtifactTrigger::EliteKill,"item_starseed",       28, false },
    { "everheart_core", "Everheart Core", ItemRarity::SuperRare, "Blocks hit + heals 2",                                    3, ArtifactTrigger::Hit,      "item_everheart_core", 55, true },
};
inline constexpr int ARTIFACT_COUNT = sizeof(ARTIFACTS) / sizeof(ARTIFACTS[0]);

struct StatusEffectMeta {
    StatusEffectId id;
    const char* key;
    const char* label;
    bool isPositive;
    uint32_t color;
};

inline constexpr StatusEffectMeta STATUS_EFFECTS[] = {
    { StatusEffectId::Moonblessed,  "moonblessed",  "Moonblessed",  true,  0xa0c4ff },
    { StatusEffectId::Starlit,      "starlit",      "Starlit",      true,  0xffe066 },
    { StatusEffectId::Featherlight, "featherlight", "Featherlight", true,  0xd0f4de },
    { StatusEffectId::Warmth,       "warmth",       "Warmth",       true,  0xffadad },
    { StatusEffectId::Sparkling,    "sparkling",    "Sparkling",    true,  0x70f8ff },
    { StatusEffectId::Starward,     "starward",     "Starward",     true,  0x6ef3ff },
    { StatusEffectId::Vitality,     "vitality",     "Vitality",     true,  0xff75c3 },
    { StatusEffectId::Giant,        "giant",        "Giant",        true,  0xff9f1c },
    { StatusEffectId::Burning,      "burning",      "Burning",      false, 0xff6b35 },
    { StatusEffectId::Poisoned,     "poisoned",     "Poisoned",     false, 0x9ef01a },
    { StatusEffectId::Sluggish,     "sluggish",     "Sluggish",     false, 0x9d4edd },
    { StatusEffectId::Fragile,      "fragile",      "Fragile",      false, 0xff758f },
    { StatusEffectId::Blinded,      "blinded",      "Blinded",      false, 0x4a4e69 },
        { StatusEffectId::AcidBurning,  "acid_burning", "Acid Burn",    false, 0x9ef01a },
    { StatusEffectId::Fireproof,    "fireproof",    "Fireproof",    true,  0xff7a1a },
};

inline const ConsumableDef* findConsumable(const std::string& id) {
    for (int i = 0; i < CONSUMABLE_COUNT; ++i) {
        if (id == CONSUMABLES[i].id) return &CONSUMABLES[i];
    }
    return nullptr;
}

inline const ArtifactDef* findArtifact(const std::string& id) {
    for (int i = 0; i < ARTIFACT_COUNT; ++i) {
        if (id == ARTIFACTS[i].id) return &ARTIFACTS[i];
    }
    return nullptr;
}

inline const StatusEffectMeta& statusMeta(StatusEffectId id) {
    int idx = static_cast<int>(id);
    if (idx < 0 || idx >= static_cast<int>(StatusEffectId::COUNT)) idx = 0;
    return STATUS_EFFECTS[idx];
}

inline StatusEffectId statusFromKey(const std::string& k) {
    for (int i = 0; i < static_cast<int>(StatusEffectId::COUNT); ++i) {
        if (k == STATUS_EFFECTS[i].key) return STATUS_EFFECTS[i].id;
    }
    return StatusEffectId::Moonblessed;
}

} // namespace Data
