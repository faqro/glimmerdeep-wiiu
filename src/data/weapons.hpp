#pragma once
#include "core/types.hpp"
#include <string>

namespace Data {

inline constexpr WeaponDef WEAPONS[] = {
    { "moonblade",         "Moonblade",         ItemRarity::Common,    "Fast slash (2 dmg)",                                    WeaponStyle::MeleeArc,        2.0f,  30,  260, 34.0f,  0, 0.0f,   "item_moonblade",         0xf49ac1, 0,  false },
    { "starstring_bow",    "Starstring Bow",    ItemRarity::Common,    "Star arrows (3 dmg)",                                   WeaponStyle::Bow,             3.0f,  12,   360, 280.0f, 0, 260.0f, "item_starstring_bow",    0xffe066, 0,  false },
    { "wisp_staff",        "Wisp Staff",        ItemRarity::Uncommon,  "Homing wisps (2 dmg)",                                  WeaponStyle::HomingStaff,     2.0f,  10,  420, 240.0f, 0, 145.0f, "item_wisp_staff",        0x80ffea, 0,  false },
    { "ember_staff",       "Ember Staff",       ItemRarity::Rare,      "Fireballs (2 dmg + burn)",                              WeaponStyle::Fireball,        2.0f,  32,  380, 240.0f, 0, 185.0f, "item_ember_staff",       0xff6b35, 0,  false },
    { "flamethrower",      "Flamethrower",      ItemRarity::Rare,      "Hold to spray continuous fire (15s total)",             WeaponStyle::Flamethrower,    0.5f,  150, 0,   88.0f,  0, 165.0f, "item_flamethrower",      0xff6b35, 30, false },
    { "cloudbreaker",      "Cloudbreaker",      ItemRarity::Uncommon,  "Heavy slam (5 dmg, 1 stam)",                            WeaponStyle::HeavySlam,       5.0f,  12,   580, 42.0f,  1, 0.0f,   "item_cloudbreaker",      0xb8a1ff, 0,  false },
    { "starcleaver",       "Starcleaver",       ItemRarity::Uncommon,  "4 dmg, cuts bolts, slow",                               WeaponStyle::HeavySword,      4.0f,  10,  880, 40.0f,  0, 0.0f,   "item_starcleaver",       0xffd275, 0,  false },
    { "dream_reaper",      "Dream Reaper",      ItemRarity::Rare,      "Boomerang (4.5 dmg x2)",                                WeaponStyle::Boomerang,       4.5f,  10,  480, 140.0f, 0, 285.0f, "item_dream_reaper",      0xff75c3, 0,  false },
    { "prism_wand",        "Prism Wand",        ItemRarity::Rare,      "0.25s piercing white laser (4 dmg)",                    WeaponStyle::PrismBounce,     4.0f,  8,   450, 260.0f, 0, 200.0f, "item_prism_wand",        0x70f8ff, 0,  false },
    { "frost_needle",      "Frost Needle",      ItemRarity::Uncommon,  "Slows foes (2 dmg)",                                    WeaponStyle::FrostNeedle,     2.0f,  12,  320, 220.0f, 0, 220.0f, "item_frost_needle",      0x9bf6ff, 0,  false },
    { "bubble_wand",       "Bubble Wand",       ItemRarity::Rare,      "Traps foes (1 dmg)",                                    WeaponStyle::Bubble,          1.0f,  16,   440, 170.0f, 0, 120.0f, "item_bubble_wand",       0xffb3e6, 0,  false },
    { "thorn_whip",        "Thorn Whip",        ItemRarity::Common,    "Pulls foes in (2 dmg)",                                 WeaponStyle::WhipPull,        2.0f,  16,  360, 46.0f,  0, 0.0f,   "item_thorn_whip",        0x34d399, 0,  false },
    { "lantern_flail",     "Lantern Flail",     ItemRarity::Uncommon,  "360 spin hit (3 dmg)",                                  WeaponStyle::SpinFlail,       3.0f,  10,  460, 36.0f,  0, 0.0f,   "item_lantern_flail",     0xffd275, 0,  false },
    { "echo_dagger",       "Echo Dagger",       ItemRarity::Uncommon,  "Strikes twice (2 dmg)",                                 WeaponStyle::EchoBlade,       2.0f,  12,  340, 30.0f,  0, 0.0f,   "item_echo_dagger",       0xc084fc, 0,  false },
    { "honey_hammer",      "Honey Hammer",      ItemRarity::Uncommon,  "3 dmg + slows foes",                                    WeaponStyle::HoneySlam,       3.0f,  16,  500, 36.0f,  0, 0.0f,   "item_honey_hammer",      0xfbbf24, 0,  false },
    { "shadow_fork",       "Shadow Fork",       ItemRarity::SuperRare, "Spear poke in a line (4 dmg, knockback)",               WeaponStyle::MeleeArc,        4.0f,  16,  380, 64.0f,  0, 0.0f,   "item_shadow_fork",       0x8b5cf6, 0,  false },
    { "crescent_katana",   "Crescent Katana",   ItemRarity::Rare,      "Swift blade (3 dmg)",                                   WeaponStyle::MeleeArc,        3.0f,  16,  210, 36.0f,  0, 0.0f,   "item_crescent_katana",   0xf49ac1, 0,  false },
    { "vine_scythe",       "Vine Scythe",       ItemRarity::Uncommon,  "3 dmg + burn/rot",                                      WeaponStyle::VenomBlade,      3.0f,  12,  400, 38.0f,  0, 0.0f,   "item_vine_scythe",       0x9ef01a, 0,  false },
    { "sun_rapier",        "Sun Rapier",        ItemRarity::Common,    "Long thrust (2 dmg)",                                   WeaponStyle::MeleeArc,        2.0f,  14,  230, 42.0f,  0, 0.0f,   "item_sun_rapier",        0xffe066, 0,  false },
    { "frost_fang",        "Frost Fang",        ItemRarity::Uncommon,  "Chill slash (3 dmg)",                                   WeaponStyle::FrostBlade,      3.0f,  16,  320, 34.0f,  0, 0.0f,   "item_frost_fang",        0x9bf6ff, 0,  false },
    { "obsidian_axe",      "Obsidian Axe",      ItemRarity::Rare,      "5 dmg, heavy knock",                                    WeaponStyle::HeavySlam,       5.0f,  12,   650, 38.0f,  1, 0.0f,   "item_obsidian_axe",      0xa855f7, 0,  false },
    { "crystal_glaive",    "Crystal Glaive",    ItemRarity::Uncommon,  "Long reach (3 dmg)",                                    WeaponStyle::MeleeArc,        3.0f,  12,  360, 46.0f,  0, 0.0f,   "item_crystal_glaive",    0x6ef3ff, 0,  false },
    { "star_cannon",       "Star Cannon",       ItemRarity::Rare,      "Heavy blast (5 dmg) & opens secret walls.",                WeaponStyle::HeavyCannon,     5.0f,  8,   360, 240.0f, 1, 210.0f, "item_star_cannon",       0xffe066, 0,  false },
    { "mushroom_staff",    "Mushroom Staff",    ItemRarity::Uncommon,  "Bouncing spores (2 dmg)",                               WeaponStyle::BounceSpore,     2.0f,  12,  390, 240.0f, 0, 165.0f, "item_mushroom_staff",    0xf472b6, 0,  false },
    { "comet_slingshot",   "Comet Slingshot",   ItemRarity::Uncommon,  "Gains dmg over range",                                  WeaponStyle::CometShot,       2.0f,  12,  350, 260.0f, 0, 230.0f, "item_comet_slingshot",   0x67e8f9, 0,  false },
    { "lunar_chakram",     "Lunar Chakram",     ItemRarity::Rare,      "Multi-slice lunar disc (2 dmg/tick)",                   WeaponStyle::Boomerang,       2.0f,  10,  360, 150.0f, 0, 235.0f, "item_lunar_chakram",     0xa0c4ff, 0,  false },
    { "spark_wand",        "Spark Wand",        ItemRarity::Common,    "30-deg spark arc (1 dmg)",                              WeaponStyle::FanSpread,       1.0f,  14,  280, 200.0f, 0, 215.0f, "item_spark_wand",        0xfef08a, 0,  false },
    { "void_orb",          "Void Orb",          ItemRarity::Rare,      "Heavy dark orb (4 dmg)",                                WeaponStyle::Bow,             4.0f,  10,   520, 220.0f, 0, 140.0f, "item_void_orb",          0xff47b6, 0,  false },
    { "petal_fan",         "Petal Fan",         ItemRarity::Common,    "3-petal burst (1 dmg)",                                 WeaponStyle::FanSpread,       1.0f,  12,  360, 180.0f, 0, 190.0f, "item_petal_fan",         0xffb3e6, 0,  false },
    { "thunder_rod",       "Thunder Rod",       ItemRarity::Rare,      "Instant lightning bolt (3 dmg)",                        WeaponStyle::Bow,             3.0f,  7,   320, 260.0f, 0, 310.0f, "item_thunder_rod",       0x70f8ff, 0,  false },
    { "acorn_blaster",     "Acorn Blaster",     ItemRarity::Common,    "Bouncy acorn (2 dmg)",                                  WeaponStyle::BounceSpore,     2.0f,  12,  350, 220.0f, 0, 195.0f, "item_acorn_blaster",     0xd97706, 0,  false },
    { "aurora_harp",       "Aurora Harp",       ItemRarity::Rare,      "Hold for homing notes (0.75 dmg)",                      WeaponStyle::HomingStaff,     0.75f, 36,  180, 240.0f, 0, 160.0f, "item_aurora_harp",       0x66ffd9, 0,  false },
    { "slime_launcher",    "Slime Launcher",    ItemRarity::Uncommon,  "Slows foes (2 dmg)",                                    WeaponStyle::FrostNeedle,     2.0f,  12,  360, 210.0f, 0, 175.0f, "item_slime_launcher",    0xa6ff4d, 0,  false },
    { "astral_greatsword", "Astral Greatsword", ItemRarity::SuperRare, "6 dmg, deflects bolts",                                 WeaponStyle::HeavySword,      6.0f,  12,   620, 42.0f,  1, 0.0f,   "item_astral_greatsword", 0xffe066, 54, true },
    { "celestial_scepter", "Celestial Scepter", ItemRarity::SuperRare, "4 dmg homing shock bolts",                              WeaponStyle::HomingStaff,     4.0f,  10,  360, 260.0f, 0, 265.0f, "item_celestial_scepter", 0x6ef3ff, 52, true },
    { "eclipse_bow",       "Eclipse Bow",       ItemRarity::SuperRare, "3x 3-dmg spread",                                       WeaponStyle::FanSpread,       3.0f,  12,   380, 260.0f, 0, 260.0f, "item_eclipse_bow",       0xff47b6, 48, true },
    { "shugorons_horn",    "Shugoron's Horn",   ItemRarity::Secret,    "12 dmg strike + 5 dmg chain lightning to all foes",     WeaponStyle::LightningHorn,   12.0f, 7,   480, 38.0f,  0, 0.0f,   "item_shugorons_horn",    0xffb326, 0,  false },
    { "umbral_lance",      "Umbral Lance",      ItemRarity::SuperRare, "Charge through foes (replaces dash)",                   WeaponStyle::LanceCharge,     4.0f,  10,  500, 96.0f,  1, 0.0f,   "item_umbral_lance",      0x8b5cf6, 0,  false },
    { "black_staff",       "Black Staff",       ItemRarity::Secret,    "Raises up to 4 skeletons that follow you (7 uses)",     WeaponStyle::NecromancyStaff, 2.0f,  7,   450, 220.0f, 0, 0.0f,   "item_black_staff",       0xc084fc, 0,  false },
    { "haunters_eye",      "Haunter's Eye",     ItemRarity::Secret,    "Hold to fire burning light beam (15s total)",           WeaponStyle::BeamPrism,       3.0f,  150, 0,   320.0f, 0, 0.0f,   "item_haunters_eye",      0xffb326, 0,  false },
};
inline constexpr int WEAPON_COUNT = sizeof(WEAPONS) / sizeof(WEAPONS[0]);

inline const WeaponDef* findWeapon(const std::string& id) {
    for (int i = 0; i < WEAPON_COUNT; ++i) {
        if (id == WEAPONS[i].id) return &WEAPONS[i];
    }
    return nullptr;
}

inline bool isMeleeStyle(WeaponStyle st) {
    switch (st) {
        case WeaponStyle::MeleeArc:
        case WeaponStyle::HeavySlam:
        case WeaponStyle::HeavySword:
        case WeaponStyle::EchoBlade:
        case WeaponStyle::WhipPull:
        case WeaponStyle::SpinFlail:
        case WeaponStyle::HoneySlam:
        case WeaponStyle::FrostBlade:
        case WeaponStyle::VenomBlade:
        case WeaponStyle::LightningHorn:
            return true;
        default:
            return false;
    }
}

} // namespace Data
