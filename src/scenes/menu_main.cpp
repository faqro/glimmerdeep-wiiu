#include "scenes/menu_scenes.hpp"
#include "core/audio.hpp"
#include "core/input.hpp"
#include "core/rng.hpp"
#include "core/save.hpp"
#include "data/biomes.hpp"
#include "data/enemies.hpp"
#include "data/items.hpp"
#include "data/palettes.hpp"
#include "data/pets.hpp"
#include "data/weapons.hpp"
#include "gfx/renderer.hpp"
#include "gfx/pocket_watch_icon.hpp"
#include "net/net.hpp"
#include "scenes/virtual_keyboard.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

namespace MenuScenes {

namespace {

uint32_t rarityDisplayColor(ItemRarity r, float animMs) {
    if (r != ItemRarity::Secret) return Data::rarityColor(r);
    float t = 0.5f + 0.5f * std::sin(animMs * 0.0042f);
    int r0 = 0xff, g0 = 0xe0, b0 = 0x66;
    int r1 = 0xff, g1 = 0x8c, b1 = 0x1a;
    int rr = static_cast<int>(r0 + (r1 - r0) * t);
    int gg = static_cast<int>(g0 + (g1 - g0) * t);
    int bb = static_cast<int>(b0 + (b1 - b0) * t);
    return (static_cast<uint32_t>(rr) << 16) | (static_cast<uint32_t>(gg) << 8) | static_cast<uint32_t>(bb);
}

void drawButton(float cx, float cy, float w, float h, const std::string& label, bool focused, uint32_t txtCol = 0xffffff) {
    g_gfx.drawSpriteSized(focused ? Assets::TexId::ui_btn_hover : Assets::TexId::ui_btn, cx, cy, w, h);
    g_gfx.drawText(cx, cy, label, 8.0f, focused ? 0xffe066u : txtCol, 0.5f, 0.5f);
}

void drawPanel(float cx, float cy, float w, float h) {
    g_gfx.drawSpriteSized(Assets::TexId::ui_panel, cx, cy, w, h);
}

// =========================================================================
// MAIN MENU
// =========================================================================
struct Firefly { float x, y, vx, vy, phase; };
std::vector<Firefly> s_fireflies;
float s_menuAnimMs = 0.0f;
int s_menuFocus = 0; // 0..5 right buttons, 6=NAME, 7=SKINS, 8=PETS
bool s_joinModalOpen = false;
int s_modalFocus = 0; // 0=CODE, 1=JOIN, 2=CANCEL
std::string s_joinCode;
VirtualKeyboard s_menuVkb;

void startSoloRun() {
    g_audio.playSfx(SfxId::Pickup);
    std::string name = sanitizeUsername(g_save.playerName);
    std::string avatar = g_save.selectedAvatar;
    std::string pet = (g_save.selectedPet == "none") ? "" : g_save.selectedPet;
    g_localCoopActive = false;
    g_localCoopPlayers.clear();
    g_net.startSolo(name, avatar, pet);

    GameStartParams p;
    p.resetRun = true;
    if (name != "TESTER" && !g_save.settings().tutorialCompleted) {
        p.isTutorial = true;
        p.tutorialReturnToMenu = false;
        p.floorSeed = getDailySeed(0);
    } else {
        p.levelIndex = 0;
        p.floorSeed = getDailySeed(0);
    }
    g_scenes.goGame(p);
}

void submitJoinCode() {
    if (s_joinCode.size() != 4) {
        g_audio.playSfx(SfxId::Hit);
        return;
    }
    g_audio.playSfx(SfxId::Pickup);
    std::string name = sanitizeUsername(g_save.playerName, "Guest");
    std::string pet = (g_save.selectedPet == "none") ? "" : g_save.selectedPet;
    g_net.joinGame(s_joinCode, name, g_save.selectedAvatar, pet);
    s_joinModalOpen = false;
    g_scenes.goOnlineLobby();
}

void openNameKeyboard() {
    g_audio.playSfx(SfxId::Swing);
    VirtualKeyboard::Options opts;
    opts.title = "ENTER USERNAME";
    opts.initialValue = g_save.playerName;
    opts.maxLength = 12;
    opts.uppercaseOnly = false;
    opts.allowSymbols = true;
    opts.onChange = [](const std::string& val) {
        g_save.playerName = val;
    };
    opts.onEnter = [](const std::string& val) {
        g_save.playerName = sanitizeUsername(val);
        g_save.save();
    };
    s_menuVkb.open(opts);
}

void openCodeKeyboard() {
    g_audio.playSfx(SfxId::Swing);
    VirtualKeyboard::Options opts;
    opts.title = "ENTER INVITE CODE";
    opts.initialValue = s_joinCode;
    opts.maxLength = 4;
    opts.uppercaseOnly = true;
    opts.allowSymbols = false;
    opts.onChange = [](const std::string& val) {
        s_joinCode = val;
    };
    opts.onEnter = [](const std::string& val) {
        s_joinCode = val;
        if (s_joinCode.size() == 4) submitJoinCode();
        else s_modalFocus = 1;
    };
    s_menuVkb.open(opts);
}

void activateMenuButton(int idx) {
    if (idx == 0) {
        startSoloRun();
    } else if (idx == 1) {
        g_audio.playSfx(SfxId::Pickup);
        std::string name = sanitizeUsername(g_save.playerName, "Host");
        std::string pet = (g_save.selectedPet == "none") ? "" : g_save.selectedPet;
        g_net.hostGame(name, g_save.selectedAvatar, pet);
        g_scenes.goOnlineLobby();
    } else if (idx == 2) {
        g_audio.playSfx(SfxId::Pickup);
        s_joinCode.clear();
        s_joinModalOpen = true;
        s_modalFocus = 0;
    } else if (idx == 3) {
        g_audio.playSfx(SfxId::Pickup);
        g_scenes.goLocalLobby();
    } else if (idx == 4) {
        g_audio.playSfx(SfxId::Pickup);
        if (g_save.playerName == "ADMIN") g_save.unlockAllJournal();
        g_scenes.goJournal();
    } else if (idx == 5) {
        g_audio.playSfx(SfxId::Pickup);
        g_scenes.goSettings();
    } else if (idx == 6) {
        openNameKeyboard();
    } else if (idx == 7) {
        g_audio.playSfx(SfxId::Pickup);
        g_scenes.goSkins();
    } else if (idx == 8) {
        g_audio.playSfx(SfxId::Pickup);
        g_scenes.goPets();
    }
}

} // namespace

void enterMenu() {
    g_audio.stopBossLaughLoop();
    g_audio.setMusicTrack(MusicTrack::Menu);
    g_net.disconnect();
    g_localCoopActive = false;
    g_localCoopPlayers.clear();

    s_menuAnimMs = 0.0f;
    s_menuFocus = 0;
    s_joinModalOpen = false;
    s_modalFocus = 0;
    s_joinCode.clear();
    s_menuVkb.close();

    s_fireflies.clear();
    for (int i = 0; i < 20; ++i) {
        s_fireflies.push_back({
            static_cast<float>(16 + (std::rand() % 328)),
            static_cast<float>(16 + (std::rand() % 216)),
            -8.0f + static_cast<float>(std::rand() % 17),
            -6.0f + static_cast<float>(std::rand() % 13),
            static_cast<float>(std::rand() % 628) * 0.01f
        });
    }
}

void updateMenu(float dt) {
    s_menuAnimMs += dt;

    for (auto& f : s_fireflies) {
        f.x += f.vx * (dt / 1000.0f);
        f.y += f.vy * (dt / 1000.0f);
        f.phase += dt * 0.004f;
        if (f.x < 10.0f) f.x = 350.0f;
        if (f.x > 350.0f) f.x = 10.0f;
        if (f.y < 10.0f) f.y = 235.0f;
        if (f.y > 235.0f) f.y = 10.0f;
    }

    if (s_menuVkb.isVisible()) {
        s_menuVkb.update(dt);
        return;
    }

    const auto& m = g_input.menu();

    if (s_joinModalOpen) {
        if (m.back) {
            s_joinModalOpen = false;
            g_audio.playSfx(SfxId::Hit);
            return;
        }
        if (m.nav == NavDir::Up) { s_modalFocus = 0; g_audio.playSfx(SfxId::Swing); }
        else if (m.nav == NavDir::Down) { s_modalFocus = (s_modalFocus == 0) ? 1 : 0; g_audio.playSfx(SfxId::Swing); }
        else if (m.nav == NavDir::Left || m.nav == NavDir::Right) {
            if (s_modalFocus == 1) s_modalFocus = 2;
            else if (s_modalFocus == 2) s_modalFocus = 1;
            g_audio.playSfx(SfxId::Swing);
        }
        if (m.select) {
            if (s_modalFocus == 0) openCodeKeyboard();
            else if (s_modalFocus == 1) submitJoinCode();
            else { s_joinModalOpen = false; g_audio.playSfx(SfxId::Hit); }
        }
        return;
    }

    if (m.nav != NavDir::None) {
        g_audio.playSfx(SfxId::Swing);
        if (m.nav == NavDir::Up) {
            if (s_menuFocus == 6) s_menuFocus = 7;
            else if (s_menuFocus == 7 || s_menuFocus == 8) s_menuFocus = 6;
            else if (s_menuFocus == 0) s_menuFocus = 5;
            else s_menuFocus--;
        } else if (m.nav == NavDir::Down) {
            if (s_menuFocus == 7 || s_menuFocus == 8) s_menuFocus = 6;
            else if (s_menuFocus == 6) s_menuFocus = 7;
            else if (s_menuFocus == 5) s_menuFocus = 0;
            else s_menuFocus++;
        } else if (m.nav == NavDir::Left) {
            if (s_menuFocus < 6) s_menuFocus = (s_menuFocus <= 2) ? 8 : 6;
            else if (s_menuFocus == 8) s_menuFocus = 7;
        } else if (m.nav == NavDir::Right) {
            if (s_menuFocus == 7) s_menuFocus = 8;
            else if (s_menuFocus == 8) s_menuFocus = 1;
            else if (s_menuFocus == 6) s_menuFocus = 4;
        }
    }

    if (m.select) {
        activateMenuButton(s_menuFocus);
    }
}

void renderMenu() {
    float vw = static_cast<float>(g_gfx.viewWidth());
    float ox = g_gfx.menuOffsetX();
    g_gfx.setScreenSpace();

    // TV Splash centered (fills 480x270 in 16:9, crops 60px each side in 4:3)
    g_gfx.drawSplash(ox - 60.0f, 0.0f, 480.0f, 270.0f);
    g_gfx.fillRect(0.0f, 0.0f, vw, 270.0f, 0x000000, 0.65f);

    for (size_t i = 0; i < s_fireflies.size(); ++i) {
        const auto& f = s_fireflies[i];
        float a = 0.4f + 0.4f * std::sin(f.phase);
        g_gfx.drawSprite(Assets::TexId::particle_spark, ox + f.x, f.y, 0, 1.0f, 1.0f, 0.0f,
                         (i % 2 == 0) ? 0xf49ac1u : 0x66ffd9u, a);
    }

    g_gfx.drawOutlinedText(ox + 180.0f, 18.0f, "GLIMMERDEEP", 24.0f, 0xffffff, 0x000000, 0.5f, 0.0f);

    // Left Character Card
    g_gfx.fillRect(ox + 32.0f, 77.0f, 128.0f, 138.0f, 0x181430, 0.94f);
    g_gfx.strokeRect(ox + 32.0f, 77.0f, 128.0f, 138.0f, 2.0f, 0x5d4e9e);
    g_gfx.fillEllipse(ox + 96.0f, 132.0f, 23.0f, 7.0f, 0x261f47, 1.0f);
    g_gfx.strokeEllipse(ox + 96.0f, 132.0f, 23.0f, 7.0f, 1.0f, 0x6c5bb3, 1.0f);

    float glowAlpha = 0.18f + 0.14f * (0.5f + 0.5f * std::sin(s_menuAnimMs * 0.0035f));
    g_gfx.drawSprite(Assets::TexId::glow_soft, ox + 96.0f, 114.0f, 0, 1.8f, 1.8f, 0.0f, 0x66ffd9, glowAlpha,
                     false, 0.5f, 0.5f, BlendMode::Additive);

    int charFrame = (static_cast<int>(s_menuAnimMs / 350.0f) % 2);
    std::string playerTex = "player_" + g_save.selectedAvatar;
    g_gfx.drawSpriteKey(playerTex.c_str(), ox + 96.0f, 114.0f, charFrame, 2.0f, 2.0f);

    if (const auto* pet = Data::findPet(g_save.selectedPet)) {
        int petFrame = (static_cast<int>(s_menuAnimMs / 350.0f) % 3);
        std::string petTex = std::string("pet_") + pet->id;
        g_gfx.drawSpriteKey(petTex.c_str(), ox + 116.0f, 122.0f, petFrame, 1.15f * pet->scale, 1.15f * pet->scale);
    }

    drawButton(ox + 66.0f, 152.0f, 54.0f, 16.0f, "SKINS", s_menuFocus == 7, 0x66ffd9);
    drawButton(ox + 126.0f, 152.0f, 54.0f, 16.0f, "PETS", s_menuFocus == 8, 0x66ffd9);

    g_gfx.drawText(ox + 96.0f, 171.0f, "NAME:", 8.0f, 0x9d8ce0, 0.5f, 0.0f);
    g_gfx.fillRect(ox + 42.0f, 182.0f, 108.0f, 18.0f, 0x100d24, 1.0f);
    g_gfx.strokeRect(ox + 42.0f, 182.0f, 108.0f, 18.0f, (s_menuFocus == 6) ? 2.0f : 1.0f,
                     (s_menuFocus == 6) ? 0xffe066u : 0x6c5bb3u);
    std::string dispName = g_save.playerName.empty() ? "Wanderer" : g_save.playerName;
    g_gfx.drawText(ox + 96.0f, 191.0f, dispName, 8.0f, (s_menuFocus == 6) ? 0xffe066u : 0xffffffu, 0.5f, 0.5f);

    // Right Buttons (exact TV order)
    static const char* const labels[6] = {
        "PLAY SOLO", "CREATE CO-OP", "JOIN CO-OP", "LOCAL CO-OP", "JOURNAL", "SETTINGS"
    };
    for (int i = 0; i < 6; ++i) {
        drawButton(ox + 256.0f, 84.0f + static_cast<float>(i) * 22.0f, 142.0f, 19.0f, labels[i], s_menuFocus == i);
    }

    if (g_save.settings().showControlHints) {
        g_gfx.fillRect(0.0f, 234.0f, vw, 28.0f, 0x0b0917, 0.72f);
        g_gfx.drawText(ox + 180.0f, 246.0f, "Stick / D-Pad: Navigate | A: Select | B: Back",
                       8.0f, 0x7e71b8, 0.5f, 0.5f, 336.0f);
    }
    g_gfx.drawText(g_gfx.isWidescreen() ? (vw - 6.0f) : 354.0f, 265.0f, "v1.11.10", 8.0f, 0x6c5bb3, 1.0f, 1.0f);

    if (s_joinModalOpen) {
        g_gfx.fillRect(0.0f, 0.0f, vw, 270.0f, 0x0b0917, 0.78f);
        drawPanel(ox + 180.0f, 135.0f, 210.0f, 114.0f);
        g_gfx.drawText(ox + 180.0f, 96.0f, "ENTER INVITE CODE", 8.0f, 0xf49ac1, 0.5f, 0.5f);

        g_gfx.fillRect(ox + 112.0f, 115.0f, 136.0f, 22.0f, 0x100d24, 1.0f);
        g_gfx.strokeRect(ox + 112.0f, 115.0f, 136.0f, 22.0f, (s_modalFocus == 0) ? 2.0f : 1.0f, 0xffe066);
        std::string codeTxt = s_joinCode.empty() ? "____" : s_joinCode;
        g_gfx.drawText(ox + 180.0f, 126.0f, codeTxt, 8.0f, 0xffe066, 0.5f, 0.5f);

        drawButton(ox + 132.0f, 164.0f, 82.0f, 20.0f, "JOIN", s_modalFocus == 1);
        drawButton(ox + 228.0f, 164.0f, 82.0f, 20.0f, "CANCEL", s_modalFocus == 2);
    }

    s_menuVkb.render();
}

// =========================================================================
// SKIN BROWSER
// =========================================================================
constexpr int SKINS_PER_PAGE = 12;
int s_skinPage = 0;
int s_skinFocusArea = 0; // 0=grid, 1=nav
int s_skinGridIdx = 0;
int s_skinNavIdx = 2; // 0=prev, 1=next, 2=back
float s_skinAnimMs = 0.0f;

void enterSkins() {
    s_skinAnimMs = 0.0f;
    s_skinFocusArea = 0;
    s_skinNavIdx = 2;
    int idx = Data::findAvatarIndex(g_save.selectedAvatar);
    s_skinPage = idx / SKINS_PER_PAGE;
    s_skinGridIdx = idx % SKINS_PER_PAGE;
}

void updateSkins(float dt) {
    s_skinAnimMs += dt;
    const auto& m = g_input.menu();
    int totalPages = std::max(1, (Data::ALL_AVATAR_COUNT + SKINS_PER_PAGE - 1) / SKINS_PER_PAGE);
    int start = s_skinPage * SKINS_PER_PAGE;
    int count = std::min(SKINS_PER_PAGE, std::max(0, Data::ALL_AVATAR_COUNT - start));

    auto onPrev = [&]() {
        if (s_skinPage > 0) { g_audio.playSfx(SfxId::Swing); s_skinPage--; s_skinGridIdx = 0; }
    };
    auto onNext = [&]() {
        if (s_skinPage + 1 < totalPages) { g_audio.playSfx(SfxId::Swing); s_skinPage++; s_skinGridIdx = 0; }
    };
    auto onBack = [&]() {
        g_audio.playSfx(SfxId::Hit);
        g_scenes.goMenu();
    };
    auto selectSkin = [&](int localIdx) {
        int gi = start + localIdx;
        if (gi >= 0 && gi < Data::ALL_AVATAR_COUNT) {
            g_save.selectedAvatar = Data::ALL_AVATARS[gi].id;
            g_save.save();
            g_audio.playSfx(SfxId::Pickup);
        }
    };

    if (m.back) { onBack(); return; }
    if (m.prevTab) { onPrev(); return; }
    if (m.nextTab) { onNext(); return; }

    if (m.nav != NavDir::None) {
        g_audio.playSfx(SfxId::Swing);
        if (s_skinFocusArea == 0) {
            if (m.nav == NavDir::Left && (s_skinGridIdx % 4) > 0) s_skinGridIdx--;
            else if (m.nav == NavDir::Right && (s_skinGridIdx % 4) < 3 && s_skinGridIdx + 1 < count) s_skinGridIdx++;
            else if (m.nav == NavDir::Up) {
                if (s_skinGridIdx >= 4) s_skinGridIdx -= 4;
                else s_skinFocusArea = 1;
            } else if (m.nav == NavDir::Down) {
                if (s_skinGridIdx + 4 < count) s_skinGridIdx += 4;
                else s_skinFocusArea = 1;
            }
        } else {
            if (m.nav == NavDir::Left) s_skinNavIdx = (s_skinNavIdx + 2) % 3;
            else if (m.nav == NavDir::Right) s_skinNavIdx = (s_skinNavIdx + 1) % 3;
            else {
                s_skinFocusArea = 0;
                if (s_skinGridIdx >= count) s_skinGridIdx = std::max(0, count - 1);
            }
        }
    }

    if (m.select) {
        if (s_skinFocusArea == 0) selectSkin(s_skinGridIdx);
        else if (s_skinNavIdx == 0) onPrev();
        else if (s_skinNavIdx == 1) onNext();
        else onBack();
    }
}

void renderSkins() {
    float vw = static_cast<float>(g_gfx.viewWidth());
    float ox = g_gfx.menuOffsetX();
    g_gfx.setScreenSpace();
    g_gfx.fillRect(0.0f, 0.0f, vw, 270.0f, 0x0e0c21);

    g_gfx.drawText(ox + 16.0f, 16.0f, "SKIN BROWSER", 16.0f, 0xf49ac1, 0.0f, 0.5f);
    g_gfx.drawText(ox + 344.0f, 16.0f, Data::avatarLabel(g_save.selectedAvatar), 8.0f, 0x66ffd9, 1.0f, 0.5f);

    g_gfx.fillRect(ox + 12.0f, 36.0f, 336.0f, 184.0f, 0x181430);
    g_gfx.strokeRect(ox + 12.0f, 36.0f, 336.0f, 184.0f, 2.0f, 0x5d4e9e);

    int totalPages = std::max(1, (Data::ALL_AVATAR_COUNT + SKINS_PER_PAGE - 1) / SKINS_PER_PAGE);
    int start = s_skinPage * SKINS_PER_PAGE;
    int count = std::min(SKINS_PER_PAGE, std::max(0, Data::ALL_AVATAR_COUNT - start));
    int frame = (static_cast<int>(s_skinAnimMs / 350.0f) % 2);

    for (int i = 0; i < count; ++i) {
        const auto& av = Data::ALL_AVATARS[start + i];
        float cx = ox + 57.0f + static_cast<float>(i % 4) * 82.0f;
        float cy = 68.0f + static_cast<float>(i / 4) * 59.0f;
        bool isSel = (g_save.selectedAvatar == av.id);
        bool isFoc = (s_skinFocusArea == 0 && s_skinGridIdx == i);

        g_gfx.fillRect(cx - 38.0f, cy - 26.0f, 76.0f, 52.0f, 0x100d24);
        uint32_t border = isFoc ? 0xffe066u : (isSel ? 0x66ffd9u : 0x4a3b7du);
        g_gfx.strokeRect(cx - 38.0f, cy - 26.0f, 76.0f, 52.0f, (isFoc || isSel) ? 2.0f : 1.0f, border);

        std::string tex = std::string("player_") + av.id;
        g_gfx.drawSpriteKey(tex.c_str(), cx, cy - 8.0f, frame, 1.65f, 1.65f);
        uint32_t lcol = isFoc ? 0xffe066u : (isSel ? 0x66ffd9u : 0xffffffu);
        g_gfx.drawText(cx, cy + 16.0f, av.label, 8.0f, lcol, 0.5f, 0.5f, 72.0f);
    }

    char pbuf[16];
    std::snprintf(pbuf, sizeof(pbuf), "%d / %d", s_skinPage + 1, totalPages);
    drawButton(ox + 56.0f, 246.0f, 68.0f, 18.0f, "< PREV", s_skinFocusArea == 1 && s_skinNavIdx == 0);
    g_gfx.drawText(ox + 134.0f, 246.0f, pbuf, 8.0f, 0xb8a1ff, 0.5f, 0.5f);
    drawButton(ox + 212.0f, 246.0f, 68.0f, 18.0f, "NEXT >", s_skinFocusArea == 1 && s_skinNavIdx == 1);
    drawButton(ox + 306.0f, 246.0f, 76.0f, 18.0f, "BACK", s_skinFocusArea == 1 && s_skinNavIdx == 2);
}

// =========================================================================
// PET BROWSER
// =========================================================================
constexpr int PETS_PER_PAGE = 12;
constexpr int TOTAL_PET_OPTIONS = 1 + Data::PET_COUNT; // index 0 = None
int s_petPage = 0;
int s_petFocusArea = 0;
int s_petGridIdx = 0;
int s_petNavIdx = 2;
float s_petAnimMs = 0.0f;

int findPetOptionIdx(const std::string& id) {
    if (id.empty() || id == "none") return 0;
    for (int i = 0; i < Data::PET_COUNT; ++i) {
        if (id == Data::ALL_PETS[i].id) return i + 1;
    }
    return 0;
}

void enterPets() {
    s_petAnimMs = 0.0f;
    s_petFocusArea = 0;
    s_petNavIdx = 2;
    int idx = findPetOptionIdx(g_save.selectedPet);
    s_petPage = idx / PETS_PER_PAGE;
    s_petGridIdx = idx % PETS_PER_PAGE;
}

void updatePets(float dt) {
    s_petAnimMs += dt;
    const auto& m = g_input.menu();
    int totalPages = std::max(1, (TOTAL_PET_OPTIONS + PETS_PER_PAGE - 1) / PETS_PER_PAGE);
    int start = s_petPage * PETS_PER_PAGE;
    int count = std::min(PETS_PER_PAGE, std::max(0, TOTAL_PET_OPTIONS - start));

    auto onPrev = [&]() {
        if (s_petPage > 0) { g_audio.playSfx(SfxId::Swing); s_petPage--; s_petGridIdx = 0; }
    };
    auto onNext = [&]() {
        if (s_petPage + 1 < totalPages) { g_audio.playSfx(SfxId::Swing); s_petPage++; s_petGridIdx = 0; }
    };
    auto onBack = [&]() {
        g_audio.playSfx(SfxId::Hit);
        g_scenes.goMenu();
    };
    auto selectPet = [&](int localIdx) {
        int gi = start + localIdx;
        if (gi >= 0 && gi < TOTAL_PET_OPTIONS) {
            g_save.selectedPet = (gi == 0) ? "none" : Data::ALL_PETS[gi - 1].id;
            g_save.save();
            g_audio.playSfx(SfxId::Pickup);
        }
    };

    if (m.back) { onBack(); return; }
    if (m.prevTab) { onPrev(); return; }
    if (m.nextTab) { onNext(); return; }

    if (m.nav != NavDir::None) {
        g_audio.playSfx(SfxId::Swing);
        if (s_petFocusArea == 0) {
            if (m.nav == NavDir::Left && (s_petGridIdx % 4) > 0) s_petGridIdx--;
            else if (m.nav == NavDir::Right && (s_petGridIdx % 4) < 3 && s_petGridIdx + 1 < count) s_petGridIdx++;
            else if (m.nav == NavDir::Up) {
                if (s_petGridIdx >= 4) s_petGridIdx -= 4;
                else s_petFocusArea = 1;
            } else if (m.nav == NavDir::Down) {
                if (s_petGridIdx + 4 < count) s_petGridIdx += 4;
                else s_petFocusArea = 1;
            }
        } else {
            if (m.nav == NavDir::Left) s_petNavIdx = (s_petNavIdx + 2) % 3;
            else if (m.nav == NavDir::Right) s_petNavIdx = (s_petNavIdx + 1) % 3;
            else {
                s_petFocusArea = 0;
                if (s_petGridIdx >= count) s_petGridIdx = std::max(0, count - 1);
            }
        }
    }

    if (m.select) {
        if (s_petFocusArea == 0) selectPet(s_petGridIdx);
        else if (s_petNavIdx == 0) onPrev();
        else if (s_petNavIdx == 1) onNext();
        else onBack();
    }
}

void renderPets() {
    float vw = static_cast<float>(g_gfx.viewWidth());
    float ox = g_gfx.menuOffsetX();
    g_gfx.setScreenSpace();
    g_gfx.fillRect(0.0f, 0.0f, vw, 270.0f, 0x0e0c21);

    g_gfx.drawText(ox + 16.0f, 16.0f, "PET BROWSER", 16.0f, 0xf49ac1, 0.0f, 0.5f);
    const auto* eqPet = Data::findPet(g_save.selectedPet);
    g_gfx.drawText(ox + 344.0f, 16.0f, eqPet ? eqPet->name : "None", 8.0f, 0x66ffd9, 1.0f, 0.5f);

    g_gfx.fillRect(ox + 12.0f, 36.0f, 336.0f, 176.0f, 0x181430);
    g_gfx.strokeRect(ox + 12.0f, 36.0f, 336.0f, 176.0f, 2.0f, 0x5d4e9e);

    int totalPages = std::max(1, (TOTAL_PET_OPTIONS + PETS_PER_PAGE - 1) / PETS_PER_PAGE);
    int start = s_petPage * PETS_PER_PAGE;
    int count = std::min(PETS_PER_PAGE, std::max(0, TOTAL_PET_OPTIONS - start));
    int frame = (static_cast<int>(s_petAnimMs / 260.0f) % 3);

    for (int i = 0; i < count; ++i) {
        int gi = start + i;
        float cx = ox + 57.0f + static_cast<float>(i % 4) * 82.0f;
        float cy = 66.0f + static_cast<float>(i / 4) * 56.0f;

        bool isSel = (gi == 0) ? (g_save.selectedPet == "none" || g_save.selectedPet.empty())
                               : (g_save.selectedPet == Data::ALL_PETS[gi - 1].id);
        bool isFoc = (s_petFocusArea == 0 && s_petGridIdx == i);

        g_gfx.fillRect(cx - 38.0f, cy - 25.0f, 76.0f, 50.0f, 0x100d24);
        uint32_t border = isFoc ? 0xffe066u : (isSel ? 0x66ffd9u : 0x4a3b7du);
        g_gfx.strokeRect(cx - 38.0f, cy - 25.0f, 76.0f, 50.0f, (isFoc || isSel) ? 2.0f : 1.0f, border);

        if (gi == 0) {
            g_gfx.drawText(cx, cy - 8.0f, "--", 16.0f, 0x7e71b8, 0.5f, 0.5f);
            g_gfx.drawText(cx, cy + 15.0f, "None", 8.0f, isFoc ? 0xffe066u : (isSel ? 0x66ffd9u : 0xffffffu), 0.5f, 0.5f, 72.0f);
        } else {
            const auto& p = Data::ALL_PETS[gi - 1];
            std::string tex = std::string("pet_") + p.id;
            g_gfx.drawSpriteKey(tex.c_str(), cx, cy - 8.0f, frame, 1.75f * p.scale, 1.75f * p.scale);
            g_gfx.drawText(cx, cy + 15.0f, p.name, 8.0f, isFoc ? 0xffe066u : (isSel ? 0x66ffd9u : 0xffffffu), 0.5f, 0.5f, 72.0f);
        }
    }

    int descGi = (s_petFocusArea == 0) ? (start + s_petGridIdx) : findPetOptionIdx(g_save.selectedPet);
    const char* desc = (descGi <= 0 || descGi >= TOTAL_PET_OPTIONS)
                           ? "No pet equipped."
                           : Data::ALL_PETS[descGi - 1].description;
    g_gfx.drawText(ox + 180.0f, 222.0f, desc, 8.0f, 0xb8a1ff, 0.5f, 0.5f, 332.0f);

    char pbuf[16];
    std::snprintf(pbuf, sizeof(pbuf), "%d / %d", s_petPage + 1, totalPages);
    drawButton(ox + 56.0f, 248.0f, 68.0f, 18.0f, "< PREV", s_petFocusArea == 1 && s_petNavIdx == 0);
    g_gfx.drawText(ox + 134.0f, 248.0f, pbuf, 8.0f, 0xb8a1ff, 0.5f, 0.5f);
    drawButton(ox + 212.0f, 248.0f, 68.0f, 18.0f, "NEXT >", s_petFocusArea == 1 && s_petNavIdx == 1);
    drawButton(ox + 306.0f, 248.0f, 76.0f, 18.0f, "BACK", s_petFocusArea == 1 && s_petNavIdx == 2);
}

// =========================================================================
// JOURNAL
// =========================================================================
enum class JCat : uint8_t { Enemies = 0, Bosses, Items };
struct JEntry {
    std::string id;
    std::string name;
    std::string spriteKey;
    std::string detail;
    bool discovered = false;
    bool hasRarity = false;
    ItemRarity rarity = ItemRarity::Common;
};
constexpr int J_PER_PAGE = 8;
JCat s_jCat = JCat::Enemies;
int s_jPage = 0;
int s_jSel = 0;
int s_jArea = 1; // 0=tabs, 1=grid, 2=nav
int s_jNavIdx = 2;
float s_jAnimMs = 0.0f;
std::vector<JEntry> s_jEntries;

void rebuildJournalEntries() {
    s_jEntries.clear();
    std::vector<JEntry> disc, undisc;
    if (s_jCat == JCat::Enemies) {
        for (int i = 0; i < Data::ENEMY_COUNT; ++i) {
            const auto& e = Data::ENEMIES[i];
            bool d = g_save.isEnemyDiscovered(e.id);
            char det[96];
            std::snprintf(det, sizeof(det), "HP %d | DMG %d | %s", e.hp, e.damage, Data::enemyBehaviorName(e.behavior));
            JEntry je{ e.id, e.name, e.spriteKey, det, d, false, ItemRarity::Common };
            if (d) disc.push_back(je); else undisc.push_back(je);
        }
    } else if (s_jCat == JCat::Bosses) {
        for (int i = 0; i < Data::BOSS_COUNT; ++i) {
            const auto& b = Data::BOSSES[i];
            bool d = g_save.isBossDiscovered(b.id);
            char det[128];
            std::snprintf(det, sizeof(det), "%s (HP %d, DMG %d)", b.subtitle, b.hp, b.damage);
            JEntry je{ b.id, b.name, b.spriteKey, det, d, false, ItemRarity::Common };
            if (d) disc.push_back(je); else undisc.push_back(je);
        }
    } else {
        for (int i = 0; i < Data::WEAPON_COUNT; ++i) {
            const auto& w = Data::WEAPONS[i];
            bool d = g_save.isItemDiscovered(w.id);
            std::string det = std::string("[WEAPON - ") + Data::rarityName(w.rarity) + "] " + w.description;
            JEntry je{ w.id, w.name, w.iconKey, det, d, true, w.rarity };
            if (d) disc.push_back(je); else undisc.push_back(je);
        }
        for (int i = 0; i < Data::CONSUMABLE_COUNT; ++i) {
            const auto& c = Data::CONSUMABLES[i];
            bool d = g_save.isItemDiscovered(c.id);
            std::string det = std::string("[ITEM - ") + Data::rarityName(c.rarity) + "] " + c.description;
            JEntry je{ c.id, c.name, c.iconKey, det, d, true, c.rarity };
            if (d) disc.push_back(je); else undisc.push_back(je);
        }
        for (int i = 0; i < Data::ARTIFACT_COUNT; ++i) {
            const auto& a = Data::ARTIFACTS[i];
            bool d = g_save.isItemDiscovered(a.id);
            std::string det = std::string("[ARTIFACT - ") + Data::rarityName(a.rarity) + "] " + a.description;
            JEntry je{ a.id, a.name, a.iconKey, det, d, true, a.rarity };
            if (d) disc.push_back(je); else undisc.push_back(je);
        }
        auto byRarity = [](const JEntry& a, const JEntry& b) {
            return static_cast<int>(a.rarity) < static_cast<int>(b.rarity);
        };
        std::stable_sort(undisc.begin(), undisc.end(), byRarity);
    }
    if (s_jCat == JCat::Enemies) {
        // Enemies are ordered by the first level they appear on, then by health (lowest first)
        auto firstLevel = [](const std::string& id) {
            for (const auto& b : Data::BIOMES) {
                for (const char* n : b.enemyPool) if (id == n) return b.level;
                for (const char* n : b.elitePool) if (id == n) return b.level;
            }
            return 99;
        };
        auto hpOf = [](const std::string& id) {
            for (int i = 0; i < Data::ENEMY_COUNT; ++i) if (id == Data::ENEMIES[i].id) return Data::ENEMIES[i].hp;
            return 0;
        };
        s_jEntries.insert(s_jEntries.end(), disc.begin(), disc.end());
        s_jEntries.insert(s_jEntries.end(), undisc.begin(), undisc.end());
        std::stable_sort(s_jEntries.begin(), s_jEntries.end(), [&](const JEntry& a, const JEntry& b) {
            int la = firstLevel(a.id), lb = firstLevel(b.id);
            return la != lb ? la < lb : hpOf(a.id) < hpOf(b.id);
        });
        return;
    }
    // Discovered entries follow discovery order (items: rarity first, then discovery order), as in Phaser
    const auto& order = (s_jCat == JCat::Enemies) ? g_save.discoveredEnemies()
                      : (s_jCat == JCat::Bosses)  ? g_save.discoveredBosses() : g_save.discoveredItems();
    auto orderOf = [&order](const std::string& id) {
        return static_cast<int>(std::find(order.begin(), order.end(), id) - order.begin());
    };
    const bool byItemRarity = (s_jCat == JCat::Items);
    std::stable_sort(disc.begin(), disc.end(), [&](const JEntry& a, const JEntry& b) {
        if (byItemRarity && a.rarity != b.rarity) return static_cast<int>(a.rarity) < static_cast<int>(b.rarity);
        return orderOf(a.id) < orderOf(b.id);
    });
    s_jEntries.insert(s_jEntries.end(), disc.begin(), disc.end());
    s_jEntries.insert(s_jEntries.end(), undisc.begin(), undisc.end());
}

void enterJournal() {
    s_jAnimMs = 0.0f;
    s_jCat = JCat::Enemies;
    s_jPage = 0;
    s_jSel = 0;
    s_jArea = 1;
    s_jNavIdx = 2;
    rebuildJournalEntries();
}

void updateJournal(float dt) {
    s_jAnimMs += dt;
    const auto& m = g_input.menu();
    int totalPages = std::max(1, (static_cast<int>(s_jEntries.size()) + J_PER_PAGE - 1) / J_PER_PAGE);
    int start = s_jPage * J_PER_PAGE;
    int pageCount = std::min(J_PER_PAGE, std::max(0, static_cast<int>(s_jEntries.size()) - start));

    auto setCat = [&](JCat c) {
        if (s_jCat == c) return;
        g_audio.playSfx(SfxId::Pickup);
        s_jCat = c;
        s_jPage = 0;
        s_jSel = 0;
        rebuildJournalEntries();
    };
    auto onPrev = [&]() {
        if (s_jPage > 0) { g_audio.playSfx(SfxId::Swing); s_jPage--; s_jSel = s_jPage * J_PER_PAGE; }
    };
    auto onNext = [&]() {
        if (s_jPage + 1 < totalPages) { g_audio.playSfx(SfxId::Swing); s_jPage++; s_jSel = s_jPage * J_PER_PAGE; }
    };
    auto onBack = [&]() {
        g_audio.playSfx(SfxId::Hit);
        g_scenes.goMenu();
    };

    if (m.back) { onBack(); return; }
    if (m.prevTab) { setCat(static_cast<JCat>((static_cast<int>(s_jCat) + 2) % 3)); return; }
    if (m.nextTab) { setCat(static_cast<JCat>((static_cast<int>(s_jCat) + 1) % 3)); return; }

    if (m.nav != NavDir::None) {
        g_audio.playSfx(SfxId::Swing);
        if (s_jArea == 0) {
            if (m.nav == NavDir::Left) setCat(static_cast<JCat>((static_cast<int>(s_jCat) + 2) % 3));
            else if (m.nav == NavDir::Right) setCat(static_cast<JCat>((static_cast<int>(s_jCat) + 1) % 3));
            else if (m.nav == NavDir::Down) s_jArea = (pageCount > 0) ? 1 : 2;
            else if (m.nav == NavDir::Up) s_jArea = 2;
        } else if (s_jArea == 1) {
            int local = s_jSel - start;
            int row = local / 2;
            if (m.nav == NavDir::Right) {
                if (local % 2 == 0) { if (local + 1 < pageCount) s_jSel = start + local + 1; }
                else if (s_jPage + 1 < totalPages) {
                    s_jPage++;
                    s_jSel = std::min(s_jPage * J_PER_PAGE + row * 2, static_cast<int>(s_jEntries.size()) - 1);
                }
            } else if (m.nav == NavDir::Left) {
                if (local % 2 == 1) s_jSel = start + local - 1;
                else if (s_jPage > 0) {
                    s_jPage--;
                    int ps = s_jPage * J_PER_PAGE;
                    s_jSel = std::min(ps + row * 2 + 1, ps + J_PER_PAGE - 1);
                }
            } else if (m.nav == NavDir::Up) {
                if (local >= 2) s_jSel = start + local - 2;
                else s_jArea = 0;
            } else if (m.nav == NavDir::Down) {
                if (local + 2 < pageCount) s_jSel = start + local + 2;
                else s_jArea = 2;
            }
        } else {
            if (m.nav == NavDir::Left) s_jNavIdx = (s_jNavIdx + 2) % 3;
            else if (m.nav == NavDir::Right) s_jNavIdx = (s_jNavIdx + 1) % 3;
            else if (m.nav == NavDir::Up) s_jArea = (pageCount > 0) ? 1 : 0;
            else if (m.nav == NavDir::Down) s_jArea = 0;
        }
    }

    if (m.select && s_jArea == 2) {
        if (s_jNavIdx == 0) onPrev();
        else if (s_jNavIdx == 1) onNext();
        else onBack();
    }
}

void renderJournal() {
    float vw = static_cast<float>(g_gfx.viewWidth());
    float ox = g_gfx.menuOffsetX();
    g_gfx.setScreenSpace();
    g_gfx.fillRect(0.0f, 0.0f, vw, 270.0f, 0x0e0c21);

    int discCount = 0;
    for (const auto& e : s_jEntries) if (e.discovered) discCount++;
    char cbuf[32];
    std::snprintf(cbuf, sizeof(cbuf), "%d / %d", discCount, static_cast<int>(s_jEntries.size()));

    g_gfx.drawText(ox + 16.0f, 16.0f, "LORE JOURNAL", 16.0f, 0xf49ac1, 0.0f, 0.5f);
    g_gfx.drawText(ox + 344.0f, 16.0f, cbuf, 8.0f, 0x66ffd9, 1.0f, 0.5f);

    static const char* const tabNames[3] = { "ENEMIES", "BOSSES", "ITEMS" };
    const float tabXs[3] = { 64.0f, 180.0f, 296.0f };
    for (int t = 0; t < 3; ++t) {
        bool sel = (static_cast<int>(s_jCat) == t);
        bool foc = (s_jArea == 0 && sel);
        g_gfx.drawSpriteSized((sel || foc) ? Assets::TexId::ui_btn_hover : Assets::TexId::ui_btn,
                              ox + tabXs[t], 38.0f, 104.0f, 18.0f);
        g_gfx.drawText(ox + tabXs[t], 38.0f, tabNames[t], 8.0f, foc ? 0xffe066u : (sel ? 0xf49ac1u : 0xffffffu), 0.5f, 0.5f);
    }

    drawPanel(ox + 180.0f, 122.0f, 336.0f, 136.0f);

    int totalPages = std::max(1, (static_cast<int>(s_jEntries.size()) + J_PER_PAGE - 1) / J_PER_PAGE);
    int start = s_jPage * J_PER_PAGE;
    int pageCount = std::min(J_PER_PAGE, std::max(0, static_cast<int>(s_jEntries.size()) - start));
    if (s_jSel < start || s_jSel >= start + pageCount) s_jSel = start;

    for (int i = 0; i < pageCount; ++i) {
        int gi = start + i;
        const auto& e = s_jEntries[gi];
        float cx = ox + ((i % 2 == 0) ? 96.0f : 264.0f);
        float cy = 74.0f + static_cast<float>(i / 2) * 31.0f;
        bool sel = (gi == s_jSel);

        g_gfx.fillRect(cx - 78.0f, cy - 13.0f, 156.0f, 26.0f, sel ? 0x241c47u : 0x120f29u);
        g_gfx.strokeRect(cx - 78.0f, cy - 13.0f, 156.0f, 26.0f, 1.0f, sel ? 0xffe066u : 0x4a3b7du);

        Assets::TexId tid = Assets::findTexId(e.spriteKey.c_str());
        if (tid != Assets::TexId::COUNT) {
            const auto& sp = Assets::SPRITES[static_cast<int>(tid)];
            float maxD = static_cast<float>(std::max({ static_cast<int>(sp.frameW), static_cast<int>(sp.frameH), 1 }));
            float sc = (maxD > 20.0f) ? (20.0f / maxD) : 1.0f;
            g_gfx.drawSprite(tid, cx - 62.0f, cy, 0, sc, sc, 0.0f,
                             e.discovered ? 0xffffffu : 0x0b0917u, e.discovered ? 1.0f : 0.85f);
        } else if (isPocketWatchIconKey(e.spriteKey.c_str())) {
            drawPocketWatchIcon(g_gfx, cx - 62.0f, cy, 1.0f, 1.0f, e.discovered ? 1.0f : 0.85f, 0.5f, 0.5f, e.discovered ? -1 : 0x0b0917);
        }
        uint32_t lcol = e.hasRarity ? rarityDisplayColor(e.rarity, s_jAnimMs)
                                    : (e.discovered ? (sel ? 0xffe066u : 0xffffffu) : 0x6c5bb3u);
        g_gfx.drawText(cx - 44.0f, cy, e.discovered ? e.name : "???", 8.0f, lcol, 0.0f, 0.5f, 114.0f);
    }

    // Detail Panel
    drawPanel(ox + 180.0f, 212.0f, 336.0f, 36.0f);
    if (s_jSel >= 0 && s_jSel < static_cast<int>(s_jEntries.size())) {
        const auto& e = s_jEntries[s_jSel];
        Assets::TexId tid = Assets::findTexId(e.spriteKey.c_str());
        if (tid != Assets::TexId::COUNT) {
            const auto& sp = Assets::SPRITES[static_cast<int>(tid)];
            float maxD = static_cast<float>(std::max({ static_cast<int>(sp.frameW), static_cast<int>(sp.frameH), 1 }));
            float sc = (maxD > 24.0f) ? (24.0f / maxD) : 1.0f;
            g_gfx.drawSprite(tid, ox + 30.0f, 212.0f, 0, sc, sc, 0.0f,
                             e.discovered ? 0xffffffu : 0x0b0917u, e.discovered ? 1.0f : 0.85f);
        } else if (isPocketWatchIconKey(e.spriteKey.c_str())) {
            drawPocketWatchIcon(g_gfx, ox + 30.0f, 212.0f, 1.0f, 1.0f, e.discovered ? 1.0f : 0.85f, 0.5f, 0.5f, e.discovered ? -1 : 0x0b0917);
        }
        uint32_t tcol = e.hasRarity ? rarityDisplayColor(e.rarity, s_jAnimMs) : (e.discovered ? 0xffe066u : 0x6c5bb3u);
        g_gfx.drawText(ox + 50.0f, 204.0f, e.discovered ? e.name : "???", 8.0f, tcol, 0.0f, 0.5f, 290.0f);
        g_gfx.drawText(ox + 50.0f, 219.0f, e.discovered ? e.detail : "Not yet encountered.",
                       8.0f, e.discovered ? 0xb8a1ffu : 0x7e71b8u, 0.0f, 0.5f, 290.0f);
    }

    char pbuf[16];
    std::snprintf(pbuf, sizeof(pbuf), "%d / %d", s_jPage + 1, totalPages);
    drawButton(ox + 56.0f, 248.0f, 68.0f, 18.0f, "< PREV", s_jArea == 2 && s_jNavIdx == 0);
    g_gfx.drawText(ox + 134.0f, 248.0f, pbuf, 8.0f, 0xb8a1ff, 0.5f, 0.5f);
    drawButton(ox + 212.0f, 248.0f, 68.0f, 18.0f, "NEXT >", s_jArea == 2 && s_jNavIdx == 1);
    drawButton(ox + 306.0f, 248.0f, 76.0f, 18.0f, "BACK", s_jArea == 2 && s_jNavIdx == 2);
}

// =========================================================================
// SETTINGS
// =========================================================================
enum class STab : uint8_t { Game = 0, Audio, Controls };
struct SRow {
    std::string label;
    std::string (*getVal)();
    void (*onChange)(int dir);
};

STab s_sTab = STab::Game;
int s_sArea = 1; // 0=tabs, 1=list, 2=bottom
int s_sRow = 0;
int s_sScroll = 0;
int s_sBottom = 0; // 0=BACK, 1=CREDITS
int s_sSchemeView = 0; // 0=Classic/Pro, 1=GameCube, 2=GamePad
bool s_creditsModal = false;

std::vector<SRow> getSettingsRows() {
    if (s_sTab == STab::Game) {
        return {
            { "SCREEN SHAKE", []() -> std::string { return g_save.settings().screenShake ? "ON" : "OFF"; },
              [](int) { g_audio.playSfx(SfxId::Swing); g_save.settings().screenShake = !g_save.settings().screenShake; g_save.save(); }},
            { "PARTICLES", []() -> std::string { return g_save.settings().particlesReduced ? "REDUCED" : "FULL"; },
              [](int) { g_audio.playSfx(SfxId::Swing); g_save.settings().particlesReduced = !g_save.settings().particlesReduced; g_save.save(); }},
            { "CONTROL HINTS", []() -> std::string { return g_save.settings().showControlHints ? "ON" : "OFF"; },
              [](int) { g_audio.playSfx(SfxId::Swing); g_save.settings().showControlHints = !g_save.settings().showControlHints; g_save.save(); }},
            { "CHAT MESSAGES", []() -> std::string { return g_save.settings().chatMessages ? "ON" : "OFF"; },
              [](int) { g_audio.playSfx(SfxId::Swing); g_save.settings().chatMessages = !g_save.settings().chatMessages; g_save.save(); }},
            { "FILTER MESSAGES", []() -> std::string { return g_save.settings().filterMessages ? "ON" : "OFF"; },
              [](int) { g_audio.playSfx(SfxId::Swing); g_save.settings().filterMessages = !g_save.settings().filterMessages; g_save.save(); }},
            { "SPEEDRUN COUNTER", []() -> std::string { return g_save.settings().speedrunCounter ? "ON" : "OFF"; },
              [](int) { g_audio.playSfx(SfxId::Swing); g_save.settings().speedrunCounter = !g_save.settings().speedrunCounter; g_save.save(); }},
            { "HIDE USERNAMES", []() -> std::string { return g_save.settings().hideUsernames ? "ON" : "OFF"; },
              [](int) { g_audio.playSfx(SfxId::Swing); g_save.settings().hideUsernames = !g_save.settings().hideUsernames; g_save.save(); }},
            { "HIDE ENVIRONMENT TEXT", []() -> std::string { return g_save.settings().hideEnvironmentText ? "ON" : "OFF"; },
              [](int) { g_audio.playSfx(SfxId::Swing); g_save.settings().hideEnvironmentText = !g_save.settings().hideEnvironmentText; g_save.save(); }},
            { "CO-OP NETWORK", []() -> std::string { return g_save.settings().signalingBackend == 1 ? "MQTT" : "NOSTR"; },
              [](int) { g_audio.playSfx(SfxId::Pickup); g_save.settings().signalingBackend ^= 1; g_save.save(); }},
            { "REPLAY TUTORIAL", []() -> std::string { return "START >"; },
              [](int) {
                g_audio.playSfx(SfxId::Pickup);
                std::string name = sanitizeUsername(g_save.playerName);
                std::string pet = (g_save.selectedPet == "none") ? "" : g_save.selectedPet;
                g_localCoopActive = false;
                g_localCoopPlayers.clear();
                g_net.startSolo(name, g_save.selectedAvatar, pet);
                GameStartParams p;
                p.resetRun = true;
                p.isTutorial = true;
                p.tutorialReturnToMenu = true;
                p.floorSeed = getDailySeed(0);
                g_scenes.goGame(p);
              }},
        };
    }
    if (s_sTab == STab::Audio) {
        return {
            { "MASTER AUDIO", []() -> std::string { return g_save.settings().muted ? "MUTED" : "ON"; },
              [](int) {
                g_save.settings().muted = !g_save.settings().muted;
                g_save.save();
                g_audio.applySettings();
                if (!g_save.settings().muted) g_audio.playSfx(SfxId::Pickup);
              }},
            { "MUSIC VOLUME", []() -> std::string {
                char b[16]; std::snprintf(b, sizeof(b), "< %d%% >", g_save.settings().musicVolume); return b;
              }, [](int dir) {
                g_audio.playSfx(SfxId::Swing);
                int v = g_save.settings().musicVolume + dir * 20;
                if (v > 100) v = 0; else if (v < 0) v = 100;
                g_save.settings().musicVolume = v;
                g_save.save();
                g_audio.applySettings();
              }},
            { "SFX VOLUME", []() -> std::string {
                char b[16]; std::snprintf(b, sizeof(b), "< %d%% >", g_save.settings().sfxVolume); return b;
              }, [](int dir) {
                int v = g_save.settings().sfxVolume + dir * 20;
                if (v > 100) v = 0; else if (v < 0) v = 100;
                g_save.settings().sfxVolume = v;
                g_save.save();
                g_audio.applySettings();
                g_audio.playSfx(SfxId::Pickup);
              }},
            { "TEST SOUND", []() -> std::string { return "[PLAY]"; },
              [](int) { g_audio.playSfx(SfxId::Unlock); }},
        };
    }
    return {};
}

void enterSettings() {
    s_sTab = STab::Game;
    s_sArea = 1;
    s_sRow = 0;
    s_sScroll = 0;
    s_sBottom = 0;
    s_sSchemeView = static_cast<int>(g_input.activeScheme());
    s_creditsModal = false;
}

void updateSettings(float) {
    const auto& m = g_input.menu();

    if (s_creditsModal) {
        if (m.back || m.select) {
            g_audio.playSfx(SfxId::Hit);
            s_creditsModal = false;
        }
        return;
    }

    auto rows = getSettingsRows();
    int visibleRows = 6;

    auto selectTab = [&](STab t) {
        if (s_sTab == t) return;
        g_audio.playSfx(SfxId::Swing);
        s_sTab = t;
        s_sRow = 0;
        s_sScroll = 0;
        s_sArea = 1;
    };

    if (m.back) { g_audio.playSfx(SfxId::Hit); g_scenes.goMenu(); return; }
    if (m.prevTab) { selectTab(static_cast<STab>((static_cast<int>(s_sTab) + 2) % 3)); return; }
    if (m.nextTab) { selectTab(static_cast<STab>((static_cast<int>(s_sTab) + 1) % 3)); return; }

    if (m.nav != NavDir::None) {
        g_audio.playSfx(SfxId::Swing);
        if (s_sArea == 0) {
            if (m.nav == NavDir::Left) selectTab(static_cast<STab>((static_cast<int>(s_sTab) + 2) % 3));
            else if (m.nav == NavDir::Right) selectTab(static_cast<STab>((static_cast<int>(s_sTab) + 1) % 3));
            else if (m.nav == NavDir::Down) s_sArea = 1;
            else if (m.nav == NavDir::Up) s_sArea = 2;
        } else if (s_sArea == 1) {
            if (s_sTab == STab::Controls) {
                if (m.nav == NavDir::Left) s_sSchemeView = (s_sSchemeView + 2) % 3;
                else if (m.nav == NavDir::Right) s_sSchemeView = (s_sSchemeView + 1) % 3;
                else if (m.nav == NavDir::Up) s_sArea = 0;
                else if (m.nav == NavDir::Down) s_sArea = 2;
            } else if (!rows.empty()) {
                if (m.nav == NavDir::Left) rows[s_sRow].onChange(-1);
                else if (m.nav == NavDir::Right) rows[s_sRow].onChange(1);
                else if (m.nav == NavDir::Up) {
                    if (s_sRow > 0) { s_sRow--; if (s_sRow < s_sScroll) s_sScroll = s_sRow; }
                    else s_sArea = 0;
                } else if (m.nav == NavDir::Down) {
                    if (s_sRow + 1 < static_cast<int>(rows.size())) {
                        s_sRow++;
                        if (s_sRow >= s_sScroll + visibleRows) s_sScroll = s_sRow - visibleRows + 1;
                    } else s_sArea = 2;
                }
            }
        } else {
            if (m.nav == NavDir::Left || m.nav == NavDir::Right) s_sBottom = 1 - s_sBottom;
            else if (m.nav == NavDir::Up) s_sArea = 1;
            else if (m.nav == NavDir::Down) s_sArea = 0;
        }
    }

    if (m.select) {
        if (s_sArea == 1) {
            if (s_sTab == STab::Controls) {
                g_audio.playSfx(SfxId::Pickup);
                g_save.settings().preferredScheme = (g_save.settings().preferredScheme + 1) % 4;
                g_save.save();
            } else if (s_sRow >= 0 && s_sRow < static_cast<int>(rows.size())) {
                rows[s_sRow].onChange(1);
            }
        } else if (s_sArea == 2) {
            if (s_sBottom == 0) { g_audio.playSfx(SfxId::Hit); g_scenes.goMenu(); }
            else { g_audio.playSfx(SfxId::Pickup); s_creditsModal = true; }
        }
    }
}

void renderSettings() {
    float vw = static_cast<float>(g_gfx.viewWidth());
    float ox = g_gfx.menuOffsetX();
    g_gfx.setScreenSpace();
    g_gfx.fillRect(0.0f, 0.0f, vw, 270.0f, 0x0e0c21);

    g_gfx.drawText(ox + 16.0f, 16.0f, "SETTINGS", 16.0f, 0xf49ac1, 0.0f, 0.5f);
    std::string padBadge = std::string("CTRL: ") + InputManager::schemeLabel(g_input.activeScheme());
    g_gfx.drawText(ox + 344.0f, 16.0f, padBadge, 8.0f, 0x66ffd9, 1.0f, 0.5f);

    static const char* const tabNames[3] = { "GAME", "AUDIO", "CONTROLS" };
    const float txs[3] = { 72.0f, 180.0f, 288.0f };
    for (int t = 0; t < 3; ++t) {
        bool sel = (static_cast<int>(s_sTab) == t);
        bool foc = (s_sArea == 0 && sel);
        g_gfx.drawSpriteSized((sel || foc) ? Assets::TexId::ui_btn_hover : Assets::TexId::ui_btn,
                              ox + txs[t], 38.0f, 96.0f, 18.0f);
        g_gfx.drawText(ox + txs[t], 38.0f, tabNames[t], 8.0f, foc ? 0xffe066u : (sel ? 0xf49ac1u : 0xffffffu), 0.5f, 0.5f);
    }

    g_gfx.fillRect(ox + 12.0f, 56.0f, 336.0f, 174.0f, 0x181430);
    g_gfx.strokeRect(ox + 12.0f, 56.0f, 336.0f, 174.0f, 2.0f, 0x5d4e9e);

    if (s_sTab == STab::Controls) {
        WiiControlScheme sc = static_cast<WiiControlScheme>(s_sSchemeView);
        const char* scTitle = (s_sSchemeView == 0) ? "PRO / CLASSIC CONTROLLER"
                            : (s_sSchemeView == 1) ? "GAMECUBE CONTROLLER"
                                                   : "WII U GAMEPAD";
        g_gfx.drawText(ox + 24.0f, 68.0f, "SCHEME:", 8.0f, 0xb8a1ff, 0.0f, 0.5f);
        drawButton(ox + 100.0f, 68.0f, 22.0f, 16.0f, "<", s_sArea == 1);
        g_gfx.drawText(ox + 180.0f, 68.0f, scTitle, 8.0f, 0xffe066, 0.5f, 0.5f);
        drawButton(ox + 260.0f, 68.0f, 22.0f, 16.0f, ">", s_sArea == 1);
        char ib[12];
        std::snprintf(ib, sizeof(ib), "%d/3", s_sSchemeView + 1);
        g_gfx.drawText(ox + 336.0f, 68.0f, ib, 8.0f, 0x9d8ce0, 1.0f, 0.5f);

        const char* subDesc = (s_sSchemeView == 1)
            ? "Stick Move | C-Stick Aim | A Atk | Z Dodge"
            : "L-Stick Move | R-Stick Aim | ZR/Y Atk | A Dodge";
        g_gfx.drawText(ox + 180.0f, 84.0f, subDesc, 8.0f, 0x66ffd9, 0.5f, 0.5f, 326.0f);

        struct Callout { GameAction act; const char* lbl; float y; };
        const Callout leftCalls[4] = {
            { GameAction::Attack, "ATTACK", 108.0f },
            { GameAction::Dodge,  "DODGE",  126.0f },
            { GameAction::Drop,   "DROP",   144.0f },
            { GameAction::Map,    "MAP",    162.0f },
        };
        const Callout rightCalls[4] = {
            { GameAction::Interact, "INTERACT",  108.0f },
            { GameAction::PrevSlot, "PREV SLOT", 126.0f },
            { GameAction::NextSlot, "NEXT SLOT", 144.0f },
            { GameAction::Pause,    "PAUSE",     162.0f },
        };

        for (const auto& c : leftCalls) {
            g_gfx.drawSpriteKey(InputManager::iconForAction(sc, c.act), ox + 106.0f, c.y);
            g_gfx.drawText(ox + 95.0f, c.y, c.lbl, 8.0f, 0xffffff, 1.0f, 0.5f);
        }
        for (const auto& c : rightCalls) {
            g_gfx.drawSpriteKey(InputManager::iconForAction(sc, c.act), ox + 254.0f, c.y);
            g_gfx.drawText(ox + 265.0f, c.y, c.lbl, 8.0f, 0xffffff, 0.0f, 0.5f);
        }

        // Center silhouette
        g_gfx.fillRect(ox + 140.0f, 118.0f, 80.0f, 36.0f, 0x100d24);
        g_gfx.strokeRect(ox + 140.0f, 118.0f, 80.0f, 36.0f, 1.0f, 0x6c5bb3);
        g_gfx.drawText(ox + 180.0f, 136.0f, InputManager::schemeLabel(sc), 8.0f, 0xf49ac1, 0.5f, 0.5f);

        const char* prefNames[4] = { "AUTO", "PRO/CC", "GAMECUBE", "GAMEPAD" };
        std::string prefStr = std::string("SOLO DEFAULT: ") + prefNames[g_save.settings().preferredScheme % 4] + " (A TO CYCLE)";
        g_gfx.drawText(ox + 180.0f, 212.0f, prefStr, 8.0f, 0xb8a1ff, 0.5f, 0.5f);
    } else {
        auto rows = getSettingsRows();
        const char* titleStr = (s_sTab == STab::Game) ? "GRAPHICS & NETWORK" : "AUDIO SETTINGS";
        g_gfx.drawText(ox + 180.0f, 66.0f, titleStr, 8.0f, 0xffe066, 0.5f, 0.5f);

        int visibleRows = 6;
        int maxScroll = std::max(0, static_cast<int>(rows.size()) - visibleRows);
        bool scrollable = maxScroll > 0;
        float rowCx = ox + (scrollable ? 174.0f : 180.0f);
        float rowW = scrollable ? 292.0f : 304.0f;
        float lblX = ox + (scrollable ? 36.0f : 40.0f);
        float valX = ox + (scrollable ? 312.0f : 318.0f);

        int nShow = std::min(visibleRows, static_cast<int>(rows.size()) - s_sScroll);
        for (int i = 0; i < nShow; ++i) {
            int rIdx = s_sScroll + i;
            float ry = 89.0f + static_cast<float>(i) * 23.0f;
            bool foc = (s_sArea == 1 && s_sRow == rIdx);
            g_gfx.fillRect(rowCx - rowW * 0.5f, ry - 9.5f, rowW, 19.0f, 0x100d24);
            g_gfx.strokeRect(rowCx - rowW * 0.5f, ry - 9.5f, rowW, 19.0f, foc ? 2.0f : 1.0f, foc ? 0xffe066u : 0x4a3b7du);
            g_gfx.drawText(lblX, ry, rows[rIdx].label, 8.0f, foc ? 0xffe066u : 0xffffffu, 0.0f, 0.5f);
            g_gfx.drawText(valX, ry, rows[rIdx].getVal(), 8.0f, 0x66ffd9, 1.0f, 0.5f);
        }

        if (scrollable) {
            g_gfx.fillRect(ox + 331.0f, 78.0f, 6.0f, 140.0f, 0x100d24);
            g_gfx.strokeRect(ox + 331.0f, 78.0f, 6.0f, 140.0f, 1.0f, 0x4a3b7d);
            float thumbH = std::max(22.0f, (static_cast<float>(visibleRows) / static_cast<float>(rows.size())) * 140.0f);
            float t = static_cast<float>(s_sScroll) / static_cast<float>(maxScroll);
            float thumbY = 78.0f + t * (140.0f - thumbH);
            g_gfx.fillRect(ox + 332.0f, thumbY, 4.0f, thumbH, 0x66ffd9);
        }
    }

    drawButton(ox + 124.0f, 248.0f, 96.0f, 18.0f, "BACK", s_sArea == 2 && s_sBottom == 0);
    drawButton(ox + 236.0f, 248.0f, 96.0f, 18.0f, "CREDITS", s_sArea == 2 && s_sBottom == 1);

    if (s_creditsModal) {
        g_gfx.fillRect(0.0f, 0.0f, vw, 270.0f, 0x0b0917, 0.85f);
        g_gfx.fillRect(ox + 22.0f, 42.0f, 316.0f, 186.0f, 0x181430);
        g_gfx.strokeRect(ox + 22.0f, 42.0f, 316.0f, 186.0f, 2.0f, 0x5d4e9e);
        g_gfx.drawText(ox + 180.0f, 62.0f, "GLIMMERDEEP", 10.0f, 0xf49ac1, 0.5f, 0.5f);
        g_gfx.drawText(
            ox + 180.0f, 130.0f,
            "Written by Faraaz Jan\n"
            "Developed by Faraaz Jan\n"
            "Wii U Port using devkitPPC + WUT\n"
            "Multiplayer by Wiistero (Trystero)\n\n"
            "Music licensed from MOJI,\n"
            "NearTheAtmosphere, and David Renda\n\n"
            "Audio licensed from Vsessa,\n"
            "SolarPhasing, jeckkech, and Electrobuz",
            6.0f, 0xffffff, 0.5f, 0.5f, 300.0f
        );
        drawButton(ox + 180.0f, 206.0f, 96.0f, 18.0f, "CLOSE", true);
    }
}

} // namespace MenuScenes
