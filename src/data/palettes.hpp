#pragma once
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace Data {

struct PlayerPalette {
    const char* id;
    uint32_t cloak;
    uint32_t trim;
    uint32_t skin;
    uint32_t hat;
};

inline constexpr PlayerPalette PLAYER_PALETTES[] = {
    { "lavender", 0x9d7ce8, 0xf49ac1, 0xffe5d9, 0x5c43a8 },
    { "cyan",     0x4cc9f0, 0xffe066, 0xffd6ba, 0x2b6cb0 },
    { "rose",     0xf472b6, 0xd0f4de, 0xffe5d9, 0x9d174d },
    { "mint",     0x34d399, 0xfde68a, 0xffedd5, 0x065f46 },
    { "amber",    0xfbbf24, 0xfda4af, 0xfde2c8, 0x92400e },
    { "indigo",   0x6366f1, 0x67e8f9, 0xe2e8f0, 0x312e81 },
    { "coral",    0xfb7185, 0xfef08a, 0xffe4e6, 0x9f1239 },
    { "ghost",    0xcbd5e1, 0xc084fc, 0xf8fafc, 0x475569 },
};
inline constexpr int BASE_PALETTE_COUNT = 8;

struct SelectableAvatar {
    const char* id;
    const char* label;
    bool isDlc;
};

// All 42 avatars are free and unlocked on Wii
inline constexpr SelectableAvatar ALL_AVATARS[] = {
    { "lavender",      "LAVENDER",   false },
    { "cyan",          "CYAN",       false },
    { "rose",          "ROSE",       false },
    { "mint",          "MINT",       false },
    { "amber",         "AMBER",      false },
    { "indigo",        "INDIGO",     false },
    { "coral",         "CORAL",      false },
    { "ghost",         "GHOST",      false },
    { "wizard",        "WIZARD",     true },
    { "hitman",        "HITMAN",     true },
    { "skeleton",      "SKELETON",   true },
    { "robot",         "ROBOT",      true },
    { "astronaut",     "ASTRONAUT",  true },
    { "demon",         "DEMON",      true },
    { "zombie",        "ZOMBIE",     true },
    { "plague_doctor", "PLAGUE DOC", true },
    { "toga",          "TOGA SAGE",  true },
    { "aviator",       "AVIATOR",    true },
    { "pirate",        "PIRATE",     true },
    { "ninja",         "NINJA",      true },
    { "knight",        "KNIGHT",     true },
    { "cyberpunk",     "CYBERPUNK",  true },
    { "alien",         "ALIEN",      true },
    { "vampire",       "VAMPIRE",    true },
    { "chef",          "CHEF",       true },
    { "clown",         "CLOWN",      true },
    { "cowboy",        "COWBOY",     true },
    { "samurai",       "SAMURAI",    true },
    { "mummy",         "MUMMY",      true },
    { "mushroom",      "FUNGUS",     true },
    { "scarecrow",     "SCARECROW",  true },
    { "royal",         "MONARCH",    true },
    { "diver",         "DIVER",      true },
    { "frog",          "FROG",       true },
    { "raider",        "RAIDER",     true },
    { "nyarlathotep",  "NYARLATHOTEP", true },
    { "emperor",       "EMPEROR",    true },
    { "chicken_man",   "CHICKEN MAN", true },
    { "banana_man",    "BANANA MAN", true },
    { "biohazard",     "BIOHAZARD",  true },
    { "demoness",      "DEMONESS",   true },
    { "flames",        "FLAMES",     true },
};
inline constexpr int ALL_AVATAR_COUNT = sizeof(ALL_AVATARS) / sizeof(ALL_AVATARS[0]);

inline constexpr int MAX_TRAIL_STRIPS = 6;
inline constexpr int MAX_TRAILS = 2;

// One reacting trail (cloth cape or hair): a chain of strips hung from a shoulder/head anchor. widths are the strip
// widths in sprite px top-down, anchor is the y offset from the sprite centre where the chain hangs.
struct CapeStyle {
    uint32_t color, edge, trim, shade;
    int strips;
    float widths[MAX_TRAIL_STRIPS];
    float anchor;
};

// Trails drawn in order (later over earlier, all behind the sprite)
struct CapeSet {
    int count;
    CapeStyle trails[MAX_TRAILS];
};

// Skins with reacting trails (port of the browser CAPED_SKINS); nullptr for every other skin
inline const CapeSet* capeStyleFor(const std::string& id) {
    static constexpr CapeSet RAIDER   = { 1, { { 0xc2a173, 0x8f7048, 0x6b5233, 0xa8864f, 4, { 10, 11, 12, 13, 0 }, 3.0f } } };
    static constexpr CapeSet EMPEROR  = { 1, { { 0xf8fafc, 0xcbd5e1, 0xfbbf24, 0xe2e8f0, 4, { 10, 11, 12, 13, 0 }, 3.0f } } };
    static constexpr CapeSet DEMONESS = { 1, { { 0x34304a, 0x34304a, 0x262235, 0x2b2840, 5, { 10, 11, 11, 11, 11, 0 }, -4.0f } } };
    if (id == "raider") return &RAIDER;
    if (id == "emperor") return &EMPEROR;
    if (id == "demoness") return &DEMONESS;
    return nullptr;
}

inline int findAvatarIndex(const std::string& id) {
    for (int i = 0; i < ALL_AVATAR_COUNT; ++i) {
        if (id == ALL_AVATARS[i].id) return i;
    }
    return 0;
}

inline const char* avatarLabel(const std::string& id) {
    for (int i = 0; i < ALL_AVATAR_COUNT; ++i) {
        if (id == ALL_AVATARS[i].id) return ALL_AVATARS[i].label;
    }
    return "LAVENDER";
}

inline const char* pickRandomPaletteId(const std::vector<std::string>& exclude = {}) {
    std::vector<const char*> avail;
    for (int i = 0; i < BASE_PALETTE_COUNT; ++i) {
        bool ex = false;
        for (const auto& s : exclude) {
            if (s == PLAYER_PALETTES[i].id) { ex = true; break; }
        }
        if (!ex) avail.push_back(PLAYER_PALETTES[i].id);
    }
    if (avail.empty()) return PLAYER_PALETTES[std::rand() % BASE_PALETTE_COUNT].id;
    return avail[std::rand() % avail.size()];
}

} // namespace Data
