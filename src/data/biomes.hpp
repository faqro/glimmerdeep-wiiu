#pragma once
#include "core/types.hpp"
#include <vector>

namespace Data {

struct BiomeConfig {
    BiomeId id;
    int level;
    const char* name;
    const char* subtitle;
    uint32_t floorDark;
    uint32_t floorLight;
    uint32_t wallDark;
    uint32_t wallTop;
    uint32_t accent;
    uint32_t ambientGlow;
    std::vector<const char*> enemyPool;
    std::vector<const char*> elitePool;
    const char* bossId;
    const char* loreSnippet;
};

inline const BiomeConfig BIOMES[] = {
    {
        BiomeId::MoonlitGrove, 1,
        "The Moonlit Grove", "Soft shadows & sleepy roots",
        0x16142c, 0x1f1c3d, 0x26214c, 0x453b7a, 0xf49ac1, 0x3b2c66,
        { "slimelet", "tiny_moth", "sleepy_mushroom", "glimmer_eye" },
        { "crystal_beetle", "puffcap" },
        "hollow_stag",
        "Once, the Everheart sang to every root. Now only moths remember the tune."
    },
    {
        BiomeId::CrystalHollows, 2,
        "The Crystal Hollows", "Singing shards & deep echoes",
        0x0e1a33, 0x15274a, 0x1d3461, 0x4a6fa5, 0x6ef3ff, 0x1b4f72,
        { "crystal_beetle", "wisp_bat", "glimmer_eye", "prism_mite", "echo_wisp", "cave_crawler", "shard_golem" },
        { "crystal_beetle", "shard_golem", "haunted_armour" },
        "crystal_guardian",
        "The crystals grew around the fallen sap, trapping starlight inside stone."
    },
    {
        BiomeId::FungalKingdom, 3,
        "The Fungal Kingdom", "Glowing caps & drifting spores",
        0x1e132b, 0x2b1b3d, 0x3e2554, 0x6f438c, 0x66ffd9, 0x4a205c,
        { "puffcap", "spore_spirit", "sleepy_mushroom", "mycelium_mite", "glow_toadstool", "rot_moth", "spore_eye", "moss_hulk" },
        { "puffcap", "moss_hulk", "corrupted_flower" },
        "mothercap",
        "The Mothercap whispers that rot is just another kind of bloom."
    },
    {
        BiomeId::VerdigrisDepths, 4,
        "The Verdigris Depths", "Bubbling pools & ancient copper",
        0x102124, 0x183135, 0x204245, 0x38706e, 0xa6ff4d, 0x1d4d3e,
        { "acid_blob", "corrupted_flower", "copper_scarab", "ooze_ling", "brine_wraith", "brass_sentinel" },
        { "acid_blob", "brass_sentinel", "haunted_armour" },
        "sludge_empress",
        "Even the brass pipes of the old wardens turned green beneath the weeping roots."
    },
    {
        BiomeId::ForgottenReliquary, 5,
        "The Forgotten Reliquary", "Ticking gears & dusty rose",
        0x221426, 0x301d35, 0x462945, 0x82556b, 0xffd275, 0x522a47,
        { "haunted_armour", "button_doll", "clockwork_tick", "porcelain_mask", "pendulum_knight", "velvet_moth", "gear_golem" },
        { "haunted_armour", "pendulum_knight", "gear_golem" },
        "clockwork_witch",
        "Someone locked the reliquary from the inside to keep time from spilling out."
    },
    {
        BiomeId::TheEvernight, 6,
        "The Evernight", "Heart of the withered roots",
        0x0b0917, 0x141029, 0x1e1640, 0x4b2a75, 0xff47b6, 0x2c124d,
        { "voidling", "button_doll", "shadow_mote", "night_weaver", "abyss_watcher", "dread_knight" },
        { "voidling", "dread_knight", "haunted_armour" },
        "withered_everheart",
        "At the bottom of the world, the Everheart waits—quiet, cold, and still dreaming."
    },
    {
        BiomeId::TheCrawlingChaos, 7,
        "The Outer Threshold", "Where ancient shadows breathe",
        0x101013, 0x141418, 0x0e091b, 0x1c1236, 0xff6b1a, 0x0a0414,
        { "voidling", "shadow_mote", "night_weaver", "abyss_watcher", "dread_knight" },
        { "dread_knight", "abyss_watcher" },
        "nyarlathotep",
        "Eight sealed chambers guard the threshold of the Crawling Chaos."
    }
};
inline constexpr int BIOME_COUNT = 7;

struct LevelModifierDef {
    LevelModifierId id;
    const char* key;
    const char* name;
    const char* description;
};

inline constexpr LevelModifierDef LEVEL_MODIFIERS[] = {
    { LevelModifierId::None,               "none",                "Quiet Night",         "A calm, undisturbed floor." },
    { LevelModifierId::LunarBloom,         "lunar_bloom",         "Lunar Bloom",         "Healing is 50% stronger." },
    { LevelModifierId::MischievousSpirits, "mischievous_spirits", "Mischievous Spirits", "Enemies move slightly faster." },
    { LevelModifierId::Starfall,           "starfall",            "Starfall",            "Extra shards shimmer in chests." },
    { LevelModifierId::EnchantedFloors,    "enchanted_floors",    "Enchanted Floors",    "Player movement speed +15%." },
    { LevelModifierId::GreedyShadows,      "greedy_shadows",      "Greedy Shadows",      "Enemies drop +1 shard." },
    { LevelModifierId::SleepyNight,        "sleepy_night",        "Sleepy Night",        "Enemies move 15% slower." },
    { LevelModifierId::WildMagic,          "wild_magic",          "Wild Magic",          "Projectiles fly 20% faster." },
};
inline constexpr int MODIFIER_COUNT = 8;

inline const LevelModifierDef& modifierDef(LevelModifierId id) {
    int idx = static_cast<int>(id);
    if (idx < 0 || idx >= MODIFIER_COUNT) idx = 0;
    return LEVEL_MODIFIERS[idx];
}

inline LevelModifierId modifierFromKey(const std::string& k) {
    for (int i = 0; i < MODIFIER_COUNT; ++i) {
        if (k == LEVEL_MODIFIERS[i].key) return LEVEL_MODIFIERS[i].id;
    }
    return LevelModifierId::None;
}

} // namespace Data
