#include "scenes/game_internal.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>

namespace GameSceneMod {

namespace {

constexpr float PI_F = 3.14159265f;

float dist2(float x0, float y0, float x1, float y1) {
    return std::hypot(x1 - x0, y1 - y0);
}

void dropAllHeldItems(LocalPlayerActor& actor) {
    static const float offs[3][2] = { {-14,6}, {14,6}, {0,-12} };
    int cnt = 0;
    for (int i = 0; i < 3; ++i) {
        if (!actor.state.inventory[i].valid) continue;
        InventoryItem copy = actor.state.inventory[i];
        actor.state.inventory[i] = InventoryItem{};
        char uid[48]; std::snprintf(uid, sizeof(uid), "drop_%d_%d", actor.slotIndex, g_game.projSeq++);
        spawnRoomLoot(uid, LootSpawnState::Kind::Item,
                      actor.state.x + offs[cnt % 3][0], actor.state.y + offs[cnt % 3][1],
                      copy.id, 1, copy.uses, true);
        cnt++;
    }
}

void addCircleFx(float x, float y, float r0, float r1, uint32_t col, uint32_t strokeCol, float ms) {
    TransientFx fx;
    fx.kind = TransientFx::Kind::CircleRing;
    fx.x = x; fx.y = y; fx.r0 = r0; fx.r1 = r1;
    fx.color = col; fx.color2 = strokeCol;
    fx.lifeMs = ms; fx.maxLifeMs = ms;
    g_game.fxList.push_back(fx);
}

void addLightningFx(float x0, float y0, float x1, float y1) {
    fxLightningBolt(x0, y0, x1, y1);
}

void addSlashArcFx(float x, float y, float r, float a0, float a1, uint32_t col) {
    TransientFx fx;
    fx.kind = TransientFx::Kind::SlashArc;
    fx.x = x; fx.y = y; fx.r0 = r; fx.a0 = a0; fx.a1 = a1;
    fx.color = col;
    fx.lifeMs = 140.0f; fx.maxLifeMs = 140.0f;
    g_game.fxList.push_back(fx);
}

void broadcastItemFx(const LocalPlayerActor& actor, const std::string& itemId,
                     float x, float y, bool hasTarget = false, float tx = 0.0f, float ty = 0.0f, int roll = -1) {
    if (g_net.mode == Net::Mode::Solo || !g_game.currentRoom) return;
    Net::Json ev = Net::Json::object();
    ev.set("peerId", actor.state.id);
    ev.set("gx", g_game.currentRoom->gx);
    ev.set("gy", g_game.currentRoom->gy);
    ev.set("x", x); ev.set("y", y);
    ev.set("angle", actor.state.aimAngle);
    ev.set("weaponId", itemId);
    if (hasTarget) { ev.set("tx", tx); ev.set("ty", ty); }
    if (roll >= 0) ev.set("roll", roll);
    g_net.broadcastAttack(ev);
}

// The syringe is only thrown when another living player shares the room; otherwise it heals its user
bool hasAllyInRoom(const LocalPlayerActor& actor) {
    for (const auto& lp : g_game.localPlayers) {
        if (&lp != &actor && !lp.state.downed) return true; // local co-op partners share the room
    }
    if (g_net.mode == Net::Mode::Solo || !g_game.currentRoom) return false;
    for (const auto& kv : g_game.remotePlayers) {
        const auto& al = kv.second.snap;
        if (!al.downed && al.gx == g_game.currentRoom->gx && al.gy == g_game.currentRoom->gy) return true;
    }
    return false;
}

} // namespace

// fromProjectile: an enemy projectile still hurts during an Umbral Lance charge, unlike body contact, hazards and everything else
void damagePlayer(LocalPlayerActor& actor, int rawDmg, bool fromBurn, bool fromProjectile, bool ignoreGiant) {
    if (actor.state.name == "ADMIN" || g_net.localName == "ADMIN") return;
    const bool chargeBlocks = actor.dodgeMs > 0.0f && !(fromProjectile && actor.lanceChargeMs > 0.0f);
    if (actor.invulnMs > 0.0f || g_game.roomEntryGraceMs > 0.0f || chargeBlocks || actor.state.downed) return;
    if (!fromBurn && !ignoreGiant && StatusEffects::has(actor.state.statusEffects, StatusEffectId::Giant)) return;

    int coreIdx = Inventory::hasArtifact(actor.state.inventory, "everheart_core");
    if (coreIdx != -1) {
        Inventory::consumeUse(actor.state.inventory, coreIdx, 1);
        actor.state.hp = std::min(actor.state.maxHp, actor.state.hp + 2);
        actor.invulnMs = 800.0f;
        g_audio.playSfx(SfxId::Heal);
        spawnParticles(actor.state.x, actor.state.y, 0xff47b6, 10);
        showToast("Everheart Core blocked & healed!", 0xff47b6);
        return;
    }

    int glassIdx = Inventory::hasArtifact(actor.state.inventory, "glass_heart");
    if (glassIdx != -1) {
        Inventory::consumeUse(actor.state.inventory, glassIdx, 1);
        actor.invulnMs = 700.0f;
        g_audio.playSfx(SfxId::BreakItem);
        showToast("Glass Heart absorbed the hit!", 0xa5f3fc);
        return;
    }

    int dmg = rawDmg;
    if (StatusEffects::has(actor.state.statusEffects, StatusEffectId::Fragile)) dmg += 1;
    if (actor.state.shield > 0) {
        int absorbed = std::min(actor.state.shield, dmg);
        actor.state.shield -= absorbed;
        dmg -= absorbed;
    }
    actor.state.hp = std::max(0, actor.state.hp - dmg);
    actor.invulnMs = 750.0f;
    actor.hitFlashMs = 120.0f;
    g_audio.playSfx(actor.state.paletteId == "chicken_man" ? SfxId::Squeak : SfxId::PlayerHurt);
    triggerCameraShake(130.0f, 1.8f);

    if (actor.state.hp > 0) return;

    // On zero HP
    if (g_game.isTutorial) {
        actor.state.hp = actor.state.maxHp;
        actor.state.stamina = actor.state.maxStamina;
        actor.state.statusEffects.erase(
            std::remove_if(actor.state.statusEffects.begin(), actor.state.statusEffects.end(),
                           [](const ActiveStatusEffect& e) { return !e.isPositive; }),
            actor.state.statusEffects.end()
        );
        actor.invulnMs = 1800.0f;
        actor.state.x = g_game.currentRoom->connections.west ? 32.0f : 88.0f;
        actor.state.y = (g_game.currentRoom->connections.south && !g_game.currentRoom->connections.west) ? 142.0f : 88.0f;
        g_audio.playSfx(SfxId::Heal);
        spawnParticles(actor.state.x, actor.state.y, 0x66ffd9, 10);
        showToast("Respawned in room! Full HP restored.", 0x66ffd9);
        return;
    }

    int totemIdx = -1;
    for (int i = 0; i < 3; ++i) {
        if (actor.state.inventory[i].valid &&
            (actor.state.inventory[i].id == "revive_totem" || actor.state.inventory[i].id == "necromancy_altar")) {
            totemIdx = i; break;
        }
    }
    if (totemIdx != -1) {
        std::string nm = actor.state.inventory[totemIdx].name;
        Inventory::consumeUse(actor.state.inventory, totemIdx, 1);
        actor.state.hp = 6;
        actor.invulnMs = 1500.0f;
        g_audio.playSfx(SfxId::Heal);
        showToast(nm + " saved you!", 0xffe066);
        return;
    }

    if (g_localCoopActive) {
        actor.state.downed = true;
        actor.state.downedTimerMs = 20000.0f;
        bool anyAlive = false;
        for (const auto& lp : g_game.localPlayers) if (!lp.state.downed) anyAlive = true;
        if (!anyAlive) triggerGameOver(false);
        else {
            dropAllHeldItems(actor);
            showToast(actor.state.name + " is down!", 0xff5d8f);
        }
        return;
    }

    if (g_net.mode == Net::Mode::Solo) {
        triggerGameOver(false);
        return;
    }

    // A downed player stops being the room authority, so leaving to spectate would no longer save the room
    if (isRoomAuthority()) saveRoomEnemies();
    actor.state.downed = true;
    actor.state.downedTimerMs = 20000.0f;
    if (!anyTeammateStanding()) {
        Net::Json ev = Net::Json::object();
        ev.set("peerId", actor.state.id);
        ev.set("gx", g_game.currentRoom->gx); ev.set("gy", g_game.currentRoom->gy);
        ev.set("kind", "game_over");
        g_net.broadcastInteract(ev);
        triggerGameOver(false);
        return;
    }
    dropAllHeldItems(actor);
    showToast("You are downed! Wait for a revive!", 0xff5d8f);
}

void openSecretWallAt(float x, float y) {
    if (g_game.currentRoom && !g_game.currentRoom->secretRevealed && !g_game.currentRoom->anvilWall) {
        const auto& conn = g_game.currentRoom->connections;
        if ((conn.secretNorth && y < 44.0f) || (conn.secretSouth && y > 132.0f) ||
            (conn.secretWest && x < 44.0f) || (conn.secretEast && x > 132.0f)) {
            g_game.currentRoom->secretRevealed = true;
            g_audio.playSfx(SfxId::Unlock);
            showToast("Secret passage opened!", 0xffe066);
            auto& ps = g_game.curPlayer();
            loadRoom(g_game.currentRoom->gx, g_game.currentRoom->gy, ps.x, ps.y);
        }
    }
}

// Shared blast for the Star Bomb and the Decoy Plush. A Decoy Plush blast passes opensSecretWalls = false,
// so it damages enemies and crates but never opens a cracked secret wall.
void triggerStarBomb(float x, float y, bool visualOnly, bool opensSecretWalls) {
    g_audio.playSfx(SfxId::Explosion);
    triggerCameraShake(180.0f, phaserShake(0.014f));
    fxStarBombBlast(x, y);
    if (visualOnly) return;

    for (auto& e : g_game.enemies) {
        if (e.alive && dist2(x, y, e.x, e.y) <= 68.0f) damageEnemy(e, 10.0f);
    }
    for (auto& c : g_game.crates) {
        if (c.alive && dist2(x, y, c.x, c.y) <= 68.0f) smashCrate(c);
    }
    if (opensSecretWalls && g_game.currentRoom && !g_game.currentRoom->secretRevealed && !g_game.currentRoom->anvilWall) {
        const auto& conn = g_game.currentRoom->connections;
        if ((conn.secretNorth && y < 44.0f) || (conn.secretSouth && y > 132.0f) ||
            (conn.secretWest && x < 44.0f) || (conn.secretEast && x > 132.0f)) {
            g_game.currentRoom->secretRevealed = true;
            g_audio.playSfx(SfxId::Unlock);
            showToast("Secret passage opened!", 0xffe066);
            auto& ps = g_game.curPlayer();
            loadRoom(g_game.currentRoom->gx, g_game.currentRoom->gy, ps.x, ps.y);
        }
    }
}

void createPlayerProjectile(
    float x, float y, float angle, float speed, float damage, uint32_t color,
    bool homing, bool boomerang, int bouncesLeft, bool slows, bool bubbles,
    const std::string& ownerId, bool burns, bool cometBoost,
    float customLifeMs, bool slimeSplatter, bool healsAlly, int healAmount, bool freezes
) {
    ActiveProjectile pr;
    char uid[40]; std::snprintf(uid, sizeof(uid), "p_%d_%d", static_cast<int>(g_game.projSeq), g_game.projSeq);
    g_game.projSeq++;
    pr.uid = uid;
    pr.fromPlayer = true;
    pr.ownerId = ownerId;
    pr.x = x; pr.y = y;
    pr.startX = x; pr.startY = y;
    pr.vx = std::cos(angle) * speed;
    pr.vy = std::sin(angle) * speed;
    pr.damage = damage;
    pr.color = color;
    pr.lifeMs = (customLifeMs > 0.0f) ? customLifeMs : (boomerang ? 1200.0f : 1600.0f);
    pr.homing = homing;
    pr.boomerang = boomerang;
    pr.bouncesLeft = bouncesLeft;
    pr.slows = slows;
    pr.bubbles = bubbles;
    pr.burns = burns;
    pr.cometBoost = cometBoost;
    pr.slimeSplatter = slimeSplatter;
    pr.healsAlly = healsAlly;
    pr.healAmount = healAmount;
    pr.freezes = freezes;
    pr.textureKey = boomerang ? "item_dream_reaper" : (healsAlly ? "item_syringe" : "proj_orb");
    pr.rotateToVelocity = healsAlly;
    pr.rotation = healsAlly ? angle : 0.0f;
    pr.scale = healsAlly ? 0.9f : 1.0f;
    pr.fromRemoteEvent = (ownerId != g_game.localPlayers[0].state.id && !g_localCoopActive);
    g_game.projectiles.push_back(pr);
}

void createEnemyProjectile(
    float x, float y, float angle, float speed, int damage, uint32_t color,
    bool burns, const std::string& shooterUid,
    const std::string& texKey, float scale, float lifeMs,
    int bouncesLeft, bool homing, float spinSpeed,
    bool rotateToVel, float wobbleAmp, float wobbleFreq,
    float accel, float curveRate, bool sporeBurst,
    bool slimeSplatter, bool hasInflict,
    StatusEffectId inflict, float inflictMs
) {
    ActiveProjectile pr;
    char uid[32]; std::snprintf(uid, sizeof(uid), "ep_%d", g_game.projSeq++);
    pr.uid = uid;
    pr.fromPlayer = false;
    pr.ownerId = "enemy";
    pr.shooterUid = shooterUid;
    pr.x = x; pr.y = y;
    pr.vx = std::cos(angle) * speed;
    pr.vy = std::sin(angle) * speed;
    pr.damage = static_cast<float>(damage);
    pr.color = color;
    pr.burns = burns;
    pr.textureKey = texKey;
    pr.scale = scale;
    pr.lifeMs = lifeMs;
    pr.bouncesLeft = bouncesLeft;
    pr.homing = homing;
    pr.spinSpeed = spinSpeed;
    pr.rotateToVelocity = rotateToVel;
    pr.rotation = rotateToVel ? angle : 0.0f;
    pr.wobbleAmp = wobbleAmp;
    pr.wobbleFreq = wobbleFreq;
    pr.accel = accel;
    pr.curveRate = curveRate;
    pr.sporeBurst = sporeBurst;
    pr.slimeSplatter = slimeSplatter;
    pr.hasInflictEffect = hasInflict;
    pr.inflictEffect = inflict;
    pr.inflictDurationMs = inflictMs;
    g_audio.playSfx(SfxId::EnemyShoot);
    g_game.projectiles.push_back(pr);
}

namespace {

LocalPlayerActor* actorById(const std::string& id) {
    for (auto& lp : g_game.localPlayers) if (lp.state.id == id) return &lp;
    return nullptr;
}

void spawnCloudbreakerPulse(float originX, float originY, float angle, bool isLocal, bool alreadyConsumed, const std::string& ownerId) {
    const float c = std::cos(angle), s = std::sin(angle);
    auto consumed = std::make_shared<bool>(alreadyConsumed);
    auto hitUids = std::make_shared<std::set<std::string>>();
    triggerCameraShake(110.0f, phaserShake(0.006f));
    g_audio.playSfx(SfxId::FloorSlam);
    for (int step = 1; step <= 9; ++step) {
        float px = originX + c * (step * 16.0f), py = originY + s * (step * 16.0f);
        if (px < 17.0f || px > g_game.roomWidthPx - 17.0f || py < 17.0f || py > g_game.roomHeightPx - 17.0f) break;
        if (isWallSolid(px, py)) break;
        fxDelay((step - 1) * 28.0f, [=]() {
            if (g_game.localPlayers.empty() || !g_game.currentRoom) return;
            fxCloudbreakerTremor(px, py, angle, step);
            spawnParticles(px, py, (step % 2 == 0) ? 0xb8a1ff : 0x94a3b8, 2);
            if (!isLocal) return;
            bool hitPulse = false;
            for (auto& e : g_game.enemies) {
                if (!e.alive || hitUids->count(e.uid)) continue;
                if (dist2(px, py, e.x, e.y) <= (e.isBoss ? 18.0f : 15.0f)) {
                    hitUids->insert(e.uid);
                    damageEnemy(e, 2.0f);
                    hitPulse = true;
                }
            }
            if (hitNyarlathotepArm(px, py, 15.0f, 2.0f)) hitPulse = true;
            if (hitPulse && !*consumed) {
                if (auto* a = actorById(ownerId)) {
                    const auto& it = a->state.inventory[a->state.activeSlot];
                    if (it.valid && it.id == "cloudbreaker") {
                        *consumed = true;
                        if (Inventory::consumeUse(a->state.inventory, a->state.activeSlot, 1)) {
                            g_audio.playSfx(SfxId::BreakItem);
                            showToast("Cloudbreaker broke!", 0xffe066);
                        }
                    }
                }
            }
        });
    }
}

void echoKnockback(float ox, float oy, float angle) {
    const float half = PI_F / 8.0f, maxR = 88.0f;
    float minX = (g_game.isTestRoom) ? 21 * 16 + 8 : 22.0f;
    float maxX = std::max(minX, g_game.roomWidthPx - 22.0f);
    float maxY = std::max(22.0f, g_game.roomHeightPx - 22.0f);
    for (auto& e : g_game.enemies) {
        if (!e.alive || e.isBoss) continue;
        float d = dist2(ox, oy, e.x, e.y);
        if (d > maxR) continue;
        float ea = std::atan2(e.y - oy, e.x - ox);
        float diff = std::fabs(std::atan2(std::sin(ea - angle), std::cos(ea - angle)));
        if (diff <= half) {
            float pa = d < 4.0f ? angle : ea;
            e.x = std::max(minX, std::min(maxX, e.x + std::cos(pa) * 11.0f));
            e.y = std::max(22.0f, std::min(maxY, e.y + std::sin(pa) * 11.0f));
            spawnParticles(e.x, e.y, 0xc084fc, 3);
        }
    }
}

void spawnMeleeAttack(float x, float y, float angle, const std::string& weaponId, const std::string& ownerId,
                      bool isLocal) {
    const auto* w = Data::findWeapon(weaponId);
    float dmg = w ? w->damage : 1.0f;
    float range = w ? w->range : 26.0f;
    bool isHeavy = w && (w->style == WeaponStyle::HeavySlam || w->style == WeaponStyle::HeavySword);
    bool cutsProj = w && (w->style == WeaponStyle::HeavySword);
    bool isSpin = w && (w->style == WeaponStyle::SpinFlail);
    bool isWhip = w && (w->style == WeaponStyle::WhipPull);
    bool isEcho = w && (w->style == WeaponStyle::EchoBlade);
    bool isShadowFork = weaponId == "shadow_fork", isSunRapier = weaponId == "sun_rapier", isCrystalGlaive = weaponId == "crystal_glaive";
    bool isPierce = isShadowFork || isSunRapier || isCrystalGlaive;
    const std::string visOwner = isLocal ? ownerId : std::string();

    if (isWhip) g_audio.playSfx(SfxId::Whip);
    else if (isPierce || isEcho) g_audio.playSfx(SfxId::Stab);
    else if (w && w->style == WeaponStyle::LightningHorn) g_audio.playSfx(SfxId::Lightning);
    else if (w && (w->style == WeaponStyle::HeavySlam || w->style == WeaponStyle::HoneySlam)) g_audio.playSfx(SfxId::HeavySlam);
    else g_audio.playSfx(SfxId::Slash);

    float sx = isSpin ? x : (x + std::cos(angle) * 16.0f);
    float sy = isSpin ? y : (y + std::sin(angle) * 16.0f);
    float forkReach = range;
    if (isPierce) {
        for (float d = 8.0f; d <= range; d += 4.0f) {
            float px = x + std::cos(angle) * d, py = y + std::sin(angle) * d;
            if (px < 17.0f || px > g_game.roomWidthPx - 17.0f || py < 17.0f || py > g_game.roomHeightPx - 17.0f ||
                isWallSolid(px, py)) { forkReach = d; break; }
        }
        float thrust = std::min(forkReach, (isSunRapier || isCrystalGlaive) ? 28.0f : 36.0f);
        const char* tex = isSunRapier ? "item_sun_rapier" : isCrystalGlaive ? "item_crystal_glaive" : "item_shadow_fork";
        float rot = (isSunRapier || isCrystalGlaive) ? PI_F / 4.0f : PI_F / 2.0f;
        uint32_t sc = isSunRapier ? 0xffe066 : isCrystalGlaive ? 0x70f8ff : 0x8b5cf6;
        uint32_t core = (isSunRapier || isCrystalGlaive) ? 0xffffff : 0xe9d5ff;
        fxPierceThrust(x, y, angle, forkReach, thrust, tex, rot, 1.15f, sc, core, 3.0f, 1.2f, 180.0f, 85.0f, 105.0f);
    } else if (weaponId == "crescent_katana") {
        fxCrescentSwipe(visOwner, x, y, angle, "item_crescent_katana", 0xc084fc, 0xffffff);
    } else if (weaponId == "vine_scythe") {
        fxCrescentSwipe(visOwner, x, y, angle, "fx_vine_scythe", 0x9ef01a, 0xd9f99d);
    } else if (weaponId == "frost_fang") {
        fxCrescentSwipe(visOwner, x, y, angle, "item_frost_fang", 0x70f8ff, 0xe0f2fe);
    } else if (weaponId == "obsidian_axe") {
        fxObsidianSlam(visOwner, x, y, angle);
    } else if (weaponId == "astral_greatsword") {
        fxCrescentSwipe(visOwner, x, y, angle, "item_astral_greatsword", 0xffe066, 0x6ef3ff);
    } else if (!isWhip) {
        fxSlashCircle(sx, sy, isSpin ? range * 0.75f : isHeavy ? 20.0f : 13.0f, w ? w->color : 0xffffff, 0.5f, 1.35f,
                      cutsProj ? 220.0f : 150.0f);
    }

    if (cutsProj) {
        for (auto& pr : g_game.projectiles) {
            if (pr.alive && !pr.fromPlayer && dist2(sx, sy, pr.x, pr.y) <= range) {
                if (weaponId == "astral_greatsword") {
                    float spd = std::hypot(pr.vx, pr.vy);
                    if (spd > 1.0f) { pr.vx *= -1.2f; pr.vy *= -1.2f; }
                    else { pr.vx = std::cos(angle) * 160.0f; pr.vy = std::sin(angle) * 160.0f; }
                    pr.lifeMs = std::max(pr.lifeMs, 1400.0f);
                    pr.color = 0x6ef3ff;
                    spawnParticles(pr.x, pr.y, 0x6ef3ff, 4);
                } else {
                    spawnParticles(pr.x, pr.y, 0xffd275, 4);
                    pr.alive = false;
                }
            }
        }
    }

    if (!isLocal) {
        if (weaponId == "cloudbreaker") spawnCloudbreakerPulse(x, y, angle, false, true, ownerId);
        else if (isEcho) fxEchoWave(x, y, angle);
        else if (isWhip) fxThornWhip("", x, y, angle, range);
        return;
    }

    bool hitAny = false;
    ActiveEnemy* firstHornHit = nullptr;
    const bool isHorn = w && w->style == WeaponStyle::LightningHorn;
    for (auto& e : g_game.enemies) {
        if (!e.alive) continue;
        bool hit;
        if (isPierce) {
            float dx = e.x - x, dy = e.y - y;
            float along = dx * std::cos(angle) + dy * std::sin(angle);
            float perp = std::fabs(-std::sin(angle) * dx + std::cos(angle) * dy);
            float pad = e.isBoss ? 14.0f : 9.0f;
            hit = along >= -4.0f && along <= forkReach + pad && perp <= (e.isBoss ? 16.0f : 11.0f);
        } else {
            hit = dist2(sx, sy, e.x, e.y) <= range;
        }
        if (!hit) continue;
        if (isHorn) {
            if (!firstHornHit) firstHornHit = &e;
            hitAny = true;
            continue;
        }
        if (w && (w->style == WeaponStyle::FrostBlade || w->style == WeaponStyle::HoneySlam)) e.slowedMs = 3000.0f;
        if (w && w->style == WeaponStyle::VenomBlade) { e.burningMs = 3000.0f; e.burnTickMs = 0.0f; }
        if (isWhip && !e.isBoss) {
            spawnParticles(e.x, e.y, 0x34d399, 4);
            float pullA = std::atan2(y - e.y, x - e.x);
            float pd = std::min(20.0f, std::max(0.0f, dist2(e.x, e.y, x, y) - 18.0f));
            float minX = g_game.isTestRoom ? 21 * 16 + 8 : 22.0f;
            float tx = std::max(minX, std::min(std::max(minX, g_game.roomWidthPx - 22.0f), e.x + std::cos(pullA) * pd));
            float ty = std::max(22.0f, std::min(std::max(22.0f, g_game.roomHeightPx - 22.0f), e.y + std::sin(pullA) * pd));
            if (pd > 0.0f) {
                std::string uid = e.uid;
                float fx0 = e.x, fy0 = e.y;
                fxSpawn(75.0f, 125.0f, 1, [=](float t) {
                    float p = easeQuadOut(fxProg(t, 0.0f, 125.0f));
                    for (auto& en : g_game.enemies) {
                        if (en.alive && en.uid == uid) { en.x = fxLerp(fx0, tx, p); en.y = fxLerp(fy0, ty, p); break; }
                    }
                });
            }
        }
        if (isPierce) spawnParticles(e.x, e.y, isSunRapier ? 0xffe066 : isCrystalGlaive ? 0x70f8ff : 0x8b5cf6, 4);
        if (e.bubbledMs > 0.0f) { e.bubbledMs = 0.0f; g_audio.playSfx(SfxId::BubblePop); spawnParticles(e.x, e.y, 0xa5f3fc, 5); }
        if (e.frozenMs > 0.0f) {
            e.iceHits++;
            if (e.iceHits >= 2) { e.frozenMs = 0.0f; spawnParticles(e.x, e.y, 0xbae6fd, 8); }
            else spawnParticles(e.x, e.y, 0xbae6fd, 5);
        }
        damageEnemy(e, dmg, isHeavy || isShadowFork, angle);
        hitAny = true;
    }
    if (hitNyarlathotepArm(sx, sy, range, dmg)) hitAny = true;

    if (isHorn) {
        bool meleeHit = firstHornHit != nullptr;
        if (!firstHornHit) {
            float bestD = 999999.0f;
            for (auto& cand : g_game.enemies) {
                if (!cand.alive) continue;
                float d = dist2(x, y, cand.x, cand.y);
                if (d < bestD) { bestD = d; firstHornHit = &cand; }
            }
            if (firstHornHit) { hitAny = true; fxLightningBolt(x, y, firstHornHit->x, firstHornHit->y); }
        }
        if (firstHornHit) {
            std::set<std::string> chained;
            ActiveEnemy* cur = firstHornHit;
            while (cur) {
                chained.insert(cur->uid);
                float cx = cur->x, cy = cur->y;
                spawnParticles(cx, cy, 0x6ef3ff, 6);
                bool isMeleeHit = (cur == firstHornHit) && meleeHit;
                damageEnemy(*cur, isMeleeHit ? dmg : 5.0f, isMeleeHit, angle);
                ActiveEnemy* nxt = nullptr;
                float bd = 999999.0f;
                for (auto& cand : g_game.enemies) {
                    if (!cand.alive || chained.count(cand.uid)) continue;
                    float d = dist2(cx, cy, cand.x, cand.y);
                    if (d < bd) { bd = d; nxt = &cand; }
                }
                if (nxt) fxLightningBolt(cx, cy, nxt->x, nxt->y);
                cur = nxt;
            }
            triggerCameraShake(100.0f, phaserShake(0.008f));
        }
    }
    if (hitAny && w) {
        if (auto* a = actorById(ownerId)) {
            if (Inventory::consumeUse(a->state.inventory, a->state.activeSlot, 1)) {
                g_audio.playSfx(SfxId::BreakItem);
                showToast(std::string(w->name) + " broke!", 0xffe066);
            }
        }
    }
    if (weaponId == "cloudbreaker") spawnCloudbreakerPulse(x, y, angle, true, hitAny, ownerId);
    if (isWhip) fxThornWhip(ownerId, x, y, angle, range);
    if (isEcho) {
        fxEchoWave(x, y, angle);
        echoKnockback(x, y, angle);
        fxDelay(220.0f, [=]() {
            auto* a = actorById(ownerId);
            if (!a || a->state.downed || g_game.localPlayers.empty()) return;
            float ex = a->state.x + std::cos(angle) * 16.0f, ey = a->state.y + std::sin(angle) * 16.0f;
            fxSlashCircle(ex, ey, 13.0f, 0xc084fc, 0.45f, 1.3f, 140.0f);
            for (auto& e : g_game.enemies) {
                if (e.alive && dist2(ex, ey, e.x, e.y) <= range) damageEnemy(e, dmg);
            }
        });
    }
    for (auto& cr : g_game.crates) {
        if (cr.alive && dist2(sx, sy, cr.x, cr.y) <= range) smashCrate(cr);
    }
}

} // namespace

void spawnWeaponAttack(float x, float y, float angle, const std::string& weaponId, const std::string& ownerId, bool isLocal) {
    if (weaponId == "syringe_shot") {
        g_audio.playSfx(SfxId::Shoot);
        createPlayerProjectile(x, y, angle, 240.0f, 0.0f, 0x66ffd9, false, false, 0, false, false, ownerId,
                               false, false, 1400.0f, false, true, 3);
        return;
    }

    const auto* w = Data::findWeapon(weaponId);
    if (w && w->style == WeaponStyle::LanceCharge) {
        // Another player's lance charge is shown for its 240ms at their synced position; the damage is applied on their own game
        if (!isLocal) {
            g_game.remoteLances[ownerId] = { 240.0f, angle, {} };
            g_audio.playSfx(SfxId::Stab);
            g_audio.playSfx(SfxId::Dodge);
            spawnParticles(x, y, 0xc4a1ff, 8);
        }
        return;
    }
    if (!isLocal && w && (w->style == WeaponStyle::Flamethrower || w->style == WeaponStyle::BeamPrism)) {
        bool prism = (w->style == WeaponStyle::BeamPrism);
        float step = prism ? 3.0f : 4.0f, reach = w->range;
        for (float d = 8.0f; d <= w->range; d += step) {
            float px = x + std::cos(angle) * d, py = y + std::sin(angle) * d;
            if (px < 17.0f || px > g_game.roomWidthPx - 17.0f || py < 17.0f || py > g_game.roomHeightPx - 17.0f ||
                isWallSolid(px, py)) { reach = d; break; }
        }
        if (prism) { // drawn every frame for as long as their attacks keep arriving
            auto it = g_game.remotePlayers.find(ownerId);
            if (it != g_game.remotePlayers.end()) {
                it->second.beamMs = 300.0f;
                it->second.beamAngle = angle;
                it->second.beamRange = w->range;
            }
            spawnFireParticles(x + std::cos(angle) * reach, y + std::sin(angle) * reach, 1);
        } else {
            fxHeldWeaponPulse(x, y, angle, reach);
        }
        return;
    }

    bool isMelee = (weaponId == "unarmed") || (w && Data::isMeleeStyle(w->style));
    if (isMelee) {
        spawnMeleeAttack(x, y, angle, weaponId, ownerId, isLocal);
        return;
    }

    if (!w) return;
    if (weaponId == "starstring_bow" || weaponId == "eclipse_bow" || w->style == WeaponStyle::CometShot) g_audio.playSfx(SfxId::BowDraw);
    else if (weaponId == "thunder_rod" || weaponId == "spark_wand") g_audio.playSfx(SfxId::Lightning);
    else if (w->style == WeaponStyle::NecromancyStaff) g_audio.playSfx(SfxId::Necromancy);
    else if (weaponId == "slime_launcher") g_audio.playSfx(SfxId::SlimeJump);
    else if (w->style == WeaponStyle::BounceSpore) g_audio.playSfx(SfxId::SporePoof);
    else if (w->style != WeaponStyle::Flamethrower) g_audio.playSfx(SfxId::MagicShoot);

    float spdMult = ((g_game.floor.modifier == LevelModifierId::WildMagic) ? 1.2f : 1.0f) *
                    StatusEffects::getProjectileSpeedMultiplier(g_game.curPlayer().statusEffects);
    float spd = w->projectileSpeed * spdMult;

    if (weaponId == "frost_needle") {
        float cosA = std::cos(angle), sinA = std::sin(angle);
        float reach = 32.0f;
        for (float d = 8.0f; d <= 32.0f; d += 4.0f) {
            float px = x + cosA * d, py = y + sinA * d;
            if (px < 17.0f || px > g_game.roomWidthPx - 17.0f || py < 17.0f || py > g_game.roomHeightPx - 17.0f ||
                isWallSolid(px, py)) { reach = d; break; }
        }
        g_audio.playSfx(SfxId::Stab);
        float thrust = std::min(reach, 20.0f);
        fxPierceThrust(x, y, angle, reach, thrust, "item_frost_needle", PI_F / 4.0f, 1.1f, 0x9bf6ff, 0xffffff, 2.5f, 1.0f,
                       165.0f, 80.0f, 100.0f);
        if (isLocal) {
            for (auto& e : g_game.enemies) {
                if (!e.alive) continue;
                float dx = e.x - x, dy = e.y - y;
                float along = dx * cosA + dy * sinA;
                float perp = std::fabs(-sinA * dx + cosA * dy);
                float pad = e.isBoss ? 14.0f : 9.0f;
                if (along >= -4.0f && along <= reach + pad && perp <= (e.isBoss ? 15.0f : 10.0f)) {
                    if (e.bubbledMs > 0.0f) { e.bubbledMs = 0.0f; g_audio.playSfx(SfxId::BubblePop); spawnParticles(e.x, e.y, 0xa5f3fc, 5); }
                    if (e.frozenMs > 0.0f) {
                        e.iceHits++;
                        if (e.iceHits >= 2) { e.frozenMs = 0.0f; spawnParticles(e.x, e.y, 0xbae6fd, 8); }
                        else spawnParticles(e.x, e.y, 0xbae6fd, 5);
                    }
                    spawnParticles(e.x, e.y, 0x9bf6ff, 4);
                    damageEnemy(e, w->damage);
                }
            }
            hitNyarlathotepArm(x + cosA * std::min(reach, 22.0f), y + sinA * std::min(reach, 22.0f), 22.0f, w->damage);
        }
        float tipX = x + cosA * std::max(8.0f, thrust - 2.0f), tipY = y + sinA * std::max(8.0f, thrust - 2.0f);
        float dmgV = w->damage;
        fxDelay(55.0f, [=]() {
            if (g_game.localPlayers.empty() || !g_game.currentRoom) return;
            g_audio.playSfx(SfxId::MagicShoot);
            spawnParticles(tipX, tipY, 0xe0f2fe, 3);
            createPlayerProjectile(tipX, tipY, angle, spd, dmgV, 0xe0f2fe, false, false, 0, false, false, ownerId,
                                   false, false, 1600.0f, false, false, 3, true);
        });
        return;
    }

    if (weaponId == "thunder_rod") {
        float ex = x + std::cos(angle) * w->range, ey = y + std::sin(angle) * w->range;
        float cosA = std::cos(angle), sinA = std::sin(angle);
        float len = w->range;
        for (float d = 8.0f; d <= w->range; d += 4.0f) {
            float px = x + cosA * d, py = y + sinA * d;
            if (isWallSolid(px, py)) { ex = px; ey = py; len = d; break; }
        }
        addLightningFx(x, y, ex, ey);
        spawnParticles(ex, ey, 0x6ef3ff, 5);
        if (isLocal) {
            for (auto& e : g_game.enemies) {
                if (!e.alive) continue;
                float dx = e.x - x, dy = e.y - y;
                float along = dx * cosA + dy * sinA;
                float perp = std::fabs(-sinA * dx + cosA * dy);
                if (along >= 0.0f && along <= len + (e.isBoss ? 14.0f : 9.0f) && perp <= (e.isBoss ? 22.0f : 16.0f)) {
                    spawnParticles(e.x, e.y, 0x6ef3ff, 5);
                    damageEnemy(e, w->damage);
                }
            }
        }
        return;
    }

    if (w->style == WeaponStyle::PrismBounce) {
        g_game.prismBeams.push_back({ ownerId, isLocal, x, y, angle, w->range, w->damage, 500.0f, 250.0f, 0.0f, {} });
        return;
    }

    if (w->style == WeaponStyle::FanSpread) {
        std::vector<float> offs = (weaponId == "spark_wand")
            ? std::vector<float>{ -PI_F/12, -PI_F/24, 0, PI_F/24, PI_F/12 }
            : std::vector<float>{ -0.24f, 0.0f, 0.24f };
        for (float o : offs) {
            createPlayerProjectile(x, y, angle + o, spd, w->damage, w->color, false, false, 0, false, false, ownerId);
            if (!g_game.projectiles.empty()) {
                auto& pr = g_game.projectiles.back();
                if (weaponId == "spark_wand") { pr.textureKey = "particle_spark"; pr.color = 0xfef08a; pr.scale = 1.15f; }
                else if (weaponId == "eclipse_bow") { pr.textureKey = "proj_arrow"; pr.rotateToVelocity = true; pr.rotation = angle + o; }
            }
        }
        return;
    }

    if (w->style == WeaponStyle::NecromancyStaff) {
        if (!isLocal) { spawnParticles(x, y, 0xc084fc, 8); return; }
        auto& actor = g_game.curActor();
        std::string sid = actor.state.inventory[actor.state.activeSlot].instanceId;
        g_game.skeletons.erase(std::remove_if(g_game.skeletons.begin(), g_game.skeletons.end(),
                                              [](const ActiveSkeleton& s) { return !s.alive; }), g_game.skeletons.end());
        bool used[4] = {};
        for (const auto& s : g_game.skeletons) if (s.staffInstanceId == sid && s.formationIndex >= 0 && s.formationIndex < 4) used[s.formationIndex] = true;
        int spawned = 0;
        static const float so[4][2] = { {-16,-12},{16,-12},{-16,12},{16,12} };
        for (int idx = 0; idx < 4; ++idx) {
            if (used[idx]) continue;
            float sx = std::max(24.0f, std::min(static_cast<float>(g_game.roomWidthPx - 24), x + so[idx][0]));
            float sy = std::max(24.0f, std::min(static_cast<float>(g_game.roomHeightPx - 24), y + so[idx][1]));
            char suid[32]; std::snprintf(suid, sizeof(suid), "sk_%d", g_game.projSeq++);
            g_game.skeletons.push_back({ suid, sid, actor.state.id, sx, sy, 10.0f, 10.0f, 0.0f, 0.0f, idx, false, true });
            spawnParticles(sx, sy, 0xc084fc, 5);
            spawned++;
        }
        if (spawned == 0) { showToast("All 4 skeletons are already active!", 0xc084fc); return; }
        g_audio.playSfx(SfxId::Heal);
        showToast("Raised skeletons!", 0xc084fc);
        if (Inventory::consumeUse(actor.state.inventory, actor.state.activeSlot, 1)) {
            g_audio.playSfx(SfxId::BreakItem);
            showToast(std::string(w->name) + " broke!", 0xffe066);
        }
        return;
    }

    int bounces = (w->style == WeaponStyle::BounceSpore && weaponId != "mushroom_staff") ? 2
                : (weaponId == "lunar_chakram") ? 2
                : (w->style == WeaponStyle::Boomerang) ? 4 : 0;
    createPlayerProjectile(x, y, angle, spd, w->damage, w->color,
                           w->style == WeaponStyle::HomingStaff, w->style == WeaponStyle::Boomerang,
                           bounces, w->style == WeaponStyle::FrostNeedle, w->style == WeaponStyle::Bubble,
                           ownerId, w->style == WeaponStyle::Fireball, w->style == WeaponStyle::CometShot,
                           1600.0f, weaponId == "slime_launcher");
    if (!g_game.projectiles.empty()) {
        auto& pr = g_game.projectiles.back();
        if (weaponId == "mushroom_staff") pr.splitSpore = true;
        else if (weaponId == "star_cannon") { pr.starShatter = true; pr.textureKey = "proj_star"; pr.scale = 1.15f; }
        else if (weaponId == "aurora_harp") {
            static const uint32_t noteCols[4] = { 0x66ffd9, 0x6ef3ff, 0xc084fc, 0xf49ac1 };
            int ni = std::rand() % 4;
            pr.isMusicNote = true;
            pr.floatPhase = static_cast<float>(std::rand() % 628) * 0.01f;
            pr.textureKey = "proj_note_" + std::to_string(ni);
            pr.color = noteCols[ni];
        }
        else if (weaponId == "void_orb") pr.voidRift = true;
        else if (weaponId == "lunar_chakram") { pr.lunarDisc = true; pr.textureKey = "proj_lunar_chakram"; }
        else if (weaponId == "celestial_scepter") pr.shockBlast = true;
        else if (weaponId == "starstring_bow") { pr.textureKey = "proj_arrow"; pr.rotateToVelocity = true; pr.rotation = angle; }
    }
}

void useConsumable(LocalPlayerActor& actor, int slotIdx) {
    const auto& item = actor.state.inventory[slotIdx];
    if (!item.valid || item.category != ItemCategory::Consumable) return;
    const std::string id = item.id;
    float modMult = (g_game.floor.modifier == LevelModifierId::LunarBloom) ? 1.5f : 1.0f;

    if (id == "heartdew_potion") {
        int heal = static_cast<int>(std::round(4.0f * modMult));
        actor.state.hp = std::min(actor.state.maxHp, actor.state.hp + heal);
        g_game.healedAtAll = true;
        g_audio.playSfx(SfxId::Heal);
        spawnParticles(actor.state.x, actor.state.y, 0xff5d8f, 8);
        broadcastItemFx(actor, id, actor.state.x, actor.state.y);
        showToast("+" + std::to_string(heal) + " HP!", 0xff5d8f);
    } else if (id == "syringe") {
        int heal = static_cast<int>(std::round(3.0f * modMult));
        if (!hasAllyInRoom(actor)) {
            actor.state.hp = std::min(actor.state.maxHp, actor.state.hp + heal);
            g_game.healedAtAll = true;
            g_audio.playSfx(SfxId::Heal);
            showToast("+" + std::to_string(heal) + " HP!", 0x66ffd9);
        } else {
            g_audio.playSfx(SfxId::Shoot);
            createPlayerProjectile(actor.state.x, actor.state.y, actor.state.aimAngle, 240.0f, 0.0f, 0x66ffd9,
                                   false, false, 0, false, false, actor.state.id, false, false, 1400.0f, false, true, heal);
            broadcastItemFx(actor, "syringe_shot", actor.state.x, actor.state.y);
        }
    } else if (id == "fairy_dust") {
        actor.state.stamina = std::min(actor.state.maxStamina, actor.state.stamina + 2.0f);
        StatusEffects::add(actor.state.statusEffects, StatusEffectId::Moonblessed, 10000.0f);
        g_audio.playSfx(SfxId::Heal);
        broadcastItemFx(actor, id, actor.state.x, actor.state.y);
        showToast("Moonblessed & +2 Stamina!", 0x66ffd9);
    } else if (id == "moonmilk") {
        actor.state.shield = std::min(6, actor.state.shield + 3);
        g_audio.playSfx(SfxId::Pickup);
        broadcastItemFx(actor, id, actor.state.x, actor.state.y);
        showToast("+3 Moon Shield!", 0x70f8ff);
    } else if (id == "starlight_brew") {
        StatusEffects::add(actor.state.statusEffects, StatusEffectId::Starward, 15000.0f);
        g_audio.playSfx(SfxId::Heal);
        broadcastItemFx(actor, id, actor.state.x, actor.state.y);
        showToast("Starward: Deflecting bolts (15s)!", 0x6ef3ff);
    } else if (id == "firebreathing") {
        StatusEffects::add(actor.state.statusEffects, StatusEffectId::Fireproof, 300000.0f);
        {
            auto& fx = actor.state.statusEffects;
            fx.erase(std::remove_if(fx.begin(), fx.end(), [](const ActiveStatusEffect& e) { return e.id == StatusEffectId::Burning || e.id == StatusEffectId::AcidBurning; }), fx.end());
        }
        g_audio.playSfx(SfxId::Heal);
        broadcastItemFx(actor, id, actor.state.x, actor.state.y);
        showToast("Fireproof: immune to lava & acid (5m)!", 0xff7a1a);
    } else if (id == "starlight_flask") {
        actor.state.hp = actor.state.maxHp;
        g_game.healedAtAll = true;
        StatusEffects::add(actor.state.statusEffects, StatusEffectId::Starward, 15000.0f);
        g_audio.playSfx(SfxId::Heal);
        broadcastItemFx(actor, id, actor.state.x, actor.state.y);
        showToast("Full Heal + 15s Starward!", 0xffe066);
    } else if (id == "everheart_elixir") {
        if (!StatusEffects::has(actor.state.statusEffects, StatusEffectId::Vitality)) {
            actor.state.maxHp += 4; actor.state.hp += 4;
        }
        StatusEffects::add(actor.state.statusEffects, StatusEffectId::Vitality, 120000.0f);
        g_audio.playSfx(SfxId::Heal);
        broadcastItemFx(actor, id, actor.state.x, actor.state.y);
        showToast("+2 Max Hearts for 2m!", 0xff75c3);
    } else if (id == "star_bomb") {
        g_audio.playSfx(SfxId::Swing);
        createPlayerProjectile(actor.state.x, actor.state.y, actor.state.aimAngle, 220.0f, 0.0f, 0xffe066,
                               false, false, 0, false, false, actor.state.id, false, false, 520.0f);
        if (!g_game.projectiles.empty()) {
            g_game.projectiles.back().starBomb = true;
            g_game.projectiles.back().textureKey = "item_star_bomb";
            g_game.projectiles.back().scale = 1.05f;
        }
    } else if (id == "pocket_fireworks") {
        g_audio.playSfx(SfxId::Shoot);
        for (int i = 0; i < 16; ++i) {
            createPlayerProjectile(actor.state.x, actor.state.y, (2.0f * PI_F * i) / 16.0f, 210.0f, 2.0f, 0xff75c3,
                                   false, false, 1, false, false, actor.state.id);
        }
    } else if (id == "disco_prism") {
        static const uint32_t cols[5] = { 0xff5d8f, 0xffe066, 0x66ffd9, 0x6ef3ff, 0xc084fc };
        g_audio.playSfx(SfxId::Shoot);
        for (int i = 0; i < 16; ++i) {
            createPlayerProjectile(actor.state.x, actor.state.y, (2.0f * PI_F * i) / 16.0f, 200.0f, 2.0f, cols[i % 5],
                                   false, false, 2, false, false, actor.state.id);
        }
        showToast("Disco Prism!", 0xffe066);
    } else if (id == "revive_totem") {
        bool revived = false;
        if (g_localCoopActive) {
            for (auto& lp : g_game.localPlayers) {
                if (lp.state.downed) {
                    lp.state.downed = false;
                    lp.state.hp = std::max(4, lp.state.maxHp / 2);
                    lp.invulnMs = 1500.0f;
                    lp.state.gx = g_game.currentRoom->gx; lp.state.gy = g_game.currentRoom->gy;
                    lp.state.x = actor.state.x; lp.state.y = actor.state.y;
                    g_game.revivedAnyone = true;
                    g_audio.playSfx(SfxId::Heal);
                    showToast("Revived " + lp.state.name + "!", 0xffe066);
                    revived = true; break;
                }
            }
        } else if (g_net.mode != Net::Mode::Solo) {
            for (const auto& kv : g_game.remotePlayers) {
                if (kv.second.snap.downed) {
                    Net::Json ev = Net::Json::object();
                    ev.set("peerId", actor.state.id); ev.set("gx", kv.second.snap.gx); ev.set("gy", kv.second.snap.gy);
                    ev.set("kind", "revive"); ev.set("targetId", kv.first); ev.set("itemId", "revive_totem");
                    g_net.broadcastInteract(ev);
                    g_game.revivedAnyone = true;
                    g_audio.playSfx(SfxId::Heal);
                    if (g_game.currentRoom && kv.second.snap.gx == g_game.currentRoom->gx && kv.second.snap.gy == g_game.currentRoom->gy)
                        playRipOutRemote(kv.first, 0xffe066);
                    showToast("Revived " + kv.second.snap.name + "!", 0xffe066);
                    revived = true; break;
                }
            }
        }
        if (!revived) { actor.state.hp = std::min(actor.state.maxHp, actor.state.hp + 4); g_audio.playSfx(SfxId::Heal); }
    } else if (id == "necromancy_altar") {
        int revCnt = 0;
        if (g_localCoopActive) {
            for (auto& lp : g_game.localPlayers) {
                if (lp.state.downed) {
                    lp.state.downed = false;
                    lp.state.hp = std::max(4, lp.state.maxHp / 2);
                    lp.invulnMs = 1500.0f;
                    lp.state.gx = g_game.currentRoom->gx; lp.state.gy = g_game.currentRoom->gy;
                    lp.state.x = actor.state.x; lp.state.y = actor.state.y;
                    revCnt++;
                }
            }
        } else if (g_net.mode != Net::Mode::Solo) {
            for (const auto& kv : g_game.remotePlayers) if (kv.second.snap.downed) revCnt++;
            if (revCnt > 0) {
                Net::Json ev = Net::Json::object();
                ev.set("peerId", actor.state.id); ev.set("gx", g_game.currentRoom->gx); ev.set("gy", g_game.currentRoom->gy);
                ev.set("kind", "revive"); ev.set("targetId", "all"); ev.set("itemId", "necromancy_altar");
                g_net.broadcastInteract(ev);
                for (const auto& kv : g_game.remotePlayers)
                    if (kv.second.snap.downed && kv.second.snap.gx == g_game.currentRoom->gx && kv.second.snap.gy == g_game.currentRoom->gy)
                        playRipOutRemote(kv.first, 0xc084fc);
                spawnParticles(actor.state.x, actor.state.y, 0xc084fc, 14);
            }
        }
        if (revCnt > 0) { g_game.revivedAnyone = true; g_audio.playSfx(SfxId::Heal); showToast("Necromancy Altar revived all allies!", 0xc084fc); }
        else { actor.state.hp = std::min(actor.state.maxHp, actor.state.hp + 6); g_audio.playSfx(SfxId::Heal); }
    } else if (id == "lucky_backpack") {
        Inventory::consumeUse(actor.state.inventory, slotIdx, 1);
        const RoomData* room = g_game.currentRoom;
        const bool hasClosedCrackedWall = room && !room->secretRevealed && !room->anvilWall &&
            (room->connections.secretNorth || room->connections.secretSouth ||
             room->connections.secretEast || room->connections.secretWest);
        std::string gid = hasClosedCrackedWall ? "star_bomb" : (actor.state.hp <= 4) ? "heartdew_potion" : "starstring_bow";
        InventoryItem granted = Inventory::createItemInstance(gid);
        Inventory::addItemToSlots(actor.state.inventory, slotIdx, granted);
        g_audio.playSfx(SfxId::Unlock);
        broadcastItemFx(actor, id, actor.state.x, actor.state.y);
        showToast("Lucky Backpack: " + granted.name + "!", 0xffe066);
        return;
    } else if (id == "blink_scroll") {
        float destX = actor.state.x, destY = actor.state.y;
        float cosA = std::cos(actor.state.aimAngle), sinA = std::sin(actor.state.aimAngle);
        const int lastTx = static_cast<int>(g_game.roomWidthPx) / 16 - 1, lastTy = static_cast<int>(g_game.roomHeightPx) / 16 - 1;
        // Blinking passes through interior walls, blocks and crates, but never the room's outer walls; it only lands on open floor
        auto inExteriorWall = [&](float x, float y) {
            if (x < 16.0f || x > static_cast<float>(g_game.roomWidthPx) - 16.0f || y < 16.0f || y > static_cast<float>(g_game.roomHeightPx) - 16.0f) return true;
            for (const auto& t : g_game.solidWallTiles) {
                if (t.first != 0 && t.first != lastTx && t.second != 0 && t.second != lastTy) continue;
                if (std::fabs(x - (t.first * 16.0f + 8.0f)) < 8.0f && std::fabs(y - (t.second * 16.0f + 8.0f)) < 8.0f) return true;
            }
            return false;
        };
        for (float d = 4.0f; d <= 68.0f; d += 4.0f) {
            float cx = actor.state.x + cosA * d, cy = actor.state.y + sinA * d;
            if (inExteriorWall(cx, cy)) break;
            if (isPointSolid(cx, cy, true)) continue;
            destX = cx; destY = cy;
        }
        broadcastItemFx(actor, id, actor.state.x, actor.state.y, true, destX, destY);
        spawnParticles(actor.state.x, actor.state.y, 0xc084fc, 10);
        actor.state.x = destX; actor.state.y = destY;
        actor.invulnMs = std::max(actor.invulnMs, 350.0f);
        spawnParticles(destX, destY, 0x6ef3ff, 12);
        g_audio.playSfx(SfxId::Pickup);
        showToast("Blink!", 0xc084fc);
    } else if (id == "grappling_hook") {
        float px = actor.state.x, py = actor.state.y;
        ActiveEnemy* best = nullptr;
        float bestScore = 1e9f, bestDist = 0.0f;
        for (auto& e : g_game.enemies) {
            if (!e.alive) continue;
            float d = dist2(px, py, e.x, e.y);
            if (d > 140.0f || d < 14.0f) continue;
            float a = std::atan2(e.y - py, e.x - px);
            float diff = std::fabs(std::atan2(std::sin(a - actor.state.aimAngle), std::cos(a - actor.state.aimAngle)));
            if (diff < 0.7f && d + diff * 40.0f < bestScore) { bestScore = d + diff * 40.0f; best = &e; bestDist = d; }
        }
        // An enemy right next to the player is not a grapple target: the hook flies on to the first wall and hits everything in its path
        if (best && bestDist < 40.0f) best = nullptr;
        float ang = best ? std::atan2(best->y - py, best->x - px) : actor.state.aimAngle;
        float maxPull = best ? std::max(12.0f, dist2(px, py, best->x, best->y) - 10.0f)
                             : std::max(160.0f, std::hypot((float)g_game.roomWidthPx, (float)g_game.roomHeightPx));
        float destX = px, destY = py, hookX = px, hookY = py;
        bool wallHit = false;
        float stepSize = best ? 8.0f : 4.0f;
        float clampMaxX = std::max(156.0f, g_game.roomWidthPx - 20.0f);
        float clampMaxY = std::max(156.0f, g_game.roomHeightPx - 20.0f);
        for (float step = best ? 12.0f : 4.0f; step <= maxPull; step += stepSize) {
            float cx = std::clamp(px + std::cos(ang) * step, 20.0f, clampMaxX);
            float cy = std::clamp(py + std::sin(ang) * step, 20.0f, clampMaxY);
            if (isPointSolid(cx, cy, true)) { wallHit = true; hookX = cx; hookY = cy; break; }
            destX = cx; destY = cy; hookX = cx; hookY = cy;
        }
        broadcastItemFx(actor, id, px, py, true, hookX, hookY, (!best && wallHit) ? 1 : 0);
        fxGrappleLine(px, py, hookX, hookY);
        if (!best && wallHit) spawnParticles(hookX, hookY, 0xcbd5e1, 6);
        if (best || wallHit) g_audio.playSfx(SfxId::GrappleHit);
        g_audio.setGrappleReelActive(true);
        actor.invulnMs = std::max(actor.invulnMs, 400.0f);
        actor.grappleDurMs = std::max(30.0f, std::hypot(destX - px, destY - py));
        actor.grappleMs = actor.grappleDurMs;
        actor.grapplePathHit.clear();
        actor.grappleFromX = px; actor.grappleFromY = py;
        actor.grappleToX = destX; actor.grappleToY = destY;
        actor.grappleHookX = hookX; actor.grappleHookY = hookY;
        actor.grappleAngle = ang;
        actor.grappleTargetUid = best ? best->uid : std::string();
        actor.grappleWallHit = wallHit;
        showToast(best ? "Grapple Slam!" : wallHit ? "Grappled to Wall!" : "Grappled!", 0xcbd5e1);
    } else if (id == "gravity_jar") {
        spawnParticles(actor.state.x, actor.state.y, 0x7c3aed, 16);
        g_audio.playSfx(SfxId::Unlock);
        broadcastItemFx(actor, id, actor.state.x, actor.state.y);
        for (auto& e : g_game.enemies) {
            if (!e.alive || e.isBoss) continue;
            float a = std::atan2(actor.state.y - e.y, actor.state.x - e.x);
            float pull = std::max(0.0f, std::min(54.0f, dist2(e.x, e.y, actor.state.x, actor.state.y) - 18.0f));
            e.x += std::cos(a) * pull; e.y += std::sin(a) * pull;
            resolveCircleWalls(e.x, e.y, 6.0f, true);
            e.slowedMs = std::max(e.slowedMs, 3500.0f);
        }
        showToast("Gravity Jar pulled foes in!", 0xc084fc);
    } else if (id == "chaos_dice") {
        float px = actor.state.x, py = actor.state.y;
        fxChaosDice(px, py);
        int roll = std::rand() % 4;
        if (roll == 0) {
            int converted = 0;
            for (auto& pr : g_game.projectiles) {
                if (pr.alive && !pr.fromPlayer) { spawnParticles(pr.x, pr.y, 0x66ffd9, 5); pr.alive = false; converted++; }
            }
            if (converted > 0) actor.state.hp = std::min(actor.state.maxHp, actor.state.hp + 1);
            fxRing(px, py, 10.0f, 72.0f, 0x66ffd9, 0.16f, 0x66ffd9, 1.8f, 0.95f, 320.0f);
            spawnParticles(px, py, 0x66ffd9, 10);
            g_audio.playSfx(SfxId::Heal);
            broadcastItemFx(actor, id, px, py, false, 0, 0, roll);
            showToast("Chaos: Bullets vanished!", 0x66ffd9);
        } else if (roll == 1) {
            fxRing(px, py, 6.0f, 26.0f, 0xffe066, 0.25f, 0xffe066, 1.8f, 0.95f, 240.0f);
            spawnParticles(px, py, 0xffe066, 8);
            g_audio.playSfx(SfxId::Shoot);
            for (int i = 0; i < 12; ++i) {
                float a = static_cast<float>(std::rand() % 628) * 0.01f;
                createPlayerProjectile(px, py, a, 195.0f, 2.0f, 0xffe066, false, false, 2, false, false, actor.state.id);
            }
            broadcastItemFx(actor, id, px, py, false, 0, 0, roll);
            showToast("Chaos: Bouncing Barrage!", 0xffe066);
        } else if (roll == 2) {
            actor.state.hp = std::min(actor.state.maxHp, actor.state.hp + 3);
            StatusEffects::add(actor.state.statusEffects, StatusEffectId::Moonblessed, 10000.0f);
            fxRing(px, py, 8.0f, 30.0f, 0xff75c3, 0.22f, 0xff75c3, 1.8f, 0.95f, 340.0f);
            spawnParticles(px, py, 0xff75c3, 12);
            spawnParticles(px, py, 0xffe066, 6);
            g_audio.playSfx(SfxId::Heal);
            broadcastItemFx(actor, id, px, py, false, 0, 0, roll);
            showToast("Chaos: +3 HP & Moonblessed!", 0xff75c3);
        } else {
            ActiveEnemy* tgt = nullptr;
            for (auto& e : g_game.enemies) if (e.alive) { tgt = &e; break; }
            float tx = tgt ? tgt->x : std::max(24.0f, std::min(std::max(24.0f, g_game.roomWidthPx - 24.0f), px + std::cos(actor.state.aimAngle) * 44.0f));
            float ty = tgt ? tgt->y : std::max(24.0f, std::min(std::max(24.0f, g_game.roomHeightPx - 24.0f), py + std::sin(actor.state.aimAngle) * 44.0f));
            fxSkyBolt(tx, ty);
            spawnParticles(tx, ty, 0x6ef3ff, 14);
            triggerCameraShake(110.0f, phaserShake(0.009f));
            if (tgt) damageEnemy(*tgt, 7.0f);
            g_audio.playSfx(SfxId::Explosion);
            broadcastItemFx(actor, id, px, py, true, tx, ty, roll);
            showToast("Chaos: Arcane Lightning!", 0x6ef3ff);
        }
    } else if (id == "decoy_plush") {
        fxDecoyPlush(actor.state.x, actor.state.y, false);
        StatusEffects::add(actor.state.statusEffects, StatusEffectId::Featherlight, 4000.0f);
        g_audio.playSfx(SfxId::Pickup);
        broadcastItemFx(actor, id, actor.state.x, actor.state.y);
        showToast("Decoy Plush armed (3s)!", 0xf49ac1);
    } else if (id == "titan_shroom") {
        StatusEffects::add(actor.state.statusEffects, StatusEffectId::Giant, 8000.0f);
        g_audio.playSfx(SfxId::Unlock);
        triggerCameraShake(120.0f, 1.5f);
        broadcastItemFx(actor, id, actor.state.x, actor.state.y);
        showToast("TITAN MODE! Stomp enemies (8s)!", 0xff9f1c);
    } else if (id == "chrono_hourglass") {
        for (auto& e : g_game.enemies) {
            if (!e.alive) continue;
            if (e.isBoss) e.slowedMs = std::max(e.slowedMs, 5000.0f);
            else e.timeFrozenMs = std::max(e.timeFrozenMs, 5000.0f);
            spawnParticles(e.x, e.y, 0x6ef3ff, 6);
            sendEnemyMove(e);
        }
        for (auto& pr : g_game.projectiles) {
            if (pr.alive && !pr.fromPlayer) pr.frozenMs = 5000.0f;
        }
        StatusEffects::add(actor.state.statusEffects, StatusEffectId::Sparkling, 5000.0f);
        StatusEffects::add(actor.state.statusEffects, StatusEffectId::Moonblessed, 5000.0f);
        g_audio.playSfx(SfxId::Unlock);
        broadcastItemFx(actor, id, actor.state.x, actor.state.y);
        showToast("Time Frozen for 5s!", 0x6ef3ff);
    } else if (id == "pocket_watch") {
        g_game.timeWarpMs = 5000.0f;
        g_audio.playSfx(SfxId::Unlock);
        spawnParticles(actor.state.x, actor.state.y, 0xffd275, 12);
        broadcastItemFx(actor, id, actor.state.x, actor.state.y);
        showToast("Time slows for 5s!", 0xffd275);
    } else if (id == "swap_orb") {
        ActiveEnemy* nearest = nullptr;
        float minD = 999999.0f;
        for (auto& e : g_game.enemies) {
            if (!e.alive || e.isBoss) continue;
            float d = dist2(actor.state.x, actor.state.y, e.x, e.y);
            if (d < minD) { minD = d; nearest = &e; }
        }
        if (nearest) {
            float ox = actor.state.x, oy = actor.state.y;
            actor.state.x = nearest->x; actor.state.y = nearest->y;
            nearest->x = ox; nearest->y = oy;
            actor.invulnMs = std::max(actor.invulnMs, 450.0f);
            damageEnemy(*nearest, 3.0f);
            g_audio.playSfx(SfxId::Pickup);
            broadcastItemFx(actor, id, ox, oy, true, actor.state.x, actor.state.y);
            showToast("Swapped & Shocked!", 0x6ef3ff);
        }
    } else if (id == "meteor_whistle") {
        g_audio.playSfx(SfxId::Pickup);
        showToast("Meteors incoming!", 0xff6b35);
        for (int m = 0; m < 3; ++m) {
            std::string casterId = actor.state.id;
            fxDelay(m * 320.0f, [=]() {
                if (g_game.localPlayers.empty() || !g_game.currentRoom) return;
                LocalPlayerActor* caster = nullptr;
                for (auto& lp : g_game.localPlayers) if (lp.state.id == casterId) caster = &lp;
                if (!caster) caster = &g_game.localPlayers[0];
                std::vector<ActiveEnemy*> alive;
                for (auto& e : g_game.enemies) if (e.alive) alive.push_back(&e);
                float mx, my;
                if (!alive.empty()) {
                    auto* t = alive[std::rand() % alive.size()];
                    mx = t->x; my = t->y;
                } else {
                    mx = std::max(32.0f, std::min(std::max(32.0f, g_game.roomWidthPx - 32.0f), caster->state.x + static_cast<float>((std::rand() % 129) - 64)));
                    my = std::max(32.0f, std::min(std::max(32.0f, g_game.roomHeightPx - 32.0f), caster->state.y + static_cast<float>((std::rand() % 129) - 64)));
                }
                broadcastItemFx(*caster, "meteor_whistle", mx, my);
                fxMeteor(mx, my, [mx, my]() {
                    for (auto& e : g_game.enemies) {
                        if (e.alive && dist2(mx, my, e.x, e.y) <= 44.0f) damageEnemy(e, 6.0f);
                    }
                    for (auto& c : g_game.crates) {
                        if (c.alive && dist2(mx, my, c.x, c.y) <= 44.0f) smashCrate(c);
                    }
                });
            });
        }
    }

    Inventory::consumeUse(actor.state.inventory, slotIdx, 1);
}

// ---------------------------------------------------------------------------------------------
// Umbral Lance: a short, fast charge that skewers every enemy it passes through (mirrors Phaser tryLanceCharge / updateLanceCharge)
// ---------------------------------------------------------------------------------------------
static ActiveEnemy* findEnemyByUid(const std::string& uid) {
    for (auto& e : g_game.enemies) if (e.alive && e.uid == uid) return &e;
    return nullptr;
}

static bool uidIn(const std::vector<std::string>& v, const std::string& uid) {
    return std::find(v.begin(), v.end(), uid) != v.end();
}

// The lance only loses durability on its first enemy hit of a charge, or on every charge while a Tiny Comet is held
static void spendLanceDurability(LocalPlayerActor& actor) {
    if (actor.lanceDurabilityPaid) return;
    const auto& item = actor.state.inventory[actor.lanceSlot];
    if (!item.valid || item.id != "umbral_lance") return;
    actor.lanceDurabilityPaid = true;
    if (Inventory::consumeUse(actor.state.inventory, actor.lanceSlot, 1)) {
        g_audio.playSfx(SfxId::BreakItem);
        showToast("Umbral Lance broke!", 0xffe066);
    }
}

bool tryLanceCharge(LocalPlayerActor& actor, float angle) {
    if (actor.attackCooldownMs > 0.0f || actor.dodgeMs > 0.0f || actor.state.downed) return false;
    const int slot = actor.state.activeSlot;
    const auto& item = actor.state.inventory[slot];
    if (!item.valid || item.id != "umbral_lance") return false;
    const auto* w = Data::findWeapon("umbral_lance");
    if (!w) return false;
    if (actor.state.stamina < static_cast<float>(w->staminaCost)) {
        showToast("Not enough stamina!", 0xff5d8f);
        return false;
    }
    actor.state.stamina -= static_cast<float>(w->staminaCost);
    const float chargeMs = 240.0f;
    // The charge is a dash: dash-distance buffs apply to it
    const float speed = 400.0f * StatusEffects::getDodgeDistanceMultiplier(actor.state.statusEffects);
    actor.state.aimAngle = angle;
    actor.lanceAngle = angle;
    actor.lanceChargeMs = chargeMs;
    actor.lanceHitUids.clear();
    actor.lanceImpaledUids.clear();
    actor.lanceStabMs = 0.0f;
    actor.lanceTrail.clear();
    actor.dodgeMs = chargeMs;
    actor.dodgeVx = std::cos(angle) * speed;
    actor.dodgeVy = std::sin(angle) * speed;
    // The 0.5s cooldown starts when the charge ends
    actor.attackCooldownMs = static_cast<float>(w->cooldownMs) + chargeMs;
    if (std::cos(angle) != 0.0f) actor.state.flipX = std::cos(angle) < 0.0f;
    g_audio.playSfx(SfxId::Stab);
    g_audio.playSfx(SfxId::Dodge);
    spawnParticles(actor.state.x, actor.state.y, 0xc4a1ff, 8);
    // Dash-triggered artifacts (Tiny Comet) fire on the charge just like on a normal dash
    const int cometIdx = Inventory::hasArtifact(actor.state.inventory, "tiny_comet");
    if (cometIdx != -1) {
        Inventory::consumeUse(actor.state.inventory, cometIdx, 1);
        actor.cometTrailActiveMs = chargeMs;
        actor.cometTrailAccumMs = 20.0f;
    }
    triggerCameraShake(260.0f, 1.44f);
    actor.lanceSlot = slot;
    actor.lanceDurabilityPaid = false;
    if (cometIdx != -1) spendLanceDurability(actor);
    if (g_net.mode != Net::Mode::Solo && g_game.currentRoom) {
        Net::Json ev = Net::Json::object();
        ev.set("peerId", actor.state.id);
        ev.set("gx", g_game.currentRoom->gx); ev.set("gy", g_game.currentRoom->gy);
        ev.set("x", actor.state.x); ev.set("y", actor.state.y);
        ev.set("angle", angle);
        ev.set("weaponId", "umbral_lance");
        g_net.broadcastAttack(ev);
    }
    return true;
}

void endLanceCharge(LocalPlayerActor& actor, bool grantInvuln) {
    // A quarter second of invulnerability right after the charge
    if (grantInvuln) actor.invulnMs = std::max(actor.invulnMs, 250.0f);
    actor.lanceChargeMs = 0.0f;
    actor.lanceTrail.clear();
    actor.lanceHitUids.clear();
    actor.lanceImpaledUids.clear();
}

void updateLanceCharge(LocalPlayerActor& actor, float dt) {
    actor.lanceChargeMs = std::max(0.0f, actor.lanceChargeMs - dt);
    const auto* w = Data::findWeapon("umbral_lance");
    if (!w) return;
    const float a = actor.lanceAngle;
    const float c = std::cos(a), s = std::sin(a);
    const float px = actor.state.x, py = actor.state.y;
    const float headX = px + c * 12.0f, headY = py + s * 12.0f;
    const float tipU = 34.0f; // enemies speared head-on ride on the lance tip
    const float PI2 = 1.57079632679f;
    const float maxX = std::max(22.0f, static_cast<float>(g_game.roomWidthPx) - 22.0f);
    const float maxY = std::max(22.0f, static_cast<float>(g_game.roomHeightPx) - 22.0f);

    for (auto& e : g_game.enemies) {
        if (!e.alive || uidIn(actor.lanceHitUids, e.uid)) continue;
        const float dx = e.x - px, dy = e.y - py;
        const float u = dx * c + dy * s;
        const float v = -dx * s + dy * c;
        const float half = e.isBoss ? 14.0f : 8.0f;
        if (u >= 2.0f && u <= 44.0f && std::fabs(v) <= half) {
            // Directly in front: skewered. Regular enemies are carried on the tip and keep being stabbed; bosses just take the hit
            actor.lanceHitUids.push_back(e.uid);
            spendLanceDurability(actor);
            spawnParticles(e.x, e.y, 0xc4a1ff, 6);
            damageEnemy(e, w->damage, e.isBoss, a);
            if (!e.isBoss && e.alive) actor.lanceImpaledUids.push_back(e.uid);
            triggerCameraShake(100.0f, 1.2f);
        } else if (u >= -4.0f && u <= 46.0f && std::fabs(v) <= (e.isBoss ? 30.0f : 24.0f)) {
            // Slightly off to one side: thrown out in that direction
            actor.lanceHitUids.push_back(e.uid);
            spendLanceDurability(actor);
            spawnParticles(e.x, e.y, 0xc4a1ff, 4);
            const float sideA = a + (v > 0.0f ? PI2 : -PI2);
            damageEnemy(e, 1.0f, true, sideA);
            if (e.alive && !e.isBoss) {
                const float nx = std::clamp(e.x + std::cos(sideA) * 12.0f, 22.0f, maxX);
                const float ny = std::clamp(e.y + std::sin(sideA) * 12.0f, 22.0f, maxY);
                if (!isPointSolid(nx, ny, false)) { e.x = nx; e.y = ny; }
            }
            triggerCameraShake(70.0f, 0.72f);
        }
    }
    hitNyarlathotepArm(headX, headY, 18.0f, w->damage);

    // The lance smashes any crate its head runs into
    for (auto& cr : g_game.crates) {
        if (!cr.alive) continue;
        const float cu = (cr.x - px) * c + (cr.y - py) * s;
        const float cv = -(cr.x - px) * s + (cr.y - py) * c;
        if (cu >= 0.0f && cu <= 48.0f && std::fabs(cv) <= 12.0f) smashCrate(cr);
    }

    // Carry the impaled enemies along with the tip and stab them repeatedly
    actor.lanceStabMs += dt;
    const bool stab = actor.lanceStabMs >= 70.0f;
    if (stab) actor.lanceStabMs -= 70.0f;
    const std::vector<std::string> impaled = actor.lanceImpaledUids;
    for (const auto& uid : impaled) {
        ActiveEnemy* e = findEnemyByUid(uid);
        if (!e) {
            actor.lanceImpaledUids.erase(std::remove(actor.lanceImpaledUids.begin(), actor.lanceImpaledUids.end(), uid), actor.lanceImpaledUids.end());
            continue;
        }
        const float cx = std::clamp(px + c * tipU, 22.0f, maxX);
        const float cy = std::clamp(py + s * tipU, 22.0f, maxY);
        if (!isPointSolid(cx, cy, false)) {
            e->x = cx; e->y = cy;
            if (!isRoomAuthority()) sendEnemyMove(*e, cx, cy);
        }
        e->vx = e->vy = 0.0f;
        if (stab) {
            spawnParticles(e->x, e->y, 0xd8bfff, 2);
            damageEnemy(*e, 1.0f);
            if (!e->alive) actor.lanceImpaledUids.erase(std::remove(actor.lanceImpaledUids.begin(), actor.lanceImpaledUids.end(), uid), actor.lanceImpaledUids.end());
        }
    }

    actor.lanceTrail.push_back({ px, py });
    if (actor.lanceTrail.size() > 7) actor.lanceTrail.erase(actor.lanceTrail.begin());
    if (actor.lanceChargeMs <= 0.0f) endLanceCharge(actor, true);
}

// The lance as Phaser draws it: speed streaks, fading head afterimages, tapered shaft, collar and a needle-sharp head with a tip glint
void drawLanceShape(float x, float y, float angle, const std::vector<std::pair<float, float>>& trail) {
    const float cs = std::cos(angle), sn = std::sin(angle);
    auto pt = [&](float ox, float oy, float u, float v, float& rx, float& ry) { rx = ox + cs * u - sn * v; ry = oy + sn * u + cs * v; };
    auto tri = [&](float ox, float oy, float u0, float v0, float u1, float v1, float u2, float v2, uint32_t col, float alpha) {
        float ax, ay, bx, by, cx, cy;
        pt(ox, oy, u0, v0, ax, ay); pt(ox, oy, u1, v1, bx, by); pt(ox, oy, u2, v2, cx, cy);
        g_gfx.fillTriangle(ax, ay, bx, by, cx, cy, col, alpha);
    };
    auto quad = [&](float ox, float oy, float u0, float v0, float u1, float v1, float u2, float v2, float u3, float v3, uint32_t col, float alpha) {
        tri(ox, oy, u0, v0, u1, v1, u2, v2, col, alpha);
        tri(ox, oy, u0, v0, u2, v2, u3, v3, col, alpha);
    };
    // Speed streaks behind the charge
    for (float v : { -7.0f, -3.5f, 0.0f, 3.5f, 7.0f }) {
        const float len = 16.0f - std::fabs(v) + 10.0f;
        float sx, sy, ex, ey;
        pt(x, y, -8.0f, v, sx, sy);
        pt(x, y, -8.0f - len, v, ex, ey);
        g_gfx.drawLine(sx, sy, ex, ey, 1.4f, 0xb48cff, 0.5f - std::fabs(v) * 0.03f);
    }
    // Fading afterimages of the lance head along the path
    for (size_t i = 0; i < trail.size(); ++i) {
        const float k = static_cast<float>(i + 1) / static_cast<float>(trail.size());
        tri(trail[i].first, trail[i].second, 26.0f, 3.2f, 44.0f, 0.0f, 26.0f, -3.2f, 0x8b5cf6, 0.18f * k);
    }
    // The lance: tapered shaft, collar, then a long needle-sharp head
    quad(x, y, -6.0f, 1.8f, 24.0f, 1.2f, 24.0f, -1.2f, -6.0f, -1.8f, 0x4c1d95, 1.0f);
    quad(x, y, -6.0f, -0.2f, 24.0f, -0.2f, 24.0f, -1.0f, -6.0f, -1.6f, 0x8b5cf6, 0.9f);
    quad(x, y, 22.0f, 3.6f, 27.0f, 3.6f, 27.0f, -3.6f, 22.0f, -3.6f, 0xc4a1ff, 1.0f);
    tri(x, y, 27.0f, 3.4f, 48.0f, 0.0f, 27.0f, -3.4f, 0xd8bfff, 1.0f);
    tri(x, y, 27.0f, 0.1f, 48.0f, 0.0f, 27.0f, 1.6f, 0x8b5cf6, 0.55f);
    float ax, ay, bx, by, cx, cy;
    pt(x, y, 27.0f, 3.4f, ax, ay); pt(x, y, 48.0f, 0.0f, bx, by); pt(x, y, 27.0f, -3.4f, cx, cy);
    g_gfx.drawLine(ax, ay, bx, by, 1.0f, 0xffffff, 0.95f);
    g_gfx.drawLine(cx, cy, bx, by, 1.0f, 0xffffff, 0.95f);
    g_gfx.fillCircle(bx, by, 1.4f, 0xffffff, 0.9f);
}

void updateRemoteLances(float dt) {
    for (auto it = g_game.remoteLances.begin(); it != g_game.remoteLances.end();) {
        it->second.msLeft -= dt;
        auto rp = g_game.remotePlayers.find(it->first);
        if (it->second.msLeft <= 0.0f || rp == g_game.remotePlayers.end()) { it = g_game.remoteLances.erase(it); continue; }
        it->second.trail.push_back({ rp->second.displayX, rp->second.displayY });
        if (it->second.trail.size() > 7) it->second.trail.erase(it->second.trail.begin());
        ++it;
    }
}

void drawRemoteLances() {
    for (const auto& kv : g_game.remoteLances) {
        auto rp = g_game.remotePlayers.find(kv.first);
        if (rp == g_game.remotePlayers.end()) continue;
        drawLanceShape(rp->second.displayX, rp->second.displayY, kv.second.angle, kv.second.trail);
    }
}

void handlePrimaryAttack(LocalPlayerActor& actor) {
    if (actor.attackCooldownMs > 0.0f || actor.dodgeMs > 0.0f) return;
    const auto& item = actor.state.inventory[actor.state.activeSlot];

    if (item.valid && item.category == ItemCategory::Consumable) {
        actor.attackCooldownMs = 250.0f;
        useConsumable(actor, actor.state.activeSlot);
        return;
    }

    if (item.valid && item.category == ItemCategory::Weapon) {
        const auto* w = Data::findWeapon(item.id);
        if (!w) return;
        if (w->style == WeaponStyle::BeamPrism || w->style == WeaponStyle::Flamethrower) return;
        if (w->style == WeaponStyle::LanceCharge) { tryLanceCharge(actor, actor.state.aimAngle); return; }
        if (w->staminaCost > 0) {
            if (actor.state.stamina < static_cast<float>(w->staminaCost)) {
                showToast("Not enough stamina!", 0xff5d8f);
                return;
            }
            actor.state.stamina -= static_cast<float>(w->staminaCost);
        }
        actor.attackCooldownMs = static_cast<float>(w->cooldownMs);
        spawnWeaponAttack(actor.state.x, actor.state.y, actor.state.aimAngle, w->id, actor.state.id, true);
        if (g_net.mode != Net::Mode::Solo) {
            Net::Json ev = Net::Json::object();
            ev.set("peerId", actor.state.id);
            ev.set("gx", g_game.currentRoom->gx); ev.set("gy", g_game.currentRoom->gy);
            ev.set("x", actor.state.x); ev.set("y", actor.state.y);
            ev.set("angle", actor.state.aimAngle);
            ev.set("weaponId", w->id);
            g_net.broadcastAttack(ev);
        }
        if (!Data::isMeleeStyle(w->style) && w->style != WeaponStyle::NecromancyStaff) {
            bool tutBow = (g_game.isTutorial && std::string(w->id) == "starstring_bow" && g_game.currentRoom->tutorialStep <= 3);
            if (!tutBow && Inventory::consumeUse(actor.state.inventory, actor.state.activeSlot, 1)) {
                g_audio.playSfx(SfxId::BreakItem);
                showToast(std::string(w->name) + " broke!", 0xffe066);
            }
        }
    } else {
        actor.attackCooldownMs = 300.0f;
        spawnWeaponAttack(actor.state.x, actor.state.y, actor.state.aimAngle, "unarmed", actor.state.id, true);
        if (g_net.mode != Net::Mode::Solo) {
            Net::Json ev = Net::Json::object();
            ev.set("peerId", actor.state.id);
            ev.set("gx", g_game.currentRoom->gx); ev.set("gy", g_game.currentRoom->gy);
            ev.set("x", actor.state.x); ev.set("y", actor.state.y);
            ev.set("angle", actor.state.aimAngle);
            ev.set("weaponId", "unarmed");
            g_net.broadcastAttack(ev);
        }
    }
}

void handleSecondaryAction(LocalPlayerActor& actor) {
    const auto& item = actor.state.inventory[actor.state.activeSlot];
    if (!item.valid || item.category != ItemCategory::Consumable) return;
    useConsumable(actor, actor.state.activeSlot);
}

void updateHeldWeapons(LocalPlayerActor& actor, float dt) {
    actor.beamActive = false;
    actor.flameActive = false;
    if (actor.state.downed || actor.dodgeMs > 0.0f || g_game.mapOpen || g_game.shopOpen || g_game.pauseOpen) {
        actor.beamDamageTickMs = 0.0f;
        actor.flameDamageTickMs = 0.0f;
        return;
    }

    const auto& item = actor.state.inventory[actor.state.activeSlot];
    if (!item.valid || item.category != ItemCategory::Weapon) return;
    const auto* w = Data::findWeapon(item.id);
    if (!w) return;

    PlayerInputSample inp = g_localCoopActive
        ? g_input.samplePlayer(actor.scheme, actor.deviceChannel)
        : g_input.sampleSoloPlayer();
    if (!inp.attackHeld) return;

    if (item.id == "aurora_harp" && actor.attackCooldownMs <= 0.0f) {
        handlePrimaryAttack(actor);
        return;
    }

    float cosA = std::cos(actor.state.aimAngle), sinA = std::sin(actor.state.aimAngle);
    // Teammates replay held weapons from a short attack pulse while the button is down
    auto broadcastHeld = [&]() {
        if (g_net.mode == Net::Mode::Solo || !g_game.currentRoom) return;
        g_game.heldWeaponBroadcastMs += dt;
        if (g_game.heldWeaponBroadcastMs < 100.0f) return;
        g_game.heldWeaponBroadcastMs = 0.0f;
        Net::Json ev = Net::Json::object();
        ev.set("peerId", actor.state.id);
        ev.set("gx", g_game.currentRoom->gx); ev.set("gy", g_game.currentRoom->gy);
        ev.set("x", actor.state.x); ev.set("y", actor.state.y);
        ev.set("angle", actor.state.aimAngle);
        ev.set("weaponId", item.id);
        g_net.broadcastAttack(ev);
    };
    float reach = w->range;
    for (float d = 8.0f; d <= w->range; d += 4.0f) {
        if (isPointSolid(actor.state.x + cosA * d, actor.state.y + sinA * d, false)) { reach = d; break; }
    }

    if (w->style == WeaponStyle::BeamPrism) {
        actor.beamActive = true;
        broadcastHeld();
        float endX = actor.state.x + cosA * w->range, endY = actor.state.y + sinA * w->range;
        ActiveEnemy* hitE = nullptr;
        ActiveCrate* hitC = nullptr;
        for (float d = 8.0f; d <= w->range; d += 3.0f) {
            float px = actor.state.x + cosA * d, py = actor.state.y + sinA * d;
            if (px < 17.0f || px > g_game.roomWidthPx - 17.0f || py < 17.0f || py > g_game.roomHeightPx - 17.0f ||
                isWallSolid(px, py)) { endX = px; endY = py; break; }
            bool stop = false;
            for (auto& c : g_game.crates) {
                if (c.alive && std::fabs(px - c.x) < 8.5f && std::fabs(py - c.y) < 8.5f) { hitC = &c; stop = true; break; }
            }
            if (!stop) {
                for (auto& e : g_game.enemies) {
                    if (e.alive && dist2(px, py, e.x, e.y) < (e.isBoss ? 14.0f : 9.0f)) { hitE = &e; stop = true; break; }
                }
            }
            if (stop) { endX = px; endY = py; break; }
        }
        actor.beamEndX = endX;
        actor.beamEndY = endY;
        actor.beamFxAccumMs += dt;
        if (actor.beamFxAccumMs >= 95.0f) { actor.beamFxAccumMs = 0.0f; spawnFireParticles(endX, endY, 1); }
        if (hitC) { smashCrate(*hitC); triggerCameraShake(100.0f, phaserShake(0.008f)); }
        if (hitE) {
            hitE->burningMs = 3000.0f;
            actor.beamDamageTickMs += dt;
            if (actor.beamDamageTickMs >= 180.0f) {
                actor.beamDamageTickMs -= 180.0f;
                damageEnemy(*hitE, w->damage);
                if (!hitE->alive) triggerCameraShake(100.0f, phaserShake(0.008f));
            }
        } else {
            actor.beamDamageTickMs = 120.0f;
        }
        actor.beamDrainAccumMs += dt;
        while (actor.beamDrainAccumMs >= 100.0f) {
            actor.beamDrainAccumMs -= 100.0f;
            if (Inventory::consumeUse(actor.state.inventory, actor.state.activeSlot, 1)) {
                g_audio.playSfx(SfxId::BreakItem);
                showToast(std::string(w->name) + " broke!", 0xffe066);
                break;
            }
        }
    } else if (w->style == WeaponStyle::Flamethrower) {
        actor.flameActive = true;
        broadcastHeld();
        actor.flameFxAccumMs += dt;
        if (actor.flameFxAccumMs >= 38.0f) {
            actor.flameFxAccumMs = 0.0f;
            fxHeldWeaponPulse(actor.state.x, actor.state.y, actor.state.aimAngle, reach, 2);
        }
        actor.flameDamageTickMs += dt;
        if (actor.flameDamageTickMs >= 250.0f) {
            actor.flameDamageTickMs -= 250.0f;
            for (auto& e : g_game.enemies) {
                if (!e.alive) continue;
                float dx = e.x - actor.state.x, dy = e.y - actor.state.y;
                float along = dx * cosA + dy * sinA;
                float perp = std::fabs(-sinA * dx + cosA * dy);
                float hw = (e.isBoss ? 18.0f : 13.0f) + (along / w->range) * 8.0f;
                if (along >= 0.0f && along <= reach + 12.0f && perp <= hw) {
                    e.burningMs = 3000.0f;
                    damageEnemy(e, w->damage);
                }
            }
        }
        actor.flameDrainAccumMs += dt;
        while (actor.flameDrainAccumMs >= 100.0f) {
            actor.flameDrainAccumMs -= 100.0f;
            if (Inventory::consumeUse(actor.state.inventory, actor.state.activeSlot, 1)) {
                g_audio.playSfx(SfxId::BreakItem);
                showToast(std::string(w->name) + " broke!", 0xffe066);
                break;
            }
        }
    }
}

namespace {

void spawnStarShatterShards(float x, float y, const std::string& ownerId, const std::string& excludeUid = "") {
    static const uint32_t pc[4] = { 0xffe066, 0xffd275, 0xffffff, 0xff9f1c };
    struct P { float a, dist, s0, spin, dur; };
    auto ps = std::make_shared<std::vector<P>>();
    for (int i = 0; i < 12; ++i) {
        float a = (2.0f * PI_F * i) / 12.0f + static_cast<float>((std::rand() % 40) - 20) * 0.01f;
        ps->push_back({ a, static_cast<float>(14 + std::rand() % 17), 0.9f + static_cast<float>(std::rand() % 46) * 0.01f,
                        static_cast<float>((std::rand() % 361) - 180), 240.0f + static_cast<float>(std::rand() % 121) });
    }
    fxSpawn(0.0f, 360.0f, 1, [=](float t) {
        for (int i = 0; i < 12; ++i) {
            const auto& p = (*ps)[i];
            float e = easeQuadOut(fxProg(t, 0.0f, p.dur));
            if (e >= 1.0f) continue;
            float sc = fxLerp(p.s0, 0.25f, e);
            g_gfx.drawSpriteKey((i % 2 == 0) ? "particle_star" : "particle_spark", x + std::cos(p.a) * p.dist * e,
                                y + std::sin(p.a) * p.dist * e, 0, sc, sc, p.spin * e * PI_F / 180.0f, pc[i % 4], 1.0f - e);
        }
    });
    float baseA = static_cast<float>(std::rand() % 628) * 0.01f;
    for (int k = 0; k < 6; ++k) {
        float a = baseA + (2.0f * PI_F * k) / 6.0f + static_cast<float>((std::rand() % 30) - 15) * 0.01f;
        createPlayerProjectile(x, y, a, 175.0f, 1.0f, 0xffe066, false, false, 0, false, false, ownerId,
                               false, false, 340.0f);
        auto& sh = g_game.projectiles.back();
        sh.textureKey = "proj_shard";
        sh.color = (k % 2 == 0) ? 0xffe066 : 0xffd275;
        sh.scale = 0.75f;
        sh.rotateToVelocity = true;
        sh.rotation = a;
        if (!excludeUid.empty()) sh.hitUids.insert(excludeUid);
    }
}

void spawnMushroomSplitSpores(float x, float y, float bounceAngle, uint32_t color, const std::string& ownerId,
                              const std::string& excludeUid = "") {
    spawnParticles(x, y, color, 5);
    for (float off : { -0.28f, 0.0f, 0.28f }) {
        createPlayerProjectile(x, y, bounceAngle + off, 175.0f, 1.0f, color, false, false, 1, false, false, ownerId,
                               false, false, 900.0f);
        auto& ch = g_game.projectiles.back();
        ch.scale = 0.65f;
        if (!excludeUid.empty()) ch.hitUids.insert(excludeUid);
    }
}

void spawnEnemySporeBurst(float x, float y, float damage, uint32_t color) {
    spawnParticles(x, y, color, 5);
    float baseA = static_cast<float>(std::rand() % 628) * 0.01f;
    for (int k = 0; k < 3; ++k) {
        createEnemyProjectile(x, y, baseA + (2.0f * PI_F * k) / 3.0f, 95.0f, static_cast<int>(damage), color,
                              false, "", "proj_spore", 0.78f, 650.0f, 0, false, 0.25f);
    }
}

void spawnShockExplosion(float x, float y, const std::string& directHitUid) {
    fxRing(x, y, 8.0f, 38.0f, 0x6ef3ff, 0.35f, 0xffffff, 2.0f, 0.95f, 210.0f);
    spawnParticles(x, y, 0x6ef3ff, 7);
    for (auto& o : g_game.enemies) {
        if (!o.alive || o.uid == directHitUid) continue;
        if (dist2(x, y, o.x, o.y) <= 38.0f) {
            spawnParticles(o.x, o.y, 0x6ef3ff, 3);
            damageEnemy(o, 1.0f);
        }
    }
}

void spawnVoidUnderneath(float x, float y, float radius) {
    spawnParticles(x, y + 3.0f, 0xff47b6, 6);
    fxSpawn(0.0f, 430.0f, 0, [=](float t) {
        float sPool, sInner, a = 1.0f;
        if (t < 110.0f) {
            sPool = sInner = fxLerp(0.15f, 1.0f, easeBackOut(fxProg(t, 0.0f, 110.0f)));
        } else {
            float t2 = t - 110.0f;
            auto yoyo = [](float tt) {
                float u = std::min(tt, 300.0f);
                float p = (u < 150.0f) ? u / 150.0f : (300.0f - u) / 150.0f;
                return 1.0f - 0.22f * easeSineInOut(p);
            };
            sPool = 1.0f;
            sInner = yoyo(t2);
            if (t2 >= 160.0f) {
                float p = easeQuadIn(fxProg(t2, 160.0f, 160.0f));
                sPool = fxLerp(1.0f, 0.05f, p);
                sInner = fxLerp(yoyo(160.0f), 0.05f, p);
                a = 1.0f - p;
            }
        }
        g_gfx.fillCircle(x, y + 3.0f, radius * sPool, 0x070412, 0.92f * a);
        g_gfx.strokeCircle(x, y + 3.0f, radius * sPool, 2.0f, 0xff47b6, 0.9f * a);
        g_gfx.fillCircle(x, y + 3.0f, radius * 0.65f * sInner, 0x3b0764, 0.55f * a);
        g_gfx.strokeCircle(x, y + 3.0f, radius * 0.65f * sInner, 1.2f, 0xc084fc, 0.85f * a);
    });
}

void dropMissedSyringe(const ActiveProjectile& pr, float dx, float dy) {
    spawnParticles(dx, dy, 0x66ffd9, 4);
    if (pr.fromRemoteEvent) return;
    char uid[40]; std::snprintf(uid, sizeof(uid), "drop_%d", g_game.projSeq++);
    spawnRoomLoot(uid, LootSpawnState::Kind::Item, dx, dy, "syringe", 1, 1, true);
}

void blockEnemyShooter(const ActiveProjectile& pr) {
    if (pr.shooterUid.empty()) return;
    for (auto& e : g_game.enemies) {
        if (e.uid != pr.shooterUid || !e.alive || e.isBoss) continue;
        e.blockedShots++;
        if (e.blockedShots >= 2) {
            e.blockedShots = 0;
            e.repositionMs = 1600.0f;
            e.repositionDir = (std::rand() % 2) ? 1 : -1;
        }
        break;
    }
}

LocalPlayerActor* findLocalOwner(const std::string& ownerId) {
    for (auto& lp : g_game.localPlayers) if (lp.state.id == ownerId) return &lp;
    return nullptr;
}

} // namespace

void spawnSlimeSplatter(float x, float y, bool fromEnemy) {
    float sx = std::max(24.0f, std::min(std::max(24.0f, static_cast<float>(g_game.roomWidthPx) - 24.0f), x));
    float sy = std::max(24.0f, std::min(std::max(24.0f, static_cast<float>(g_game.roomHeightPx) - 24.0f), y));
    g_game.slimeSplatters.push_back({ sx, sy, fromEnemy ? 14.0f : 17.0f, fromEnemy ? 3400.0f : 5000.0f, fromEnemy });
}

void damageSkeleton(ActiveSkeleton& sk, float dmg) {
    if (!sk.alive) return;
    sk.hp -= dmg;
    sk.hitFlashMs = 140.0f;
    spawnParticles(sk.x, sk.y, 0xe2e8f0, 4);
    if (sk.hp <= 0.0f) {
        spawnParticles(sk.x, sk.y, 0xc084fc, 8);
        sk.alive = false;
    }
}

void updatePrismBeams(float dt) {
    for (int i = static_cast<int>(g_game.prismBeams.size()) - 1; i >= 0; --i) {
        auto& pb = g_game.prismBeams[i];

        // The beam is anchored to its owner
        float sx = pb.x, sy = pb.y;
        if (pb.isLocal) {
            LocalPlayerActor* owner = findLocalOwner(pb.ownerId);
            if (!owner) owner = &g_game.curActor();
            if (owner->state.downed) { g_game.prismBeams.erase(g_game.prismBeams.begin() + i); continue; }
            sx = owner->state.x; sy = owner->state.y;
        } else {
            auto it = g_game.remotePlayers.find(pb.ownerId);
            if (it == g_game.remotePlayers.end()) { g_game.prismBeams.erase(g_game.prismBeams.begin() + i); continue; }
            sx = it->second.displayX; sy = it->second.displayY;
        }
        pb.x = sx; pb.y = sy;

        float cosA = std::cos(pb.angle), sinA = std::sin(pb.angle);
        float ex = sx + cosA * pb.range, ey = sy + sinA * pb.range;
        float beamLen = pb.range;
        for (float d = 8.0f; d <= pb.range; d += 3.0f) {
            float px = sx + cosA * d, py = sy + sinA * d;
            if (isWallSolid(px, py)) { ex = px; ey = py; beamLen = d; break; }
        }
        pb.endX = ex; pb.endY = ey;

        if (pb.chargeMs > 0.0f) {
            pb.chargeMs -= dt;
            if (pb.chargeMs <= 0.0f) g_audio.playSfx(SfxId::LaserPowerup);
            continue;
        }
        pb.activeMs -= dt;
        if (pb.activeMs <= 0.0f) { g_game.prismBeams.erase(g_game.prismBeams.begin() + i); continue; }

        pb.fxAccumMs += dt;
        if (pb.fxAccumMs >= 95.0f) { pb.fxAccumMs = 0.0f; spawnParticles(ex, ey, 0xffffff, 2); }

        if (pb.isLocal) {
            for (auto& e : g_game.enemies) {
                if (!e.alive || pb.hitUids.count(e.uid)) continue;
                float dx = e.x - sx, dy = e.y - sy;
                float along = dx * cosA + dy * sinA;
                float pad = e.isBoss ? 14.0f : 9.0f;
                if (along < 0.0f || along > beamLen + pad) continue;
                float perp = std::fabs(-sinA * dx + cosA * dy);
                if (perp <= pad) {
                    pb.hitUids.insert(e.uid);
                    damageEnemy(e, pb.damage);
                }
            }
            for (auto& c : g_game.crates) {
                if (!c.alive) continue;
                float dx = c.x - sx, dy = c.y - sy;
                float along = dx * cosA + dy * sinA;
                if (along < 0.0f || along > beamLen + 9.0f) continue;
                if (std::fabs(-sinA * dx + cosA * dy) <= 9.0f) smashCrate(c);
            }
        }
    }
}

// Contact check for an enemy projectile that hangs time-frozen: it hurts anyone touching it exactly like a flying one would
static void frozenEnemyProjectileContact(ActiveProjectile& pr) {
    for (auto& lp : g_game.localPlayers) {
        if (lp.state.downed) continue;
        float d = dist2(pr.x, pr.y, lp.state.x, lp.state.y);
        if (StatusEffects::has(lp.state.statusEffects, StatusEffectId::Starward) && d < 15.0f) {
            pr.fromPlayer = true;
            pr.ownerId = lp.state.id;
            pr.vx *= -1.45f; pr.vy *= -1.45f;
            pr.lifeMs = 1400.0f;
            pr.hitUids.clear();
            pr.color = 0x6ef3ff;
            g_audio.playSfx(SfxId::Swing);
            spawnParticles(pr.x, pr.y, 0x6ef3ff, 4);
            return;
        }
        if (d < 10.0f) {
            for (auto& e : g_game.enemies) if (e.uid == pr.shooterUid) e.blockedShots = 0;
            if (pr.hasInflictEffect) StatusEffects::add(lp.state.statusEffects, pr.inflictEffect, pr.inflictDurationMs > 0.0f ? pr.inflictDurationMs : 2500.0f);
            if (pr.slimeSplatter) spawnSlimeSplatter(pr.x, pr.y, true);
            if (pr.sporeBurst) spawnEnemySporeBurst(pr.x, pr.y, pr.damage, pr.color);
            damagePlayer(lp, static_cast<int>(pr.damage), false, true);
            pr.alive = false;
            return;
        }
    }
    for (auto& sk : g_game.skeletons) {
        if (!sk.alive || dist2(pr.x, pr.y, sk.x, sk.y) >= 9.0f) continue;
        damageSkeleton(sk, pr.damage);
        pr.alive = false;
        return;
    }
}

void updateProjectiles(float dt) {
    if (g_game.timeWarpMs > 0.0f) dt *= 0.25f; // Pocket Watch: velocity, lifetimes and timers at quarter rate
    float sec = dt / 1000.0f;
    float frames = dt / 16.67f;
    constexpr float DEG = PI_F / 180.0f;
    g_game.projectiles.reserve(g_game.projectiles.size() + 128); // spawned shards/spores must not invalidate references

    for (int i = static_cast<int>(g_game.projectiles.size()) - 1; i >= 0; --i) {
        if (i >= static_cast<int>(g_game.projectiles.size())) continue;
        auto& pr = g_game.projectiles[i];
        if (!pr.alive) { g_game.projectiles.erase(g_game.projectiles.begin() + i); continue; }

        if (!pr.fromPlayer && pr.frozenMs > 0.0f) {
            pr.frozenMs = std::max(0.0f, pr.frozenMs - dt);
            frozenEnemyProjectileContact(pr);
            continue;
        }

        if (pr.netSynced) {
            pr.lifeMs -= dt;
            if (pr.lifeMs <= 0.0f) { pr.alive = false; continue; }
            float lerp = 1.0f - std::exp(-dt * 0.02f);
            pr.x += (pr.targetX - pr.x) * lerp + pr.vx * sec * 0.35f;
            pr.y += (pr.targetY - pr.y) * lerp + pr.vy * sec * 0.35f;
            const float spin = projectileSpin(pr);
            if (spin != 0.0f) pr.rotation += spin * dt * DEG;
            else if (pr.rotateToVelocity && (pr.vx != 0.0f || pr.vy != 0.0f)) pr.rotation = std::atan2(pr.vy, pr.vx);
            continue;
        }

        pr.lifeMs -= dt;
        if (pr.lifeMs <= 0.0f) {
            if (pr.starBomb) triggerStarBomb(pr.x, pr.y, pr.fromRemoteEvent);
            else if (pr.sporeBurst) spawnEnemySporeBurst(pr.x, pr.y, pr.damage, pr.color);
            else if (pr.slimeSplatter && !pr.fromPlayer) spawnSlimeSplatter(pr.x, pr.y, true);
            else if (pr.bubbled) spawnParticles(pr.x, pr.y, 0x6ef3ff, 4);
            else if (pr.healsAlly && pr.fromPlayer) dropMissedSyringe(pr, pr.x, pr.y);
            pr.alive = false;
            continue;
        }
        if (pr.bubbled) continue;

        if (pr.homing && !pr.fromPlayer) {
            LocalPlayerActor* t = nullptr;
            float bd = 1e9f;
            for (auto& lp : g_game.localPlayers) {
                if (lp.state.downed) continue;
                float d = dist2(pr.x, pr.y, lp.state.x, lp.state.y);
                if (d < bd) { bd = d; t = &lp; }
            }
            if (t) {
                float curSpd = std::hypot(pr.vx, pr.vy);
                if (curSpd < 1.0f) curSpd = 95.0f;
                float ta = std::atan2(t->state.y - pr.y, t->state.x - pr.x);
                float k = 1.0f - std::pow(1.0f - 0.035f, frames);
                pr.vx += (std::cos(ta) * curSpd - pr.vx) * k;
                pr.vy += (std::sin(ta) * curSpd - pr.vy) * k;
            }
        }

        if (pr.accel != 0.0f) {
            float curSpd = std::hypot(pr.vx, pr.vy);
            if (curSpd > 0.0f && curSpd < 175.0f) {
                float f = (curSpd + pr.accel * sec) / curSpd;
                pr.vx *= f; pr.vy *= f;
            }
        }
        if (pr.curveRate != 0.0f) {
            float rot = pr.curveRate * sec;
            float c = std::cos(rot), s = std::sin(rot);
            float nvx = pr.vx * c - pr.vy * s, nvy = pr.vx * s + pr.vy * c;
            pr.vx = nvx; pr.vy = nvy;
        }
        if (pr.wobbleAmp != 0.0f) {
            pr.wobblePhase += dt * (pr.wobbleFreq != 0.0f ? pr.wobbleFreq : 0.012f);
            float spd = std::max(1.0f, std::hypot(pr.vx, pr.vy));
            float off = std::cos(pr.wobblePhase) * pr.wobbleAmp * frames;
            pr.x += (-pr.vy / spd) * off;
            pr.y += (pr.vx / spd) * off;
        }

        if (pr.spinSpeed != 0.0f) pr.rotation += pr.spinSpeed * dt * DEG;
        else if (pr.rotateToVelocity && (pr.vx != 0.0f || pr.vy != 0.0f)) pr.rotation = std::atan2(pr.vy, pr.vx);

        if (pr.homing && pr.fromPlayer && !g_game.enemies.empty()) {
            ActiveEnemy* best = nullptr;
            float bd = 1e9f;
            for (auto& e : g_game.enemies) {
                if (!e.alive) continue;
                float d = dist2(pr.x, pr.y, e.x, e.y);
                if (d < bd) { bd = d; best = &e; }
            }
            if (best) {
                float ta = std::atan2(best->y - pr.y, best->x - pr.x);
                float hs = pr.shockBlast ? 240.0f : 145.0f;
                float k = 1.0f - std::pow(1.0f - 0.08f, frames);
                pr.vx += (std::cos(ta) * hs - pr.vx) * k;
                pr.vy += (std::sin(ta) * hs - pr.vy) * k;
            }
        }

        if (pr.boomerang || pr.starShatter || pr.starBomb) pr.rotation += dt * (pr.boomerang ? 1.1f : 0.6f) * DEG;
        if (pr.lunarDisc) {
            pr.lunarSliceMs += dt;
            if (pr.lunarSliceMs >= 200.0f) { pr.lunarSliceMs = 0.0f; pr.hitUids.clear(); }
        }
        if (pr.isMusicNote) {
            pr.floatPhase += dt * 0.014f;
            pr.y += std::cos(pr.floatPhase) * 0.45f * frames;
        }

        if (pr.boomerang && !pr.returning && pr.lifeMs < 600.0f) {
            pr.returning = true;
            pr.hitUids.clear();
        }
        if (pr.boomerang && pr.returning) {
            LocalPlayerActor* owner = findLocalOwner(pr.ownerId);
            float ox, oy;
            if (owner) { ox = owner->state.x; oy = owner->state.y; }
            else {
                auto it = g_game.remotePlayers.find(pr.ownerId);
                if (it != g_game.remotePlayers.end()) { ox = it->second.displayX; oy = it->second.displayY; }
                else { ox = g_game.curPlayer().x; oy = g_game.curPlayer().y; }
            }
            if (dist2(pr.x, pr.y, ox, oy) < 14.0f) { pr.alive = false; continue; }
            float ra = std::atan2(oy - pr.y, ox - pr.x);
            pr.vx = std::cos(ra) * 300.0f;
            pr.vy = std::sin(ra) * 300.0f;
        }

        float nx = pr.x + pr.vx * sec;
        float ny = pr.y + pr.vy * sec;

        // Wall bounce or impact
        // Boomerangs use Phaser's wall padding (+3px on every wall box) and an 18px room-bounds margin; crates are handled separately below
        auto boomerangSolid = [&](float px, float py) {
            if (px < 18.0f || px > g_game.roomWidthPx - 18.0f || py < 18.0f || py > g_game.roomHeightPx - 18.0f) return true;
            for (const auto& t : g_game.solidWallTiles)
                if (std::fabs(px - (t.first * 16.0f + 8.0f)) < 11.0f && std::fabs(py - (t.second * 16.0f + 8.0f)) < 11.0f) return true;
            if (g_game.currentRoom) {
                for (const auto& pil : g_game.currentRoom->pillars)
                    if (std::fabs(px - (pil.tx * 16.0f + 16.0f)) < 17.0f && std::fabs(py - (pil.ty * 16.0f + 16.0f)) < 17.0f) return true;
                for (const auto& blk : g_game.currentRoom->puzzleBlocks)
                    if (std::fabs(px - (blk.tx * 16.0f + 8.0f)) < 10.0f && std::fabs(py - (blk.ty * 16.0f + 8.0f)) < 10.0f) return true;
            }
            return false;
        };
        auto solidFor = [&](float px, float py) {
            if (!pr.boomerang) return isPointSolid(px, py, false);
            return boomerangSolid(px, py);
        };
        if (!(pr.boomerang && pr.returning) && solidFor(nx, ny)) {
            bool hitX = solidFor(nx, pr.y);
            bool hitY = solidFor(pr.x, ny);
            if (!hitX && !hitY) { hitX = hitY = true; }
            float rvx = hitX ? -pr.vx : pr.vx;
            float rvy = hitY ? -pr.vy : pr.vy;
            if (pr.splitSpore) {
                spawnMushroomSplitSpores(pr.x, pr.y, std::atan2(rvy, rvx), pr.color, pr.ownerId);
                pr.alive = false;
                continue;
            }
            if (pr.bouncesLeft > 0) {
                pr.bouncesLeft--;
                pr.vx = rvx; pr.vy = rvy;
                if (pr.boomerang && pr.bouncesLeft <= 0) { pr.returning = true; pr.hitUids.clear(); }
                nx = pr.x + pr.vx * sec;
                ny = pr.y + pr.vy * sec;
                if (solidFor(nx, ny)) { nx = pr.x; ny = pr.y; }
            } else if (pr.boomerang) {
                pr.returning = true;
                pr.hitUids.clear();
                nx = pr.x; ny = pr.y;
            } else {
                float spd = std::max(1.0f, std::hypot(pr.vx, pr.vy));
                if (pr.starBomb) triggerStarBomb(pr.x, pr.y, pr.fromRemoteEvent);
                else if (pr.starShatter) {
                    const float sx = pr.x - pr.vx / spd * 4.0f, sy = pr.y - pr.vy / spd * 4.0f;
                    spawnStarShatterShards(sx, sy, pr.ownerId);
                    if (!pr.fromRemoteEvent) openSecretWallAt(sx, sy);
                }
                else if (pr.sporeBurst) spawnEnemySporeBurst(pr.x, pr.y, pr.damage, pr.color);
                else if (pr.healsAlly) dropMissedSyringe(pr, pr.x - pr.vx / spd * 6.0f, pr.y - pr.vy / spd * 6.0f);
                else {
                    if (pr.slimeSplatter) spawnSlimeSplatter(pr.x, pr.y, !pr.fromPlayer);
                    spawnParticles(pr.x, pr.y, pr.color, 3);
                }
                if (!pr.fromPlayer) blockEnemyShooter(pr);
                pr.alive = false;
                continue;
            }
        }
        pr.x = nx; pr.y = ny;

        if (pr.fromPlayer) {
            // Crate collision
            bool consumed = false;
            for (auto& c : g_game.crates) {
                if (!c.alive) continue;
                const float pad = pr.boomerang ? 3.0f : 1.0f;
                const float hw = 8.0f + pad, hh = 8.0f + pad;
                const float dx = pr.x - c.x, dy = pr.y - c.y;
                if (std::fabs(dx) >= hw || std::fabs(dy) >= hh) continue;
                if (!pr.fromRemoteEvent && !pr.slimeSplatter) smashCrate(c);
                if (pr.bouncesLeft > 0) {
                    pr.bouncesLeft--;
                    if (hw - std::fabs(dx) < hh - std::fabs(dy)) {
                        float dir = dx > 0.0f ? 1.0f : (dx < 0.0f ? -1.0f : (pr.vx < 0.0f ? 1.0f : -1.0f));
                        pr.vx = dir * std::fabs(pr.vx);
                        pr.x = c.x + dir * (hw + 1.0f);
                    } else {
                        float dir = dy > 0.0f ? 1.0f : (dy < 0.0f ? -1.0f : (pr.vy < 0.0f ? 1.0f : -1.0f));
                        pr.vy = dir * std::fabs(pr.vy);
                        pr.y = c.y + dir * (hh + 1.0f);
                    }
                    if (pr.boomerang && pr.bouncesLeft <= 0) { pr.returning = true; pr.hitUids.clear(); }
                } else if (pr.boomerang) {
                    pr.returning = true;
                    pr.hitUids.clear();
                } else {
                    const float spd = std::max(1.0f, std::hypot(pr.vx, pr.vy));
                    if (pr.starBomb) triggerStarBomb(pr.x, pr.y, pr.fromRemoteEvent);
                    else if (pr.starShatter) {
                        const float sx = pr.x - pr.vx / spd * 4.0f, sy = pr.y - pr.vy / spd * 4.0f;
                        spawnStarShatterShards(sx, sy, pr.ownerId);
                        if (!pr.fromRemoteEvent) openSecretWallAt(sx, sy);
                    }
                    else if (pr.healsAlly) dropMissedSyringe(pr, pr.x - pr.vx / spd * 6.0f, pr.y - pr.vy / spd * 6.0f);
                    else {
                        if (pr.slimeSplatter) spawnSlimeSplatter(pr.x, pr.y, false);
                        spawnParticles(pr.x, pr.y, pr.color, 3);
                    }
                    pr.alive = false;
                    consumed = true;
                }
                break;
            }
            if (consumed) continue;

            // Syringe heals allies
            if (pr.healsAlly) {
                bool healed = false;
                for (auto& lp : g_game.localPlayers) {
                    if (lp.state.id == pr.ownerId || lp.state.downed) continue;
                    if (dist2(pr.x, pr.y, lp.state.x, lp.state.y) < 14.0f) {
                        lp.state.hp = std::min(lp.state.maxHp, lp.state.hp + pr.healAmount);
                        g_audio.playSfx(SfxId::Heal);
                        spawnParticles(lp.state.x, lp.state.y, 0x66ffd9, 10);
                        showToast("Healed " + lp.state.name + " (+" + std::to_string(pr.healAmount) + " HP)!", 0x66ffd9);
                        healed = true;
                        break;
                    }
                }
                if (!healed && !g_localCoopActive && g_net.mode != Net::Mode::Solo && g_game.currentRoom &&
                    pr.ownerId == g_game.localPlayers[0].state.id) {
                    for (const auto& kv : g_game.remotePlayers) {
                        const auto& al = kv.second.snap;
                        if (al.downed || al.gx != g_game.currentRoom->gx || al.gy != g_game.currentRoom->gy) continue;
                        if (dist2(pr.x, pr.y, al.x, al.y) < 14.0f) {
                            Net::Json ev = Net::Json::object();
                            ev.set("peerId", pr.ownerId);
                            ev.set("gx", g_game.currentRoom->gx); ev.set("gy", g_game.currentRoom->gy);
                            ev.set("kind", "heal"); ev.set("targetId", kv.first); ev.set("amount", pr.healAmount);
                            g_net.broadcastInteract(ev);
                            g_audio.playSfx(SfxId::Heal);
                            spawnParticles(al.x, al.y, 0x66ffd9, 10);
                            showToast("Healed " + al.name + " (+" + std::to_string(pr.healAmount) + " HP)!", 0x66ffd9);
                            healed = true;
                            break;
                        }
                    }
                }
                if (healed) pr.alive = false;
                continue;
            }

            if (pr.fromRemoteEvent) continue;

            // Crystal Guardian shield orbs reflect shots
            bool reflected = false;
            if (!pr.boomerang) {
                for (auto& e : g_game.enemies) {
                    if (!e.alive) continue;
                    float ox[3], oy[3], oa[3];
                    int n = getCrystalShieldOrbs(e, ox, oy, oa);
                    for (int k = 0; k < n; ++k) {
                        if (dist2(pr.x, pr.y, ox[k], oy[k]) >= 9.0f) continue;
                        float na = std::atan2(oy[k] - e.y, ox[k] - e.x);
                        float nvx = std::cos(na), nvy = std::sin(na);
                        float dot = pr.vx * nvx + pr.vy * nvy;
                        if (dot < 0.0f) { pr.vx -= 2.0f * dot * nvx; pr.vy -= 2.0f * dot * nvy; }
                        else { pr.vx = -pr.vx; pr.vy = -pr.vy; }
                        pr.fromPlayer = false;
                        pr.ownerId = "enemy";
                        pr.damage = 1.0f;
                        pr.color = 0x6ef3ff;
                        pr.lifeMs = std::max(pr.lifeMs, 1800.0f);
                        pr.hitUids.clear();
                        pr.x = ox[k] + nvx * 10.0f; pr.y = oy[k] + nvy * 10.0f;
                        g_audio.playSfx(SfxId::Hit);
                        spawnParticles(ox[k], oy[k], 0x6ef3ff, 5);
                        reflected = true;
                        break;
                    }
                    if (reflected) break;
                }
            }
            if (reflected) continue;

            // Bubbles trap enemy bullets
            if (pr.bubbles) {
                bool trapped = false;
                for (auto& ep : g_game.projectiles) {
                    if (ep.fromPlayer || !ep.alive || ep.bubbled) continue;
                    if (dist2(pr.x, pr.y, ep.x, ep.y) < 12.0f) {
                        ep.bubbled = true;
                        ep.vx = ep.vy = 0.0f;
                        ep.lifeMs = 2000.0f;
                        spawnParticles(ep.x, ep.y, 0x6ef3ff, 4);
                        trapped = true;
                        break;
                    }
                }
                if (trapped) { pr.alive = false; continue; }
            }

            // Enemy hit
            bool gone = false;
            for (auto& e : g_game.enemies) {
                if (!e.alive || pr.hitUids.count(e.uid)) continue;
                if (dist2(pr.x, pr.y, e.x, e.y) >= (e.isBoss ? 18.0f : 11.0f)) continue;
                pr.hitUids.insert(e.uid);
                if (pr.textureKey == "proj_arrow") g_audio.playSfx(SfxId::ArrowHit);
                if (pr.slows) e.slowedMs = 3000.0f;
                if (pr.freezes) {
                    if (e.isBoss) e.frostSlowMs = 2500.0f;
                    else { e.frozenMs = 1000.0f; e.iceHits = 0; }
                }
                if (pr.bubbles && !e.isBoss) {
                    e.bubbledMs = 1500.0f;
                    float pa = std::atan2(pr.vy, pr.vx);
                    e.bubbleDriftVx = std::cos(pa) * 14.0f;
                    e.bubbleDriftVy = std::sin(pa) * 14.0f;
                }
                if (pr.burns) {
                    e.burningMs = 3000.0f; e.burnTickMs = 0.0f;
                    spawnParticles(e.x, e.y, 0xff6b35, 5);
                }
                if (pr.slimeSplatter) spawnSlimeSplatter(e.x, e.y, false);
                float dmg = pr.damage;
                if (pr.cometBoost) dmg += std::floor(dist2(pr.startX, pr.startY, pr.x, pr.y) / 45.0f);
                float hx = pr.x, hy = pr.y;
                std::string uid = e.uid;
                float ex = e.x, ey = e.y;
                bool boss = e.isBoss;
                if (pr.starBomb) triggerStarBomb(hx, hy);
                else damageEnemy(e, dmg);
                if (pr.starShatter) spawnStarShatterShards(hx, hy, pr.ownerId, uid);
                if (pr.voidRift) spawnVoidUnderneath(ex, ey, boss ? 22.0f : 15.0f);
                if (pr.shockBlast) spawnShockExplosion(hx, hy, uid);
                if (pr.splitSpore) {
                    float nx2 = hx - ex, ny2 = hy - ey;
                    float nl = std::max(0.001f, std::hypot(nx2, ny2));
                    float ux = nx2 / nl, uy = ny2 / nl;
                    float dot = pr.vx * ux + pr.vy * uy;
                    float rvx = dot < 0.0f ? pr.vx - 2.0f * dot * ux : -pr.vx;
                    float rvy = dot < 0.0f ? pr.vy - 2.0f * dot * uy : -pr.vy;
                    spawnMushroomSplitSpores(hx, hy, std::atan2(rvy, rvx), pr.color, pr.ownerId, uid);
                }
                if (!pr.boomerang) { pr.alive = false; gone = true; }
                break;
            }
            if (gone) continue;
            if (pr.alive && hitNyarlathotepArm(pr.x, pr.y, 10.0f, pr.damage) && !pr.boomerang) pr.alive = false;
        } else {
            if (pr.bubbled) continue;
            bool done = false;
            for (auto& lp : g_game.localPlayers) {
                if (lp.state.downed) continue;
                float d = dist2(pr.x, pr.y, lp.state.x, lp.state.y);
                if (StatusEffects::has(lp.state.statusEffects, StatusEffectId::Starward) && d < 15.0f) {
                    pr.fromPlayer = true;
                    pr.ownerId = lp.state.id;
                    pr.vx *= -1.45f; pr.vy *= -1.45f;
                    pr.lifeMs = 1400.0f;
                    pr.hitUids.clear();
                    pr.color = 0x6ef3ff;
                    g_audio.playSfx(SfxId::Swing);
                    spawnParticles(pr.x, pr.y, 0x6ef3ff, 4);
                    done = true;
                    break;
                }
                if (d < 10.0f) {
                    for (auto& e : g_game.enemies) if (e.uid == pr.shooterUid) e.blockedShots = 0;
                    if (pr.hasInflictEffect) StatusEffects::add(lp.state.statusEffects, pr.inflictEffect, pr.inflictDurationMs > 0.0f ? pr.inflictDurationMs : 2500.0f);
                    if (pr.slimeSplatter) spawnSlimeSplatter(pr.x, pr.y, true);
                    if (pr.sporeBurst) spawnEnemySporeBurst(pr.x, pr.y, pr.damage, pr.color);
                    damagePlayer(lp, static_cast<int>(pr.damage), false, true);
                    pr.alive = false;
                    done = true;
                    break;
                }
            }
            if (done) continue;
            for (auto& sk : g_game.skeletons) {
                if (!sk.alive || dist2(pr.x, pr.y, sk.x, sk.y) >= 9.0f) continue;
                damageSkeleton(sk, pr.damage);
                pr.alive = false;
                break;
            }
        }
    }
}

void updateGrapples(float dt) {
    for (auto& a : g_game.localPlayers) {
        if (a.grappleMs <= 0.0f) continue;
        a.grappleMs -= dt;
        float t = 1.0f - std::max(0.0f, a.grappleMs) / a.grappleDurMs;
        float e = t; // linear: constant pull speed
        a.state.x = a.grappleFromX + (a.grappleToX - a.grappleFromX) * e;
        a.state.y = a.grappleFromY + (a.grappleToY - a.grappleFromY) * e;
        if (a.grappleTargetUid.empty()) { // flying along a line: enemies are hit, and flash, as the player passes through them
            for (auto& e2 : g_game.enemies) {
                if (!e2.alive || std::find(a.grapplePathHit.begin(), a.grapplePathHit.end(), &e2) != a.grapplePathHit.end()) continue;
                if (dist2(e2.x, e2.y, a.state.x, a.state.y) <= (e2.isBoss ? 18.0f : 14.0f)) {
                    a.grapplePathHit.push_back(&e2);
                    damageEnemy(e2, 2.0f, true, a.grappleAngle);
                }
            }
        }
        if (a.grappleMs > 0.0f) continue;
        a.state.x = a.grappleToX; a.state.y = a.grappleToY;
        g_audio.setGrappleReelActive(false);
        ActiveEnemy* direct = nullptr;
        if (!a.grappleTargetUid.empty())
            for (auto& e2 : g_game.enemies) if (e2.alive && e2.uid == a.grappleTargetUid) { direct = &e2; break; }
        // Launched along a line (no enemy target): every enemy on or near that line is hit once
        std::vector<const ActiveEnemy*>& pathHit = a.grapplePathHit;
        if (a.grappleTargetUid.empty()) {
            const float sdx = a.grappleToX - a.grappleFromX, sdy = a.grappleToY - a.grappleFromY;
            const float segSq = sdx * sdx + sdy * sdy;
            for (auto& e2 : g_game.enemies) {
                if (!e2.alive || std::find(pathHit.begin(), pathHit.end(), &e2) != pathHit.end()) continue;
                float t = segSq > 0.0f ? std::clamp(((e2.x - a.grappleFromX) * sdx + (e2.y - a.grappleFromY) * sdy) / segSq, 0.0f, 1.0f) : 0.0f;
                if (dist2(e2.x, e2.y, a.grappleFromX + sdx * t, a.grappleFromY + sdy * t) <= (e2.isBoss ? 18.0f : 14.0f)) {
                    pathHit.push_back(&e2);
                    damageEnemy(e2, 2.0f, true, a.grappleAngle);
                }
            }
        }
        if (direct) {
            g_audio.playSfx(SfxId::HeavySlam);
            float bx = direct->x, by = direct->y;
            damageEnemy(*direct, 2.0f, true, a.grappleAngle);
            for (auto& e2 : g_game.enemies) {
                if (&e2 == direct || !e2.alive) continue;
                float d = dist2(bx, by, e2.x, e2.y);
                if (d <= 26.0f) damageEnemy(e2, 2.0f, true, d > 2.0f ? std::atan2(e2.y - by, e2.x - bx) : a.grappleAngle);
            }
        } else if (a.grappleTargetUid.empty() && a.grappleWallHit) {
            bool slammed = false;
            for (auto& e2 : g_game.enemies) {
                if (!e2.alive || std::find(pathHit.begin(), pathHit.end(), &e2) != pathHit.end()) continue;
                float d = dist2(a.grappleHookX, a.grappleHookY, e2.x, e2.y);
                if (d <= 28.0f) {
                    damageEnemy(e2, 2.0f, true, d > 2.0f ? std::atan2(e2.y - a.grappleHookY, e2.x - a.grappleHookX) : a.grappleAngle);
                    slammed = true;
                }
            }
            if (slammed) { g_audio.playSfx(SfxId::HeavySlam); spawnParticles(a.state.x, a.state.y, 0xcbd5e1, 6); }
        }
    }
}

namespace {

constexpr float SKELETON_REPATH_MS = 150.0f;

bool skeletonNearHazard(float x, float y, float r) {
    for (const auto& h : g_game.hazards)
        if (std::fabs(x - h.x) < r && std::fabs(y - h.y) < r) return true;
    return false;
}

// Centres of everything skeletons treat as an obstacle: walls, room pillars, crates and push blocks
void collectSkeletonObstacles(std::vector<std::pair<float, float>>& out) {
    for (const auto& t : g_game.solidWallTiles) out.emplace_back(t.first * 16.0f + 8.0f, t.second * 16.0f + 8.0f);
    if (g_game.currentRoom) {
        for (const auto& pil : g_game.currentRoom->pillars) out.emplace_back(pil.tx * 16.0f + 16.0f, pil.ty * 16.0f + 16.0f);
        for (const auto& blk : g_game.currentRoom->puzzleBlocks) out.emplace_back(blk.tx * 16.0f + 8.0f, blk.ty * 16.0f + 8.0f);
    }
    for (const auto& c : g_game.crates) if (c.alive) out.emplace_back(c.x, c.y);
}

bool hasClearSkeletonLine(const std::vector<std::pair<float, float>>& obs, float x1, float y1, float x2, float y2, bool avoidHazards) {
    if (avoidHazards && skeletonNearHazard(x2, y2, 11.0f)) return false;
    float dist = dist2(x1, y1, x2, y2);
    if (dist <= 6.0f) return true;
    int steps = static_cast<int>(std::ceil(dist / 6.0f));
    float maxX = static_cast<float>(g_game.roomWidthPx) - 20.0f;
    float maxY = static_cast<float>(g_game.roomHeightPx) - 20.0f;
    for (int s = 1; s < steps; ++s) {
        float t = static_cast<float>(s) / static_cast<float>(steps);
        float px = x1 + (x2 - x1) * t, py = y1 + (y2 - y1) * t;
        if (px < 20.0f || px > maxX || py < 20.0f || py > maxY) return false;
        for (const auto& o : obs)
            if (std::fabs(px - o.first) < 11.0f && std::fabs(py - o.second) < 11.0f) return false;
        if (avoidHazards && skeletonNearHazard(px, py, 11.0f)) return false;
    }
    return true;
}

// Mirrors Phaser getSkeletonPathWaypoint: straight line when clear, else 8-direction BFS on a 16px grid
void skeletonWaypoint(float fromX, float fromY, float toX, float toY, bool avoidHazards, float& outX, float& outY, bool& direct) {
    std::vector<std::pair<float, float>> obs;
    collectSkeletonObstacles(obs);
    direct = true;
    outX = toX; outY = toY;
    if (hasClearSkeletonLine(obs, fromX, fromY, toX, toY, avoidHazards)) return;

    const int cols = std::max(11, static_cast<int>(std::lround(g_game.roomWidthPx / 16.0f)));
    const int rows = std::max(11, static_cast<int>(std::lround(g_game.roomHeightPx / 16.0f)));
    std::vector<uint8_t> blocked(static_cast<size_t>(cols * rows), 0);
    for (int ty = 0; ty < rows; ++ty)
        for (int tx = 0; tx < cols; ++tx)
            if (tx == 0 || tx == cols - 1 || ty == 0 || ty == rows - 1) blocked[ty * cols + tx] = 1;
    auto mark = [&](float wx, float wy) {
        int tx = std::max(0, std::min(cols - 1, static_cast<int>(std::floor(wx / 16.0f))));
        int ty = std::max(0, std::min(rows - 1, static_cast<int>(std::floor(wy / 16.0f))));
        blocked[ty * cols + tx] = 1;
    };
    for (const auto& o : obs) mark(o.first, o.second);
    if (avoidHazards) for (const auto& h : g_game.hazards) mark(h.x, h.y);

    auto cl = [](int v, int lo, int hi) { return std::max(lo, std::min(hi, v)); };
    int sx = cl(static_cast<int>(std::floor(fromX / 16.0f)), 1, cols - 2);
    int sy = cl(static_cast<int>(std::floor(fromY / 16.0f)), 1, rows - 2);
    int gx = cl(static_cast<int>(std::floor(toX / 16.0f)), 1, cols - 2);
    int gy = cl(static_cast<int>(std::floor(toY / 16.0f)), 1, rows - 2);
    if (sx == gx && sy == gy) return;

    std::vector<int> parent(static_cast<size_t>(cols * rows), -1);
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
            if ((nIdx != goalIdx || avoidHazards) && blocked[nIdx]) continue;
            if (d[0] != 0 && d[1] != 0 && (blocked[cy * cols + nx] || blocked[ny * cols + cx])) continue;
            if (parent[nIdx] != -1) continue;
            parent[nIdx] = cur;
            queue.push_back(nIdx);
            int h = std::abs(nx - gx) + std::abs(ny - gy);
            if (h < bestDist) { bestDist = h; bestIdx = nIdx; }
        }
    }
    int trace = found ? goalIdx : bestIdx;
    if (trace == startIdx) {
        if (avoidHazards) { outX = fromX; outY = fromY; direct = false; }
        return;
    }
    while (parent[trace] != startIdx && parent[trace] != -1) trace = parent[trace];
    direct = false;
    outX = static_cast<float>(trace % cols) * 16.0f + 8.0f;
    outY = static_cast<float>(trace / cols) * 16.0f + 8.0f;
}

void skeletonPathTo(ActiveSkeleton& sk, float toX, float toY, float dt, float& wx, float& wy) {
    sk.pathTimerMs -= dt;
    if (sk.pathTimerMs <= 0.0f || dist2(sk.pathGoalX, sk.pathGoalY, toX, toY) > 12.0f) {
        sk.pathTimerMs = SKELETON_REPATH_MS;
        sk.pathGoalX = toX; sk.pathGoalY = toY;
        skeletonWaypoint(sk.x, sk.y, toX, toY, true, sk.pathWpX, sk.pathWpY, sk.pathDirect);
    }
    wx = sk.pathDirect ? toX : sk.pathWpX;
    wy = sk.pathDirect ? toY : sk.pathWpY;
}

} // namespace

void updateSummonedSkeletons(float dt) {
    float sec = dt / 1000.0f;
    g_game.skeletons.erase(std::remove_if(g_game.skeletons.begin(), g_game.skeletons.end(),
                                          [](const ActiveSkeleton& s) { return !s.alive; }), g_game.skeletons.end());
    for (auto& sk : g_game.skeletons) {
        sk.hitFlashMs = std::max(0.0f, sk.hitFlashMs - dt);
        sk.attackCooldownMs = std::max(0.0f, sk.attackCooldownMs - dt);

        LocalPlayerActor* owner = findLocalOwner(sk.ownerId);
        if (!owner) owner = &g_game.curActor();
        if (owner->state.downed) continue;

        ActiveEnemy* tgt = nullptr;
        float bd = 1e9f;
        for (auto& e : g_game.enemies) {
            if (!e.alive) continue;
            float d = dist2(sk.x, sk.y, e.x, e.y);
            if (d < bd) { bd = d; tgt = &e; }
        }

        float mvx = 0.0f, mvy = 0.0f;
        float formA = (static_cast<float>(sk.formationIndex) * PI_F) / 2.0f;
        if (tgt) {
            float dx = std::max(22.0f, std::min(std::max(22.0f, static_cast<float>(g_game.roomWidthPx) - 22.0f), tgt->x + std::cos(formA) * 11.0f));
            float dy = std::max(22.0f, std::min(std::max(22.0f, static_cast<float>(g_game.roomHeightPx) - 22.0f), tgt->y + std::sin(formA) * 11.0f));
            float wpx, wpy;
            skeletonPathTo(sk, dx, dy, dt, wpx, wpy);
            float wd = dist2(sk.x, sk.y, wpx, wpy);
            float ma = std::atan2(wpy - sk.y, wpx - sk.x);
            float aa = std::atan2(tgt->y - sk.y, tgt->x - sk.x);
            sk.flipX = std::cos(aa) < 0.0f;
            if (bd > 12.0f && wd > 2.0f) { mvx = std::cos(ma) * 72.0f; mvy = std::sin(ma) * 72.0f; }
            if (bd <= (tgt->isBoss ? 22.0f : 17.0f) && sk.attackCooldownMs <= 0.0f) {
                sk.attackCooldownMs = 650.0f;
                damageEnemy(*tgt, 2.0f, true, aa);
                spawnParticles(tgt->x, tgt->y, 0xc084fc, 3);
            }
        } else {
            float tx = std::max(22.0f, std::min(std::max(22.0f, static_cast<float>(g_game.roomWidthPx) - 22.0f), owner->state.x + std::cos(formA) * 18.0f));
            float ty = std::max(22.0f, std::min(std::max(22.0f, static_cast<float>(g_game.roomHeightPx) - 22.0f), owner->state.y + std::sin(formA) * 18.0f));
            float d = dist2(sk.x, sk.y, tx, ty);
            if (d > 6.0f) {
                float wpx, wpy;
                skeletonPathTo(sk, tx, ty, dt, wpx, wpy);
                float wd = dist2(sk.x, sk.y, wpx, wpy);
                if (wd > 2.0f) {
                    float a = std::atan2(wpy - sk.y, wpx - sk.x);
                    sk.flipX = std::cos(a) < 0.0f;
                    float spd = std::min(86.0f, 38.0f + d * 1.4f);
                    mvx = std::cos(a) * spd; mvy = std::sin(a) * spd;
                }
            }
        }

        for (const auto& other : g_game.skeletons) {
            if (&other == &sk || !other.alive) continue;
            float dx = sk.x - other.x, dy = sk.y - other.y;
            float d = std::hypot(dx, dy);
            if (d < 14.0f) {
                float pa = d > 0.01f ? std::atan2(dy, dx) : formA;
                float strength = ((14.0f - d) / 14.0f) * 58.0f;
                mvx += std::cos(pa) * strength; mvy += std::sin(pa) * strength;
            }
        }

        auto inHazard = [](float hx, float hy) { return skeletonNearHazard(hx, hy, 10.0f); };
        if (!g_game.hazards.empty() && (mvx != 0.0f || mvy != 0.0f) && !inHazard(sk.x, sk.y)) {
            auto sgn = [](float v) { return v > 0.0f ? 1.0f : (v < 0.0f ? -1.0f : 0.0f); };
            float probeX = sk.x + sgn(mvx) * 6.0f, probeY = sk.y + sgn(mvy) * 6.0f;
            if (mvx != 0.0f && inHazard(probeX, sk.y)) mvx = 0.0f;
            if (mvy != 0.0f && inHazard(sk.x, probeY)) mvy = 0.0f;
            if (mvx != 0.0f && mvy != 0.0f && inHazard(probeX, probeY)) { mvx = 0.0f; mvy = 0.0f; }
        }

        sk.x += mvx * sec;
        sk.y += mvy * sec;
        resolveCircleWalls(sk.x, sk.y, 5.0f, true);
    }
}

void updateCometTrail(float dt) {
    for (int i = static_cast<int>(g_game.cometNodes.size()) - 1; i >= 0; --i) {
        auto& cn = g_game.cometNodes[i];
        cn.lifeMs -= dt;
        if (cn.lifeMs <= 0.0f) { g_game.cometNodes.erase(g_game.cometNodes.begin() + i); continue; }
        for (auto& e : g_game.enemies) {
            if (e.alive && !cn.hitUids.count(e.uid) && dist2(cn.x, cn.y, e.x, e.y) <= (e.isBoss ? 18.0f : 13.0f)) {
                cn.hitUids.insert(e.uid);
                spawnParticles(e.x, e.y, 0xffe066, 3);
                damageEnemy(e, 2.0f);
            }
        }
    }
}

void updateSlimeSplatters(float dt) {
    for (int i = static_cast<int>(g_game.slimeSplatters.size()) - 1; i >= 0; --i) {
        auto& sp = g_game.slimeSplatters[i];
        sp.lifeMs -= dt;
        if (sp.lifeMs <= 0.0f) { g_game.slimeSplatters.erase(g_game.slimeSplatters.begin() + i); continue; }
        if (sp.fromEnemy) {
            for (auto& lp : g_game.localPlayers) {
                if (!lp.state.downed && dist2(sp.x, sp.y, lp.state.x, lp.state.y) < sp.radius) {
                    StatusEffects::add(lp.state.statusEffects, StatusEffectId::Sluggish, 800.0f);
                }
            }
        } else {
            for (auto& e : g_game.enemies) {
                if (e.alive && dist2(sp.x, sp.y, e.x, e.y) < sp.radius) {
                    e.slowedMs = std::max(e.slowedMs, 600.0f);
                }
            }
        }
    }
}

void updateFxList(float dt) {
    float sec = dt / 1000.0f;
    for (int i = static_cast<int>(g_game.fxList.size()) - 1; i >= 0; --i) {
        auto& fx = g_game.fxList[i];
        fx.lifeMs -= dt;
        if (fx.kind == TransientFx::Kind::Particle) {
            fx.x += fx.vx * sec;
            fx.y += fx.vy * sec;
        }
        if (fx.lifeMs <= 0.0f) {
            if (fx.kind == TransientFx::Kind::Decoy) triggerStarBomb(fx.x, fx.y, fx.visualOnlyBomb, false);
            g_game.fxList.erase(g_game.fxList.begin() + i);
        }
    }
}

bool replayRemoteItemFx(const Net::Json& ev, const std::string& ownerId) {
    std::string wid = ev.get("weaponId").asString("");
    float x = static_cast<float>(ev.get("x").asNumber(88.0));
    float y = static_cast<float>(ev.get("y").asNumber(88.0));
    const bool hasT = ev.has("tx") && ev.has("ty");
    float tx = static_cast<float>(ev.get("tx").asNumber(x));
    float ty = static_cast<float>(ev.get("ty").asNumber(y));
    struct Simple { const char* id; SfxId sfx; uint32_t col; int n; };
    static const Simple simple[] = {
        { "heartdew_potion", SfxId::Heal, 0xff5d8f, 8 },   { "fairy_dust", SfxId::Heal, 0x66ffd9, 6 },
        { "moonmilk", SfxId::Pickup, 0x70f8ff, 6 },        { "starlight_brew", SfxId::Heal, 0x6ef3ff, 10 },
        { "starlight_flask", SfxId::Heal, 0xffe066, 14 },  { "everheart_elixir", SfxId::Heal, 0xff75c3, 12 },
        { "titan_shroom", SfxId::Unlock, 0xff9f1c, 14 },   { "lucky_backpack", SfxId::Unlock, 0xffe066, 12 },
        { "gravity_jar", SfxId::Unlock, 0x7c3aed, 16 },    { "firebreathing", SfxId::Heal, 0xff7a1a, 12 },
    };
    for (const auto& s : simple) {
        if (wid == s.id) { g_audio.playSfx(s.sfx); spawnParticles(x, y, s.col, s.n); return true; }
    }
    if (wid == "chrono_hourglass") {
        g_audio.playSfx(SfxId::Unlock);
        for (const auto& e : g_game.enemies) if (e.alive) spawnParticles(e.x, e.y, 0x6ef3ff, 6);
        return true;
    }
    if (wid == "pocket_watch") {
        g_audio.playSfx(SfxId::Unlock);
        spawnParticles(x, y, 0xffd275, 12);
        g_game.timeWarpMs = 5000.0f;
        return true;
    }
    if (wid == "blink_scroll" || wid == "swap_orb") {
        g_audio.playSfx(SfxId::Pickup);
        spawnParticles(x, y, wid == "blink_scroll" ? 0xc084fc : 0xf49ac1, 10);
        if (hasT) spawnParticles(tx, ty, 0x6ef3ff, wid == "blink_scroll" ? 12 : 10);
        return true;
    }
    if (wid == "grappling_hook") {
        if (!hasT) return true;
        fxGrappleLine(x, y, tx, ty);
        if (ev.get("roll").asInt(0) != 0) spawnParticles(tx, ty, 0xcbd5e1, 6);
        g_audio.playSfx(SfxId::GrappleHit);
        return true;
    }
    if (wid == "meteor_whistle") {
        fxMeteor(x, y, nullptr);
        return true;
    }
    if (wid == "tiny_comet") {
        for (int i = 0; i < 12; ++i) {
            std::string oid = ownerId;
            fxDelay(i * 20.0f, [oid]() {
                float px, py;
                if (!ownerPosition(oid, px, py)) return;
                float cx = px + static_cast<float>((std::rand() % 41) - 20) * 0.1f;
                float cy = py + static_cast<float>((std::rand() % 41) - 20) * 0.1f;
                fxSpawn(700.0f, 400.0f, 0, [=](float t) {
                    float a = 1.0f - fxProg(t, 0.0f, 400.0f);
                    g_gfx.fillCircle(cx, cy, 2.8f, 0xffd275, 0.35f * a);
                    g_gfx.fillCircle(cx, cy, 1.6f, 0xffe066, 0.9f * a);
                    g_gfx.fillCircle(cx, cy, 0.8f, 0xffffff, 0.95f * a);
                });
            });
        }
        return true;
    }
    if (wid == "decoy_plush") {
        g_audio.playSfx(SfxId::Pickup);
        fxDecoyPlush(x, y, true);
        return true;
    }
    if (wid == "chaos_dice") {
        fxChaosDice(x, y);
        int roll = static_cast<int>(ev.get("roll").asInt(0));
        if (roll == 0) {
            fxRing(x, y, 10.0f, 72.0f, 0x66ffd9, 0.16f, 0x66ffd9, 1.8f, 0.95f, 320.0f);
            spawnParticles(x, y, 0x66ffd9, 10);
            g_audio.playSfx(SfxId::Heal);
        } else if (roll == 1) {
            fxRing(x, y, 6.0f, 26.0f, 0xffe066, 0.25f, 0xffe066, 1.8f, 0.95f, 240.0f);
            spawnParticles(x, y, 0xffe066, 8);
            g_audio.playSfx(SfxId::Shoot);
        } else if (roll == 2) {
            fxRing(x, y, 8.0f, 30.0f, 0xff75c3, 0.22f, 0xff75c3, 1.8f, 0.95f, 340.0f);
            spawnParticles(x, y, 0xff75c3, 12);
            spawnParticles(x, y, 0xffe066, 6);
            g_audio.playSfx(SfxId::Heal);
        } else if (roll == 3 && hasT) {
            fxSkyBolt(tx, ty);
            spawnParticles(tx, ty, 0x6ef3ff, 14);
            g_audio.playSfx(SfxId::Explosion);
        }
        return true;
    }
    return false;
}

} // namespace GameSceneMod
