#include "scenes/game_internal.hpp"
#include "gfx/time_warp_vignette.hpp"
#include "scenes/spawn_platform.hpp"
#include "scenes/deco_props.hpp"
#include "scenes/stone_props.hpp"
#include "scenes/merchant_sprites.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace GameSceneMod {

GameCtx g_game;

namespace {

constexpr float PI_F = 3.14159265f;

float dist2(float x0, float y0, float x1, float y1) {
    return std::hypot(x1 - x0, y1 - y0);
}

MusicTrack normalMusicTrack() {
    return (g_game.levelIndex == 6) ? MusicTrack::DarkCave : MusicTrack::Normal;
}

void initFloorWeather() {
    g_game.floorWeatherElapsedMs = 0.0f;
    g_game.roomWeatherOffsets.clear();
    g_game.roomWindTimers.clear();
    g_game.acidRainDmgTimerMs = 7000.0f;
    g_game.rainDrops.clear();
    g_game.rainSplashes.clear();
    g_game.windStreaks.clear();
    for (int gy = 0; gy < 6; ++gy) {
        for (int gx = 0; gx < 6; ++gx) {
            if (!g_game.floor.rooms[gy][gx].exists) continue;
            char k[16];
            std::snprintf(k, sizeof(k), "%d,%d", gx, gy);
            SeededRandom rng(deriveSeed(g_game.floorSeed, gx + 31, gy + 73));
            g_game.roomWeatherOffsets[k] = static_cast<float>(rng.integer(0, 59999));
            g_game.roomWindTimers[k] = static_cast<float>(rng.integer(20000, 40000));
        }
    }
}

bool isRoomAcidRainActive(int gx, int gy) {
    if (g_game.levelIndex != 5) return false;
    switch (g_game.floor.rooms[gy][gx].type) {
        case RoomType::Boss: case RoomType::Puzzle: case RoomType::Merchant: case RoomType::Healing: case RoomType::Event: case RoomType::Treasure: return false;
        default: break;
    }
    char k[16];
    std::snprintf(k, sizeof(k), "%d,%d", gx, gy);
    auto it = g_game.roomWeatherOffsets.find(k);
    float off = (it != g_game.roomWeatherOffsets.end()) ? it->second : 0.0f;
    float phase = std::fmod(g_game.floorWeatherElapsedMs + off, 60000.0f);
    return phase < 15000.0f;
}

bool isAcidLavaFloor() {
    return g_game.levelIndex == 3;
}

void spawnWindGustVisuals() {
    float w = static_cast<float>(std::max(176, g_game.roomWidthPx));
    float h = static_cast<float>(std::max(176, g_game.roomHeightPx));
    for (int i = 0; i < 24; ++i) {
        GameCtx::WindStreak ws;
        ws.x = -24.0f + static_cast<float>(std::rand() % static_cast<int>(w * 0.6f + 24.0f));
        ws.y = 12.0f + static_cast<float>(std::rand() % static_cast<int>(h - 24.0f));
        ws.vx = 240.0f + static_cast<float>(std::rand() % 100);
        ws.len = 14.0f + static_cast<float>(std::rand() % 15);
        ws.lifeMs = 0.0f;
        ws.maxLifeMs = 550.0f + static_cast<float>(std::rand() % 350);
        g_game.windStreaks.push_back(ws);
    }
}

static void broadcastRoomEvent(const RoomData& r, const char* kind, const char* targetId, int value);

// A gust through the room on screen: everyone standing in it is chilled and slowed
void applyWindGust() {
    spawnWindGustVisuals();
    g_audio.playSfx(SfxId::WindGust);
    for (auto& lp : g_game.localPlayers) {
        if (!lp.state.downed) lp.windSlowMs = std::max(lp.windSlowMs, 4000.0f);
    }
    for (auto& e : g_game.enemies) {
        if (e.alive) e.windSlowMs = std::max(e.windSlowMs, 4000.0f);
    }
}

void updateFloorWeather(float dt) {
    g_game.floorWeatherElapsedMs += dt;
    if (g_game.levelIndex == 1 && g_game.currentRoom) {
        char curK[16];
        std::snprintf(curK, sizeof(curK), "%d,%d", g_game.currentRoom->gx, g_game.currentRoom->gy);
        for (auto& kv : g_game.roomWindTimers) {
            kv.second -= dt;
            if (kv.second <= 0.0f) {
                kv.second = static_cast<float>(20000 + (std::rand() % 20000));
                // Online the host decides when each room gusts, so everyone in it feels the same one
                if (g_net.mode == Net::Mode::Client) continue;
                int gx = 0, gy = 0;
                if (g_net.mode == Net::Mode::Host && std::sscanf(kv.first.c_str(), "%d,%d", &gx, &gy) == 2) {
                    broadcastRoomEvent(g_game.floor.rooms[gy][gx], "gust", "", 0);
                }
                if (kv.first == curK) applyWindGust();
            }
        }
    }

    bool normalRain = (g_game.levelIndex == 0);
    bool acidRain = (g_game.levelIndex == 5 && g_game.currentRoom &&
                     isRoomAcidRainActive(g_game.currentRoom->gx, g_game.currentRoom->gy));
    if (acidRain) {
        g_game.acidRainDmgTimerMs -= dt;
        if (g_game.acidRainDmgTimerMs <= 0.0f) {
            g_game.acidRainDmgTimerMs = 7000.0f;
            for (auto& lp : g_game.localPlayers) {
                if (!lp.state.downed && lp.state.hp > 2 && !StatusEffects::has(lp.state.statusEffects, StatusEffectId::Fireproof)) damagePlayer(lp, 1);
            }
        }
    } else {
        g_game.acidRainDmgTimerMs = 7000.0f;
    }

    bool showRain = normalRain || acidRain;
    g_audio.setRainActive(showRain, acidRain);

    float w = static_cast<float>(std::max(176, g_game.roomWidthPx));
    float h = static_cast<float>(std::max(176, g_game.roomHeightPx));
    float sec = dt / 1000.0f;
    auto pickTargetY = [&]() {
        return ((std::rand() % 100) < 55) ? (22.0f + static_cast<float>(std::rand() % static_cast<int>(h - 40.0f))) : (h + 10.0f);
    };

    if (showRain) {
        size_t target = acidRain ? 42 : 17;
        while (g_game.rainDrops.size() < target) {
            float ty = pickTargetY();
            g_game.rainDrops.push_back({
                static_cast<float>(std::rand() % static_cast<int>(w)),
                -12.0f + static_cast<float>(std::rand() % static_cast<int>(std::min(h, ty) + 12.0f)),
                -26.0f, acidRain ? 185.0f : 165.0f, acidRain ? 6.0f : 5.0f, ty
            });
        }
        uint32_t col = acidRain ? 0x86efacu : 0x93c5fdu;
        for (auto& d : g_game.rainDrops) {
            d.x += d.vx * sec;
            d.y += d.vy * sec;
            if (d.y >= d.targetY) {
                if (d.targetY <= h - 18.0f && d.x >= 18.0f && d.x <= w - 18.0f) {
                    g_game.rainSplashes.push_back({ d.x, d.targetY + d.len, 0.0f, acidRain ? 650.0f : 500.0f, col, acidRain });
                }
                d.y = -14.0f + static_cast<float>(std::rand() % 12);
                d.x = static_cast<float>(std::rand() % static_cast<int>(w + 16.0f));
                d.targetY = pickTargetY();
            }
            if (d.x < -8.0f) d.x += w + 12.0f;
        }
    } else {
        g_game.rainDrops.clear();
    }

    for (int i = static_cast<int>(g_game.rainSplashes.size()) - 1; i >= 0; --i) {
        g_game.rainSplashes[i].lifeMs += dt;
        if (g_game.rainSplashes[i].lifeMs >= g_game.rainSplashes[i].maxLifeMs) {
            g_game.rainSplashes.erase(g_game.rainSplashes.begin() + i);
        }
    }
    for (int i = static_cast<int>(g_game.windStreaks.size()) - 1; i >= 0; --i) {
        g_game.windStreaks[i].lifeMs += dt;
        g_game.windStreaks[i].x += g_game.windStreaks[i].vx * sec;
        if (g_game.windStreaks[i].lifeMs >= g_game.windStreaks[i].maxLifeMs) {
            g_game.windStreaks.erase(g_game.windStreaks.begin() + i);
        }
    }
}

// Pet pathing helpers: same tile/box rules as Phaser's isPetOverFloor and getSkeletonPathWaypoint (hazards always avoided)
static bool petOverFloor(float x, float y) {
    if (x < 18.0f || x > g_game.roomWidthPx - 18.0f || y < 18.0f || y > g_game.roomHeightPx - 18.0f) return false;
    for (const auto& t : g_game.solidWallTiles) {
        if (std::fabs(x - (t.first * 16.0f + 8.0f)) < 10.0f && std::fabs(y - (t.second * 16.0f + 8.0f)) < 10.0f) return false;
    }
    for (const auto& c : g_game.crates) {
        if (c.alive && std::fabs(x - c.x) < 10.0f && std::fabs(y - c.y) < 10.0f) return false;
    }
    if (g_game.currentRoom) {
        for (const auto& b : g_game.currentRoom->puzzleBlocks) {
            if (std::fabs(x - (b.tx * 16.0f + 8.0f)) < 10.0f && std::fabs(y - (b.ty * 16.0f + 8.0f)) < 10.0f) return false;
        }
    }
    for (const auto& h : g_game.hazards) {
        if (std::hypot(x - h.x, y - h.y) < 9.0f) return false;
    }
    return true;
}

static bool petClearLine(float x1, float y1, float x2, float y2) {
    for (const auto& h : g_game.hazards) {
        if (std::fabs(x2 - h.x) < 11.0f && std::fabs(y2 - h.y) < 11.0f) return false;
    }
    float dist = std::hypot(x2 - x1, y2 - y1);
    if (dist <= 6.0f) return true;
    int steps = static_cast<int>(std::ceil(dist / 6.0f));
    float maxX = static_cast<float>(g_game.roomWidthPx) - 20.0f, maxY = static_cast<float>(g_game.roomHeightPx) - 20.0f;
    for (int s = 1; s < steps; ++s) {
        float t = static_cast<float>(s) / steps;
        float px = x1 + (x2 - x1) * t, py = y1 + (y2 - y1) * t;
        if (px < 20.0f || px > maxX || py < 20.0f || py > maxY) return false;
        for (const auto& w : g_game.solidWallTiles) {
            if (std::fabs(px - (w.first * 16.0f + 8.0f)) < 11.0f && std::fabs(py - (w.second * 16.0f + 8.0f)) < 11.0f) return false;
        }
        for (const auto& c : g_game.crates) {
            if (c.alive && std::fabs(px - c.x) < 11.0f && std::fabs(py - c.y) < 11.0f) return false;
        }
        if (g_game.currentRoom) {
            for (const auto& b : g_game.currentRoom->puzzleBlocks) {
                if (std::fabs(px - (b.tx * 16.0f + 8.0f)) < 11.0f && std::fabs(py - (b.ty * 16.0f + 8.0f)) < 11.0f) return false;
            }
        }
        for (const auto& h : g_game.hazards) {
            if (std::fabs(px - h.x) < 11.0f && std::fabs(py - h.y) < 11.0f) return false;
        }
    }
    return true;
}

static void petPathWaypoint(float fromX, float fromY, float toX, float toY, float& outX, float& outY) {
    if (petClearLine(fromX, fromY, toX, toY)) { outX = toX; outY = toY; return; }
    const int cols = std::max(11, static_cast<int>(std::lround(g_game.roomWidthPx / 16.0f)));
    const int rows = std::max(11, static_cast<int>(std::lround(g_game.roomHeightPx / 16.0f)));
    std::vector<char> blocked(static_cast<size_t>(cols) * rows, 0);
    for (int ty = 0; ty < rows; ++ty) {
        for (int tx = 0; tx < cols; ++tx) {
            if (tx == 0 || tx == cols - 1 || ty == 0 || ty == rows - 1) blocked[ty * cols + tx] = 1;
        }
    }
    auto mark = [&](float wx, float wy) {
        int tx = std::max(0, std::min(cols - 1, static_cast<int>(std::floor(wx / 16.0f))));
        int ty = std::max(0, std::min(rows - 1, static_cast<int>(std::floor(wy / 16.0f))));
        blocked[ty * cols + tx] = 1;
    };
    for (const auto& w : g_game.solidWallTiles) mark(w.first * 16.0f + 8.0f, w.second * 16.0f + 8.0f);
    for (const auto& c : g_game.crates) if (c.alive) mark(c.x, c.y);
    if (g_game.currentRoom) {
        for (const auto& b : g_game.currentRoom->puzzleBlocks) mark(b.tx * 16.0f + 8.0f, b.ty * 16.0f + 8.0f);
    }
    for (const auto& h : g_game.hazards) mark(h.x, h.y);

    auto clampi = [](int v, int lo, int hi) { return std::max(lo, std::min(hi, v)); };
    int sx = clampi(static_cast<int>(std::floor(fromX / 16.0f)), 1, cols - 2);
    int sy = clampi(static_cast<int>(std::floor(fromY / 16.0f)), 1, rows - 2);
    int gx = clampi(static_cast<int>(std::floor(toX / 16.0f)), 1, cols - 2);
    int gy = clampi(static_cast<int>(std::floor(toY / 16.0f)), 1, rows - 2);
    if (sx == gx && sy == gy) { outX = toX; outY = toY; return; }

    std::vector<int> parent(static_cast<size_t>(cols) * rows, -1);
    const int startIdx = sy * cols + sx, goalIdx = gy * cols + gx;
    parent[startIdx] = startIdx;
    std::vector<int> queue;
    queue.push_back(startIdx);
    size_t head = 0;
    int bestIdx = startIdx;
    int bestDist = std::abs(sx - gx) + std::abs(sy - gy);
    static const int dirs[8][2] = { {1,0},{-1,0},{0,1},{0,-1},{1,1},{1,-1},{-1,1},{-1,-1} };
    bool found = false;
    while (head < queue.size()) {
        int cur = queue[head++];
        if (cur == goalIdx) { found = true; break; }
        int cx = cur % cols, cy = cur / cols;
        for (const auto& d : dirs) {
            int nx = cx + d[0], ny = cy + d[1];
            if (nx < 1 || nx > cols - 2 || ny < 1 || ny > rows - 2) continue;
            int nIdx = ny * cols + nx;
            if (blocked[nIdx]) continue;
            if (d[0] != 0 && d[1] != 0 && (blocked[cy * cols + nx] || blocked[ny * cols + cx])) continue;
            if (parent[nIdx] != -1) continue;
            parent[nIdx] = cur;
            queue.push_back(nIdx);
            int h = std::abs(nx - gx) + std::abs(ny - gy);
            if (h < bestDist) { bestDist = h; bestIdx = nIdx; }
        }
    }
    int trace = found ? goalIdx : bestIdx;
    if (trace == startIdx) { outX = fromX; outY = fromY; return; }
    while (parent[trace] != startIdx && parent[trace] != -1) trace = parent[trace];
    outX = (trace % cols) * 16.0f + 8.0f;
    outY = (trace / cols) * 16.0f + 8.0f;
}

static void petStepToward(ActivePet& pet, float tx, float ty, float speed, float sec, float maxStep) {
    float a = std::atan2(ty - pet.y, tx - pet.x);
    float step = std::min(maxStep, speed * sec);
    pet.x += std::cos(a) * step;
    pet.y += std::sin(a) * step;
    if (std::fabs(std::cos(a)) > 0.15f) pet.facingLeft = std::cos(a) < 0.0f;
}

static std::vector<CarriedSkeleton> collectCarriedSkeletons() {
    std::vector<CarriedSkeleton> out;
    for (const auto& sk : g_game.skeletons) {
        if (!sk.alive || sk.hp <= 0.0f) continue;
        out.push_back({ sk.uid, sk.staffInstanceId, sk.ownerId, sk.hp, sk.maxHp, sk.formationIndex });
    }
    return out;
}

static void placePet(ActivePet& pet, float ownerX, float ownerY) {
    pet.x = std::max(22.0f, std::min(std::max(22.0f, static_cast<float>(g_game.roomWidthPx) - 22.0f), ownerX - 14.0f));
    pet.y = std::max(22.0f, std::min(std::max(22.0f, static_cast<float>(g_game.roomHeightPx) - 22.0f), ownerY + 6.0f));
    pet.z = (pet.def && pet.def->moveStyle == Data::PetMoveStyle::Float) ? 5.0f : 0.0f;
    pet.isFlying = false;
    pet.hopTimerMs = 0.0f;
}

void updatePetSingle(ActivePet& pet, float ox, float oy, bool ownerFlipX, float dtMs) {
    if (!pet.active || !pet.def) return;
    using Style = Data::PetMoveStyle;
    const float sec = dtMs / 1000.0f;
    const float time = g_game.elapsedMs;
    const float roomW = static_cast<float>(g_game.roomWidthPx), roomH = static_cast<float>(g_game.roomHeightPx);
    const float targetX = std::max(22.0f, std::min(std::max(22.0f, roomW - 22.0f), ox + (ownerFlipX ? 16.0f : -16.0f)));
    const float targetY = std::max(22.0f, std::min(std::max(22.0f, roomH - 22.0f), oy + 6.0f));

    const Style style = pet.def->moveStyle;
    const bool ground = style == Style::Cat || style == Style::Dog || style == Style::Hop || style == Style::Crawl || style == Style::Slither;
    float safeX = targetX, safeY = targetY;
    bool hasSafe = true;
    if (ground && !petOverFloor(safeX, safeY)) {
        if (petOverFloor(ox, oy)) { safeX = ox; safeY = oy; }
        else hasSafe = false;
    }

    const float dist = std::hypot(safeX - pet.x, safeY - pet.y);
    int frame = 0;
    float visualY = 0.0f;

    if (style == Style::Bird) {
        bool onFloor = petOverFloor(pet.x, pet.y);
        bool shouldFly = !onFloor || dist > 26.0f || (pet.isFlying && dist > 9.0f);
        pet.isFlying = shouldFly;
        if (shouldFly) {
            float targetZ = 7.0f + std::sin(time * 0.009f) * 1.6f;
            pet.z += (targetZ - pet.z) * std::min(1.0f, sec * 10.0f);
            if (dist > 3.0f) petStepToward(pet, targetX, targetY, std::min(pet.def->speed, 44.0f + dist * 1.7f), sec, dist);
            pet.animTimerMs += dtMs;
            frame = (static_cast<int>(pet.animTimerMs / 110.0f) % 2 == 0) ? 1 : 2;
        } else {
            pet.z += (0.0f - pet.z) * std::min(1.0f, sec * 12.0f);
            if (pet.z < 0.3f) pet.z = 0.0f;
            frame = 0;
        }
    } else if (style == Style::Float) {
        pet.z = 5.0f + std::sin(time * 0.005f + pet.x * 0.05f) * 2.0f;
        if (dist > 8.0f) petStepToward(pet, targetX, targetY, std::min(pet.def->speed, 34.0f + dist * 1.4f), sec, dist);
        pet.animTimerMs += dtMs;
        frame = static_cast<int>(pet.animTimerMs / 220.0f) % 3;
    } else if (style == Style::Hop) {
        if (pet.hopTimerMs > 0.0f) {
            pet.hopTimerMs = std::max(0.0f, pet.hopTimerMs - dtMs);
            float progress = 1.0f - pet.hopTimerMs / 260.0f;
            pet.z = std::sin(progress * PI_F) * 6.0f;
            float wx = pet.x, wy = pet.y;
            if (hasSafe) petPathWaypoint(pet.x, pet.y, safeX, safeY, wx, wy);
            float wDist = std::hypot(wx - pet.x, wy - pet.y);
            if (wDist > 2.0f) petStepToward(pet, wx, wy, pet.def->speed, sec, wDist);
            frame = progress < 0.75f ? 1 : 2;
        } else {
            pet.z = 0.0f;
            pet.hopCooldownMs = std::max(0.0f, pet.hopCooldownMs - dtMs);
            if (dist > 14.0f && pet.hopCooldownMs <= 0.0f) {
                pet.hopTimerMs = 260.0f;
                pet.hopCooldownMs = 170.0f;
            }
            frame = 0;
        }
    } else {
        if (dist > 10.0f && hasSafe) {
            float wx, wy;
            petPathWaypoint(pet.x, pet.y, safeX, safeY, wx, wy);
            float wDist = std::hypot(wx - pet.x, wy - pet.y);
            if (wDist > 1.0f) {
                float spd = style == Style::Crawl ? pet.def->speed : std::min(pet.def->speed, 32.0f + dist * 1.6f);
                petStepToward(pet, wx, wy, spd, sec, wDist);
            }
            float strideMs = style == Style::Cat ? 120.0f : style == Style::Crawl ? 700.0f : style == Style::Slither ? 170.0f : 155.0f;
            pet.animTimerMs += dtMs;
            if (style == Style::Slither) {
                frame = static_cast<int>(pet.animTimerMs / strideMs) % 3;
                pet.z = 0.0f;
                visualY = std::sin(time * 0.014f) * 1.2f;
            } else {
                frame = (static_cast<int>(pet.animTimerMs / strideMs) % 2 == 0) ? 1 : 2;
                pet.z = style == Style::Crawl ? 0.0f : std::fabs(std::sin(time * (style == Style::Cat ? 0.016f : 0.012f))) * 1.4f;
            }
        } else {
            pet.z = 0.0f;
            frame = 0;
        }
    }
    pet.frame = frame;
    pet.visualY = visualY;
}

void updatePets(float dt) {
    if (g_game.playerPet.active) {
        LocalPlayerActor* owner = nullptr;
        for (auto& lp : g_game.localPlayers) {
            if (!lp.state.downed) { owner = &lp; break; }
        }
        if (!owner && !g_game.localPlayers.empty()) owner = &g_game.localPlayers[0];
        if (owner) {
            updatePetSingle(g_game.playerPet, owner->state.x, owner->state.y, owner->state.flipX, dt);
        }
    }
    for (auto& kv : g_game.remotePlayers) {
        auto& rp = kv.second;
        if (rp.snap.gx == g_game.currentRoom->gx && rp.snap.gy == g_game.currentRoom->gy && rp.pet.active) {
            // Entering the room or jumping in one update (a respawn) brings the pet along; otherwise it follows normally
            if (!rp.pet.ownerSeen) {
                placePet(rp.pet, rp.displayX, rp.displayY);
            } else if (dist2(rp.pet.lastOwnerX, rp.pet.lastOwnerY, rp.displayX, rp.displayY) > 64.0f) {
                rp.pet.x = rp.displayX;
                rp.pet.y = rp.displayY;
            }
            rp.pet.ownerSeen = true;
            rp.pet.lastOwnerX = rp.displayX;
            rp.pet.lastOwnerY = rp.displayY;
            updatePetSingle(rp.pet, rp.displayX, rp.displayY, rp.snap.flipX, dt);
        } else {
            rp.pet.ownerSeen = false;
        }
    }
}

void spawnOrResetPlayerPet(float x, float y) {
    g_game.playerPet = ActivePet{};
    std::string pid = g_game.localPlayers.empty() ? "" : g_game.localPlayers[0].state.petId;
    const auto* def = Data::findPet(pid);
    if (!def) return;
    g_game.playerPet.def = def;
    g_game.playerPet.active = true;
    placePet(g_game.playerPet, x, y);
}

// Procedural obj_anvil (16x20 sprite from the Phaser PixelArtGenerator; not packed into the Wii atlas)
void drawAnvilSprite(float cx, float cy, float alpha) {
    static const char* const rows[16] = {
        "................",
        "................",
        "................",
        "................",
        ".ooooooooooooooo",
        "oLLLLLLLLLLLLLLo",
        "oMMMMMMMMMMMMMMo",
        ".ooMMMMMMMMMMoo.",
        "...oDDMMMMDDo...",
        "....oDDMMDDo....",
        "....oDDMMDDo....",
        "....oDDMMDDo....",
        "...oDDDMMDDDo...",
        "..oBBBBBBBBBBo..",
        ".oBBBBBBBBBBBBo.",
        "oooooooooooooooo",
    };
    float x0 = std::round(cx - 8.0f), y0 = std::round(cy - 10.0f);
    for (int ry = 0; ry < 16; ++ry) {
        int rx = 0;
        while (rx < 16) {
            char ch = rows[ry][rx];
            int end = rx + 1;
            while (end < 16 && rows[ry][end] == ch) ++end;
            uint32_t col = 0;
            switch (ch) {
                case 'o': col = 0x100d24; break;
                case 'L': col = 0xe2e8f0; break;
                case 'M': col = 0x94a3b8; break;
                case 'D': col = 0x64748b; break;
                case 'B': col = 0x475569; break;
                default: break;
            }
            if (col) g_gfx.fillRect(x0 + static_cast<float>(rx), y0 + static_cast<float>(ry), static_cast<float>(end - rx), 1.0f, col, alpha);
            rx = end;
        }
    }
}

// ---- Shared puzzle / hidden room state (online co-op) ----
static void broadcastRoomEvent(const RoomData& r, const char* kind, const char* targetId, int value) {
    if (g_net.mode == Net::Mode::Solo) return;
    Net::Json ev = Net::Json::object();
    ev.set("peerId", g_game.curPlayer().id);
    ev.set("gx", r.gx); ev.set("gy", r.gy);
    ev.set("kind", kind); ev.set("targetId", targetId); ev.set("uses", value);
    g_net.broadcastInteract(ev);
}

static void broadcastPuzzle(const RoomData& r, const char* part, int value) { broadcastRoomEvent(r, "puzzle", part, value); }
static void broadcastSecret(const RoomData& r, const char* what) { broadcastRoomEvent(r, "secret", what, 0); }

static int plateMask(const RoomData& r) {
    int mask = 0;
    for (const auto& p : r.puzzlePlates) if (p.activated) mask |= 1 << (p.order - 1);
    return mask;
}

static int lightMask(const RoomData& r) {
    int mask = 0;
    for (const auto& c : r.puzzleLights) if (c.lit) mask |= 1 << (c.gy * 3 + c.gx);
    return mask;
}

static void startSimonPlayback() {
    g_game.simonPlaying = true;
    g_game.simonPlayMs = 0.0f;
    g_game.simonFlashRune = -1;
    showToast("Watch & remember the 6-rune sequence!", 0xffe066);
}

// Rebuilds the current room so a wall a teammate opened becomes a doorway
// Call before a teammate's enemy list is copied into the room: the boss isn't in room.enemies, and movement shows
// that someone has already been fighting here
static void noteRemoteEnemies(RoomData& r, const Net::Json& list) {
    for (const auto& es : list.items()) {
        const std::string uid = es.get("uid").asString("");
        const float x = static_cast<float>(es.get("x").asNumber(0.0));
        const float y = static_cast<float>(es.get("y").asNumber(0.0));
        const float hp = static_cast<float>(es.get("hp").asNumber(0.0));
        if (uid == "boss") {
            if (es.get("alive").asBool(true) && hp > 0.0f) { r.bossHp = hp; r.bossX = x; r.bossY = y; }
            continue;
        }
        for (const auto& re : r.enemies)
            if (re.uid == uid && (std::abs(x - re.x) > 2.0f || std::abs(y - re.y) > 2.0f)) r.engaged = true;
    }
}

static void rebuildForOpenedWall() {
    g_audio.playSfx(SfxId::Unlock);
    showToast("Secret passage opened!", 0xffe066);
    auto& ps = g_game.curPlayer();
    loadRoom(g_game.currentRoom->gx, g_game.currentRoom->gy, ps.x, ps.y, ps.downed);
}

// Shared by the local solver and a teammate's "puzzle" message; online only the host spawns the one reward
static void markPuzzleSolved(RoomData& r, const std::string& msg) {
    if (r.puzzleSolved) return;
    r.puzzleSolved = true;
    r.cleared = true;
    const bool here = g_game.currentRoom == &r;
    if (here) {
        g_audio.playSfx(SfxId::PuzzleSuccess);
        showToast(msg, 0x66ffd9);
    }
    if (g_net.mode == Net::Mode::Client) return;

    auto drop = [&](const char* prefix, LootSpawnState::Kind kind, float x, const std::string& itemId, int amount) {
        char uid[32];
        std::snprintf(uid, sizeof(uid), "%s_%d", prefix, g_game.projSeq++);
        if (here) {
            spawnRoomLoot(uid, kind, x, 88.0f, itemId, amount);
            return;
        }
        r.loot.push_back({ uid, kind, x, 88.0f, itemId, "", 0, amount, false });
        if (g_net.mode == Net::Mode::Solo) return;
        Net::Json ev = Net::Json::object();
        ev.set("peerId", g_game.curPlayer().id);
        ev.set("gx", r.gx); ev.set("gy", r.gy);
        ev.set("kind", "drop"); ev.set("targetId", uid);
        ev.set("lootKind", kind == LootSpawnState::Kind::Shard ? "shard" : kind == LootSpawnState::Kind::Chest ? "chest" : "item");
        if (!itemId.empty()) ev.set("itemId", itemId);
        ev.set("amount", amount); ev.set("x", x); ev.set("y", 88.0f);
        g_net.broadcastInteract(ev);
    };

    SeededRandom rng(static_cast<uint32_t>(g_game.elapsedMs) ^ static_cast<uint32_t>(std::rand()));
    if (r.type == RoomType::Secret) {
        drop("sec_ch", LootSpawnState::Kind::Chest, 88.0f, Inventory::rollSecretChestItemId(rng), 1);
        drop("sec_s1", LootSpawnState::Kind::Shard, 64.0f, "", Inventory::scaleShardAmount(5));
        drop("sec_s2", LootSpawnState::Kind::Shard, 112.0f, "", Inventory::scaleShardAmount(5));
    } else {
        const std::string itemId = (g_game.isTutorial && r.tutorialStep == 6) ? "star_bomb" : Inventory::rollRandomItemId(rng);
        drop("puz", LootSpawnState::Kind::Item, 88.0f, itemId, 1);
    }
}

// A teammate's puzzle progress. Values are the full state, so a missed step is repaired by the next one.
static void applyRemotePuzzle(RoomData& r, const std::string& part, int value) {
    if (r.puzzleSolved) return;
    const bool here = g_game.currentRoom == &r;
    if (part == "solved") {
        for (auto& p : r.puzzlePlates) p.activated = true;
        for (auto& c : r.puzzleLights) c.lit = true;
        markPuzzleSolved(r, "A teammate solved the puzzle!");
    } else if (part == "plates") {
        for (auto& p : r.puzzlePlates) p.activated = (value >> (p.order - 1)) & 1;
        if (here && value == 0) {
            const auto& me = g_game.curPlayer();
            for (const auto& p : r.puzzlePlates) {
                if (dist2(me.x, me.y, p.tx * 16.0f + 8.0f, p.ty * 16.0f + 8.0f) < 12.0f) g_game.plateHeldId = p.id;
            }
        }
    } else if (part == "lights") {
        for (auto& c : r.puzzleLights) c.lit = (value >> (c.gy * 3 + c.gx)) & 1;
    } else if (part == "simon" && !r.simonSequence.empty()) {
        r.simonProgress = std::max(0, std::min(value, static_cast<int>(r.simonSequence.size()) - 1));
    } else if (part == "simon_play") {
        r.simonProgress = 0;
        if (here && !g_game.simonPlaying) startSimonPlayback();
    }
}

bool isNearClosedSecretWall(float x, float y) {
    if (!g_game.currentRoom || g_game.currentRoom->secretRevealed || g_game.currentRoom->anvilWall) return false;
    const auto& c = g_game.currentRoom->connections;
    return (c.secretNorth && y < 44.0f) || (c.secretSouth && y > 132.0f) ||
           (c.secretWest && x < 44.0f) || (c.secretEast && x > 132.0f);
}

bool tryOpenAdjacentSecretWall(float x, float y) {
    if (!isNearClosedSecretWall(x, y)) return false;
    g_game.currentRoom->secretRevealed = true;
    broadcastSecret(*g_game.currentRoom, "wall");
    g_audio.playSfx(SfxId::Unlock);
    spawnParticles(x, y, 0xffe066, 12);
    showToast("Secret passage opened!", 0xffe066);
    auto& ps = g_game.curPlayer();
    loadRoom(g_game.currentRoom->gx, g_game.currentRoom->gy, ps.x, ps.y);
    return true;
}

bool startPlatformActive(const RoomData& r) {
    if (r.type != RoomType::Start || r.isTestRoom || r.isTutorialRoom) return false;
    // Floor 7: the platform and shrine sit at the left end of the hallway, where the player spawns
    return (g_game.levelIndex >= 1 && g_game.levelIndex <= 5) || (g_game.levelIndex == 6 && !r.hallwayDoors.empty());
}

// Healing shrine position; the start platform's top-face centre is 4px below it
static void healingShrinePos(const RoomData& r, float& sx, float& sy) {
    if (r.isTutorialRoom && r.tutorialStep == 2) { sx = 116.0f; sy = 108.0f; }
    else if (r.chamberShrine) { sx = 140.0f; sy = (r.gy == 0) ? 52.0f : 124.0f; }
    else if (g_game.levelIndex == 6 && startPlatformActive(r)) { sx = 64.0f; sy = 68.0f; }
    else { sx = 88.0f; sy = 84.0f; }
}

bool hasActorUsedHealing(const RoomData& r, const std::string& id) {
    if (g_localCoopActive) {
        if (r.healingUsed) return true;
        return std::find(r.healingUsedBy.begin(), r.healingUsedBy.end(), id) != r.healingUsedBy.end();
    }
    return r.healingUsed;
}

void markActorUsedHealing(RoomData& r, const std::string& id) {
    if (g_localCoopActive) {
        if (std::find(r.healingUsedBy.begin(), r.healingUsedBy.end(), id) == r.healingUsedBy.end()) {
            r.healingUsedBy.push_back(id);
        }
        bool allUsed = !g_game.localPlayers.empty();
        for (const auto& lp : g_game.localPlayers) {
            if (std::find(r.healingUsedBy.begin(), r.healingUsedBy.end(), lp.state.id) == r.healingUsedBy.end()) {
                allUsed = false; break;
            }
        }
        r.healingUsed = allUsed;
    } else {
        r.healingUsed = true;
    }
}

bool hasActorUsedEvent(const RoomData& r, const std::string& id) {
    if (g_localCoopActive) {
        if (r.eventUsed) return true;
        return std::find(r.eventUsedBy.begin(), r.eventUsedBy.end(), id) != r.eventUsedBy.end();
    }
    return r.eventUsed;
}

void markActorUsedEvent(RoomData& r, const std::string& id) {
    if (g_localCoopActive) {
        if (std::find(r.eventUsedBy.begin(), r.eventUsedBy.end(), id) == r.eventUsedBy.end()) {
            r.eventUsedBy.push_back(id);
        }
        bool allUsed = !g_game.localPlayers.empty();
        for (const auto& lp : g_game.localPlayers) {
            if (std::find(r.eventUsedBy.begin(), r.eventUsedBy.end(), lp.state.id) == r.eventUsedBy.end()) {
                allUsed = false; break;
            }
        }
        r.eventUsed = allUsed;
    } else {
        r.eventUsed = true;
    }
}

void triggerEventAltar(LocalPlayerActor& actor) {
    RoomData& r = *g_game.currentRoom;
    markActorUsedEvent(r, actor.state.id);
    if (r.eventKind == EventKind::FairyCircle) {
        StatusEffects::add(actor.state.statusEffects, StatusEffectId::Moonblessed, 25000.0f);
        StatusEffects::add(actor.state.statusEffects, StatusEffectId::Sparkling, 25000.0f);
        g_audio.playSfx(SfxId::Heal);
        showToast("Fairy Blessing: Moonblessed & Sparkling!", 0x66ffd9);
    } else if (r.eventKind == EventKind::WishingWell) {
        if (actor.state.shards >= 5) {
            actor.state.shards -= 5;
            SeededRandom rng(static_cast<uint32_t>(g_game.elapsedMs) + 77u);
            std::string itemId = Inventory::rollRandomItemId(rng);
            char uid[40]; std::snprintf(uid, sizeof(uid), "well_%d", g_game.projSeq++);
            spawnRoomLoot(uid, LootSpawnState::Kind::Item, 88.0f, 102.0f, itemId);
            g_audio.playSfx(SfxId::Pickup);
            showToast("Wishing Well granted a gift!", 0xffe066);
        } else {
            r.eventUsed = false;
            auto it = std::find(r.eventUsedBy.begin(), r.eventUsedBy.end(), actor.state.id);
            if (it != r.eventUsedBy.end()) r.eventUsedBy.erase(it);
            showToast("Need 5 shards for Wishing Well", 0xb8a1ff);
        }
    } else if (r.eventKind == EventKind::CursedAltar) {
        actor.state.hp = std::max(1, actor.state.hp - 2);
        SeededRandom rng(static_cast<uint32_t>(g_game.elapsedMs) + 99u);
        std::string itemId = Inventory::rollRandomItemId(rng);
        char uid[40]; std::snprintf(uid, sizeof(uid), "altar_%d", g_game.projSeq++);
        spawnRoomLoot(uid, LootSpawnState::Kind::Item, 88.0f, 102.0f, itemId);
        g_audio.playSfx(SfxId::Hit);
        showToast("Sacrificed 2 HP for an item!", 0xff75c3);
    } else {
        const auto& biome = Data::BIOMES[std::min(g_game.levelIndex, Data::BIOME_COUNT - 1)];
        int loreShards = Inventory::scaleShardAmount(4);
        actor.state.shards += loreShards;
        g_game.totalShardsCollected += loreShards;
        g_audio.playSfx(SfxId::Pickup);
        showToast(biome.loreSnippet, 0xb8a1ff);
    }
}

void dropActiveItem(LocalPlayerActor& actor) {
    auto& item = actor.state.inventory[actor.state.activeSlot];
    if (!item.valid) return;
    InventoryItem copy = item;
    item = InventoryItem{};
    float tx = actor.state.x + std::cos(actor.state.aimAngle) * 18.0f;
    float ty = actor.state.y + std::sin(actor.state.aimAngle) * 18.0f;
    char uid[48]; std::snprintf(uid, sizeof(uid), "drop_%d_%d", actor.slotIndex, g_game.projSeq++);
    spawnRoomLoot(uid, LootSpawnState::Kind::Item, tx, ty, copy.id, 1, copy.uses, true);
    g_audio.playSfx(SfxId::Swing);
    showToast("Dropped " + copy.name, 0xb8a1ff);
}

void handleInteract(LocalPlayerActor& actor) {
    float px = actor.state.x, py = actor.state.y;
    RoomData& r = *g_game.currentRoom;

    // 1. Loot / Chests
    for (auto& l : g_game.loot) {
        if (l.collected) continue;
        if (dist2(px, py, l.x, l.y) < 26.0f) {
            if (l.kind == LootSpawnState::Kind::Chest) {
                l.collected = true;
                for (auto& rl : r.loot) if (rl.uid == l.uid) rl.collected = true;
                if (g_net.mode != Net::Mode::Solo) {
                    Net::Json ev = Net::Json::object();
                    ev.set("peerId", actor.state.id); ev.set("gx", r.gx); ev.set("gy", r.gy);
                    ev.set("kind", "pickup"); ev.set("targetId", l.uid);
                    g_net.broadcastInteract(ev);
                }
                g_audio.playSfx(SfxId::Unlock);
                SeededRandom rng(static_cast<uint32_t>(g_game.elapsedMs) ^ static_cast<uint32_t>(std::rand()));
                std::string itemId = l.itemId.empty() ? Inventory::rollRandomItemId(rng) : l.itemId;
                char uid1[40]; std::snprintf(uid1, sizeof(uid1), "ch_itm_%d", g_game.projSeq++);
                spawnRoomLoot(uid1, LootSpawnState::Kind::Item, l.x, l.y + 14.0f, itemId);
                if (!l.bonusItemId.empty()) {
                    char uid2[40]; std::snprintf(uid2, sizeof(uid2), "ch_itm2_%d", g_game.projSeq++);
                    spawnRoomLoot(uid2, LootSpawnState::Kind::Item, l.x + 14.0f, l.y + 10.0f, l.bonusItemId);
                }
                int extra = Inventory::scaleShardAmount((g_game.floor.modifier == LevelModifierId::Starfall) ? 6 : 3);
                char uid3[40]; std::snprintf(uid3, sizeof(uid3), "ch_sh_%d", g_game.projSeq++);
                spawnRoomLoot(uid3, LootSpawnState::Kind::Shard, l.x - 14.0f, l.y + 8.0f, "", extra);
                return;
            }
            if (l.kind == LootSpawnState::Kind::Item && !l.itemId.empty()) {
                InventoryItem ni = Inventory::createItemInstance(l.itemId);
                if (!ni.valid) return;
                if (l.uses > 0) ni.uses = std::max(1, std::min(ni.maxUses, l.uses));
                InventoryItem rep = Inventory::addItemToSlots(actor.state.inventory, actor.state.activeSlot, ni);
                l.collected = true;
                for (auto& rl : r.loot) if (rl.uid == l.uid) rl.collected = true;
                if (g_net.mode != Net::Mode::Solo) {
                    Net::Json ev = Net::Json::object();
                    ev.set("peerId", actor.state.id); ev.set("gx", r.gx); ev.set("gy", r.gy);
                    ev.set("kind", "pickup"); ev.set("targetId", l.uid);
                    g_net.broadcastInteract(ev);
                }
                g_audio.playSfx(SfxId::Pickup);
                showToast("Picked up " + ni.name, 0xffe066);
                if (rep.valid) {
                    char ruid[40]; std::snprintf(ruid, sizeof(ruid), "drop_%d", g_game.projSeq++);
                    spawnRoomLoot(ruid, LootSpawnState::Kind::Item, px, py + 10.0f, rep.id, 1, rep.uses, true);
                }
                return;
            }
        }
    }

    // 2. Merchant
    if (r.type == RoomType::Merchant && !r.shopStock.empty()) {
        float mx = r.isTutorialRoom ? 64.0f : 88.0f;
        float my = 76.0f;
        if (dist2(px, py, mx, my) < 34.0f) {
            g_game.shopOpen = true;
            g_game.shopFocusIdx = 0;
            g_game.shopBuyerActorIdx = actor.slotIndex;
            g_audio.playSfx(SfxId::Pickup);
            return;
        }
    }

    // 3. Healing Shrine
    if ((r.type == RoomType::Healing || r.chamberShrine || (r.isTutorialRoom && r.tutorialStep == 2) || startPlatformActive(r)) && !hasActorUsedHealing(r, actor.state.id)) {
        float sx, sy;
        healingShrinePos(r, sx, sy);
        if (dist2(px, py, sx, sy) < 32.0f) {
            markActorUsedHealing(r, actor.state.id);
            int heal = (startPlatformActive(r) || r.chamberShrine || g_game.floor.modifier == LevelModifierId::LunarBloom) ? 6 : 4;
            actor.state.hp = std::min(actor.state.maxHp, actor.state.hp + heal);
            g_game.healedAtAll = true;
            g_audio.playSfx(SfxId::Heal);
            spawnParticles(sx, sy, 0xff5d8f, 10);

            if (g_localCoopActive) {
                for (auto& lp : g_game.localPlayers) {
                    if (lp.state.downed) {
                        lp.state.downed = false;
                        lp.state.hp = std::max(1, lp.state.maxHp / 2);
                        lp.invulnMs = 1500.0f;
                        lp.state.gx = r.gx; lp.state.gy = r.gy;
                        lp.state.x = sx; lp.state.y = sy + 12.0f;
                        g_game.revivedAnyone = true;
                        showToast("Shrine healed & revived " + lp.state.name + "!", 0x66ffd9);
                        return;
                    }
                }
            } else if (g_net.mode != Net::Mode::Solo) {
                for (const auto& kv : g_game.remotePlayers) {
                    if (kv.second.snap.downed) {
                        g_game.revivedAnyone = true;
                        int halfHp = std::max(1, kv.second.snap.maxHp / 2);
                        Net::Json ev = Net::Json::object();
                        ev.set("peerId", actor.state.id); ev.set("gx", kv.second.snap.gx); ev.set("gy", kv.second.snap.gy);
                        ev.set("kind", "revive"); ev.set("targetId", kv.first); ev.set("amount", halfHp); ev.set("itemId", "revive_totem");
                        g_net.broadcastInteract(ev);
                        if (g_game.currentRoom && kv.second.snap.gx == g_game.currentRoom->gx && kv.second.snap.gy == g_game.currentRoom->gy) {
                            playRipOutRemote(kv.first, 0x66ffd9);
                            spawnParticles(88.0f, 84.0f, 0x66ffd9, 10);
                        }
                        showToast("Shrine healed & revived " + kv.second.snap.name + "!", 0x66ffd9);
                        return;
                    }
                }
            }
            char tb[48]; std::snprintf(tb, sizeof(tb), "Shrine restored +%d HP!", heal);
            showToast(tb, 0x66ffd9);
            return;
        }
    }

    // 4. Event Altar
    if (r.type == RoomType::Event && !hasActorUsedEvent(r, actor.state.id) && dist2(px, py, 88.0f, 84.0f) < 32.0f) {
        triggerEventAltar(actor);
        return;
    }

    // 4b. Anvil (one use for the whole party)
    if (r.type == RoomType::Anvil && dist2(px, py, 88.0f, 84.0f) < 32.0f) {
        if (r.anvilUsed) return;
        InventoryItem& held = actor.state.inventory[actor.state.activeSlot];
        if (!held.valid) {
            showToast("Hold an item to repair it", 0xffe066);
            return;
        }
        if (held.uses >= held.maxUses) {
            showToast(held.name + " is already in perfect shape", 0xffe066);
            return;
        }
        held.uses = held.maxUses;
        r.anvilUsed = true;
        if (g_net.mode != Net::Mode::Solo) {
            Net::Json ev = Net::Json::object();
            ev.set("peerId", actor.state.id); ev.set("gx", r.gx); ev.set("gy", r.gy);
            ev.set("kind", "anvil_use");
            g_net.broadcastInteract(ev);
        }
        g_audio.playSfx(SfxId::Unlock);
        spawnParticles(88.0f, 84.0f, 0xffd275, 14);
        showToast(held.name + " fully repaired!", 0x66ffd9);
        return;
    }

    // 5. Exit Portal
    if (r.type == RoomType::Boss && r.bossDefeated &&
        dist2(px, py, g_game.roomWidthPx * 0.5f, g_game.roomHeightPx * 0.5f) < 32.0f) {
        actor.state.inExitReady = true;
        tryAdvanceLevel(false);
        return;
    }

    // 6. Level 7 Boss Room Pillars
    for (size_t idx = 0; idx < r.pillars.size(); ++idx) {
        auto& pil = r.pillars[idx];
        if (pil.used) continue;
        float pilX = pil.tx * 16.0f + 16.0f;
        float pilY = pil.ty * 16.0f + 16.0f;
        if (dist2(px, py, pilX, pilY) < 32.0f) {
            if (g_localCoopActive) {
                LocalPlayerActor* target = nullptr;
                for (auto& lp : g_game.localPlayers) if (lp.state.downed) { target = &lp; break; }
                if (!target) { showToast("No downed allies to revive!", 0xffe066); return; }
                pil.used = true;
                target->state.downed = false;
                target->state.hp = std::max(4, target->state.maxHp / 2);
                target->invulnMs = 1500.0f;
                target->state.gx = r.gx; target->state.gy = r.gy;
                target->state.x = pilX; target->state.y = pilY + 12.0f;
                g_game.revivedAnyone = true;
                g_audio.playSfx(SfxId::Heal);
                spawnParticles(pilX, pilY, 0xffe066, 12);
                showToast("Pillar revived " + target->state.name + "!", 0xffe066);
            } else if (g_net.mode == Net::Mode::Solo) {
                if (actor.state.hp >= actor.state.maxHp) { showToast("Already at full HP!", 0xffe066); return; }
                pil.used = true;
                actor.state.hp = std::min(actor.state.maxHp, actor.state.hp + 5);
                g_game.healedAtAll = true;
                g_audio.playSfx(SfxId::Heal);
                spawnParticles(pilX, pilY, 0x66ffd9, 10);
                showToast("Pillar restored 2.5 Hearts!", 0x66ffd9);
            } else {
                const RemotePlayerState* downed = nullptr;
                for (const auto& kv : g_game.remotePlayers) if (kv.second.snap.downed) { downed = &kv.second; break; }
                if (!downed) { showToast("No downed allies to revive!", 0xffe066); return; }
                pil.used = true;
                Net::Json pev = Net::Json::object();
                pev.set("peerId", actor.state.id); pev.set("gx", r.gx); pev.set("gy", r.gy);
                pev.set("kind", "pillar_use"); pev.set("uses", static_cast<int>(idx));
                g_net.broadcastInteract(pev);

                Net::Json rev = Net::Json::object();
                rev.set("peerId", actor.state.id); rev.set("gx", downed->snap.gx); rev.set("gy", downed->snap.gy);
                rev.set("kind", "revive"); rev.set("targetId", downed->snap.id); rev.set("itemId", "revive_totem");
                g_net.broadcastInteract(rev);
                g_audio.playSfx(SfxId::Heal);
                spawnParticles(pilX, pilY, 0xffe066, 12);
                spawnParticles(pilX, pilY, 0x94a3b8, 8);
                if (g_game.currentRoom && downed->snap.gx == g_game.currentRoom->gx && downed->snap.gy == g_game.currentRoom->gy)
                    playRipOutRemote(downed->snap.id, 0xffe066);
                showToast("Pillar revived " + downed->snap.name + "!", 0xffe066);
            }
            return;
        }
    }

    // 7. Mirror Rotation
    if ((r.type == RoomType::Puzzle || r.type == RoomType::Secret) && !r.puzzleSolved && r.hasBeam) {
        for (auto& m : r.puzzleMirrors) {
            float mx = m.tx * 16.0f + 8.0f, my = m.ty * 16.0f + 8.0f;
            if (dist2(px, py, mx, my) < 24.0f) {
                m.backslash = !m.backslash;
                g_audio.playSfx(SfxId::Pickup);
                if (g_net.mode != Net::Mode::Solo) {
                    Net::Json ev = Net::Json::object();
                    ev.set("peerId", actor.state.id); ev.set("gx", r.gx); ev.set("gy", r.gy);
                    ev.set("kind", "mirror"); ev.set("targetId", m.id); ev.set("uses", m.backslash ? 1 : 0);
                    g_net.broadcastInteract(ev);
                }
                updateMirrorBeam(true);
                return;
            }
        }
    }

    // 8. Reset Blocks
    if ((r.type == RoomType::Puzzle || r.type == RoomType::Secret) && !r.puzzleSolved && r.hasBlockPuzzle) {
        float rx = r.blockResetTx * 16.0f + 8.0f, ry = r.blockResetTy * 16.0f + 8.0f;
        if (dist2(px, py, rx, ry) < 26.0f) {
            resetPuzzleBlocks(true);
            if (g_net.mode != Net::Mode::Solo) {
                Net::Json ev = Net::Json::object();
                ev.set("peerId", actor.state.id); ev.set("gx", r.gx); ev.set("gy", r.gy);
                ev.set("kind", "block_reset");
                g_net.broadcastInteract(ev);
            }
            return;
        }
    }

    // 9. Lights-Out
    if ((r.type == RoomType::Puzzle || r.type == RoomType::Secret) && !r.puzzleSolved && !r.puzzleLights.empty()) {
        for (const auto& l : r.puzzleLights) {
            float lx = l.tx * 16.0f + 8.0f, ly = l.ty * 16.0f + 8.0f;
            if (dist2(px, py, lx, ly) < 16.0f) {
                int cgx = l.gx, cgy = l.gy;
                for (auto& cell : r.puzzleLights) {
                    if (std::abs(cell.gx - cgx) + std::abs(cell.gy - cgy) <= 1) cell.lit = !cell.lit;
                }
                g_audio.playSfx(SfxId::Pickup);
                broadcastPuzzle(r, "lights", lightMask(r));
                bool allLit = true;
                for (const auto& cell : r.puzzleLights) if (!cell.lit) allLit = false;
                if (allLit) solvePuzzle("Runes aligned! Secret unlocked!");
                return;
            }
        }
    }

    // 10. Memory Simon
    if ((r.type == RoomType::Puzzle || r.type == RoomType::Secret) && !r.puzzleSolved && !r.simonRunes.empty() && !g_game.simonPlaying) {
        if (dist2(px, py, 88.0f, 88.0f) < 20.0f) {
            r.simonProgress = 0;
            broadcastPuzzle(r, "simon_play", 0);
            startSimonPlayback();
            return;
        }
        for (const auto& sr : r.simonRunes) {
            float rx = sr.tx * 16.0f + 8.0f, ry = sr.ty * 16.0f + 8.0f;
            if (dist2(px, py, rx, ry) < 20.0f) {
                if (r.simonProgress < static_cast<int>(r.simonSequence.size()) && r.simonSequence[r.simonProgress] == sr.idx) {
                    r.simonProgress++;
                    broadcastPuzzle(r, "simon", r.simonProgress);
                    g_audio.playSfx(SfxId::Pickup);
                    spawnParticles(rx, ry, sr.color, 6);
                    if (r.simonProgress >= static_cast<int>(r.simonSequence.size())) {
                        solvePuzzle("Arcane echo mastered!");
                    } else {
                        char tb[32]; std::snprintf(tb, sizeof(tb), "Echo %d/%d", r.simonProgress, static_cast<int>(r.simonSequence.size()));
                        showToast(tb, 0x66ffd9);
                    }
                } else {
                    r.simonProgress = 0;
                    broadcastPuzzle(r, "simon", 0);
                    g_audio.playSfx(SfxId::Hit);
                    showToast("Wrong rune! Center to replay", 0xff5d8f);
                }
                return;
            }
        }
    }

    // 11. Wandering Eye secret wall
    int eyeSlot = actor.state.activeSlot;
    if (actor.state.inventory[eyeSlot].valid && actor.state.inventory[eyeSlot].id == "wandering_eye" &&
        isNearClosedSecretWall(px, py)) {
        if (tryOpenAdjacentSecretWall(px, py)) {
            if (Inventory::consumeUse(actor.state.inventory, eyeSlot, 1)) {
                g_audio.playSfx(SfxId::BreakItem);
                showToast("Wandering Eye shattered!", 0xffe066);
            }
        }
        return;
    }

    // 12. Fallback consumable
    if (actor.state.inventory[actor.state.activeSlot].valid &&
        actor.state.inventory[actor.state.activeSlot].category == ItemCategory::Consumable) {
        useConsumable(actor, actor.state.activeSlot);
    }
}

// Opens the anvil door after a synced boss defeat; a reload is needed only when we stand in the room with that door
void applyAnvilDoorSync() {
    if (!syncAnvilDoors()) return;
    RoomData* cr = g_game.currentRoom;
    if (cr && cr->anvilWall && cr->cleared && !cr->doorsLocked && !g_game.transitioningLevel) {
        auto& ps = g_game.curPlayer();
        loadRoom(cr->gx, cr->gy, ps.x, ps.y);
    }
}

// Black Staff skeletons arrive as flat x, y pairs in live states
static void applyRemoteSkeletons(RemotePlayerState& rp, const Net::Json& st) {
    if (!st.has("skeletons")) return;
    const auto& flat = st.get("skeletons").items();
    const size_t had = rp.skeletons.size();
    rp.skeletons.resize(std::min<size_t>(flat.size() / 2, 16));
    for (size_t i = 0; i < rp.skeletons.size(); ++i) {
        auto& sk = rp.skeletons[i];
        sk.tx = static_cast<float>(flat[i * 2].asNumber(0.0));
        sk.ty = static_cast<float>(flat[i * 2 + 1].asNumber(0.0));
        if (i >= had) { sk.x = sk.tx; sk.y = sk.ty; }
    }
}

void setupNetworkingCallbacks() {
    g_net.onChatMessage = [](const std::string& sender, const std::string& text) {
        addChatMessage(sender, text);
    };
    g_net.onLobbyUpdate = nullptr;
    g_net.onGameStart = nullptr;
    g_net.onPlayAgain = nullptr;

    g_net.onRemotePlayerState = [](const Net::Json& st, const std::string& peerId) {
        if (!g_net.findPlayer(peerId) || peerId == g_net.localPeerId) return;
        g_game.remoteStateJson[peerId] = st;
        auto& rp = g_game.remotePlayers[peerId];
        int prevHp = rp.snap.hp;
        bool wasDowned = rp.snap.downed;

        rp.snap.id = peerId;
        rp.snap.name = st.get("name").asString("Ally");
        rp.snap.paletteId = st.get("paletteId").asString("lavender");
        std::string newPet = st.get("petId").asString("");
        if (newPet != rp.snap.petId) {
            rp.snap.petId = newPet;
            rp.pet = ActivePet{};
            if (const auto* pd = Data::findPet(newPet)) {
                rp.pet.def = pd;
                rp.pet.x = rp.snap.x - 10.0f;
                rp.pet.y = rp.snap.y + 4.0f;
                rp.pet.active = true;
            }
        }
        rp.snap.gx = static_cast<int>(st.get("gx").asInt(0));
        rp.snap.gy = static_cast<int>(st.get("gy").asInt(0));
        rp.snap.x = static_cast<float>(st.get("x").asNumber(88.0));
        rp.snap.y = static_cast<float>(st.get("y").asNumber(88.0));
        rp.snap.vx = static_cast<float>(st.get("vx").asNumber(0.0));
        rp.snap.vy = static_cast<float>(st.get("vy").asNumber(0.0));
        rp.snap.aimAngle = static_cast<float>(st.get("aimAngle").asNumber(0.0));
        rp.snap.hp = static_cast<int>(st.get("hp").asInt(16));
        rp.snap.maxHp = static_cast<int>(st.get("maxHp").asInt(16));
        rp.snap.shield = static_cast<int>(st.get("shield").asInt(0));
        rp.snap.stamina = static_cast<float>(st.get("stamina").asNumber(4.0));
        rp.snap.maxStamina = static_cast<float>(st.get("maxStamina").asNumber(4.0));
        rp.snap.shards = static_cast<int>(st.get("shards").asInt(0));
        rp.snap.downed = st.get("downed").asBool(false);
        rp.snap.downedTimerMs = static_cast<float>(st.get("downedTimerMs").asNumber(0.0));
        rp.snap.dodging = st.get("dodging").asBool(false);
        rp.snap.inExitReady = st.get("inExitReady").asBool(false);
        rp.snap.activeSlot = static_cast<int>(st.get("activeSlot").asInt(0));
        rp.snap.animState = st.get("animState").asString("idle");
        rp.snap.flipX = st.get("flipX").asBool(false);
        rp.snap.chilled = st.get("chilled").asBool(false);

        rp.snap.statusEffects.clear();
        for (const auto& se : st.get("statusEffects").items()) {
            rp.snap.statusEffects.push_back({
                Data::statusFromKey(se.get("id").asString("")),
                static_cast<float>(se.get("remainingMs").asNumber(0.0)),
                se.get("isPositive").asBool(true)
            });
        }
        if (!wasDowned && rp.snap.hp < prevHp && rp.lastDirectMs > 0.0f) {
            rp.hitFlashMs = 120.0f;
        }
        if (rp.lastDirectMs < 0.0f) {
            rp.displayX = rp.snap.x;
            rp.displayY = rp.snap.y;
        }
        rp.lastDirectMs = g_game.elapsedMs;
        applyRemoteSkeletons(rp, st);

        // Apply peer projectiles from pstate
        if (st.has("projectiles") && g_game.currentRoom &&
            rp.snap.gx == g_game.currentRoom->gx && rp.snap.gy == g_game.currentRoom->gy) {
            std::set<std::string> seen;
            for (const auto& sp : st.get("projectiles").items()) {
                std::string puid = sp.get("uid").asString("");
                if (puid.empty()) continue;
                seen.insert(puid);
                ActiveProjectile* found = nullptr;
                for (auto& pr : g_game.projectiles) {
                    if (pr.alive && pr.netSynced && pr.uid == puid) { found = &pr; break; }
                }
                if (!found) { // take over the copy replayed from their attack, so it isn't drawn twice
                    const float sx = static_cast<float>(sp.get("x").asNumber(88.0));
                    const float sy = static_cast<float>(sp.get("y").asNumber(88.0));
                    float best = 72.0f;
                    for (auto& pr : g_game.projectiles) {
                        if (!pr.alive || !pr.fromRemoteEvent || pr.netSynced || pr.ownerId != peerId) continue;
                        const float d = dist2(pr.x, pr.y, sx, sy);
                        if (d < best) { best = d; found = &pr; }
                    }
                    if (found) {
                        found->uid = puid;
                        found->netSynced = true;
                    }
                }
                if (!found) {
                    ActiveProjectile pr;
                    pr.uid = puid;
                    pr.fromPlayer = true;
                    pr.ownerId = peerId;
                    pr.x = static_cast<float>(sp.get("x").asNumber(88.0));
                    pr.y = static_cast<float>(sp.get("y").asNumber(88.0));
                    pr.vx = static_cast<float>(sp.get("vx").asNumber(0.0));
                    pr.vy = static_cast<float>(sp.get("vy").asNumber(0.0));
                    pr.color = static_cast<uint32_t>(sp.get("color").asInt(0xffffff));
                    pr.damage = static_cast<float>(sp.get("damage").asNumber(1.0));
                    pr.burns = sp.get("burns").asBool(false);
                    pr.textureKey = sp.get("textureKey").asString("proj_orb");
                    pr.scale = static_cast<float>(sp.get("scale").asNumber(1.0));
                    pr.spinSpeed = static_cast<float>(sp.get("spinSpeed").asNumber(0.0));
                    pr.rotateToVelocity = sp.get("rotateToVelocity").asBool(false);
                    pr.starBomb = sp.get("starBomb").asBool(false);
                    pr.netSynced = true;
                    pr.targetX = pr.x;
                    pr.targetY = pr.y;
                    pr.lifeMs = 500.0f;
                    g_game.projectiles.push_back(pr);
                } else {
                    found->targetX = static_cast<float>(sp.get("x").asNumber(found->x));
                    found->targetY = static_cast<float>(sp.get("y").asNumber(found->y));
                    found->vx = static_cast<float>(sp.get("vx").asNumber(found->vx));
                    found->vy = static_cast<float>(sp.get("vy").asNumber(found->vy));
                    found->lifeMs = std::max(found->lifeMs, 250.0f);
                }
            }
            for (auto& pr : g_game.projectiles) {
                if (pr.alive && pr.netSynced && pr.ownerId == peerId && !seen.count(pr.uid)) {
                    if (pr.starBomb) triggerStarBomb(pr.x, pr.y, true);
                    pr.alive = false;
                }
            }
        }
    };

    g_net.onPeerJoined = [](const std::string& peerId, const Net::LobbyPlayer& info) {
        if (g_net.mode != Net::Mode::Host) return;
        std::string key = info.uid.empty() ? info.name : info.uid;
        auto it = g_game.disconnectedPlayers.find(key);
        if (it != g_game.disconnectedPlayers.end() && it->second.first == g_game.levelIndex) {
            Net::Json rp = Net::Json::object();
            const auto& s = it->second.second;
            rp.set("paletteId", s.paletteId);
            rp.set("gx", s.gx); rp.set("gy", s.gy);
            rp.set("x", s.x); rp.set("y", s.y);
            rp.set("hp", s.hp); rp.set("maxHp", s.maxHp);
            rp.set("shield", s.shield); rp.set("stamina", s.stamina);
            rp.set("maxStamina", s.maxStamina); rp.set("shards", s.shards);
            rp.set("downed", s.downed);
            g_game.disconnectedPlayers.erase(it);
            g_net.sendStartToPeer(peerId, g_game.floorSeed, g_game.levelIndex, &rp);
            showToast(info.name + " reconnected!", 0x66ffd9);
        } else {
            g_net.sendStartToPeer(peerId, g_game.floorSeed, g_game.levelIndex, nullptr);
            showToast(info.name + " joined!", 0x66ffd9);
        }
    };

    g_net.onPeerLeft = [](const std::string& peerId, const Net::LobbyPlayer* leaving) {
        auto it = g_game.remotePlayers.find(peerId);
        std::string name = leaving ? leaving->name : "A player";
        if (it != g_game.remotePlayers.end()) {
            name = it->second.snap.name;
            std::string key = (leaving && !leaving->uid.empty()) ? leaving->uid : name;
            g_game.disconnectedPlayers[key] = { g_game.levelIndex, it->second.snap };
            g_game.remotePlayers.erase(it);
        }
        showToast(name + " disconnected", 0xff5d8f);
    };

    g_net.onHostMigrated = [](const std::string& newHostId, bool isLocal) {
        if (isLocal) showToast("Host disconnected! You are now Host", 0xffe066);
        else {
            const auto* lp = g_net.findPlayer(newHostId);
            showToast("Host migrated to " + (lp ? lp->name : "Teammate"), 0xffe066);
        }
    };

    g_net.onRemoteAttack = [](const Net::Json& ev, const std::string& peerId) {
        if (!g_game.currentRoom) return;
        int gx = static_cast<int>(ev.get("gx").asInt(-1));
        int gy = static_cast<int>(ev.get("gy").asInt(-1));
        if (gx != g_game.currentRoom->gx || gy != g_game.currentRoom->gy) return;
        if (replayRemoteItemFx(ev, peerId)) return;
        spawnWeaponAttack(
            static_cast<float>(ev.get("x").asNumber(88.0)),
            static_cast<float>(ev.get("y").asNumber(88.0)),
            static_cast<float>(ev.get("angle").asNumber(0.0)),
            ev.get("weaponId").asString("unarmed"),
            peerId,
            false
        );
    };

    g_net.onRemoteInteract = [](const Net::Json& ev, const std::string&) {
        std::string kind = ev.get("kind").asString("");
        int gx = static_cast<int>(ev.get("gx").asInt(-1));
        int gy = static_cast<int>(ev.get("gy").asInt(-1));
        std::string tid = ev.get("targetId").asString("");
        auto& self = g_game.curActor();

        if (kind == "revive") {
            std::string itemId = ev.get("itemId").asString("");
            bool isRipOut = (itemId == "boss_revive" || itemId == "revive_totem" || itemId == "necromancy_altar");
            uint32_t accent = (itemId == "necromancy_altar") ? 0xc084fc : (itemId == "boss_revive") ? 0x66ffd9 : 0xffe066;
            if ((tid == self.state.id || tid == "all") && self.state.downed) {
                int amt = ev.has("amount") ? static_cast<int>(ev.get("amount").asInt(4)) : 4;
                self.state.downed = false;
                self.state.hp = std::min(self.state.maxHp, amt);
                self.invulnMs = 1500.0f;
                g_game.spectateTargetId.clear();
                if (isRipOut) playRipOutSelf(self, accent);
                else g_audio.playSfx(SfxId::Heal);
                if (!isRipOut) spawnParticles(self.state.x, self.state.y, 0x66ffd9, 12);
                showToast("Revived!", 0x66ffd9);
            }
            if (isRipOut) {
                for (auto& kv : g_game.remotePlayers) {
                    const auto& sn = kv.second.snap;
                    if (sn.downed && (tid == "all" || tid == kv.first) && g_game.currentRoom &&
                        sn.gx == g_game.currentRoom->gx && sn.gy == g_game.currentRoom->gy)
                        playRipOutRemote(kv.first, accent);
                }
            }
        } else if (kind == "heal") {
            if (tid == self.state.id && !self.state.downed) {
                int amt = static_cast<int>(ev.get("amount").asInt(3));
                self.state.hp = std::min(self.state.maxHp, self.state.hp + amt);
                g_audio.playSfx(SfxId::Heal);
                spawnParticles(self.state.x, self.state.y, 0x66ffd9, 10);
            }
        } else if (kind == "drop" && gx >= 0 && gx < 6 && gy >= 0 && gy < 6) {
            RoomData& tr = g_game.floor.rooms[gy][gx];
            if (tr.exists) {
                std::string lkStr = ev.get("lootKind").asString("item");
                auto lk = (lkStr == "shard") ? LootSpawnState::Kind::Shard
                        : (lkStr == "heart") ? LootSpawnState::Kind::Heart
                        : (lkStr == "chest") ? LootSpawnState::Kind::Chest
                                             : LootSpawnState::Kind::Item;
                float lx = static_cast<float>(ev.get("x").asNumber(88.0));
                float ly = static_cast<float>(ev.get("y").asNumber(88.0));
                std::string iid = ev.get("itemId").asString("");
                int amt = static_cast<int>(ev.get("amount").asInt(1));
                int uses = static_cast<int>(ev.get("uses").asInt(0));
                bool exists = false;
                for (const auto& l : tr.loot) if (l.uid == tid) { exists = true; break; }
                if (!exists) {
                    tr.loot.push_back({ tid, lk, lx, ly, iid, "", uses, amt, false });
                    if (g_game.currentRoom == &tr) {
                        g_game.loot.push_back({ tid, lk, lx, ly, iid, "", uses, amt, false });
                    }
                }
            }
        } else if (kind == "pickup" && gx >= 0 && gx < 6 && gy >= 0 && gy < 6) {
            RoomData& tr = g_game.floor.rooms[gy][gx];
            for (auto& l : tr.loot) if (l.uid == tid) l.collected = true;
            if (g_game.currentRoom == &tr) {
                for (auto& l : g_game.loot) if (l.uid == tid) l.collected = true;
            }
        } else if (kind == "crate" && gx >= 0 && gx < 6 && gy >= 0 && gy < 6) {
            RoomData& tr = g_game.floor.rooms[gy][gx];
            if (std::find(tr.brokenCrates.begin(), tr.brokenCrates.end(), tid) == tr.brokenCrates.end()) {
                tr.brokenCrates.push_back(tid);
            }
            if (g_game.currentRoom == &tr) destroyCrateByKey(tid, true);
        } else if (kind == "spike") {
            // An ally stepped on a spike trap: arm the same trap here so its animation plays
            int idx = std::atoi(tid.c_str());
            if (g_game.currentRoom && gx == g_game.currentRoom->gx && gy == g_game.currentRoom->gy &&
                idx >= 0 && idx < static_cast<int>(g_game.spikes.size()) && g_game.spikes[idx].state == 0) {
                g_game.spikes[idx].state = 1;
                g_game.spikes[idx].timerMs = 500.0f;
            }
        } else if (kind == "buy" && gx >= 0 && gx < 6 && gy >= 0 && gy < 6) {
            int idx = static_cast<int>(ev.get("uses").asInt(-1));
            RoomData& tr = g_game.floor.rooms[gy][gx];
            if (idx >= 0 && idx < static_cast<int>(tr.shopStock.size())) tr.shopStock[idx].sold = true;
        } else if (kind == "pillar_use" && gx >= 0 && gx < 6 && gy >= 0 && gy < 6) {
            int idx = static_cast<int>(ev.get("uses").asInt(-1));
            RoomData& tr = g_game.floor.rooms[gy][gx];
            if (idx >= 0 && idx < static_cast<int>(tr.pillars.size())) tr.pillars[idx].used = true;
        } else if (kind == "portal" && g_net.mode == Net::Mode::Host && gx >= 0 && gx < 6 && gy >= 0 && gy < 6) {
            const RoomData& tr = g_game.floor.rooms[gy][gx];
            // Acted on in updateGame: the floor must not change from inside the network callback
            if (tr.type == RoomType::Boss && tr.bossDefeated) { g_game.portalRequestGx = gx; g_game.portalRequestGy = gy; }
        } else if (kind == "anvil_use" && gx >= 0 && gx < 6 && gy >= 0 && gy < 6) {
            g_game.floor.rooms[gy][gx].anvilUsed = true;
        } else if (kind == "enemy_hit" && gx >= 0 && gx < 6 && gy >= 0 && gy < 6) {
            float dmg = static_cast<float>(ev.get("uses").asNumber(1.0));
            if (g_game.currentRoom && gx == g_game.currentRoom->gx && gy == g_game.currentRoom->gy && isRoomAuthority()) {
                for (auto& e : g_game.enemies) {
                    if (e.alive && e.uid == tid) {
                        if (ev.has("status")) applyEnemyStatus(e, ev.get("status"));
                        damageEnemy(e, dmg, ev.has("x"), static_cast<float>(ev.get("x").asNumber(0.0)));
                        break;
                    }
                }
            }
        } else if (kind == "enemy_move" && gx >= 0 && gx < 6 && gy >= 0 && gy < 6) {
            if (g_game.currentRoom && gx == g_game.currentRoom->gx && gy == g_game.currentRoom->gy && isRoomAuthority()) {
                for (auto& e : g_game.enemies) {
                    if (e.alive && e.uid == tid) {
                        if (ev.has("x") && ev.has("y")) {
                            e.x = std::max(20.0f, std::min(std::max(20.0f, g_game.roomWidthPx - 20.0f), static_cast<float>(ev.get("x").asNumber(e.x))));
                            e.y = std::max(20.0f, std::min(std::max(20.0f, g_game.roomHeightPx - 20.0f), static_cast<float>(ev.get("y").asNumber(e.y))));
                        }
                        if (ev.has("status")) applyEnemyStatus(e, ev.get("status"));
                        break;
                    }
                }
            }
        } else if (kind == "boss_summon") {
            if (g_game.levelIndex == 6 && g_game.currentRoom && g_game.currentRoom->type == RoomType::Boss &&
                gx == g_game.currentRoom->gx && gy == g_game.currentRoom->gy &&
                g_game.nyarSummonPending && !g_game.nyarSummoning && !g_game.currentRoom->bossDefeated) {
                startNyarlathotepSummon(false);
            }
        } else if (kind == "game_over") {
            if (ev.get("itemId").asString("") == "credits") {
                g_scenes.goCredits();
            } else {
                triggerGameOver(false);
            }
        } else if (kind == "mirror" && gx >= 0 && gx < 6 && gy >= 0 && gy < 6) {
            RoomData& tr = g_game.floor.rooms[gy][gx];
            for (auto& m : tr.puzzleMirrors) {
                if (m.id == tid) {
                    m.backslash = (ev.get("uses").asInt(0) != 0);
                    if (g_game.currentRoom == &tr) updateMirrorBeam(true);
                    break;
                }
            }
        } else if (kind == "block" && gx >= 0 && gx < 6 && gy >= 0 && gy < 6) {
            RoomData& tr = g_game.floor.rooms[gy][gx];
            for (auto& b : tr.puzzleBlocks) {
                if (b.id == tid) {
                    b.moveTo(static_cast<int>(ev.get("x").asInt(b.tx)), static_cast<int>(ev.get("y").asInt(b.ty)), g_game.elapsedMs);
                    break;
                }
            }
        } else if (kind == "puzzle" && gx >= 0 && gx < 6 && gy >= 0 && gy < 6) {
            applyRemotePuzzle(g_game.floor.rooms[gy][gx], tid, static_cast<int>(ev.get("uses").asInt(0)));
        } else if (kind == "gust" && g_game.levelIndex == 1 && g_game.currentRoom && gx == g_game.currentRoom->gx && gy == g_game.currentRoom->gy) {
            applyWindGust();
        } else if (kind == "secret" && gx >= 0 && gx < 6 && gy >= 0 && gy < 6) {
            RoomData& tr = g_game.floor.rooms[gy][gx];
            if (tid == "found") {
                tr.visited = true;
            } else if (!tr.secretRevealed) {
                tr.secretRevealed = true;
                if (g_game.currentRoom == &tr) rebuildForOpenedWall();
            }
        } else if (kind == "block_reset" && gx >= 0 && gx < 6 && gy >= 0 && gy < 6) {
            RoomData& tr = g_game.floor.rooms[gy][gx];
            for (auto& b : tr.puzzleBlocks) { b.tx = b.initialTx; b.ty = b.initialTy; }
        }
    };

    // The room authority's enemy shots (rsync, or wsync when it carries them); entries for another room or our own shots are ignored
    static auto applySyncedEnemyProjectiles = [](int gx, int gy, const Net::Json& list) {
        std::set<std::string> projIds;
        for (const auto& sp : list.items()) {
            if (sp.get("fromPlayer").asBool(false)) continue;
            if (sp.get("gx").asInt(gx) != gx || sp.get("gy").asInt(gy) != gy) continue;
            std::string uid = sp.get("uid").asString("");
            if (sp.get("ownerId").asString("") == g_net.localPeerId) continue;
            projIds.insert(uid);
            ActiveProjectile* found = nullptr;
            for (auto& pr : g_game.projectiles) if (pr.alive && pr.netSynced && !pr.fromPlayer && pr.uid == uid) { found = &pr; break; }
            if (!found) {
                ActiveProjectile pr;
                pr.uid = uid; pr.fromPlayer = false; pr.netSynced = true;
                pr.x = static_cast<float>(sp.get("x").asNumber(88.0));
                pr.y = static_cast<float>(sp.get("y").asNumber(88.0));
                pr.vx = static_cast<float>(sp.get("vx").asNumber(0.0));
                pr.vy = static_cast<float>(sp.get("vy").asNumber(0.0));
                pr.color = static_cast<uint32_t>(sp.get("color").asInt(0xffffff));
                pr.damage = static_cast<float>(sp.get("damage").asNumber(1.0));
                pr.burns = sp.get("burns").asBool(false);
                pr.textureKey = sp.get("textureKey").asString("proj_orb");
                pr.scale = static_cast<float>(sp.get("scale").asNumber(1.0));
                pr.targetX = pr.x; pr.targetY = pr.y;
                g_game.projectiles.push_back(pr);
                g_audio.playSfx(SfxId::EnemyShoot);
            } else {
                found->targetX = static_cast<float>(sp.get("x").asNumber(found->x));
                found->targetY = static_cast<float>(sp.get("y").asNumber(found->y));
                found->vx = static_cast<float>(sp.get("vx").asNumber(found->vx));
                found->vy = static_cast<float>(sp.get("vy").asNumber(found->vy));
                found->lifeMs = 400.0f;
            }
        }
        for (auto& pr : g_game.projectiles) {
            if (pr.alive && pr.netSynced && !pr.fromPlayer && !projIds.count(pr.uid)) pr.alive = false;
        }
    };

    g_net.onWorldSync = [](const Net::Json& sync) {
        if (g_net.mode != Net::Mode::Client) return;
        int lvl = static_cast<int>(sync.get("levelIndex").asInt(g_game.levelIndex));
        if (lvl != g_game.levelIndex) {
            GameStartParams gp;
            gp.levelIndex = lvl;
            gp.floorSeed = static_cast<uint32_t>(sync.get("floorSeed").asInt(0));
            gp.resetRun = false;
            gp.hasCarryPlayer = true;
            gp.carryPlayer = g_game.curPlayer();
            gp.carrySkeletons = collectCarriedSkeletons();
            gp.carryRunStartMs = g_game.runStartMs;
            gp.carryRoomsCleared = g_game.previousFloorsRoomsCleared;
            g_scenes.goGame(gp);
            return;
        }
        int hostGx = static_cast<int>(sync.get("hostGx").asInt(-1));
        int hostGy = static_cast<int>(sync.get("hostGy").asInt(-1));
        for (const auto& pj : sync.get("players").items()) {
            std::string pid = pj.get("id").asString("");
            if (pid.empty() || pid == g_net.localPeerId || !g_net.findPlayer(pid)) continue;
            auto it = g_game.remotePlayers.find(pid);
            if (it == g_game.remotePlayers.end() || g_game.elapsedMs - it->second.lastDirectMs > 300.0f) {
                if (g_net.onRemotePlayerState) g_net.onRemotePlayerState(pj, pid);
            }
        }
        for (auto it = g_game.remotePlayers.begin(); it != g_game.remotePlayers.end();) {
            if (!g_net.findPlayer(it->first)) {
                g_game.remoteStateJson.erase(it->first);
                it = g_game.remotePlayers.erase(it);
            } else ++it;
        }
        bool openedHere = false;
        for (const auto& rs : sync.get("roomStates").items()) {
            int gx = static_cast<int>(rs.get("gx").asInt(0));
            int gy = static_cast<int>(rs.get("gy").asInt(0));
            if (gx < 0 || gx >= 6 || gy < 0 || gy >= 6 || !g_game.floor.rooms[gy][gx].exists) continue;
            RoomData& r = g_game.floor.rooms[gy][gx];
            bool selfAuth = (g_game.currentRoom == &r && isRoomAuthority());
            bool prevLocked = r.doorsLocked;
            bool prevBoss = r.bossDefeated;
            r.visited = r.visited || rs.get("visited").asBool(false);
            // Only ever set: a teammate's solve or opened wall may not have reached the host yet
            const bool prevSecret = r.secretRevealed;
            r.secretRevealed = r.secretRevealed || rs.get("secretRevealed").asBool(false);
            if (r.secretRevealed && !prevSecret && g_game.currentRoom == &r) openedHere = true;
            r.anvilUsed = r.anvilUsed || rs.get("anvilUsed").asBool(false);
            r.puzzleSolved = r.puzzleSolved || rs.get("puzzleSolved").asBool(false);
            if (!selfAuth) {
                r.cleared = rs.get("cleared").asBool(r.cleared);
                r.doorsLocked = (g_game.levelIndex == 6 && r.type == RoomType::Boss) ? true : rs.get("doorsLocked").asBool(r.doorsLocked);
                r.bossDefeated = rs.get("bossDefeated").asBool(r.bossDefeated);
            }
            for (const auto& ck : rs.get("brokenCrates").items()) {
                std::string k = ck.asString("");
                if (!k.empty() && std::find(r.brokenCrates.begin(), r.brokenCrates.end(), k) == r.brokenCrates.end()) {
                    r.brokenCrates.push_back(k);
                    if (g_game.currentRoom == &r) destroyCrateByKey(k, false);
                }
            }
            for (const auto& pm : rs.get("puzzleMirrors").items()) {
                std::string mid = pm.get("id").asString("");
                for (auto& m : r.puzzleMirrors) {
                    if (m.id != mid) continue;
                    bool bs = pm.get("orientation").asString("slash") == "backslash";
                    if (m.backslash != bs) {
                        m.backslash = bs;
                        if (g_game.currentRoom == &r) updateMirrorBeam(true);
                    }
                }
            }
            for (const auto& pb : rs.get("puzzleBlocks").items()) {
                std::string bid = pb.get("id").asString("");
                for (auto& b : r.puzzleBlocks) {
                    if (b.id != bid) continue;
                    b.tx = static_cast<int>(pb.get("tx").asInt(b.tx));
                    b.ty = static_cast<int>(pb.get("ty").asInt(b.ty));
                }
            }
            if (!selfAuth) noteRemoteEnemies(r, rs.get("enemies"));
            if (!selfAuth && g_game.currentRoom != &r) {
                for (const auto& es : rs.get("enemies").items()) {
                    std::string uid = es.get("uid").asString("");
                    for (auto& re : r.enemies) {
                        if (re.uid != uid) continue;
                        re.x = static_cast<float>(es.get("x").asNumber(re.x));
                        re.y = static_cast<float>(es.get("y").asNumber(re.y));
                        re.hp = static_cast<float>(es.get("hp").asNumber(re.hp));
                        re.alive = es.get("alive").asBool(re.alive);
                    }
                }
            }
            for (const auto& ls : rs.get("loot").items()) {
                std::string luid = ls.get("uid").asString("");
                bool coll = ls.get("collected").asBool(false);
                bool found = false;
                for (auto& rl : r.loot) {
                    if (rl.uid != luid) continue;
                    found = true;
                    if (coll && !rl.collected) {
                        rl.collected = true;
                        if (g_game.currentRoom == &r)
                            for (auto& al : g_game.loot) if (al.uid == luid) al.collected = true;
                    }
                }
                if (found || luid.empty()) continue;
                std::string lkStr = ls.get("kind").asString("item");
                LootSpawnState::Kind lk = (lkStr == "shard") ? LootSpawnState::Kind::Shard
                                        : (lkStr == "heart") ? LootSpawnState::Kind::Heart
                                        : (lkStr == "chest") ? LootSpawnState::Kind::Chest : LootSpawnState::Kind::Item;
                float lx = static_cast<float>(ls.get("x").asNumber(88.0));
                float ly = static_cast<float>(ls.get("y").asNumber(88.0));
                std::string iid = ls.get("itemId").asString("");
                int uses = static_cast<int>(ls.get("uses").asInt(0));
                int amt = static_cast<int>(ls.get("amount").asInt(1));
                r.loot.push_back({ luid, lk, lx, ly, iid, "", uses, amt, coll });
                if (g_game.currentRoom == &r && !coll) g_game.loot.push_back({ luid, lk, lx, ly, iid, "", uses, amt, false });
            }
            int si = 0;
            for (const auto& ss : rs.get("shopSold").items()) {
                if (si < static_cast<int>(r.shopStock.size())) r.shopStock[si].sold = ss.asBool(false);
                si++;
            }
            if (g_game.currentRoom == &r && !selfAuth) {
                if (prevLocked && !r.doorsLocked) g_audio.playSfx(SfxId::Unlock);
                if (r.type == RoomType::Boss && r.bossDefeated) {
                    if (!prevBoss) g_audio.playSfx(SfxId::BossDead);
                    g_audio.stopBossLaughLoop();
                    g_audio.setMusicTrack(normalMusicTrack());
                }
            }
            (void)hostGx; (void)hostGy;
        }
        applyAnvilDoorSync();
        if (openedHere) rebuildForOpenedWall();

        if (g_game.currentRoom && hostGx == g_game.currentRoom->gx && hostGy == g_game.currentRoom->gy && sync.has("projectiles"))
            applySyncedEnemyProjectiles(g_game.currentRoom->gx, g_game.currentRoom->gy, sync.get("projectiles"));
    };

    g_net.onRoomSync = [](const Net::Json& sync, const std::string&) {
        int gx = static_cast<int>(sync.get("gx").asInt(-1));
        int gy = static_cast<int>(sync.get("gy").asInt(-1));
        if (gx < 0 || gx >= 6 || gy < 0 || gy >= 6) return;
        RoomData& r = g_game.floor.rooms[gy][gx];
        if (!r.exists) return;
        bool inRoom = (g_game.currentRoom == &r);
        if (inRoom && isRoomAuthority()) return;

        bool prevLocked = r.doorsLocked;
        bool prevBoss = r.bossDefeated;
        r.cleared = sync.get("cleared").asBool(r.cleared);
        r.doorsLocked = (g_game.levelIndex == 6 && r.type == RoomType::Boss) ? true : sync.get("doorsLocked").asBool(r.doorsLocked);
        if (sync.has("bossDefeated")) r.bossDefeated = sync.get("bossDefeated").asBool(r.bossDefeated);
        applyAnvilDoorSync();

        // Keep the room's stored enemies current wherever this player is, so a teammate leaving or dying keeps them
        noteRemoteEnemies(r, sync.get("enemies"));
        std::set<std::string> syncedIds;
        for (const auto& es : sync.get("enemies").items()) {
            std::string uid = es.get("uid").asString("");
            syncedIds.insert(uid);
            for (auto& re : r.enemies) {
                if (re.uid != uid) continue;
                re.x = static_cast<float>(es.get("x").asNumber(re.x));
                re.y = static_cast<float>(es.get("y").asNumber(re.y));
                re.hp = static_cast<float>(es.get("hp").asNumber(re.hp));
                re.alive = es.get("alive").asBool(re.alive);
            }
        }
        for (auto& re : r.enemies) {
            if (re.alive && !syncedIds.count(re.uid)) { re.alive = false; re.hp = 0.0f; }
        }

        if (inRoom) {
            std::set<std::string> aliveIds;
            for (const auto& es : sync.get("enemies").items()) {
                std::string uid = es.get("uid").asString("");
                aliveIds.insert(uid);
                bool known = false;
                for (auto& ae : g_game.enemies) {
                    if (ae.uid == uid) {
                        known = true;
                        float nhp = static_cast<float>(es.get("hp").asNumber(ae.hp));
                        if (ae.syncedHp >= 0.0f && nhp < ae.syncedHp && ae.lastLocalHitAgoMs > 600.0f) {
                            ae.hitFlashMs = 120.0f;
                            g_audio.playSfx(SfxId::Hit);
                            spawnParticles(ae.x, ae.y, 0xf49ac1, 4);
                        }
                        ae.syncedHp = nhp;
                        ae.hp = nhp;
                        ae.targetX = static_cast<float>(es.get("x").asNumber(ae.x));
                        ae.targetY = static_cast<float>(es.get("y").asNumber(ae.y));
                        ae.targetVx = static_cast<float>(es.get("vx").asNumber(0.0));
                        ae.targetVy = static_cast<float>(es.get("vy").asNumber(0.0));
                        ae.netTint = static_cast<uint32_t>(es.get("tn").asInt(0));
                        // Statuses only ever extend: a peer that did not apply the effect still shows it while the applier saw it
                        ae.slowedMs = std::max(ae.slowedMs, static_cast<float>(es.get("slowedMs").asNumber(0.0)));
                        ae.burningMs = std::max(ae.burningMs, static_cast<float>(es.get("burningMs").asNumber(0.0)));
                        ae.frostSlowMs = std::max(ae.frostSlowMs, static_cast<float>(es.get("frostSlowMs").asNumber(0.0)));
                        ae.windSlowMs = std::max(ae.windSlowMs, static_cast<float>(es.get("windSlowMs").asNumber(0.0)));
                        if (!ae.isBoss) {
                            float fz = static_cast<float>(es.get("frozenMs").asNumber(0.0));
                            if (fz > ae.frozenMs) { ae.frozenMs = fz; ae.iceHits = 0; }
                            ae.bubbledMs = std::max(ae.bubbledMs, static_cast<float>(es.get("bubbledMs").asNumber(0.0)));
                            ae.timeFrozenMs = std::max(ae.timeFrozenMs, static_cast<float>(es.get("timeFrozenMs").asNumber(0.0)));
                        }
                        break;
                    }
                }
                if (!known && es.get("alive").asBool(true)) {
                    for (const auto& re : r.enemies) {
                        if (re.uid != uid) continue;
                        float nhp = static_cast<float>(es.get("hp").asNumber(re.hp));
                        if (nhp <= 0.0f) break;
                        spawnEnemyEntity(re.uid, re.defId, static_cast<float>(es.get("x").asNumber(re.x)),
                                         static_cast<float>(es.get("y").asNumber(re.y)), nhp, re.maxHp, re.isElite, false);
                        break;
                    }
                }
            }
            for (auto& ae : g_game.enemies) {
                if (ae.alive && (!aliveIds.count(ae.uid) || ae.hp <= 0.0f || r.cleared || (ae.isBoss && r.bossDefeated))) {
                    ae.alive = false;
                    spawnParticles(ae.x, ae.y, 0xffe066, 6);
                }
            }

            applySyncedEnemyProjectiles(gx, gy, sync.get("projectiles"));

            if (sync.has("fx")) applyNetBossFx(sync.get("fx"));
            if (prevLocked && !r.doorsLocked) g_audio.playSfx(SfxId::Unlock);
            if (r.type == RoomType::Boss && r.bossDefeated) {
                if (!prevBoss) g_audio.playSfx(SfxId::BossDead);
                g_audio.stopBossLaughLoop();
                g_audio.setMusicTrack(normalMusicTrack());
            }
        }
    };
}

} // namespace

// Stores the live enemies in the current room, so they are the same when it is entered again
void saveRoomEnemies() {
    if (!g_game.currentRoom) return;
    RoomData& r = *g_game.currentRoom;
    for (const auto& ae : g_game.enemies) {
        if (ae.uid == "boss") {
            if (ae.alive && ae.hp > 0.0f) { r.bossHp = ae.hp; r.bossX = ae.x; r.bossY = ae.y; }
            continue;
        }
        for (auto& re : r.enemies) {
            if (re.uid == ae.uid) {
                re.x = ae.x; re.y = ae.y; re.hp = ae.hp; re.alive = ae.alive && ae.hp > 0.0f;
            }
        }
    }
}

// The reinforced door of the floor's anvil room opens for good once the floor boss is defeated.
// Returns true if a door was opened by this call.
bool syncAnvilDoors() {
    if (g_game.levelIndex == 6 || !g_game.floor.rooms[2][5].exists || !g_game.floor.rooms[2][5].bossDefeated) return false;
    bool opened = false;
    for (auto& row : g_game.floor.rooms) {
        for (auto& r : row) {
            if (!r.exists || !(r.anvilWall || r.type == RoomType::Anvil) || r.secretRevealed) continue;
            r.secretRevealed = true;
            opened = true;
        }
    }
    return opened;
}

bool isRoomAuthority() {
    if (g_net.mode == Net::Mode::Solo) return true;
    if (g_game.curPlayer().downed) return false;
    if (g_net.mode == Net::Mode::Host) return true;
    int gx = g_game.currentRoom->gx, gy = g_game.currentRoom->gy;
    for (const auto& lp : g_net.players) {
        if (lp.isHost) {
            auto it = g_game.remotePlayers.find(lp.peerId);
            if (it != g_game.remotePlayers.end() && !it->second.snap.downed &&
                it->second.snap.gx == gx && it->second.snap.gy == gy) {
                return false;
            }
        }
    }
    const Net::LobbyPlayer* me = g_net.self();
    int64_t myJ = me ? me->joinedAt : INT64_MAX;
    std::string best = g_net.localPeerId;
    int64_t bestJ = myJ;
    for (const auto& kv : g_game.remotePlayers) {
        if (kv.second.snap.downed || kv.second.snap.gx != gx || kv.second.snap.gy != gy) continue;
        const auto* lp = g_net.findPlayer(kv.first);
        if (!lp) continue;
        if (lp->joinedAt < bestJ || (lp->joinedAt == bestJ && kv.first < best)) {
            bestJ = lp->joinedAt;
            best = kv.first;
        }
    }
    return best == g_net.localPeerId;
}

void triggerCameraShake(float ms, float intensityPx) {
    if (!g_save.settings().screenShake) return;
    g_game.shakeMs = std::max(g_game.shakeMs, ms);
    g_game.shakeIntensity = std::max(g_game.shakeIntensity, intensityPx);
}

void cycleSpectateTarget(int dir) {
    std::vector<std::string> targets;
    for (const auto& kv : g_game.remotePlayers) targets.push_back(kv.first);
    if (targets.empty()) return;
    auto it = std::find(targets.begin(), targets.end(), g_game.spectateTargetId);
    int idx = (it == targets.end()) ? 0 : static_cast<int>(it - targets.begin());
    int n = static_cast<int>(targets.size());
    idx = ((idx + dir) % n + n) % n;
    g_game.spectateTargetId = targets[idx];
}

void showToast(const std::string& msg, uint32_t color) {
    if (g_save.settings().hideEnvironmentText) return;
    g_game.toastMsg = msg;
    g_game.toastColor = color;
    g_game.toastMs = 2600.0f;
}

void spawnParticles(float x, float y, uint32_t color, int count) {
    int n = g_save.settings().particlesReduced ? std::max(1, count / 2) : count;
    for (int i = 0; i < n; ++i) {
        TransientFx fx;
        fx.kind = TransientFx::Kind::Particle;
        fx.x = x; fx.y = y;
        float a = static_cast<float>(std::rand() % 628) * 0.01f;
        float dist = static_cast<float>(10 + (std::rand() % 16));
        fx.vx = (std::cos(a) * dist) / 0.28f;
        fx.vy = (std::sin(a) * dist) / 0.28f;
        fx.color = color;
        fx.texKey = (i % 2 == 0) ? "particle_star" : "particle_spark";
        fx.lifeMs = 280.0f;
        fx.maxLifeMs = 280.0f;
        g_game.fxList.push_back(fx);
    }
}

void spawnFireParticles(float x, float y, int count, bool acid) {
    static const uint32_t fireCols[4] = { 0xff4500, 0xff6b35, 0xff9f1c, 0xffe066 };
    static const uint32_t acidCols[4] = { 0x65a30d, 0x84cc16, 0xa6ff4d, 0xd9f99d };
    const uint32_t* cols = acid ? acidCols : fireCols;
    int n = g_save.settings().particlesReduced ? std::max(1, count / 2) : count;
    for (int i = 0; i < n; ++i) {
        TransientFx fx;
        fx.kind = TransientFx::Kind::Particle;
        fx.x = x + static_cast<float>((std::rand() % 11) - 5);
        fx.y = y + static_cast<float>((std::rand() % 9) - 4);
        fx.vx = static_cast<float>((std::rand() % 9) - 4) / 0.3f;
        fx.vy = -static_cast<float>(10 + (std::rand() % 8)) / 0.3f;
        fx.s1 = 0.35f;
        fx.color = cols[std::rand() % 4];
        fx.texKey = (i % 2 == 0) ? "particle_spark" : "particle_star";
        fx.lifeMs = 300.0f;
        fx.maxLifeMs = 300.0f;
        g_game.fxList.push_back(fx);
    }
}

bool isPointSolid(float x, float y, bool includeDoors) {
    float maxX = static_cast<float>(g_game.roomWidthPx) - 16.0f;
    float maxY = static_cast<float>(g_game.roomHeightPx) - 16.0f;
    if (x < 16.0f || x > maxX || y < 16.0f || y > maxY) {
        if (!includeDoors) {
            for (const auto& d : g_game.doorZones) {
                if (std::fabs(x - d.x) <= d.w * 0.5f && std::fabs(y - d.y) <= d.h * 0.5f) return false;
            }
        }
        return true;
    }
    for (const auto& t : g_game.solidWallTiles) {
        float wx = t.first * 16.0f + 8.0f, wy = t.second * 16.0f + 8.0f;
        if (std::fabs(x - wx) < 8.0f && std::fabs(y - wy) < 8.0f) return true;
    }
    if (g_game.currentRoom) {
        for (const auto& pil : g_game.currentRoom->pillars) {
            float px = pil.tx * 16.0f + 16.0f, py = pil.ty * 16.0f + 16.0f;
            if (std::fabs(x - px) < 14.0f && std::fabs(y - py) < 14.0f) return true;
        }
        for (const auto& blk : g_game.currentRoom->puzzleBlocks) {
            float bx = blk.tx * 16.0f + 8.0f, by = blk.ty * 16.0f + 8.0f;
            if (std::fabs(x - bx) < 7.0f && std::fabs(y - by) < 7.0f) return true;
        }
    }
    for (const auto& c : g_game.crates) {
        if (c.alive && std::fabs(x - c.x) < 8.0f && std::fabs(y - c.y) < 8.0f) return true;
    }
    if (includeDoors) {
        for (const auto& d : g_game.doorZones) {
            bool closed = g_game.currentRoom->doorsLocked || (d.isBossGate && !areAllLevel7ChambersCleared());
            if (closed && std::fabs(x - d.x) <= d.w * 0.5f && std::fabs(y - d.y) <= d.h * 0.5f) return true;
        }
    }
    return false;
}

// isPointSolid minus crates: these weapon rays pass through crates and only stop at walls, pillars, blocks and room bounds
bool isWallSolid(float x, float y) {
    if (!isPointSolid(x, y, false)) return false;
    bool nearCrate = false;
    for (const auto& c : g_game.crates)
        if (c.alive && std::fabs(x - c.x) < 8.0f && std::fabs(y - c.y) < 8.0f) { nearCrate = true; break; }
    if (!nearCrate) return true;
    std::vector<size_t> hidden;
    for (size_t i = 0; i < g_game.crates.size(); ++i)
        if (g_game.crates[i].alive) { g_game.crates[i].alive = false; hidden.push_back(i); }
    const bool solid = isPointSolid(x, y, false);
    for (size_t i : hidden) g_game.crates[i].alive = true;
    return solid;
}

void resolveCircleWalls(float& x, float& y, float r, bool includeDoors) {
    auto pushOutBox = [&](float bx, float by, float hw, float hh) {
        float cx = std::max(bx - hw, std::min(x, bx + hw));
        float cy = std::max(by - hh, std::min(y, by + hh));
        float dx = x - cx, dy = y - cy;
        float d2 = dx * dx + dy * dy;
        if (d2 < r * r) {
            float d = std::sqrt(d2);
            if (d > 0.0001f) {
                x += (dx / d) * (r - d);
                y += (dy / d) * (r - d);
            } else {
                // Centre ended up inside the box (large frame step): leave through the nearest side
                float toL = x - (bx - hw), toR = (bx + hw) - x, toT = y - (by - hh), toB = (by + hh) - y;
                float m = std::min(std::min(toL, toR), std::min(toT, toB));
                if (m == toL) x = bx - hw - r;
                else if (m == toR) x = bx + hw + r;
                else if (m == toT) y = by - hh - r;
                else y = by + hh + r;
            }
        }
    };
    for (const auto& t : g_game.solidWallTiles) {
        pushOutBox(t.first * 16.0f + 8.0f, t.second * 16.0f + 8.0f, 8.0f, 8.0f);
    }
    if (g_game.currentRoom) {
        for (const auto& pil : g_game.currentRoom->pillars) {
            pushOutBox(pil.tx * 16.0f + 16.0f, pil.ty * 16.0f + 16.0f, 14.0f, 14.0f);
        }
        for (const auto& blk : g_game.currentRoom->puzzleBlocks) {
            pushOutBox(blk.tx * 16.0f + 8.0f, blk.ty * 16.0f + 8.0f, 7.0f, 7.0f);
        }
    }
    for (const auto& c : g_game.crates) {
        if (c.alive) pushOutBox(c.x, c.y, 7.5f, 7.5f);
    }
    if (includeDoors) {
        for (const auto& d : g_game.doorZones) {
            bool closed = g_game.currentRoom->doorsLocked || (d.isBossGate && !areAllLevel7ChambersCleared());
            if (closed) pushOutBox(d.x, d.y, d.w * 0.5f, d.h * 0.5f);
        }
    }
    x = std::max(r, std::min(static_cast<float>(g_game.roomWidthPx) - r, x));
    y = std::max(r, std::min(static_cast<float>(g_game.roomHeightPx) - r, y));
}

void spawnRoomLoot(const std::string& uid, LootSpawnState::Kind kind, float x, float y,
                   const std::string& itemId, int amount, int uses, bool broadcast) {
    float cx = std::max(24.0f, std::min(static_cast<float>(g_game.roomWidthPx - 24), std::round(x)));
    float cy = std::max(24.0f, std::min(static_cast<float>(g_game.roomHeightPx - 24), std::round(y)));
    RoomData& r = *g_game.currentRoom;
    bool hasRoom = false;
    for (const auto& l : r.loot) if (l.uid == uid) { hasRoom = true; break; }
    if (!hasRoom) r.loot.push_back({ uid, kind, cx, cy, itemId, "", uses, amount, false });

    bool hasVis = false;
    for (const auto& l : g_game.loot) if (l.uid == uid) { hasVis = true; break; }
    if (!hasVis) g_game.loot.push_back({ uid, kind, cx, cy, itemId, "", uses, amount, false });

    if (broadcast && g_net.mode != Net::Mode::Solo) {
        Net::Json ev = Net::Json::object();
        ev.set("peerId", g_game.curPlayer().id);
        ev.set("gx", r.gx); ev.set("gy", r.gy);
        ev.set("kind", "drop");
        ev.set("targetId", uid);
        const char* lk = (kind == LootSpawnState::Kind::Shard) ? "shard"
                       : (kind == LootSpawnState::Kind::Heart) ? "heart"
                       : (kind == LootSpawnState::Kind::Chest) ? "chest" : "item";
        ev.set("lootKind", lk);
        if (!itemId.empty()) ev.set("itemId", itemId);
        ev.set("amount", amount);
        if (uses > 0) ev.set("uses", uses);
        ev.set("x", cx); ev.set("y", cy);
        g_net.broadcastInteract(ev);
    }
}

// Boss fights on floors 1-6: every 7s a common item drops if (items on the floor + items held) < 4. Ends when the boss dies.
void updateBossSupplyDrops(float dt) {
    RoomData* room = g_game.currentRoom;
    bool bossAlive = false;
    for (const auto& e : g_game.enemies) if (e.isBoss && e.alive) { bossAlive = true; break; }
    if (!room || room->type != RoomType::Boss || g_game.levelIndex > 5 || room->bossDefeated || !bossAlive || g_game.isTutorial) {
        g_game.bossSupplyMs = 0.0f;
        return;
    }
    if (!isRoomAuthority()) return;
    g_game.bossSupplyMs += dt;
    if (g_game.bossSupplyMs < 7000.0f) return;
    g_game.bossSupplyMs -= 7000.0f;
    int total = 0;
    for (const auto& l : room->loot) if (!l.collected && l.kind == LootSpawnState::Kind::Item) ++total;
    auto countHeld = [](const std::array<InventoryItem, 3>& inv) {
        int n = 0;
        for (const auto& it : inv) if (it.valid) ++n;
        return n;
    };
    if (g_localCoopActive) {
        for (const auto& lp : g_game.localPlayers) total += countHeld(lp.state.inventory);
    } else {
        total += countHeld(g_game.curPlayer().inventory);
        for (const auto& kv : g_game.remotePlayers) total += countHeld(kv.second.snap.inventory);
    }
    if (total >= 4) return;
    SeededRandom rng(static_cast<uint32_t>(g_game.elapsedMs) ^ static_cast<uint32_t>(std::rand()));
    float x = 40.0f + static_cast<float>(std::rand() % 97);
    float y = 40.0f + static_cast<float>(std::rand() % 97);
    char uid[96];
    std::snprintf(uid, sizeof(uid), "boss_sup_%s_%d_%d", g_net.localPeerId.c_str(), g_game.projSeq++, std::rand() % 9999);
    spawnRoomLoot(uid, LootSpawnState::Kind::Item, x, y, Inventory::rollBossSupplyItemId(rng));
    g_audio.playSfx(SfxId::Pickup);
}

void smashCrate(ActiveCrate& c) {
    if (!c.alive) return;
    c.alive = false;
    if (std::find(g_game.currentRoom->brokenCrates.begin(), g_game.currentRoom->brokenCrates.end(), c.key) ==
        g_game.currentRoom->brokenCrates.end()) {
        g_game.currentRoom->brokenCrates.push_back(c.key);
    }
    if (g_net.mode != Net::Mode::Solo) {
        Net::Json ev = Net::Json::object();
        ev.set("peerId", g_game.curPlayer().id);
        ev.set("gx", g_game.currentRoom->gx); ev.set("gy", g_game.currentRoom->gy);
        ev.set("kind", "crate"); ev.set("targetId", c.key);
        g_net.broadcastInteract(ev);
    }
    spawnParticles(c.x, c.y, 0xb08968, 5);
    bool hasCrown = (Inventory::hasArtifact(g_game.curPlayer().inventory, "moth_crown") != -1);
    // The tutorial teaches crate smashing for shards, so it keeps the old 40% drop chance.
    bool dropShard = g_game.isTutorial ? ((std::rand() % 100) < 40) : ((std::rand() % (100 * Inventory::SHARD_YIELD_DIVISOR)) < 40);
    if (hasCrown && (std::rand() % 100) < 25) {
        char uid[32]; std::snprintf(uid, sizeof(uid), "cr_ht_%d", g_game.projSeq++);
        spawnRoomLoot(uid, LootSpawnState::Kind::Heart, c.x, c.y);
    } else if (dropShard) {
        char uid[32]; std::snprintf(uid, sizeof(uid), "cr_%d", g_game.projSeq++);
        spawnRoomLoot(uid, LootSpawnState::Kind::Shard, c.x, c.y, "", 1);
    }
}

void destroyCrateByKey(const std::string& key, bool particles) {
    for (auto& c : g_game.crates) {
        if (c.alive && c.key == key) {
            c.alive = false;
            if (particles) spawnParticles(c.x, c.y, 0xb08968, 5);
        }
    }
}

void solvePuzzle(const std::string& msg) {
    RoomData& r = *g_game.currentRoom;
    if (r.puzzleSolved) return;
    broadcastPuzzle(r, "solved", 0);
    markPuzzleSolved(r, msg);
}

void updateMirrorBeam(bool checkSolve) {
    RoomData& r = *g_game.currentRoom;
    g_game.mirrorBeamPts.clear();
    g_game.mirrorBeamLit = false;
    if (!r.hasBeam) return;

    int tx = r.beamEmitterTx, ty = r.beamEmitterTy;
    int dx = 0, dy = 0;
    if (r.beamEmitterDir == Direction::North) dy = -1;
    else if (r.beamEmitterDir == Direction::South) dy = 1;
    else if (r.beamEmitterDir == Direction::East) dx = 1;
    else dx = -1;

    g_game.mirrorBeamPts.emplace_back(tx * 16.0f + 8.0f, ty * 16.0f + 8.0f);
    for (int step = 0; step < 64; ++step) {
        tx += dx; ty += dy;
        if (tx <= 0 || tx >= 10 || ty <= 0 || ty >= 10) {
            g_game.mirrorBeamPts.emplace_back(tx * 16.0f + 8.0f - dx * 6.0f, ty * 16.0f + 8.0f - dy * 6.0f);
            break;
        }
        bool hitObs = (tx == r.beamEmitterTx && ty == r.beamEmitterTy);
        for (const auto& o : r.puzzleObstacles) if (o.first == tx && o.second == ty) hitObs = true;
        if (hitObs) {
            g_game.mirrorBeamPts.emplace_back(tx * 16.0f + 8.0f - dx * 6.0f, ty * 16.0f + 8.0f - dy * 6.0f);
            break;
        }
        g_game.mirrorBeamPts.emplace_back(tx * 16.0f + 8.0f, ty * 16.0f + 8.0f);
        if (tx == r.beamTargetTx && ty == r.beamTargetTy) {
            g_game.mirrorBeamLit = true;
            break;
        }
        for (const auto& m : r.puzzleMirrors) {
            if (m.tx == tx && m.ty == ty) {
                int ndx = m.backslash ? dy : -dy;
                int ndy = m.backslash ? dx : -dx;
                dx = ndx; dy = ndy;
                break;
            }
        }
    }
    if (g_game.mirrorBeamLit && checkSolve && !r.puzzleSolved) {
        solvePuzzle("Beam aligned! Puzzle solved!");
    }
}

void resetPuzzleBlocks(bool playSound) {
    RoomData& r = *g_game.currentRoom;
    for (auto& b : r.puzzleBlocks) { b.tx = b.initialTx; b.ty = b.initialTy; }
    if (playSound) {
        g_audio.playSfx(SfxId::Pickup);
        showToast("Blocks reset!", 0xff75c3);
    }
}

void onRoomCleared() {
    RoomData& r = *g_game.currentRoom;
    r.cleared = true;
    r.doorsLocked = (g_game.levelIndex == 6 && r.type == RoomType::Boss);
    g_audio.playSfx(SfxId::Unlock);
    if (g_game.isTutorial && r.tutorialExitDoor) {
        g_save.settings().tutorialCompleted = true;
        g_save.save();
        showToast(g_game.tutorialReturnToMenu ? "Tutorial Complete! Enter East Door for Menu!"
                                              : "Tutorial Complete! Enter East Door for Level 1!", 0xffe066);
    }
    for (auto& lp : g_game.localPlayers) {
        int acorn = Inventory::hasArtifact(lp.state.inventory, "lucky_acorn");
        if (acorn != -1) {
            int acornShards = Inventory::scaleShardAmount(3);
            lp.state.shards += acornShards;
            g_game.totalShardsCollected += acornShards;
            Inventory::consumeUse(lp.state.inventory, acorn, 1);
            showToast("Lucky Acorn: +" + std::to_string(acornShards) + " Shard" + (acornShards == 1 ? "!" : "s!"), 0xffe066);
        }
        int crown = Inventory::hasArtifact(lp.state.inventory, "moth_crown");
        if (crown != -1) Inventory::consumeUse(lp.state.inventory, crown, 1);
    }
}

void triggerGameOver(bool victory) {
    g_audio.stopAllGameplayLoops();
    g_audio.stopBossLaughLoop();
    g_game.timeWarpMs = 0.0f; g_game.timeWarpFade = 0.0f; g_game.timeWarpClockMs = 0.0f; g_game.visualMs = 0.0f;
    GameOverParams p;
    p.victory = victory;
    p.levelReached = g_game.levelIndex + 1;
    p.shardsCollected = g_game.totalShardsCollected;
    p.enemiesDefeated = g_game.totalEnemiesDefeated;
    g_scenes.goGameOver(p);
}

bool anyTeammateStanding() {
    for (const auto& lp : g_net.players) {
        if (lp.peerId == g_net.localPeerId) continue;
        auto it = g_game.remotePlayers.find(lp.peerId);
        if (it == g_game.remotePlayers.end() || !it->second.snap.downed) return true;
    }
    return false;
}

// Downed players aren't waited for
static bool livingPlayersIn(int gx, int gy) {
    const auto& self = g_game.curPlayer();
    if (!self.downed && (self.gx != gx || self.gy != gy)) return false;
    for (const auto& kv : g_game.remotePlayers) {
        const auto& p = kv.second.snap;
        if (!p.downed && (p.gx != gx || p.gy != gy)) return false;
    }
    return true;
}

void tryAdvanceLevel(bool forceSkip) {
    if (g_game.transitioningLevel) return;
    if (g_net.mode != Net::Mode::Solo && !forceSkip) {
        const int gx = g_game.currentRoom->gx, gy = g_game.currentRoom->gy;
        if (!livingPlayersIn(gx, gy)) {
            showToast("Waiting for teammates in Boss Room!", 0xffe066);
            return;
        }
        // Anyone alive can take the portal; the host is the one that changes the floor
        if (g_net.mode == Net::Mode::Client) {
            Net::Json ev = Net::Json::object();
            ev.set("peerId", g_game.curPlayer().id);
            ev.set("gx", gx); ev.set("gy", gy);
            ev.set("kind", "portal");
            g_net.broadcastInteract(ev);
            return;
        }
    }

    g_game.transitioningLevel = true;
    g_audio.playSfx(SfxId::Unlock);

    int clearedNow = 0;
    for (int y = 0; y < 6; ++y) {
        for (int x = 0; x < 6; ++x) {
            const auto& r = g_game.floor.rooms[y][x];
            if (!r.exists) continue;
            if (!r.visited || !r.cleared) { g_game.skippedARoom = true; continue; }
            if ((r.type == RoomType::Puzzle || r.type == RoomType::Secret) && !r.puzzleSolved) { g_game.skippedARoom = true; continue; }
            if (r.type == RoomType::Boss && !r.bossDefeated) { g_game.skippedARoom = true; continue; }
            clearedNow++;
        }
    }

    if (g_game.levelIndex >= 6) {
        if (g_net.mode == Net::Mode::Host) {
            Net::Json ev = Net::Json::object();
            ev.set("peerId", g_game.curPlayer().id);
            ev.set("gx", g_game.currentRoom->gx); ev.set("gy", g_game.currentRoom->gy);
            ev.set("kind", "game_over"); ev.set("itemId", "credits");
            g_net.broadcastInteract(ev);
        }
        g_scenes.goCredits();
        return;
    }

    int nextLevel = g_game.levelIndex + 1;
    uint32_t nextSeed = getSeedForDate(g_game.runDateNum, nextLevel);
    if (g_net.mode == Net::Mode::Host) g_net.broadcastStart(nextSeed, nextLevel);

    GameStartParams gp;
    gp.levelIndex = nextLevel;
    gp.floorSeed = nextSeed;
    gp.resetRun = false;
    gp.hasCarryPlayer = true;
    gp.carryPlayer = g_game.localPlayers[0].state;
    for (const auto& lp : g_game.localPlayers) gp.carryLocalPlayers.push_back(lp.state);
    gp.carrySkeletons = collectCarriedSkeletons();
    gp.carryRunStartMs = g_game.runStartMs;
    gp.carryRunDateNum = g_game.runDateNum;
    gp.boughtAnything = g_game.boughtAnything;
    gp.revivedAnyone = g_game.revivedAnyone;
    gp.hurtAnyEnemy = g_game.hurtAnyEnemy;
    gp.healedAtAll = g_game.healedAtAll;
    gp.skippedARoom = g_game.skippedARoom;
    gp.carryUsedCheats = g_game.usedCheatsInRun;
    gp.carryRoomsCleared = g_game.previousFloorsRoomsCleared + clearedNow;
    g_scenes.goGame(gp);
}

static bool g_pendingInitialSpawn = false;

// First room of a floor: 1 player centred, 2+ above/below then left/right
static void initialSpawnOffset(int slot, int count, float& dx, float& dy) {
    static const float offsets[4][2] = { {0, -10}, {0, 10}, {-10, 0}, {10, 0} };
    dx = dy = 0.0f;
    if (count <= 1) return;
    const int s = std::max(0, std::min(slot, 3));
    dx = offsets[s][0]; dy = offsets[s][1];
}

void loadRoom(int gx, int gy, float spawnX, float spawnY, bool isSpectating) {
    const bool isInitialSpawn = g_pendingInitialSpawn;
    g_pendingInitialSpawn = false;
    if (isRoomAuthority()) saveRoomEnemies();

    g_game.solidWallTiles.clear();
    g_game.crates.clear();
    g_game.doorZones.clear();
    g_game.enemies.clear();
    g_game.projectiles.clear();
    g_game.hazards.clear();
    g_game.spikes.clear();
    g_game.loot.clear();
    g_game.fireflies.clear();
    g_game.slimeSplatters.clear();
    g_game.cometNodes.clear();
    g_game.prismBeams.clear();
    g_game.fxList.clear();
    clearRoomScriptFx();
    clearBossFxState();

    RoomData& room = g_game.floor.rooms[gy][gx];
    g_game.currentRoom = &room;
    const bool firstVisit = !room.visited;
    room.visited = true;
    // A hidden room someone walks into shows on everyone's map
    if (firstVisit && room.type == RoomType::Secret && !isSpectating) broadcastSecret(room, "found");

    g_game.roomEntryGraceMs = ROOM_ENTRY_GRACE_MS;
    for (auto& lp : g_game.localPlayers) lp.invulnMs = std::max(lp.invulnMs, ROOM_ENTRY_GRACE_MS);

    int wTiles = room.widthTiles;
    int hTiles = room.heightTiles;
    g_game.roomWidthPx = wTiles * 16;
    g_game.roomHeightPx = hTiles * 16;

    // Update Wandering Eye secret room reveal
    for (const auto& lp : g_game.localPlayers) {
        if (Inventory::hasArtifact(lp.state.inventory, "wandering_eye") != -1) {
            for (int ry = 0; ry < 6; ++ry) {
                for (int rx = 0; rx < 6; ++rx) {
                    RoomData& sr = g_game.floor.rooms[ry][rx];
                    if (sr.exists && sr.type == RoomType::Secret && !sr.secretRevealed) {
                        sr.secretRevealed = true;
                        broadcastSecret(sr, "wall");
                    }
                }
            }
        }
    }

    syncAnvilDoors();

    // Position players
    if (g_localCoopActive) {
        static const float sp[4][2] = { {-6,-4}, {6,-4}, {-6,4}, {6,4} };
        for (size_t i = 0; i < g_game.localPlayers.size(); ++i) {
            auto& lp = g_game.localPlayers[i];
            if (lp.state.downed) continue;
            float ox = (g_game.localPlayers.size() > 1) ? sp[i % 4][0] : 0.0f;
            float oy = (g_game.localPlayers.size() > 1) ? sp[i % 4][1] : 0.0f;
            if (isInitialSpawn) initialSpawnOffset(static_cast<int>(i), static_cast<int>(g_game.localPlayers.size()), ox, oy);
            lp.state.gx = gx; lp.state.gy = gy;
            lp.state.x = std::max(22.0f, std::min(static_cast<float>(g_game.roomWidthPx - 22), spawnX + ox));
            lp.state.y = std::max(22.0f, std::min(static_cast<float>(g_game.roomHeightPx - 22), spawnY + oy));
            lp.state.vx = lp.state.vy = 0.0f;
            lp.spikePinnedMs = 0.0f;
        }
    } else if (!isSpectating) {
        auto& ps = g_game.curPlayer();
        float ox = 0.0f, oy = 0.0f;
        if (isInitialSpawn && g_net.mode != Net::Mode::Solo) {
            std::vector<const Net::LobbyPlayer*> ordered;
            for (const auto& p : g_net.players) ordered.push_back(&p);
            std::sort(ordered.begin(), ordered.end(), [](const Net::LobbyPlayer* a, const Net::LobbyPlayer* b) {
                return a->joinedAt != b->joinedAt ? a->joinedAt < b->joinedAt : a->peerId < b->peerId;
            });
            int slot = 0;
            for (size_t i = 0; i < ordered.size(); ++i) if (ordered[i]->peerId == g_net.localPeerId) { slot = static_cast<int>(i); break; }
            initialSpawnOffset(slot, static_cast<int>(ordered.size()), ox, oy);
        }
        ps.gx = gx; ps.gy = gy;
        ps.x = spawnX + ox; ps.y = spawnY + oy;
        ps.vx = ps.vy = 0.0f;
    }

    // Reposition summoned skeletons & pet
    static const float skOff[4][2] = { {-12,-8},{12,-8},{-12,8},{12,8} };
    for (auto& sk : g_game.skeletons) {
        if (!sk.alive) continue;
        const auto& off = skOff[sk.formationIndex % 4];
        sk.x = std::max(24.0f, std::min(static_cast<float>(g_game.roomWidthPx - 24), spawnX + off[0]));
        sk.y = std::max(24.0f, std::min(static_cast<float>(g_game.roomHeightPx - 24), spawnY + off[1]));
    }
    if (g_game.playerPet.active) placePet(g_game.playerPet, spawnX, spawnY);

    g_game.doorCooldownMs = 350.0f;
    g_game.blockPushCooldownMs = 0.0f;
    g_game.simonPlaying = false;
    g_game.simonFlashRune = -1;
    g_game.plateHeldId.clear();

    // Build doors & solid wall tiles
    bool l7Open = (g_game.levelIndex == 6 && areAllLevel7ChambersCleared());
    auto isHallDoorOpen = [&](int tx, int ty, const HallwayDoor*& outHd) -> bool {
        for (const auto& hd : room.hallwayDoors) {
            if (hd.tx == tx && hd.ty == ty) {
                outHd = &hd;
                return !hd.isBossGate || l7Open;
            }
        }
        outHd = nullptr;
        return false;
    };

    auto isBorderOpen = [&](int tx, int ty) -> bool {
        const HallwayDoor* hd = nullptr;
        if (!room.hallwayDoors.empty()) return isHallDoorOpen(tx, ty, hd);
        if (room.isTestRoom) return (tx == 0 && ty == 16);
        const auto& c = room.connections;
        if (ty == 0 && tx == 5 && (c.north || (c.secretNorth && room.secretRevealed))) return true;
        if (ty == hTiles - 1 && tx == 5 && (c.south || (c.secretSouth && room.secretRevealed))) return true;
        if (tx == 0 && ty == 5 && (c.west || (c.secretWest && room.secretRevealed) || room.tutorialSkipDoor)) return true;
        if (tx == wTiles - 1 && ty == 5 && (c.east || (c.secretEast && room.secretRevealed) || room.tutorialExitDoor)) return true;
        return false;
    };

    for (int ty = 0; ty < hTiles; ++ty) {
        for (int tx = 0; tx < wTiles; ++tx) {
            bool isBorder = (tx == 0 || tx == wTiles - 1 || ty == 0 || ty == hTiles - 1);
            if (isBorder && !isBorderOpen(tx, ty)) {
                g_game.solidWallTiles.emplace_back(tx, ty);
            }
        }
    }

    const auto& tpl = Data::ROOM_TEMPLATES[room.templateId % 6];
    if (room.isTestRoom) {
        for (int ty = 1; ty < hTiles - 1; ++ty) {
            if (ty >= 14 && ty <= 18) continue;
            g_game.solidWallTiles.emplace_back(20, ty);
        }
        g_game.doorZones.push_back({ Direction::West, 8.0f, 16.0f * 16.0f + 8.0f, 16.0f, 18.0f, -1, -1, 88.0f, 88.0f, false, true, false, false });
        for (int tx : { 3, 4, 5 }) {
            char ck[16]; std::snprintf(ck, sizeof(ck), "%d,26", tx);
            if (std::find(room.brokenCrates.begin(), room.brokenCrates.end(), ck) == room.brokenCrates.end()) {
                g_game.crates.push_back({ ck, tx * 16.0f + 8.0f, 26.0f * 16.0f + 8.0f, true });
            }
        }
        static const int testLava[8][2] = {{25,11},{26,11},{25,12},{26,12},{25,20},{26,20},{25,21},{26,21}};
        for (const auto& t : testLava) g_game.hazards.push_back({ t[0]*16.0f+8.0f, t[1]*16.0f+8.0f, 8.0f, static_cast<float>(t[0]*0.7f+t[1]*1.1f) });
        static const int testSpk[4][2] = {{23,16},{29,16},{26,5},{26,27}};
        for (const auto& s : testSpk) g_game.spikes.push_back({ s[0]*16.0f+8.0f, s[1]*16.0f+8.0f, 0, 0.0f, false });
    } else if (!room.hallwayDoors.empty()) {
        for (const auto& hd : room.hallwayDoors) {
            if (hd.isBossGate && !l7Open) continue;
            bool isVert = (hd.dir == Direction::North || hd.dir == Direction::South);
            g_game.doorZones.push_back({
                hd.dir, hd.tx * 16.0f + 8.0f, hd.ty * 16.0f + 8.0f,
                isVert ? 18.0f : 16.0f, isVert ? 16.0f : 18.0f,
                hd.targetGx, hd.targetGy, hd.spawnX, hd.spawnY, hd.isBossGate, false, false, false
            });
        }
    } else {
        const auto& c = room.connections;
        if (c.north || (c.secretNorth && room.secretRevealed))
            g_game.doorZones.push_back({ Direction::North, 88.0f, 8.0f, 18.0f, 16.0f, gx, gy - 1, 88.0f, 148.0f });
        if (c.south || (c.secretSouth && room.secretRevealed))
            g_game.doorZones.push_back({ Direction::South, 88.0f, 168.0f, 18.0f, 16.0f, gx, gy + 1, 88.0f, 28.0f });
        if (c.west || (c.secretWest && room.secretRevealed))
            g_game.doorZones.push_back({ Direction::West, 8.0f, 88.0f, 16.0f, 18.0f, gx - 1, gy, 148.0f, 88.0f });
        else if (room.tutorialSkipDoor)
            g_game.doorZones.push_back({ Direction::West, 8.0f, 88.0f, 16.0f, 18.0f, -1, -1, 88.0f, 88.0f, false, false, false, true });
        if (c.east || (c.secretEast && room.secretRevealed))
            g_game.doorZones.push_back({ Direction::East, 168.0f, 88.0f, 16.0f, 18.0f, gx + 1, gy, 28.0f, 88.0f });
        else if (room.tutorialExitDoor)
            g_game.doorZones.push_back({ Direction::East, 168.0f, 88.0f, 16.0f, 18.0f, -1, -1, 88.0f, 88.0f, false, false, true, false });
    }

    // Room obstacles / crates / hazards / spikes
    if (!room.isTestRoom && !room.isTutorialRoom && room.type != RoomType::Start && room.type != RoomType::Boss &&
        (room.type != RoomType::Merchant || !room.enemies.empty()) && room.type != RoomType::Healing && room.type != RoomType::Puzzle &&
        room.type != RoomType::Maze && room.type != RoomType::Anvil && room.type != RoomType::Secret) {
        for (const auto& p : tpl.pillars) {
            float px = p.tx * 16.0f + 8.0f, py = p.ty * 16.0f + 8.0f;
            if (room.type == RoomType::Merchant && std::fabs(px - 88.0f) < 18.0f && std::fabs(py - 76.0f) < 18.0f) continue;
            g_game.solidWallTiles.emplace_back(p.tx, p.ty);
        }
        for (const auto& c : tpl.crates) {
            char ck[16]; std::snprintf(ck, sizeof(ck), "%d,%d", c.tx, c.ty);
            if (std::find(room.brokenCrates.begin(), room.brokenCrates.end(), ck) != room.brokenCrates.end()) continue;
            float cx = c.tx * 16.0f + 8.0f, cy = c.ty * 16.0f + 8.0f;
            if (room.type == RoomType::Merchant && std::fabs(cx - 88.0f) < 18.0f && std::fabs(cy - 76.0f) < 18.0f) continue;
            g_game.crates.push_back({ ck, cx, cy, true });
        }
    }

    if ((room.type == RoomType::Puzzle || room.type == RoomType::Secret || room.type == RoomType::Maze)) {
        for (const auto& o : room.puzzleObstacles) g_game.solidWallTiles.push_back(o);
        if (room.hasBeam) updateMirrorBeam(false);
    }

    if (room.type == RoomType::Hazard && !room.isTutorialRoom) {
        for (const auto& h : tpl.hazards) {
            g_game.hazards.push_back({ h.tx * 16.0f + 8.0f, h.ty * 16.0f + 8.0f, 8.0f, h.tx * 0.7f + h.ty * 1.1f });
        }
    }
    if ((room.type == RoomType::Hazard || room.type == RoomType::Combat) && !room.isTutorialRoom) {
        for (const auto& s : tpl.spikes) {
            g_game.spikes.push_back({ s.tx * 16.0f + 8.0f, s.ty * 16.0f + 8.0f, 0, 0.0f, false });
        }
    }

    // Tutorial room extras
    if (room.isTutorialRoom) {
        if (room.tutorialStep == 3) {
            for (int ty = 1; ty <= 9; ++ty) {
                g_game.hazards.push_back({ 6 * 16.0f + 8.0f, ty * 16.0f + 8.0f, 8.0f, ty * 0.7f });
                g_game.hazards.push_back({ 7 * 16.0f + 8.0f, ty * 16.0f + 8.0f, 8.0f, ty * 1.1f });
            }
        } else if (room.tutorialStep == 4) {
            for (int ty : {3, 7}) {
                char ck[16]; std::snprintf(ck, sizeof(ck), "4,%d", ty);
                if (std::find(room.brokenCrates.begin(), room.brokenCrates.end(), ck) == room.brokenCrates.end()) {
                    g_game.crates.push_back({ ck, 4 * 16.0f + 8.0f, ty * 16.0f + 8.0f, true });
                }
            }
            g_game.spikes.push_back({ 7 * 16.0f + 8.0f, 4 * 16.0f + 8.0f, 0, 0.0f, false });
            g_game.spikes.push_back({ 7 * 16.0f + 8.0f, 6 * 16.0f + 8.0f, 0, 0.0f, false });
            g_game.hazards.push_back({ 7 * 16.0f + 8.0f, 2 * 16.0f + 8.0f, 8.0f, 0.0f });
            g_game.hazards.push_back({ 7 * 16.0f + 8.0f, 8 * 16.0f + 8.0f, 8.0f, 1.2f });
        } else if (room.tutorialStep == 5) {
            g_game.solidWallTiles.emplace_back(4, 3);
            g_game.solidWallTiles.emplace_back(4, 7);
        } else if (room.tutorialStep == 7 && !room.secretRevealed) {
            bool hasBomb = false;
            for (const auto& it : g_game.curPlayer().inventory) if (it.valid && it.id == "star_bomb") hasBomb = true;
            for (const auto& l : room.loot) if (!l.collected && l.itemId == "star_bomb") hasBomb = true;
            if (!hasBomb) {
                char uid[32]; std::snprintf(uid, sizeof(uid), "tut_bomb_%d", g_game.projSeq++);
                spawnRoomLoot(uid, LootSpawnState::Kind::Item, 88.0f, 88.0f, "star_bomb");
            }
        } else if (room.tutorialStep == 8) {
            g_game.solidWallTiles.emplace_back(4, 4);
            g_game.solidWallTiles.emplace_back(4, 6);
        }
    }

    // Fireflies
    int ffCount = (wTiles > 11 || hTiles > 11) ? 18 : 6;
    for (int i = 0; i < ffCount; ++i) {
        g_game.fireflies.push_back({
            static_cast<float>(24 + (std::rand() % std::max(8, g_game.roomWidthPx - 48))),
            static_cast<float>(24 + (std::rand() % std::max(8, g_game.roomHeightPx - 48))),
            static_cast<float>(std::rand() % 21) - 10.0f,
            static_cast<float>(std::rand() % 21) - 10.0f,
            static_cast<float>(std::rand() % 600) * 0.01f
        });
    }

    // Level 7 Hallway toast
    if (g_game.levelIndex == 6 && gx == 0 && gy == 1) {
        int cl = countClearedLevel7Chambers();
        if (cl < 8) {
            char tb[48]; std::snprintf(tb, sizeof(tb), "Sealed Chambers Cleared: %d / 8", cl);
            showToast(tb, 0xff8c1a);
        } else if (!g_game.l7BossGateToastShown) {
            g_game.l7BossGateToastShown = true;
            g_audio.playSfx(SfxId::Unlock);
            showToast("The sealed gate at the end of the hall opens...", 0xffe066);
        }
    }

    // Spawn enemies
    if (!room.cleared && (room.type == RoomType::Combat || room.type == RoomType::Hazard ||
        room.type == RoomType::Elite || (room.type == RoomType::Merchant && !room.enemies.empty()))) {
        int aliveCount = 0;
        // No spawn-in for enemies a teammate has already fought
        bool spawnIn = firstVisit && !room.engaged;
        for (const auto& es : room.enemies) if (!es.alive || es.hp < es.maxHp) spawnIn = false;
        for (const auto& es : room.enemies) {
            if (!es.alive) continue;
            aliveCount++;
            spawnEnemyEntity(es.uid, es.defId, es.x, es.y, es.hp, es.maxHp, es.isElite, false, spawnIn);
        }
        if (aliveCount > 0) room.doorsLocked = true;
        else { room.cleared = true; room.doorsLocked = false; }
    }

    // Boss room
    if (room.type == RoomType::Boss) {
        if (g_game.levelIndex == 6) {
            // The final boss room seals permanently on entry, even after defeating the boss.
            room.doorsLocked = true;
        }
        if (!room.bossDefeated) {
            const bool fought = room.bossHp > 0.0f;
            if (g_game.levelIndex == 6 && !fought) {
                g_game.nyarSummonPending = true;
                g_game.nyarSummoning = false;
                g_audio.stopBossLaughLoop();
                g_audio.setMusicTrack(normalMusicTrack());
            } else {
                g_game.nyarSummonPending = false;
                g_game.nyarSummoning = false;
                room.doorsLocked = true;
                const auto& biome = Data::BIOMES[std::min(g_game.levelIndex, Data::BIOME_COUNT - 1)];
                const auto* bd = Data::findBoss(biome.bossId);
                if (bd) {
                    int pCount = (g_net.mode == Net::Mode::Solo) ? 1 : static_cast<int>(g_net.players.size());
                    float bhp = static_cast<float>(bd->hp) * (1.0f + std::max(0, pCount - 1) * 0.45f);
                    spawnEnemyEntity("boss", bd->id, fought ? room.bossX : 128.0f, fought ? room.bossY : 88.0f,
                                     fought ? std::min(room.bossHp, bhp) : bhp, bhp, false, true, firstVisit && !fought);
                    showToast(std::string(bd->name) + ": " + bd->subtitle, 0xff75c3);
                }
                if (g_game.levelIndex == 6) {
                    g_audio.setMusicTrack(MusicTrack::NyarBoss);
                    g_audio.startBossLaughLoop();
                } else {
                    g_audio.setMusicTrack(MusicTrack::Boss);
                }
            }
        } else {
            g_audio.stopBossLaughLoop();
            g_audio.setMusicTrack(normalMusicTrack());
        }
    } else {
        g_audio.stopBossLaughLoop();
        g_audio.setMusicTrack(normalMusicTrack());
    }

    // One swell per first-visit entry, only if something is actually spawning in (not tutorial dummies/Nyarlathotep)
    if (firstVisit) {
        for (const auto& e : g_game.enemies) {
            if (e.spawnInMs > 0.0f) { g_audio.playSfx(SfxId::EnemySpawn); break; }
        }
    }

    // Populate loot objects
    for (const auto& l : room.loot) {
        if (l.collected && l.kind != LootSpawnState::Kind::Chest) continue;
        g_game.loot.push_back({ l.uid, l.kind, l.x, l.y, l.itemId, l.bonusItemId, l.uses, l.amount, l.collected });
    }
}

void enterGame(const GameStartParams& params) {
    g_game = GameCtx{};
    g_game.levelIndex = params.levelIndex;
    g_game.runDateNum = params.carryRunDateNum ? params.carryRunDateNum : getDailyDateNum();
    g_game.floorSeed = params.floorSeed ? params.floorSeed : getSeedForDate(g_game.runDateNum, params.levelIndex);
    g_game.isTutorial = params.isTutorial;
    g_game.tutorialReturnToMenu = params.tutorialReturnToMenu;
    g_game.previousFloorsRoomsCleared = params.resetRun ? 0 : params.carryRoomsCleared;
    g_game.runStartMs = params.carryRunStartMs ? params.carryRunStartMs : 1;
    g_game.boughtAnything = params.boughtAnything;
    g_game.revivedAnyone = params.revivedAnyone;
    g_game.hurtAnyEnemy = params.hurtAnyEnemy;
    g_game.healedAtAll = params.healedAtAll;
    g_game.skippedARoom = params.skippedARoom;

    std::string pName =     sanitizeUsername(g_save.playerName);
    if (pName == "ADMIN") g_save.unlockAllJournal();
    g_game.isTestRoom = (pName == "TESTER") && params.resetRun && !params.exitedTestRoom;
    g_game.usedCheatsInRun = (!params.resetRun && params.carryUsedCheats) || (pName == "ADMIN" || pName == "TESTER") || g_game.isTestRoom;
    if (g_game.isTestRoom) g_game.isTutorial = false;

    int playerCount = g_localCoopActive ? std::max(1, static_cast<int>(g_localCoopPlayers.size()))
                                        : (g_net.mode == Net::Mode::Solo ? 1 : std::max(1, static_cast<int>(g_net.players.size())));

    g_game.floor = g_game.isTestRoom
        ? DungeonGenerator::generateTestFloor(g_game.floorSeed)
        : (g_game.isTutorial ? DungeonGenerator::generateTutorialFloor(g_game.floorSeed)
                             : DungeonGenerator::generateFloor(g_game.levelIndex, g_game.floorSeed, playerCount));
    initFloorWeather();

    int spawnGx = params.restoreReconnect ? params.carryPlayer.gx : 0;
    int spawnGy = params.restoreReconnect ? params.carryPlayer.gy : (g_game.levelIndex == 6 ? 1 : 2);
    float spawnX = params.restoreReconnect ? params.carryPlayer.x : (g_game.isTestRoom ? 168.0f : (g_game.levelIndex == 6 ? 64.0f : 88.0f));
    float spawnY = params.restoreReconnect ? params.carryPlayer.y : (g_game.isTestRoom ? 408.0f : (g_game.levelIndex == 6 ? 72.0f : 88.0f));

    auto makeStarterInv = [&](bool secret, bool tester) {
        std::array<InventoryItem, 3> inv;
        if (tester) return inv;
        if (secret) {
            inv[0] = Inventory::createItemInstance("shugorons_horn");
            inv[1] = Inventory::createItemInstance("black_staff");
            inv[2] = Inventory::createItemInstance("haunters_eye");
            g_save.discoverItem("shugorons_horn");
            g_save.discoverItem("black_staff");
            g_save.discoverItem("haunters_eye");
        } else {
            inv[0] = Inventory::createItemInstance("moonblade");
            inv[1] = Inventory::createItemInstance("heartdew_potion");
            g_save.discoverItem("moonblade");
            g_save.discoverItem("heartdew_potion");
        }
        return inv;
    };

    if (g_localCoopActive && !g_localCoopPlayers.empty()) {
        for (size_t i = 0; i < g_localCoopPlayers.size(); ++i) {
            const auto& cfg = g_localCoopPlayers[i];
            LocalPlayerActor act;
            act.slotIndex = static_cast<int>(i);
            act.scheme = cfg.scheme;
            act.deviceChannel = cfg.deviceChannel;
            if (!params.resetRun && i < params.carryLocalPlayers.size()) {
                act.state = params.carryLocalPlayers[i];
                if (!act.state.downed) {
                    act.state.gx = spawnGx; act.state.gy = spawnGy;
                    act.state.x = spawnX; act.state.y = spawnY;
                }
            } else {
                char idb[24]; std::snprintf(idb, sizeof(idb), "local_%zu", i);
                act.state.id = idb;
                act.state.name = cfg.name;
                act.state.paletteId = cfg.paletteId;
                if (i == 0 && g_save.selectedPet != "none") act.state.petId = g_save.selectedPet;
                act.state.gx = spawnGx; act.state.gy = spawnGy;
                act.state.x = spawnX; act.state.y = spawnY;
                act.state.inventory = makeStarterInv(false, g_game.isTestRoom);
            }
            g_game.localPlayers.push_back(act);
        }
    } else {
        LocalPlayerActor act;
        act.slotIndex = 0;
        act.scheme = g_input.activeScheme();
        act.deviceChannel = g_input.activeDeviceChannel();
        if (!params.resetRun && params.hasCarryPlayer) {
            act.state = params.carryPlayer;
            if (!params.restoreReconnect) {
                act.state.gx = spawnGx; act.state.gy = spawnGy;
                act.state.x = spawnX; act.state.y = spawnY;
            }
        } else {
            act.state.id = g_net.localPeerId;
            act.state.name = g_net.localName;
            act.state.paletteId = g_net.localPaletteId;
            act.state.petId = g_net.localPetId;
            act.state.gx = spawnGx; act.state.gy = spawnGy;
            act.state.x = spawnX; act.state.y = spawnY;
            act.state.inventory = makeStarterInv(g_net.localName == "SECRET", g_game.isTestRoom);
        }
        g_game.localPlayers.push_back(act);
    }

    spawnOrResetPlayerPet(spawnX, spawnY);
    setupNetworkingCallbacks();
    g_pendingInitialSpawn = !params.restoreReconnect;
    loadRoom(spawnGx, spawnGy, spawnX, spawnY);

    if (!params.resetRun) {
        static const float skOff[4][2] = { {-12,-8},{12,-8},{-12,8},{12,8} };
        for (const auto& cs : params.carrySkeletons) {
            ActiveSkeleton sk;
            sk.uid = cs.uid;
            sk.staffInstanceId = cs.staffInstanceId;
            sk.ownerId = cs.ownerId;
            sk.hp = cs.hp;
            sk.maxHp = cs.maxHp;
            sk.formationIndex = cs.formationIndex;
            const auto& off = skOff[cs.formationIndex % 4];
            sk.x = std::max(24.0f, std::min(std::max(24.0f, static_cast<float>(g_game.roomWidthPx) - 24.0f), spawnX + off[0]));
            sk.y = std::max(24.0f, std::min(std::max(24.0f, static_cast<float>(g_game.roomHeightPx) - 24.0f), spawnY + off[1]));
            g_game.skeletons.push_back(sk);
        }
    }

    if (g_game.isTutorial) {
        showToast("Tutorial: Learn the ropes of Glimmerdeep!", 0x66ffd9);
    } else {
        const auto& biome = Data::BIOMES[std::min(g_game.levelIndex, Data::BIOME_COUNT - 1)];
        char tb[64];
        std::snprintf(tb, sizeof(tb), "Floor %d: %s", biome.level, biome.name);
        showToast(params.restoreReconnect ? "Reconnected to run!" : tb, params.restoreReconnect ? 0x66ffd9u : 0xf49ac1u);
    }
}

// An unlocked doorway only transfers once the player has walked past the middle of the one-tile gap (the arrow),
// i.e. into the half of the gap that faces away from the room.
static bool insideDoorTrigger(const DoorZone& d, float px, float py) {
    if (std::fabs(px - d.x) > d.w * 0.5f || std::fabs(py - d.y) > d.h * 0.5f) return false;
    switch (d.dir) {
        case Direction::North: return py <= d.y;
        case Direction::South: return py >= d.y;
        case Direction::West:  return px <= d.x;
        default:               return px >= d.x;
    }
}

void updateGame(float dt) {
    if (g_net.mode != Net::Mode::Solo) g_net.update();
    if (g_game.portalRequestGx >= 0) {
        const int gx = g_game.portalRequestGx, gy = g_game.portalRequestGy;
        g_game.portalRequestGx = -1;
        if (livingPlayersIn(gx, gy)) { tryAdvanceLevel(true); return; }
    }
    updateRemoteLances(dt);
    if (g_game.toastMs > 0.0f) g_game.toastMs -= dt;
    if (g_game.shakeMs > 0.0f) g_game.shakeMs = std::max(0.0f, g_game.shakeMs - dt);
    // Real-time and before any pause/transition early return so the vignette always decays to 0
    g_game.timeWarpFade = stepTimeWarpFade(g_game.timeWarpFade, g_game.timeWarpMs > 0.0f, dt);
    g_game.timeWarpClockMs += dt;

    // A button press that closes an overlay must not also act on the world (use item, interact, dodge)
    const bool overlayAtStart = g_game.mapOpen || g_game.shopOpen || g_game.pauseOpen || g_game.chatVkb.isVisible();
    if (overlayAtStart) for (auto& lp : g_game.localPlayers) lp.actionLatch = true;
    updateHudAndOverlays(dt);
    updateGamepadTouch();
    g_game.paused = g_game.pauseOpen;
    if (g_game.paused && !g_game.chatVkb.isVisible()) {
        // Frozen simulation: the loop below is skipped, so listen for the pause button here to resume
        for (const auto& actor : g_game.localPlayers) {
            PlayerInputSample inp = g_localCoopActive
                ? g_input.samplePlayer(actor.scheme, actor.deviceChannel)
                : g_input.sampleSoloPlayer();
            if (inp.pauseDown) { g_game.pauseOpen = false; g_game.paused = false; return; }
        }
    }
    if (g_game.paused || g_game.transitioningLevel || g_game.chatVkb.isVisible()) return;

    g_game.elapsedMs += dt;
    g_game.doorCooldownMs = std::max(0.0f, g_game.doorCooldownMs - dt);
    g_game.roomEntryGraceMs = std::max(0.0f, g_game.roomEntryGraceMs - dt);
    g_game.plateCooldownMs = std::max(0.0f, g_game.plateCooldownMs - dt);
    g_game.blockPushCooldownMs = std::max(0.0f, g_game.blockPushCooldownMs - dt);
    g_game.giantStompCooldownMs = std::max(0.0f, g_game.giantStompCooldownMs - dt);

    // Simon sequence playback
    if (g_game.simonPlaying && g_game.currentRoom) {
        g_game.simonPlayMs += dt;
        int step = static_cast<int>(g_game.simonPlayMs / 460.0f);
        if (step >= static_cast<int>(g_game.currentRoom->simonSequence.size())) {
            g_game.simonPlaying = false;
            g_game.simonFlashRune = -1;
        } else {
            float inStep = std::fmod(g_game.simonPlayMs, 460.0f);
            int targetRune = g_game.currentRoom->simonSequence[step];
            if (inStep < 260.0f) {
                if (g_game.simonFlashRune != targetRune) g_audio.playSfx(SfxId::Pickup);
                g_game.simonFlashRune = targetRune;
            } else {
                g_game.simonFlashRune = -1;
            }
        }
    }

    bool anyLaser = (g_game.witchLaserState == 2);
    bool anyFlame = false;

    for (size_t i = 0; i < g_game.localPlayers.size(); ++i) {
        g_game.activeActorIdx = static_cast<int>(i);
        auto& actor = g_game.localPlayers[i];
        PlayerInputSample inp = g_localCoopActive
            ? g_input.samplePlayer(actor.scheme, actor.deviceChannel)
            : g_input.sampleSoloPlayer();

        if (!g_localCoopActive) {
            actor.scheme = g_input.activeScheme();
            actor.deviceChannel = g_input.activeDeviceChannel();
        }

        if (inp.mapDown && !g_game.shopOpen && !g_game.pauseOpen) {
            g_game.mapOpen = !g_game.mapOpen;
        }
        if (inp.pauseDown) {
            if (g_game.shopOpen) g_game.shopOpen = false;
            else if (g_game.mapOpen) g_game.mapOpen = false;
            else { g_game.pauseOpen = !g_game.pauseOpen; g_game.pauseFocusIdx = 0; }
            return;
        }

        if (actor.actionLatch && !overlayAtStart && !inp.attackHeld && !inp.attackDown) actor.actionLatch = false;
        bool overlays = g_game.mapOpen || g_game.shopOpen || g_game.pauseOpen || actor.actionLatch;
        actor.attackCooldownMs = std::max(0.0f, actor.attackCooldownMs - dt);
        actor.invulnMs = std::max(0.0f, actor.invulnMs - dt);
        actor.respawnAnimMs = std::max(0.0f, actor.respawnAnimMs - dt);
        actor.windSlowMs = std::max(0.0f, actor.windSlowMs - dt);
        actor.hitFlashMs = std::max(0.0f, actor.hitFlashMs - dt);
        actor.giantStepShakeCdMs = std::max(0.0f, actor.giantStepShakeCdMs - dt);

        if (!overlays && !actor.state.downed) {
            if (inp.prevSlotDown) actor.state.activeSlot = (actor.state.activeSlot + 2) % 3;
            if (inp.nextSlotDown) actor.state.activeSlot = (actor.state.activeSlot + 1) % 3;
            if (inp.dropDown) dropActiveItem(actor);
            if (inp.interactDown) handleInteract(actor);
            if (inp.secondaryDown) handleSecondaryAction(actor);
        }

        // Status effects tick
        bool hadVit = StatusEffects::has(actor.state.statusEffects, StatusEffectId::Vitality);
        StatusEffects::tick(actor.state.statusEffects, dt);
        if (hadVit && !StatusEffects::has(actor.state.statusEffects, StatusEffectId::Vitality)) {
            actor.state.maxHp = std::max(16, actor.state.maxHp - 4);
            actor.state.hp = std::max(1, std::min(actor.state.maxHp, actor.state.hp - 4));
            showToast("Everheart Elixir wore off", 0xb8a1ff);
        }

        actor.statusTickMs += dt;
        if (actor.statusTickMs >= 1000.0f) {
            actor.statusTickMs = 0.0f;
            const bool acidBurn = StatusEffects::has(actor.state.statusEffects, StatusEffectId::AcidBurning);
            if (acidBurn || StatusEffects::has(actor.state.statusEffects, StatusEffectId::Burning)) {
                spawnFireParticles(actor.state.x, actor.state.y, 3, acidBurn);
                damagePlayer(actor, 1, true);
            }
            if (StatusEffects::has(actor.state.statusEffects, StatusEffectId::Poisoned)) {
                damagePlayer(actor, 1);
            }
            if (StatusEffects::has(actor.state.statusEffects, StatusEffectId::Warmth) && !actor.state.downed) {
                actor.state.hp = std::min(actor.state.maxHp, actor.state.hp + 1);
                g_game.healedAtAll = true;
            }
        }

        if (actor.dodgeMs <= 0.0f && actor.state.stamina < actor.state.maxStamina) {
            actor.staminaRegenMs += dt;
            if (actor.staminaRegenMs >= 3000.0f) {
                actor.staminaRegenMs = 0.0f;
                actor.state.stamina = std::min(actor.state.maxStamina, actor.state.stamina + 1.0f);
            }
        }

        // Movement & Aim
        if (actor.state.downed) {
            actor.state.vx = actor.state.vy = 0.0f;
            actor.state.downedTimerMs -= dt;
            bool anyAlive = false;
            for (const auto& lp : g_game.localPlayers) if (!lp.state.downed) anyAlive = true;
            if (!g_localCoopActive && g_net.mode != Net::Mode::Solo && anyTeammateStanding()) anyAlive = true;
            if (!anyAlive) { triggerGameOver(false); return; }

            // Spectate in online co-op
            if (!g_localCoopActive && g_net.mode != Net::Mode::Solo) {
                if (inp.prevSlotDown || inp.nextSlotDown) cycleSpectateTarget(inp.nextSlotDown ? 1 : -1);
                auto stIt = g_game.remotePlayers.find(g_game.spectateTargetId);
                if (stIt == g_game.remotePlayers.end() && !g_game.remotePlayers.empty()) {
                    for (const auto& kv : g_game.remotePlayers) {
                        if (!kv.second.snap.downed) { g_game.spectateTargetId = kv.first; break; }
                    }
                    if (g_game.spectateTargetId.empty()) g_game.spectateTargetId = g_game.remotePlayers.begin()->first;
                    stIt = g_game.remotePlayers.find(g_game.spectateTargetId);
                }
                if (stIt != g_game.remotePlayers.end()) {
                    const auto& tgt = stIt->second.snap;
                    if (g_game.currentRoom && (tgt.gx != g_game.currentRoom->gx || tgt.gy != g_game.currentRoom->gy)) {
                        loadRoom(tgt.gx, tgt.gy, actor.state.x, actor.state.y, true);
                    }
                }
            }
            continue;
        }

        if (StatusEffects::has(actor.state.statusEffects, StatusEffectId::Giant)) {
            g_game.nyarGrabbedMs = 0.0f;
            g_game.nyarThrowMs = 0.0f;
        }

        if (!g_localCoopActive && g_game.nyarGrabbedMs > 0.0f) {
            g_game.nyarGrabbedMs = std::max(0.0f, g_game.nyarGrabbedMs - dt);
            for (const auto& e : g_game.enemies) {
                if (e.alive && e.defId == "nyarlathotep") {
                    const float maxX = std::max(22.0f, static_cast<float>(g_game.roomWidthPx - 22));
                    const float maxY = std::max(22.0f, static_cast<float>(g_game.roomHeightPx - 22));
                    float tx = std::max(22.0f, std::min(maxX, e.x + std::cos(g_game.nyarArmAngle) * g_game.nyarArmLength));
                    float ty = std::max(22.0f, std::min(maxY, e.y + std::sin(g_game.nyarArmAngle) * g_game.nyarArmLength));
                    ty += 1.0f; // Phaser body is 7x7, centred 1px below the sprite origin
                    resolveCircleWalls(tx, ty, 3.5f, true);
                    ty -= 1.0f;
                    actor.state.x = std::max(22.0f, std::min(maxX, tx));
                    actor.state.y = std::max(22.0f, std::min(maxY, ty));
                    break;
                }
            }
            continue;
        }

        if (!g_localCoopActive && g_game.nyarThrowMs > 0.0f) {
            g_game.nyarThrowMs = std::max(0.0f, g_game.nyarThrowMs - dt);
            const float maxX = std::max(22.0f, static_cast<float>(g_game.roomWidthPx - 22));
            const float maxY = std::max(22.0f, static_cast<float>(g_game.roomHeightPx - 22));
            actor.state.x += g_game.nyarThrowVx * (dt / 1000.0f);
            actor.state.y += g_game.nyarThrowVy * (dt / 1000.0f);
            actor.state.y += 1.0f; // Phaser body is 7x7, centred 1px below the sprite origin
            resolveCircleWalls(actor.state.x, actor.state.y, 3.5f, true);
            actor.state.y -= 1.0f;
            actor.state.x = std::max(22.0f, std::min(maxX, actor.state.x));
            actor.state.y = std::max(22.0f, std::min(maxY, actor.state.y));
            continue;
        }

        if (inp.aimActive) actor.state.aimAngle = std::atan2(inp.aimY, inp.aimX);

        if (!overlays && (inp.attackDown || inp.attackHeld)) {
            handlePrimaryAttack(actor);
        }

        if (actor.spikePinnedMs > 0.0f) {
            if (StatusEffects::has(actor.state.statusEffects, StatusEffectId::Giant)) actor.spikePinnedMs = 0.0f;
            else if (inp.dodgeDown && actor.dodgeMs <= 0.0f && actor.state.stamina >= 1.0f) actor.spikePinnedMs = 0.0f;
            else { actor.spikePinnedMs = std::max(0.0f, actor.spikePinnedMs - dt); continue; }
        }

        // The Umbral Lance's charge replaces the dash: the dash button triggers it too (and never falls back to a normal dash)
        const auto& heldForDash = actor.state.inventory[actor.state.activeSlot];
        const bool lanceHeld = heldForDash.valid && heldForDash.id == "umbral_lance";
        if (!overlays && lanceHeld && inp.dodgeDown && actor.dodgeMs <= 0.0f && actor.spikePinnedMs <= 0.0f) {
            tryLanceCharge(actor, actor.state.aimAngle);
        }

        if (!overlays && !lanceHeld && inp.dodgeDown && actor.dodgeMs <= 0.0f && actor.state.stamina >= 1.0f) {
            actor.state.stamina -= 1.0f;
            actor.dodgeMs = 200.0f;
            float ddx = (inp.moveX != 0.0f || inp.moveY != 0.0f) ? inp.moveX : std::cos(actor.state.aimAngle);
            float ddy = (inp.moveX != 0.0f || inp.moveY != 0.0f) ? inp.moveY : std::sin(actor.state.aimAngle);
            float dmag = std::hypot(ddx, ddy);
            if (dmag > 0.001f) { ddx /= dmag; ddy /= dmag; }
            float dashSpd = 230.0f * StatusEffects::getDodgeDistanceMultiplier(actor.state.statusEffects);
            actor.dodgeVx = ddx * dashSpd;
            actor.dodgeVy = ddy * dashSpd;
            g_audio.playSfx(SfxId::Dodge);
            spawnParticles(actor.state.x, actor.state.y, 0x66ffd9, 5);

            int cometIdx = Inventory::hasArtifact(actor.state.inventory, "tiny_comet");
            if (cometIdx != -1) {
                Inventory::consumeUse(actor.state.inventory, cometIdx, 1);
                actor.cometTrailActiveMs = 240.0f;
                actor.cometTrailAccumMs = 20.0f;
            }
        }

        if (actor.dodgeMs > 0.0f) {
            actor.dodgeMs -= dt;
            actor.state.dodging = true;
            actor.state.vx = actor.dodgeVx;
            actor.state.vy = actor.dodgeVy;
            actor.state.x += actor.dodgeVx * (dt / 1000.0f);
            actor.state.y += actor.dodgeVy * (dt / 1000.0f);
            actor.state.animState = "dodge";
            if (actor.lanceChargeMs > 0.0f) updateLanceCharge(actor, dt);
            if (actor.cometTrailActiveMs > 0.0f) {
                actor.cometTrailActiveMs -= dt;
                actor.cometTrailAccumMs += dt;
                while (actor.cometTrailAccumMs >= 20.0f) {
                    actor.cometTrailAccumMs -= 20.0f;
                    g_game.cometNodes.push_back({ actor.state.x, actor.state.y, 1100.0f, {} });
                }
            }
        } else {
            if (actor.lanceChargeMs > 0.0f) endLanceCharge(actor, true); // charge cut short
            actor.state.dodging = false;
            float modMult = (g_game.floor.modifier == LevelModifierId::EnchantedFloors) ? 1.15f : 1.0f;
            float windMult = (actor.windSlowMs > 0.0f) ? 0.5f : 1.0f;
            float spd = 96.0f * modMult * windMult * StatusEffects::getSpeedMultiplier(actor.state.statusEffects);
            actor.state.vx = inp.moveX * spd;
            actor.state.vy = inp.moveY * spd;
            actor.state.x += actor.state.vx * (dt / 1000.0f);
            actor.state.y += actor.state.vy * (dt / 1000.0f);
            if (std::fabs(inp.moveX) > 0.05f) actor.state.flipX = (inp.moveX < 0.0f);
            bool moving = (std::fabs(inp.moveX) > 0.05f || std::fabs(inp.moveY) > 0.05f);
            actor.state.animState = moving ? "walk" : "idle";
            if (StatusEffects::has(actor.state.statusEffects, StatusEffectId::Giant) && moving && actor.giantStepShakeCdMs <= 0.0f) {
                triggerCameraShake(65.0f, 0.8f);
                actor.giantStepShakeCdMs = 240.0f;
            }
        }

        // Check block-push puzzle collision before solid resolution
        if (g_game.currentRoom && g_game.currentRoom->hasBlockPuzzle && !g_game.currentRoom->puzzleSolved &&
            g_game.blockPushCooldownMs <= 0.0f && (std::fabs(inp.moveX) > 0.25f || std::fabs(inp.moveY) > 0.25f)) {
            int mx = (std::fabs(inp.moveX) > 0.25f) ? (inp.moveX > 0 ? 1 : -1) : 0;
            int my = (std::fabs(inp.moveY) > 0.25f) ? (inp.moveY > 0 ? 1 : -1) : 0;
            for (auto& blk : g_game.currentRoom->puzzleBlocks) {
                float bx = blk.tx * 16.0f + 8.0f, by = blk.ty * 16.0f + 8.0f;
                float dx = bx - actor.state.x, dy = by - actor.state.y;
                if (std::hypot(dx, dy) > 19.0f) continue;
                int sx = 0, sy = 0;
                if (std::fabs(dx) >= std::fabs(dy)) { sx = (dx > 0 ? 1 : -1); if (mx != sx) continue; }
                else { sy = (dy > 0 ? 1 : -1); if (my != sy) continue; }
                int ntx = blk.tx + sx, nty = blk.ty + sy;
                if (ntx < 1 || ntx > 9 || nty < 1 || nty > 9) continue;
                if (ntx == g_game.currentRoom->blockResetTx && nty == g_game.currentRoom->blockResetTy) continue;
                bool blocked = false;
                for (const auto& o : g_game.currentRoom->puzzleObstacles) if (o.first == ntx && o.second == nty) blocked = true;
                for (const auto& ob : g_game.currentRoom->puzzleBlocks) if (ob.id != blk.id && ob.tx == ntx && ob.ty == nty) blocked = true;
                if (blocked) continue;
                blk.moveTo(ntx, nty, g_game.elapsedMs);
                g_game.blockPushCooldownMs = 210.0f;
                g_audio.playSfx(SfxId::Swing);
                if (g_net.mode != Net::Mode::Solo) {
                    Net::Json ev = Net::Json::object();
                    ev.set("peerId", actor.state.id); ev.set("gx", g_game.currentRoom->gx); ev.set("gy", g_game.currentRoom->gy);
                    ev.set("kind", "block"); ev.set("targetId", blk.id); ev.set("x", ntx); ev.set("y", nty);
                    g_net.broadcastInteract(ev);
                }
                bool allCovered = true;
                for (const auto& g : g_game.currentRoom->puzzleGoals) {
                    bool cov = false;
                    for (const auto& b2 : g_game.currentRoom->puzzleBlocks) if (b2.tx == g.tx && b2.ty == g.ty) cov = true;
                    if (!cov) { allCovered = false; break; }
                }
                if (allCovered) solvePuzzle("Blocks aligned! Puzzle solved!");
                break;
            }
        }

        // Giant stomps enemies on contact
        if (StatusEffects::has(actor.state.statusEffects, StatusEffectId::Giant) && g_game.giantStompCooldownMs <= 0.0f) {
            for (auto& e : g_game.enemies) {
                if (e.alive && dist2(actor.state.x, actor.state.y, e.x, e.y) < 20.0f) {
                    g_game.giantStompCooldownMs = 280.0f;
                    g_audio.playSfx(SfxId::Stomp);
                    damageEnemy(e, 4.0f);
                    break;
                }
            }
        }

        actor.state.y += 1.0f; // Phaser body is 7x7, centred 1px below the sprite origin
        resolveCircleWalls(actor.state.x, actor.state.y, 3.5f, true);
        actor.state.y -= 1.0f;
        updateHeldWeapons(actor, dt);
        if (actor.beamActive) anyLaser = true;
        if (actor.flameActive) anyFlame = true;

        // Context prompt
        actor.promptText.clear();
        for (const auto& l : g_game.loot) {
            if (!l.collected && (l.kind == LootSpawnState::Kind::Chest || l.kind == LootSpawnState::Kind::Item) &&
                dist2(actor.state.x, actor.state.y, l.x, l.y) < 26.0f) {
                actor.promptText = (l.kind == LootSpawnState::Kind::Chest) ? "OPEN CHEST" : "PICK UP";
                break;
            }
        }
        if (actor.promptText.empty() && g_game.currentRoom->type == RoomType::Merchant) {
            float mx = g_game.currentRoom->isTutorialRoom ? 64.0f : 88.0f;
            if (dist2(actor.state.x, actor.state.y, mx, 76.0f) < 34.0f) actor.promptText = "SHOP";
        }
        if (actor.promptText.empty() && (g_game.currentRoom->type == RoomType::Healing || g_game.currentRoom->chamberShrine || startPlatformActive(*g_game.currentRoom))) {
            float shx, shy;
            healingShrinePos(*g_game.currentRoom, shx, shy);
            if (dist2(actor.state.x, actor.state.y, shx, shy) < 32.0f) {
                if (!hasActorUsedHealing(*g_game.currentRoom, actor.state.id)) actor.promptText = "HEAL SHRINE";
                else if (g_localCoopActive) actor.promptText = "[PROHIBITED] Fountain already used";
            }
        }
        if (actor.promptText.empty() && g_game.currentRoom->type == RoomType::Event) {
            if (dist2(actor.state.x, actor.state.y, 88.0f, 84.0f) < 32.0f) {
                if (!hasActorUsedEvent(*g_game.currentRoom, actor.state.id)) actor.promptText = "INTERACT";
                else if (g_localCoopActive) actor.promptText = "[PROHIBITED] Altar already used";
            }
        }
        if (actor.promptText.empty() && g_game.currentRoom->type == RoomType::Anvil && !g_game.currentRoom->anvilUsed) {
            if (dist2(actor.state.x, actor.state.y, 88.0f, 84.0f) < 32.0f) {
                actor.promptText = "REPAIR ITEM";
            }
        }
        if (actor.promptText.empty() && g_game.currentRoom->type == RoomType::Boss && g_game.currentRoom->bossDefeated) {
            if (dist2(actor.state.x, actor.state.y, g_game.roomWidthPx * 0.5f, g_game.roomHeightPx * 0.5f) < 32.0f) {
                actor.promptText = "NEXT FLOOR";
            }
        }
    }

    g_audio.setLaserActive(anyLaser);
    g_audio.setFlamethrowerActive(anyFlame);

    // Camera positioning (handles 4:3 & 16:9, local co-op, wide rooms)
    int wTiles = g_game.currentRoom ? g_game.currentRoom->widthTiles : 11;
    int hTiles = g_game.currentRoom ? g_game.currentRoom->heightTiles : 11;
    if (g_localCoopActive) {
        if (g_game.currentRoom && g_game.currentRoom->type == RoomType::Boss && g_game.levelIndex == 6) {
            float fitZ = std::min(254.0f / g_game.roomWidthPx, 240.0f / g_game.roomHeightPx);
            g_game.camZoom = std::max(0.55f, std::min(0.75f, fitZ));
            g_game.camX = g_game.roomWidthPx * 0.5f;
            g_game.camY = g_game.roomHeightPx * 0.5f;
        } else if (wTiles > 11 || hTiles > 11) {
            g_game.camZoom = 0.84f;
            float ax = 0.0f, ay = 0.0f; int cnt = 0;
            for (const auto& lp : g_game.localPlayers) if (!lp.state.downed) { ax += lp.state.x; ay += lp.state.y; cnt++; }
            if (cnt == 0) { ax = g_game.localPlayers[0].state.x; ay = g_game.localPlayers[0].state.y; cnt = 1; }
            g_game.camX = (wTiles > 11) ? (ax / cnt) : g_game.roomWidthPx * 0.5f;
            g_game.camY = (hTiles > 11) ? (ay / cnt) : g_game.roomHeightPx * 0.5f;
        } else {
            g_game.camZoom = g_gfx.isWidescreen() ? 0.96f : 0.84f;
            g_game.camX = 88.0f;
            g_game.camY = 88.0f;
        }
    } else {
        g_game.camZoom = g_gfx.isWidescreen() ? 1.25f : 1.18f;
        if (wTiles > 11 || hTiles > 11) {
            float targetX = g_game.curPlayer().x;
            float targetY = g_game.curPlayer().y;
            g_game.camX += (targetX - g_game.camX) * 0.16f;
            g_game.camY += (targetY - g_game.camY) * 0.16f;
        } else {
            g_game.camX = 88.0f;
            g_game.camY = 88.0f;
        }
    }

    // Hazards, Spikes & Loot pickup
    const bool gracePassed = g_game.roomEntryGraceMs <= 0.0f;
    for (const auto& h : g_game.hazards) {
        if (!gracePassed) break;
        for (auto& lp : g_game.localPlayers) {
            if (!lp.state.downed && lp.dodgeMs <= 0.0f && lp.grappleMs <= 0.0f && lp.lanceChargeMs <= 0.0f && !StatusEffects::has(lp.state.statusEffects, StatusEffectId::Fireproof) && dist2(lp.state.x, lp.state.y, h.x, h.y) < 10.0f) { // mid-grapple flight passes over lava / acid
                damagePlayer(lp, 1);
            }
        }
    }
    for (auto& s : g_game.spikes) {
        bool onGrate = false;
        for (const auto& lp : g_game.localPlayers) {
            if (gracePassed && !lp.state.downed && lp.dodgeMs <= 0.0f && lp.grappleMs <= 0.0f && lp.lanceChargeMs <= 0.0f && std::fabs(lp.state.x - s.x) < 8.0f && std::fabs(lp.state.y - s.y) < 8.0f) onGrate = true;
        }
        if (s.state == 0) {
            if (onGrate) {
                s.state = 1; s.timerMs = 500.0f;
                if (g_net.mode != Net::Mode::Solo) {
                    Net::Json ev = Net::Json::object();
                    ev.set("peerId", g_game.curPlayer().id);
                    ev.set("gx", g_game.currentRoom->gx); ev.set("gy", g_game.currentRoom->gy);
                    ev.set("kind", "spike");
                    ev.set("targetId", std::to_string(&s - g_game.spikes.data()));
                    g_net.broadcastInteract(ev);
                }
            }
        } else if (s.state == 1) {
            s.timerMs -= dt;
            if (s.timerMs <= 0.0f) {
                s.state = 2; s.timerMs = 1000.0f; s.hitThisCycle = false;
            }
        } else {
            s.timerMs -= dt;
            if (onGrate && !s.hitThisCycle) {
                s.hitThisCycle = true;
                for (auto& lp : g_game.localPlayers) {
                    if (!lp.state.downed && lp.dodgeMs <= 0.0f && lp.grappleMs <= 0.0f && lp.lanceChargeMs <= 0.0f && std::fabs(lp.state.x - s.x) < 8.0f && std::fabs(lp.state.y - s.y) < 8.0f) {
                        lp.spikePinnedMs = std::min(s.timerMs, 250.0f); // brief hold; spikes stay out longer
                        damagePlayer(lp, 1);
                    }
                }
            }
            if (s.timerMs <= 0.0f) { s.state = 0; s.timerMs = 0.0f; s.hitThisCycle = false; }
        }
    }

    for (auto& l : g_game.loot) {
        if (l.collected) continue;
        if (l.kind == LootSpawnState::Kind::Shard || l.kind == LootSpawnState::Kind::Heart) {
            for (auto& lp : g_game.localPlayers) {
                if (lp.state.downed) continue;
                if (Inventory::hasArtifact(lp.state.inventory, "moth_crown") != -1 && dist2(lp.state.x, lp.state.y, l.x, l.y) < 80.0f) {
                    float a = std::atan2(lp.state.y - l.y, lp.state.x - l.x);
                    l.x += std::cos(a) * 1.8f;
                    l.y += std::sin(a) * 1.8f;
                }
                if (dist2(lp.state.x, lp.state.y, l.x, l.y) < 14.0f) {
                    l.collected = true;
                    for (auto& rl : g_game.currentRoom->loot) if (rl.uid == l.uid) rl.collected = true;
                    if (g_net.mode != Net::Mode::Solo) {
                        Net::Json ev = Net::Json::object();
                        ev.set("peerId", lp.state.id); ev.set("gx", g_game.currentRoom->gx); ev.set("gy", g_game.currentRoom->gy);
                        ev.set("kind", "pickup"); ev.set("targetId", l.uid);
                        g_net.broadcastInteract(ev);
                    }
                    if (l.kind == LootSpawnState::Kind::Shard) {
                        lp.state.shards += l.amount;
                        g_game.totalShardsCollected += l.amount;
                        g_audio.playSfx(SfxId::Pickup);
                    } else {
                        lp.state.hp = std::min(lp.state.maxHp, lp.state.hp + 2);
                        g_game.healedAtAll = true;
                        g_audio.playSfx(SfxId::Heal);
                    }
                    break;
                }
            }
        }
    }

    // Pressure Plates
    if (g_game.currentRoom && (g_game.currentRoom->type == RoomType::Puzzle || g_game.currentRoom->type == RoomType::Secret) &&
        !g_game.currentRoom->puzzleSolved && g_game.plateCooldownMs <= 0.0f && !g_game.currentRoom->puzzlePlates.empty()) {
        // A teammate reset the plates under this player: ignore that plate until they step off it
        if (!g_game.plateHeldId.empty()) {
            const auto& me = g_game.curPlayer();
            bool on = false;
            for (const auto& p2 : g_game.currentRoom->puzzlePlates) {
                if (p2.id == g_game.plateHeldId && dist2(me.x, me.y, p2.tx * 16.0f + 8.0f, p2.ty * 16.0f + 8.0f) < 12.0f) on = true;
            }
            if (!on) g_game.plateHeldId.clear();
        }
        for (auto& pl : g_game.currentRoom->puzzlePlates) {
            if (pl.activated || pl.id == g_game.plateHeldId) continue;
            float px = pl.tx * 16.0f + 8.0f, py = pl.ty * 16.0f + 8.0f;
            bool stepped = false;
            for (const auto& lp : g_game.localPlayers) {
                if (!lp.state.downed && dist2(lp.state.x, lp.state.y, px, py) < 12.0f) stepped = true;
            }
            if (stepped) {
                int nextOrder = 1;
                for (const auto& p2 : g_game.currentRoom->puzzlePlates) if (p2.activated) nextOrder++;
                g_game.plateCooldownMs = 350.0f;
                if (pl.order == nextOrder) {
                    pl.activated = true;
                    g_audio.playSfx(SfxId::Pickup);
                    broadcastPuzzle(*g_game.currentRoom, "plates", plateMask(*g_game.currentRoom));
                    bool all = true;
                    for (const auto& p2 : g_game.currentRoom->puzzlePlates) if (!p2.activated) all = false;
                    if (all) solvePuzzle("Puzzle solved!");
                } else {
                    for (auto& p2 : g_game.currentRoom->puzzlePlates) p2.activated = false;
                    g_audio.playSfx(SfxId::Hit);
                    showToast("Wrong order! Step 1 -> ... -> " + std::to_string(g_game.currentRoom->puzzlePlates.size()), 0xff5d8f);
                    // Online, a player left standing there mustn't keep resetting everyone's progress
                    if (g_net.mode != Net::Mode::Solo) g_game.plateHeldId = pl.id;
                    broadcastPuzzle(*g_game.currentRoom, "plates", 0);
                }
                break;
            }
        }
    }

    // Door transitions
    if (g_game.doorCooldownMs <= 0.0f && !g_game.currentRoom->doorsLocked) {
        for (const auto& d : g_game.doorZones) {
            if (d.isBossGate && !areAllLevel7ChambersCleared()) continue;
            bool entered = false;
            for (const auto& lp : g_game.localPlayers) {
                if (!lp.state.downed && insideDoorTrigger(d, lp.state.x, lp.state.y)) {
                    entered = true; break;
                }
            }
            if (entered) {
                if (d.isTestExit) {
                    GameStartParams gp;
                    gp.levelIndex = 0; gp.floorSeed = getSeedForDate(g_game.runDateNum, 0); gp.carryRunDateNum = g_game.runDateNum; gp.resetRun = true; gp.exitedTestRoom = true;
                    g_scenes.goGame(gp);
                    return;
                }
                if (d.isTutorialSkip || d.isTutorialExit) {
                    g_save.settings().tutorialCompleted = true;
                    g_save.save();
                    g_audio.playSfx(SfxId::Unlock);
                    if (g_game.tutorialReturnToMenu) {
                        g_scenes.goMenu();
                    } else {
                        GameStartParams gp;
                        gp.levelIndex = 0; gp.floorSeed = getDailySeed(0); gp.resetRun = true;
                        g_scenes.goGame(gp);
                    }
                    return;
                }
                if (d.targetGx >= 0 && d.targetGy >= 0) {
                    loadRoom(d.targetGx, d.targetGy, d.spawnX, d.spawnY);
                    return;
                }
            }
        }
    }

    // Test Room Dungeon Waves + Healing Pad
    if (g_game.isTestRoom) {
        if (dist2(g_game.curPlayer().x, g_game.curPlayer().y, 15 * 16 + 8, 26 * 16 + 8) < 16.0f && g_game.testHealCdMs <= 0.0f) {
            g_game.curPlayer().hp = g_game.curPlayer().maxHp;
            g_game.curPlayer().stamina = g_game.curPlayer().maxStamina;
            g_game.testHealCdMs = 1500.0f;
            g_audio.playSfx(SfxId::Heal);
            showToast("Full HP & Stamina!", 0x66ffd9);
        }
        g_game.testHealCdMs = std::max(0.0f, g_game.testHealCdMs - dt);
        if (g_game.curPlayer().x >= 20.5f * 16.0f && g_game.enemies.empty()) {
            g_game.testSpawnCdMs -= dt;
            if (g_game.testSpawnCdMs <= 0.0f) {
                g_game.testSpawnCdMs = 1500.0f;
                const auto& pool = Data::BIOMES[0].enemyPool;
                for (int k = 0; k < g_game.testWaveCount; ++k) {
                    std::string eid = pool[std::rand() % pool.size()];
                    const auto* ed = Data::findEnemy(eid);
                    char uid[32]; std::snprintf(uid, sizeof(uid), "tw_%d", g_game.projSeq++);
                    spawnEnemyEntity(uid, eid, static_cast<float>(23 * 16 + std::rand() % 120),
                                     static_cast<float>(5 * 16 + std::rand() % 320),
                                     static_cast<float>(ed ? ed->hp : 5), static_cast<float>(ed ? ed->hp : 5), false, false);
                }
                g_game.testWaveCount = std::min(10, g_game.testWaveCount + 1);
            }
        }
    }

    // Nyarlathotep summoning trigger in Level 7 boss room
    if (g_game.levelIndex == 6 && g_game.nyarWaitToastCdMs > 0.0f)
        g_game.nyarWaitToastCdMs = std::max(0.0f, g_game.nyarWaitToastCdMs - dt);
    if (g_game.levelIndex == 6 && g_game.currentRoom->gx == 0 && g_game.currentRoom->gy == 1) {
        float px = g_game.curPlayer().x;
        for (const auto& lp : g_game.localPlayers) if (!lp.state.downed) px = std::max(px, lp.state.x);
        if (px > 140.0f && g_game.l7WhisperStep < 1) {
            g_game.l7WhisperStep = 1;
            g_audio.playSfx(SfxId::BossAwaken);
            showToast("Something ancient shifts behind the far gate...", 0xb8a1ff);
        } else if (px > 290.0f && g_game.l7WhisperStep < 2) {
            g_game.l7WhisperStep = 2;
            showToast("Hundreds of unseen eyes follow your steps...", 0xff8c1a);
        } else if (px > 440.0f && g_game.l7WhisperStep < 3) {
            g_game.l7WhisperStep = 3;
            showToast("The Crawling Chaos waits in the dark...", 0xff47b6);
        }
    }
    if (g_game.levelIndex == 6 && g_game.currentRoom->type == RoomType::Boss &&
        g_game.nyarSummonPending && !g_game.nyarSummoning && !g_game.currentRoom->bossDefeated) {
        bool localTriggered = false;
        for (const auto& lp : g_game.localPlayers) if (!lp.state.downed && lp.state.x >= 68.0f) localTriggered = true;
        bool remoteTriggered = false;
        bool allHere = true;
        if (g_net.mode != Net::Mode::Solo) {
            for (const auto& kv : g_game.remotePlayers) {
                const auto& s = kv.second.snap;
                bool same = s.gx == g_game.currentRoom->gx && s.gy == g_game.currentRoom->gy;
                if (!s.downed && same && s.x >= 68.0f) remoteTriggered = true;
                if (!s.downed && !same) allHere = false;
            }
            for (const auto& lp : g_net.players) {
                if (lp.peerId == g_game.curPlayer().id) continue;
                if (!g_game.remotePlayers.count(lp.peerId)) allHere = false;
            }
        }
        if (localTriggered || remoteTriggered) {
            if (allHere) startNyarlathotepSummon(true);
            else if (localTriggered && g_game.nyarWaitToastCdMs <= 0.0f) {
                g_game.nyarWaitToastCdMs = 3000.0f;
                showToast("Waiting for teammates in Boss Room!", 0xffe066);
            }
        }
    }
    if (g_game.nyarSummoning) {
        g_game.nyarSummonTimerMs -= dt;
        if (g_game.nyarSummonTimerMs <= 0.0f) {
            g_game.nyarSummoning = false;
            const auto* bd = Data::findBoss("nyarlathotep");
            if (bd) {
                int pCount = (g_net.mode == Net::Mode::Solo) ? 1 : static_cast<int>(g_net.players.size());
                float bhp = static_cast<float>(bd->hp) * (1.0f + std::max(0, pCount - 1) * 0.45f);
                spawnEnemyEntity("boss", bd->id, 184.0f, 184.0f, bhp, bhp, false, true);
                spawnParticles(184.0f, 184.0f, 0xff8c1a, 24);
                spawnParticles(184.0f, 184.0f, 0x7e22ce, 20);
                triggerCameraShake(450.0f, phaserShake(0.018f));
                g_audio.playSfx(SfxId::Explosion);
                g_audio.playSfx(SfxId::BossSpawn);
                g_audio.setMusicTrack(MusicTrack::NyarBoss);
                g_audio.startBossLaughLoop();
                showToast(g_game.nyarOpening.empty() ? "Nyarlathotep: The Crawling Chaos" : g_game.nyarOpening, 0xff8c1a);
            }
        }
    }
    {
        bool nyarAlive = false;
        for (const auto& en : g_game.enemies) if (en.alive && en.defId == "nyarlathotep") { nyarAlive = true; break; }
        if (nyarAlive && !g_game.nyarTaunts.empty()) {
            g_game.nyarTauntTimerMs -= dt;
            if (g_game.nyarTauntTimerMs <= 0.0f) {
                g_game.nyarTauntTimerMs = 8500.0f;
                showToast(g_game.nyarTaunts[g_game.nyarTauntIdx % g_game.nyarTaunts.size()], 0xff47b6);
                g_game.nyarTauntIdx++;
            }
        }
    }

    // Sub-updates
    updatePrismBeams(dt);
    updateSummonedSkeletons(dt);
    updateGrapples(dt);
    updatePets(dt);
    g_game.timeWarpMs = std::max(0.0f, g_game.timeWarpMs - dt);
    // Pocket Watch: ambient and visual effects also run at quarter rate (UI, toasts, audio and the player stay real-time)
    const float vdt = g_game.timeWarpMs > 0.0f ? dt * 0.25f : dt;
    g_game.visualMs += vdt;
    updateBossSupplyDrops(dt);
    updateEnemies(dt);
    updateProjectiles(dt);
    updateSlimeSplatters(vdt);
    updateCometTrail(vdt);
    updateFxList(vdt);
    updateScriptFx(vdt);
    updateFloorWeather(vdt);
    updateCapes(vdt);

    for (auto& f : g_game.fireflies) {
        float sec = vdt / 1000.0f;
        float maxX = std::max(24.0f, g_game.roomWidthPx - 20.0f), maxY = std::max(24.0f, g_game.roomHeightPx - 20.0f);
        f.phase += sec * 3.0f;
        f.x += f.vx * sec;
        f.y += f.vy * sec;
        if (f.x < 20.0f) f.x = maxX;
        if (f.x > maxX) f.x = 20.0f;
        if (f.y < 20.0f) f.y = maxY;
        if (f.y > maxY) f.y = 20.0f;
    }

    // Multiplayer periodic sync
    if (g_net.mode != Net::Mode::Solo) {
        for (auto& kv : g_game.remotePlayers) {
            auto& rp = kv.second;
            rp.hitFlashMs = std::max(0.0f, rp.hitFlashMs - dt);
            rp.reviveAnimMs = std::max(0.0f, rp.reviveAnimMs - dt);
            // Burning teammates shed flames about once a second, like you do
            const bool acidBurn = StatusEffects::has(rp.snap.statusEffects, StatusEffectId::AcidBurning);
            if (!rp.snap.downed && g_game.currentRoom && rp.snap.gx == g_game.currentRoom->gx && rp.snap.gy == g_game.currentRoom->gy &&
                (acidBurn || StatusEffects::has(rp.snap.statusEffects, StatusEffectId::Burning)) && std::rand() % 1000 < static_cast<int>(dt)) {
                spawnFireParticles(rp.displayX, rp.displayY, 3, acidBurn);
            }
            float lerp = 1.0f - std::exp(-dt * 0.022f);
            float d = dist2(rp.displayX, rp.displayY, rp.snap.x, rp.snap.y);
            if (d > 48.0f) { rp.displayX = rp.snap.x; rp.displayY = rp.snap.y; }
            else if (d > 0.15f) {
                rp.displayX += (rp.snap.x - rp.displayX) * lerp;
                rp.displayY += (rp.snap.y - rp.displayY) * lerp;
            }
            rp.beamMs = std::max(0.0f, rp.beamMs - dt);
            for (auto& sk : rp.skeletons) {
                if (std::fabs(sk.tx - sk.x) > 1.0f) sk.flipX = sk.tx < sk.x;
                if (dist2(sk.x, sk.y, sk.tx, sk.ty) > 48.0f) { sk.x = sk.tx; sk.y = sk.ty; }
                else { sk.x += (sk.tx - sk.x) * lerp; sk.y += (sk.ty - sk.y) * lerp; }
            }
        }

        g_game.pstateTimerMs += dt;
        if (g_game.pstateTimerMs >= 45.0f) {
            g_game.pstateTimerMs = 0.0f;
            const auto& ps = g_game.curPlayer();
            Net::Json pj = Net::Json::object();
            pj.set("id", ps.id); pj.set("name", ps.name); pj.set("paletteId", ps.paletteId);
            if (!ps.petId.empty()) pj.set("petId", ps.petId);
            pj.set("gx", ps.gx); pj.set("gy", ps.gy);
            pj.set("x", std::round(ps.x * 10.0) / 10.0);
            pj.set("y", std::round(ps.y * 10.0) / 10.0);
            pj.set("vx", static_cast<int>(std::lround(ps.vx))); pj.set("vy", static_cast<int>(std::lround(ps.vy)));
            pj.set("aimAngle", std::round(ps.aimAngle * 1000.0) / 1000.0);
            pj.set("hp", ps.hp); pj.set("maxHp", ps.maxHp);
            pj.set("shield", ps.shield);
            pj.set("stamina", ps.stamina); pj.set("maxStamina", ps.maxStamina);
            pj.set("shards", ps.shards);
            pj.set("downed", ps.downed); pj.set("downedTimerMs", ps.downedTimerMs);
            pj.set("dodging", ps.dodging); pj.set("activeSlot", ps.activeSlot);
            pj.set("inExitReady", ps.inExitReady);
            pj.set("animState", ps.animState); pj.set("flipX", ps.flipX);

            Net::Json inv = Net::Json::array();
            for (int s = 0; s < 3; ++s) {
                if (!ps.inventory[s].valid) { inv.push(Net::Json()); continue; }
                const auto& it = ps.inventory[s];
                Net::Json ij = Net::Json::object();
                ij.set("instanceId", it.instanceId); ij.set("id", it.id); ij.set("name", it.name);
                ij.set("category", it.category == ItemCategory::Weapon ? "weapon" : (it.category == ItemCategory::Consumable ? "consumable" : "artifact"));
                ij.set("rarity", Data::rarityName(it.rarity));
                ij.set("description", it.description);
                ij.set("uses", it.uses); ij.set("maxUses", it.maxUses); ij.set("iconKey", it.iconKey);
                inv.push(ij);
            }
            pj.set("inventory", inv);

            Net::Json stArr = Net::Json::array();
            for (const auto& se : ps.statusEffects) {
                Net::Json sj = Net::Json::object();
                sj.set("id", Data::statusMeta(se.id).key);
                sj.set("remainingMs", se.remainingMs);
                sj.set("isPositive", se.isPositive);
                stArr.push(sj);
            }
            pj.set("statusEffects", stArr);
            if (g_game.localPlayers[g_game.activeActorIdx].windSlowMs > 0.0f) pj.set("chilled", true);

            Net::Json ownProjs = Net::Json::array();
            int pn = 0;
            for (const auto& pr : g_game.projectiles) {
                if (!pr.alive || !pr.fromPlayer || pr.ownerId != ps.id || pr.netSynced || pr.fromRemoteEvent || pn >= 24) continue;
                Net::Json sp = Net::Json::object();
                sp.set("uid", pr.uid); sp.set("gx", ps.gx); sp.set("gy", ps.gy);
                sp.set("x", pr.x); sp.set("y", pr.y); sp.set("vx", pr.vx); sp.set("vy", pr.vy);
                sp.set("color", static_cast<int>(pr.color)); sp.set("fromPlayer", true);
                sp.set("ownerId", pr.ownerId); sp.set("damage", pr.damage);
                if (pr.burns) sp.set("burns", true);
                if (pr.scale != 1.0f) sp.set("scale", pr.scale);
                if (projectileSpin(pr) != 0.0f) sp.set("spinSpeed", projectileSpin(pr));
                if (pr.rotateToVelocity) sp.set("rotateToVelocity", true);
                if (pr.starBomb) { sp.set("starBomb", true); sp.set("textureKey", "item_star_bomb"); }
                else sp.set("textureKey", pr.textureKey);
                ownProjs.push(sp);
                pn++;
            }
            pj.set("projectiles", ownProjs);
            Net::Json skels = Net::Json::array(); // flat x, y pairs
            for (const auto& sk : g_game.skeletons) {
                if (!sk.alive) continue;
                skels.push(static_cast<int>(sk.x));
                skels.push(static_cast<int>(sk.y));
            }
            pj.set("skeletons", skels);
            g_net.broadcastPlayerState(pj);
            g_game.ownStateJson = pj;

            if (isRoomAuthority()) {
                Net::Json rs = Net::Json::object();
                rs.set("gx", g_game.currentRoom->gx); rs.set("gy", g_game.currentRoom->gy);
                rs.set("cleared", g_game.currentRoom->cleared);
                rs.set("doorsLocked", g_game.currentRoom->doorsLocked);
                rs.set("bossDefeated", g_game.currentRoom->bossDefeated);
                Net::Json enArr = Net::Json::array();
                for (const auto& e : g_game.enemies) {
                    if (!e.alive) continue;
                    Net::Json eo = Net::Json::object();
                    eo.set("uid", e.uid); eo.set("x", e.x); eo.set("y", e.y);
                    eo.set("vx", static_cast<int>(e.vx)); eo.set("vy", static_cast<int>(e.vy));
                    eo.set("hp", e.hp); eo.set("alive", true);
                    if (e.slowedMs > 0.0f) eo.set("slowedMs", static_cast<int>(e.slowedMs));
                    if (e.burningMs > 0.0f) eo.set("burningMs", static_cast<int>(e.burningMs));
                    if (e.frostSlowMs > 0.0f) eo.set("frostSlowMs", static_cast<int>(e.frostSlowMs));
                    if (e.windSlowMs > 0.0f) eo.set("windSlowMs", static_cast<int>(e.windSlowMs));
                    if (e.frozenMs > 0.0f) eo.set("frozenMs", static_cast<int>(e.frozenMs));
                    if (e.bubbledMs > 0.0f) eo.set("bubbledMs", static_cast<int>(e.bubbledMs));
                    if (e.timeFrozenMs > 0.0f) eo.set("timeFrozenMs", static_cast<int>(e.timeFrozenMs));
                    if (e.hasTint && e.tintRgb != 0xffffff) eo.set("tn", static_cast<int>(e.tintRgb));
                    enArr.push(eo);
                }
                rs.set("enemies", enArr);
                Net::Json epArr = Net::Json::array();
                for (const auto& pr : g_game.projectiles) {
                    if (!pr.alive || pr.fromPlayer) continue;
                    Net::Json po = Net::Json::object();
                    po.set("uid", pr.uid); po.set("gx", g_game.currentRoom->gx); po.set("gy", g_game.currentRoom->gy);
                    po.set("x", pr.x); po.set("y", pr.y); po.set("vx", pr.vx); po.set("vy", pr.vy);
                    po.set("color", static_cast<int>(pr.color)); po.set("fromPlayer", false);
                    po.set("ownerId", "enemy"); po.set("damage", pr.damage);
                    po.set("textureKey", pr.textureKey);
                    epArr.push(po);
                }
                rs.set("projectiles", epArr);
                Net::Json bfx = buildNetBossFx();
                if (bfx.size() > 0) rs.set("fx", bfx);
                g_net.broadcastRoomSync(rs);
            }
        }

        if (g_net.mode == Net::Mode::Host) {
            g_game.wsyncTimerMs += dt;
            if (g_game.wsyncTimerMs >= 250.0f) {
                g_game.wsyncTimerMs = 0.0f;
                Net::Json ws = Net::Json::object();
                ws.set("levelIndex", g_game.levelIndex);
                ws.set("floorSeed", static_cast<int64_t>(g_game.floorSeed));
                ws.set("modifier", Data::modifierDef(g_game.floor.modifier).key);
                ws.set("hostGx", g_game.currentRoom->gx);
                ws.set("hostGy", g_game.currentRoom->gy);
                Net::Json rStates = Net::Json::array();
                for (int y = 0; y < 6; ++y) {
                    for (int x = 0; x < 6; ++x) {
                        const auto& r = g_game.floor.rooms[y][x];
                        if (!r.exists) continue;
                        Net::Json rj = Net::Json::object();
                        rj.set("gx", r.gx); rj.set("gy", r.gy);
                        rj.set("visited", r.visited); rj.set("cleared", r.cleared);
                        rj.set("doorsLocked", r.doorsLocked); rj.set("secretRevealed", r.secretRevealed);
                        rj.set("bossDefeated", r.bossDefeated); rj.set("puzzleSolved", r.puzzleSolved);
                        if (r.anvilUsed) rj.set("anvilUsed", true);
                        Net::Json bc = Net::Json::array();
                        for (const auto& ck : r.brokenCrates) bc.push(Net::Json(ck));
                        rj.set("brokenCrates", bc);
                        Net::Json ss = Net::Json::array();
                        for (const auto& st : r.shopStock) ss.push(Net::Json(st.sold));
                        rj.set("shopSold", ss);
                        if (!r.puzzleMirrors.empty()) {
                            Net::Json pm = Net::Json::array();
                            for (const auto& m : r.puzzleMirrors) {
                                Net::Json mj = Net::Json::object();
                                mj.set("id", m.id); mj.set("orientation", m.backslash ? "backslash" : "slash");
                                pm.push(mj);
                            }
                            rj.set("puzzleMirrors", pm);
                        }
                        if (!r.puzzleBlocks.empty()) {
                            Net::Json pb = Net::Json::array();
                            for (const auto& b : r.puzzleBlocks) {
                                Net::Json bj = Net::Json::object();
                                bj.set("id", b.id); bj.set("tx", b.tx); bj.set("ty", b.ty);
                                pb.push(bj);
                            }
                            rj.set("puzzleBlocks", pb);
                        }
                        Net::Json enj = Net::Json::array();
                        if (&r == g_game.currentRoom) {
                            for (const auto& e : g_game.enemies) {
                                Net::Json ej = Net::Json::object();
                                ej.set("uid", e.uid); ej.set("x", e.x); ej.set("y", e.y);
                                ej.set("hp", e.hp); ej.set("alive", e.alive && e.hp > 0.0f);
                                enj.push(ej);
                            }
                        } else {
                            for (const auto& e : r.enemies) {
                                Net::Json ej = Net::Json::object();
                                ej.set("uid", e.uid); ej.set("x", e.x); ej.set("y", e.y);
                                ej.set("hp", e.hp); ej.set("alive", e.alive);
                                enj.push(ej);
                            }
                            if (r.bossHp > 0.0f && !r.bossDefeated) {
                                Net::Json ej = Net::Json::object();
                                ej.set("uid", "boss"); ej.set("x", r.bossX); ej.set("y", r.bossY);
                                ej.set("hp", r.bossHp); ej.set("alive", true);
                                enj.push(ej);
                            }
                        }
                        rj.set("enemies", enj);
                        Net::Json lj = Net::Json::array();
                        for (const auto& l : r.loot) {
                            Net::Json o = Net::Json::object();
                            o.set("uid", l.uid);
                            static const char* kinds[] = { "shard", "item", "heart", "chest" };
                            o.set("kind", kinds[static_cast<int>(l.kind)]);
                            o.set("x", l.x); o.set("y", l.y);
                            if (!l.itemId.empty()) o.set("itemId", l.itemId);
                            o.set("uses", l.uses); o.set("amount", l.amount);
                            o.set("collected", l.collected);
                            lj.push(o);
                        }
                        rj.set("loot", lj);
                        rStates.push(rj);
                    }
                }
                ws.set("roomStates", rStates);
                Net::Json plArr = Net::Json::array();
                if (g_game.ownStateJson.isObject()) plArr.push(g_game.ownStateJson);
                for (const auto& kv : g_game.remoteStateJson)
                    if (g_net.findPlayer(kv.first)) plArr.push(kv.second);
                ws.set("players", plArr);
                g_net.broadcastWorldSync(ws);
            }
        }
    }
}

// Wandering Eye: nearest closed hidden room (BFS over opened passages), otherwise the floor's boss room.
// dir = direction to leave the start room by (or the cracked wall's direction when wall is set); false when there is nothing to point at.
struct EyeGoal { Direction dir = Direction::North; bool wall = false; bool hasNext = false; int nextGx = 0, nextGy = 0; };

static bool findWanderingEyeGoal(int gx, int gy, EyeGoal& out) {
    struct Step { Direction dir; int dx, dy; };
    static const Step steps[4] = { { Direction::North, 0, -1 }, { Direction::South, 0, 1 }, { Direction::East, 1, 0 }, { Direction::West, -1, 0 } };
    auto sideOpen = [](const RoomConnection& c, int i) { return i == 0 ? c.north : i == 1 ? c.south : i == 2 ? c.east : c.west; };
    auto secretOn = [](const RoomConnection& c, int i) { return i == 0 ? c.secretNorth : i == 1 ? c.secretSouth : i == 2 ? c.secretEast : c.secretWest; };
    auto closedSecret = [&](const RoomData& r) -> int {
        if (r.type == RoomType::Secret || r.secretRevealed || r.anvilWall) return -1;
        for (int i = 0; i < 4; ++i) if (secretOn(r.connections, i)) return i;
        return -1;
    };
    struct Node { int gx, gy, first, nx, ny; };
    for (int pass = 0; pass < 2; ++pass) {
        bool seen[6][6] = {};
        std::vector<Node> queue;
        queue.push_back({ gx, gy, -1, 0, 0 });
        seen[gy][gx] = true;
        for (size_t qi = 0; qi < queue.size(); ++qi) {
            const Node cur = queue[qi];
            const RoomData& r = g_game.floor.rooms[cur.gy][cur.gx];
            const bool goal = pass == 0 ? closedSecret(r) >= 0 : r.type == RoomType::Boss;
            if (goal) {
                if (pass == 0 && cur.first < 0) { out.dir = steps[closedSecret(r)].dir; out.wall = true; out.hasNext = false; return true; }
                if (cur.first < 0) return false;
                out.dir = steps[cur.first].dir; out.wall = false; out.hasNext = true; out.nextGx = cur.nx; out.nextGy = cur.ny;
                return true;
            }
            for (int i = 0; i < 4; ++i) {
                if (!(sideOpen(r.connections, i) || (secretOn(r.connections, i) && r.secretRevealed))) continue;
                const int nx = cur.gx + steps[i].dx, ny = cur.gy + steps[i].dy;
                if (nx < 0 || nx >= 6 || ny < 0 || ny >= 6 || seen[ny][nx] || !g_game.floor.rooms[ny][nx].exists) continue;
                seen[ny][nx] = true;
                queue.push_back({ nx, ny, cur.first < 0 ? i : cur.first, cur.first < 0 ? nx : cur.nx, cur.first < 0 ? ny : cur.ny });
            }
        }
    }
    return false;
}

// Soft purple glowing trail on the floor from each Wandering Eye holder towards the exit (or cracked wall) of the route
static void drawWanderingEyeTrailFrom(float sx, float sy, int gx, int gy) {
    const float now = g_game.visualMs;
    const float w = static_cast<float>(g_game.roomWidthPx), h = static_cast<float>(g_game.roomHeightPx);
    {
        EyeGoal goal;
        if (!findWanderingEyeGoal(gx, gy, goal)) return;
        float tx, ty;
        switch (goal.dir) {
            case Direction::North: tx = w * 0.5f; ty = 14.0f; break;
            case Direction::South: tx = w * 0.5f; ty = h - 14.0f; break;
            case Direction::West:  tx = 14.0f;    ty = h * 0.5f; break;
            default:               tx = w - 14.0f; ty = h * 0.5f; break;
        }
        if (!goal.wall) {
            // Hallway rooms can have several doors on one side: prefer the one that leads to the next room on the route
            const DoorZone* pick = nullptr;
            for (const auto& z : g_game.doorZones) {
                if (goal.hasNext && z.targetGx == goal.nextGx && z.targetGy == goal.nextGy) { pick = &z; break; }
            }
            if (!pick) for (const auto& z : g_game.doorZones) if (z.dir == goal.dir) { pick = &z; break; }
            if (pick) { tx = pick->x; ty = pick->y; }
        }
        const float dist = std::hypot(tx - sx, ty - sy);
        if (dist < 12.0f) return;
        const float ux = (tx - sx) / dist, uy = (ty - sy) / dist;
        const float spacing = 10.0f;
        const float phase = std::fmod(now * 0.02f, spacing);
        for (float d = 16.0f + phase; d < dist; d += spacing) {
            const float pulse = 0.6f + 0.4f * std::sin(now * 0.006f - d * 0.12f);
            const float x = std::round(sx + ux * d), y = std::round(sy + uy * d);
            g_gfx.fillCircle(x, y, 5.0f, 0x8b5cf6, 0.22f * pulse);
            g_gfx.fillCircle(x, y, 1.8f, 0xd8bfff, 0.75f * pulse);
        }
    }
}

static void drawWanderingEyeTrail() {
    if (g_game.isTutorial || g_game.transitioningLevel || !g_game.currentRoom) return;
    const int gx = g_game.currentRoom->gx, gy = g_game.currentRoom->gy;
    for (const auto& lp : g_game.localPlayers) {
        if (lp.state.downed) continue;
        const auto& item = lp.state.inventory[lp.state.activeSlot];
        if (!item.valid || item.id != "wandering_eye") continue;
        drawWanderingEyeTrailFrom(lp.state.x, lp.state.y, gx, gy);
    }
    // Remote players' eyes are visible to everyone in the room
    for (const auto& kv : g_game.remotePlayers) {
        const auto& rp = kv.second;
        if (rp.snap.downed || rp.snap.gx != gx || rp.snap.gy != gy) continue;
        const int slot = rp.snap.activeSlot;
        if (slot < 0 || slot >= static_cast<int>(rp.snap.inventory.size())) continue;
        const auto& item = rp.snap.inventory[slot];
        if (!item.valid || item.id != "wandering_eye") continue;
        drawWanderingEyeTrailFrom(rp.displayX, rp.displayY, gx, gy);
    }
}

static void drawWardRing(float x, float y) {
    g_gfx.fillCircle(x, y, 13.0f, 0x6ef3ff, 0.12f);
    g_gfx.strokeCircle(x, y, 13.0f, 1.0f, 0x6ef3ff, 0.85f);
}

static void drawHeldBeam(float x, float y, float ex, float ey) {
    g_gfx.drawLine(x, y, ex, ey, 7.0f, 0xff9f1c, 0.38f);
    g_gfx.drawLine(x, y, ex, ey, 4.0f, 0xffe066, 0.85f);
    g_gfx.drawLine(x, y, ex, ey, 1.8f, 0xffffff, 1.0f);
    g_gfx.fillCircle(ex, ey, 4.5f, 0xffe066, 0.85f);
    g_gfx.fillCircle(ex, ey, 2.2f, 0xffffff, 1.0f);
}

// A teammate's Haunter's Eye, stopping at the first wall, crate or enemy like the local one
static void drawRemoteBeam(const RemotePlayerState& rp) {
    const float c = std::cos(rp.beamAngle), s = std::sin(rp.beamAngle);
    float ex = rp.displayX, ey = rp.displayY;
    bool hit = false;
    for (float d = 8.0f; d <= rp.beamRange && !hit; d += 4.0f) {
        ex = rp.displayX + c * d;
        ey = rp.displayY + s * d;
        hit = isWallSolid(ex, ey);
        for (const auto& cr : g_game.crates) hit = hit || (cr.alive && std::fabs(ex - cr.x) < 8.5f && std::fabs(ey - cr.y) < 8.5f);
        for (const auto& e : g_game.enemies) hit = hit || (e.alive && dist2(ex, ey, e.x, e.y) < (e.isBoss ? 14.0f : 9.0f));
    }
    drawHeldBeam(rp.displayX, rp.displayY, ex, ey);
}

void renderGame() {
    if (!g_game.currentRoom) return;
    const auto& room = *g_game.currentRoom;
    const auto& biome = Data::BIOMES[std::min(g_game.levelIndex, Data::BIOME_COUNT - 1)];
    const auto& tpl = Data::ROOM_TEMPLATES[room.templateId % 6];

    float sx = 0.0f, sy = 0.0f;
    if (g_game.shakeMs > 0.0f) {
        sx = (static_cast<float>(std::rand() % 200) * 0.01f - 1.0f) * g_game.shakeIntensity;
        sy = (static_cast<float>(std::rand() % 200) * 0.01f - 1.0f) * g_game.shakeIntensity;
    }
    g_gfx.setWorldSpace(g_game.camX + sx, g_game.camY + sy, g_game.camZoom);

    int wTiles = room.widthTiles;
    int hTiles = room.heightTiles;

    // Phaser y-sorts walls, crates, pillars, enemies and players by depth 6 + y/1000; mirror that with a draw queue
    struct DepthItem { float key; std::function<void()> fn; };
    std::vector<DepthItem> dq;
    auto queueDraw = [&dq](float key, std::function<void()> fn) { dq.push_back({ key, std::move(fn) }); };

    // 1. Floor tiles
    std::vector<uint8_t> solidGrid(static_cast<size_t>(wTiles * hTiles), 0);
    for (const auto& t : g_game.solidWallTiles)
        if (t.first >= 0 && t.first < wTiles && t.second >= 0 && t.second < hTiles) solidGrid[t.second * wTiles + t.first] = 1;
    for (int ty = 0; ty < hTiles; ++ty) {
        for (int tx = 0; tx < wTiles; ++tx) {
            bool border = (tx == 0 || tx == wTiles - 1 || ty == 0 || ty == hTiles - 1);
            bool checker = ((tx + ty) % 2 == 0);
            uint32_t col = (room.isTestRoom && tx >= 21) ? (checker ? 0x261522u : 0x2e1a29u)
                                                         : (checker ? biome.floorDark : biome.floorLight);
            if (border) col = biome.floorLight; // open doorway tiles
            g_gfx.fillRect(tx * 16.0f, ty * 16.0f, 16.0f, 16.0f, col);
            if (!border && g_game.levelIndex == 6 && ((tx * 37 + ty * 19) % 7 == 0)) {
                g_gfx.fillRect(tx * 16.0f + 3, ty * 16.0f + 5, 6, 1, 0x140a26, 0.85f);
                g_gfx.fillRect(tx * 16.0f + 7, ty * 16.0f + 6, 1, 5, 0x140a26, 0.85f);
                g_gfx.fillRect(tx * 16.0f + 4, ty * 16.0f + 6, 3, 1, 0x020105, 0.9f);
            }
        }
    }

    if (startPlatformActive(room)) {
        float shx, shy;
        healingShrinePos(room, shx, shy);
        drawSpawnPlatform(biome, g_game.levelIndex, shx, shy + 4.0f);
    }

    // 2. Doors (unlocked yellow arrows) & locked iron bars
    for (const auto& d : g_game.doorZones) {
        bool closed = room.doorsLocked || (d.isBossGate && !areAllLevel7ChambersCleared());
        if (!closed) {
            float cx = d.x, cy = d.y;
            if (d.dir == Direction::North) {
                g_gfx.fillRect(cx - 1, cy, 2, 4, 0xffe066, 0.92f);
                g_gfx.fillTriangle(cx, cy - 4, cx - 4, cy, cx + 4, cy, 0xffe066, 0.92f);
            } else if (d.dir == Direction::South) {
                g_gfx.fillRect(cx - 1, cy - 4, 2, 4, 0xffe066, 0.92f);
                g_gfx.fillTriangle(cx, cy + 4, cx - 4, cy, cx + 4, cy, 0xffe066, 0.92f);
            } else if (d.dir == Direction::West) {
                g_gfx.fillRect(cx, cy - 1, 4, 2, 0xffe066, 0.92f);
                g_gfx.fillTriangle(cx - 4, cy, cx, cy - 4, cx, cy + 4, 0xffe066, 0.92f);
            } else {
                g_gfx.fillRect(cx - 4, cy - 1, 4, 2, 0xffe066, 0.92f);
                g_gfx.fillTriangle(cx + 4, cy, cx, cy - 4, cx, cy + 4, 0xffe066, 0.92f);
            }
        }
    }

    // 3. Hazards (animated lava/acid) & Spikes & Slime splatters & Comet trail
    int lavaFrame = (static_cast<int>(g_game.visualMs / 360.0f) % 2);
    for (const auto& h : g_game.hazards) {
        const char* tkey = isAcidLavaFloor()
            ? (lavaFrame ? "tile_acid_1" : "tile_acid_0")
            : (lavaFrame ? "tile_lava_1" : "tile_lava_0");
        g_gfx.drawSpriteKey(tkey, h.x, h.y);
        float ga = 0.22f + 0.1f * std::sin(g_game.visualMs * 0.004f + h.phase);
        g_gfx.drawSprite(Assets::TexId::glow_soft, h.x, h.y, 0, 0.95f, 0.95f, 0.0f,
                         isAcidLavaFloor() ? 0x66ff33u : 0xff6b1au, ga, false, 0.5f, 0.5f, BlendMode::Additive);
    }
    for (const auto& s : g_game.spikes) {
        // Mirrors Phaser: tinted idle while arming, mid only for the last 160ms; mid again for the last 140ms of the extended phase
        Assets::TexId sid = Assets::TexId::obj_spike_idle;
        bool armingTint = false;
        if (s.state == 1) {
            if (s.timerMs <= 160.0f) sid = Assets::TexId::obj_spike_mid;
            else armingTint = true;
        } else if (s.state == 2) {
            sid = (s.timerMs <= 140.0f) ? Assets::TexId::obj_spike_mid : Assets::TexId::obj_spike_active;
        }
        g_gfx.drawSprite(sid, s.x, s.y, 0, 1.0f, 1.0f, 0.0f, armingTint ? 0xffe066u : 0xffffffu);
    }
    for (const auto& sp : g_game.slimeSplatters) {
        g_gfx.fillCircle(sp.x, sp.y, sp.radius, sp.fromEnemy ? 0xa6ff4du : 0x66ff33u, 0.45f);
    }
    for (const auto& cn : g_game.cometNodes) {
        float a = std::min(1.0f, std::max(0.0f, cn.lifeMs / 400.0f));
        g_gfx.fillCircle(cn.x, cn.y, 2.8f, 0xffd275, 0.35f * a);
        g_gfx.fillCircle(cn.x, cn.y, 1.6f, 0xffe066, 0.9f * a);
        g_gfx.fillCircle(cn.x, cn.y, 0.8f, 0xffffff, 0.95f * a);
    }

    renderScriptFx(0);

    // 4. Puzzle floor elements
    for (const auto& pl : room.puzzlePlates) {
        float px = pl.tx * 16.0f + 8.0f, py = pl.ty * 16.0f + 8.0f;
        g_gfx.drawSprite(pl.activated ? Assets::TexId::obj_plate_lit : Assets::TexId::obj_plate, px, py);
        g_gfx.drawText(px, py - 12.0f, std::to_string(pl.order), 8.0f, 0xffe066, 0.5f, 0.5f);
    }
    if (room.hasBeam) {
        if (g_game.mirrorBeamPts.size() >= 2) {
            uint32_t bc = g_game.mirrorBeamLit ? 0x66ffd9u : 0x6ef3ffu;
            for (size_t i = 1; i < g_game.mirrorBeamPts.size(); ++i) {
                g_gfx.drawLine(g_game.mirrorBeamPts[i-1].first, g_game.mirrorBeamPts[i-1].second,
                               g_game.mirrorBeamPts[i].first, g_game.mirrorBeamPts[i].second, 3.5f, bc, 0.35f);
                g_gfx.drawLine(g_game.mirrorBeamPts[i-1].first, g_game.mirrorBeamPts[i-1].second,
                               g_game.mirrorBeamPts[i].first, g_game.mirrorBeamPts[i].second, 1.2f, 0xffffff, 0.95f);
            }
        }
        g_gfx.drawSprite(Assets::TexId::obj_emitter, room.beamEmitterTx * 16.0f + 8.0f, room.beamEmitterTy * 16.0f + 8.0f);
        g_gfx.drawSprite(room.puzzleSolved ? Assets::TexId::obj_beam_target_lit : Assets::TexId::obj_beam_target,
                         room.beamTargetTx * 16.0f + 8.0f, room.beamTargetTy * 16.0f + 8.0f);
        for (const auto& m : room.puzzleMirrors) {
            g_gfx.drawSprite(m.backslash ? Assets::TexId::obj_mirror_backslash : Assets::TexId::obj_mirror_slash,
                             m.tx * 16.0f + 8.0f, m.ty * 16.0f + 8.0f);
        }
    }
    if (room.hasBlockPuzzle) {
        for (const auto& g : room.puzzleGoals) {
            bool occ = false;
            for (const auto& b : room.puzzleBlocks) if (b.tx == g.tx && b.ty == g.ty) occ = true;
            g_gfx.drawSprite(occ ? Assets::TexId::obj_block_goal_lit : Assets::TexId::obj_block_goal,
                             g.tx * 16.0f + 8.0f, g.ty * 16.0f + 8.0f);
        }
        g_gfx.drawSprite(Assets::TexId::obj_reset_rune, room.blockResetTx * 16.0f + 8.0f, room.blockResetTy * 16.0f + 8.0f);
        g_gfx.drawText(room.blockResetTx * 16.0f + 8.0f, room.blockResetTy * 16.0f - 4.0f, "RST", 8.0f, 0xff75c3, 0.5f, 0.5f);
        for (const auto& b : room.puzzleBlocks) {
            float bx, by;
            b.drawPos(g_game.elapsedMs, bx, by);
            queueDraw(by + 4.0f, [bx, by]() {
                g_gfx.drawSprite(Assets::TexId::obj_push_block, bx, by);
            });
        }
    }
    for (const auto& l : room.puzzleLights) {
        g_gfx.drawSprite(l.lit ? Assets::TexId::obj_plate_lit : Assets::TexId::obj_plate, l.tx * 16.0f + 8.0f, l.ty * 16.0f + 8.0f);
    }
    if (!room.simonRunes.empty()) {
        g_gfx.drawSprite(Assets::TexId::obj_reset_rune, 88.0f, 88.0f, 0, 1.0f, 1.0f, 0.0f, 0x66ffd9);
        g_gfx.drawText(88.0f, 76.0f, "PLAY", 8.0f, 0x66ffd9, 0.5f, 0.5f);
        for (const auto& sr : room.simonRunes) {
            bool lit = (g_game.simonFlashRune == sr.idx);
            g_gfx.drawSprite(lit ? Assets::TexId::obj_plate_lit : Assets::TexId::obj_plate,
                             sr.tx * 16.0f + 8.0f, sr.ty * 16.0f + 8.0f, 0, 1.0f, 1.0f, 0.0f, sr.color);
        }
    }

    // 5. Tutorial labels & Test room labels
    if (room.isTutorialRoom) {
        const char* atk = InputManager::actionText(g_game.curActor().scheme, GameAction::Attack);
        const char* dg  = InputManager::actionText(g_game.curActor().scheme, GameAction::Dodge);
        const char* it  = InputManager::actionText(g_game.curActor().scheme, GameAction::Interact);
        const char* dr  = InputManager::actionText(g_game.curActor().scheme, GameAction::Drop);
        const char* mp  = InputManager::actionText(g_game.curActor().scheme, GameAction::Map);
        const char* ps  = InputManager::actionText(g_game.curActor().scheme, GameAction::Pause);
        switch (room.tutorialStep) {
            case 0:
                g_gfx.drawText(88, 24, "1. MOVEMENT", 6, 0x66ffd9, 0.5f, 0.5f);
                g_gfx.drawText(88, 38, "D-PAD / L-STICK TO MOVE", 6, 0xffffff, 0.5f, 0.5f);
                g_gfx.drawText(88, 128, std::string("MAP: ") + mp + " | PAUSE: " + ps, 6, 0xb8a1ff, 0.5f, 0.5f);
                g_gfx.drawText(88, 142, "WALK EAST TO CONTINUE ->", 6, 0xffe066, 0.5f, 0.5f);
                break;
            case 1:
                g_gfx.drawText(88, 24, "2. MELEE COMBAT", 6, 0x66ffd9, 0.5f, 0.5f);
                g_gfx.drawText(88, 38, std::string("ATTACK DUMMY: ") + atk, 6, 0xffe066, 0.5f, 0.5f);
                g_gfx.drawText(88, 142, "DEFEAT FOES TO UNLOCK DOORS", 6, 0xffffff, 0.5f, 0.5f);
                break;
            case 2:
                g_gfx.drawText(88, 24, "3. SHOP & SHRINE", 6, 0x66ffd9, 0.5f, 0.5f);
                g_gfx.drawText(64, 54, std::string("SHOP [") + it + "]", 6, 0xffe066, 0.5f, 0.5f);
                g_gfx.drawText(116, 86, std::string("HEAL [") + it + "]", 6, 0x66ffd9, 0.5f, 0.5f);
                g_gfx.drawText(88, 144, "BUY THE BOW FROM MIMI!", 6, 0xb8a1ff, 0.5f, 0.5f);
                break;
            case 3:
                g_gfx.drawText(56, 24, "4. RANGED COMBAT", 6, 0x66ffd9, 0.5f, 0.5f);
                g_gfx.drawText(56, 36, "EQUIP BOW & SHOOT", 6, 0xffe066, 0.5f, 0.5f);
                g_gfx.drawText(56, 144, "SHOOT ACROSS LAVA!", 6, 0xb8a1ff, 0.5f, 0.5f);
                break;
            case 4:
                g_gfx.drawText(88, 24, "5. CRATES, DODGE & TRAPS", 6, 0x66ffd9, 0.5f, 0.5f);
                g_gfx.drawText(88, 36, std::string("SMASH CRATES (") + atk + ") FOR SHARDS", 6, 0xffe066, 0.5f, 0.5f);
                g_gfx.drawText(88, 132, std::string("DODGE: ") + dg + " | DROP: " + dr, 6, 0xffffff, 0.5f, 0.5f);
                g_gfx.drawText(88, 144, "AVOID LAVA & SPIKES!", 6, 0xff8fab, 0.5f, 0.5f);
                break;
            case 5:
                g_gfx.drawText(88, 24, "6. REAL COMBAT", 6, 0x66ffd9, 0.5f, 0.5f);
                g_gfx.drawText(88, 36, "DODGE SHOTS & DEFEAT FOES!", 6, 0xffe066, 0.5f, 0.5f);
                break;
            case 6:
                g_gfx.drawText(88, 24, "7. DUNGEON PUZZLES", 6, 0x66ffd9, 0.5f, 0.5f);
                g_gfx.drawText(88, 36, "STEP PLATES: 1 -> 2 -> 3", 6, 0xffe066, 0.5f, 0.5f);
                break;
            case 7:
                g_gfx.drawText(88, 24, "8. SECRET PASSAGES", 6, 0x66ffd9, 0.5f, 0.5f);
                g_gfx.drawText(88, 38, "THROW STAR BOMB AT", 6, 0xffe066, 0.5f, 0.5f);
                g_gfx.drawText(88, 50, "CRACKED EAST WALL ->", 6, 0xffe066, 0.5f, 0.5f);
                break;
            case 8:
                g_gfx.drawText(88, 24, "9. FINAL TRIAL", 6, 0x66ffd9, 0.5f, 0.5f);
                g_gfx.drawText(88, 36, "DEFEAT FOES TO OPEN EXIT!", 6, 0xffe066, 0.5f, 0.5f);
                break;
        }
    }
    if (room.isTestRoom) {
        g_gfx.fillCircle(15 * 16 + 8, 26 * 16 + 8, 12.0f, 0x16a34a, 0.35f);
        g_gfx.strokeCircle(15 * 16 + 8, 26 * 16 + 8, 12.0f, 1.0f, 0x66ffd9, 0.9f);
        g_gfx.drawText(15 * 16 + 8, 26 * 16 - 8, "HEAL", 8.0f, 0x66ffd9, 0.5f, 0.5f);
        g_gfx.drawText(22, 16 * 16 + 8, "EXIT", 8.0f, 0x66ffd9, 0.0f, 0.5f);
    }

    // 6. 2.5D Walls + Secret cracks + Boss Gate + Crates + Pillars + Special Room Objects
    for (const auto& wt : g_game.solidWallTiles) {
      queueDraw(wt.second * 16.0f + 12.0f, [&, wt]() {
        const auto& t = wt;
        float x0 = t.first * 16.0f, y0 = t.second * 16.0f;
        bool hasBelow = (t.second + 1 < hTiles) && solidGrid[(t.second + 1) * wTiles + t.first];
        bool borderTile = (t.first == 0 || t.first == wTiles - 1 || t.second == 0 || t.second == hTiles - 1);
        bool divider = room.isTestRoom && t.first == 20;
        float inset = (borderTile || divider) ? 1.0f : 2.0f;
        bool accent = false;
        if (room.type == RoomType::Puzzle || room.type == RoomType::Secret || room.type == RoomType::Maze) {
            for (const auto& o : room.puzzleObstacles) if (o == t) { accent = true; break; }
        }
        g_gfx.fillRect(x0, y0, 16.0f, 16.0f, biome.wallDark);
        g_gfx.fillRect(x0 + inset, y0 + 1.0f, 16.0f - inset * 2.0f, hasBelow ? 14.0f : 10.0f, biome.wallTop);
        if (accent) g_gfx.fillRect(x0 + 6.0f, y0 + 4.0f, 4.0f, 4.0f, biome.accent, 0.45f);

        for (const auto& hd : room.hallwayDoors) {
            if (hd.tx == t.first && hd.ty == t.second && hd.isBossGate && !areAllLevel7ChambersCleared()) {
                g_gfx.fillRect(x0 + 4.0f, y0 + 3.0f, 8.0f, 10.0f, 0xff8c1a, 0.75f);
                g_gfx.fillRect(x0 + 6.0f, y0 + 5.0f, 4.0f, 6.0f, 0x0b0917, 0.9f);
            }
        }
        if (room.hallwayDoors.empty()) {
            const auto& c = room.connections;
            bool isSecret = ((t.second == 0 && t.first == 5 && c.secretNorth && !room.secretRevealed) ||
                             (t.second == hTiles - 1 && t.first == 5 && c.secretSouth && !room.secretRevealed) ||
                             (t.first == 0 && t.second == 5 && c.secretWest && !room.secretRevealed) ||
                             (t.first == wTiles - 1 && t.second == 5 && c.secretEast && !room.secretRevealed));
            if (isSecret && room.anvilWall) {
                g_gfx.fillRect(x0, y0, 16.0f, 16.0f, 0x1f2937);
                g_gfx.fillRect(x0 + 1.0f, y0 + 1.0f, 14.0f, 14.0f, 0x6b7280);
                g_gfx.fillRect(x0 + 1.0f, y0 + 1.0f, 14.0f, 1.0f, 0x9ca3af);
                g_gfx.fillRect(x0 + 1.0f, y0 + 1.0f, 1.0f, 14.0f, 0x9ca3af);
                g_gfx.fillRect(x0 + 7.0f, y0 + 1.0f, 2.0f, 14.0f, 0x374151);
                g_gfx.fillRect(x0 + 1.0f, y0 + 7.0f, 14.0f, 2.0f, 0x374151);
                g_gfx.fillRect(x0 + 3.0f, y0 + 3.0f, 2.0f, 2.0f, 0xd1d5db);
                g_gfx.fillRect(x0 + 11.0f, y0 + 3.0f, 2.0f, 2.0f, 0xd1d5db);
                g_gfx.fillRect(x0 + 3.0f, y0 + 11.0f, 2.0f, 2.0f, 0xd1d5db);
                g_gfx.fillRect(x0 + 11.0f, y0 + 11.0f, 2.0f, 2.0f, 0xd1d5db);
            } else if (isSecret) {
                static const int8_t crackPts[][2] = {{8,0},{8,1},{8,2},{7,3},{8,3},{7,4},{8,4},{8,5},{9,5},{8,6},{9,6},{9,7},{10,7},{9,8},{8,9},{9,9},{7,10},{8,10},{7,11},{6,12},{7,12},{6,13},{5,14},{5,15},{6,4},{5,5},{4,5},{3,6},{2,6},{1,7},{0,7},{11,8},{12,8},{13,9},{14,10},{15,10},{6,10},{5,11},{4,11},{3,12},{2,13},{1,13},{10,5},{11,4},{12,4},{13,3},{14,3}};
                static const int8_t rubblePts[][2] = {{6,2},{10,12},{12,6},{3,9},{11,11},{5,3}};
                for (const auto& rp : rubblePts) g_gfx.fillRect(x0 + rp[0], y0 + rp[1], 1.0f, 1.0f, 0xe5e7eb, 0.45f);
                for (const auto& cp : crackPts) g_gfx.fillRect(x0 + (cp[0] < 15 ? cp[0] + 1 : 15), y0 + cp[1], 1.0f, 1.0f, biome.accent, 0.6f);
                for (const auto& cp : crackPts) g_gfx.fillRect(x0 + cp[0], y0 + cp[1], 1.0f, 1.0f, 0x0b0917, 0.9f);
            }
        }
      });
    }
    for (const auto& pil : room.pillars) {
      queueDraw(pil.ty * 16.0f + 20.0f, [&, pil]() {
        float px = pil.tx * 16.0f, py = pil.ty * 16.0f;
        g_gfx.fillRect(px + 3, py + 4, 30, 30, 0x040308, 0.55f);
        if (!pil.used) {
            g_gfx.fillRect(px + 2, py + 24, 28, 7, 0x94a3b8);
            g_gfx.fillRect(px + 4, py + 22, 24, 3, 0xcbd5e1);
            g_gfx.fillRect(px + 6, py + 8, 20, 15, 0xdbeafe);
            g_gfx.fillRect(px + 9, py + 9, 2, 13, 0x94a3b8);
            g_gfx.fillRect(px + 15, py + 9, 2, 13, 0x94a3b8);
            g_gfx.fillRect(px + 21, py + 9, 2, 13, 0x94a3b8);
            g_gfx.fillRect(px + 2, py + 2, 28, 6, 0xf8fafc);
            g_gfx.fillRect(px + 3, py + 6, 4, 3, 0x64748b);
            g_gfx.fillRect(px + 25, py + 6, 4, 3, 0x64748b);
            g_gfx.fillRect(px + 14, py + 13, 4, 6, 0x66ffd9, 0.9f);
            g_gfx.fillRect(px + 15, py + 14, 2, 4, 0xffe066, 0.95f);
        } else {
            g_gfx.fillRect(px + 2, py + 24, 28, 7, 0x64748b);
            g_gfx.fillRect(px + 4, py + 22, 24, 3, 0x94a3b8);
            g_gfx.fillRect(px + 6, py + 14, 19, 9, 0x94a3b8);
            g_gfx.fillRect(px + 7, py + 11, 7, 4, 0x94a3b8);
            g_gfx.fillRect(px + 18, py + 12, 6, 3, 0x94a3b8);
            g_gfx.fillRect(px + 10, py + 15, 2, 7, 0x1e293b);
            g_gfx.fillRect(px + 16, py + 14, 2, 8, 0x1e293b);
            g_gfx.fillRect(px + 12, py + 18, 4, 1, 0x1e293b);
            g_gfx.fillRect(px + 1, py + 28, 4, 3, 0xcbd5e1);
            g_gfx.fillRect(px + 26, py + 27, 5, 4, 0xcbd5e1);
            g_gfx.fillRect(px + 13, py + 29, 4, 2, 0xcbd5e1);
            g_gfx.fillRect(px + 4, py + 19, 3, 3, 0x64748b);
        }
      });
    }
    for (const auto& c : g_game.crates) {
        if (c.alive) queueDraw(c.y + 4.0f, [cx = c.x, cy = c.y]() { g_gfx.drawSprite(Assets::TexId::obj_crate, cx, cy); });
    }

    // Locked doors visual, y-sorted like crates so actors below a gate draw in front of it and actors above it behind it
    for (const auto& d : g_game.doorZones) {
      bool closed = room.doorsLocked || (d.isBossGate && !areAllLevel7ChambersCleared());
      if (closed) queueDraw(d.y + d.h * 0.5f, [d]() {
        {
            float x0 = std::round(d.x - d.w * 0.5f), y0 = std::round(d.y - d.h * 0.5f);
            float w = std::round(d.w), h = std::round(d.h);
            g_gfx.fillRect(x0, y0, w, h, 0x100d24, 0.72f);
            g_gfx.strokeRect(x0 + 0.5f, y0 + 0.5f, w - 1.0f, h - 1.0f, 1.0f, 0x334155);
            if (d.dir == Direction::North || d.dir == Direction::South) {
                float barY = y0 + 2.0f, barH = std::max(4.0f, h - 4.0f);
                g_gfx.fillRect(x0 + 1.0f, std::round(d.y - 1.0f), w - 2.0f, 2.0f, 0x64748b);
                for (float bx = x0 + 2.0f; bx <= x0 + w - 3.0f; bx += 4.0f) {
                    g_gfx.fillRect(bx, barY, 2.0f, barH, 0x475569);
                    g_gfx.fillRect(bx, barY, 1.0f, barH, 0x94a3b8);
                }
            } else {
                float barX = x0 + 2.0f, barW = std::max(4.0f, w - 4.0f);
                g_gfx.fillRect(std::round(d.x - 1.0f), y0 + 1.0f, 2.0f, h - 2.0f, 0x64748b);
                for (float by = y0 + 2.0f; by <= y0 + h - 3.0f; by += 4.0f) {
                    g_gfx.fillRect(barX, by, barW, 2.0f, 0x475569);
                    g_gfx.fillRect(barX, by, barW, 1.0f, 0x94a3b8);
                }
            }
        }
      });
    }

    // Wandering Eye trail: above floor objects, loot and NPCs (key 0), below walls, crates, blocks, players, enemies and projectiles
    queueDraw(1.0f, []() { drawWanderingEyeTrail(); });

    // Umbral Lance charges (above players and enemies, like Phaser depth 12)
    for (auto& lp : g_game.localPlayers) {
        if (lp.lanceChargeMs > 0.0f) queueDraw(4500.0f, [&lp]() { drawLanceShape(lp.state.x, lp.state.y, lp.lanceAngle, lp.lanceTrail); });
    }
    if (!g_game.remoteLances.empty()) queueDraw(4500.0f, []() { drawRemoteLances(); });

    // Special objects (depth 6)
    if (room.type == RoomType::Merchant) {
        queueDraw(0.0f, [&]() {
            const float mx = room.isTutorialRoom ? 64.0f : 88.0f;
            if (clampMerchantId(room.merchantId) == 0) g_gfx.drawSprite(Assets::TexId::obj_merchant, mx, 76.0f);
            else drawMerchantVariant(g_gfx, room.merchantId, mx, 76.0f);
        });
    }
    if (room.type == RoomType::Healing || room.chamberShrine || (room.isTutorialRoom && room.tutorialStep == 2) || startPlatformActive(room)) {
      queueDraw(0.0f, [&]() {
        float sx0, sy0;
        healingShrinePos(room, sx0, sy0);
        drawStoneSprite(false, g_game.levelIndex, sx0, sy0,
                        hasActorUsedHealing(room, g_game.curPlayer().id) ? 0.45f : 1.0f);
      });
    }
    if (room.type == RoomType::Event) {
        queueDraw(0.0f, [&]() {
            drawStoneSprite(true, g_game.levelIndex, 88.0f, 84.0f,
                            hasActorUsedEvent(room, g_game.curPlayer().id) ? 0.45f : 1.0f);
        });
    }
    if (room.type == RoomType::Anvil) {
        queueDraw(0.0f, [&]() { drawAnvilSprite(88.0f, 84.0f, room.anvilUsed ? 0.45f : 1.0f); });
    }
    if (room.type == RoomType::Boss && room.bossDefeated) {
        float cx = std::round(g_game.roomWidthPx * 0.5f), cy = std::round(g_game.roomHeightPx * 0.5f);
        queueDraw(-2000.0f, [cx, cy]() {
            g_gfx.drawSprite(Assets::TexId::glow_soft, cx, cy, 0, 1.8f, 1.8f, 0.0f, 0x66ffd9, 0.4f, false, 0.5f, 0.5f, BlendMode::Additive);
        });
        queueDraw(-1000.0f, [cx, cy]() {
            g_gfx.drawSprite(Assets::TexId::obj_portal, cx, cy, 0, 1.0f, 1.0f, g_game.visualMs * 0.0015f);
        });
    }

    // Props (depth 4; additive glows at depth 15 are drawn after everything else)
    std::vector<std::tuple<float, float, uint32_t, float>> propGlows;
    if (room.hallwayDoors.empty() && !room.isTestRoom && !room.isTutorialRoom) {
        for (const auto& pr : tpl.props) {
            if (g_game.levelIndex == 6 && !pr.isLantern) continue;
            float px = pr.tx * 16.0f + 8.0f, py = pr.ty * 16.0f + 8.0f;
            queueDraw(-2000.0f, [px, py, lantern = pr.isLantern]() {
                if (!lantern && g_game.levelIndex >= 1 && g_game.levelIndex <= 5) { drawDecoProp(g_game.levelIndex, px, py); return; }
                g_gfx.drawSprite(lantern ? Assets::TexId::prop_lantern : Assets::TexId::prop_mushroom, px, py);
            });
            propGlows.emplace_back(px, py,
                                   (g_game.levelIndex == 6) ? 0x4c1d95u : (pr.isLantern ? 0xffd275u : biome.accent),
                                   (g_game.levelIndex == 6) ? 0.16f : 0.28f);
        }
    }

    // Level 7 hallway sconces
    if (g_game.levelIndex == 6 && room.gx == 0 && room.gy == 1) {
        for (int stx : { 4, 11, 18, 25, 32 }) {
            float sx0 = stx * 16.0f + 8.0f;
            g_gfx.fillRect(sx0 - 2, 12, 4, 4, 0xff8c1a, 0.85f);
            g_gfx.fillRect(sx0 - 2, g_game.roomHeightPx - 16.0f, 4, 4, 0xff8c1a, 0.85f);
            g_gfx.drawSprite(Assets::TexId::glow_soft, sx0, 14.0f, 0, 0.9f, 0.9f, 0.0f, 0xff8c1a, 0.24f, false, 0.5f, 0.5f, BlendMode::Additive);
            g_gfx.drawSprite(Assets::TexId::glow_soft, sx0, g_game.roomHeightPx - 14.0f, 0, 0.9f, 0.9f, 0.0f, 0xff8c1a, 0.24f, false, 0.5f, 0.5f, BlendMode::Additive);
        }
    }

    // 7. Loot (depth 6)
    for (const auto& l : g_game.loot) {
        if (l.collected && l.kind != LootSpawnState::Kind::Chest) continue;
        std::string key = "item_shard";
        if (l.kind == LootSpawnState::Kind::Heart) key = "item_heart";
        else if (l.kind == LootSpawnState::Kind::Chest) key = l.collected ? "obj_chest_open" : "obj_chest_closed";
        else if (l.kind == LootSpawnState::Kind::Item && !l.itemId.empty()) key = "item_" + l.itemId;
        queueDraw(0.0f, [key, x = l.x, y = l.y]() { g_gfx.drawSpriteKey(key.c_str(), x, y); });
    }

    // 8. Summoned Skeletons, Pets, Players, Remote Players
    for (const auto& sk : g_game.skeletons) {
        if (!sk.alive) continue;
        int f = (static_cast<int>(g_game.elapsedMs / 240.0f) % 2);
        queueDraw(3000.0f, [f, x = sk.x, y = sk.y, flip = sk.flipX, hit = sk.hitFlashMs > 0.0f]() {
            g_gfx.drawSprite(Assets::TexId::ally_skeleton, x, y, f, 1.0f, 1.0f, 0.0f,
                             hit ? 0xff5d8fu : 0xffffffu, 1.0f, flip);
        });
    }

    auto queuePet = [&queueDraw](const ActivePet& pet) {
        queueDraw(2000.0f, [&pet]() {
            float shadowScale = std::max(0.55f, 1.0f - pet.z * 0.045f);
            g_gfx.fillEllipse(pet.x, pet.y + 5.0f, 9.0f * pet.def->scale * 0.5f * shadowScale, 4.0f * pet.def->scale * 0.5f * shadowScale, 0x0b0917, 0.45f);
        });
        queueDraw(pet.z > 3.0f ? 5000.0f : pet.y + 4.0f, [&pet]() {
            std::string ptex = std::string("pet_") + pet.def->id;
            std::string pid = pet.def->id;
            float alpha = (pid == "phantom_kitty" || pid == "starlight_wisp") ? 0.86f : 1.0f;
            g_gfx.drawSpriteKey(ptex.c_str(), pet.x, pet.y - pet.z + pet.visualY, pet.frame, pet.def->scale, pet.def->scale,
                                0.0f, 0xffffff, alpha, pet.facingLeft);
        });
    };
    if (g_game.playerPet.active && g_game.playerPet.def) queuePet(g_game.playerPet);

    // Remote Players
    for (const auto& kv : g_game.remotePlayers) {
        const auto& rp = kv.second;
        if (rp.snap.gx != room.gx || rp.snap.gy != room.gy) continue;
        if (rp.pet.active && rp.pet.def) queuePet(rp.pet);
        for (const auto& sk : rp.skeletons) {
            int f = (static_cast<int>(g_game.elapsedMs / 240.0f) % 2);
            queueDraw(3000.0f, [f, x = sk.x, y = sk.y, flip = sk.flipX]() {
                g_gfx.drawSprite(Assets::TexId::ally_skeleton, x, y, f, 1.0f, 1.0f, 0.0f, 0xffffffu, 1.0f, flip);
            });
        }
        if (rp.reviveAnimMs > 0.0f) continue;
        if (!rp.snap.downed) {
            queueDraw(5000.0f, [&rp]() {
                if (StatusEffects::has(rp.snap.statusEffects, StatusEffectId::Starward)) drawWardRing(rp.displayX, rp.displayY);
                if (rp.beamMs > 0.0f) drawRemoteBeam(rp);
            });
        }
        queueDraw(rp.displayY + 6.0f - 0.001f, [&rp]() { drawPlayerCape(rp.cape, rp.snap); });
        if (!rp.snap.downed && rp.snap.paletteId == "flames") {
            queueDraw(rp.displayY + 6.0f - 0.0004f, [&rp]() { drawPlayerFlames(rp.snap, rp.displayX, rp.displayY, false); });
            queueDraw(rp.displayY + 6.0f + 0.0004f, [&rp]() { drawPlayerFlames(rp.snap, rp.displayX, rp.displayY, true); });
        }
        queueDraw(rp.snap.downed ? -3000.0f : rp.displayY + 6.0f, [&rp]() {
        int frame = rp.snap.downed ? 5 : (rp.snap.dodging ? 4 : (rp.snap.animState == "walk"
                    ? ((static_cast<int>(g_game.elapsedMs / 160.0f) % 2) + 2)
                    : (static_cast<int>(g_game.elapsedMs / 380.0f) % 2)));
        float sc = (!rp.snap.downed && StatusEffects::has(rp.snap.statusEffects, StatusEffectId::Giant)) ? 1.85f : 1.0f;
        uint32_t tint = 0xffffff;
        TintMode tm = TintMode::Multiply;
        if (rp.hitFlashMs > 0.0f) { tint = 0xffffff; tm = TintMode::Fill; }
        // Same colours, in the same order, as your own
        else if (!rp.snap.downed && StatusEffects::has(rp.snap.statusEffects, StatusEffectId::AcidBurning)) tint = 0xc3f58a;
        else if (!rp.snap.downed && StatusEffects::has(rp.snap.statusEffects, StatusEffectId::Burning)) tint = 0xffbe85;
        else if (!rp.snap.downed && rp.snap.chilled) tint = 0x7dd3fc;
        else if (!rp.snap.downed && StatusEffects::has(rp.snap.statusEffects, StatusEffectId::Sluggish)) tint = 0x55ff88;
        std::string ptex = "player_" + rp.snap.paletteId;
        g_gfx.drawSpriteKey(ptex.c_str(), rp.displayX, rp.displayY, frame, sc, sc, 0.0f, tint, 1.0f, rp.snap.flipX, 0.5f, 0.5f, BlendMode::Alpha, tm);
        if (!g_save.settings().hideUsernames) {
            { float tw, th; g_gfx.measureText(rp.snap.name, 8.0f, 0.0f, tw, th); g_gfx.fillRect(rp.displayX - tw * 0.5f - 2.0f, rp.displayY - 14.0f - th * 0.5f - 1.0f, tw + 4.0f, th + 2.0f, 0x000000, 0.18f); }
            g_gfx.drawText(rp.displayX, rp.displayY - 14.0f, rp.snap.name, 8.0f, 0xffe066, 0.5f, 0.5f);
        }
        });
    }

    // Local Players
    for (const auto& lp : g_game.localPlayers) {
        const auto& ps = lp.state;
        if (g_localCoopActive && ps.downed && (ps.gx != room.gx || ps.gy != room.gy)) continue;
        if (!g_localCoopActive && ps.downed && g_net.mode != Net::Mode::Solo && !g_game.spectateTargetId.empty()) {
            // Only draw self if in spectated room
            if (ps.gx != room.gx || ps.gy != room.gy) continue;
        }
        if (lp.respawnAnimMs > 0.0f) continue;
        queueDraw(ps.y + 6.0f - 0.001f, [&lp]() { drawPlayerCape(lp.cape, lp.state); });
        if (!ps.downed && ps.paletteId == "flames") {
            queueDraw(ps.y + 6.0f - 0.0004f, [&lp]() { drawPlayerFlames(lp.state, lp.state.x, lp.state.y, false); });
            queueDraw(ps.y + 6.0f + 0.0004f, [&lp]() { drawPlayerFlames(lp.state, lp.state.x, lp.state.y, true); });
        }
        queueDraw(ps.downed ? -3000.0f : ps.y + 6.0f, [&lp]() {
        const auto& ps = lp.state;
        int frame = ps.downed ? 5 : (ps.dodging ? 4 : (ps.animState == "walk"
                    ? ((static_cast<int>(g_game.elapsedMs / 160.0f) % 2) + 2)
                    : (static_cast<int>(g_game.elapsedMs / 380.0f) % 2)));
        float sc = (!ps.downed && StatusEffects::has(ps.statusEffects, StatusEffectId::Giant)) ? 1.85f : 1.0f;
        uint32_t tint = 0xffffff;
        TintMode tm = TintMode::Multiply;
        if (lp.hitFlashMs > 0.0f) { tint = 0xffffff; tm = TintMode::Fill; }
        else if (!ps.downed && StatusEffects::has(ps.statusEffects, StatusEffectId::AcidBurning)) tint = 0xc3f58a;
        else if (!ps.downed && StatusEffects::has(ps.statusEffects, StatusEffectId::Burning)) tint = 0xffbe85;
        else if (lp.windSlowMs > 0.0f) tint = 0x7dd3fc;
        else if (!ps.downed && StatusEffects::has(ps.statusEffects, StatusEffectId::Sluggish)) tint = 0x55ff88;

        std::string ptex = "player_" + ps.paletteId;
        g_gfx.drawSpriteKey(ptex.c_str(), ps.x, ps.y, frame, sc, sc, 0.0f, tint, 1.0f, ps.flipX, 0.5f, 0.5f, BlendMode::Alpha, tm);
        });

        queueDraw(5000.0f, [&lp]() {
        const auto& ps = lp.state;
        if (StatusEffects::has(ps.statusEffects, StatusEffectId::Starward)) drawWardRing(ps.x, ps.y);
        if (!ps.downed) {
            float rx = ps.x + std::cos(ps.aimAngle) * 18.0f;
            float ry = ps.y + std::sin(ps.aimAngle) * 18.0f;
            g_gfx.fillCircle(rx, ry, 2.0f, 0xffe066, 0.9f);
            g_gfx.strokeCircle(rx, ry, 2.0f, 0.8f, 0x100d24, 0.9f);
        }
        if (lp.beamActive) drawHeldBeam(ps.x, ps.y, lp.beamEndX, lp.beamEndY);
        if (g_localCoopActive && !g_save.settings().hideUsernames) {
            static const uint32_t tagCols[4] = { 0x66ffd9, 0xffe066, 0xf49ac1, 0x6ef3ff };
            { float tw, th; g_gfx.measureText(ps.name, 8.0f, 0.0f, tw, th); g_gfx.fillRect(ps.x - tw * 0.5f - 2.0f, ps.y - 12.0f - th - 1.0f, tw + 4.0f, th + 2.0f, 0x000000, 0.18f); }
            g_gfx.drawText(ps.x, ps.y - 12.0f, ps.name, 8.0f, tagCols[lp.slotIndex % 4], 0.5f, 1.0f);
        }
        });
    }

    // 9. Enemies, Boss FX, Projectiles, Prism Beams, FX, Weather, Fireflies
    renderEnemiesAndBossFx(queueDraw);

    std::stable_sort(dq.begin(), dq.end(), [](const DepthItem& a, const DepthItem& b) { return a.key < b.key; });
    for (auto& it : dq) it.fn();

    for (const auto& pr : g_game.projectiles) {
        if (!pr.alive) continue;
        g_gfx.drawSpriteKey(pr.textureKey.c_str(), pr.x, pr.y, 0, pr.scale, pr.scale, pr.rotation,
                            (pr.starBomb || pr.textureKey.rfind("item_", 0) == 0 || pr.textureKey == "proj_star" || pr.textureKey == "proj_lunar_chakram") ? 0xffffffu : pr.color);
        if (pr.bubbled) {
            g_gfx.fillCircle(pr.x, pr.y, 7.0f, 0x6ef3ff, 0.28f);
            g_gfx.strokeCircle(pr.x, pr.y, 7.0f, 1.2f, 0xa5f3fc, 0.95f);
            g_gfx.fillCircle(pr.x - 2.0f, pr.y - 2.5f, 1.4f, 0xffffff, 0.8f);
        }
    }

    for (const auto& pb : g_game.prismBeams) {
        if (pb.chargeMs > 0.0f) {
            float prog = 1.0f - std::max(0.0f, pb.chargeMs) / 500.0f;
            g_gfx.drawLine(pb.x, pb.y, pb.endX, pb.endY, 1.0f, 0xffffff, 0.25f + prog * 0.35f);
            g_gfx.fillCircle(pb.x + std::cos(pb.angle) * 8.0f, pb.y + std::sin(pb.angle) * 8.0f, 2.0f + prog * 2.5f, 0xffffff, 0.4f + prog * 0.5f);
        } else {
            g_gfx.drawLine(pb.x, pb.y, pb.endX, pb.endY, 4.5f, 0xffffff, 0.28f);
            g_gfx.drawLine(pb.x, pb.y, pb.endX, pb.endY, 2.4f, 0xf8fafc, 0.85f);
            g_gfx.drawLine(pb.x, pb.y, pb.endX, pb.endY, 1.05f, 0xffffff, 1.0f);
            g_gfx.fillCircle(pb.endX, pb.endY, 2.6f, 0xffffff, 0.8f);
            g_gfx.fillCircle(pb.endX, pb.endY, 1.35f, 0xffffff, 1.0f);
        }
    }

    renderScriptFx(1);

    for (const auto& fx : g_game.fxList) {
        float t = 1.0f - std::max(0.0f, fx.lifeMs / std::max(1.0f, fx.maxLifeMs));
        float alpha = 1.0f - t;
        if (fx.kind == TransientFx::Kind::Particle) {
            float sc = (fx.s1 >= 0.0f) ? fx.scale + (fx.s1 - fx.scale) * t : fx.scale;
            g_gfx.drawSpriteKey(fx.texKey.c_str(), fx.x, fx.y, 0, sc, sc, 0.0f, fx.color, alpha);
        } else if (fx.kind == TransientFx::Kind::CircleRing) {
            float rad = fx.r0 + (fx.r1 - fx.r0) * t;
            g_gfx.fillCircle(fx.x, fx.y, rad, fx.color, 0.25f * alpha);
            g_gfx.strokeCircle(fx.x, fx.y, rad, 1.5f, fx.color2, 0.9f * alpha);
        } else if (fx.kind == TransientFx::Kind::Line || fx.kind == TransientFx::Kind::Lightning) {
            g_gfx.drawLine(fx.x, fx.y, fx.x1, fx.y1, 2.5f, fx.color, alpha);
            g_gfx.drawLine(fx.x, fx.y, fx.x1, fx.y1, 1.0f, 0xffffff, alpha);
        } else if (fx.kind == TransientFx::Kind::SlashArc) {
            g_gfx.drawArc(fx.x, fx.y, fx.r0, fx.a0, fx.a1, 3.0f, fx.color, alpha);
        } else if (fx.kind == TransientFx::Kind::Decoy) {
            float sc = 1.0f + 0.2f * std::sin(t * 20.0f);
            g_gfx.drawSprite(Assets::TexId::item_decoy_plush, fx.x, fx.y, 0, sc, sc);
        }
    }

    for (const auto& pg : propGlows) {
        g_gfx.drawSprite(Assets::TexId::glow_soft, std::get<0>(pg), std::get<1>(pg), 0, 1.1f, 1.1f, 0.0f,
                         std::get<2>(pg), std::get<3>(pg), false, 0.5f, 0.5f, BlendMode::Additive);
    }

    for (const auto& f : g_game.fireflies) {
        bool l7 = (g_game.levelIndex == 6);
        float pulse = std::fabs(std::sin(f.phase));
        float a = (l7 ? 0.55f : 0.3f) + 0.4f * pulse;
        float sc = l7 ? 1.35f : 1.0f;
        g_gfx.drawSprite(Assets::TexId::particle_spark, f.x, f.y, 0, sc, sc, 0.0f, l7 ? 0xff6b1au : biome.accent, a,
                         false, 0.5f, 0.5f, l7 ? BlendMode::Additive : BlendMode::Alpha);
        if (l7) {
            g_gfx.drawSprite(Assets::TexId::glow_soft, f.x, f.y, 0, 0.45f, 0.45f, 0.0f, 0xff6b1a, 0.22f + 0.25f * pulse,
                             false, 0.5f, 0.5f, BlendMode::Additive);
        }
    }

    // Weather
    bool acidRain = (g_game.levelIndex == 5 && isRoomAcidRainActive(room.gx, room.gy));
    uint32_t rcol = acidRain ? 0x86efacu : 0x93c5fdu;
    for (const auto& d : g_game.rainDrops) {
        g_gfx.drawLine(d.x, d.y, d.x - 1.5f, d.y + d.len, 1.0f, rcol, acidRain ? 0.55f : 0.42f);
    }
    for (const auto& sp : g_game.rainSplashes) {
        float t = sp.lifeMs / sp.maxLifeMs;
        if (sp.acid) {
            // Acid sizzles: a small scorch mark with a few vapour wisps rising off it
            float scorchA = std::sin(std::min(1.0f, t * 1.6f) * PI_F) * 0.3f;
            g_gfx.fillEllipse(sp.x, sp.y, 2.0f + t * 0.75f, 1.0f + t * 0.4f, 0x1a2e12, scorchA);
            if (t < 0.35f) g_gfx.fillRect(std::round(sp.x - 1.0f), std::round(sp.y - 1.0f), 2.0f, 1.0f, 0xd9f99d, (1.0f - t / 0.35f) * 0.5f);
            for (int k = 0; k < 3; ++k) {
                float phase = t * 1.2f - k * 0.12f;
                if (phase <= 0.0f || phase >= 1.0f) continue;
                float wx = sp.x + (k - 1) * 2.0f + std::sin(phase * 6.0f + sp.x) * 0.8f;
                float wy = sp.y - 1.0f - phase * 7.0f;
                g_gfx.fillRect(std::round(wx), std::round(wy), 1.0f, 1.0f, 0xbef264, (1.0f - phase) * 0.35f);
            }
            continue;
        }
        g_gfx.strokeEllipse(sp.x, sp.y, 1.0f + t * 2.5f, 0.6f + t * 1.2f, 1.0f, sp.color, (1.0f - t) * 0.48f);
    }
    for (const auto& ws : g_game.windStreaks) {
        float t = ws.lifeMs / ws.maxLifeMs;
        g_gfx.drawLine(ws.x, ws.y, ws.x + ws.len, ws.y, 1.0f, 0xbae6fd, std::sin(t * PI_F) * 0.65f);
    }

    // 10. Screen-space HUD & Overlays
    renderHudAndOverlays();
}

} // namespace GameSceneMod
