#include "scenes/game_internal.hpp"
#include "gfx/time_warp_vignette.hpp"
#include "scenes/merchant_sprites.hpp"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>

namespace GameSceneMod {

namespace {

// Floor 7's hallway (grid cell 0,1) is a 37-tile corridor that the chambers hang off, so the map draws it five cells wide
int mapCellSpan(const RoomData& r) {
    return (!r.hallwayDoors.empty() && r.widthTiles == 37) ? 5 : 1;
}

bool isAdjacentToVisited(int x, int y) {
    const auto& r = g_game.floor.rooms[y][x];
    if (!r.exists) return false;
    for (const auto& d : r.hallwayDoors) {
        if (d.targetGx >= 0 && d.targetGx < 6 && d.targetGy >= 0 && d.targetGy < 6 &&
            g_game.floor.rooms[d.targetGy][d.targetGx].visited) return true;
    }
    if (r.connections.north && y > 0 && g_game.floor.rooms[y-1][x].visited) return true;
    if (r.connections.south && y < 5 && g_game.floor.rooms[y+1][x].visited) return true;
    if (r.connections.west  && x > 0 && g_game.floor.rooms[y][x-1].visited) return true;
    if (r.connections.east  && x < 5 && g_game.floor.rooms[y][x+1].visited) return true;
    return false;
}

uint32_t roomMapColor(const RoomData& r, bool isCurrent, bool fullMap) {
    uint32_t col = r.visited ? (fullMap ? 0x6c5bb3u : 0x5d4e9eu) : 0x2b2447u;
    if (r.type == RoomType::Boss) col = 0xff47b6u;
    else if (r.type == RoomType::Merchant) col = 0x6ef3ffu;
    else if (r.type == RoomType::Healing) col = 0x66ffd9u;
    else if (r.type == RoomType::Treasure || r.type == RoomType::Secret) col = 0xffd275u;
    else if (r.type == RoomType::Anvil) col = 0x9ca3afu;
    if (isCurrent) col = fullMap ? 0xffe066u : 0xffffffu;
    return col;
}

void drawMinimap(float ox, float oy) {
    if (!g_game.currentRoom) return;
    for (int y = 0; y < 6; ++y) {
        for (int x = 0; x < 6; ++x) {
            const auto& r = g_game.floor.rooms[y][x];
            if (!r.exists) continue;
            if ((r.type == RoomType::Secret || r.type == RoomType::Anvil) && !r.secretRevealed && !r.visited) continue;
            if (!r.visited && !isAdjacentToVisited(x, y)) continue;
            bool isCur = (r.gx == g_game.currentRoom->gx && r.gy == g_game.currentRoom->gy);
            g_gfx.fillRect(ox + x * 6.0f, oy + y * 6.0f, 5.0f + (mapCellSpan(r) - 1) * 6.0f, 5.0f, roomMapColor(r, isCur, false));
        }
    }
}

void buyShopItem(int idx) {
    if (!g_game.currentRoom || idx < 0 || idx >= static_cast<int>(g_game.currentRoom->shopStock.size())) return;
    auto& entry = g_game.currentRoom->shopStock[idx];
    if (entry.sold) { g_audio.playSfx(SfxId::Hit); return; }
    int bIdx = (g_game.shopBuyerActorIdx >= 0 && g_game.shopBuyerActorIdx < static_cast<int>(g_game.localPlayers.size()))
                 ? g_game.shopBuyerActorIdx : 0;
    auto& buyer = g_game.localPlayers[bIdx];
    if (buyer.state.shards < entry.price) {
        g_audio.playSfx(SfxId::Hit);
        showToast("Not enough shards!", 0xff5d8f);
        return;
    }
    InventoryItem ni = Inventory::createItemInstance(entry.itemId);
    if (!ni.valid) return;
    buyer.state.shards -= entry.price;
    entry.sold = true;
    g_game.boughtAnything = true;
    g_audio.playSfx(SfxId::MerchantBuy);
    InventoryItem rep = Inventory::addItemToSlots(buyer.state.inventory, buyer.state.activeSlot, ni);
    if (rep.valid) {
        char uid[40]; std::snprintf(uid, sizeof(uid), "drop_%d", g_game.projSeq++);
        spawnRoomLoot(uid, LootSpawnState::Kind::Item, buyer.state.x, buyer.state.y + 10.0f, rep.id, 1, rep.uses, true);
    }
    if (g_net.mode != Net::Mode::Solo) {
        Net::Json ev = Net::Json::object();
        ev.set("peerId", buyer.state.id);
        ev.set("gx", g_game.currentRoom->gx); ev.set("gy", g_game.currentRoom->gy);
        ev.set("kind", "buy"); ev.set("uses", idx);
        g_net.broadcastInteract(ev);
    }
    if (g_game.isTutorial && g_game.currentRoom->isTutorialRoom && entry.itemId == "starstring_bow") {
        g_game.currentRoom->doorsLocked = false;
        g_game.currentRoom->cleared = true;
        g_audio.playSfx(SfxId::Unlock);
        showToast("Bought Starstring Bow! Head East!", 0x66ffd9);
    }
}

} // namespace

void addChatMessage(const std::string& sender, const std::string& text) {
    if (!g_save.settings().chatMessages) return;
    std::string filtered = g_save.settings().filterMessages ? filterProfanity(text) : text;
    std::string disp = sender.substr(0, 10) + ": " + filtered;
    g_game.chatHistory.push_back(disp);
    if (g_game.chatHistory.size() > 30) g_game.chatHistory.erase(g_game.chatHistory.begin());
    g_game.chatBubbles.push_back({ disp, 10000.0f });
    while (g_game.chatBubbles.size() > 5) g_game.chatBubbles.erase(g_game.chatBubbles.begin());
    if (g_game.chatVkb.isVisible()) g_game.chatVkb.setLogLines(g_game.chatHistory);
}

void openTeamChat() {
    g_audio.playSfx(SfxId::Swing);
    VirtualKeyboard::Options opts;
    opts.title = "TEAM CHAT";
    opts.maxLength = 42;
    opts.allowSymbols = true;
    opts.logLines = g_game.chatHistory;
    opts.onEnter = [](const std::string& val) {
        if (!val.empty()) {
            g_net.broadcastChat(val);
            addChatMessage(g_net.localName, val);
            g_audio.playSfx(SfxId::Pickup);
        }
    };
    g_game.chatVkb.open(opts);
}

void updateHudAndOverlays(float dt) {
    for (int i = static_cast<int>(g_game.chatBubbles.size()) - 1; i >= 0; --i) {
        g_game.chatBubbles[i].remainingMs -= dt;
        if (g_game.chatBubbles[i].remainingMs <= 0.0f) g_game.chatBubbles.erase(g_game.chatBubbles.begin() + i);
    }

    if (g_game.chatVkb.isVisible()) {
        g_game.chatVkb.update(dt);
        return;
    }

    const auto& m = g_input.menu();

    // Open team chat in online co-op
    if (g_net.mode != Net::Mode::Solo && !g_localCoopActive && !g_game.mapOpen && !g_game.shopOpen && !g_game.pauseOpen && m.openChat) {
        if (g_save.settings().chatMessages) {
            openTeamChat();
            return;
        }
    }

    if (g_game.pauseOpen) {
        int btnCount = g_game.isTutorial ? 4 : 3;
        bool isOnline = (g_net.mode != Net::Mode::Solo && !g_localCoopActive);
        int focusCount = btnCount + (isOnline && g_save.settings().chatMessages ? 1 : 0);
        auto runPauseBtn = [&](int idx) {
            if (idx == btnCount) { openTeamChat(); return; }
            int mapped = idx;
            if (idx >= 2) mapped = g_game.isTutorial ? idx + 1 : idx + 2;
            if (mapped == 0) { g_game.pauseOpen = false; g_audio.playSfx(SfxId::Pickup); }
            else if (mapped == 1) {
                g_save.settings().muted = !g_save.settings().muted;
                g_save.save();
                g_audio.applySettings();
            } else if (mapped == 3) {
                g_game.pauseOpen = false;
                g_save.settings().tutorialCompleted = true;
                g_save.save();
                g_audio.playSfx(SfxId::Unlock);
                if (g_game.tutorialReturnToMenu) g_scenes.goMenu();
                else {
                    GameStartParams gp; gp.levelIndex = 0; gp.floorSeed = getDailySeed(0); gp.resetRun = true;
                    g_scenes.goGame(gp);
                }
            } else if (mapped == 4) {
                g_game.pauseOpen = false;
                g_net.disconnect();
                g_audio.stopAllGameplayLoops();
                g_audio.stopBossLaughLoop();
                g_audio.setMusicTrack(MusicTrack::Menu);
                g_scenes.goMenu();
            }
        };

        if (m.back) { g_game.pauseOpen = false; return; }
        if (m.nav == NavDir::Up) { g_audio.playSfx(SfxId::Swing); g_game.pauseFocusIdx = (g_game.pauseFocusIdx - 1 + focusCount) % focusCount; }
        else if (m.nav == NavDir::Down) { g_audio.playSfx(SfxId::Swing); g_game.pauseFocusIdx = (g_game.pauseFocusIdx + 1) % focusCount; }
        if (m.select) runPauseBtn(g_game.pauseFocusIdx);
        return;
    }

    if (g_game.shopOpen && g_game.currentRoom) {
        if (m.back) { g_game.shopOpen = false; g_audio.playSfx(SfxId::Hit); return; }
        if (m.nav == NavDir::Left) { g_audio.playSfx(SfxId::Swing); g_game.shopFocusIdx = (g_game.shopFocusIdx + 3) % 4; }
        else if (m.nav == NavDir::Right) { g_audio.playSfx(SfxId::Swing); g_game.shopFocusIdx = (g_game.shopFocusIdx + 1) % 4; }
        else if (m.nav == NavDir::Up || m.nav == NavDir::Down) {
            g_audio.playSfx(SfxId::Swing);
            g_game.shopFocusIdx = (g_game.shopFocusIdx == 3) ? 1 : 3;
        }
        if (m.select) {
            if (g_game.shopFocusIdx == 3) { g_game.shopOpen = false; g_audio.playSfx(SfxId::Hit); }
            else buyShopItem(g_game.shopFocusIdx);
        }
        return;
    }

    if (g_game.mapOpen) {
        if (m.back) {
            g_game.mapOpen = false;
        }
        return;
    }
}

void renderHudAndOverlays() {
    if (!g_game.currentRoom) return;
    g_gfx.setScreenSpace();
    float vw = static_cast<float>(g_gfx.viewWidth());
    float cx = vw * 0.5f;

    drawTimeWarpVignette(g_gfx, g_gfx.viewWidth(), g_gfx.viewHeight(), g_game.timeWarpFade, g_game.timeWarpClockMs * 0.001f);

    // Boss HP Bar
    const ActiveEnemy* boss = nullptr;
    for (const auto& e : g_game.enemies) if (e.alive && e.isBoss) { boss = &e; break; }
    bool hasBoss = (boss != nullptr && boss->hp > 0.0f);
    if (hasBoss) {
        const auto* bd = Data::findBoss(boss->defId);
        g_gfx.drawSpriteSized(Assets::TexId::ui_panel, cx, 18.0f, 176.0f, 18.0f);
        g_gfx.drawText(cx, 12.0f, bd ? bd->name : "BOSS", 8.0f, 0xf49ac1, 0.5f, 0.5f);
        float pct = std::max(0.0f, std::min(1.0f, boss->hp / std::max(1.0f, boss->maxHp)));
        g_gfx.fillRect(cx - 84.0f, 19.0f, 168.0f, 5.0f, 0x100d24);
        g_gfx.fillRect(cx - 83.0f, 20.0f, 166.0f * pct, 3.0f, bd ? bd->accentColor : 0xf49ac1u);
    }

    if (g_localCoopActive) {
        // 4-Corner Local Co-op HUDs (anchored cleanly to screen corners for 4:3 & 16:9)
        const float xs[4] = { 4.0f, vw - 106.0f, 4.0f, vw - 106.0f };
        const float ys[4] = { 4.0f, 4.0f, 210.0f, 210.0f };
        static const uint32_t tagCols[4] = { 0x66ffd9, 0xffe066, 0xf49ac1, 0x6ef3ff };

        for (size_t i = 0; i < g_game.localPlayers.size() && i < 4; ++i) {
            const auto& lp = g_game.localPlayers[i];
            const auto& ps = lp.state;
            float ax = xs[i], ay = ys[i];

            g_gfx.fillRect(ax, ay, 102.0f, 56.0f, 0x100d24, 0.86f);
            g_gfx.strokeRect(ax, ay, 102.0f, 56.0f, 1.0f, 0x5d4e9e);

            char nb[24];
            std::string bn = g_save.settings().hideUsernames ? ("P" + std::to_string(i + 1)) : ps.name;
            std::snprintf(nb, sizeof(nb), "%s%s", bn.c_str(), ps.downed ? " DOWN" : "");
            g_gfx.drawText(ax + 4.0f, ay + 3.0f, nb, 8.0f, ps.downed ? 0xff5d8fu : tagCols[i]);

            g_gfx.drawSprite(Assets::TexId::item_shard, ax + 76.0f, ay + 6.0f, 0, 0.6f, 0.6f);
            g_gfx.drawText(ax + 82.0f, ay + 3.0f, std::to_string(ps.shards), 8.0f, 0x6ef3ff);

            for (int s = 0; s < 3; ++s) {
                float sx = ax + 12.0f + s * 18.0f, sy = ay + 20.0f;
                g_gfx.drawSprite(ps.activeSlot == s ? Assets::TexId::ui_slot_active : Assets::TexId::ui_slot, sx, sy, 0, 0.72f, 0.72f);
                if (ps.inventory[s].valid) {
                    g_gfx.drawSpriteKey(ps.inventory[s].iconKey.c_str(), sx, sy - 1.0f, 0, 0.72f, 0.72f);
                    float pct = std::max(0.0f, std::min(1.0f, static_cast<float>(ps.inventory[s].uses) / std::max(1, ps.inventory[s].maxUses)));
                    g_gfx.fillRect(sx - 6.0f, sy + 6.0f, 12.0f, 2.0f, 0x100d24);
                    g_gfx.fillRect(sx - 6.0f, sy + 6.0f, 12.0f * pct, 2.0f, pct > 0.35f ? 0x66ffd9u : 0xff5d8fu);
                }
            }

            const auto& activeIt = ps.inventory[ps.activeSlot];
            std::string iname = activeIt.valid ? activeIt.name : "Empty";
            if (iname.size() > 16) iname = iname.substr(0, 15) + ".";
            g_gfx.drawText(ax + 4.0f, ay + 31.0f, iname, 6.0f, 0xb8a1ff);

            int numH = std::min(8, (ps.maxHp + 1) / 2);
            for (int h = 0; h < numH; ++h) {
                int rem = ps.hp - h * 2;
                Assets::TexId hid = (rem >= 2) ? Assets::TexId::ui_heart_full
                                  : (rem == 1) ? Assets::TexId::ui_heart_half
                                               : Assets::TexId::ui_heart_empty;
                g_gfx.drawSprite(hid, ax + 7.0f + h * 7.0f, ay + 42.0f, 0, 0.75f, 0.75f);
            }
            for (int sh = 0; sh < std::min(4, ps.shield); ++sh) {
                g_gfx.drawSprite(Assets::TexId::ui_shield, ax + 74.0f + sh * 6.0f, ay + 42.0f, 0, 0.7f, 0.7f);
            }
            for (int st = 0; st < 4; ++st) {
                g_gfx.drawSprite((st < static_cast<int>(ps.stamina)) ? Assets::TexId::ui_stam_full : Assets::TexId::ui_stam_empty,
                                 ax + 7.0f + st * 7.0f, ay + 50.0f, 0, 0.8f, 0.8f);
            }

            if (!ps.downed && !lp.promptText.empty() && g_save.settings().showControlHints) {
                float py = (i < 2) ? (ay + 62.0f) : (ay - 6.0f);
                static const std::string PROHIBITED_TAG = "[PROHIBITED] ";
                const bool prohibited = lp.promptText.compare(0, PROHIBITED_TAG.size(), PROHIBITED_TAG) == 0;
                std::string label = prohibited ? lp.promptText.substr(PROHIBITED_TAG.size()) : lp.promptText;
                if (label.size() > 24) label = label.substr(0, 23) + ".";
                const char* iconKey = prohibited ? "icon_prohibited" : InputManager::iconForAction(lp.scheme, GameAction::Interact);
                const float iconScale = prohibited ? 0.5f : 0.55f;
                const float iconW = 11.0f * iconScale, gap = 2.0f;
                float tw = 0.0f, th = 0.0f;
                g_gfx.measureText(label, 4.5f, 1000.0f, tw, th);
                const float totalW = iconW + gap + tw;
                const float leftX = std::round(ax + 51.0f - totalW * 0.5f);
                const float bgW = std::max(28.0f, totalW + 6.0f);
                g_gfx.fillRect(ax + 51.0f - bgW * 0.5f, py - 4.5f, bgW, 9.0f, 0x100d24, 0.88f);
                g_gfx.strokeRect(ax + 51.0f - bgW * 0.5f, py - 4.5f, bgW, 9.0f, 1.0f, 0x5d4e9e);
                g_gfx.drawSpriteKey(iconKey, std::round(leftX + iconW * 0.5f), py, 0, iconScale, iconScale);
                g_gfx.drawText(std::round(leftX + iconW + gap), py, label, 4.5f, prohibited ? 0xff5d8fu : 0xffe066u, 0.0f, 0.5f, 1000.0f);
            }
        }

        // Top-center minimap in local co-op (kept cleanly above the y=45 dungeon room wall)
        float mapY = hasBoss ? 46.0f : 22.0f;
        g_gfx.drawSpriteSized(Assets::TexId::ui_panel, cx, mapY, 40.0f, 40.0f, 0, 0xffffff, 0.88f);
        drawMinimap(cx - 18.0f, mapY - 18.0f);
        char coord[8]; std::snprintf(coord, sizeof(coord), "%c%d", 'A' + g_game.currentRoom->gx, g_game.currentRoom->gy + 1);
        g_gfx.drawText(cx + 25.0f, mapY, coord, 7.0f, 0xffe066, 0.0f, 0.5f);
    } else {
        // Single-player / Online Co-op TV HUD
        const auto& actor = g_game.localPlayers[0];
        const auto& ps = actor.state;
        float leftX = g_gfx.isWidescreen() ? 46.0f : 38.0f;
        float rightAnchor = vw - (g_gfx.isWidescreen() ? 46.0f : 37.0f);

        // Left: 3-slot inventory stacked vertically
        for (int i = 0; i < 3; ++i) {
            float sy = 32.0f + i * 40.0f;
            g_gfx.drawSprite(ps.activeSlot == i ? Assets::TexId::ui_slot_active : Assets::TexId::ui_slot, leftX, sy, 0, 1.5f, 1.5f);
            if (ps.inventory[i].valid) {
                g_gfx.drawSpriteKey(ps.inventory[i].iconKey.c_str(), leftX, sy - 2.0f, 0, 1.5f, 1.5f);
                float pct = std::max(0.0f, std::min(1.0f, static_cast<float>(ps.inventory[i].uses) / std::max(1, ps.inventory[i].maxUses)));
                g_gfx.fillRect(leftX - 12.0f, sy + 10.0f, 24.0f, 3.0f, 0x100d24);
                g_gfx.fillRect(leftX - 12.0f, sy + 10.0f, 24.0f * pct, 3.0f, pct > 0.35f ? 0x66ffd9u : 0xff5d8fu);
            }
        }
        if (g_save.settings().showControlHints) {
            g_gfx.drawSpriteKey(InputManager::iconForAction(actor.scheme, GameAction::PrevSlot), leftX - 22.0f, 12.0f, 0, 0.85f, 0.85f);
            g_gfx.drawSpriteKey(InputManager::iconForAction(actor.scheme, GameAction::NextSlot), leftX - 22.0f, 132.0f, 0, 0.85f, 0.85f);
        }

        const auto& actItem = ps.inventory[ps.activeSlot];
        std::string selLbl = "Empty Hand";
        uint32_t selCol = 0xffffff;
        if (actItem.valid) {
            char ib[64];
            std::snprintf(ib, sizeof(ib), "%s (%d/%d)", actItem.name.c_str(), actItem.uses, actItem.maxUses);
            selLbl = ib;
            selCol = Data::rarityColor(actItem.rarity);
        }
        float lw = 0, lh = 0;
        g_gfx.measureText(selLbl, 6.0f, 76.0f, lw, lh);
        g_gfx.drawText(leftX, 138.0f, selLbl, 6.0f, selCol, 0.5f, 0.0f, 76.0f);
        if (actItem.valid) {
            g_gfx.drawText(leftX, 138.0f + lh + 3.0f, actItem.description, 6.0f, 0xb8a1ff, 0.5f, 0.0f, 76.0f);
        }

        // Bottom-left control hints
        if (g_save.settings().showControlHints) {
            const GameAction hActs[3] = { GameAction::Drop, GameAction::Dodge, GameAction::Map };
            const char* hLbls[3] = { "DROP", "DASH", "MAP" };
            for (int i = 0; i < 3; ++i) {
                float hy = 220.0f + i * 15.0f;
                g_gfx.drawSpriteKey(InputManager::iconForAction(actor.scheme, hActs[i]), 16.0f, hy, 0, 0.95f, 0.95f);
                g_gfx.drawText(26.0f, hy, hLbls[i], 8.0f, 0x9d8ce0, 0.0f, 0.5f);
            }
        }

        // Right: Minimap + Coord + Hearts + Shields + Stamina + Shards + Status + Allies + Speedrun
        g_gfx.drawSpriteSized(Assets::TexId::ui_panel, rightAnchor, 32.0f, 50.0f, 50.0f, 0, 0xffffff, 0.88f);
        drawMinimap(rightAnchor - 18.0f, 14.0f);
        char coord[8]; std::snprintf(coord, sizeof(coord), "%c%d", 'A' + g_game.currentRoom->gx, g_game.currentRoom->gy + 1);
        g_gfx.drawText(rightAnchor, 61.0f, coord, 8.0f, 0xffe066, 0.5f, 0.0f);

        int numH = std::min(10, (ps.maxHp + 1) / 2);
        int cols = (numH <= 8) ? 4 : 5;
        for (int i = 0; i < numH; ++i) {
            int row = i / cols, col = i % cols;
            int rowCnt = std::min(cols, numH - row * cols);
            float sx = rightAnchor - ((rowCnt - 1) * 11.0f) * 0.5f + col * 11.0f;
            float sy = 76.0f + row * 10.0f;
            int rem = ps.hp - i * 2;
            Assets::TexId hid = (rem >= 2) ? Assets::TexId::ui_heart_full
                              : (rem == 1) ? Assets::TexId::ui_heart_half
                                           : Assets::TexId::ui_heart_empty;
            g_gfx.drawSprite(hid, std::round(sx), sy);
        }

        for (int i = 0; i < std::min(6, ps.shield); ++i) {
            g_gfx.drawSprite(Assets::TexId::ui_shield, rightAnchor - 29.0f + i * 8.0f, 97.0f);
        }
        for (int i = 0; i < 4; ++i) {
            g_gfx.drawSprite((i < static_cast<int>(ps.stamina)) ? Assets::TexId::ui_stam_full : Assets::TexId::ui_stam_empty,
                             rightAnchor - 29.0f + i * 9.0f, 108.0f);
        }
        g_gfx.drawSprite(Assets::TexId::item_shard, rightAnchor + 10.0f, 108.0f, 0, 0.75f, 0.75f);
        g_gfx.drawText(rightAnchor + 17.0f, 104.0f, std::to_string(ps.shards), 8.0f, 0x6ef3ff);

        for (size_t i = 0; i < ps.statusEffects.size() && i < 4; ++i) {
            uint32_t sc = Data::statusMeta(ps.statusEffects[i].id).color;
            g_gfx.fillRect(rightAnchor - 31.0f + i * 18.0f, 120.0f, 6.0f, 6.0f, sc);
            g_gfx.strokeRect(rightAnchor - 31.0f + i * 18.0f, 120.0f, 6.0f, 6.0f, 1.0f, 0x100d24);
        }

        int allyIdx = 0;
        for (const auto& kv : g_game.remotePlayers) {
            if (allyIdx >= 3) break;
            const auto& al = kv.second.snap;
            char ab[32];
            if (al.downed) std::snprintf(ab, sizeof(ab), "%s DOWN", al.name.substr(0, 6).c_str());
            else std::snprintf(ab, sizeof(ab), "%s %d/%d", al.name.substr(0, 6).c_str(), al.hp, al.maxHp);
            g_gfx.drawText(rightAnchor - 31.0f, 134.0f + allyIdx * 11.0f, ab, 8.0f, al.downed ? 0xff5d8fu : 0xb8a1ffu);
            allyIdx++;
        }

        if (g_save.settings().speedrunCounter) {
            uint32_t tot = static_cast<uint32_t>(g_game.elapsedMs);
            uint32_t mins = tot / 60000;
            uint32_t secs = (tot % 60000) / 1000;
            uint32_t ms = tot % 1000;
            char sb[24];
            std::snprintf(sb, sizeof(sb), "%02u:%02u.%03u", mins, secs, ms);
            g_gfx.drawText(rightAnchor - 31.0f, 134.0f + (allyIdx > 0 ? allyIdx * 11.0f + 2.0f : 0.0f), sb, 8.0f, 0xffe066);
        }

        // Bottom prompt pill
        if (!actor.promptText.empty() && !ps.downed && g_save.settings().showControlHints) {
            const float iconW = 11.0f * 0.95f, gap = 4.0f;
            float tw = 0.0f, th = 0.0f;
            g_gfx.measureText(actor.promptText, 8.0f, 1000.0f, tw, th);
            const float totalW = iconW + gap + tw;
            const float leftX = std::round(cx - totalW * 0.5f);
            const float bgW = totalW + 12.0f, bgH = std::max(14.0f, th + 6.0f);
            g_gfx.fillRect(cx - bgW * 0.5f, 254.0f - bgH * 0.5f, bgW, bgH, 0x100d24, 0.85f);
            g_gfx.drawSpriteKey(InputManager::iconForAction(actor.scheme, GameAction::Interact), std::round(leftX + iconW * 0.5f), 254.0f, 0, 0.95f, 0.95f);
            g_gfx.drawText(std::round(leftX + iconW + gap), 254.0f, actor.promptText, 8.0f, 0xffffff, 0.0f, 0.5f, 1000.0f);
        }
    }

    // Toast
    if (g_game.toastMs > 0.0f && !g_game.toastMsg.empty() && !g_save.settings().hideEnvironmentText) {
        float ty = g_localCoopActive ? (hasBoss ? 82.0f : 60.0f) : (hasBoss ? 34.0f : 12.0f);
        g_gfx.drawOutlinedText(cx, ty, g_game.toastMsg, 8.0f, g_game.toastColor, 0x000000, 0.5f, 0.0f, 240.0f);
    }

    // Chat bubbles
    if (g_save.settings().chatMessages && !g_game.chatBubbles.empty()) {
        float by = 244.0f;
        for (int i = static_cast<int>(g_game.chatBubbles.size()) - 1; i >= 0; --i) {
            g_gfx.drawText(vw - 6.0f, by, g_game.chatBubbles[i].text, 6.0f, 0xffffff, 1.0f, 1.0f, 148.0f);
            by -= 11.0f;
        }
    }

    // Spectate bar
    if (!g_localCoopActive && g_game.curPlayer().downed && g_net.mode != Net::Mode::Solo) {
        auto it = g_game.remotePlayers.find(g_game.spectateTargetId);
        if (it != g_game.remotePlayers.end()) {
            g_gfx.fillRect(cx - 92.0f, 239.0f, 184.0f, 22.0f, 0x100d24, 0.9f);
            g_gfx.strokeRect(cx - 92.0f, 239.0f, 184.0f, 22.0f, 1.0f, 0x66ffd9);
            g_gfx.drawText(cx, 250.0f, "SPEC: " + it->second.snap.name.substr(0, 10), 8.0f, 0xffe066, 0.5f, 0.5f);
            bool multi = g_game.remotePlayers.size() > 1;
            float a = multi ? 1.0f : 0.45f;
            for (int s = -1; s <= 1; s += 2) {
                float bx = cx + 78.0f * s;
                g_gfx.drawSpriteSized(Assets::TexId::ui_btn, bx, 250.0f, 22.0f, 16.0f, 0, 0xffffff, a);
                g_gfx.drawText(bx, 250.0f, s < 0 ? "<" : ">", 8.0f, 0xffffff, 0.5f, 0.5f);
            }
        }
    }

    // Full Map Overlay
    if (g_game.mapOpen) {
        g_gfx.fillRect(0.0f, 0.0f, vw, 270.0f, 0x0b0917, 0.72f);
        g_gfx.drawSpriteSized(Assets::TexId::ui_panel, cx, 135.0f, 260.0f, 196.0f);
        if (g_game.isTutorial) {
            g_gfx.drawText(cx, 50.0f, "TUTORIAL GROUNDS", 8.0f, 0xf49ac1, 0.5f, 0.5f);
            g_gfx.drawText(cx, 64.0f, "Learn the ropes of Glimmerdeep!", 8.0f, 0x66ffd9, 0.5f, 0.5f);
        } else {
            const auto& biome = Data::BIOMES[std::min(g_game.levelIndex, Data::BIOME_COUNT - 1)];
            const auto& mod = Data::modifierDef(g_game.floor.modifier);
            char tb[64]; std::snprintf(tb, sizeof(tb), "FLOOR %d: %s", biome.level, biome.name);
            g_gfx.drawText(cx, 50.0f, tb, 8.0f, 0xf49ac1, 0.5f, 0.5f, 240.0f);
            g_gfx.drawText(cx, 64.0f, std::string(mod.name) + " - " + mod.description, 8.0f, 0x66ffd9, 0.5f, 0.5f, 236.0f);
        }

        float mox = cx - 60.0f, moy = 84.0f, step = 20.0f;
        for (int y = 0; y < 6; ++y) {
            for (int x = 0; x < 6; ++x) {
                const auto& r = g_game.floor.rooms[y][x];
                if (!r.exists) continue;
                if ((r.type == RoomType::Secret || r.type == RoomType::Anvil) && !r.secretRevealed && !r.visited) continue;
                if (!r.visited && !isAdjacentToVisited(x, y)) continue;
                float rx = mox + x * step, ry = moy + y * step;
                const int span = mapCellSpan(r);
                const float wBar = 14.0f + (span - 1) * step;
                if (span > 1) {
                    for (int k = 1; k < span; ++k) {
                        if (y < 5 && g_game.floor.rooms[y + 1][x + k].exists) g_gfx.fillRect(rx + k * step + 6.0f, ry + 14.0f, 2.0f, 6.0f, 0x5d4e9e);
                    }
                    if (x + span < 6 && g_game.floor.rooms[y][x + span].exists) g_gfx.fillRect(rx + wBar, ry + 6.0f, 6.0f, 2.0f, 0x5d4e9e);
                } else {
                    if (r.connections.east) g_gfx.fillRect(rx + 14.0f, ry + 6.0f, 6.0f, 2.0f, 0x5d4e9e);
                    if (r.connections.south) g_gfx.fillRect(rx + 6.0f, ry + 14.0f, 2.0f, 6.0f, 0x5d4e9e);
                }
                bool isCur = (r.gx == g_game.currentRoom->gx && r.gy == g_game.currentRoom->gy);
                g_gfx.fillRect(rx, ry, wBar, 14.0f, 0x100d24);
                g_gfx.fillRect(rx + 1.0f, ry + 1.0f, wBar - 2.0f, 12.0f, roomMapColor(r, isCur, true));
            }
        }
        g_gfx.drawText(cx, 216.0f, "You: Gold  Boss: Pink  Shop: Cyan  Heal: Mint", 8.0f, 0xb8a1ff, 0.5f, 0.5f, 240.0f);
    }

    // Shop Overlay
    if (g_game.shopOpen && g_game.currentRoom) {
        g_gfx.fillRect(0.0f, 0.0f, vw, 270.0f, 0x0b0917, 0.78f);
        g_gfx.drawSpriteSized(Assets::TexId::ui_panel, cx, 135.0f, 344.0f, 218.0f);
        {
            std::string shopTitle = merchantName(g_game.currentRoom->merchantId);
            for (char& ch : shopTitle) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
            shopTitle += "'S MAGICAL WARES";
            g_gfx.drawText(cx, 38.0f, shopTitle.c_str(), 8.0f, 0xffd275, 0.5f, 0.5f);
        }
        int bIdx = (g_game.shopBuyerActorIdx >= 0 && g_game.shopBuyerActorIdx < static_cast<int>(g_game.localPlayers.size()))
                     ? g_game.shopBuyerActorIdx : 0;
        int shards = g_game.localPlayers[bIdx].state.shards;
        char sb[64]; std::snprintf(sb, sizeof(sb), "Shards: %d (D-Pad, A Buy, B Close)", shards);
        g_gfx.drawText(cx, 52.0f, sb, 8.0f, 0x6ef3ff, 0.5f, 0.5f, 320.0f);

        for (size_t i = 0; i < g_game.currentRoom->shopStock.size() && i < 3; ++i) {
            const auto& st = g_game.currentRoom->shopStock[i];
            float cardX = (cx - 108.0f) + i * 108.0f;
            float cardY = 134.0f;
            g_gfx.drawSpriteSized(Assets::TexId::ui_panel, cardX, cardY, 102.0f, 130.0f);
            if (g_game.shopFocusIdx == static_cast<int>(i)) {
                g_gfx.strokeRect(cardX - 53.0f, cardY - 67.0f, 106.0f, 134.0f, 2.0f, 0xffe066);
            }
            std::string iconKey = "item_" + st.itemId;
            g_gfx.drawSpriteKey(iconKey.c_str(), cardX, cardY - 44.0f, 0, 1.5f, 1.5f);

            std::string nm = st.itemId, desc;
            ItemRarity rar = ItemRarity::Common;
            if (const auto* w = Data::findWeapon(st.itemId)) { nm = w->name; desc = w->description; rar = w->rarity; }
            else if (const auto* c = Data::findConsumable(st.itemId)) { nm = c->name; desc = c->description; rar = c->rarity; }
            else if (const auto* a = Data::findArtifact(st.itemId)) { nm = a->name; desc = a->description; rar = a->rarity; }

            g_gfx.drawText(cardX, cardY - 26.0f, nm, 8.0f, Data::rarityColor(rar), 0.5f, 0.0f, 92.0f);
            g_gfx.drawText(cardX, cardY + 4.0f, desc, 8.0f, 0xb8a1ff, 0.5f, 0.0f, 92.0f);
            char pb[24];
            if (st.sold) std::snprintf(pb, sizeof(pb), "SOLD");
            else std::snprintf(pb, sizeof(pb), "%d SHARDS", st.price);
            uint32_t pc = st.sold ? 0x7e71b8u : (shards >= st.price ? 0x66ffd9u : 0xff5d8fu);
            g_gfx.drawText(cardX, cardY + 48.0f, pb, 8.0f, pc, 0.5f, 0.5f);
        }
        g_gfx.drawText(cx, 222.0f, "[CLOSE]", 8.0f, (g_game.shopFocusIdx == 3) ? 0xffe066u : 0xf49ac1u, 0.5f, 0.5f);
    }

    // Pause Overlay
    if (g_game.pauseOpen) {
        g_gfx.fillRect(0.0f, 0.0f, vw, 270.0f, 0x0b0917, 0.75f);
        bool isOnline = (g_net.mode != Net::Mode::Solo && !g_localCoopActive);
        float menuX = isOnline ? (cx - 78.0f) : cx;
        float panW = isOnline ? 156.0f : 180.0f;
        float panH = g_game.isTutorial ? 138.0f : 114.0f;
        g_gfx.fillRect(menuX - panW * 0.5f, 135.0f - panH * 0.5f, panW, panH, 0x181430, 0.96f);
        g_gfx.strokeRect(menuX - panW * 0.5f, 135.0f - panH * 0.5f, panW, panH, 2.0f, 0x5d4e9e);
        g_gfx.drawText(menuX, g_game.isTutorial ? 80.0f : 92.0f, "PAUSED", 8.0f, 0xf49ac1, 0.5f, 0.5f);

        std::vector<std::string> labels;
        labels.push_back("RESUME");
        labels.push_back(g_save.settings().muted ? "AUDIO: OFF" : "AUDIO: ON");
        if (g_game.isTutorial) labels.push_back("SKIP TUTORIAL");
        labels.push_back("QUIT TO MENU");

        float startY = g_game.isTutorial ? 106.0f : 120.0f;
        const int btnN = static_cast<int>(labels.size());
        for (size_t i = 0; i < labels.size(); ++i) {
            float by = startY + i * 24.0f;
            bool foc = (g_game.pauseFocusIdx == static_cast<int>(i));
            g_gfx.drawSpriteSized(foc ? Assets::TexId::ui_btn_hover : Assets::TexId::ui_btn,
                                  menuX, by, isOnline ? 120.0f : 128.0f, 20.0f);
            g_gfx.drawText(menuX, by, labels[i], 8.0f, foc ? 0xffe066u : 0xffffffu, 0.5f, 0.5f);
        }

        if (isOnline) {
            float px = cx + 82.0f;
            g_gfx.fillRect(px - 73.0f, 58.0f, 146.0f, 154.0f, 0x181430, 0.96f);
            g_gfx.strokeRect(px - 73.0f, 58.0f, 146.0f, 154.0f, 2.0f, 0x5d4e9e);
            g_gfx.drawText(px, 70.0f, "PLAYERS", 8.0f, 0x66ffd9, 0.5f, 0.5f);
            g_gfx.drawText(px, 84.0f, "CODE: " + g_net.inviteCode, 8.0f, 0xffe066, 0.5f, 0.5f, 136.0f);
            for (size_t i = 0; i < g_net.players.size() && i < 4; ++i) {
                const auto& p = g_net.players[i];
                bool isSelf = (p.peerId == g_net.localPeerId);
                std::string lbl = p.name.substr(0, 10) + (p.isHost ? "*" : "");
                g_gfx.drawText(px - 60.0f, 104.0f + i * 20.0f, lbl, 8.0f, isSelf ? 0xffe066u : 0xffffffu, 0.0f, 0.5f);
            }
            if (g_save.settings().chatMessages) {
                bool foc = g_game.pauseFocusIdx == btnN;
                g_gfx.drawSpriteSized(foc ? Assets::TexId::ui_btn_hover : Assets::TexId::ui_btn, px, 192.0f, 120.0f, 20.0f);
                g_gfx.drawText(px, 192.0f, "CHAT", 8.0f, foc ? 0xffe066u : 0xffffffu, 0.5f, 0.5f);
            }
        }
    }

    g_game.chatVkb.render();
}

// ---------------------------------------------------------------------------------------------------------------------
// Wii U GamePad screen (logical 427x240): floor map + inventory, with touch slot selection
// ---------------------------------------------------------------------------------------------------------------------
namespace {

constexpr float GP_SLOT_Y = 92.0f;
constexpr float GP_SLOT_SIZE = 56.0f;
const float GP_SLOT_XS[3] = { 258.0f, 321.0f, 384.0f };

// The actor whose inventory the GamePad shows: the GamePad's player in local co-op, otherwise the single local player
int gamepadActorIdx() {
    if (g_game.localPlayers.empty()) return -1;
    if (!g_localCoopActive) return 0;
    for (size_t i = 0; i < g_game.localPlayers.size(); ++i) {
        if (g_game.localPlayers[i].scheme == WiiControlScheme::GamePad) return static_cast<int>(i);
    }
    return -1;
}

void drawGamepadSlot(const PlayerStateSnapshot& ps, int i, float cx, float cy, float scale) {
    g_gfx.drawSprite(ps.activeSlot == i ? Assets::TexId::ui_slot_active : Assets::TexId::ui_slot, cx, cy, 0, scale, scale);
    if (ps.inventory[i].valid) {
        g_gfx.drawSpriteKey(ps.inventory[i].iconKey.c_str(), cx, cy - scale, 0, scale, scale);
        float pct = std::max(0.0f, std::min(1.0f, static_cast<float>(ps.inventory[i].uses) / std::max(1, ps.inventory[i].maxUses)));
        float bw = 22.0f * scale;
        g_gfx.fillRect(cx - bw * 0.5f, cy + 11.0f * scale - 1.0f, bw, 3.0f, 0x100d24);
        g_gfx.fillRect(cx - bw * 0.5f, cy + 11.0f * scale - 1.0f, bw * pct, 3.0f, pct > 0.35f ? 0x66ffd9u : 0xff5d8fu);
    }
}

} // namespace

void updateGamepadTouch() {
    const auto& t = g_input.touch();
    if (!t.pressed || g_game.mapOpen || g_game.shopOpen || g_game.pauseOpen || g_game.chatVkb.isVisible() ||
        g_game.transitioningLevel) return;
    int ai = gamepadActorIdx();
    if (ai < 0) return;
    auto& ps = g_game.localPlayers[ai].state;
    if (ps.downed) return;
    for (int i = 0; i < 3; ++i) {
        if (t.x >= GP_SLOT_XS[i] - GP_SLOT_SIZE * 0.5f && t.x <= GP_SLOT_XS[i] + GP_SLOT_SIZE * 0.5f &&
            t.y >= GP_SLOT_Y - GP_SLOT_SIZE * 0.5f && t.y <= GP_SLOT_Y + GP_SLOT_SIZE * 0.5f) {
            if (ps.activeSlot != i) {
                ps.activeSlot = i;
                g_audio.playSfx(SfxId::Swing);
            }
            return;
        }
    }
}

void renderGamepadScreen() {
    g_gfx.setScreenSpace();
    if (!g_game.currentRoom) return;

    // Left: floor map
    g_gfx.drawSpriteSized(Assets::TexId::ui_panel, 107.0f, 120.0f, 206.0f, 224.0f);
    if (g_game.isTutorial) {
        g_gfx.drawText(107.0f, 26.0f, "TUTORIAL GROUNDS", 8.0f, 0xf49ac1, 0.5f, 0.5f);
    } else {
        const auto& biome = Data::BIOMES[std::min(g_game.levelIndex, Data::BIOME_COUNT - 1)];
        const auto& mod = Data::modifierDef(g_game.floor.modifier);
        char tb[64]; std::snprintf(tb, sizeof(tb), "FLOOR %d: %s", biome.level, biome.name);
        g_gfx.drawText(107.0f, 26.0f, tb, 8.0f, 0xf49ac1, 0.5f, 0.5f, 180.0f);
        g_gfx.drawText(107.0f, 38.0f, mod.name, 6.0f, 0x66ffd9, 0.5f, 0.5f, 180.0f);
    }
    const float mox = 107.0f - 75.0f, moy = 52.0f, step = 25.0f;
    for (int y = 0; y < 6; ++y) {
        for (int x = 0; x < 6; ++x) {
            const auto& r = g_game.floor.rooms[y][x];
            if (!r.exists) continue;
            if ((r.type == RoomType::Secret || r.type == RoomType::Anvil) && !r.secretRevealed && !r.visited) continue;
            if (!r.visited && !isAdjacentToVisited(x, y)) continue;
            float rx = mox + x * step, ry = moy + y * step;
            const int span = mapCellSpan(r);
            const float wBar = 19.0f + (span - 1) * step;
            if (span > 1) {
                for (int k = 1; k < span; ++k) {
                    if (y < 5 && g_game.floor.rooms[y + 1][x + k].exists) g_gfx.fillRect(rx + k * step + 8.0f, ry + 19.0f, 3.0f, 6.0f, 0x5d4e9e);
                }
                if (x + span < 6 && g_game.floor.rooms[y][x + span].exists) g_gfx.fillRect(rx + wBar, ry + 8.0f, 6.0f, 3.0f, 0x5d4e9e);
            } else {
                if (r.connections.east) g_gfx.fillRect(rx + 19.0f, ry + 8.0f, 6.0f, 3.0f, 0x5d4e9e);
                if (r.connections.south) g_gfx.fillRect(rx + 8.0f, ry + 19.0f, 3.0f, 6.0f, 0x5d4e9e);
            }
            bool isCur = (r.gx == g_game.currentRoom->gx && r.gy == g_game.currentRoom->gy);
            g_gfx.fillRect(rx, ry, wBar, 19.0f, 0x100d24);
            g_gfx.fillRect(rx + 1.0f, ry + 1.0f, wBar - 2.0f, 17.0f, roomMapColor(r, isCur, true));
        }
    }
    g_gfx.drawText(107.0f, 214.0f, "You: Gold  Boss: Pink  Shop: Cyan", 6.0f, 0xb8a1ff, 0.5f, 0.5f, 190.0f);

    // Right: inventory
    g_gfx.drawSpriteSized(Assets::TexId::ui_panel, 321.0f, 120.0f, 202.0f, 224.0f);
    int ai = gamepadActorIdx();
    if (ai >= 0) {
        const auto& actor = g_game.localPlayers[ai];
        const auto& ps = actor.state;
        g_gfx.drawText(321.0f, 26.0f, g_localCoopActive ? ("PLAYER " + std::to_string(ai + 1) + " INVENTORY") : std::string("INVENTORY"),
                       8.0f, 0xf49ac1, 0.5f, 0.5f, 190.0f);
        g_gfx.drawText(321.0f, 40.0f, "TAP A SLOT TO EQUIP", 6.0f, 0x7e71b8, 0.5f, 0.5f);
        for (int i = 0; i < 3; ++i) drawGamepadSlot(ps, i, GP_SLOT_XS[i], GP_SLOT_Y, 2.5f);

        const auto& it = ps.inventory[ps.activeSlot];
        if (it.valid) {
            g_gfx.drawText(321.0f, 134.0f, it.name, 8.0f, Data::rarityColor(it.rarity), 0.5f, 0.0f, 186.0f);
            char ub[32]; std::snprintf(ub, sizeof(ub), "USES %d/%d", it.uses, it.maxUses);
            g_gfx.drawText(321.0f, 146.0f, ub, 6.0f, 0x66ffd9, 0.5f, 0.0f);
            g_gfx.drawText(321.0f, 158.0f, it.description, 6.0f, 0xb8a1ff, 0.5f, 0.0f, 186.0f);
        } else {
            g_gfx.drawText(321.0f, 134.0f, "Empty Hand", 8.0f, 0xffffff, 0.5f, 0.0f);
        }
        char hb[48];
        std::snprintf(hb, sizeof(hb), "HP %d/%d", ps.hp, ps.maxHp);
        g_gfx.drawText(238.0f, 214.0f, hb, 8.0f, 0xff5d8f, 0.0f, 0.5f);
        std::snprintf(hb, sizeof(hb), "SHARDS %d", ps.shards);
        g_gfx.drawText(404.0f, 214.0f, hb, 8.0f, 0xffe066, 1.0f, 0.5f);
    } else {
        // Local co-op without a GamePad player: read-only overview of every player's loadout
        g_gfx.drawText(321.0f, 26.0f, "PARTY LOADOUT", 8.0f, 0xf49ac1, 0.5f, 0.5f);
        for (size_t i = 0; i < g_game.localPlayers.size() && i < 4; ++i) {
            const auto& ps = g_game.localPlayers[i].state;
            float ry = 62.0f + static_cast<float>(i) * 44.0f;
            g_gfx.drawText(236.0f, ry - 8.0f, "P" + std::to_string(i + 1), 8.0f, 0xffe066, 0.0f, 0.5f);
            for (int s = 0; s < 3; ++s) drawGamepadSlot(ps, s, 286.0f + static_cast<float>(s) * 46.0f, ry, 1.5f);
        }
    }
}

} // namespace GameSceneMod
