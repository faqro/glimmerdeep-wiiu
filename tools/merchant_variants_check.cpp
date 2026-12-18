// Host check: merchant ids are deterministic per floor seed, in range, and distinct within a floor (up to 5).
// Build: g++ -std=c++20 -Isrc -Iassets_gen tools/merchant_variants_check.cpp src/game/dungeon_gen.cpp
//        src/game/inventory.cpp (plus whatever else the linker asks for) -o merchant_check
// With "dump" as argv[1] it prints "<level> <seed>: ids..." lines for comparing with the Phaser reference.
#include "game/dungeon_gen.hpp"
#include "core/save.hpp"
#include <cstdio>
#include <cstring>
#include <vector>

// Host stubs: inventory.cpp only needs these for item discovery bookkeeping.
SaveManager g_save;
void SaveManager::discoverItem(const std::string&) {}

static std::vector<int> merchantIds(const GeneratedFloor& f) {
    std::vector<int> ids;
    for (int y = 0; y < 6; ++y)
        for (int x = 0; x < 6; ++x)
            if (f.rooms[y][x].exists && f.rooms[y][x].type == RoomType::Merchant) ids.push_back(f.rooms[y][x].merchantId);
    return ids;
}

int main(int argc, char** argv) {
    const bool dump = argc > 1 && std::strcmp(argv[1], "dump") == 0;
    int failures = 0, merchantFloors = 0;
    for (int level = 0; level < 7; ++level) {
        for (uint32_t seed = 1; seed <= 60; ++seed) {
            const uint32_t s = seed * 2654435u + 12345u;
            auto a = merchantIds(DungeonGenerator::generateFloor(level, s, 1));
            auto b = merchantIds(DungeonGenerator::generateFloor(level, s, 2));
            if (a != b) { std::printf("FAIL nondeterministic level %d seed %u\n", level, s); ++failures; }
            if (!a.empty()) ++merchantFloors;
            for (size_t i = 0; i < a.size(); ++i) {
                if (a[i] < 0 || a[i] > 4) { std::printf("FAIL out of range\n"); ++failures; }
                for (size_t j = 0; j < i && i < 5; ++j)
                    if (a[i] == a[j]) { std::printf("FAIL duplicate level %d seed %u\n", level, s); ++failures; }
            }
            if (dump) {
                std::printf("%d %u:", level, s);
                for (int id : a) std::printf(" %d", id);
                std::printf("\n");
            }
        }
    }
    std::printf("%s (%d floors with merchants)\n", failures ? "FAILED" : "OK", merchantFloors);
    return failures ? 1 : 0;
}
