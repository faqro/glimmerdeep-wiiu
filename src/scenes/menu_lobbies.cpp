#include "scenes/menu_scenes.hpp"
#include "core/audio.hpp"
#include "core/input.hpp"
#include "core/rng.hpp"
#include "core/save.hpp"
#include "data/palettes.hpp"
#include "data/pets.hpp"
#include "gfx/renderer.hpp"
#include "net/net.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

namespace MenuScenes {

namespace {

inline bool hitRect(float px, float py, float cx, float cy, float w, float h) {
    return px >= cx - w * 0.5f && px <= cx + w * 0.5f && py >= cy - h * 0.5f && py <= cy + h * 0.5f;
}

void drawButton(float cx, float cy, float w, float h, const std::string& label, bool focused, uint32_t txtCol = 0xffffff, float alpha = 1.0f) {
    g_gfx.drawSpriteSized(focused ? Assets::TexId::ui_btn_hover : Assets::TexId::ui_btn, cx, cy, w, h, 0, 0xffffff, alpha);
    g_gfx.drawText(cx, cy, label, 8.0f, focused ? 0xffe066u : txtCol, 0.5f, 0.5f, 0.0f, alpha);
}

void drawPanel(float cx, float cy, float w, float h) {
    g_gfx.drawSpriteSized(Assets::TexId::ui_panel, cx, cy, w, h);
}

// =========================================================================
// LOCAL CO-OP PARTY MENU
// =========================================================================
struct LocalSlot {
    bool joined = false;
    LocalPlayerConfig cfg;
};

LocalSlot s_localSlots[4];
float s_localGraceMs = 0.0f;
float s_localAnimMs = 0.0f;
int s_localFocusArea = 0; // 0=slots, 1=bottom
int s_localBottomIdx = 0; // 0=BACK, 1=START RUN

int joinedCount() {
    int c = 0;
    for (const auto& s : s_localSlots) if (s.joined) c++;
    return c;
}

void cycleSlotSkin(int idx, int dir) {
    if (!s_localSlots[idx].joined) return;
    int cur = Data::findAvatarIndex(s_localSlots[idx].cfg.paletteId);
    int n = Data::ALL_AVATAR_COUNT;
    int next = ((cur + dir) % n + n) % n;
    s_localSlots[idx].cfg.paletteId = Data::ALL_AVATARS[next].id;
    g_audio.playSfx(SfxId::Swing);
}

void cycleSlotScheme(int idx, int dir) {
    if (!s_localSlots[idx].joined) return;
    int cur = static_cast<int>(s_localSlots[idx].cfg.scheme);
    int next = ((cur + dir) % 3 + 3) % 3;
    s_localSlots[idx].cfg.scheme = static_cast<WiiControlScheme>(next);
    if (s_localSlots[idx].cfg.scheme == WiiControlScheme::GamePad) s_localSlots[idx].cfg.deviceChannel = 0;
    g_audio.playSfx(SfxId::Pickup);
}

// GamePad skin picker (logical 427x240 GamePad space): a paged grid the touch screen selects the GamePad player's skin from
constexpr int GP_COLS = 7;
constexpr int GP_ROWS = 4;
constexpr int GP_PER_PAGE = GP_COLS * GP_ROWS;
constexpr float GP_CELL_W = 58.0f;
constexpr float GP_CELL_H = 40.0f;
constexpr float GP_GRID_X = 10.0f;
constexpr float GP_GRID_Y = 36.0f;
constexpr float GP_NAV_Y = 216.0f;
int s_gpSkinPage = 0;

int gamepadSlot() {
    for (int i = 0; i < 4; ++i) {
        if (s_localSlots[i].joined && s_localSlots[i].cfg.scheme == WiiControlScheme::GamePad) return i;
    }
    return -1;
}

int gpPageCount() { return (Data::ALL_AVATAR_COUNT + GP_PER_PAGE - 1) / GP_PER_PAGE; }

void gpCellCenter(int local, float& cx, float& cy) {
    cx = GP_GRID_X + (static_cast<float>(local % GP_COLS) + 0.5f) * GP_CELL_W;
    cy = GP_GRID_Y + (static_cast<float>(local / GP_COLS) + 0.5f) * GP_CELL_H;
}

void updateGamepadSkinTouch() {
    const auto& t = g_input.touch();
    int slot = gamepadSlot();
    if (slot < 0 || !t.pressed) return;

    if (hitRect(t.x, t.y, 70.0f, GP_NAV_Y, 100.0f, 20.0f)) {
        s_gpSkinPage = (s_gpSkinPage + gpPageCount() - 1) % gpPageCount();
        g_audio.playSfx(SfxId::Swing);
        return;
    }
    if (hitRect(t.x, t.y, 357.0f, GP_NAV_Y, 100.0f, 20.0f)) {
        s_gpSkinPage = (s_gpSkinPage + 1) % gpPageCount();
        g_audio.playSfx(SfxId::Swing);
        return;
    }
    for (int i = 0; i < GP_PER_PAGE; ++i) {
        int gi = s_gpSkinPage * GP_PER_PAGE + i;
        if (gi >= Data::ALL_AVATAR_COUNT) break;
        float cx, cy;
        gpCellCenter(i, cx, cy);
        if (hitRect(t.x, t.y, cx, cy, GP_CELL_W, GP_CELL_H)) {
            s_localSlots[slot].cfg.paletteId = Data::ALL_AVATARS[gi].id;
            g_audio.playSfx(SfxId::Pickup);
            return;
        }
    }
}

void startLocalCoopRun() {
    if (joinedCount() < 2) {
        g_audio.playSfx(SfxId::Hit);
        return;
    }
    g_audio.playSfx(SfxId::Unlock);
    g_localCoopPlayers.clear();
    for (int i = 0; i < 4; ++i) {
        if (s_localSlots[i].joined) {
            s_localSlots[i].cfg.slotIndex = static_cast<int>(g_localCoopPlayers.size());
            g_localCoopPlayers.push_back(s_localSlots[i].cfg);
        }
    }
    g_localCoopActive = true;
    std::string pet = (g_save.selectedPet == "none") ? "" : g_save.selectedPet;
    std::string hostName = sanitizeUsername(g_save.playerName, "Local Co-op");
    g_net.startSolo(hostName, g_localCoopPlayers[0].paletteId, pet);

    GameStartParams p;
    p.resetRun = true;
    p.levelIndex = 0;
    p.floorSeed = getDailySeed(0);
    g_scenes.goGame(p);
}

} // namespace

void enterLocalLobby() {
    s_gpSkinPage = 0;
    for (int i = 0; i < 4; ++i) {
        s_localSlots[i] = LocalSlot{};
        s_localSlots[i].cfg.slotIndex = i;
        char nb[16];
        std::snprintf(nb, sizeof(nb), "P%d", i + 1);
        s_localSlots[i].cfg.name = nb;
        s_localSlots[i].cfg.paletteId = (i == 0) ? g_save.selectedAvatar : Data::PLAYER_PALETTES[i % Data::BASE_PALETTE_COUNT].id;
    }
    s_localGraceMs = 250.0f;
    s_localAnimMs = 0.0f;
    s_localFocusArea = 0;
    s_localBottomIdx = 0;
    g_localCoopActive = false;
    g_localCoopPlayers.clear();
}

void updateLocalLobby(float dt) {
    s_localAnimMs += dt;
    if (s_localGraceMs > 0.0f) {
        s_localGraceMs -= dt;
        return;
    }

    const auto& m = g_input.menu();

    updateGamepadSkinTouch();

    // Check unassigned controller join
    std::vector<std::pair<WiiControlScheme, int>> used;
    for (int i = 0; i < 4; ++i) {
        if (s_localSlots[i].joined) used.emplace_back(s_localSlots[i].cfg.scheme, s_localSlots[i].cfg.deviceChannel);
    }
    auto jc = g_input.pollJoinCandidate(used);
    if (jc.found) {
        for (int i = 0; i < 4; ++i) {
            if (!s_localSlots[i].joined) {
                s_localSlots[i].joined = true;
                s_localSlots[i].cfg.scheme = jc.scheme;
                s_localSlots[i].cfg.deviceChannel = jc.channel;
                g_audio.playSfx(SfxId::Pickup);
                return;
            }
        }
    }

    // Joined P1 Start begins run when >= 2 players
    if (s_localSlots[0].joined && g_input.pollChannelStart(s_localSlots[0].cfg.scheme, s_localSlots[0].cfg.deviceChannel)) {
        if (joinedCount() >= 2) {
            startLocalCoopRun();
            return;
        }
    }

    // Per-player skin & control scheme cycling from each joined player's controller
    for (int i = 0; i < 4; ++i) {
        if (!s_localSlots[i].joined) continue;
        if (s_localFocusArea == 0) {
            int h = g_input.pollChannelHorizontalNav(s_localSlots[i].cfg.scheme, s_localSlots[i].cfg.deviceChannel);
            if (h != 0) cycleSlotSkin(i, h);
        }
        if (g_input.pollChannelSwitchScheme(s_localSlots[i].cfg.scheme, s_localSlots[i].cfg.deviceChannel)) {
            cycleSlotScheme(i, 1);
        }
    }

    if (m.back) {
        g_audio.playSfx(SfxId::Hit);
        g_scenes.goMenu();
        return;
    }

    if (m.nav == NavDir::Up || m.nav == NavDir::Down) {
        g_audio.playSfx(SfxId::Swing);
        if (s_localFocusArea == 0) {
            s_localFocusArea = 1;
            s_localBottomIdx = (joinedCount() >= 2) ? 1 : 0;
        } else {
            s_localFocusArea = 0;
        }
    } else if (s_localFocusArea == 1 && (m.nav == NavDir::Left || m.nav == NavDir::Right)) {
        g_audio.playSfx(SfxId::Swing);
        s_localBottomIdx = 1 - s_localBottomIdx;
    }

    if (m.select && s_localFocusArea == 1) {
        if (s_localBottomIdx == 0) { g_audio.playSfx(SfxId::Hit); g_scenes.goMenu(); }
        else startLocalCoopRun();
    }
}

void renderLocalLobby() {
    float vw = static_cast<float>(g_gfx.viewWidth());
    float ox = g_gfx.menuOffsetX();
    g_gfx.setScreenSpace();
    g_gfx.fillRect(0.0f, 0.0f, vw, 270.0f, 0x0e0c21);

    g_gfx.drawText(ox + 180.0f, 20.0f, "LOCAL CO-OP", 16.0f, 0xf49ac1, 0.5f, 0.5f);
    g_gfx.drawText(ox + 180.0f, 38.0f, "PRESS CONTROLLER BUTTON TO JOIN", 8.0f, 0xb8a1ff, 0.5f, 0.5f);

    const float cardXs[4] = { 96.0f, 264.0f, 96.0f, 264.0f };
    const float cardYs[4] = { 88.0f, 88.0f, 160.0f, 160.0f };
    int frame = (static_cast<int>(s_localAnimMs / 350.0f) % 2);

    for (int i = 0; i < 4; ++i) {
        float cx = ox + cardXs[i];
        float cy = cardYs[i];
        const auto& sl = s_localSlots[i];

        g_gfx.fillRect(cx - 76.0f, cy - 31.0f, 152.0f, 62.0f, 0x181430);
        g_gfx.strokeRect(cx - 76.0f, cy - 31.0f, 152.0f, 62.0f, 2.0f, sl.joined ? 0x66ffd9u : 0x4a3b7du);

        char title[20];
        std::snprintf(title, sizeof(title), "PLAYER %d", i + 1);

        if (sl.joined) {
            std::string tex = "player_" + sl.cfg.paletteId;
            g_gfx.drawSpriteKey(tex.c_str(), cx - 50.0f, cy, frame, 2.0f, 2.0f);
            float arrAlpha = (s_localFocusArea == 0) ? 1.0f : 0.35f;
            g_gfx.drawText(cx - 67.0f, cy, "<", 8.0f, 0xffe066, 0.5f, 0.5f, 0.0f, arrAlpha);
            g_gfx.drawText(cx - 33.0f, cy, ">", 8.0f, 0xffe066, 0.5f, 0.5f, 0.0f, arrAlpha);

            g_gfx.drawText(cx - 24.0f, cy - 17.0f, title, 8.0f, 0xffe066, 0.0f, 0.5f);
            g_gfx.drawText(cx - 24.0f, cy - 2.0f, Data::avatarLabel(sl.cfg.paletteId), 8.0f, 0xffffff, 0.0f, 0.5f, 92.0f);

            char sch[32];
            std::snprintf(sch, sizeof(sch), "< %s >", InputManager::schemeLabel(sl.cfg.scheme));
            g_gfx.drawText(cx - 24.0f, cy + 14.0f, sch, 8.0f, 0x66ffd9, 0.0f, 0.5f);
        } else {
            std::string defTex = std::string("player_") + Data::PLAYER_PALETTES[i % Data::BASE_PALETTE_COUNT].id;
            g_gfx.drawSpriteKey(defTex.c_str(), cx - 50.0f, cy, 0, 2.0f, 2.0f, 0.0f, 0xffffff, 0.28f);
            g_gfx.drawText(cx - 24.0f, cy - 16.0f, title, 8.0f, 0xffe066, 0.0f, 0.5f);
            g_gfx.drawText(cx - 24.0f, cy, "PRESS BUTTON", 8.0f, 0x7e71b8, 0.0f, 0.5f);
            g_gfx.drawText(cx - 24.0f, cy + 13.0f, "TO JOIN", 8.0f, 0x7e71b8, 0.0f, 0.5f);
        }
    }

    int cnt = joinedCount();
    char hbuf[64];
    uint32_t hcol = 0x9d8ce0;
    if (cnt >= 2) {
        std::snprintf(hbuf, sizeof(hbuf), "%d PLAYERS READY - PRESS START", cnt);
        hcol = 0x66ffd9;
    } else if (cnt == 1) {
        std::snprintf(hbuf, sizeof(hbuf), "NEED AT LEAST 2 PLAYERS TO START");
        hcol = 0xffe066;
    } else {
        std::snprintf(hbuf, sizeof(hbuf), "WAITING FOR PLAYERS (MIN 2)...");
    }
    g_gfx.drawText(ox + 180.0f, 208.0f, hbuf, 8.0f, hcol, 0.5f, 0.5f);

    drawButton(ox + 112.0f, 238.0f, 108.0f, 22.0f, "BACK", s_localFocusArea == 1 && s_localBottomIdx == 0);
    drawButton(ox + 248.0f, 238.0f, 120.0f, 22.0f, "START RUN",
               s_localFocusArea == 1 && s_localBottomIdx == 1,
               (cnt >= 2) ? 0xffffffu : 0x9d8ce0u, (cnt >= 2) ? 1.0f : 0.45f);
}

void renderLocalLobbyGamepad() {
    g_gfx.setScreenSpace();
    const float W = static_cast<float>(Renderer::GAMEPAD_W);
    int slot = gamepadSlot();
    if (slot < 0) {
        g_gfx.drawText(W * 0.5f, 80.0f, "LOCAL CO-OP", 16.0f, 0xf49ac1, 0.5f, 0.5f);
        g_gfx.drawText(W * 0.5f, 112.0f, "PRESS A BUTTON ON THE GAMEPAD TO JOIN", 8.0f, 0xb8a1ff, 0.5f, 0.5f);
        g_gfx.drawText(W * 0.5f, 128.0f, "THEN PICK YOUR SKIN HERE BY TOUCH", 8.0f, 0x7e71b8, 0.5f, 0.5f);
        return;
    }

    char title[48];
    std::snprintf(title, sizeof(title), "PLAYER %d - TAP YOUR SKIN", slot + 1);
    g_gfx.drawText(W * 0.5f, 12.0f, title, 8.0f, 0xf49ac1, 0.5f, 0.5f);
    g_gfx.drawText(W * 0.5f, 24.0f, Data::avatarLabel(s_localSlots[slot].cfg.paletteId), 8.0f, 0xffe066, 0.5f, 0.5f);

    int frame = (static_cast<int>(s_localAnimMs / 350.0f) % 2);
    for (int i = 0; i < GP_PER_PAGE; ++i) {
        int gi = s_gpSkinPage * GP_PER_PAGE + i;
        if (gi >= Data::ALL_AVATAR_COUNT) break;
        float cx, cy;
        gpCellCenter(i, cx, cy);
        bool sel = (s_localSlots[slot].cfg.paletteId == Data::ALL_AVATARS[gi].id);
        g_gfx.fillRect(cx - GP_CELL_W * 0.5f + 2.0f, cy - GP_CELL_H * 0.5f + 2.0f, GP_CELL_W - 4.0f, GP_CELL_H - 4.0f, sel ? 0x2e2459u : 0x181430u);
        g_gfx.strokeRect(cx - GP_CELL_W * 0.5f + 2.0f, cy - GP_CELL_H * 0.5f + 2.0f, GP_CELL_W - 4.0f, GP_CELL_H - 4.0f, sel ? 2.0f : 1.0f, sel ? 0xffe066u : 0x4a3b7du);
        std::string tex = std::string("player_") + Data::ALL_AVATARS[gi].id;
        g_gfx.drawSpriteKey(tex.c_str(), cx, cy, sel ? frame : 0, 1.25f, 1.25f);
    }

    g_gfx.drawSpriteSized(Assets::TexId::ui_btn, 70.0f, GP_NAV_Y, 100.0f, 20.0f);
    g_gfx.drawText(70.0f, GP_NAV_Y, "< PREV", 8.0f, 0xffffff, 0.5f, 0.5f);
    g_gfx.drawSpriteSized(Assets::TexId::ui_btn, 357.0f, GP_NAV_Y, 100.0f, 20.0f);
    g_gfx.drawText(357.0f, GP_NAV_Y, "NEXT >", 8.0f, 0xffffff, 0.5f, 0.5f);
    char pg[16];
    std::snprintf(pg, sizeof(pg), "%d/%d", s_gpSkinPage + 1, gpPageCount());
    g_gfx.drawText(W * 0.5f, GP_NAV_Y, pg, 8.0f, 0x9d8ce0, 0.5f, 0.5f);
}

void renderGamepadIdle() {
    g_gfx.setScreenSpace();
    const float W = static_cast<float>(Renderer::GAMEPAD_W);
    g_gfx.drawText(W * 0.5f, 90.0f, "GLIMMERDEEP", 16.0f, 0xf49ac1, 0.5f, 0.5f);
    g_gfx.drawText(W * 0.5f, 118.0f, "THE MAP AND INVENTORY SHOW HERE IN-GAME", 8.0f, 0x9d8ce0, 0.5f, 0.5f, 400.0f);
    g_gfx.drawText(W * 0.5f, 134.0f, "LOCAL CO-OP: PICK YOUR SKIN HERE", 8.0f, 0x7e71b8, 0.5f, 0.5f, 400.0f);
}

// =========================================================================
// ONLINE CO-OP LOBBY
// =========================================================================
bool s_lobbyReady = false;
int s_lobbyFocus = 1; // 0=BACK, 1=START/READY, 2=TRY ALT BACKEND
float s_lobbyWaitMs = 0.0f;
bool s_lobbyTriedAlt = false;
bool s_lobbyTimedOut = false;
std::string s_lobbyNotice;
float s_lobbyNoticeMs = 0.0f;

void enterOnlineLobby() {
    s_lobbyReady = (g_net.mode == Net::Mode::Host);
    s_lobbyFocus = 1;
    s_lobbyWaitMs = 0.0f;
    s_lobbyTriedAlt = false;
    s_lobbyTimedOut = false;
    s_lobbyNotice.clear();
    s_lobbyNoticeMs = 0.0f;

    g_net.onGameStart = [](uint32_t seed, int levelIndex, const Net::Json* restore) {
        GameStartParams p;
        p.levelIndex = levelIndex;
        p.floorSeed = seed;
        p.resetRun = (restore == nullptr);
        p.restoreReconnect = (restore != nullptr);
        if (restore) {
            p.hasCarryPlayer = true;
            p.carryPlayer.id = g_net.localPeerId;
            p.carryPlayer.name = g_net.localName;
            p.carryPlayer.paletteId = restore->get("paletteId").asString(g_net.localPaletteId);
            p.carryPlayer.gx = static_cast<int>(restore->get("gx").asInt(0));
            p.carryPlayer.gy = static_cast<int>(restore->get("gy").asInt(2));
            p.carryPlayer.x = static_cast<float>(restore->get("x").asNumber(88.0));
            p.carryPlayer.y = static_cast<float>(restore->get("y").asNumber(88.0));
            p.carryPlayer.hp = static_cast<int>(restore->get("hp").asInt(16));
            p.carryPlayer.maxHp = static_cast<int>(restore->get("maxHp").asInt(16));
            p.carryPlayer.shield = static_cast<int>(restore->get("shield").asInt(0));
            p.carryPlayer.stamina = static_cast<float>(restore->get("stamina").asNumber(4.0));
            p.carryPlayer.maxStamina = static_cast<float>(restore->get("maxStamina").asNumber(4.0));
            p.carryPlayer.shards = static_cast<int>(restore->get("shards").asInt(0));
            p.carryPlayer.downed = restore->get("downed").asBool(false);
        }
        g_scenes.goGame(p);
    };

    g_net.onHostMigrated = [](const std::string& newHostId, bool isLocal) {
        if (isLocal) s_lobbyReady = true;
        const auto* hp = g_net.findPlayer(newHostId);
        s_lobbyNotice = isLocal ? "HOST LEFT - YOU ARE NOW HOST!" : ("HOST MIGRATED TO " + (hp ? hp->name : "Player"));
        s_lobbyNoticeMs = 2500.0f;
    };

    g_net.broadcastLobbySelf(s_lobbyReady);
}

void updateOnlineLobby(float dt) {
    g_net.update();
    if (s_lobbyNoticeMs > 0.0f) s_lobbyNoticeMs -= dt;

    if (g_net.mode == Net::Mode::Client && g_net.players.size() <= 1 && !g_net.hasDirectPeers()) {
        s_lobbyWaitMs += dt;
        if (s_lobbyWaitMs >= 8000.0f && !s_lobbyTriedAlt) {
            s_lobbyTriedAlt = true;
            Net::Backend alt = (g_net.backend == Net::Backend::Nostr) ? Net::Backend::Mqtt : Net::Backend::Nostr;
            g_net.switchBackend(alt);
            g_net.broadcastLobbySelf(s_lobbyReady);
        } else if (s_lobbyWaitMs >= 16000.0f && !s_lobbyTimedOut) {
            s_lobbyTimedOut = true;
        }
    }

    const auto& m = g_input.menu();
    bool showAltBtn = (g_net.mode == Net::Mode::Client && g_net.players.size() <= 1);

    auto doBack = [&]() {
        g_audio.playSfx(SfxId::Hit);
        g_net.disconnect();
        g_scenes.goMenu();
    };
    auto doMain = [&]() {
        if (g_net.mode == Net::Mode::Host) {
            bool allReady = !g_net.players.empty();
            for (const auto& p : g_net.players) if (!p.ready) allReady = false;
            if (!allReady) { g_audio.playSfx(SfxId::Hit); return; }
            g_audio.playSfx(SfxId::Unlock);
            uint32_t seed = getDailySeed(0);
            g_net.broadcastStart(seed, 0);
            GameStartParams gp;
            gp.levelIndex = 0;
            gp.floorSeed = seed;
            gp.resetRun = true;
            g_scenes.goGame(gp);
        } else {
            s_lobbyReady = !s_lobbyReady;
            g_net.broadcastLobbySelf(s_lobbyReady);
            g_audio.playSfx(SfxId::Pickup);
        }
    };
    auto doAlt = [&]() {
        if (!showAltBtn) return;
        Net::Backend next = (g_net.backend == Net::Backend::Nostr) ? Net::Backend::Mqtt : Net::Backend::Nostr;
        s_lobbyTimedOut = false;
        s_lobbyWaitMs = 0.0f;
        g_net.switchBackend(next);
        g_net.broadcastLobbySelf(s_lobbyReady);
        g_audio.playSfx(SfxId::Pickup);
    };

    if (m.back) { doBack(); return; }
    if (m.nav == NavDir::Left || m.nav == NavDir::Right) {
        g_audio.playSfx(SfxId::Swing);
        s_lobbyFocus = (s_lobbyFocus == 0) ? 1 : 0;
    } else if ((m.nav == NavDir::Up || m.nav == NavDir::Down) && showAltBtn) {
        g_audio.playSfx(SfxId::Swing);
        s_lobbyFocus = (s_lobbyFocus == 2) ? 1 : 2;
    }
    if (m.select) {
        if (s_lobbyFocus == 0) doBack();
        else if (s_lobbyFocus == 2) doAlt();
        else doMain();
    }
}

void renderOnlineLobby() {
    float vw = static_cast<float>(g_gfx.viewWidth());
    float ox = g_gfx.menuOffsetX();
    g_gfx.setScreenSpace();
    g_gfx.fillRect(0.0f, 0.0f, vw, 270.0f, 0x0e0c21);

    g_gfx.drawText(ox + 180.0f, 24.0f, "CO-OP LOBBY", 16.0f, 0xf49ac1, 0.5f, 0.5f);
    drawPanel(ox + 180.0f, 52.0f, 220.0f, 28.0f);
    std::string codeLbl = "CODE: " + g_net.inviteCode;
    g_gfx.drawText(ox + 180.0f, 52.0f, codeLbl, 8.0f, 0xffe066, 0.5f, 0.5f);

    if (s_lobbyNoticeMs > 0.0f) {
        g_gfx.drawText(ox + 180.0f, 74.0f, s_lobbyNotice, 8.0f, 0xffe066, 0.5f, 0.5f);
    }

    drawPanel(ox + 180.0f, 142.0f, 308.0f, 130.0f);
    for (size_t i = 0; i < g_net.players.size() && i < 4; ++i) {
        const auto& p = g_net.players[i];
        float y = 98.0f + static_cast<float>(i) * 28.0f;
        std::string tex = "player_" + p.paletteId;
        g_gfx.drawSpriteKey(tex.c_str(), ox + 48.0f, y, 0);
        std::string nm = p.name + (p.isHost ? " [HOST]" : "");
        g_gfx.drawText(ox + 68.0f, y - 4.0f, nm, 8.0f, 0xffffff);
        g_gfx.drawText(ox + 318.0f, y - 4.0f, p.ready ? "READY" : "WAIT...", 8.0f, p.ready ? 0x66ffd9u : 0xf49ac1u, 1.0f, 0.0f);
    }

    bool allReady = !g_net.players.empty();
    for (const auto& p : g_net.players) if (!p.ready) allReady = false;

    std::string status;
    uint32_t scol = 0xb8a1ff;
    if (g_net.mode == Net::Mode::Host) {
        char buf[64];
        if (allReady) std::snprintf(buf, sizeof(buf), "%d/4 Adventurers Ready", static_cast<int>(g_net.players.size()));
        else std::snprintf(buf, sizeof(buf), "Waiting for all players to ready up...");
        status = buf;
    } else if (!g_net.connectionError.empty() && g_net.players.size() <= 1) {
        status = g_net.connectionError;
        scol = 0xff5d8f;
    } else if (g_net.players.size() <= 1) {
        const char* bname = (g_net.backend == Net::Backend::Mqtt) ? "MQTT" : "NOSTR";
        if (s_lobbyTimedOut) { status = "No host found - check code/NET"; scol = 0xffe066; }
        else { status = std::string("Connecting to party (") + bname + ")..."; }
    } else {
        char buf[64];
        std::snprintf(buf, sizeof(buf), "Connected (%d/4) - Waiting for host...", static_cast<int>(g_net.players.size()));
        status = buf;
    }
    g_gfx.drawText(ox + 180.0f, 214.0f, status, 8.0f, scol, 0.5f, 0.5f, 320.0f);

    bool showAlt = (g_net.mode == Net::Mode::Client && g_net.players.size() <= 1);
    if (showAlt) {
        const char* altStr = (g_net.backend == Net::Backend::Nostr) ? "[TRY MQTT]" : "[TRY NOSTR]";
        g_gfx.drawText(ox + 180.0f, 226.0f, altStr, 8.0f, (s_lobbyFocus == 2) ? 0xffe066u : 0x66ffd9u, 0.5f, 0.5f);
    }

    drawButton(ox + 115.0f, 244.0f, 100.0f, 22.0f, "BACK", s_lobbyFocus == 0);
    if (g_net.mode == Net::Mode::Host) {
        drawButton(ox + 245.0f, 244.0f, 116.0f, 22.0f, "START RUN", s_lobbyFocus == 1, 0xffffff, allReady ? 1.0f : 0.45f);
    } else {
        drawButton(ox + 245.0f, 244.0f, 116.0f, 22.0f, s_lobbyReady ? "UNREADY" : "READY", s_lobbyFocus == 1);
    }
}

// =========================================================================
// GAME OVER
// =========================================================================
GameOverParams s_overParams;
float s_overAnimMs = 0.0f;
bool s_overPlayAgainReady = false;
int s_overFocus = 0;
std::string s_overStatus;

void enterGameOver(const GameOverParams& params) {
    s_overParams = params;
    s_overAnimMs = 0.0f;
    g_audio.stopAllGameplayLoops();
    g_audio.stopBossLaughLoop();
    g_audio.setMusicTrack(MusicTrack::Menu);

    s_overPlayAgainReady = (g_net.mode == Net::Mode::Host);
    s_overFocus = (g_net.mode != Net::Mode::Solo && s_overPlayAgainReady) ? 1 : 0;
    s_overStatus = (g_net.mode == Net::Mode::Client) ? "Waiting for host to Play Again..." : "";

    if (g_net.mode != Net::Mode::Solo) {
        g_net.onPlayAgain = []() {
            s_overPlayAgainReady = true;
            s_overStatus = "Host opened the party!";
            g_audio.playSfx(SfxId::Pickup);
        };
        g_net.onHostMigrated = [](const std::string&, bool isLocal) {
            if (isLocal) {
                s_overPlayAgainReady = true;
                s_overStatus = "You are now Host!";
            }
        };
    }
}

void updateGameOver(float dt) {
    s_overAnimMs += dt;
    if (g_net.mode != Net::Mode::Solo) g_net.update();

    const auto& m = g_input.menu();

    auto goMainMenu = [&]() {
        g_audio.playSfx(SfxId::Pickup);
        g_net.disconnect();
        g_scenes.goMenu();
    };
    auto goPlayAgain = [&]() {
        if (!s_overPlayAgainReady) return;
        g_audio.playSfx(SfxId::Unlock);
        if (g_net.mode == Net::Mode::Host) {
            g_net.broadcastPlayAgain();
            g_net.broadcastLobbySelf(true);
        } else {
            g_net.broadcastLobbySelf(false);
        }
        g_scenes.goOnlineLobby();
    };

    if (g_net.mode == Net::Mode::Solo) {
        if (m.select || m.back) goMainMenu();
        return;
    }

    if (m.back) { goMainMenu(); return; }
    if (m.nav == NavDir::Left || m.nav == NavDir::Right) {
        g_audio.playSfx(SfxId::Swing);
        s_overFocus = 1 - s_overFocus;
    }
    if (m.select) {
        if (s_overFocus == 0) goMainMenu();
        else goPlayAgain();
    }
}

void renderGameOver() {
    float vw = static_cast<float>(g_gfx.viewWidth());
    float ox = g_gfx.menuOffsetX();
    g_gfx.setScreenSpace();
    g_gfx.fillRect(0.0f, 0.0f, vw, 270.0f, 0x0b0917);

    float ga = 0.35f + 0.2f * (0.5f + 0.5f * std::sin(s_overAnimMs * 0.0035f));
    g_gfx.drawSprite(Assets::TexId::glow_soft, ox + 180.0f, 90.0f, 0, 3.5f, 3.5f, 0.0f,
                     s_overParams.victory ? 0x66ffd9u : 0xff47b6u, ga, false, 0.5f, 0.5f, BlendMode::Additive);

    drawPanel(ox + 180.0f, 135.0f, 270.0f, 168.0f);
    g_gfx.drawText(ox + 180.0f, 78.0f,
                   s_overParams.victory ? "EVERHEART RESTORED!" : "THE LIGHT FADED...",
                   16.0f, s_overParams.victory ? 0x66ffd9u : 0xf49ac1u, 0.5f, 0.5f, 250.0f);

    char b1[48], b2[48], b3[48];
    std::snprintf(b1, sizeof(b1), "Floor Reached: %d / 6", s_overParams.levelReached);
    std::snprintf(b2, sizeof(b2), "Shards Gathered: %d", s_overParams.shardsCollected);
    std::snprintf(b3, sizeof(b3), "Foes Banished: %d", s_overParams.enemiesDefeated);
    g_gfx.drawText(ox + 180.0f, 108.0f, b1, 8.0f, 0xffffff, 0.5f, 0.5f);
    g_gfx.drawText(ox + 180.0f, 124.0f, b2, 8.0f, 0x6ef3ff, 0.5f, 0.5f);
    g_gfx.drawText(ox + 180.0f, 140.0f, b3, 8.0f, 0xffe066, 0.5f, 0.5f);

    if (g_net.mode == Net::Mode::Solo) {
        drawButton(ox + 180.0f, 186.0f, 130.0f, 22.0f, "MAIN MENU", true);
    } else {
        if (!s_overStatus.empty()) {
            g_gfx.drawText(ox + 180.0f, 160.0f, s_overStatus, 8.0f, 0xb8a1ff, 0.5f, 0.5f, 250.0f);
        }
        drawButton(ox + 115.0f, 188.0f, 106.0f, 22.0f, "MAIN MENU", s_overFocus == 0);
        const char* paLbl = (g_net.mode == Net::Mode::Client && s_overPlayAgainReady) ? "REJOIN PARTY" : "PLAY AGAIN";
        drawButton(ox + 245.0f, 188.0f, 116.0f, 22.0f, paLbl, s_overFocus == 1,
                   s_overPlayAgainReady ? 0xffffffu : 0x9d8ce0u, s_overPlayAgainReady ? 1.0f : 0.4f);
    }
}

// =========================================================================
// CREDITS SCENE
// =========================================================================
struct CreditLine {
    const char* text;
    float size;
    bool outlined;
    float holdMs;
};
const CreditLine CREDIT_LINES[] = {
    { "Written by Faraaz Jan", 10.0f, false, 2800.0f },
    { "Developed by Faraaz Jan", 10.0f, false, 2800.0f },
    { "Ported to Wii U with devkitPPC + WUT", 10.0f, false, 2800.0f },
    { "Multiplayer by Wiistero (Trystero)", 10.0f, false, 2800.0f },
    { "Music licensed from MOJI, NearTheAtmosphere, and David Renda", 8.0f, false, 3000.0f },
    { "Audio licensed from Vsessa, SolarPhasing, jeckkech, and Electrobuz", 8.0f, false, 3000.0f },
    { "GLIMMERDEEP", 24.0f, true, 5600.0f },
};
int s_credIdx = 0;
float s_credMs = 0.0f;

void enterCredits() {
    g_audio.stopAllGameplayLoops();
    g_audio.stopBossLaughLoop();
    g_audio.setMusicTrack(MusicTrack::Credits);
    g_net.disconnect();
    s_credIdx = 0;
    s_credMs = 0.0f;
}

void updateCredits(float dt) {
    s_credMs += dt;
    const auto& m = g_input.menu();
    if (m.back || m.select) {
        g_audio.setMusicTrack(MusicTrack::Menu);
        g_scenes.goMenu();
        return;
    }
    int nLines = sizeof(CREDIT_LINES) / sizeof(CREDIT_LINES[0]);
    if (s_credIdx < nLines) {
        float total = 800.0f + CREDIT_LINES[s_credIdx].holdMs + 800.0f + 350.0f;
        if (s_credMs >= total) {
            s_credMs = 0.0f;
            s_credIdx++;
        }
    } else if (s_credMs >= 500.0f) {
        g_audio.setMusicTrack(MusicTrack::Menu);
        g_scenes.goMenu();
    }
}

void renderCredits() {
    float vw = static_cast<float>(g_gfx.viewWidth());
    float ox = g_gfx.menuOffsetX();
    g_gfx.setScreenSpace();
    g_gfx.fillRect(0.0f, 0.0f, vw, 270.0f, 0x000000);

    int nLines = sizeof(CREDIT_LINES) / sizeof(CREDIT_LINES[0]);
    if (s_credIdx < nLines) {
        const auto& ln = CREDIT_LINES[s_credIdx];
        float alpha = 1.0f;
        if (s_credMs < 800.0f) alpha = s_credMs / 800.0f;
        else if (s_credMs > 800.0f + ln.holdMs) {
            alpha = 1.0f - std::min(1.0f, (s_credMs - 800.0f - ln.holdMs) / 800.0f);
        }
        if (alpha > 0.01f) {
            if (ln.outlined) {
                g_gfx.drawOutlinedText(ox + 180.0f, 135.0f, ln.text, ln.size, 0xffffff, 0x000000, 0.5f, 0.5f, 300.0f, alpha);
            } else {
                g_gfx.drawText(ox + 180.0f, 135.0f, ln.text, ln.size, 0xffffff, 0.5f, 0.5f, 300.0f, alpha);
            }
        }
    }
}

} // namespace MenuScenes
