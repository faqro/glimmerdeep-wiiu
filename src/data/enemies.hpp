#pragma once
#include "core/types.hpp"
#include <string>

namespace Data {

inline constexpr EnemyDef ENEMIES[] = {
    { "tutorial_dummy",   "Training Dummy",   6,  0.0f,  0, EnemyAIBehavior::Chase,    "enemy_sleepy_mushroom", 0,        0,    0 },
    { "slimelet",         "Slimelet",         4,  44.0f, 1, EnemyAIBehavior::Chase,    "enemy_slimelet",        0,        0,    2 },
    { "tiny_moth",        "Tiny Moth",        4,  64.0f, 1, EnemyAIBehavior::Orbit,    "enemy_tiny_moth",       0xf49ac1, 2200, 2 },
    { "sleepy_mushroom",  "Sleepy Mushroom",  6,  32.0f, 1, EnemyAIBehavior::Charge,   "enemy_sleepy_mushroom", 0,        2400, 3 },
    { "glimmer_eye",      "Glimmer Eye",      5,  48.0f, 1, EnemyAIBehavior::Strafe,   "enemy_glimmer_eye",     0xb8a1ff, 1900, 3 },
    { "crystal_beetle",   "Crystal Beetle",   8,  42.0f, 2, EnemyAIBehavior::Shielded, "enemy_crystal_beetle",  0,        2500, 4 },
    { "wisp_bat",         "Wisp Bat",         5,  72.0f, 1, EnemyAIBehavior::Orbit,    "enemy_wisp_bat",        0x6ef3ff, 2000, 3 },
    { "puffcap",          "Puffcap",          7,  30.0f, 1, EnemyAIBehavior::Zone,     "enemy_puffcap",         0x9ef01a, 2600, 4 },
    { "spore_spirit",     "Spore Spirit",     6,  55.0f, 1, EnemyAIBehavior::Strafe,   "enemy_spore_spirit",    0x66ffd9, 1800, 3 },
    { "acid_blob",        "Acid Blob",        8,  40.0f, 2, EnemyAIBehavior::Zone,     "enemy_acid_blob",       0xa6ff4d, 2300, 4 },
    { "corrupted_flower", "Corrupted Flower", 7,  0.0f,  1, EnemyAIBehavior::Strafe,   "enemy_corrupted_flower",0xff75c3, 1700, 4 },
    { "haunted_armour",   "Haunted Armour",   10, 46.0f, 1, EnemyAIBehavior::Charge,   "enemy_haunted_armour",  0,        2300, 5 },
    { "button_doll",      "Button Doll",      7,  62.0f, 1, EnemyAIBehavior::Ambush,   "enemy_button_doll",     0,        1900, 5 },
    { "voidling",         "Voidling",         6,  29.0f, 1, EnemyAIBehavior::Ambush,   "enemy_voidling",        0xff47b6, 1650, 6 },
    { "prism_mite",       "Prism Mite",       3,  68.0f, 1, EnemyAIBehavior::Chase,    "enemy_prism_mite",      0,        0,    2 },
    { "echo_wisp",        "Echo Wisp",        5,  54.0f, 1, EnemyAIBehavior::Orbit,    "enemy_echo_wisp",       0x6ef3ff, 1850, 3 },
    { "shard_golem",      "Shard Golem",      11, 34.0f, 2, EnemyAIBehavior::Shielded, "enemy_shard_golem",     0,        2400, 5 },
    { "cave_crawler",     "Cave Crawler",     6,  60.0f, 2, EnemyAIBehavior::Ambush,   "enemy_cave_crawler",    0,        2100, 3 },
    { "mycelium_mite",    "Mycelium Mite",    3,  34.0f, 1, EnemyAIBehavior::Chase,    "enemy_mycelium_mite",   0,        0,    2 },
    { "glow_toadstool",   "Glow Toadstool",   7,  28.0f, 2, EnemyAIBehavior::Zone,     "enemy_glow_toadstool",  0x66ffd9, 2300, 4 },
    { "rot_moth",         "Rot Moth",         5,  66.0f, 1, EnemyAIBehavior::Orbit,    "enemy_rot_moth",        0x9ef01a, 1950, 3 },
    { "moss_hulk",        "Moss Hulk",        12, 36.0f, 2, EnemyAIBehavior::Charge,   "enemy_moss_hulk",       0,        2200, 5 },
    { "spore_eye",        "Spore Eye",        6,  48.0f, 2, EnemyAIBehavior::Strafe,   "enemy_spore_eye",       0x34d399, 1750, 4 },
    { "copper_scarab",    "Copper Scarab",    4,  64.0f, 1, EnemyAIBehavior::Chase,    "enemy_copper_scarab",   0,        0,    3 },
    { "ooze_ling",        "Oozeling",         4,  52.0f, 1, EnemyAIBehavior::Chase,    "enemy_ooze_ling",       0,        0,    2 },
    { "brine_wraith",     "Brine Wraith",     7,  52.0f, 2, EnemyAIBehavior::Strafe,   "enemy_brine_wraith",    0xa6ff4d, 1800, 4 },
    { "brass_sentinel",   "Brass Sentinel",   13, 34.0f, 1, EnemyAIBehavior::Shielded, "enemy_brass_sentinel",  0,        2300, 6 },
    { "clockwork_tick",   "Clockwork Tick",   4,  70.0f, 1, EnemyAIBehavior::Chase,    "enemy_clockwork_tick",  0,        0,    3 },
    { "porcelain_mask",   "Porcelain Mask",   6,  50.0f, 2, EnemyAIBehavior::Strafe,   "enemy_porcelain_mask",  0xffd275, 1700, 4 },
    { "pendulum_knight",  "Pendulum Knight",  13, 42.0f, 1, EnemyAIBehavior::Charge,   "enemy_pendulum_knight", 0,        1750, 6 },
    { "velvet_moth",      "Velvet Moth",      5,  68.0f, 2, EnemyAIBehavior::Orbit,    "enemy_velvet_moth",     0xf49ac1, 1850, 4 },
    { "gear_golem",       "Gear Golem",       11, 36.0f, 2, EnemyAIBehavior::Shielded, "enemy_gear_golem",      0,        2200, 5 },
    { "shadow_mote",      "Shadow Mote",      4,  48.0f, 2, EnemyAIBehavior::Orbit,    "enemy_shadow_mote",     0xff47b6, 1750, 3 },
    { "night_weaver",     "Night Weaver",     4,  62.0f, 1, EnemyAIBehavior::Ambush,   "enemy_night_weaver",    0,        1900, 5 },
    { "abyss_watcher",    "Abyss Watcher",    8,  48.0f, 1, EnemyAIBehavior::Strafe,   "enemy_abyss_watcher",   0xc084fc, 1600, 5 },
    { "dread_knight",     "Dread Knight",     14, 44.0f, 2, EnemyAIBehavior::Charge,   "enemy_dread_knight",    0,        1950, 7 },
    { "eldritch_spawn",   "Chaos Spawn",      4,  70.0f, 1, EnemyAIBehavior::Chase,    "enemy_eldritch_spawn",  0,        1400, 0 },
};
inline constexpr int ENEMY_COUNT = sizeof(ENEMIES) / sizeof(ENEMIES[0]);

inline constexpr BossDef BOSSES[] = {
    { "hollow_stag",        "The Hollow Stag",        "Warden of the Moonlit Grove",  65,  58.0f, 1, "boss_hollow_stag",        0xf49ac1 },
    { "crystal_guardian",   "The Crystal Guardian",   "Prism of the Hollows",         85,  20.0f, 2, "boss_crystal_guardian",   0x6ef3ff },
    { "mothercap",          "The Mothercap",          "Sovereign of Spores",          105, 18.0f, 2, "boss_mothercap",          0x66ffd9 },
    { "sludge_empress",     "The Sludge Empress",     "Queen of Verdigris",           100, 34.0f, 2, "boss_sludge_empress",     0xa6ff4d },
    { "clockwork_witch",    "The Clockwork Witch",    "Keeper of Stopped Time",       135, 55.0f, 3, "boss_clockwork_witch",    0xffd275 },
    { "withered_everheart", "The Withered Everheart", "Source of the Evernight",      165, 18.0f, 3, "boss_withered_everheart", 0xff47b6 },
    { "nyarlathotep",       "Nyarlathotep",           "The Crawling Chaos",           260, 22.0f, 3, "boss_nyarlathotep",       0xff8c1a },
};
inline constexpr int BOSS_COUNT = sizeof(BOSSES) / sizeof(BOSSES[0]);

inline const EnemyDef* findEnemy(const std::string& id) {
    for (int i = 0; i < ENEMY_COUNT; ++i) {
        if (id == ENEMIES[i].id) return &ENEMIES[i];
    }
    return nullptr;
}

inline const BossDef* findBoss(const std::string& id) {
    for (int i = 0; i < BOSS_COUNT; ++i) {
        if (id == BOSSES[i].id) return &BOSSES[i];
    }
    return nullptr;
}

inline const char* enemyBehaviorName(EnemyAIBehavior b) {
    switch (b) {
        case EnemyAIBehavior::Chase:    return "CHASE";
        case EnemyAIBehavior::Orbit:    return "ORBIT";
        case EnemyAIBehavior::Strafe:   return "STRAFE";
        case EnemyAIBehavior::Charge:   return "CHARGE";
        case EnemyAIBehavior::Ambush:   return "AMBUSH";
        case EnemyAIBehavior::Zone:     return "ZONE";
        case EnemyAIBehavior::Shielded: return "SHIELDED";
    }
    return "CHASE";
}

// Enemies that spawn only on floors 6-7 drop hearts more often.
inline int heartDropPercent(const std::string& id) {
    if (id == "eldritch_spawn") return 15;
    return (id == "voidling" || id == "shadow_mote" || id == "night_weaver" ||
            id == "abyss_watcher" || id == "dread_knight") ? 30 : 18;
}

} // namespace Data
