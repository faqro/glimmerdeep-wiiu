#include "game/dungeon_gen.hpp"
#include "core/rng.hpp"
#include "data/biomes.hpp"
#include "data/enemies.hpp"
#include "data/items.hpp"
#include "data/weapons.hpp"
#include "game/inventory.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <queue>
#include <set>

namespace DungeonGenerator {

namespace {

std::vector<ShopStockItem> generateMerchantStock(int levelIndex, SeededRandom& rng) {
    std::vector<ShopStockItem> stock;
    std::vector<std::string> normalWeapons, normalConsumables, normalArtifacts, superRareMerchant;

    for (int i = 0; i < Data::WEAPON_COUNT; ++i) {
        const auto& w = Data::WEAPONS[i];
        if (w.merchantOnly) superRareMerchant.emplace_back(w.id);
        else if (std::string(w.id) != "moonblade" && w.rarity != ItemRarity::Secret) normalWeapons.emplace_back(w.id);
    }
    for (int i = 0; i < Data::CONSUMABLE_COUNT; ++i) {
        const auto& c = Data::CONSUMABLES[i];
        if (c.merchantOnly) superRareMerchant.emplace_back(c.id);
        else if (c.rarity != ItemRarity::Secret) normalConsumables.emplace_back(c.id);
    }
    for (int i = 0; i < Data::ARTIFACT_COUNT; ++i) {
        const auto& a = Data::ARTIFACTS[i];
        if (a.merchantOnly) superRareMerchant.emplace_back(a.id);
        else if (a.rarity != ItemRarity::Secret && !(levelIndex >= 6 && std::string(a.id) == "wandering_eye")) {
            normalArtifacts.emplace_back(a.id);
        }
    }

    std::string wId = rng.pick(normalWeapons);
    std::string cId = rng.pick(normalConsumables);
    bool hasEye = std::find(normalArtifacts.begin(), normalArtifacts.end(), "wandering_eye") != normalArtifacts.end();
    bool forceEye = (levelIndex == 1 && hasEye && rng.chance(0.25));
    std::string aId = forceEye ? std::string("wandering_eye") : rng.pick(normalArtifacts);

    const auto* cDef = Data::findConsumable(cId);
    const auto* aDef = Data::findArtifact(aId);
    stock.push_back({ wId, rng.integer(22, 34), false });
    stock.push_back({ cId, cDef ? cDef->price : 16, false });
    stock.push_back({ aId, aDef ? aDef->price : 20, false });

    if (!superRareMerchant.empty() && rng.chance(0.1)) {
        std::string srId = rng.pick(superRareMerchant);
        int price = 50;
        if (const auto* sw = Data::findWeapon(srId)) price = sw->price ? sw->price : 50;
        else if (const auto* sc = Data::findConsumable(srId)) price = sc->price;
        else if (const auto* sa = Data::findArtifact(srId)) price = sa->price;
        int slotIdx = forceEye ? rng.integer(0, 1) : rng.integer(0, 2);
        stock[slotIdx] = { srId, price, false };
    }
    return stock;
}

// 5x5 cell perfect maze inside the 9x9 interior; returns the wall tiles in row-major order.
std::vector<std::pair<int, int>> generateMazeWalls(uint32_t roomSeed) {
    SeededRandom rng(deriveSeed(roomSeed, 31337, 1));
    const int N = 5;
    std::vector<bool> visited(N * N, false), passageEast(N * N, false), passageSouth(N * N, false);
    static const int steps[4][2] = { {0,-1},{1,0},{0,1},{-1,0} };
    int start = rng.integer(0, N * N - 1);
    visited[start] = true;
    std::vector<int> stack = { start };
    while (!stack.empty()) {
        int cur = stack.back();
        int cx = cur % N, cy = cur / N;
        std::vector<int> options;
        for (int d = 0; d < 4; ++d) {
            int nx = cx + steps[d][0], ny = cy + steps[d][1];
            if (nx < 0 || nx >= N || ny < 0 || ny >= N || visited[ny * N + nx]) continue;
            options.push_back(d);
        }
        if (options.empty()) {
            stack.pop_back();
            continue;
        }
        int d = options[rng.integer(0, static_cast<int>(options.size()) - 1)];
        int nx = cx + steps[d][0], ny = cy + steps[d][1];
        if (d == 1) passageEast[cur] = true;
        else if (d == 3) passageEast[ny * N + nx] = true;
        else if (d == 2) passageSouth[cur] = true;
        else passageSouth[ny * N + nx] = true;
        visited[ny * N + nx] = true;
        stack.push_back(ny * N + nx);
    }

    std::vector<std::pair<int, int>> walls;
    for (int ty = 1; ty <= 9; ++ty) {
        for (int tx = 1; tx <= 9; ++tx) {
            bool oddX = (tx % 2) == 1;
            bool oddY = (ty % 2) == 1;
            if (oddX && oddY) continue;
            if (!oddX && !oddY) {
                walls.emplace_back(tx, ty);
            } else if (!oddX) {
                int cellLeft = ((ty - 1) / 2) * N + (tx / 2 - 1);
                if (!passageEast[cellLeft]) walls.emplace_back(tx, ty);
            } else {
                int cellAbove = (ty / 2 - 1) * N + (tx - 1) / 2;
                if (!passageSouth[cellAbove]) walls.emplace_back(tx, ty);
            }
        }
    }
    return walls;
}

// Layered on top of the finished layout with its own RNG (never the floor RNG); every version must make these exact calls.
void placeMazeAndAnvilRooms(GeneratedFloor& floor, int levelIndex, uint32_t floorSeed) {
    SeededRandom rng(deriveSeed(floorSeed, 9001, 5));
    auto isEnemyRoom = [](const RoomData& r) {
        return r.exists && (r.type == RoomType::Combat || r.type == RoomType::Hazard);
    };
    auto hasSecretConnection = [](const RoomData& r) {
        const auto& c = r.connections;
        return c.secretNorth || c.secretSouth || c.secretEast || c.secretWest;
    };

    if (levelIndex >= 1 && levelIndex <= 5) {
        for (int y = 0; y < 6; ++y) {
            for (int x = 0; x < 6; ++x) {
                RoomData& r = floor.rooms[y][x];
                if (isEnemyRoom(r) && rng.chance(0.04)) r.type = RoomType::Maze;
            }
        }
    }

    if (levelIndex < 2 || levelIndex > 5 || !rng.chance(0.36)) return;

    std::vector<RoomData*> candidates;
    for (int y = 0; y < 6; ++y) {
        for (int x = 0; x < 6; ++x) {
            RoomData& r = floor.rooms[y][x];
            if (isEnemyRoom(r) && !hasSecretConnection(r)) candidates.push_back(&r);
        }
    }
    rng.shuffle(candidates);

    auto connectedWithout = [&](const RoomData* excluded) -> bool {
        std::set<std::pair<int, int>> seen;
        std::queue<std::pair<int, int>> queue;
        seen.insert({0, 2});
        queue.push({0, 2});
        int expected = 0;
        for (int y = 0; y < 6; ++y) {
            for (int x = 0; x < 6; ++x) {
                const RoomData& r = floor.rooms[y][x];
                if (r.exists && r.type != RoomType::Secret && &r != excluded) expected++;
            }
        }
        while (!queue.empty()) {
            auto [x, y] = queue.front(); queue.pop();
            const RoomData& r = floor.rooms[y][x];
            struct Step { bool ok; int dx, dy; } steps[4] = {
                {r.connections.north, 0, -1}, {r.connections.south, 0, 1},
                {r.connections.east, 1, 0}, {r.connections.west, -1, 0}
            };
            for (const auto& s : steps) {
                if (!s.ok) continue;
                int nx = x + s.dx, ny = y + s.dy;
                if (nx < 0 || nx >= 6 || ny < 0 || ny >= 6) continue;
                const RoomData& nr = floor.rooms[ny][nx];
                if (!nr.exists || &nr == excluded || nr.type == RoomType::Secret || seen.count({nx, ny})) continue;
                seen.insert({nx, ny});
                queue.push({nx, ny});
            }
        }
        return static_cast<int>(seen.size()) == expected;
    };

    for (RoomData* candPtr : candidates) {
        RoomData& cand = *candPtr;
        if (!connectedWithout(&cand)) continue;

        struct ParentOpt { int nx, ny; int pSecDir; int backDir; };
        const ParentOpt opts[4] = {
            {cand.gx, cand.gy - 1, 1, 0},
            {cand.gx, cand.gy + 1, 0, 1},
            {cand.gx + 1, cand.gy, 3, 2},
            {cand.gx - 1, cand.gy, 2, 3},
        };
        std::vector<ParentOpt> validParents;
        for (const auto& o : opts) {
            if (o.nx < 0 || o.nx >= 6 || o.ny < 0 || o.ny >= 6) continue;
            if ((o.nx == 0 && o.ny == 2) || (o.nx == 5 && o.ny == 2)) continue;
            const RoomData& pr = floor.rooms[o.ny][o.nx];
            if (pr.exists && pr.type != RoomType::Secret && !hasSecretConnection(pr)) validParents.push_back(o);
        }
        if (validParents.empty()) continue;

        ParentOpt chosen = rng.pick(validParents);
        RoomData& parent = floor.rooms[chosen.ny][chosen.nx];

        if (cand.connections.north && cand.gy > 0 && floor.rooms[cand.gy - 1][cand.gx].exists) floor.rooms[cand.gy - 1][cand.gx].connections.south = false;
        if (cand.connections.south && cand.gy < 5 && floor.rooms[cand.gy + 1][cand.gx].exists) floor.rooms[cand.gy + 1][cand.gx].connections.north = false;
        if (cand.connections.east && cand.gx < 5 && floor.rooms[cand.gy][cand.gx + 1].exists) floor.rooms[cand.gy][cand.gx + 1].connections.west = false;
        if (cand.connections.west && cand.gx > 0 && floor.rooms[cand.gy][cand.gx - 1].exists) floor.rooms[cand.gy][cand.gx - 1].connections.east = false;
        cand.connections = RoomConnection{};

        cand.type = RoomType::Anvil;
        if (chosen.pSecDir == 0) parent.connections.secretNorth = true;
        else if (chosen.pSecDir == 1) parent.connections.secretSouth = true;
        else if (chosen.pSecDir == 2) parent.connections.secretEast = true;
        else parent.connections.secretWest = true;
        parent.anvilWall = true;

        if (chosen.backDir == 0) cand.connections.north = true;
        else if (chosen.backDir == 1) cand.connections.south = true;
        else if (chosen.backDir == 2) cand.connections.east = true;
        else cand.connections.west = true;
        return;
    }
}

// Floors 4-6 get a 50% chance of one extra healing room; own RNG so the rest of the floor is unchanged.
void placeExtraHealingRoom(GeneratedFloor& floor, int levelIndex, uint32_t floorSeed) {
    if (levelIndex < 3 || levelIndex > 5) return;
    SeededRandom rng(deriveSeed(floorSeed, 9002, 7));
    if (!rng.chance(0.5)) return;
    std::vector<RoomData*> candidates;
    for (int y = 0; y < 6; ++y) {
        for (int x = 0; x < 6; ++x) {
            RoomData& r = floor.rooms[y][x];
            if (r.exists && (r.type == RoomType::Combat || r.type == RoomType::Hazard)) candidates.push_back(&r);
        }
    }
    if (candidates.empty()) return;
    rng.pick(candidates)->type = RoomType::Healing;
}

std::vector<int> shuffledMerchantIds(uint32_t floorSeed) {
    SeededRandom rng(deriveSeed(floorSeed, 9003, 11));
    std::vector<int> ids = { 0, 1, 2, 3, 4 };
    rng.shuffle(ids);
    return ids;
}

// Each merchant room gets a different one of the 5 merchants (row-major, repeating past 5); own RNG.
void assignMerchantVariants(GeneratedFloor& floor, uint32_t floorSeed) {
    const std::vector<int> ids = shuffledMerchantIds(floorSeed);
    size_t n = 0;
    for (int y = 0; y < 6; ++y) {
        for (int x = 0; x < 6; ++x) {
            RoomData& r = floor.rooms[y][x];
            if (r.exists && r.type == RoomType::Merchant) {
                r.merchantId = ids[n % ids.size()];
                ++n;
            }
        }
    }
}

void populateRoom(RoomData& room, const Data::BiomeConfig& biome, int levelIndex, SeededRandom& floorRng, int playerCount) {
    SeededRandom rng(room.seed);
    room.templateId = rng.integer(0, 5);

    if (room.type == RoomType::Start) {
        room.cleared = true;
        room.healingUsed = false;
        return;
    }

    if (room.type == RoomType::Combat || room.type == RoomType::Hazard) {
        std::string primaryId = rng.pick(biome.enemyPool);
        bool useTwo = biome.enemyPool.size() > 1 && rng.chance(0.4);
        std::vector<const char*> secPool;
        for (const char* eid : biome.enemyPool) {
            if (primaryId != eid) secPool.push_back(eid);
        }
        std::string secondaryId = (useTwo && !secPool.empty()) ? std::string(rng.pick(secPool)) : primaryId;

        const auto* primaryDef = Data::findEnemy(primaryId);
        int hp0 = primaryDef ? primaryDef->hp : 4;
        int strengthBase = hp0 <= 4 ? 4 : (hp0 <= 6 ? 3 : (hp0 <= 9 ? 2 : 1));
        int levelBonus = levelIndex / 2;
        double playerMult = 1.0 + static_cast<double>(std::max(1, playerCount) - 1) * 0.5;
        int rawCount = static_cast<int>(std::llround(static_cast<double>(strengthBase + rng.integer(0, 1) + levelBonus) * playerMult));
        int count = std::max(1, std::min(9, rawCount));

        for (int i = 0; i < count; ++i) {
            std::string defId = (useTwo && (i % 2 == 1)) ? secondaryId : primaryId;
            const auto* def = Data::findEnemy(defId);
            float ex = static_cast<float>(rng.integer(36, 140));
            float ey = static_cast<float>(rng.integer(36, 140));
            float ehp = static_cast<float>((def ? def->hp : 5) + (levelIndex * 6) / 10);
            char uid[32];
            std::snprintf(uid, sizeof(uid), "e_%d_%d_%d", room.gx, room.gy, i);
            room.enemies.push_back({ uid, defId, ex, ey, ehp, ehp, true, false });
        }
        return;
    }

    if (room.type == RoomType::Elite) {
        std::string eliteId = rng.pick(biome.elitePool);
        const auto* eliteDef = Data::findEnemy(eliteId);
        float hp = static_cast<float>((eliteDef ? eliteDef->hp : 8) * 2 + levelIndex * 2);
        char uid0[32];
        std::snprintf(uid0, sizeof(uid0), "elite_%d_%d_0", room.gx, room.gy);
        room.enemies.push_back({ uid0, eliteId, 88.0f, 88.0f, hp, hp, true, true });

        std::string helperId = rng.pick(biome.enemyPool);
        const auto* helperDef = Data::findEnemy(helperId);
        float hhp = static_cast<float>(helperDef ? helperDef->hp : 4);
        char uid1[32];
        std::snprintf(uid1, sizeof(uid1), "elite_%d_%d_1", room.gx, room.gy);
        room.enemies.push_back({ uid1, helperId, 56.0f, 88.0f, hhp, hhp, true, false });
        return;
    }

    if (room.type == RoomType::Treasure) {
        room.cleared = true;
        char uid[32];
        std::snprintf(uid, sizeof(uid), "chest_%d_%d", room.gx, room.gy);
        LootSpawnState l;
        l.uid = uid;
        l.kind = LootSpawnState::Kind::Chest;
        l.x = 88.0f;
        l.y = 88.0f;
        room.loot.push_back(l);
        return;
    }

    if (room.type == RoomType::Maze) {
        room.cleared = true;
        room.puzzleObstacles = generateMazeWalls(room.seed);
        char uid[32];
        std::snprintf(uid, sizeof(uid), "chest_%d_%d", room.gx, room.gy);
        LootSpawnState l;
        l.uid = uid;
        l.kind = LootSpawnState::Kind::Chest;
        l.x = 88.0f;
        l.y = 88.0f;
        room.loot.push_back(l);
        return;
    }

    if (room.type == RoomType::Anvil) {
        room.cleared = true;
        room.anvilUsed = false;
        return;
    }

    if (room.type == RoomType::Merchant) {
        room.cleared = true;
        room.shopStock = generateMerchantStock(levelIndex, rng);
        return;
    }

    if (room.type == RoomType::Healing) {
        room.cleared = true;
        room.healingUsed = false;
        return;
    }

    if (room.type == RoomType::Event) {
        room.cleared = true;
        room.eventUsed = false;
        static const EventKind evs[] = { EventKind::FairyCircle, EventKind::WishingWell, EventKind::CursedAltar, EventKind::LoreStone };
        room.eventKind = floorRng.pick(evs);
        return;
    }

    if (room.type == RoomType::Secret) {
        room.cleared = false;
        room.puzzleSolved = false;
        static const PuzzleKind kinds[] = { PuzzleKind::Plates, PuzzleKind::MirrorBeam, PuzzleKind::BlockPush, PuzzleKind::LightsOut, PuzzleKind::MemorySimon };
        PuzzleKind kind = floorRng.pick(kinds);
        room.puzzleKind = kind;

        if (kind == PuzzleKind::Plates) {
            room.puzzleObstacles = { {3,2},{3,3},{7,2},{7,3},{3,7},{3,8},{7,7},{7,8},{5,3},{5,7} };
            room.puzzlePlates = {
                {"sp0",2,2,1,false},{"sp1",8,8,2,false},{"sp2",8,2,3,false},{"sp3",2,8,4,false},
                {"sp4",4,4,5,false},{"sp5",6,6,6,false},{"sp6",6,4,7,false},{"sp7",4,6,8,false}
            };
        } else if (kind == PuzzleKind::MirrorBeam) {
            room.puzzleObstacles = { {3,3},{3,4},{6,5},{7,3},{4,7},{6,7} };
            room.hasBeam = true;
            room.beamEmitterTx = 1; room.beamEmitterTy = 2; room.beamEmitterDir = Direction::East;
            room.beamTargetTx = 9; room.beamTargetTy = 8;
            room.puzzleMirrors = {
                {"sm0",4,2,false},{"sm1",4,5,false},{"sm2",2,5,true},{"sm3",2,8,true},
                {"sm4",5,8,false},{"sm5",5,2,false},{"sm6",8,2,false},{"sm7",8,6,true},
                {"sm8",7,6,true},{"sm9",7,8,false}
            };
        } else if (kind == PuzzleKind::BlockPush) {
            room.puzzleObstacles = { {4,3},{6,3},{4,7},{6,7},{5,4} };
            room.hasBlockPuzzle = true;
            room.puzzleBlocks = {
                {"sb0",3,4,3,4},{"sb1",3,6,3,6},{"sb2",7,5,7,5}
            };
            room.puzzleGoals = { {8,3},{8,7},{2,3} };
            room.blockResetTx = 2; room.blockResetTy = 8;
        } else if (kind == PuzzleKind::LightsOut) {
            for (int gy = 0; gy < 3; ++gy) {
                for (int gx = 0; gx < 3; ++gx) {
                    char lid[16];
                    std::snprintf(lid, sizeof(lid), "lt_%d_%d", gx, gy);
                    room.puzzleLights.push_back({ lid, 4 + gx, 4 + gy, gx, gy, true });
                }
            }
            auto toggleAt = [&](int cx, int cy) {
                for (auto& c : room.puzzleLights) {
                    if (std::abs(c.gx - cx) + std::abs(c.gy - cy) <= 1) c.lit = !c.lit;
                }
            };
            std::vector<int> moves = {0,1,2,3,4,5,6,7,8};
            floorRng.shuffle(moves);
            int numScramble = floorRng.integer(4, 6);
            for (int i = 0; i < numScramble; ++i) toggleAt(moves[i] % 3, moves[i] / 3);
            bool allLit = true;
            for (const auto& c : room.puzzleLights) if (!c.lit) allLit = false;
            if (allLit) { toggleAt(1, 1); toggleAt(0, 0); }
        } else {
            for (int i = 0; i < 6; ++i) room.simonSequence.push_back(floorRng.integer(0, 3));
            room.simonProgress = 0;
            room.simonRunes = {
                {"sr0", 0, 5, 3, 0xff5d8f},
                {"sr1", 1, 7, 5, 0x66ffd9},
                {"sr2", 2, 5, 7, 0xffe066},
                {"sr3", 3, 3, 5, 0xc084fc},
            };
        }
        return;
    }

    if (room.type == RoomType::Puzzle) {
        room.puzzleSolved = false;
        static const PuzzleKind kinds[] = { PuzzleKind::Plates, PuzzleKind::MirrorBeam, PuzzleKind::BlockPush };
        PuzzleKind kind = floorRng.pick(kinds);
        room.puzzleKind = kind;
        int variant = floorRng.integer(0, 3);

        if (kind == PuzzleKind::Plates) {
            if (variant == 0) {
                room.puzzleObstacles = { {4,4},{6,4},{4,6},{6,6} };
                room.puzzlePlates = { {"p0",2,2,1,false},{"p1",8,8,2,false},{"p2",8,2,3,false},{"p3",2,8,4,false} };
            } else if (variant == 1) {
                room.puzzleObstacles = { {4,3},{6,3},{4,7},{6,7} };
                room.puzzlePlates = { {"p0",2,3,1,false},{"p1",8,7,2,false},{"p2",2,7,3,false},{"p3",8,3,4,false} };
            } else if (variant == 2) {
                room.puzzleObstacles = { {3,4},{5,3},{7,4},{4,7},{6,7} };
                room.puzzlePlates = { {"p0",2,2,1,false},{"p1",8,2,2,false},{"p2",5,6,3,false},{"p3",2,8,4,false},{"p4",8,8,5,false} };
            } else {
                room.puzzleObstacles = { {3,3},{3,7},{7,3},{7,7},{5,4},{5,6} };
                room.puzzlePlates = { {"p0",2,2,1,false},{"p1",6,5,2,false},{"p2",4,5,3,false},{"p3",8,2,4,false},{"p4",8,8,5,false} };
            }
        } else if (kind == PuzzleKind::MirrorBeam) {
            room.hasBeam = true;
            if (variant == 0) {
                room.puzzleObstacles = { {2,7},{7,7},{8,6},{5,3} };
                room.beamEmitterTx = 2; room.beamEmitterTy = 4; room.beamEmitterDir = Direction::East;
                room.beamTargetTx = 9; room.beamTargetTy = 8;
                room.puzzleMirrors = { {"m0",4,4,true},{"m1",4,2,true},{"m2",8,2,false},{"m3",8,4,true},{"m4",6,4,true},{"m5",6,8,false},{"m6",4,7,true} };
            } else if (variant == 1) {
                room.puzzleObstacles = { {8,5},{1,4},{8,9},{4,3} };
                room.beamEmitterTx = 2; room.beamEmitterTy = 8; room.beamEmitterDir = Direction::North;
                room.beamTargetTx = 9; room.beamTargetTy = 2;
                room.puzzleMirrors = { {"m0",2,2,true},{"m1",6,2,false},{"m2",6,7,true},{"m3",3,7,false},{"m4",3,4,true},{"m5",8,4,true},{"m6",8,2,true},{"m7",8,7,false} };
            } else if (variant == 2) {
                room.puzzleObstacles = { {4,3},{6,7},{3,6},{7,6} };
                room.beamEmitterTx = 1; room.beamEmitterTy = 3; room.beamEmitterDir = Direction::East;
                room.beamTargetTx = 9; room.beamTargetTy = 7;
                room.puzzleMirrors = { {"m0",2,3,false},{"m1",2,8,false},{"m2",5,8,true},{"m3",5,2,true},{"m4",8,2,false},{"m5",8,7,false},{"m6",7,8,true} };
            } else {
                room.puzzleObstacles = { {5,3},{3,5},{7,6},{5,7},{2,4} };
                room.beamEmitterTx = 9; room.beamEmitterTy = 3; room.beamEmitterDir = Direction::West;
                room.beamTargetTx = 2; room.beamTargetTy = 8;
                room.puzzleMirrors = { {"m0",7,3,false},{"m1",7,2,true},{"m2",3,2,true},{"m3",3,4,false},{"m4",6,4,false},{"m5",6,8,true},{"m6",4,8,false},{"m7",4,6,false},{"m8",2,6,true} };
            }
        } else {
            room.hasBlockPuzzle = true;
            room.blockResetTx = 2; room.blockResetTy = 8;
            if (variant == 0) {
                room.puzzleObstacles = { {3,4},{5,4},{7,4},{5,6} };
                room.puzzleGoals = { {3,2},{7,2} };
                room.puzzleBlocks = { {"b0",3,6,3,6},{"b1",7,6,7,6} };
            } else if (variant == 1) {
                room.puzzleObstacles = { {4,3},{6,3},{4,6},{6,6},{5,4} };
                room.puzzleGoals = { {3,2},{5,2},{7,2} };
                room.puzzleBlocks = { {"b0",3,7,3,7},{"b1",5,7,5,7},{"b2",7,7,7,7} };
            } else if (variant == 2) {
                room.puzzleObstacles = { {3,4},{4,4},{6,4},{7,4},{4,7},{6,7} };
                room.puzzleGoals = { {2,2},{5,2},{8,2} };
                room.puzzleBlocks = { {"b0",3,6,3,6},{"b1",5,6,5,6},{"b2",7,6,7,6} };
            } else {
                room.puzzleObstacles = { {3,3},{4,3},{6,5},{7,5},{3,7},{4,7} };
                room.puzzleGoals = { {2,2},{7,2},{8,8} };
                room.puzzleBlocks = { {"b0",2,6,2,6},{"b1",5,4,5,4},{"b2",7,7,7,7} };
            }
        }
        return;
    }

    if (room.type == RoomType::Boss) {
        room.bossDefeated = false;
        return;
    }
}

GeneratedFloor generateLevel7Floor(int levelIndex, uint32_t floorSeed, int playerCount, SeededRandom& rng, const Data::BiomeConfig& biome) {
    GeneratedFloor floor;
    floor.levelIndex = levelIndex;
    floor.seed = floorSeed;
    floor.modifier = LevelModifierId::None;

    auto makeRoom = [&](int gx, int gy, RoomType type) -> RoomData& {
        RoomData& r = floor.rooms[gy][gx];
        r = RoomData{};
        r.exists = true;
        r.gx = gx; r.gy = gy;
        r.type = type;
        r.seed = deriveSeed(floorSeed, gx + 1, gy + 1);
        r.templateId = (gx + gy) % 6;
        return r;
    };

    const int doorTxs[4] = { 7, 14, 21, 28 };
    RoomData& hallway = makeRoom(0, 1, RoomType::Start);
    hallway.cleared = true;
    hallway.visited = true;
    hallway.widthTiles = 37;
    hallway.heightTiles = 9;
    hallway.connections.east = true;

    std::vector<RoomType> chamberTypes = {
        RoomType::Merchant, RoomType::Merchant,
        RoomType::Hazard,   RoomType::Hazard,
        RoomType::Combat,   RoomType::Combat,
        RoomType::Elite,    RoomType::Elite
    };
    rng.shuffle(chamberTypes);
    int chamberIdx = 0;
    int necroChestIdx = rng.integer(0, 5);
    int chestIdx = 0;
    const std::vector<int> l7MerchantIds = shuffledMerchantIds(floorSeed);
    size_t l7MerchantCount = 0;

    auto populateL7 = [&](RoomData& room, RoomType assigned, float lootY, bool isTop) {
        if (assigned == RoomType::Merchant) {
            room.type = RoomType::Combat;
            populateRoom(room, biome, levelIndex, rng, playerCount);
            room.type = RoomType::Merchant;
            room.cleared = false;
            room.shopStock = generateMerchantStock(levelIndex, rng);
            room.merchantId = l7MerchantIds[l7MerchantCount % l7MerchantIds.size()];
            ++l7MerchantCount;
        } else {
            populateRoom(room, biome, levelIndex, rng, playerCount);
        }
        if (room.enemies.empty()) {
            char uid[32];
            std::snprintf(uid, sizeof(uid), "l7_%s_%d_%d", isTop ? "top" : "bot", room.gx, room.gy);
            room.enemies.push_back({ uid, rng.pick(biome.enemyPool), 88.0f, isTop ? 72.0f : 104.0f, 10.0f, 10.0f, true, false });
        }
        if (assigned != RoomType::Merchant) {
            room.chamberShrine = true;
            room.healingUsed = false;
            std::string chestItemId;
            if (chestIdx == necroChestIdx) {
                chestItemId = "necromancy_altar";
            } else {
                chestItemId = Inventory::rollItemIdByRarities(rng, { ItemRarity::Rare, ItemRarity::SuperRare });
                for (int tries = 0; tries < 5 && chestItemId == "necromancy_altar"; ++tries) {
                    chestItemId = Inventory::rollItemIdByRarities(rng, { ItemRarity::Rare, ItemRarity::SuperRare });
                }
            }
            chestIdx++;
            char cuid[32];
            std::snprintf(cuid, sizeof(cuid), "l7_ch_%d_%d", room.gx, room.gy);
            LootSpawnState ch;
            ch.uid = cuid;
            ch.kind = LootSpawnState::Kind::Chest;
            ch.x = 88.0f; ch.y = lootY;
            ch.itemId = chestItemId;
            if (rng.chance(0.5)) ch.bonusItemId = Inventory::rollItemIdByRarities(rng, { ItemRarity::Common, ItemRarity::Uncommon });
            room.loot.push_back(ch);

            // 1/3 of the old 0.45 chance. Still one RNG call, so the rest of the floor stays the same.
            if (rng.chance(0.45 / Inventory::SHARD_YIELD_DIVISOR)) {
                char suid[32];
                std::snprintf(suid, sizeof(suid), "l7_sh_%d_%d", room.gx, room.gy);
                LootSpawnState sh;
                sh.uid = suid; sh.kind = LootSpawnState::Kind::Shard;
                sh.x = 68.0f; sh.y = lootY; sh.amount = 4;
                room.loot.push_back(sh);
            }
            if (rng.chance(0.35)) {
                char huid[32];
                std::snprintf(huid, sizeof(huid), "l7_ht_%d_%d", room.gx, room.gy);
                LootSpawnState ht;
                ht.uid = huid; ht.kind = LootSpawnState::Kind::Heart;
                ht.x = 108.0f; ht.y = lootY;
                room.loot.push_back(ht);
            }
        }
    };

    for (int i = 0; i < 4; ++i) {
        int tx = doorTxs[i];
        float doorCenterX = static_cast<float>(tx * 16 + 8);

        RoomType topType = chamberTypes[chamberIdx++];
        RoomData& topRoom = makeRoom(i + 1, 0, topType);
        topRoom.connections.south = true;
        topRoom.hallwayDoors.push_back({ Direction::South, 5, 10, 0, 1, doorCenterX, 26.0f, 88.0f, 150.0f, false });
        populateL7(topRoom, topType, 52.0f, true);
        floor.rooms[1][0].hallwayDoors.push_back({ Direction::North, tx, 0, i + 1, 0, 88.0f, 150.0f, doorCenterX, 26.0f, false });

        RoomType botType = chamberTypes[chamberIdx++];
        RoomData& botRoom = makeRoom(i + 1, 2, botType);
        botRoom.connections.north = true;
        botRoom.hallwayDoors.push_back({ Direction::North, 5, 0, 0, 1, doorCenterX, 118.0f, 88.0f, 26.0f, false });
        populateL7(botRoom, botType, 124.0f, false);
        floor.rooms[1][0].hallwayDoors.push_back({ Direction::South, tx, 8, i + 1, 2, 88.0f, 26.0f, doorCenterX, 118.0f, false });
    }

    RoomData& bossRoom = makeRoom(5, 1, RoomType::Boss);
    bossRoom.widthTiles = 23;
    bossRoom.heightTiles = 23;
    bossRoom.connections.west = true;
    bossRoom.bossDefeated = false;
    bossRoom.pillars = { {6,6,false},{15,6,false},{6,15,false},{15,15,false} };
    bossRoom.hallwayDoors.push_back({ Direction::West, 0, 11, 0, 1, 562.0f, 72.0f, 28.0f, 184.0f, false });
    floor.rooms[1][0].hallwayDoors.push_back({ Direction::East, 36, 4, 5, 1, 28.0f, 184.0f, 562.0f, 72.0f, true });

    return floor;
}

} // namespace

GeneratedFloor generateFloor(int levelIndex, uint32_t floorSeed, int playerCount) {
    SeededRandom rng(floorSeed);
    const auto& biome = Data::BIOMES[std::min(levelIndex, Data::BIOME_COUNT - 1)];

    LevelModifierId mod = LevelModifierId::None;
    if (!(levelIndex == 0 && rng.chance(0.5))) {
        mod = Data::LEVEL_MODIFIERS[rng.integer(0, Data::MODIFIER_COUNT - 1)].id;
    }

    if (levelIndex == 6) {
        return generateLevel7Floor(levelIndex, floorSeed, playerCount, rng, biome);
    }

    GeneratedFloor floor;
    floor.levelIndex = levelIndex;
    floor.seed = floorSeed;
    floor.modifier = mod;

    std::vector<std::pair<int, int>> activeSet; // insertion-ordered like the JS Set (iteration order feeds the RNG)
    auto ensureRoom = [&](int gx, int gy) -> RoomData& {
        RoomData& r = floor.rooms[gy][gx];
        if (!r.exists) {
            r = RoomData{};
            r.exists = true;
            r.gx = gx; r.gy = gy;
            r.type = RoomType::Combat;
            r.seed = deriveSeed(floorSeed, gx + 1, gy + 1);
            activeSet.push_back({gx, gy});
        }
        return r;
    };

    auto connect = [&](int ax, int ay, int bx, int by) {
        RoomData& a = ensureRoom(ax, ay);
        RoomData& b = ensureRoom(bx, by);
        if (bx == ax + 1 && by == ay) { a.connections.east = true; b.connections.west = true; }
        else if (bx == ax - 1 && by == ay) { a.connections.west = true; b.connections.east = true; }
        else if (by == ay + 1 && bx == ax) { a.connections.south = true; b.connections.north = true; }
        else if (by == ay - 1 && bx == ax) { a.connections.north = true; b.connections.south = true; }
    };

    ensureRoom(0, 2);
    ensureRoom(5, 2);

    // Path A
    int cx = 0, cy = 2;
    int upperTargetY = rng.integer(0, 1);
    while (cy > upperTargetY) { connect(cx, cy, cx, cy - 1); cy--; }
    while (cx < 5) { connect(cx, cy, cx + 1, cy); cx++; }
    while (cy < 2) { connect(cx, cy, cx, cy + 1); cy++; }

    // Path B
    cx = 0; cy = 2;
    int lowerTargetY = rng.integer(3, 5);
    while (cy < lowerTargetY) { connect(cx, cy, cx, cy + 1); cy++; }
    while (cx < 5) { connect(cx, cy, cx + 1, cy); cx++; }
    while (cy > 2) { connect(cx, cy, cx, cy - 1); cy--; }

    static const int dirs[4][2] = { {0,-1},{0,1},{1,0},{-1,0} };
    while (activeSet.size() < 36) {
        struct Cand { int rx, ry, nx, ny; };
        std::vector<Cand> frontier;
        for (const auto& p : activeSet) {
            int rx = p.first, ry = p.second;
            if (rx == 5 && ry == 2) continue;
            for (int d = 0; d < 4; ++d) {
                int nx = rx + dirs[d][0], ny = ry + dirs[d][1];
                if (nx < 0 || nx >= 6 || ny < 0 || ny >= 6) continue;
                if (nx == 5 && ny == 2) continue;
                if (!floor.rooms[ny][nx].exists) frontier.push_back({rx, ry, nx, ny});
            }
        }
        if (frontier.empty()) break;
        const auto& pick = rng.pick(frontier);
        connect(pick.rx, pick.ry, pick.nx, pick.ny);
        if (rng.chance(0.25)) {
            int d = rng.integer(0, 3);
            int lx = pick.nx + dirs[d][0], ly = pick.ny + dirs[d][1];
            if (lx >= 0 && lx < 6 && ly >= 0 && ly < 6 && !(lx == 5 && ly == 2) && floor.rooms[ly][lx].exists) {
                connect(pick.nx, pick.ny, lx, ly);
            }
        }
    }

    auto isGraphConnectedWithout = [&](int exX, int exY) -> bool {
        std::set<std::pair<int, int>> vis;
        std::queue<std::pair<int, int>> q;
        vis.insert({0, 2});
        q.push({0, 2});
        int expected = 0;
        for (int y = 0; y < 6; ++y) {
            for (int x = 0; x < 6; ++x) {
                const auto& r = floor.rooms[y][x];
                if (r.exists && r.type != RoomType::Secret && !(x == exX && y == exY)) expected++;
            }
        }
        while (!q.empty()) {
            auto [x, y] = q.front(); q.pop();
            const auto& r = floor.rooms[y][x];
            struct Step { bool ok; int dx, dy; } steps[4] = {
                {r.connections.north, 0, -1}, {r.connections.south, 0, 1},
                {r.connections.east, 1, 0}, {r.connections.west, -1, 0}
            };
            for (const auto& s : steps) {
                if (!s.ok) continue;
                int nx = x + s.dx, ny = y + s.dy;
                if (nx < 0 || nx >= 6 || ny < 0 || ny >= 6) continue;
                if (nx == exX && ny == exY) continue;
                const auto& nr = floor.rooms[ny][nx];
                if (!nr.exists || nr.type == RoomType::Secret || vis.count({nx, ny})) continue;
                vis.insert({nx, ny});
                q.push({nx, ny});
            }
        }
        return static_cast<int>(vis.size()) == expected;
    };

    std::vector<std::pair<int, int>> secretCands;
    for (int y = 0; y < 6; ++y) {
        for (int x = 0; x < 6; ++x) {
            if ((x == 0 && y == 2) || (x == 5 && y == 2)) continue;
            if (floor.rooms[y][x].exists) secretCands.emplace_back(x, y);
        }
    }
    rng.shuffle(secretCands);

    int secretsPlaced = 0;
    for (const auto& cand : secretCands) {
        if (secretsPlaced >= 2) break;
        RoomData& r = floor.rooms[cand.second][cand.first];
        if (!r.exists || r.type == RoomType::Secret) continue;
        if (!isGraphConnectedWithout(cand.first, cand.second)) continue;

        struct ParentOpt { int nx, ny; int pSecDir; int backDir; };
        ParentOpt opts[4] = {
            {cand.first, cand.second - 1, 1, 0},
            {cand.first, cand.second + 1, 0, 1},
            {cand.first + 1, cand.second, 3, 2},
            {cand.first - 1, cand.second, 2, 3},
        };
        std::vector<ParentOpt> validParents;
        for (const auto& o : opts) {
            if (o.nx < 0 || o.nx >= 6 || o.ny < 0 || o.ny >= 6) continue;
            if ((o.nx == 0 && o.ny == 2) || (o.nx == 5 && o.ny == 2)) continue;
            if (floor.rooms[o.ny][o.nx].exists && floor.rooms[o.ny][o.nx].type != RoomType::Secret) {
                validParents.push_back(o);
            }
        }
        if (validParents.empty()) continue;

        ParentOpt chosen = rng.pick(validParents);
        RoomData& parent = floor.rooms[chosen.ny][chosen.nx];
        if (r.connections.north && cand.second > 0) floor.rooms[cand.second - 1][cand.first].connections.south = false;
        if (r.connections.south && cand.second < 5) floor.rooms[cand.second + 1][cand.first].connections.north = false;
        if (r.connections.east && cand.first < 5) floor.rooms[cand.second][cand.first + 1].connections.west = false;
        if (r.connections.west && cand.first > 0) floor.rooms[cand.second][cand.first - 1].connections.east = false;
        r.connections = RoomConnection{};
        r.type = RoomType::Secret;

        if (chosen.pSecDir == 0) parent.connections.secretNorth = true;
        else if (chosen.pSecDir == 1) parent.connections.secretSouth = true;
        else if (chosen.pSecDir == 2) parent.connections.secretEast = true;
        else parent.connections.secretWest = true;

        if (chosen.backDir == 0) r.connections.north = true;
        else if (chosen.backDir == 1) r.connections.south = true;
        else if (chosen.backDir == 2) r.connections.east = true;
        else r.connections.west = true;

        secretsPlaced++;
    }

    // ensureAllRoomsAccessible
    {
        struct DirInfo { int dx, dy; int dirIdx, oppIdx; };
        const DirInfo dlist[4] = { {0,-1,0,1}, {0,1,1,0}, {1,0,2,3}, {-1,0,3,2} };
        auto getConn = [](RoomData& rm, int idx) -> bool& {
            if (idx == 0) return rm.connections.north;
            if (idx == 1) return rm.connections.south;
            if (idx == 2) return rm.connections.east;
            return rm.connections.west;
        };
        for (int y = 0; y < 6; ++y) {
            for (int x = 0; x < 6; ++x) {
                RoomData& r = floor.rooms[y][x];
                if (!r.exists || r.type == RoomType::Secret) continue;
                for (const auto& d : dlist) {
                    if (!getConn(r, d.dirIdx)) continue;
                    int nx = x + d.dx, ny = y + d.dy;
                    if (nx < 0 || nx >= 6 || ny < 0 || ny >= 6 || !floor.rooms[ny][nx].exists || floor.rooms[ny][nx].type == RoomType::Secret) {
                        getConn(r, d.dirIdx) = false;
                    } else {
                        getConn(floor.rooms[ny][nx], d.oppIdx) = true;
                    }
                }
            }
        }
        auto collectReachable = [&]() {
            std::vector<std::pair<int, int>> vis; // BFS discovery order, like the JS Set
            auto has = [&](int x, int y) { return std::find(vis.begin(), vis.end(), std::make_pair(x, y)) != vis.end(); };
            if (!floor.rooms[2][0].exists || floor.rooms[2][0].type == RoomType::Secret) return vis;
            std::queue<std::pair<int, int>> q;
            vis.push_back({0, 2});
            q.push({0, 2});
            while (!q.empty()) {
                auto [x, y] = q.front(); q.pop();
                RoomData& r = floor.rooms[y][x];
                for (const auto& d : dlist) {
                    if (!getConn(r, d.dirIdx)) continue;
                    int nx = x + d.dx, ny = y + d.dy;
                    if (nx < 0 || nx >= 6 || ny < 0 || ny >= 6) continue;
                    if (!floor.rooms[ny][nx].exists || floor.rooms[ny][nx].type == RoomType::Secret) continue;
                    if (!has(nx, ny)) { vis.push_back({nx, ny}); q.push({nx, ny}); }
                }
            }
            return vis;
        };
        auto reachable = collectReachable();
        auto isReachable = [&](int x, int y) { return std::find(reachable.begin(), reachable.end(), std::make_pair(x, y)) != reachable.end(); };
        while (true) {
            std::vector<std::pair<int, int>> unreachable;
            for (int y = 0; y < 6; ++y) {
                for (int x = 0; x < 6; ++x) {
                    if (floor.rooms[y][x].exists && floor.rooms[y][x].type != RoomType::Secret && !isReachable(x, y)) {
                        unreachable.emplace_back(x, y);
                    }
                }
            }
            if (unreachable.empty()) break;
            rng.shuffle(unreachable);
            std::vector<DirInfo> sdirs(std::begin(dlist), std::end(dlist));
            rng.shuffle(sdirs);
            bool linked = false;
            for (const auto& [ux, uy] : unreachable) {
                for (const auto& d : sdirs) {
                    int rx = ux + d.dx, ry = uy + d.dy;
                    if (rx < 0 || rx >= 6 || ry < 0 || ry >= 6 || (rx == 5 && ry == 2)) continue;
                    if (floor.rooms[ry][rx].exists && floor.rooms[ry][rx].type != RoomType::Secret && isReachable(rx, ry)) {
                        connect(rx, ry, ux, uy);
                        linked = true;
                        break;
                    }
                }
                if (linked) break;
            }
            if (!linked) {
                std::set<std::pair<int, int>> unreachSet(unreachable.begin(), unreachable.end());
                std::map<std::pair<int, int>, std::pair<int, int>> parentMap;
                std::queue<std::pair<int, int>> bfsQ;
                std::vector<std::pair<int, int>> reachVec(reachable.begin(), reachable.end());
                rng.shuffle(reachVec);
                for (const auto& p : reachVec) {
                    if (p.first == 5 && p.second == 2) continue;
                    parentMap[p] = {-1, -1};
                    bfsQ.push(p);
                }
                std::pair<int, int> target{-1, -1};
                while (!bfsQ.empty() && target.first < 0) {
                    auto cur = bfsQ.front(); bfsQ.pop();
                    for (const auto& d : sdirs) {
                        int nx = cur.first + d.dx, ny = cur.second + d.dy;
                        if (nx < 0 || nx >= 6 || ny < 0 || ny >= 6 || (nx == 5 && ny == 2)) continue;
                        if (floor.rooms[ny][nx].exists && floor.rooms[ny][nx].type == RoomType::Secret) continue;
                        std::pair<int, int> np{nx, ny};
                        if (parentMap.count(np)) continue;
                        parentMap[np] = cur;
                        if (unreachSet.count(np)) { target = np; break; }
                        bfsQ.push(np);
                    }
                }
                if (target.first >= 0) {
                    auto cur = target;
                    while (cur.first >= 0) {
                        auto prev = parentMap[cur];
                        if (prev.first >= 0) connect(prev.first, prev.second, cur.first, cur.second);
                        cur = prev;
                    }
                    linked = true;
                }
            }
            if (!linked) break;
            reachable = collectReachable();
        }
    }

    std::vector<RoomData*> normalRooms;
    for (int y = 0; y < 6; ++y) {
        for (int x = 0; x < 6; ++x) {
            RoomData& r = floor.rooms[y][x];
            if (!r.exists) continue;
            if (x == 0 && y == 2) {
                r.type = RoomType::Start;
                r.cleared = true;
                r.visited = true;
            } else if (x == 5 && y == 2) {
                r.type = RoomType::Boss;
            } else if (r.type != RoomType::Secret) {
                normalRooms.push_back(&r);
            }
        }
    }

    rng.shuffle(normalRooms);
    int maxNonEnemy = std::max(4, static_cast<int>(std::floor(static_cast<double>(normalRooms.size()) * 0.42)));
    const RoomType specialPool[] = {
        RoomType::Merchant, RoomType::Healing, RoomType::Treasure, RoomType::Puzzle,
        RoomType::Event,    RoomType::Treasure, RoomType::Healing, RoomType::Puzzle,
        RoomType::Merchant
    };
    std::vector<RoomType> combinedTypes;
    int spCount = std::min(maxNonEnemy, 9);
    for (int i = 0; i < spCount; ++i) combinedTypes.push_back(specialPool[i]);
    int enemySlots = static_cast<int>(normalRooms.size()) - spCount;
    for (int i = 0; i < enemySlots; ++i) {
        if (i % 3 == 1) combinedTypes.push_back(RoomType::Hazard);
        else if (i % 7 == 4) combinedTypes.push_back(RoomType::Elite);
        else combinedTypes.push_back(RoomType::Combat);
    }
    rng.shuffle(combinedTypes);
    for (size_t i = 0; i < normalRooms.size(); ++i) {
        normalRooms[i]->type = (i < combinedTypes.size()) ? combinedTypes[i] : RoomType::Combat;
    }

    placeMazeAndAnvilRooms(floor, levelIndex, floorSeed);
    placeExtraHealingRoom(floor, levelIndex, floorSeed);
    assignMerchantVariants(floor, floorSeed);

    for (int y = 0; y < 6; ++y) {
        for (int x = 0; x < 6; ++x) {
            RoomData& r = floor.rooms[y][x];
            if (r.exists) populateRoom(r, biome, levelIndex, rng, playerCount);
        }
    }

    return floor;
}

GeneratedFloor generateTutorialFloor(uint32_t floorSeed) {
    GeneratedFloor floor;
    floor.levelIndex = 0;
    floor.seed = floorSeed;
    floor.modifier = LevelModifierId::None;

    auto makeTut = [&](int gx, int gy, RoomType type, int step, RoomConnection conns) -> RoomData& {
        RoomData& r = floor.rooms[gy][gx];
        r = RoomData{};
        r.exists = true;
        r.gx = gx; r.gy = gy;
        r.type = type;
        r.seed = deriveSeed(floorSeed, gx + 1, gy + 1);
        r.templateId = 0;
        r.connections = conns;
        r.visited = (step == 0);
        r.cleared = (type == RoomType::Start || type == RoomType::Treasure || type == RoomType::Merchant);
        r.isTutorialRoom = true;
        r.tutorialStep = step;
        return r;
    };

    RoomData& r0 = makeTut(0, 2, RoomType::Start, 0, {false, false, true, false});
    r0.tutorialSkipDoor = true;

    RoomData& r1 = makeTut(1, 2, RoomType::Combat, 1, {false, false, true, true});
    const auto* dummyDef = Data::findEnemy("tutorial_dummy");
    float dhp = dummyDef ? static_cast<float>(dummyDef->hp) : 6.0f;
    r1.enemies.push_back({ "tut_dummy_1", "tutorial_dummy", 116.0f, 88.0f, dhp, dhp, true, false });

    RoomData& r2 = makeTut(2, 2, RoomType::Merchant, 2, {false, false, true, true});
    r2.cleared = false;
    r2.doorsLocked = true;
    r2.shopStock = { {"starstring_bow", 5, false}, {"wisp_staff", 12, false}, {"lucky_acorn", 10, false} };
    {
        LootSpawnState ls; ls.uid = "tut_shards_exact"; ls.kind = LootSpawnState::Kind::Shard;
        ls.x = 40.0f; ls.y = 88.0f; ls.amount = 5;
        r2.loot.push_back(ls);
    }

    RoomData& r3 = makeTut(3, 2, RoomType::Combat, 3, {true, false, false, true});
    r3.enemies.push_back({ "tut_dummy_2", "tutorial_dummy", 144.0f, 88.0f, dhp, dhp, true, false });

    makeTut(3, 1, RoomType::Start, 4, {true, true, false, false});

    RoomData& r5 = makeTut(3, 0, RoomType::Combat, 5, {false, true, true, false});
    r5.enemies.push_back({ "tut_e_1", "slimelet", 118.0f, 56.0f, 4.0f, 4.0f, true, false });
    r5.enemies.push_back({ "tut_e_2", "tiny_moth", 118.0f, 120.0f, 4.0f, 4.0f, true, false });

    RoomData& r6 = makeTut(4, 0, RoomType::Puzzle, 6, {false, true, false, true});
    r6.puzzleKind = PuzzleKind::Plates;
    r6.puzzleSolved = false;
    r6.puzzlePlates = { {"tut_plate_1", 3, 7, 1, false}, {"tut_plate_2", 5, 4, 2, false}, {"tut_plate_3", 7, 7, 3, false} };

    RoomData& r7 = makeTut(4, 1, RoomType::Start, 7, {true, false, false, false, false, false, true, false});
    r7.cleared = false;
    r7.secretRevealed = false;

    RoomData& r8 = makeTut(5, 1, RoomType::Combat, 8, {false, false, false, true});
    r8.tutorialExitDoor = true;
    r8.enemies.push_back({ "tut_e_3", "sleepy_mushroom", 118.0f, 62.0f, 6.0f, 6.0f, true, false });
    r8.enemies.push_back({ "tut_e_4", "glimmer_eye", 118.0f, 114.0f, 5.0f, 5.0f, true, false });

    return floor;
}

GeneratedFloor generateTestFloor(uint32_t floorSeed) {
    GeneratedFloor floor;
    floor.levelIndex = 0;
    floor.seed = floorSeed;
    floor.modifier = LevelModifierId::None;

    for (int gy = 0; gy < 6; ++gy) {
        for (int gx = 0; gx < 6; ++gx) {
            RoomData& r = floor.rooms[gy][gx];
            r.exists = true;
            r.gx = gx; r.gy = gy;
            r.type = RoomType::Combat;
            r.seed = deriveSeed(floorSeed, gx + 1, gy + 1);
        }
    }

    RoomData& start = floor.rooms[2][0];
    start = RoomData{};
    start.exists = true;
    start.gx = 0; start.gy = 2;
    start.type = RoomType::Start;
    start.seed = floorSeed;
    start.visited = true;
    start.cleared = true;
    start.widthTiles = 33;
    start.heightTiles = 33;
    start.isTestRoom = true;
    start.pillars = { {23,7,false}, {28,7,false}, {23,24,false}, {28,24,false} };

    std::vector<std::string> allIds;
    for (int i = 0; i < Data::WEAPON_COUNT; ++i) allIds.emplace_back(Data::WEAPONS[i].id);
    for (int i = 0; i < Data::CONSUMABLE_COUNT; ++i) allIds.emplace_back(Data::CONSUMABLES[i].id);
    for (int i = 0; i < Data::ARTIFACT_COUNT; ++i) allIds.emplace_back(Data::ARTIFACTS[i].id);

    const int cols = 8;
    for (size_t idx = 0; idx < allIds.size(); ++idx) {
        int col = static_cast<int>(idx % cols);
        int row = static_cast<int>(idx / cols);
        LootSpawnState l;
        char uid[64];
        std::snprintf(uid, sizeof(uid), "test_itm_%zu_%s", idx, allIds[idx].c_str());
        l.uid = uid;
        l.kind = LootSpawnState::Kind::Item;
        l.x = static_cast<float>((2 + col * 2) * 16 + 8);
        l.y = static_cast<float>((3 + row * 2) * 16 + 8);
        l.itemId = allIds[idx];
        start.loot.push_back(l);
    }

    return floor;
}

} // namespace DungeonGenerator
