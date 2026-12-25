#include "scenes/game_internal.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace GameSceneMod {

namespace {

constexpr float PI_F = 3.14159265f;

float dist2(float x0, float y0, float x1, float y1) {
    return std::hypot(x1 - x0, y1 - y0);
}

float distToSeg(float px, float py, float x0, float y0, float x1, float y1) {
    float dx = x1 - x0, dy = y1 - y0, l2 = dx * dx + dy * dy;
    float t = (l2 > 0.0f) ? std::max(0.0f, std::min(1.0f, ((px - x0) * dx + (py - y0) * dy) / l2)) : 0.0f;
    return std::hypot(px - (x0 + t * dx), py - (y0 + t * dy));
}

} // namespace

int countClearedLevel7Chambers() {
    int count = 0;
    for (int i = 1; i <= 4; ++i) {
        const auto& top = g_game.floor.rooms[0][i];
        const auto& bot = g_game.floor.rooms[2][i];
        if (top.exists && top.cleared) count++;
        if (bot.exists && bot.cleared) count++;
    }
    return count;
}

bool areAllLevel7ChambersCleared() {
    return countClearedLevel7Chambers() >= 8;
}

void spawnEnemyEntity(const std::string& uid, const std::string& defId, float x, float y,
                      float hp, float maxHp, bool isElite, bool isBoss, bool spawnIn) {
    ActiveEnemy e;
    e.uid = uid;
    e.defId = defId;
    e.x = e.targetX = x;
    e.y = e.targetY = y;
    e.hp = hp;
    e.maxHp = maxHp;
    e.isElite = isElite;
    e.isBoss = isBoss;
    e.immovable = (defId == "tutorial_dummy");

    float spd = 40.0f;
    int dmg = 1;
    float atkCd = 2000.0f;
    if (isBoss) {
        if (const auto* bd = Data::findBoss(defId)) {
            g_save.discoverBoss(defId);
            spd = bd->speed;
            dmg = bd->damage;
            atkCd = 1400.0f;
        }
    } else if (const auto* ed = Data::findEnemy(defId)) {
        if (defId != "tutorial_dummy") g_save.discoverEnemy(defId);
        spd = ed->speed;
        dmg = ed->damage;
        e.behavior = ed->behavior;
        atkCd = ed->attackCooldownMs > 0 ? static_cast<float>(ed->attackCooldownMs) : 2000.0f;
    }

    if (g_game.floor.modifier == LevelModifierId::MischievousSpirits) spd *= 1.15f;
    if (g_game.floor.modifier == LevelModifierId::SleepyNight) spd *= 0.85f;
    if (g_game.floor.modifier == LevelModifierId::GreedyShadows) dmg += 1;

    e.speed = spd;
    e.damage = dmg;
    e.attackCooldownMs = atkCd;
    e.aiTimerMs = static_cast<float>(300 + (std::rand() % 600));
    if (spawnIn && defId != "tutorial_dummy" && defId != "nyarlathotep") {
        e.spawnTotalMs = isBoss ? BOSS_SPAWN_IN_MS : ENEMY_SPAWN_IN_MS;
        e.spawnInMs = e.spawnTotalMs;
    }
    g_game.enemies.push_back(e);
}

void putEnemyStatus(Net::Json& ev, const ActiveEnemy& e) {
    Net::Json st = Net::Json::object();
    bool any = false;
    auto put = [&](const char* key, float ms) {
        if (ms <= 0.0f) return;
        st.set(key, static_cast<int>(ms));
        any = true;
    };
    put("slowedMs", e.slowedMs);
    put("burningMs", e.burningMs);
    put("frostSlowMs", e.frostSlowMs);
    put("windSlowMs", e.windSlowMs);
    put("frozenMs", e.frozenMs);
    put("bubbledMs", e.bubbledMs);
    put("timeFrozenMs", e.timeFrozenMs);
    if (any) ev.set("status", st);
}

// Statuses only ever extend
void applyEnemyStatus(ActiveEnemy& e, const Net::Json& st) {
    auto num = [&](const char* key) { return static_cast<float>(st.get(key).asNumber(0.0)); };
    e.slowedMs = std::max(e.slowedMs, num("slowedMs"));
    e.burningMs = std::max(e.burningMs, num("burningMs"));
    e.frostSlowMs = std::max(e.frostSlowMs, num("frostSlowMs"));
    e.windSlowMs = std::max(e.windSlowMs, num("windSlowMs"));
    if (e.isBoss) return;
    float fz = num("frozenMs");
    if (fz > e.frozenMs) { e.frozenMs = fz; e.iceHits = 0; }
    e.bubbledMs = std::max(e.bubbledMs, num("bubbledMs"));
    e.timeFrozenMs = std::max(e.timeFrozenMs, num("timeFrozenMs"));
}

// A non-simulating peer afflicted an enemy with an item (hourglass): the room's simulator applies it
void sendEnemyMove(const ActiveEnemy& e, float x, float y) {
    if (g_net.mode == Net::Mode::Solo || isRoomAuthority() || !g_game.currentRoom) return;
    Net::Json ev = Net::Json::object();
    ev.set("peerId", g_game.curPlayer().id);
    ev.set("gx", g_game.currentRoom->gx); ev.set("gy", g_game.currentRoom->gy);
    ev.set("kind", "enemy_move");
    ev.set("targetId", e.uid);
    if (x >= 0.0f) ev.set("x", x);
    if (y >= 0.0f) ev.set("y", y);
    putEnemyStatus(ev, e);
    g_net.broadcastInteract(ev);
}

void damageEnemy(ActiveEnemy& enemy, float dmg, bool hasKb, float kbAngle) {
    if (!enemy.alive || enemy.spawnInMs > 0.0f) return;
    g_game.hurtAnyEnemy = true;
    if (g_game.curPlayer().name == "ADMIN" || g_net.localName == "ADMIN") {
        dmg = std::max(dmg, enemy.hp + 1.0f);
    }
    enemy.hitFlashMs = 120.0f;
    enemy.lastLocalHitAgoMs = 0.0f;
    g_audio.playSfx(SfxId::Hit);
    spawnParticles(enemy.x, enemy.y, 0xf49ac1, 4);

    if (!isRoomAuthority()) {
        enemy.hp = std::max(0.0f, enemy.hp - dmg);
        Net::Json ev = Net::Json::object();
        ev.set("peerId", g_game.curPlayer().id);
        ev.set("gx", g_game.currentRoom->gx); ev.set("gy", g_game.currentRoom->gy);
        ev.set("kind", "enemy_hit");
        ev.set("targetId", enemy.uid);
        ev.set("uses", dmg);
        if (hasKb) ev.set("x", kbAngle);
        putEnemyStatus(ev, enemy);
        g_net.broadcastInteract(ev);
        return;
    }

    enemy.hp -= dmg;
    if (hasKb && !enemy.isBoss && !enemy.immovable) {
        enemy.x += std::cos(kbAngle) * 14.0f;
        enemy.y += std::sin(kbAngle) * 14.0f;
        resolveCircleWalls(enemy.x, enemy.y, 6.0f, true);
    }
    if (enemy.hp <= 0.0f) killEnemy(enemy);
}

void killEnemy(ActiveEnemy& enemy) {
    if (!enemy.alive) return;
    enemy.alive = false;
    float ex = enemy.x, ey = enemy.y;
    g_game.totalEnemiesDefeated++;
    spawnParticles(ex, ey, 0xffe066, 10);

    if (!enemy.isBoss) {
        if (enemy.defId == "ooze_ling") {
            spawnSlimeSplatter(ex, ey, true);
            for (int k = 0; k < 2; ++k) {
                createEnemyProjectile(ex, ey, static_cast<float>(std::rand() % 628) * 0.01f, 85.0f, enemy.damage, 0xa6ff4d,
                                      false, "", "proj_glob", 0.8f, 650.0f, 0, false, 0.4f);
            }
        } else if (enemy.defId == "clockwork_tick") {
            for (int k = 0; k < 4; ++k) {
                createEnemyProjectile(ex, ey, PI_F * 0.25f + PI_F * 0.5f * k, 115.0f, enemy.damage, 0xffd275,
                                      false, "", "proj_gear", 0.85f, 900.0f, 0, false, 0.65f);
            }
        }
    }

    for (auto& re : g_game.currentRoom->enemies) {
        if (re.uid == enemy.uid) { re.hp = 0.0f; re.alive = false; }
    }

    if (enemy.isBoss) {
        if (enemy.defId == "nyarlathotep") {
            for (auto& re : g_game.currentRoom->enemies) { re.hp = 0.0f; re.alive = false; }
            for (auto& m : g_game.enemies) {
                if (&m == &enemy || !m.alive) continue;
                spawnParticles(m.x, m.y, 0xff8c1a, 5);
                m.alive = false;
            }
            g_save.nyarBeaten++;
            g_save.save();
            showToast("A vessel shatters... and yet I am still behind your eyes.", 0xffe066);
        }
        clearBossFxState();
        g_game.currentRoom->bossDefeated = true;
        g_game.currentRoom->cleared = true;
        g_game.currentRoom->doorsLocked = (g_game.levelIndex == 6);
        if (syncAnvilDoors()) showToast("Stone grinds somewhere on the floor...", 0x9ca3af);
        g_audio.playSfx(SfxId::BossDead);
        g_audio.stopBossLaughLoop();
        g_audio.setMusicTrack((g_game.levelIndex == 6) ? MusicTrack::DarkCave : MusicTrack::Normal);

        char u1[32], u2[32];
        std::snprintf(u1, sizeof(u1), "boss_sh_%d", g_game.projSeq++);
        std::snprintf(u2, sizeof(u2), "boss_itm_%d", g_game.projSeq++);
        spawnRoomLoot(u1, LootSpawnState::Kind::Shard, ex - 16.0f, ey, "", Inventory::scaleShardAmount(12));
        SeededRandom rng(static_cast<uint32_t>(g_game.elapsedMs) + 55u);
        spawnRoomLoot(u2, LootSpawnState::Kind::Item, ex + 16.0f, ey, Inventory::rollRandomItemId(rng));

        for (auto& lp : g_game.localPlayers) {
            int sidx = Inventory::hasArtifact(lp.state.inventory, "starseed");
            if (sidx != -1) {
                lp.state.hp = std::min(lp.state.maxHp, lp.state.hp + 1);
                Inventory::consumeUse(lp.state.inventory, sidx, 1);
                g_audio.playSfx(SfxId::Heal);
            }
        }
        reviveLongestDownedOnBossDefeat();
        return;
    }

    const auto* ed = Data::findEnemy(enemy.defId);
    int baseShard = ed ? ed->shardDrop : 2;
    int bonus = (g_game.floor.modifier == LevelModifierId::GreedyShadows) ? 1 : 0;
    int shardAmount = (baseShard > 0) ? Inventory::scaleShardAmount(baseShard + bonus) : 0;
    if (shardAmount > 0) {
        char su[32]; std::snprintf(su, sizeof(su), "sh_%d", g_game.projSeq++);
        spawnRoomLoot(su, LootSpawnState::Kind::Shard, ex, ey, "", shardAmount);
    }
    if ((std::rand() % 100) < (ed ? Data::heartDropPercent(enemy.defId) : 18)) {
        char hu[32]; std::snprintf(hu, sizeof(hu), "ht_%d", g_game.projSeq++);
        spawnRoomLoot(hu, LootSpawnState::Kind::Heart, ex + 8.0f, ey);
    }
    if (enemy.isElite) {
        char eu[32]; std::snprintf(eu, sizeof(eu), "el_%d", g_game.projSeq++);
        SeededRandom rng(static_cast<uint32_t>(g_game.elapsedMs) + 33u);
        spawnRoomLoot(eu, LootSpawnState::Kind::Item, ex - 10.0f, ey, Inventory::rollRandomItemId(rng));
    }

    bool anyAlive = false;
    for (const auto& e : g_game.enemies) if (e.alive) { anyAlive = true; break; }
    if (!anyAlive) onRoomCleared();
}

void buildNyarDialogue(int fought, int beaten) {
    std::string name = g_net.localName.empty() ? "Wanderer" : g_net.localName;
    int playerCount = g_localCoopActive ? std::max(1, static_cast<int>(g_game.localPlayers.size()))
                                        : (g_net.mode == Net::Mode::Solo ? 1 : std::max(1, static_cast<int>(g_net.players.size())));
    bool solo = playerCount == 1;
    std::string& op = g_game.nyarOpening;
    op = solo ? "You walked so far into the dark, " + name + ", only to find me waiting."
              : "How comforting it must feel to bring others into the dark with you.";
    if (beaten > 0) {
        op = beaten == 1 ? "You thought ending a shadow meant you were free of me, " + name + "?"
                         : "You keep tearing open the same wound, expecting the dark to let you go.";
    } else if (fought > 0) {
        op = fought == 1 ? "I still remember the way you broke the last time you stood here, " + name + "."
                         : "The enjoyment of seeing you die so many times never truly dulls, " + name + ".";
    }
    auto& t = g_game.nyarTaunts;
    t = {
        "I have no reason to hate you, " + name + ". Watching you suffer is simply amusing.",
        "Every time you flinch, every time you hesitate... I taste it.",
        "Do you feel how small you are against something older than light?",
        "You believe you are the one choosing to be here. How adorable.",
        "There is no grand purpose to your pain. Only my amusement.",
        "Struggle harder, " + name + ". Hope makes the breaking so much sweeter.",
        "Let the light rain down for all the good it will do you.",
    };
    if (solo) {
        t.push_back("No one else is here to hear you scream, " + name + ".");
        t.push_back("You came alone into a place that devours light.");
    } else {
        t.push_back("Tell me, " + name + "... which of your companions will you let die first?");
        t.push_back("Huddled together in the dark, pretending numbers mean safety.");
    }
    if (beaten > 0) t.push_back("That hollow triumph you felt before... it was mine to give, and mine to take.");
    else if (fought > 0) t.push_back("You already know how this ends, " + name + ". Why return to be broken again?");
    g_game.nyarTauntIdx = 0;
    g_game.nyarTauntTimerMs = 6500.0f;
}

void reviveLongestDownedOnBossDefeat() {
    if (!g_game.currentRoom) return;
    if (g_localCoopActive) {
        LocalPlayerActor* longest = nullptr;
        for (auto& lp : g_game.localPlayers)
            if (lp.state.downed && (!longest || lp.state.downedTimerMs < longest->state.downedTimerMs)) longest = &lp;
        if (!longest) return;
        float rx = 88.0f, ry = 88.0f;
        for (const auto& lp : g_game.localPlayers) if (!lp.state.downed) { rx = lp.state.x; ry = lp.state.y; break; }
        longest->state.downed = false;
        longest->state.hp = std::min(longest->state.maxHp, std::max(1, longest->state.maxHp / 2));
        longest->invulnMs = 1500.0f;
        longest->state.gx = g_game.currentRoom->gx; longest->state.gy = g_game.currentRoom->gy;
        longest->state.x = rx; longest->state.y = ry;
        g_audio.playSfx(SfxId::Heal);
        spawnParticles(rx, ry, 0x66ffd9, 12);
        showToast(longest->state.name + " was ripped from the earth!", 0x66ffd9);
        return;
    }
    if (g_net.mode == Net::Mode::Solo) return;

    auto& self = g_game.curActor();
    const RemotePlayerState* remoteLongest = nullptr;
    std::string remoteId;
    for (const auto& kv : g_game.remotePlayers)
        if (kv.second.snap.downed && (!remoteLongest || kv.second.snap.downedTimerMs < remoteLongest->snap.downedTimerMs)) {
            remoteLongest = &kv.second; remoteId = kv.first;
        }
    bool selfCandidate = self.state.downed;
    if (!selfCandidate && !remoteLongest) return;
    bool pickSelf = selfCandidate && (!remoteLongest || self.state.downedTimerMs <= remoteLongest->snap.downedTimerMs);
    if (pickSelf) {
        self.state.downed = false;
        self.state.hp = std::min(self.state.maxHp, std::max(1, self.state.maxHp / 2));
        self.invulnMs = 1500.0f;
        g_game.spectateTargetId.clear();
        playRipOutSelf(self, 0x66ffd9);
        showToast("Ripped from the earth! (Half HP)", 0x66ffd9);
    } else {
        Net::Json ev = Net::Json::object();
        ev.set("peerId", self.state.id);
        ev.set("gx", remoteLongest->snap.gx); ev.set("gy", remoteLongest->snap.gy);
        ev.set("kind", "revive"); ev.set("targetId", remoteId);
        ev.set("amount", std::max(1, remoteLongest->snap.maxHp / 2)); ev.set("itemId", "boss_revive");
        g_net.broadcastInteract(ev);
        if (remoteLongest->snap.gx == g_game.currentRoom->gx && remoteLongest->snap.gy == g_game.currentRoom->gy)
            playRipOutRemote(remoteId, 0x66ffd9);
        showToast(remoteLongest->snap.name + " was ripped from the earth!", 0x66ffd9);
    }
}

void startNyarlathotepSummon(bool broadcast) {
    if (!g_game.nyarSummonPending || g_game.nyarSummoning) return;
    g_game.nyarSummonPending = false;
    g_game.nyarSummoning = true;
    g_game.nyarSummonTimerMs = 1600.0f;
    g_game.currentRoom->doorsLocked = true;
    g_audio.playSfx(SfxId::BossAwaken);
    triggerCameraShake(900.0f, 1.5f);
    buildNyarDialogue(g_save.nyarFought, g_save.nyarBeaten);
    g_save.nyarFought++;
    g_save.save();
    showToast("The threshold trembles...", 0xff47b6);
    if (broadcast && g_net.mode != Net::Mode::Solo) {
        Net::Json ev = Net::Json::object();
        ev.set("peerId", g_game.curPlayer().id);
        ev.set("gx", g_game.currentRoom->gx); ev.set("gy", g_game.currentRoom->gy);
        ev.set("kind", "boss_summon");
        g_net.broadcastInteract(ev);
    }
}

bool hitNyarlathotepArm(float x, float y, float radius, float dmg) {
    if (g_game.nyarArmState == 0) return false;
    for (auto& e : g_game.enemies) {
        if (!e.alive || e.defId != "nyarlathotep") continue;
        float tipX = e.x + std::cos(g_game.nyarArmAngle) * g_game.nyarArmLength;
        float tipY = e.y + std::sin(g_game.nyarArmAngle) * g_game.nyarArmLength;
        if (distToSeg(x, y, e.x, e.y, tipX, tipY) <= radius + 8.0f) {
            damageEnemy(e, dmg);
            if (g_game.nyarArmState == 1 || g_game.nyarArmState == 2) {
                g_game.nyarArmState = 3;
                g_game.nyarGrabbedMs = 0.0f;
            }
            return true;
        }
    }
    return false;
}

void clearBossFxState() {
    g_game.witchLaserState = 0;
    g_game.everheartThorns.clear();
    g_game.everheartPulses.clear();
    g_game.everheartTetherMs = 0.0f;
    g_game.everheartSecondPulseMs = -1.0f;
    g_game.nyarArmState = 0;
    g_game.nyarArmLength = 0.0f;
    g_game.nyarBeamState = 0;
    g_game.netBossFxActive = false;
}

Net::Json buildNetBossFx() {
    Net::Json fx = Net::Json::object();
    const ActiveEnemy* boss = nullptr;
    for (const auto& e : g_game.enemies) if (e.alive && e.isBoss) { boss = &e; break; }
    if (boss) {
        if (boss->defId == "clockwork_witch" && g_game.witchLaserState != 0) {
            Net::Json w = Net::Json::object();
            w.set("s", g_game.witchLaserState);
            w.set("a", g_game.witchLaserAngle);
            w.set("ex", g_game.witchEndX);
            w.set("ey", g_game.witchEndY);
            fx.set("w", w);
        } else if (boss->defId == "withered_everheart") {
            Net::Json th = Net::Json::array(), pu = Net::Json::array();
            for (const auto& t : g_game.everheartThorns) {
                Net::Json a = Net::Json::array();
                a.push(Net::Json(t.x)); a.push(Net::Json(t.y));
                a.push(Net::Json(t.timerMs)); a.push(Net::Json(t.erupted ? 1 : 0));
                th.push(a);
            }
            for (const auto& p : g_game.everheartPulses) {
                Net::Json a = Net::Json::array();
                a.push(Net::Json(p.x)); a.push(Net::Json(p.y)); a.push(Net::Json(p.radius));
                pu.push(a);
            }
            if (th.size() > 0 || pu.size() > 0 || g_game.everheartTetherMs > 0.0f) {
                Net::Json h = Net::Json::object();
                h.set("th", th); h.set("pu", pu);
                h.set("te", g_game.everheartTetherMs > 0.0f ? 1 : 0);
                h.set("tx", g_game.curPlayer().x); h.set("ty", g_game.curPlayer().y);
                fx.set("h", h);
            }
        } else if (boss->defId == "nyarlathotep" && (g_game.nyarArmState != 0 || g_game.nyarBeamState != 0)) {
            Net::Json n = Net::Json::object();
            n.set("as", g_game.nyarArmState); n.set("aa", g_game.nyarArmAngle); n.set("al", g_game.nyarArmLength);
            n.set("bs", g_game.nyarBeamState); n.set("ba", g_game.nyarBeamAngle);
            n.set("ex", g_game.nyarBeamEndX); n.set("ey", g_game.nyarBeamEndY);
            fx.set("n", n);
        }
    }
    if (!g_game.slimeSplatters.empty()) {
        Net::Json sp = Net::Json::array();
        for (const auto& s : g_game.slimeSplatters) {
            Net::Json a = Net::Json::array();
            a.push(Net::Json(s.x)); a.push(Net::Json(s.y));
            a.push(Net::Json(s.fromEnemy ? 1 : 0)); a.push(Net::Json(s.lifeMs));
            sp.push(a);
        }
        fx.set("sp", sp);
    }
    return fx;
}

void applyNetBossFx(const Net::Json& fx) {
    clearBossFxState();
    g_game.netBossFxActive = true;
    g_game.netBossFxAgeMs = 0.0f;
    if (fx.has("w")) {
        const auto& w = fx.get("w");
        g_game.witchLaserState = static_cast<int>(w.get("s").asInt(0));
        g_game.witchLaserAngle = static_cast<float>(w.get("a").asNumber(0.0));
        g_game.witchEndX = static_cast<float>(w.get("ex").asNumber(0.0));
        g_game.witchEndY = static_cast<float>(w.get("ey").asNumber(0.0));
    }
    if (fx.has("h")) {
        const auto& h = fx.get("h");
        for (const auto& t : h.get("th").items()) {
            g_game.everheartThorns.push_back({
                static_cast<float>(t.at(0).asNumber(0.0)),
                static_cast<float>(t.at(1).asNumber(0.0)),
                static_cast<float>(t.at(2).asNumber(0.0)),
                t.at(3).asInt(0) != 0, false
            });
        }
        for (const auto& p : h.get("pu").items()) {
            g_game.everheartPulses.push_back({
                static_cast<float>(p.at(0).asNumber(0.0)),
                static_cast<float>(p.at(1).asNumber(0.0)),
                static_cast<float>(p.at(2).asNumber(0.0)),
                72.0f, false
            });
        }
        g_game.everheartTetherMs = (h.get("te").asInt(0) != 0) ? 100.0f : 0.0f;
        g_game.everheartTetherTargetX = static_cast<float>(h.get("tx").asNumber(88.0));
        g_game.everheartTetherTargetY = static_cast<float>(h.get("ty").asNumber(88.0));
    }
    if (fx.has("n")) {
        const auto& n = fx.get("n");
        g_game.nyarArmState = static_cast<int>(n.get("as").asInt(0));
        g_game.nyarArmAngle = static_cast<float>(n.get("aa").asNumber(0.0));
        g_game.nyarArmLength = static_cast<float>(n.get("al").asNumber(0.0));
        g_game.nyarBeamState = static_cast<int>(n.get("bs").asInt(0));
        g_game.nyarBeamAngle = static_cast<float>(n.get("ba").asNumber(0.0));
        g_game.nyarBeamEndX = static_cast<float>(n.get("ex").asNumber(0.0));
        g_game.nyarBeamEndY = static_cast<float>(n.get("ey").asNumber(0.0));
    }
    for (const auto& s : fx.get("sp").items()) {
        float x = static_cast<float>(s.at(0).asNumber(0.0));
        float y = static_cast<float>(s.at(1).asNumber(0.0));
        bool fromEnemy = s.at(2).asInt(0) != 0;
        bool known = false;
        for (const auto& k : g_game.slimeSplatters) {
            if (k.fromEnemy == fromEnemy && std::fabs(k.x - x) < 4.0f && std::fabs(k.y - y) < 4.0f) { known = true; break; }
        }
        if (known) continue;
        spawnSlimeSplatter(x, y, fromEnemy);
        g_game.slimeSplatters.back().lifeMs = static_cast<float>(s.at(3).asNumber(0.0));
    }
}

namespace {

struct EpOpts {
    const char* tex = "proj_orb";
    float scale = 1.0f;
    float life = 2600.0f;
    int bounces = 0;
    bool homing = false;
    float spin = 0.0f;
    bool rotVel = false;
    float wobAmp = 0.0f, wobFreq = 0.012f;
    float accel = 0.0f, curve = 0.0f;
    bool spore = false, slime = false;
    bool inflict = false;
    StatusEffectId eff = StatusEffectId::Sluggish;
    float effMs = 0.0f;
};

void shoot(const ActiveEnemy& e, float x, float y, float a, float spd, int dmg, uint32_t col, bool burns, const EpOpts& o) {
    createEnemyProjectile(x, y, a, spd, dmg, col, burns, e.uid, o.tex, o.scale, o.life, o.bounces, o.homing, o.spin,
                          o.rotVel, o.wobAmp, o.wobFreq, o.accel, o.curve, o.spore, o.slime, o.inflict, o.eff, o.effMs);
}

void shootBoss(float x, float y, float a, float spd, int dmg, uint32_t col) {
    createEnemyProjectile(x, y, a, spd, dmg, col);
}

float randRange(int lo, int hi) {
    return static_cast<float>(lo + std::rand() % (hi - lo + 1));
}

float clampf(float v, float lo, float hi) { return std::max(lo, std::min(hi, v)); }

LocalPlayerActor& hostActor() {
    for (auto& lp : g_game.localPlayers) if (!lp.state.downed) return lp;
    return g_game.localPlayers[0];
}

int countMinions(bool requireHp) {
    int n = 0;
    for (const auto& m : g_game.enemies) {
        if (m.isBoss || !m.alive) continue;
        if (requireHp && m.hp <= 0.0f) continue;
        ++n;
    }
    return n;
}

void spawnBossAdd(const char* uid, const char* defId, float x, float y) {
    const auto* d = Data::findEnemy(defId);
    float hp = d ? static_cast<float>(d->hp) : 4.0f;
    spawnEnemyEntity(uid, defId, x, y, hp, hp, false, false);
}

bool isBuzzingEnemy(const ActiveEnemy& e) {
    return e.defId == "tiny_moth" || e.defId == "wisp_bat" || e.defId == "rot_moth" ||
           e.defId == "velvet_moth" || e.defId == "echo_wisp";
}

float shieldRotSpeed(const ActiveEnemy& e) {
    return (e.hp < e.maxHp * 0.5f || e.phase == 2) ? 2.5f : 1.9f;
}

// ---------------------------------------------------------------------------
// Nyarlathotep: tentacle arm grab, sweeping heart beam, chaos spawn & item rain
// ---------------------------------------------------------------------------
void updateNyarlathotep(ActiveEnemy& e, float angle, float dt, float slowFactor) {
    float sec = dt / 1000.0f;
    float spd = e.speed * slowFactor * (e.phase == 2 ? 1.25f : 1.0f);
    if (g_game.nyarBeamState == 0 && g_game.nyarArmState == 0) {
        e.vx = std::cos(angle) * spd; e.vy = std::sin(angle) * spd;
    } else {
        e.vx = e.vy = 0.0f;
    }

    // Grabbing tentacle arm
    g_game.nyarArmCooldownMs = std::max(0.0f, g_game.nyarArmCooldownMs - dt);
    if (g_game.nyarArmState == 0) {
        if (g_game.nyarArmCooldownMs <= 0.0f && g_game.nyarBeamState == 0) {
            g_game.nyarArmState = 1;
            g_game.nyarArmAngle = angle;
            g_game.nyarArmLength = 24.0f;
        }
    } else if (g_game.nyarArmState == 1) {
        float diff = angle - g_game.nyarArmAngle;
        while (diff > PI_F) diff -= 2.0f * PI_F;
        while (diff < -PI_F) diff += 2.0f * PI_F;
        float maxTurn = 0.9f * sec;
        g_game.nyarArmAngle += std::max(-maxTurn, std::min(maxTurn, diff));
        g_game.nyarArmLength += (e.phase == 2 ? 185.0f : 150.0f) * sec;
        float tipX = e.x + std::cos(g_game.nyarArmAngle) * g_game.nyarArmLength;
        float tipY = e.y + std::sin(g_game.nyarArmAngle) * g_game.nyarArmLength;
        bool grabbed = false;
        for (size_t i = 0; i < g_game.localPlayers.size(); ++i) {
            auto& lp = g_game.localPlayers[i];
            if (lp.state.downed) continue;
            if (dist2(tipX, tipY, lp.state.x, lp.state.y) < 15.0f) {
                if (StatusEffects::has(lp.state.statusEffects, StatusEffectId::Giant)) {
                    g_game.nyarArmState = 3;
                } else {
                    g_game.nyarArmState = 2;
                    g_game.nyarGrabbedMs = g_localCoopActive ? 450.0f : 1500.0f;
                    g_game.nyarGrabbedIdx = static_cast<int>(i);
                }
                damagePlayer(lp, 1, false, false, true);
                grabbed = true;
                break;
            }
        }
        if (!grabbed && (tipX <= 22.0f || tipX >= g_game.roomWidthPx - 22.0f ||
                         tipY <= 22.0f || tipY >= g_game.roomHeightPx - 22.0f ||
                         isPointSolid(tipX, tipY, false))) {
            g_game.nyarArmState = 3;
        }
    } else if (g_game.nyarArmState == 2) {
        int gi = std::min(g_game.nyarGrabbedIdx, static_cast<int>(g_game.localPlayers.size()) - 1);
        auto& victim = g_game.localPlayers[gi];
        if (g_localCoopActive) g_game.nyarGrabbedMs = std::max(0.0f, g_game.nyarGrabbedMs - dt);
        if (g_game.nyarGrabbedMs <= 0.0f || victim.state.downed) {
            bool giant = StatusEffects::has(victim.state.statusEffects, StatusEffectId::Giant);
            g_game.nyarThrowVx = std::cos(g_game.nyarArmAngle) * 230.0f;
            g_game.nyarThrowVy = std::sin(g_game.nyarArmAngle) * 230.0f;
            g_game.nyarThrowMs = (giant || g_localCoopActive) ? 0.0f : 360.0f;
            g_game.nyarGrabbedMs = 0.0f;
            damagePlayer(victim, 2, false, false, true);
            triggerCameraShake(180.0f, 1.6f);
            g_game.nyarArmState = 3;
        }
    } else {
        g_game.nyarArmLength -= 220.0f * sec;
        if (g_game.nyarArmLength <= 20.0f) {
            g_game.nyarArmLength = 0.0f;
            g_game.nyarArmState = 0;
            g_game.nyarArmCooldownMs = (e.phase == 2) ? 1750.0f : 2400.0f;
        }
    }

    // Sweeping orange heart beam (blocked by walls/pillars, deflectable)
    g_game.nyarBeamCooldownMs = std::max(0.0f, g_game.nyarBeamCooldownMs - dt);
    g_game.nyarBeamHitCdMs = std::max(0.0f, g_game.nyarBeamHitCdMs - dt);
    if (g_game.nyarBeamState == 0) {
        if (g_game.nyarBeamCooldownMs <= 0.0f && g_game.nyarArmState == 0) {
            g_game.nyarBeamState = 1;
            g_game.nyarBeamTimerMs = 580.0f;
            g_game.nyarBeamSweepDir = (std::rand() % 2) ? 1 : -1;
            g_game.nyarBeamAngle = angle - static_cast<float>(g_game.nyarBeamSweepDir) * 0.68f;
        }
    } else if (g_game.nyarBeamState == 1) {
        g_game.nyarBeamTimerMs -= dt;
        if (g_game.nyarBeamTimerMs <= 0.0f) {
            g_game.nyarBeamState = 2;
            g_game.nyarBeamTimerMs = 1950.0f;
        }
    } else {
        g_game.nyarBeamTimerMs -= dt;
        g_game.nyarBeamAngle += static_cast<float>(g_game.nyarBeamSweepDir) * (e.phase == 2 ? 1.15f : 0.95f) * sec;
        float cosA = std::cos(g_game.nyarBeamAngle), sinA = std::sin(g_game.nyarBeamAngle);
        float ex = e.x + cosA * 320.0f, ey = e.y + sinA * 320.0f;
        for (float d = 16.0f; d <= 320.0f; d += 4.0f) {
            float rx = e.x + cosA * d, ry = e.y + sinA * d;
            if (isWallSolid(rx, ry)) { ex = rx; ey = ry; break; }
            if (g_game.nyarBeamHitCdMs <= 0.0f) {
                bool hit = false;
                for (auto& lp : g_game.localPlayers) {
                    if (lp.state.downed || dist2(rx, ry, lp.state.x, lp.state.y) >= 9.0f) continue;
                    const auto& held = lp.state.inventory[lp.state.activeSlot];
                    bool deflect = StatusEffects::has(lp.state.statusEffects, StatusEffectId::Starward) ||
                                   (held.valid && (held.id == "starcleaver" || held.id == "astral_greatsword")) ||
                                   Inventory::hasArtifact(lp.state.inventory, "disco_prism") != -1;
                    g_game.nyarBeamHitCdMs = 450.0f;
                    if (deflect) {
                        g_audio.playSfx(SfxId::Swing);
                        spawnParticles(lp.state.x, lp.state.y, 0x6ef3ff, 8);
                    } else {
                        damagePlayer(lp, 2, false, false, true);
                    }
                    hit = true;
                    break;
                }
                if (hit) { ex = rx; ey = ry; break; }
            }
        }
        g_game.nyarBeamEndX = ex; g_game.nyarBeamEndY = ey;
        if (g_game.nyarBeamTimerMs <= 0.0f) {
            g_game.nyarBeamState = 0;
            g_game.nyarBeamCooldownMs = (e.phase == 2) ? 2900.0f : 3900.0f;
        }
    }

    // Chaos spawn torn from its body
    g_game.nyarSpawnTimerMs -= dt;
    if (g_game.nyarSpawnTimerMs <= 0.0f) {
        g_game.nyarSpawnTimerMs = (e.phase == 2) ? 7200.0f : 9600.0f;
        if (countMinions(false) < 6) {
            int count = (e.phase == 2) ? 3 : 2;
            triggerCameraShake(120.0f, 0.9f);
            for (int i = 0; i < count; ++i) {
                float sa = angle + (static_cast<float>(i) - 0.5f) * 1.1f;
                float sx = clampf(e.x + std::cos(sa) * 34.0f, 28.0f, static_cast<float>(g_game.roomWidthPx) - 28.0f);
                float sy = clampf(e.y + std::sin(sa) * 34.0f, 28.0f, static_cast<float>(g_game.roomHeightPx) - 28.0f);
                char uid[32]; std::snprintf(uid, sizeof(uid), "nyar_sp_%d", g_game.projSeq++);
                spawnBossAdd(uid, "eldritch_spawn", sx, sy);
                spawnParticles(sx, sy, 0x7e22ce, 8);
                spawnParticles(sx, sy, 0xff8c1a, 4);
            }
        }
    }

    // Combat item rain: one item per player, healing if someone is low
    g_game.nyarRainTimerMs -= dt;
    if (g_game.nyarRainTimerMs <= 0.0f) {
        g_game.nyarRainTimerMs = 4000.0f;
        int floorItems = 0;
        bool heartdewOnFloor = false;
        for (const auto& l : g_game.currentRoom->loot) {
            if (l.collected || l.kind != LootSpawnState::Kind::Item) continue;
            ++floorItems;
            if (l.itemId == "heartdew_potion") heartdewOnFloor = true;
        }
        int playerCount = g_localCoopActive ? std::max(1, static_cast<int>(g_game.localPlayers.size()))
                          : (g_net.mode == Net::Mode::Solo ? 1 : std::max(1, static_cast<int>(g_net.players.size())));
        bool anyLowHp = false, heartdewHeld = false;
        for (const auto& lp : g_game.localPlayers) {
            if (!lp.state.downed && lp.state.hp < 8) anyLowHp = true;
            for (const auto& it : lp.state.inventory) if (it.valid && it.id == "heartdew_potion" && it.uses > 0) heartdewHeld = true;
        }
        if (!g_localCoopActive) {
            for (const auto& kv : g_game.remotePlayers) {
                if (!kv.second.snap.downed && kv.second.snap.hp < 8) anyLowHp = true;
                for (const auto& it : kv.second.snap.inventory) if (it.valid && it.id == "heartdew_potion" && it.uses > 0) heartdewHeld = true;
            }
        }
        bool forceHeartdew = false;
        if (anyLowHp && !heartdewOnFloor && !heartdewHeld) {
            if (playerCount >= 2) forceHeartdew = true;
            else { g_game.nyarRainHeartAlt = !g_game.nyarRainHeartAlt; forceHeartdew = g_game.nyarRainHeartAlt; }
        } else {
            g_game.nyarRainHeartAlt = false;
        }
        SeededRandom rng(static_cast<uint32_t>(g_game.elapsedMs) ^ static_cast<uint32_t>(std::rand()));
        const float centerX = g_game.roomWidthPx * 0.5f;
        const float centerY = g_game.roomHeightPx * 0.5f;
        constexpr float minCenterDist = 64.0f;
        const int maxX = std::max(40, g_game.roomWidthPx - 36);
        const int maxY = std::max(40, g_game.roomHeightPx - 36);
        for (int i = 0; i < playerCount && floorItems < 10; ++i) {
            float tx = randRange(36, maxX);
            float ty = randRange(36, maxY);
            for (int tries = 0; tries < 24; ++tries) {
                float cx = randRange(36, maxX);
                float cy = randRange(36, maxY);
                if (dist2(cx, cy, centerX, centerY) >= minCenterDist && !isPointSolid(cx, cy, false)) { tx = cx; ty = cy; break; }
            }
            if (dist2(tx, ty, centerX, centerY) < minCenterDist) {
                tx = (tx < centerX) ? std::max(36.0f, centerX - minCenterDist) : std::min(static_cast<float>(maxX), centerX + minCenterDist);
            }
            std::string iid = (i == 0 && forceHeartdew) ? std::string("heartdew_potion") : Inventory::rollBossCombatItemId(rng);
            char uid[40]; std::snprintf(uid, sizeof(uid), "nyr_%d", g_game.projSeq++);
            spawnParticles(tx, ty, 0x6ef3ff, 5);
            spawnRoomLoot(uid, LootSpawnState::Kind::Item, tx, ty, iid);
            ++floorItems;
        }
    }
}

// ---------------------------------------------------------------------------
// Boss AI
// ---------------------------------------------------------------------------
void updateBossAI(ActiveEnemy& e, float angle, float dist, float dt, float slowFactor) {
    const auto* bd = Data::findBoss(e.defId);
    uint32_t accent = bd ? bd->accentColor : 0xf49ac1;
    if (e.hp < e.maxHp * 0.5f && e.phase == 1) {
        e.phase = 2;
        spawnParticles(e.x, e.y, accent, 14);
    }

    if (e.defId == "nyarlathotep") {
        updateNyarlathotep(e, angle, dt, slowFactor);
        return;
    }

    float sec = dt / 1000.0f;
    auto& tgtActor = hostActor();
    float tgtX = tgtActor.state.x, tgtY = tgtActor.state.y;

    if (e.defId == "hollow_stag") {
        if (e.idleMs > 0.0f) {
            e.idleMs -= dt;
            e.vx = e.vy = 0.0f;
            if (e.idleMs > 0.0f) return;
            e.aiTimerMs = (e.phase == 2) ? 1450.0f : 1850.0f;
            float pattern = static_cast<float>(std::rand() % 100) / 100.0f;
            if (pattern < 0.45f) {
                float baseA = (std::rand() % 2) ? 0.0f : (PI_F * 0.25f);
                for (int i = 0; i < 4; ++i) shootBoss(e.x, e.y, baseA + (PI_F * 0.5f * i), 110.0f, 1, accent);
            } else if (pattern < 0.8f) {
                e.windupMs = 420.0f; e.tintRgb = 0xffe066; e.hasTint = true;
            } else {
                for (float off : { -0.25f, 0.0f, 0.25f }) shootBoss(e.x, e.y, angle + off, 130.0f, 1, accent);
            }
            return;
        }
        float spd = e.speed * slowFactor * (e.phase == 2 ? 1.2f : 1.0f);
        e.vx = std::cos(angle) * spd; e.vy = std::sin(angle) * spd;
        if (e.aiTimerMs <= 0.0f) { e.idleMs = 1000.0f; e.vx = e.vy = 0.0f; }
        return;
    }

    float spd = e.speed * slowFactor * (e.phase == 2 ? 1.22f : 1.0f);
    int step = e.bossStep;

    if (e.defId == "crystal_guardian") {
        float ma = (dist < 56.0f) ? (angle + PI_F) : ((dist > 105.0f) ? angle : (angle + PI_F * 0.5f));
        e.vx = std::cos(ma) * spd; e.vy = std::sin(ma) * spd;
        if (e.aiTimerMs <= 0.0f) {
            e.bossStep = step + 1;
            e.aiTimerMs = (e.phase == 2) ? 3250.0f : 4250.0f;
            if (step % 3 == 0) {
                int bolts = (e.phase == 2) ? 10 : 6;
                float rot = static_cast<float>(step) * 0.45f;
                for (int i = 0; i < bolts; ++i) shootBoss(e.x, e.y, rot + (2.0f * PI_F * i) / bolts, 115.0f, e.damage, accent);
            } else if (step % 3 == 1) {
                for (float off : { -0.1f, 0.1f }) shootBoss(e.x, e.y, angle + off, 175.0f, e.damage, 0xffffff);
            } else {
                for (float off : { -0.2f, 0.2f }) shootBoss(e.x, e.y, angle + off, 140.0f, e.damage, accent);
            }
        }
        return;
    }

    if (e.defId == "mothercap") {
        e.vx = std::cos(angle) * spd * 0.55f; e.vy = std::sin(angle) * spd * 0.55f;
        if (e.aiTimerMs <= 0.0f) {
            e.bossStep = step + 1;
            e.aiTimerMs = (e.phase == 2) ? 2600.0f : 3500.0f;
            if (step % 3 == 0 && countMinions(true) < 3) {
                float sx = clampf(e.x + ((std::rand() % 2) ? -26.0f : 26.0f), 28.0f, 148.0f);
                float sy = clampf(e.y + ((std::rand() % 2) ? -20.0f : 20.0f), 28.0f, 148.0f);
                char uid[32]; std::snprintf(uid, sizeof(uid), "badd_%d", g_game.projSeq++);
                spawnBossAdd(uid, "mycelium_mite", sx, sy);
                spawnParticles(sx, sy, accent, 8);
            } else {
                int bolts = (e.phase == 2) ? 12 : 8;
                float offset = static_cast<float>(step % 2) * (PI_F / bolts);
                for (int i = 0; i < bolts; ++i) shootBoss(e.x, e.y, offset + (2.0f * PI_F * i) / bolts, 85.0f, e.damage, accent);
            }
        }
        return;
    }

    if (e.defId == "sludge_empress") {
        e.vx = std::cos(angle) * spd * 0.3f; e.vy = std::sin(angle) * spd * 0.3f;
        if (e.aiTimerMs <= 0.0f) {
            e.bossStep = step + 1;
            e.aiTimerMs = (e.phase == 2) ? 1400.0f : 1850.0f;
            if (step % 3 == 1 && countMinions(false) < 5) {
                int count = (e.phase == 2) ? 2 : 1;
                for (int i = 0; i < count; ++i) {
                    float sa = angle + (i == 0 ? -0.6f : 0.6f);
                    float sx = clampf(e.x + std::cos(sa) * 22.0f, 26.0f, static_cast<float>(g_game.roomWidthPx) - 26.0f);
                    float sy = clampf(e.y + std::sin(sa) * 22.0f, 26.0f, static_cast<float>(g_game.roomHeightPx) - 26.0f);
                    char uid[32]; std::snprintf(uid, sizeof(uid), "sladd_%d", g_game.projSeq++);
                    spawnBossAdd(uid, "ooze_ling", sx, sy);
                    spawnParticles(sx, sy, accent, 6);
                }
            } else {
                e.windupMs = 260.0f; e.tintRgb = 0xa6ff4d; e.hasTint = true;
            }
        }
        return;
    }

    if (e.defId == "clockwork_witch") {
        g_game.witchLaserHitCdMs = std::max(0.0f, g_game.witchLaserHitCdMs - dt);
        if (g_game.witchLaserState == 1) {
            e.vx = e.vy = 0.0f;
            g_game.witchLaserTimerMs -= dt;
            if (g_game.witchLaserTimerMs <= 0.0f) {
                g_game.witchLaserState = 2;
                g_game.witchLaserTimerMs = (e.phase == 2) ? 1900.0f : 2300.0f;
            }
            return;
        }
        if (g_game.witchLaserState == 2) {
            e.vx = e.vy = 0.0f;
            g_game.witchLaserTimerMs -= dt;
            float totalDur = (e.phase == 2) ? 1900.0f : 2300.0f;
            float angSpd = (PI_F * 0.25f) / (totalDur / 1000.0f);
            g_game.witchLaserAngle += static_cast<float>(g_game.witchLaserSweepDir) * angSpd * sec;
            float cosA = std::cos(g_game.witchLaserAngle), sinA = std::sin(g_game.witchLaserAngle);
            float ex = e.x + cosA * 220.0f, ey = e.y + sinA * 220.0f;
            for (float d = 10.0f; d <= 220.0f; d += 3.0f) {
                float rx = e.x + cosA * d, ry = e.y + sinA * d;
                if (isWallSolid(rx, ry)) { ex = rx; ey = ry; break; }
                if (g_game.witchLaserHitCdMs <= 0.0f) {
                    bool hit = false;
                    for (auto& lp : g_game.localPlayers) {
                        if (!lp.state.downed && dist2(rx, ry, lp.state.x, lp.state.y) < 9.0f) {
                            g_game.witchLaserHitCdMs = 450.0f;
                            damagePlayer(lp, e.damage);
                            hit = true;
                            break;
                        }
                    }
                    if (hit) { ex = rx; ey = ry; break; }
                }
            }
            g_game.witchEndX = ex; g_game.witchEndY = ey;
            if (g_game.witchLaserTimerMs <= 0.0f) {
                g_game.witchLaserState = 0;
                e.aiTimerMs = (e.phase == 2) ? 1500.0f : 2100.0f;
            }
            return;
        }
        e.vx = std::cos(angle) * spd * 0.22f; e.vy = std::sin(angle) * spd * 0.22f;
        if (e.aiTimerMs <= 0.0f) {
            e.bossStep = step + 1;
            if (step % 3 == 0) {
                spawnParticles(e.x, e.y, accent, 10);
                e.x = (tgtX < 88.0f) ? randRange(108, 144) : randRange(32, 68);
                e.y = (tgtY < 88.0f) ? randRange(108, 144) : randRange(32, 68);
                spawnParticles(e.x, e.y, accent, 10);
            }
            float aim = std::atan2(tgtY - e.y, tgtX - e.x);
            g_game.witchLaserSweepDir = (std::rand() % 2) ? 1 : -1;
            g_game.witchLaserAngle = aim - static_cast<float>(g_game.witchLaserSweepDir) * (PI_F / 8.0f);
            g_game.witchLaserState = 1;
            g_game.witchLaserTimerMs = 450.0f;
        }
        return;
    }

    if (e.defId == "withered_everheart") {
        e.vx = std::cos(angle) * spd * 0.65f; e.vy = std::sin(angle) * spd * 0.65f;

        for (int i = static_cast<int>(g_game.everheartThorns.size()) - 1; i >= 0; --i) {
            auto& th = g_game.everheartThorns[i];
            th.timerMs -= dt;
            if (!th.erupted) {
                if (th.timerMs <= 0.0f) {
                    th.erupted = true;
                    th.timerMs = 450.0f;
                    spawnParticles(th.x, th.y, 0xff47b6, 8);
                    g_audio.playSfx(SfxId::Hit);
                }
            } else {
                if (!th.hit) {
                    for (auto& lp : g_game.localPlayers) {
                        if (!lp.state.downed && dist2(lp.state.x, lp.state.y, th.x, th.y) <= 14.0f) {
                            th.hit = true;
                            damagePlayer(lp, e.damage);
                        }
                    }
                }
                if (th.timerMs <= 0.0f) g_game.everheartThorns.erase(g_game.everheartThorns.begin() + i);
            }
        }

        for (int i = static_cast<int>(g_game.everheartPulses.size()) - 1; i >= 0; --i) {
            auto& pu = g_game.everheartPulses[i];
            pu.radius += ((e.phase == 2) ? 86.0f : 72.0f) * sec;
            if (!pu.hit) {
                for (auto& lp : g_game.localPlayers) {
                    if (lp.state.downed || lp.dodgeMs > 0.0f) continue;
                    if (std::fabs(dist2(lp.state.x, lp.state.y, pu.x, pu.y) - pu.radius) < 6.0f) {
                        pu.hit = true;
                        damagePlayer(lp, std::max(1, e.damage - 1));
                    }
                }
            }
            if (pu.radius >= pu.maxRadius) g_game.everheartPulses.erase(g_game.everheartPulses.begin() + i);
        }

        if (g_game.everheartSecondPulseMs >= 0.0f) {
            g_game.everheartSecondPulseMs -= dt;
            if (g_game.everheartSecondPulseMs < 0.0f) {
                g_game.everheartPulses.push_back({ e.x, e.y, 14.0f, 72.0f, false });
                g_game.everheartSecondPulseMs = -1.0f;
            }
        }

        if (g_game.everheartTetherMs > 0.0f) {
            g_game.everheartTetherMs -= dt;
            float td = dist2(e.x, e.y, tgtX, tgtY);
            g_game.everheartTetherTargetX = tgtX;
            g_game.everheartTetherTargetY = tgtY;
            if (tgtActor.state.downed || td > 82.0f) {
                g_game.everheartTetherMs = 0.0f;
                if (td > 82.0f) showToast("Snapped the Everheart tether!", 0x66ffd9);
            } else if (g_game.everheartTetherMs <= 0.0f) {
                damagePlayer(tgtActor, 2);
                e.hp = std::min(e.maxHp, e.hp + 4.0f);
                spawnParticles(e.x, e.y, 0xff47b6, 10);
                showToast("Everheart drained your vitality!", 0xff47b6);
            }
        }

        if (e.aiTimerMs <= 0.0f) {
            e.bossStep = step + 1;
            e.aiTimerMs = (e.phase == 2) ? 5000.0f : 5800.0f;
            int mode = step % 3;
            if (mode == 0) {
                g_game.everheartThorns.push_back({ clampf(tgtX, 26.0f, 150.0f), clampf(tgtY, 26.0f, 150.0f), 850.0f, false, false });
                int extra = (e.phase == 2) ? 3 : 2;
                for (int k = 0; k < extra; ++k) {
                    float ta = (2.0f * PI_F * k) / extra + static_cast<float>(std::rand() % 80) * 0.01f;
                    g_game.everheartThorns.push_back({ clampf(tgtX + std::cos(ta) * 34.0f, 26.0f, 150.0f),
                                                       clampf(tgtY + std::sin(ta) * 34.0f, 26.0f, 150.0f), 850.0f, false, false });
                }
            } else if (mode == 1) {
                g_game.everheartPulses.push_back({ e.x, e.y, 14.0f, 72.0f, false });
                g_game.everheartSecondPulseMs = 520.0f;
            } else {
                if (dist <= 76.0f && !tgtActor.state.downed) {
                    g_game.everheartTetherMs = 1800.0f;
                    showToast("Everheart tether! Move away to break!", 0xff47b6);
                } else {
                    g_game.everheartPulses.push_back({ e.x, e.y, 14.0f, 72.0f, false });
                }
            }
        }
        return;
    }
}

// Behavior of a regular (non-boss) enemy: movement pattern, special attacks and ranged attacks.
void updateRegularEnemyAI(ActiveEnemy& e, float angle, float dist, float dt, float slowFactor) {
    float time = g_game.elapsedMs;
    float spd = e.speed * slowFactor;
    const std::string& id = e.defId;

    if (e.repositionMs > 0.0f) {
        e.repositionMs -= dt;
        float flank = angle + static_cast<float>(e.repositionDir) * 0.55f;
        e.vx = std::cos(flank) * spd * 1.15f; e.vy = std::sin(flank) * spd * 1.15f;
    } else if (id == "prism_mite") {
        float zig = std::sin(time * 0.011f + e.x * 0.05f) * 0.75f;
        float mult = dist < 48.0f ? 1.35f : 1.0f;
        e.vx = std::cos(angle + zig) * spd * mult; e.vy = std::sin(angle + zig) * spd * mult;
    } else if (id == "copper_scarab") {
        float cyc = std::fmod(time + static_cast<float>(e.uid.empty() ? 0 : e.uid.back()) * 90.0f, 900.0f);
        float mult = cyc < 550.0f ? 1.4f : 0.15f;
        e.vx = std::cos(angle) * spd * mult; e.vy = std::sin(angle) * spd * mult;
    } else if (id == "clockwork_tick") {
        float cyc = std::fmod(time, 400.0f);
        float mult = cyc < 180.0f ? 1.55f : 0.25f;
        e.vx = std::cos(angle) * spd * mult; e.vy = std::sin(angle) * spd * mult;
    } else if (id == "pendulum_knight") {
        float swing = std::sin(time * 0.005f) * 0.85f;
        e.vx = std::cos(angle + swing) * spd * 0.8f; e.vy = std::sin(angle + swing) * spd * 0.8f;
        if (e.aiTimerMs <= 0.0f && dist < 135.0f) {
            e.aiTimerMs = e.attackCooldownMs;
            e.windupMs = 450.0f; e.tintRgb = 0xffd275; e.hasTint = true;
        }
    } else if (id == "ooze_ling") {
        e.vx = std::cos(angle) * spd; e.vy = std::sin(angle) * spd;
        e.oozeTrailMs += dt;
        if (e.oozeTrailMs >= 1600.0f) {
            e.oozeTrailMs = 0.0f;
            spawnSlimeSplatter(e.x, e.y, true);
        }
    } else if (id == "cave_crawler") {
        if (dist < 115.0f) {
            e.vx = std::cos(angle) * spd * 0.75f; e.vy = std::sin(angle) * spd * 0.75f;
            if (e.aiTimerMs <= 0.0f) {
                e.aiTimerMs = e.attackCooldownMs;
                e.windupMs = 280.0f; e.tintRgb = 0x6ef3ff; e.hasTint = true;
            }
        } else {
            e.vx = e.vy = 0.0f;
        }
    } else if (id == "button_doll") {
        if (dist < 115.0f) {
            e.vx = std::cos(angle) * spd * 1.1f; e.vy = std::sin(angle) * spd * 1.1f;
            if (e.aiTimerMs <= 0.0f && dist > 38.0f) {
                e.aiTimerMs = e.attackCooldownMs;
                spawnParticles(e.x, e.y, 0xc084fc, 5);
                float fa = angle + ((std::rand() % 2) ? 0.9f : -0.9f);
                e.x = clampf(e.x + std::cos(fa) * 32.0f, 22.0f, std::max(22.0f, static_cast<float>(g_game.roomWidthPx) - 22.0f));
                e.y = clampf(e.y + std::sin(fa) * 32.0f, 22.0f, std::max(22.0f, static_cast<float>(g_game.roomHeightPx) - 22.0f));
                spawnParticles(e.x, e.y, 0xffd275, 5);
            }
        } else {
            e.vx = e.vy = 0.0f;
        }
    } else if (id == "night_weaver") {
        if (dist < 130.0f) {
            float sa = dist < 60.0f ? angle + PI_F : angle + (std::sin(time * 0.004f) > 0.0f ? 1.15f : -1.15f);
            e.vx = std::cos(sa) * spd; e.vy = std::sin(sa) * spd;
            if (e.aiTimerMs <= 0.0f) {
                e.aiTimerMs = e.attackCooldownMs;
                e.attackPhase = (std::rand() % 2);
                e.attackBurstLeft = 2; e.attackBurstTimerMs = 110.0f;
                EpOpts o; o.tex = "proj_needle"; o.rotVel = true; o.inflict = true; o.eff = StatusEffectId::Sluggish; o.effMs = 2500.0f; o.life = 1700.0f;
                shoot(e, e.x, e.y, angle + (e.attackPhase ? 0.26f : -0.26f), 90.0f, 1, 0xc084fc, false, o);
            }
        } else {
            e.vx = e.vy = 0.0f;
        }
    } else if (e.behavior == EnemyAIBehavior::Chase || e.behavior == EnemyAIBehavior::Shielded) {
        e.vx = std::cos(angle) * spd; e.vy = std::sin(angle) * spd;
    } else if (e.behavior == EnemyAIBehavior::Orbit) {
        float oa = angle + (dist > 85.0f ? 0.4f : 1.35f);
        e.vx = std::cos(oa) * spd; e.vy = std::sin(oa) * spd;
    } else if (e.behavior == EnemyAIBehavior::Strafe) {
        float ma = dist < 70.0f ? angle + PI_F : (dist > 120.0f ? angle : angle + PI_F * 0.5f);
        e.vx = std::cos(ma) * spd; e.vy = std::sin(ma) * spd;
    } else if (e.behavior == EnemyAIBehavior::Charge) {
        e.vx = std::cos(angle) * spd * 0.6f; e.vy = std::sin(angle) * spd * 0.6f;
        if (e.aiTimerMs <= 0.0f && dist < 130.0f) {
            e.aiTimerMs = e.attackCooldownMs;
            e.windupMs = (id == "moss_hulk") ? 500.0f : ((id == "haunted_armour" || id == "dread_knight") ? 450.0f : 420.0f);
            e.tintRgb = (id == "dread_knight") ? 0xc084fc : ((id == "moss_hulk") ? 0x66ffd9 : 0xffe066);
            e.hasTint = true;
        }
    } else if (e.behavior == EnemyAIBehavior::Ambush) {
        if (dist < 110.0f) { e.vx = std::cos(angle) * spd * 1.15f; e.vy = std::sin(angle) * spd * 1.15f; }
        else e.vx = e.vy = 0.0f;
    } else { // Zone
        e.vx = std::cos(angle) * spd; e.vy = std::sin(angle) * spd;
    }

    // Multi-shot burst follow-ups (wisp_bat, velvet_moth)
    if (e.attackBurstLeft > 0) {
        e.attackBurstTimerMs -= dt;
        if (e.attackBurstTimerMs <= 0.0f) {
            e.attackBurstLeft--;
            if (id == "night_weaver") {
                e.attackBurstTimerMs = 110.0f;
                static const float offs[3] = { -0.26f, 0.0f, 0.26f };
                int k = 2 - e.attackBurstLeft;
                float off = e.attackPhase ? offs[2 - k] : offs[k];
                EpOpts o; o.tex = "proj_needle"; o.rotVel = true; o.inflict = true; o.eff = StatusEffectId::Sluggish; o.effMs = 2500.0f; o.life = 1700.0f;
                shoot(e, e.x, e.y, angle + off, 90.0f, 1, 0xc084fc, false, o);
            } else {
            bool velvet = (id == "velvet_moth");
            e.attackBurstTimerMs = velvet ? 130.0f : 160.0f;
            float spread = velvet ? (static_cast<float>(e.attackBurstLeft) - 0.5f) * 0.14f : 0.0f;
            EpOpts o; o.tex = "proj_needle"; o.rotVel = true; o.life = 1800.0f;
            shoot(e, e.x, e.y, angle + spread, velvet ? 135.0f : 145.0f, e.damage, velvet ? 0xf49ac1 : 0x6ef3ff, false, o);
            }
        }
    }

    // Shielded heavy special attacks
    if (e.aiTimerMs <= 0.0f && (id == "shard_golem" || id == "brass_sentinel" || id == "gear_golem")) {
        e.aiTimerMs = e.attackCooldownMs;
        e.attackPhase++;
        if (id == "shard_golem") {
            float baseA = static_cast<float>(e.attackPhase % 2) * (PI_F / 4.0f);
            spawnParticles(e.x, e.y, 0x7dd3fc, 5);
            EpOpts o; o.tex = "proj_shard"; o.scale = 1.2f; o.rotVel = true; o.life = 1900.0f;
            for (int k = 0; k < 4; ++k) shoot(e, e.x, e.y, baseA + (PI_F / 2.0f) * k, 95.0f, e.damage, 0x7dd3fc, false, o);
        } else if (id == "brass_sentinel") {
            float perp = angle + PI_F / 2.0f;
            EpOpts o; o.tex = "proj_gear"; o.spin = 0.5f; o.life = 2000.0f;
            for (float off : { -5.0f, 5.0f }) shoot(e, e.x + std::cos(perp) * off, e.y + std::sin(perp) * off, angle, 125.0f, e.damage, 0xffd275, false, o);
        } else {
            float baseA = static_cast<float>(e.attackPhase) * (PI_F / 4.0f);
            EpOpts o; o.tex = "proj_gear"; o.scale = 1.2f; o.spin = 0.55f; o.life = 2000.0f;
            for (int k = 0; k < 4; ++k) shoot(e, e.x, e.y, baseA + (PI_F / 2.0f) * k, 105.0f, e.damage, 0xffd275, false, o);
        }
    }

    // Ranged / spore attacks
    const auto* def = Data::findEnemy(id);
    if (def && def->projectileColor != 0 && e.aiTimerMs <= 0.0f) {
        e.aiTimerMs = e.attackCooldownMs;
        uint32_t col = def->projectileColor;
        if (id == "slimelet" || id == "acid_blob" || id == "ooze_ling") g_audio.playSfx(SfxId::SlimeJump);
        EpOpts o;
        if (id == "tiny_moth" || id == "glimmer_eye" || id == "puffcap") {
            if (id == "puffcap") g_audio.playSfx(SfxId::SporePoof);
            shoot(e, e.x, e.y, angle, 115.0f, e.damage, col, false, o);
        } else if (id == "wisp_bat") {
            o.tex = "proj_needle"; o.rotVel = true; o.life = 1800.0f;
            shoot(e, e.x, e.y, angle, 145.0f, e.damage, col, false, o);
            e.attackBurstLeft = 1; e.attackBurstTimerMs = 160.0f;
        } else if (id == "echo_wisp") {
            o.tex = "proj_shard"; o.rotVel = true; o.bounces = 1; o.life = 2200.0f;
            for (float off : { -0.22f, 0.22f }) shoot(e, e.x, e.y, angle + off, 120.0f, e.damage, col, false, o);
        } else if (id == "spore_spirit") {
            g_audio.playSfx(SfxId::SporePoof);
            o.tex = "proj_spore"; o.wobAmp = 1.4f; o.wobFreq = 0.012f; o.spin = 0.2f;
            o.inflict = true; o.eff = StatusEffectId::Sluggish; o.effMs = 2000.0f;
            shoot(e, e.x, e.y, angle, 105.0f, e.damage, col, false, o);
        } else if (id == "glow_toadstool") {
            g_audio.playSfx(SfxId::SporePoof);
            o.tex = "proj_spore"; o.scale = 1.25f; o.life = 1100.0f; o.spin = 0.18f; o.spore = true;
            shoot(e, e.x, e.y, angle, 75.0f, e.damage, col, false, o);
        } else if (id == "rot_moth") {
            g_audio.playSfx(SfxId::SporePoof);
            o.tex = "proj_spore"; o.spin = 0.25f; o.inflict = true; o.eff = StatusEffectId::Poisoned; o.effMs = 3000.0f; o.life = 1800.0f;
            for (float off : { -0.28f, 0.0f, 0.28f }) shoot(e, e.x, e.y, angle + off, 100.0f, e.damage, col, false, o);
        } else if (id == "spore_eye") {
            e.telegraphMs = 280.0f; e.tintRgb = 0x34d399; e.hasTint = true;
        } else if (id == "corrupted_flower") {
            e.attackPhase++;
            o.tex = "proj_glob";
            o.life = 2000.0f;
            if (e.attackPhase % 2 == 1) {
                o.spin = 0.3f;
                for (int k = 0; k < 5; ++k) shoot(e, e.x, e.y, angle + (2.0f * PI_F * k) / 5.0f, 100.0f, e.damage, col, false, o);
            } else {
                o.spin = 0.35f;
                for (float off : { -0.25f, 0.0f, 0.25f }) shoot(e, e.x, e.y, angle + off, 120.0f, e.damage, col, false, o);
            }
        } else if (id == "acid_blob") {
            o.tex = "proj_glob"; o.scale = 1.15f; o.spin = 0.3f; o.slime = true; o.life = 1700.0f;
            shoot(e, e.x, e.y, angle, 105.0f, e.damage, col, false, o);
        } else if (id == "brine_wraith") {
            o.tex = "proj_glob"; o.homing = true; o.spin = 0.35f; o.inflict = true; o.eff = StatusEffectId::Fragile; o.effMs = 3000.0f; o.life = 2400.0f;
            shoot(e, e.x, e.y, angle, 95.0f, e.damage, col, false, o);
        } else if (id == "porcelain_mask") {
            o.tex = "proj_gear"; o.bounces = 1; o.spin = 0.5f; o.life = 2100.0f;
            for (float off : { -0.22f, 0.22f }) shoot(e, e.x, e.y, angle + off, 125.0f, e.damage, col, false, o);
        } else if (id == "velvet_moth") {
            o.tex = "proj_needle"; o.rotVel = true; o.life = 1800.0f;
            shoot(e, e.x, e.y, angle, 135.0f, e.damage, col, false, o);
            e.attackBurstLeft = 2; e.attackBurstTimerMs = 130.0f;
        } else if (id == "voidling") {
            o.tex = "proj_void_bolt"; o.rotVel = true; o.life = 2000.0f;
            for (float off : { -0.24f, 0.0f, 0.24f }) shoot(e, e.x, e.y, angle + off, 125.0f, e.damage, col, true, o);
        } else if (id == "shadow_mote") {
            o.tex = "proj_shadow_wisp"; o.curve = 0.55f; o.spin = 0.45f; o.inflict = true; o.eff = StatusEffectId::Blinded; o.effMs = 2000.0f; o.life = 2200.0f;
            shoot(e, e.x, e.y, angle - 0.3f, 115.0f, e.damage, col, false, o);
        } else if (id == "abyss_watcher") {
            e.telegraphMs = 350.0f; e.tintRgb = 0xc084fc; e.hasTint = true;
        } else {
            shoot(e, e.x, e.y, angle, 115.0f, e.damage, col, false, o);
        }
    }
}

// Resolves the end of a windup into a dash (and the ranged volleys some dashers fire).
void finishWindup(ActiveEnemy& e, float angle, float slowFactor) {
    e.hasTint = false;
    const std::string& id = e.defId;
    auto startDash = [&](float ms, float speed) {
        e.dashingMs = ms;
        e.dashVx = std::cos(angle) * speed * slowFactor;
        e.dashVy = std::sin(angle) * speed * slowFactor;
    };
    if (id == "cave_crawler") startDash(260.0f, 195.0f);
    else if (id == "haunted_armour") { startDash(340.0f, 190.0f); e.dashRingOnEnd = true; }
    else if (id == "moss_hulk") { startDash(360.0f, 150.0f); e.dashRingOnEnd = true; }
    else if (id == "pendulum_knight") {
        startDash(380.0f, 185.0f);
        EpOpts o; o.tex = "proj_needle"; o.rotVel = true; o.life = 1400.0f;
        for (float off : { -0.35f, 0.35f }) shoot(e, e.x, e.y, angle + off, 125.0f, e.damage, 0xffd275, false, o);
    } else if (id == "dread_knight") {
        startDash(360.0f, 195.0f);
        EpOpts o; o.tex = "proj_void_bolt"; o.rotVel = true; o.life = 1500.0f;
        int rangedDmg = std::max(1, e.damage - 2);
        for (float off : { -0.28f, 0.0f, 0.28f }) shoot(e, e.x, e.y, angle + off, 145.0f, rangedDmg, 0xc084fc, false, o);
    } else {
        startDash(340.0f, 165.0f);
    }
}

void finishDash(ActiveEnemy& e) {
    const std::string& id = e.defId;
    if (id == "hollow_stag") {
        e.vx = e.vy = 0.0f;
        e.hasTint = false;
        e.idleMs = 3000.0f;
    } else if (e.dashRingOnEnd) {
        e.dashRingOnEnd = false;
        if (id == "haunted_armour") {
            float dashA = std::atan2(e.dashVy, e.dashVx);
            EpOpts o; o.tex = "proj_shard"; o.rotVel = true; o.life = 1300.0f;
            for (float off : { -PI_F / 2.0f, PI_F / 2.0f }) shoot(e, e.x, e.y, dashA + off, 120.0f, e.damage, 0xfbbf24, false, o);
            spawnParticles(e.x, e.y, 0xfbbf24, 6);
        } else if (id == "moss_hulk") {
            spawnParticles(e.x, e.y, 0x66ffd9, 8);
            EpOpts o; o.tex = "proj_spore"; o.life = 900.0f; o.spin = 0.2f;
            for (int k = 0; k < 6; ++k) shoot(e, e.x, e.y, (2.0f * PI_F * k) / 6.0f, 95.0f, e.damage, 0x66ffd9, false, o);
        }
    } else if (id == "cave_crawler") {
        e.idleMs = 450.0f;
        e.vx = e.vy = 0.0f;
    }
}

void applyContactDamage(ActiveEnemy& e) {
    if (e.spawnInMs > 0.0f) return;
    float hitDist = e.isBoss ? 20.0f : 12.0f;
    for (auto& lp : g_game.localPlayers) {
        if (lp.state.downed) continue;
        if (dist2(e.x, e.y, lp.state.x, lp.state.y) >= hitDist) continue;
        if (e.defId != "nyarlathotep" && StatusEffects::has(lp.state.statusEffects, StatusEffectId::Giant)) continue;
        if (e.defId == "mycelium_mite" && lp.invulnMs <= 0.0f && lp.dodgeMs <= 0.0f) {
            StatusEffects::add(lp.state.statusEffects, StatusEffectId::Poisoned, 2500.0f);
            spawnParticles(lp.state.x, lp.state.y, 0x9ef01a, 4);
        }
        damagePlayer(lp, e.damage, false, false, e.defId == "nyarlathotep");
    }
    float skDist = e.isBoss ? 18.0f : 11.0f;
    for (auto& sk : g_game.skeletons) {
        if (!sk.alive || sk.hitFlashMs > 0.0f) continue;
        if (dist2(e.x, e.y, sk.x, sk.y) < skDist) damageSkeleton(sk, static_cast<float>(e.damage));
    }
}

} // namespace

// Ticks the fade/grow-in; the enemy stays inert and untouchable until it finishes.
static void updateEnemySpawnIn(ActiveEnemy& e, float dt) {
    e.spawnInMs = std::max(0.0f, e.spawnInMs - dt);
    e.vx = e.vy = 0.0f;
}

int getCrystalShieldOrbs(const ActiveEnemy& e, float ox[3], float oy[3], float oa[3]) {
    if (!e.isBoss || e.defId != "crystal_guardian") return 0;
    if (e.spawnInMs > 0.0f) return 0; // the orbs appear when the entrance ends
    bool p2 = e.hp < e.maxHp * 0.5f || e.phase == 2;
    int n = p2 ? 3 : 2;
    float r = p2 ? 24.0f : 23.0f;
    for (int i = 0; i < n; ++i) {
        float a = e.shieldAngle + (2.0f * PI_F * i) / static_cast<float>(n);
        ox[i] = e.x + std::cos(a) * r;
        oy[i] = e.y + std::sin(a) * r;
        oa[i] = a;
    }
    return n;
}

void updateEnemies(float dt) {
    float sec = dt / 1000.0f;
    bool auth = isRoomAuthority();

    bool buzzing = false;
    for (const auto& e : g_game.enemies) if (e.alive && isBuzzingEnemy(e)) { buzzing = true; break; }
    g_audio.setCicadaActive(buzzing);

    if (!auth) {
        if (g_game.netBossFxActive) {
            g_game.netBossFxAgeMs += dt;
            if (g_game.followerBossHitCdMs > 0.0f) g_game.followerBossHitCdMs -= dt;
        }
        for (auto& e : g_game.enemies) {
            if (!e.alive) continue;
            e.hitFlashMs = std::max(0.0f, e.hitFlashMs - dt);
            e.lastLocalHitAgoMs += dt;
            if (e.spawnInMs > 0.0f) { updateEnemySpawnIn(e, dt); continue; }
            float lerp = 1.0f - std::exp(-dt * 0.022f);
            float dx = e.targetX - e.x, dy = e.targetY - e.y;
            if (std::fabs(dx) > 48.0f || std::fabs(dy) > 48.0f) { e.x = e.targetX; e.y = e.targetY; }
            else { e.x += dx * lerp; e.y += dy * lerp; }
            if (std::fabs(dx) > 0.2f) e.flipX = (dx < 0.0f);
            if (e.isBoss && e.defId == "crystal_guardian") e.shieldAngle += sec * shieldRotSpeed(e);
            if (e.defId != "tutorial_dummy") applyContactDamage(e);
        }
        g_game.enemies.erase(std::remove_if(g_game.enemies.begin(), g_game.enemies.end(),
                                            [](const ActiveEnemy& e) { return !e.alive; }), g_game.enemies.end());
        return;
    }

    g_game.enemies.reserve(g_game.enemies.size() + 24); // spawns during the loop must not invalidate references
    if (g_game.timeWarpMs > 0.0f) { dt *= 0.25f; sec = dt / 1000.0f; } // Pocket Watch: timers and movement run at quarter rate
    for (size_t idx = 0; idx < g_game.enemies.size(); ++idx) {
        ActiveEnemy& e = g_game.enemies[idx];
        if (!e.alive) continue;
        if (g_game.isTestRoom && e.x < 21.0f * 16.0f + 8.0f) e.x = 21.0f * 16.0f + 8.0f;

        // Pick the nearest living player (local or remote ally in this room)
        float px = 88.0f, py = 88.0f, best = 1e9f;
        bool any = false;
        for (const auto& lp : g_game.localPlayers) {
            if (lp.state.downed) continue;
            float d = dist2(e.x, e.y, lp.state.x, lp.state.y);
            if (d < best) { best = d; px = lp.state.x; py = lp.state.y; any = true; }
        }
        if (!g_localCoopActive && g_game.currentRoom) {
            for (const auto& kv : g_game.remotePlayers) {
                const auto& s = kv.second.snap;
                if (s.downed || s.gx != g_game.currentRoom->gx || s.gy != g_game.currentRoom->gy) continue;
                float d = dist2(e.x, e.y, s.x, s.y);
                if (d < best) { best = d; px = s.x; py = s.y; any = true; }
            }
        }
        if (!any && !g_game.localPlayers.empty()) { px = g_game.localPlayers[0].state.x; py = g_game.localPlayers[0].state.y; }

        e.hitFlashMs = std::max(0.0f, e.hitFlashMs - dt);
        e.lastLocalHitAgoMs += dt;

        if (e.defId == "tutorial_dummy") continue;

        if (e.spawnInMs > 0.0f) { updateEnemySpawnIn(e, dt); continue; }

        if (e.burningMs > 0.0f) {
            e.burningMs -= dt;
            e.burnFxMs += dt;
            if (e.burnFxMs >= 85.0f) { e.burnFxMs = 0.0f; spawnFireParticles(e.x, e.y, 2); }
            e.burnTickMs += dt;
            if (e.burnTickMs >= 1000.0f) {
                e.burnTickMs = 0.0f;
                spawnParticles(e.x, e.y, 0xff6b35, 3);
                damageEnemy(e, 1.0f);
                if (!e.alive) continue;
            }
        } else {
            e.burnFxMs = 0.0f;
        }

        if (e.frozenMs > 0.0f) {
            e.frozenMs -= dt;
            if (e.frozenMs <= 0.0f) {
                e.frozenMs = 0.0f; e.iceHits = 0;
                spawnParticles(e.x, e.y, 0xbae6fd, 8);
            } else {
                e.vx = e.vy = 0.0f;
                continue;
            }
        }
        if (e.timeFrozenMs > 0.0f) {
            e.timeFrozenMs = std::max(0.0f, e.timeFrozenMs - dt);
            e.vx = e.vy = 0.0f;
            continue;
        }
        if (e.bubbledMs > 0.0f) {
            e.bubbledMs -= dt;
            if (e.bubbledMs <= 0.0f) {
                e.bubbledMs = 0.0f; e.bubbleDriftVx = e.bubbleDriftVy = 0.0f;
                g_audio.playSfx(SfxId::BubblePop);
                spawnParticles(e.x, e.y, 0x6ef3ff, 6);
            } else {
                e.x += e.bubbleDriftVx * sec;
                e.y += e.bubbleDriftVy * sec;
                resolveCircleWalls(e.x, e.y, 6.0f, true);
                continue;
            }
        }

        float slowFactor = e.slowedMs > 0.0f ? 0.5f : 1.0f;
        if (e.windSlowMs > 0.0f) { e.windSlowMs = std::max(0.0f, e.windSlowMs - dt); if (e.windSlowMs > 0.0f) slowFactor *= 0.35f; }
        if (e.frostSlowMs > 0.0f) { e.frostSlowMs = std::max(0.0f, e.frostSlowMs - dt); if (e.frostSlowMs > 0.0f) slowFactor *= 0.5f; }
        if (e.slowedMs > 0.0f) {
            e.slowedMs = std::max(0.0f, e.slowedMs - dt);
            bool moving = e.dashingMs > 0.0f || std::fabs(e.vx) > 4.0f || std::fabs(e.vy) > 4.0f;
            if (e.slowedMs > 0.0f && moving) {
                e.slowFxMs += dt;
                if (e.slowFxMs >= 140.0f) { e.slowFxMs = 0.0f; spawnSlimeDropParticle(e.x, e.y); }
            } else if (e.slowedMs <= 0.0f) e.slowFxMs = 0.0f;
        }

        float angle = std::atan2(py - e.y, px - e.x);
        float dist = dist2(e.x, e.y, px, py);
        e.flipX = (px < e.x);

        applyContactDamage(e);

        if (e.windupMs > 0.0f) {
            e.windupMs -= dt;
            e.vx = e.vy = 0.0f;
            if (e.windupMs <= 0.0f) finishWindup(e, angle, slowFactor);
            continue;
        }
        if (e.dashingMs > 0.0f) {
            e.dashingMs -= dt;
            e.vx = e.dashVx; e.vy = e.dashVy;
            e.x += e.vx * sec; e.y += e.vy * sec;
            resolveCircleWalls(e.x, e.y, e.isBoss ? 16.0f : 6.0f, true);
            if (e.dashingMs <= 0.0f) finishDash(e);
            continue;
        }
        if (e.telegraphMs > 0.0f) {
            e.telegraphMs -= dt;
            e.vx = e.vy = 0.0f;
            if (e.telegraphMs <= 0.0f) {
                e.hasTint = false;
                EpOpts o;
                if (e.defId == "spore_eye") {
                    o.tex = "proj_spore"; o.accel = 120.0f; o.spin = 0.3f; o.life = 2200.0f;
                    shoot(e, e.x, e.y, angle, 65.0f, e.damage, 0x34d399, false, o);
                } else if (e.defId == "abyss_watcher") {
                    o.tex = "proj_void_bolt"; o.rotVel = true; o.life = 2200.0f;
                    shoot(e, e.x, e.y, angle, 185.0f, e.damage, 0xc084fc, false, o);
                }
            }
            continue;
        }

        e.aiTimerMs -= dt;
        if (e.isBoss && e.defId == "crystal_guardian") e.shieldAngle += sec * shieldRotSpeed(e);

        float prevX = e.x, prevY = e.y;
        bool reposition = false;
        if (e.isBoss) {
            updateBossAI(e, angle, dist, dt, slowFactor);
        } else {
            reposition = e.repositionMs > 0.0f;
            updateRegularEnemyAI(e, angle, dist, dt, slowFactor);
        }

        float wantX = e.vx * sec, wantY = e.vy * sec;
        e.x += wantX;
        e.y += wantY;
        resolveCircleWalls(e.x, e.y, e.isBoss ? 16.0f : 6.0f, true);
        if (reposition) {
            // Flank in the opposite direction when a wall stops the sidestep
            float moved = std::hypot(e.x - prevX, e.y - prevY);
            float wanted = std::hypot(wantX, wantY);
            if (wanted > 0.01f && moved < wanted * 0.4f) e.repositionDir = -e.repositionDir;
        }
    }

    // Soft separation so enemies don't stack on one spot
    size_t n = g_game.enemies.size();
    for (size_t i = 0; i < n; ++i) {
        auto& a = g_game.enemies[i];
        if (!a.alive || a.bubbledMs > 0.0f || a.spawnInMs > 0.0f) continue;
        float sepX = 0.0f, sepY = 0.0f;
        for (size_t j = 0; j < n; ++j) {
            if (i == j) continue;
            const auto& b = g_game.enemies[j];
            if (!b.alive) continue;
            float minDist = (a.isBoss || b.isBoss) ? 22.0f : ((a.isElite || b.isElite) ? 17.0f : 14.0f);
            float dx = a.x - b.x, dy = a.y - b.y;
            float d = std::hypot(dx, dy);
            if (d < minDist) {
                float strength = ((minDist - d) / minDist) * 58.0f;
                if (d < 0.1f) {
                    float fa = std::fmod(static_cast<float>(i) * 2.39996f, 2.0f * PI_F);
                    sepX += std::cos(fa) * strength; sepY += std::sin(fa) * strength;
                } else {
                    sepX += (dx / d) * strength; sepY += (dy / d) * strength;
                }
            }
        }
        if (sepX != 0.0f || sepY != 0.0f) {
            a.x += sepX * sec;
            a.y += sepY * sec;
            resolveCircleWalls(a.x, a.y, a.isBoss ? 16.0f : 6.0f, true);
        }
    }

    g_game.enemies.erase(std::remove_if(g_game.enemies.begin(), g_game.enemies.end(),
                                        [](const ActiveEnemy& e) { return !e.alive; }), g_game.enemies.end());
}

static void drawNyarBody(const ActiveEnemy& e) {
    float now = g_game.elapsedMs;
    bool hit = e.hitFlashMs > 0.0f;
    uint32_t col = hit ? 0xffffffu : 0x030206u;
    uint32_t rim = hit ? 0xffffffu : 0x4c1d95u;
    float bx = e.x, by = e.y;

    for (int t = 0; t < 12; ++t) {
        float baseA = (2.0f * PI_F * t) / 12.0f + std::sin(now * 0.0011f + t * 0.7f) * 0.22f;
        float totalLen = 44.0f + std::sin(now * 0.0026f + t * 1.4f) * 12.0f;
        float prevX = bx + std::cos(baseA) * 16.0f, prevY = by + std::sin(baseA) * 14.0f;
        const int segs = 6;
        for (int s = 1; s <= segs; ++s) {
            float frac = static_cast<float>(s) / segs;
            float segA = baseA + std::sin(now * 0.0042f + t * 1.3f - s * 0.9f) * (0.45f * frac);
            float r = 16.0f + totalLen * frac;
            float nx = bx + std::cos(segA) * r, ny = by + std::sin(segA) * r;
            float thick = std::max(1.5f, (1.0f - frac * 0.78f) * 7.5f);
            g_gfx.drawLine(prevX, prevY, nx, ny, thick + 2.5f, hit ? 0xffffffu : 0x3b0764u, 0.5f);
            g_gfx.drawLine(prevX, prevY, nx, ny, thick, hit ? 0xffffffu : 0x030206u, 0.98f);
            prevX = nx; prevY = ny;
        }
    }

    float shoulderY = by - 12.0f;
    g_gfx.fillEllipse(bx, shoulderY, 26.0f, 10.0f, rim, 0.55f);
    g_gfx.fillTriangle(bx - 24.0f, shoulderY - 2.0f, bx + 24.0f, shoulderY - 2.0f, bx, by + 27.0f, col, 0.99f);
    g_gfx.fillEllipse(bx, shoulderY, 23.0f, 8.5f, col, 0.99f);
    for (int k = -3; k <= 3; ++k) {
        float tx = bx + k * 5.0f;
        float sway = std::sin(now * 0.004f + k) * 4.0f;
        g_gfx.fillTriangle(tx - 3.0f, by + 12.0f, tx + 3.0f, by + 12.0f, tx + sway, by + 32.0f + (k % 2) * 5.0f, col, 0.95f);
    }

    float headX = bx + std::sin(now * 0.0018f) * 1.5f;
    float headY = by - 28.0f + std::cos(now * 0.0022f) * 1.2f;
    g_gfx.drawLine(headX - 6.0f, headY - 7.0f, headX - 15.0f, headY - 23.0f, 3.0f, rim, 0.9f);
    g_gfx.drawLine(headX + 6.0f, headY - 7.0f, headX + 15.0f, headY - 23.0f, 3.0f, rim, 0.9f);
    g_gfx.fillTriangle(headX - 8.0f, headY - 5.0f, headX + 8.0f, headY - 5.0f, headX, headY + 12.0f, col, 1.0f);
    g_gfx.fillEllipse(headX, headY - 4.0f, 8.0f, 6.5f, col, 1.0f);
    float eyeGlow = std::sin(now * 0.006f) > -0.7f ? 0.95f : 0.35f;
    g_gfx.fillRect(headX - 5.0f, headY - 5.0f, 3.0f, 1.5f, 0xff8c1a, eyeGlow);
    g_gfx.fillRect(headX + 2.0f, headY - 5.0f, 3.0f, 1.5f, 0xff8c1a, eyeGlow);
    g_gfx.fillRect(headX - 0.7f, headY - 9.0f, 1.4f, 3.0f, 0xff47b6, 0.9f);

    float heartPulse = 5.5f + std::sin(now * 0.008f) * 1.4f;
    g_gfx.fillCircle(bx, by - 2.0f, heartPulse + 5.0f, 0xff6b1a, 0.35f);
    g_gfx.fillCircle(bx, by - 2.0f, heartPulse, 0xff8c1a, 0.95f);
    g_gfx.fillCircle(bx, by - 2.0f, heartPulse * 0.45f, 0xffe066, 0.95f);

    if (g_game.nyarArmState != 0 && g_game.nyarArmLength > 0.0f) {
        float perpA = g_game.nyarArmAngle + PI_F * 0.5f;
        float prevX = bx, prevY = by;
        const int segs = 6;
        for (int s = 1; s <= segs; ++s) {
            float frac = static_cast<float>(s) / segs;
            float curve = std::sin(frac * PI_F + now * 0.01f) * 10.0f * (1.0f - frac * 0.4f);
            float ax = bx + std::cos(g_game.nyarArmAngle) * (g_game.nyarArmLength * frac) + std::cos(perpA) * curve;
            float ay = by + std::sin(g_game.nyarArmAngle) * (g_game.nyarArmLength * frac) + std::sin(perpA) * curve;
            float thick = std::max(4.0f, (1.0f - frac * 0.5f) * 11.0f);
            g_gfx.drawLine(prevX, prevY, ax, ay, thick + 3.0f, 0x7e22ce, 0.6f);
            g_gfx.drawLine(prevX, prevY, ax, ay, thick, 0x05030a, 0.98f);
            prevX = ax; prevY = ay;
        }
        g_gfx.fillCircle(prevX, prevY, 6.5f, 0xff8c1a, 0.9f);
        g_gfx.fillCircle(prevX, prevY, 3.5f, 0x05030a, 1.0f);
    }
    if (g_game.nyarBeamState == 1) {
        g_gfx.drawLine(bx, by, bx + std::cos(g_game.nyarBeamAngle) * 260.0f, by + std::sin(g_game.nyarBeamAngle) * 260.0f, 2.0f, 0xff8c1a, 0.45f);
    } else if (g_game.nyarBeamState == 2) {
        g_gfx.drawLine(bx, by, g_game.nyarBeamEndX, g_game.nyarBeamEndY, 8.0f, 0xff8c1a, 0.35f);
        g_gfx.drawLine(bx, by, g_game.nyarBeamEndX, g_game.nyarBeamEndY, 4.0f, 0xffe066, 0.9f);
        g_gfx.drawLine(bx, by, g_game.nyarBeamEndX, g_game.nyarBeamEndY, 1.8f, 0xffffff, 1.0f);
        g_gfx.fillCircle(g_game.nyarBeamEndX, g_game.nyarBeamEndY, 4.5f, 0xff8c1a, 0.9f);
    }
}

namespace {

float clamp01(float v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }

// Floor effects of each floor 1-6 boss entrance; a pure function of t (0 -> 1) drawn under the boss sprite.
void drawBossSpawnFx(const ActiveEnemy& e, float t) {
    const float cx = e.x;
    const float cy = e.y + 4.0f;
    const float fade = t > 0.85f ? std::max(0.0f, (1.0f - t) / 0.15f) : 1.0f;
    const float eased = 1.0f - std::pow(1.0f - clamp01(t), 3.0f);

    if (e.defId == "hollow_stag") {
        // A column of moonlight, roots erupting from the soil, drifting leaves
        float colH = 90.0f * clamp01(t / 0.3f);
        g_gfx.fillRect(cx - 14.0f, cy - colH, 28.0f, colH, 0xcfe8ff, 0.22f * fade);
        g_gfx.fillRect(cx - 5.0f, cy - colH, 10.0f, colH, 0xffffff, 0.3f * fade);
        float open = clamp01(t / 0.25f);
        if (open > 0.0f) g_gfx.fillEllipse(cx, cy, 22.0f * open, 8.0f * open, 0x0b1a2e, 0.55f * fade);
        float grow = clamp01(t / 0.6f);
        for (int i = 0; i < 8; ++i) {
            float a = static_cast<float>(i) * PI_F / 4.0f + 0.35f;
            float len = 30.0f * grow * (0.7f + 0.3f * static_cast<float>((i * 5) % 3) / 2.0f);
            float px = cx, py = cy;
            for (int seg = 1; seg <= 4; ++seg) {
                float f = static_cast<float>(seg) / 4.0f;
                float wig = std::sin(t * 9.0f + static_cast<float>(i) * 1.7f + static_cast<float>(seg)) * 3.0f * f;
                float nx = cx + std::cos(a) * len * f - std::sin(a) * wig;
                float ny = cy + std::sin(a) * len * f * 0.6f + std::cos(a) * wig * 0.6f;
                float th = 3.0f - std::floor(f * 1.6f);
                g_gfx.drawLine(px, py, nx, ny, th, seg % 2 == 0 ? 0x6b4a2b : 0x3b2a1a, 0.95f * fade);
                px = nx; py = ny;
            }
        }
        for (int i = 0; i < 12; ++i) {
            float a = static_cast<float>(i) * 2.1f + t * 3.0f;
            float r = 8.0f + static_cast<float>((i * 7) % 5) * 5.0f;
            float lx = cx + std::cos(a) * r;
            float ly = cy - 6.0f - std::fmod(t * 55.0f * (0.5f + static_cast<float>(i % 4) / 6.0f) + static_cast<float>(i) * 9.0f, 60.0f);
            g_gfx.fillRect(std::round(lx), std::round(ly), 2.0f, 2.0f, i % 2 == 0 ? 0x86efac : 0x4ade80, 0.85f * fade);
        }
    } else if (e.defId == "crystal_guardian") {
        // Crystal shards erupt around the spot and fold inward, ringed by a prism flash
        static const uint32_t colors[4] = { 0xf9a8d4, 0x67e8f9, 0xc4b5fd, 0xfde68a };
        float open = clamp01(t / 0.2f);
        if (open > 0.0f) g_gfx.fillEllipse(cx, cy, 23.0f * open, 9.0f * open, 0x1e1b4b, 0.5f * fade);
        for (int i = 0; i < 8; ++i) {
            float a = static_cast<float>(i) * PI_F / 4.0f + t * 1.2f;
            float r = 6.0f + 34.0f * (1.0f - eased);
            float sx = cx + std::cos(a) * r;
            float sy = cy - 4.0f + std::sin(a) * r * 0.6f;
            float size = 8.0f * (1.0f - 0.55f * t) * clamp01(t / 0.15f);
            g_gfx.fillTriangle(sx, sy - size, sx - size * 0.55f, sy + size * 0.5f, sx + size * 0.55f, sy + size * 0.5f,
                               colors[i % 4], 0.9f * fade);
            g_gfx.fillTriangle(sx, sy - size, sx - size * 0.2f, sy, sx + size * 0.15f, sy, 0xffffff, 0.6f * fade);
        }
        float rr = 12.0f + 70.0f * t;
        g_gfx.strokeEllipse(cx, cy - 4.0f, rr * 0.5f, rr * 0.3f, 2.0f, colors[static_cast<int>(t * 12.0f) % 4], 0.6f * fade);
    } else if (e.defId == "mothercap") {
        // Spore puffs bloom outward, small caps pop up in a ring, spores drift up
        float open = clamp01(t / 0.3f);
        if (open > 0.0f) g_gfx.fillEllipse(cx, cy, 26.0f * open, 10.0f * open, 0x3b0a45, 0.45f * fade);
        float ring = 8.0f + 30.0f * eased;
        for (int i = 0; i < 10; ++i) {
            float a = static_cast<float>(i) * PI_F * 2.0f / 10.0f + t * 0.8f;
            g_gfx.fillCircle(cx + std::cos(a) * ring, cy - 6.0f + std::sin(a) * ring * 0.5f,
                             3.0f + 2.0f * std::sin(t * 14.0f + static_cast<float>(i)), 0xe9d5ff, 0.45f * fade, 10);
        }
        for (int i = 0; i < 8; ++i) {
            float a = static_cast<float>(i) * PI_F * 2.0f / 8.0f + 0.4f;
            float pop = clamp01((t - 0.12f - static_cast<float>(i) * 0.04f) / 0.25f);
            if (pop <= 0.0f) continue;
            float px = cx + std::cos(a) * 30.0f;
            float py = cy + std::sin(a) * 15.0f;
            g_gfx.fillRect(std::round(px - 1.0f), std::round(py - 5.0f * pop), 2.0f, std::round(5.0f * pop), 0xfde68a, fade);
            g_gfx.fillEllipse(px, py - 5.0f * pop, 4.5f * pop, 2.5f * pop, i % 2 == 0 ? 0xf472b6 : 0xc084fc, fade, 10);
        }
        for (int i = 0; i < 14; ++i) {
            float a = static_cast<float>(i) * 1.9f;
            float sx = cx + std::cos(a) * (6.0f + static_cast<float>((i * 11) % 28));
            float sy = cy - std::fmod(t * 60.0f * (0.4f + static_cast<float>(i % 5) / 7.0f) + static_cast<float>(i) * 7.0f, 56.0f);
            g_gfx.fillRect(std::round(sx), std::round(sy), 1.0f, 1.0f, 0xf5d0fe, 0.7f * fade);
        }
    } else if (e.defId == "sludge_empress") {
        // A pool of acid sludge opens, bubbles and pops; the Empress surges out of it
        float open = clamp01(t / 0.3f);
        if (open > 0.0f) {
            g_gfx.fillEllipse(cx, cy + 2.0f, 28.0f * open, 11.0f * open, 0x14532d, 0.9f * fade);
            g_gfx.fillEllipse(cx, cy + 2.0f, 22.0f * open, 8.0f * open, 0x22c55e, 0.55f * fade);
            g_gfx.strokeEllipse(cx, cy + 2.0f, 28.0f * open, 11.0f * open, 1.0f, 0x86efac, 0.9f * fade);
        }
        for (int i = 0; i < 8; ++i) {
            float phase = std::fmod(t * 3.2f + static_cast<float>(i) * 0.37f, 1.0f);
            float a = static_cast<float>(i) * 2.4f;
            float bx = cx + std::cos(a) * (6.0f + static_cast<float>(i % 4) * 6.0f);
            float by = cy + 2.0f + std::sin(a) * (2.0f + static_cast<float>(i % 3) * 2.0f);
            g_gfx.strokeCircle(bx, by - phase * 4.0f, 1.0f + 3.5f * phase, 1.0f, 0xbbf7d0, (1.0f - phase) * fade, 12);
        }
        float drip = clamp01((t - 0.3f) / 0.5f);
        for (int i = 0; i < 6; ++i) {
            float dx = cx - 15.0f + static_cast<float>(i) * 6.0f;
            float dl = (4.0f + static_cast<float>(i % 3) * 4.0f) * drip * (1.0f - clamp01((t - 0.8f) / 0.2f));
            g_gfx.fillRect(dx, std::round(cy - 12.0f - dl), 2.0f, std::round(dl) + 1.0f, 0x4ade80, 0.9f * fade);
        }
    } else if (e.defId == "clockwork_witch") {
        // A brass clock face and gear ring spin up on the floor, then a time-stop pulse
        float open = clamp01(t / 0.25f);
        float rx = 24.0f * open;
        float ry = 24.0f * 0.6f * open;
        if (open > 0.0f) {
            g_gfx.fillEllipse(cx, cy, rx, ry, 0x451a03, 0.6f * fade);
            g_gfx.strokeEllipse(cx, cy, rx, ry, 2.0f, 0xfbbf24, 0.95f * fade);
        }
        for (int i = 0; i < 12; ++i) {
            float a = static_cast<float>(i) * PI_F / 6.0f;
            g_gfx.drawLine(cx + std::cos(a) * rx * 0.82f, cy + std::sin(a) * ry * 0.82f,
                           cx + std::cos(a) * rx * 0.97f, cy + std::sin(a) * ry * 0.97f, 1.0f, 0xfde68a, 0.9f * fade);
        }
        float minuteA = -PI_F / 2.0f + t * PI_F * 2.0f * 3.0f;
        float hourA = -PI_F / 2.0f + t * PI_F * 2.0f * 0.5f;
        g_gfx.drawLine(cx, cy, cx + std::cos(minuteA) * rx * 0.75f, cy + std::sin(minuteA) * ry * 0.75f, 2.0f, 0xfef3c7, fade);
        g_gfx.drawLine(cx, cy, cx + std::cos(hourA) * rx * 0.45f, cy + std::sin(hourA) * ry * 0.45f, 2.0f, 0xf59e0b, fade);
        for (int i = 0; i < 10; ++i) {
            float a = static_cast<float>(i) * PI_F / 5.0f + t * 2.5f * (i % 2 == 0 ? 1.0f : -1.0f);
            g_gfx.fillRect(std::round(cx + std::cos(a) * rx * 1.18f) - 1.0f, std::round(cy + std::sin(a) * ry * 1.18f) - 1.0f,
                           3.0f, 3.0f, 0xb45309, 0.9f * fade);
        }
        if (t > 0.78f) {
            float p = (t - 0.78f) / 0.22f;
            g_gfx.strokeEllipse(cx, cy, 24.0f + 60.0f * p, (24.0f + 60.0f * p) * 0.6f, 2.0f, 0xfbbf24, (1.0f - p) * 0.9f);
        }
    } else if (e.defId == "withered_everheart") {
        // Thorned, withered vines creep out while heartbeat rings thump across the floor
        float creep = clamp01(t / 0.55f);
        float open = clamp01(t / 0.2f);
        if (open > 0.0f) g_gfx.fillEllipse(cx, cy, 25.0f * open, 9.0f * open, 0x1a0510, 0.6f * fade);
        for (int i = 0; i < 10; ++i) {
            float a = static_cast<float>(i) * PI_F * 2.0f / 10.0f + 0.2f;
            float len = 34.0f * creep * (1.0f - 0.4f * clamp01((t - 0.7f) / 0.3f)) *
                        (0.7f + 0.3f * static_cast<float>((i * 3) % 4) / 3.0f);
            g_gfx.drawLine(cx, cy, cx + std::cos(a) * len, cy + std::sin(a) * len * 0.6f, 2.0f,
                           i % 2 == 0 ? 0x3b0a24 : 0x581c3a, 0.95f * fade);
            for (int k = 1; k <= 3; ++k) {
                float f = static_cast<float>(k) / 4.0f;
                float tx = cx + std::cos(a) * len * f;
                float ty = cy + std::sin(a) * len * f * 0.6f;
                g_gfx.drawLine(tx, ty, tx + std::cos(a + 1.2f) * 3.0f, ty + std::sin(a + 1.2f) * 2.0f, 1.0f, 0x7f1d4e, 0.9f * fade);
            }
        }
        static const float beatAt[3] = { 0.3f, 0.55f, 0.8f };
        static const uint32_t beatColor[3] = { 0xff47b6, 0xf43f5e, 0xfda4af };
        for (int b = 0; b < 3; ++b) {
            float p = (t - beatAt[b]) / 0.2f;
            if (p < 0.0f || p > 1.0f) continue;
            float r = 8.0f + 34.0f * p;
            g_gfx.strokeEllipse(cx, cy - 2.0f, r, r * 0.55f, 2.0f, beatColor[b], (1.0f - p) * 0.9f * fade);
        }
    }
}

struct BossSpawnSprite {
    float alpha;
    float sx, sy;       // scale multipliers
    float cropTop;      // visible top fraction of the sprite
    float sinkFrac;     // downward offset, in sprite heights
};

// How each floor 1-6 boss's body materialises (t runs 0 -> 1 over the spawn-in).
BossSpawnSprite bossSpawnSprite(const ActiveEnemy& e, float t) {
    BossSpawnSprite s{ clamp01((t - 0.2f) / 0.6f), 1.0f, 1.0f, 1.0f, 0.0f };
    const float eased = 1.0f - std::pow(1.0f - t, 3.0f);
    if (e.defId == "hollow_stag") {
        // Scanned into existence from the antlers down by the moonlight
        s.cropTop = clamp01((t - 0.25f) / 0.6f);
        s.alpha = s.cropTop > 0.0f ? 1.0f : 0.0f;
    } else if (e.defId == "crystal_guardian") {
        // Assembles out of the shards with a prismatic flicker
        s.alpha = clamp01((t - 0.3f) / 0.5f) * (std::sin(t * 70.0f) > -0.3f ? 1.0f : 0.45f);
    } else if (e.defId == "mothercap") {
        // Swells up like a mushroom with a wobble
        float grow = 0.25f + 0.75f * eased;
        float wobble = 0.14f * std::sin(t * 28.0f) * (1.0f - t);
        s.sx = grow * (1.0f + wobble);
        s.sy = grow * (1.0f - wobble);
        s.alpha = clamp01((t - 0.1f) / 0.4f);
    } else if (e.defId == "sludge_empress") {
        // Rises out of the bubbling pool: the part below the pool surface stays hidden
        s.cropTop = clamp01((t - 0.3f) / 0.62f);
        s.alpha = s.cropTop > 0.0f ? 1.0f : 0.0f;
        s.sinkFrac = 1.0f - s.cropTop;
    } else if (e.defId == "clockwork_witch") {
        // Skips into place frame by frame, like time stuttering
        s.alpha = t < 0.35f ? 0.0f : (static_cast<int>(t * 16.0f) % 3 == 0 ? 0.3f : 1.0f);
    } else if (e.defId == "withered_everheart") {
        // Swells with three heartbeats
        float pulse = 0.0f;
        for (float b : { 0.3f, 0.55f, 0.8f }) pulse += std::exp(-(((t - b) / 0.05f) * ((t - b) / 0.05f)));
        float grow = (0.7f + 0.3f * eased) * (1.0f + 0.12f * pulse);
        s.sx = s.sy = grow;
        s.alpha = clamp01((t - 0.1f) / 0.4f);
    } else {
        s.alpha = 0.25f + 0.75f * t;
    }
    return s;
}

} // namespace

void renderEnemiesAndBossFx(const std::function<void(float, std::function<void()>)>& queueDraw) {
    queueDraw(2000.0f, []() {
    for (const auto& th : g_game.everheartThorns) {
        if (!th.erupted) {
            float prog = 1.0f - std::max(0.0f, th.timerMs) / 700.0f;
            g_gfx.fillCircle(th.x, th.y, 14.0f * std::max(0.0f, std::min(1.0f, prog)), 0xff47b6, 0.18f);
            g_gfx.strokeCircle(th.x, th.y, 14.0f, 1.5f, 0xff47b6, 0.75f);
        } else {
            float fade = std::max(0.0f, th.timerMs / 450.0f);
            g_gfx.fillCircle(th.x, th.y, 14.0f, 0x4c1d95, 0.75f * fade);
            g_gfx.strokeCircle(th.x, th.y, 14.0f, 2.0f, 0xff47b6, 0.9f * fade);
        }
    }
    for (const auto& pu : g_game.everheartPulses) {
        float alpha = std::max(0.0f, 1.0f - pu.radius / std::max(1.0f, pu.maxRadius));
        g_gfx.strokeCircle(pu.x, pu.y, pu.radius, 3.0f, 0xff47b6, alpha * 0.85f);
        g_gfx.strokeCircle(pu.x, pu.y, pu.radius, 1.2f, 0xffffff, alpha * 0.7f);
    }
    });

    int eFrame = (static_cast<int>(g_game.elapsedMs / 280.0f) % 2);
    for (const auto& e : g_game.enemies) {
        if (!e.alive) continue;
        const bool nyar = e.isBoss && e.defId == "nyarlathotep";
        if (e.spawnInMs > 0.0f && !nyar) {
            queueDraw(e.y + 3.0f, [&e]() {
                float t = 1.0f - e.spawnInMs / e.spawnTotalMs;
                if (e.isBoss) { drawBossSpawnFx(e, t); return; }
                // Dark summoning circle under the feet: opens over the first 45%, holds, fades over the last 30%.
                float full = e.isElite ? 13.0f : 10.0f;
                float r = full * std::min(1.0f, t / 0.45f);
                float fade = t > 0.7f ? std::max(0.0f, (1.0f - t) / 0.3f) : 1.0f;
                if (r < 0.5f || fade <= 0.0f) return;
                float cy = e.y + 4.0f;
                g_gfx.fillEllipse(e.x, cy, r, r * 0.5f, 0x05030c, 0.85f * fade);
                g_gfx.strokeEllipse(e.x, cy, r, r * 0.5f, 1.0f, 0x8b5cf6, 0.9f * fade);
                g_gfx.strokeEllipse(e.x, cy, r * 0.6f, r * 0.3f, 1.0f, 0x6c5bb3, 0.8f * fade);
            });
        }
        queueDraw(nyar ? 3000.0f : e.y + 4.0f, [&e, eFrame]() {
        std::string key = e.isBoss ? ("boss_" + e.defId)
                                   : (e.defId == "tutorial_dummy" ? "enemy_sleepy_mushroom" : ("enemy_" + e.defId));
        float sc = e.isElite ? 1.35f : 1.0f;
        float scX = sc, scY = sc;
        float drawY = e.y;
        float cropTop = 1.0f;
        float alpha = 1.0f;
        if (e.spawnInMs > 0.0f && e.isBoss && e.defId != "nyarlathotep") {
            BossSpawnSprite bs = bossSpawnSprite(e, 1.0f - e.spawnInMs / e.spawnTotalMs);
            alpha = bs.alpha;
            scX = sc * bs.sx;
            scY = sc * bs.sy;
            cropTop = bs.cropTop;
            if (bs.sinkFrac > 0.0f) {
                Assets::TexId tid = Assets::findTexId(key.c_str());
                if (tid != Assets::TexId::COUNT) {
                    drawY += bs.sinkFrac * static_cast<float>(Assets::SPRITES[static_cast<int>(tid)].frameH) * scY;
                }
            }
        } else if (e.spawnInMs > 0.0f) {
            float t = 1.0f - e.spawnInMs / e.spawnTotalMs;
            alpha = 0.25f + 0.75f * t;
            scX = scY = sc * (0.4f + 0.6f * t);
        }
        uint32_t tint = 0xffffff;
        TintMode tm = TintMode::Multiply;
        if (e.hitFlashMs > 0.0f) { tint = 0xffffff; tm = TintMode::Fill; }
        else if (e.defId == "tutorial_dummy") tint = 0xd4a373;
        else if (e.timeFrozenMs > 0.0f) tint = 0x9bdcff;
        else if (e.hasTint) tint = e.tintRgb;
        else if (e.netTint) tint = e.netTint;
        else if (e.isElite) tint = 0xffd275;
        else if (e.slowedMs > 0.0f) tint = 0x55ff88;
        else if (e.frostSlowMs > 0.0f || e.windSlowMs > 0.0f) tint = 0x7dd3fc;

        if (e.isBoss && e.defId == "nyarlathotep") {
            drawNyarBody(e);
            return;
        }
        g_gfx.drawSpriteKey(key.c_str(), e.x, drawY, eFrame, scX, scY, 0.0f, tint, alpha, e.flipX, 0.5f, 0.5f, BlendMode::Alpha, tm, cropTop);
        });
        if (nyar) continue;
        queueDraw(5000.0f, [&e]() {

        if (e.frozenMs > 0.0f) {
            float h = e.isBoss ? 15.0f : 10.0f;
            float L = e.x - h, T = e.y - h;
            g_gfx.fillRect(L, T, h * 2.0f, h * 2.0f, 0x7dd3fc, 0.36f);
            g_gfx.strokeRect(L, T, h * 2.0f, h * 2.0f, 1.4f, 0xe0f2fe, 0.9f);
            g_gfx.drawLine(L + 2.0f, T + 2.0f, L + 6.0f, T + 2.0f, 1.0f, 0xffffff, 0.65f);
            g_gfx.drawLine(L + 2.0f, T + 2.0f, L + 2.0f, T + 6.0f, 1.0f, 0xffffff, 0.65f);
            if (e.iceHits >= 1) {
                g_gfx.drawLine(L + 2.0f, T + 2.0f, e.x + 1.0f, e.y - 1.0f, 1.4f, 0x0c4a6e, 0.9f);
                g_gfx.drawLine(e.x + 1.0f, e.y - 1.0f, e.x + h - 2.0f, e.y + h - 3.0f, 1.4f, 0x0c4a6e, 0.9f);
                g_gfx.drawLine(e.x + 1.0f, e.y - 1.0f, e.x - 2.0f, e.y + h - 2.0f, 1.4f, 0x0c4a6e, 0.9f);
                g_gfx.drawLine(L + 3.0f, T + 2.0f, e.x + 2.0f, e.y - 1.0f, 1.0f, 0xffffff, 0.85f);
            }
        }
        if (e.bubbledMs > 0.0f) {
            float br = e.isBoss ? 16.0f : 11.0f;
            g_gfx.fillCircle(e.x, e.y, br, 0x6ef3ff, 0.24f);
            g_gfx.strokeCircle(e.x, e.y, br, 1.3f, 0xa5f3fc, 0.9f);
            g_gfx.fillCircle(e.x - 3.0f, e.y - 4.0f, 2.0f, 0xffffff, 0.75f);
        }
        if (e.isBoss && e.defId == "crystal_guardian") {
            float ox[3], oy[3], oa[3];
            int n = getCrystalShieldOrbs(e, ox, oy, oa);
            for (int i = 0; i < n; ++i) {
                g_gfx.drawSprite(Assets::TexId::obj_crystal_shield, ox[i], oy[i], 0, 1.0f, 1.0f, oa[i] + PI_F * 0.5f);
            }
        }
        if (e.isBoss && e.defId == "withered_everheart" && g_game.everheartTetherMs > 0.0f) {
            g_gfx.drawLine(e.x, e.y, g_game.everheartTetherTargetX, g_game.everheartTetherTargetY, 3.0f, 0x7e22ce, 0.55f);
            g_gfx.drawLine(e.x, e.y, g_game.everheartTetherTargetX, g_game.everheartTetherTargetY, 1.5f, 0xff47b6, 0.95f);
        }
        if (e.isBoss && e.defId == "clockwork_witch") {
            if (g_game.witchLaserState == 1) {
                g_gfx.drawLine(e.x, e.y, e.x + std::cos(g_game.witchLaserAngle) * 200.0f,
                               e.y + std::sin(g_game.witchLaserAngle) * 200.0f, 1.5f, 0xffd275, 0.55f);
            } else if (g_game.witchLaserState == 2) {
                g_gfx.drawLine(e.x, e.y, g_game.witchEndX, g_game.witchEndY, 6.0f, 0xffd275, 0.35f);
                g_gfx.drawLine(e.x, e.y, g_game.witchEndX, g_game.witchEndY, 2.8f, 0xffe066, 0.9f);
                g_gfx.drawLine(e.x, e.y, g_game.witchEndX, g_game.witchEndY, 1.2f, 0xffffff, 1.0f);
            }
        }
        });
    }
}

} // namespace GameSceneMod
