#pragma once
#include "core/types.hpp"
#include <array>

struct GeneratedFloor {
    int levelIndex = 0;
    uint32_t seed = 0;
    LevelModifierId modifier = LevelModifierId::None;
    std::array<std::array<RoomData, 6>, 6> rooms;
};

namespace DungeonGenerator {

GeneratedFloor generateFloor(int levelIndex, uint32_t floorSeed, int playerCount = 1);
GeneratedFloor generateTutorialFloor(uint32_t floorSeed);
GeneratedFloor generateTestFloor(uint32_t floorSeed);

} // namespace DungeonGenerator
