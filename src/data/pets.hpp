#pragma once
#include <cstdint>
#include <string>

namespace Data {

enum class PetMoveStyle : uint8_t { Cat = 0, Dog, Bird, Hop, Float, Crawl, Slither };
enum class PetCategory : uint8_t { Cat = 0, Dog, Bird, Special, Rabbit, Reptile };

struct PetDef {
    const char* id;
    const char* name;
    PetCategory category;
    PetMoveStyle moveStyle;
    const char* description;
    float speed;
    float scale;
};

// All 29 pets are free and unlocked on Wii
inline constexpr PetDef ALL_PETS[] = {
    { "tabby_cat",        "Tabby Cat",        PetCategory::Cat,     PetMoveStyle::Cat,   "Brisk orange tabby that darts around obstacles.", 96.0f, 1.0f },
    { "tuxedo_cat",       "Tuxedo Cat",       PetCategory::Cat,     PetMoveStyle::Cat,   "Dapper black-and-white kitty with golden eyes.",  96.0f, 1.0f },
    { "calico_cat",       "Calico Cat",       PetCategory::Cat,     PetMoveStyle::Cat,   "Patchwork cream, ginger, and charcoal cat.",      96.0f, 1.0f },
    { "siamese_cat",      "Siamese Cat",      PetCategory::Cat,     PetMoveStyle::Cat,   "Sleek cream cat with cocoa points and blue eyes.",98.0f, 1.0f },
    { "black_cat",        "Black Cat",        PetCategory::Cat,     PetMoveStyle::Cat,   "Sleek midnight-black cat with bright golden eyes.",97.0f, 1.0f },
    { "golden_pup",       "Golden Pup",       PetCategory::Dog,     PetMoveStyle::Dog,   "Loyal golden puppy that trots behind you.",       74.0f, 1.0f },
    { "corgi",            "Corgi",            PetCategory::Dog,     PetMoveStyle::Dog,   "Stubby-legged corgi with big perky ears.",        72.0f, 1.0f },
    { "husky",            "Husky",            PetCategory::Dog,     PetMoveStyle::Dog,   "Fluffy frost-coated pup with ice-blue eyes.",     76.0f, 1.0f },
    { "shiba",            "Shiba Inu",        PetCategory::Dog,     PetMoveStyle::Dog,   "Plucky fox-red pup with a curled tail.",          75.0f, 1.0f },
    { "samoyed",          "Samoyed",          PetCategory::Dog,     PetMoveStyle::Dog,   "Big fluffy cloud-white dog with a gentle trot.",  70.0f, 1.25f },
    { "bluejay",          "Bluejay",          PetCategory::Bird,    PetMoveStyle::Bird,  "Crested songbird that flies and flaps to keep up.",98.0f, 1.0f },
    { "cardinal",         "Cardinal",         PetCategory::Bird,    PetMoveStyle::Bird,  "Crimson bird that flutters overhead.",            98.0f, 1.0f },
    { "barn_owl",         "Barn Owl",         PetCategory::Bird,    PetMoveStyle::Bird,  "Silent nocturnal owl that glides above hazards.", 94.0f, 1.0f },
    { "parrot",           "Parrot",           PetCategory::Bird,    PetMoveStyle::Bird,  "Tropical emerald macaw with bright plumage.",     98.0f, 1.0f },
    { "raven",            "Raven",            PetCategory::Bird,    PetMoveStyle::Bird,  "Midnight-violet raven with a glossy sheen.",      100.0f, 1.0f },
    { "pocket_dragon",    "Pocket Dragon",    PetCategory::Special, PetMoveStyle::Bird,  "Tiny emerald dragonet that flaps along beside you.",96.0f, 1.0f },
    { "starlight_wisp",   "Starlight Wisp",   PetCategory::Special, PetMoveStyle::Float, "Cozy lantern-spirit of shimmering starlight.",    88.0f, 1.0f },
    { "mini_shoggoth",    "Mini Shoggoth",    PetCategory::Special, PetMoveStyle::Float, "Friendly three-eyed eldritch blob from the deep.",80.0f, 1.0f },
    { "clockwork_beetle", "Brass Bot",        PetCategory::Special, PetMoveStyle::Cat,   "Wind-up clockwork scarab with a glowing core.",   92.0f, 1.0f },
    { "moss_frog",        "Moss Frog",        PetCategory::Special, PetMoveStyle::Hop,   "Chubby dungeon frog that leaps after you.",       84.0f, 1.0f },
    { "space_axolotl",    "Space Axolotl",    PetCategory::Special, PetMoveStyle::Float, "Cosmic pink axolotl swimming through thin air.",  86.0f, 1.0f },
    { "phantom_kitty",    "Phantom Kitty",    PetCategory::Special, PetMoveStyle::Float, "Spectral cyan cat that drifts effortlessly.",     94.0f, 1.0f },
    { "glimmer_slime",    "Glimmer Slime",    PetCategory::Special, PetMoveStyle::Hop,   "Bouncy amethyst crystal slime.",                  78.0f, 1.0f },
    { "toadstool_pal",    "Sporeling",        PetCategory::Special, PetMoveStyle::Dog,   "Waddling spotted mushroom buddy.",                72.0f, 1.0f },
        { "snow_bunny",       "Snow Bunny",       PetCategory::Rabbit,  PetMoveStyle::Hop,     "Fluffy white bunny with rosy ears and a cotton tail.", 82.0f, 1.0f },
        { "cocoa_bunny",      "Cocoa Bunny",      PetCategory::Rabbit,  PetMoveStyle::Hop,     "Cheerful brown rabbit with a white belly and tail.", 84.0f, 1.0f },
        { "lop_bunny",        "Lop Bunny",        PetCategory::Rabbit,  PetMoveStyle::Hop,     "Sleepy grey lop with floppy ears that bounce as it hops.", 80.0f, 1.0f },
        { "sleepy_turtle",    "Sleepy Turtle",    PetCategory::Reptile, PetMoveStyle::Crawl,   "Moves incredibly slowly. It will get there eventually.", 11.0f, 1.0f },
        { "garden_snake",     "Garden Snake",     PetCategory::Reptile, PetMoveStyle::Slither, "Slithers across the floor in lazy S-curves.",     70.0f, 1.0f },};
inline constexpr int PET_COUNT = sizeof(ALL_PETS) / sizeof(ALL_PETS[0]);

inline const PetDef* findPet(const std::string& id) {
    if (id.empty() || id == "none") return nullptr;
    for (int i = 0; i < PET_COUNT; ++i) {
        if (id == ALL_PETS[i].id) return &ALL_PETS[i];
    }
    return nullptr;
}

} // namespace Data
