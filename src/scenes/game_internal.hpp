#pragma once
#include "core/audio.hpp"
#include "core/input.hpp"
#include "core/rng.hpp"
#include "core/save.hpp"
#include "core/types.hpp"
#include "data/biomes.hpp"
#include "data/enemies.hpp"
#include "data/items.hpp"
#include "data/palettes.hpp"
#include "data/pets.hpp"
#include "data/room_templates.hpp"
#include "data/weapons.hpp"
#include "game/dungeon_gen.hpp"
#include "game/inventory.hpp"
#include "game/status_effects.hpp"
#include "gfx/renderer.hpp"
#include "net/net.hpp"
#include "scenes/scene_manager.hpp"
#include "scenes/virtual_keyboard.hpp"
#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace GameSceneMod {

constexpr float ROOM_ENTRY_GRACE_MS = 500.0f;
constexpr float ENEMY_SPAWN_IN_MS = 500.0f;
// Floor 1-6 bosses each play their own, longer entrance (Nyarlathotep never spawns in).
constexpr float BOSS_SPAWN_IN_MS = 1600.0f;

struct ActiveEnemy {
    std::string uid;
    std::string defId;
    float x = 88.0f, y = 88.0f;
    float vx = 0.0f, vy = 0.0f;
    float hp = 4.0f, maxHp = 4.0f;
    float speed = 44.0f;
    int damage = 1;
    EnemyAIBehavior behavior = EnemyAIBehavior::Chase;
    bool isElite = false;
    bool isBoss = false;
    bool alive = true;
    bool flipX = false;
    bool immovable = false;
    float spawnInMs = 0.0f; // > 0 while fading in: inert and untouchable
    float spawnTotalMs = ENEMY_SPAWN_IN_MS; // full length of this enemy's spawn-in

    float aiTimerMs = 500.0f;
    float attackCooldownMs = 2000.0f;
    float windupMs = 0.0f;
    float idleMs = 0.0f;
    float dashingMs = 0.0f;
    float dashVx = 0.0f, dashVy = 0.0f;

    float slowedMs = 0.0f;
    float slowFxMs = 0.0f;
    float frostSlowMs = 0.0f;
    float windSlowMs = 0.0f;
    float frozenMs = 0.0f;
    int iceHits = 0;
    float bubbledMs = 0.0f;
    float timeFrozenMs = 0.0f; // Chrono Hourglass: frozen in place, no bubble, damage does not release it
    float bubbleDriftVx = 0.0f, bubbleDriftVy = 0.0f;
    float burningMs = 0.0f;
    float burnTickMs = 0.0f;
    float burnFxMs = 0.0f;
    float hitFlashMs = 0.0f;
    uint32_t tintRgb = 0xffffff;
    bool hasTint = false;

    int phase = 1;
    int bossStep = 0;
    float shieldAngle = 0.0f;
    int blockedShots = 0;
    float repositionMs = 0.0f;
    int repositionDir = 1;
    int attackBurstLeft = 0;
    float attackBurstTimerMs = 0.0f;
    int attackPhase = 0;
    float telegraphMs = 0.0f;
    int telegraphKind = 0;
    bool dashRingOnEnd = false;
    float oozeTrailMs = 0.0f;

    // Network follower interpolation
    float targetX = 88.0f, targetY = 88.0f;
    float targetVx = 0.0f, targetVy = 0.0f;
    float syncedHp = -1.0f;
    uint32_t netTint = 0;
    float lastLocalHitAgoMs = 9999.0f;
};

struct ActiveProjectile {
    std::string uid;
    bool fromPlayer = true;
    std::string ownerId;
    std::string shooterUid;
    float x = 0.0f, y = 0.0f;
    float vx = 0.0f, vy = 0.0f;
    float damage = 1.0f;
    uint32_t color = 0xffffff;
    float lifeMs = 1600.0f;
    float scale = 1.0f;
    float rotation = 0.0f;
    float spinSpeed = 0.0f;
    bool rotateToVelocity = false;
    std::string textureKey = "proj_orb";

    bool homing = false;
    bool boomerang = false;
    bool returning = false;
    int bouncesLeft = 0;
    bool slows = false;
    bool freezes = false;
    bool bubbles = false;
    bool burns = false;
    bool cometBoost = false;
    bool slimeSplatter = false;
    bool splitSpore = false;
    bool starShatter = false;
    bool voidRift = false;
    bool shockBlast = false;
    bool starBomb = false;
    bool lunarDisc = false;
    float lunarSliceMs = 0.0f;
    bool isMusicNote = false;
    float floatPhase = 0.0f;
    bool healsAlly = false;
    int healAmount = 3;
    float wobbleAmp = 0.0f;
    float wobbleFreq = 0.0f;
    float wobblePhase = 0.0f;
    float accel = 0.0f;
    float curveRate = 0.0f;
    bool sporeBurst = false;
    bool hasInflictEffect = false;
    StatusEffectId inflictEffect = StatusEffectId::Moonblessed;
    float inflictDurationMs = 0.0f;
    float startX = 0.0f, startY = 0.0f;
    std::set<std::string> hitUids;

    bool netSynced = false;
    bool fromRemoteEvent = false;
    bool bubbled = false;
    float frozenMs = 0.0f; // Chrono Hourglass: hangs in place (still hurts on contact) until this runs out
    float targetX = 0.0f, targetY = 0.0f;
    bool alive = true;
};

struct ActiveHazard {
    float x = 0.0f, y = 0.0f;
    float radius = 8.0f;
    float phase = 0.0f;
};

struct ActiveSpikeTrap {
    float x = 0.0f, y = 0.0f;
    int state = 0; // 0=idle, 1=armed, 2=extended
    float timerMs = 0.0f;
    bool hitThisCycle = false;
};

struct ActiveCrate {
    std::string key;
    float x = 0.0f, y = 0.0f;
    bool alive = true;
};

struct ActiveLoot {
    std::string uid;
    LootSpawnState::Kind kind = LootSpawnState::Kind::Shard;
    float x = 0.0f, y = 0.0f;
    std::string itemId;
    std::string bonusItemId;
    int uses = 0;
    int amount = 1;
    bool collected = false;
};

struct ActiveSkeleton {
    std::string uid;
    std::string staffInstanceId;
    std::string ownerId;
    float x = 0.0f, y = 0.0f;
    float hp = 10.0f, maxHp = 10.0f;
    float attackCooldownMs = 0.0f;
    float hitFlashMs = 0.0f;
    int formationIndex = 0;
    bool flipX = false;
    bool alive = true;
    float pathTimerMs = 0.0f; // cached BFS waypoint, refreshed on a short interval
    float pathGoalX = 0.0f, pathGoalY = 0.0f;
    float pathWpX = 0.0f, pathWpY = 0.0f;
    bool pathDirect = true;
};

struct ActivePet {
    const Data::PetDef* def = nullptr;
    float x = 88.0f, y = 88.0f, z = 0.0f;
    float animTimerMs = 0.0f;
    float hopTimerMs = 0.0f;
    float hopCooldownMs = 0.0f;
    float visualY = 0.0f;
    int frame = 0;
    bool isFlying = false;
    bool facingLeft = false;
    bool active = false;
    // Remote owners only: whether the owner was in the room last frame and where, to spot entering or a respawn jump
    bool ownerSeen = false;
    float lastOwnerX = 0.0f, lastOwnerY = 0.0f;
};

struct DoorZone {
    Direction dir = Direction::North;
    float x = 0.0f, y = 0.0f, w = 16.0f, h = 16.0f;
    int targetGx = -1, targetGy = -1;
    float spawnX = 88.0f, spawnY = 88.0f;
    bool isBossGate = false;
    bool isTestExit = false;
    bool isTutorialExit = false;
    bool isTutorialSkip = false;
};

struct TransientFx {
    enum class Kind : uint8_t { Particle, CircleRing, Line, SlashArc, Lightning, TextPop, Whip, Meteor, Decoy };
    Kind kind = Kind::Particle;
    float x = 0.0f, y = 0.0f;
    float x1 = 0.0f, y1 = 0.0f;
    float vx = 0.0f, vy = 0.0f;
    float r0 = 4.0f, r1 = 16.0f;
    float a0 = 0.0f, a1 = 0.0f;
    uint32_t color = 0xffffff;
    uint32_t color2 = 0xffffff;
    float lifeMs = 280.0f, maxLifeMs = 280.0f;
    std::string texKey;
    float scale = 1.0f;
    bool visualOnlyBomb = false;
    float s1 = -1.0f; // particle end scale (negative: constant scale)
};

// Scripted tween-style effect: draw() receives elapsed milliseconds since the effect started (after its delay)
struct ScriptFx {
    float delayMs = 0.0f, durMs = 0.0f, t = 0.0f;
    int layer = 1; // 0 = ground (below actors), 1 = above actors
    bool roomBound = true;
    std::function<void(float)> draw;
    std::function<void()> done;
};

struct PrismBeam {
    std::string ownerId;
    bool isLocal = true;
    float x = 0.0f, y = 0.0f;
    float endX = 0.0f, endY = 0.0f;
    float angle = 0.0f;
    float range = 260.0f;
    float damage = 4.0f;
    float chargeMs = 500.0f;
    float activeMs = 250.0f;
    float fxAccumMs = 0.0f;
    std::set<std::string> hitUids;
};

struct SlimeSplatter {
    float x = 0.0f, y = 0.0f;
    float radius = 10.0f;
    float lifeMs = 5000.0f;
    bool fromEnemy = false;
};

struct CometNode {
    float x = 0.0f, y = 0.0f;
    float lifeMs = 1100.0f;
    std::set<std::string> hitUids;
};

// Hanging chains of cape/hair strips, one per trail of the skin (see updateCapes / drawPlayerCape); positions are the strips' top-centre points
struct CapeRig {
    static constexpr int STRIPS = Data::MAX_TRAIL_STRIPS;
    static constexpr int TRAILS = Data::MAX_TRAILS;
    float x[TRAILS][STRIPS] = {}, y[TRAILS][STRIPS] = {};
    bool valid[TRAILS] = {};
};

// Phaser deg/ms; locally fired boomerangs and bombs spin by their flags instead of spinSpeed
inline float projectileSpin(const ActiveProjectile& pr) {
    return pr.spinSpeed != 0.0f ? pr.spinSpeed : pr.boomerang ? 1.1f : (pr.starShatter || pr.starBomb) ? 0.6f : 0.0f;
}

// A teammate's Black Staff skeleton, smoothed toward its last reported spot
struct RemoteSkeleton {
    float tx = 0.0f, ty = 0.0f, x = 0.0f, y = 0.0f;
    bool flipX = false;
};

struct RemotePlayerState {
    PlayerStateSnapshot snap;
    std::vector<RemoteSkeleton> skeletons;
    float beamMs = 0.0f, beamAngle = 0.0f, beamRange = 0.0f; // Haunter's Eye, held while their attacks keep arriving
    float displayX = 88.0f, displayY = 88.0f;
    float lastDirectMs = -99999.0f;
    float hitFlashMs = 0.0f;
    float reviveAnimMs = 0.0f;
    ActivePet pet;
    CapeRig cape;
};

struct LocalPlayerActor {
    int slotIndex = 0;
    WiiControlScheme scheme = WiiControlScheme::ClassicController;
    int deviceChannel = 0;
    PlayerStateSnapshot state;
    CapeRig cape;
    float attackCooldownMs = 0.0f;
    float invulnMs = 0.0f;
    float dodgeMs = 0.0f;
    float dodgeVx = 0.0f, dodgeVy = 0.0f;
    float spikePinnedMs = 0.0f;
    float staminaRegenMs = 0.0f;
    float statusTickMs = 0.0f;
    float hitFlashMs = 0.0f;
    float windSlowMs = 0.0f;
    float respawnAnimMs = 0.0f;
    float beamDamageTickMs = 0.0f;
    float beamDrainAccumMs = 0.0f;
    float beamFxAccumMs = 0.0f;
    bool beamActive = false;
    float beamEndX = 0.0f, beamEndY = 0.0f;
    float flameDamageTickMs = 0.0f;
    float flameDrainAccumMs = 0.0f;
    float flameFxAccumMs = 0.0f;
    bool flameActive = false;
    float cometTrailActiveMs = 0.0f;
    float cometTrailAccumMs = 0.0f;
    float giantStepShakeCdMs = 0.0f;
    bool actionLatch = false;
    // Umbral Lance charge (replaces the dash while the lance is held)
    float lanceChargeMs = 0.0f;
    float lanceAngle = 0.0f;
    float lanceStabMs = 0.0f;
    int lanceSlot = 0;
    bool lanceDurabilityPaid = false;
    std::vector<std::string> lanceHitUids;
    std::vector<std::string> lanceImpaledUids;
    std::vector<std::pair<float, float>> lanceTrail;
    float grappleMs = 0.0f;
    std::vector<const ActiveEnemy*> grapplePathHit; // enemies already struck by this grapple's flight
    float grappleDurMs = 110.0f; // pull time = distance / 1000 px/s, so the hook always travels at a constant speed
    float grappleFromX = 0.0f, grappleFromY = 0.0f, grappleToX = 0.0f, grappleToY = 0.0f;
    float grappleHookX = 0.0f, grappleHookY = 0.0f, grappleAngle = 0.0f;
    std::string grappleTargetUid;
    bool grappleWallHit = false;
    std::string promptText;
};

struct EverheartThorn {
    float x = 0.0f, y = 0.0f;
    float timerMs = 950.0f;
    bool erupted = false;
    bool hit = false;
};

struct EverheartPulse {
    float x = 0.0f, y = 0.0f;
    float radius = 10.0f;
    float maxRadius = 110.0f;
    bool hit = false;
};

struct ChatBubble {
    std::string text;
    float remainingMs = 10000.0f;
};

struct GameCtx {
    int levelIndex = 0;
    uint32_t floorSeed = 123456;
    GeneratedFloor floor;
    RoomData* currentRoom = nullptr;
    int roomWidthPx = 176;
    int roomHeightPx = 176;

    bool isTestRoom = false;
    bool isTutorial = false;
    bool tutorialReturnToMenu = false;
    bool usedCheatsInRun = false;
    bool paused = false;
    bool transitioningLevel = false;
    int portalRequestGx = -1, portalRequestGy = -1; // host: a teammate took the exit portal

    uint64_t runStartMs = 0;
    uint32_t runDateNum = 0;
    float elapsedMs = 0.0f;
    float visualMs = 0.0f; // elapsedMs for ambient visuals only; runs at quarter rate while the Pocket Watch is active
    int totalShardsCollected = 0;
    int totalEnemiesDefeated = 0;
    int previousFloorsRoomsCleared = 0;
    bool boughtAnything = false;
    bool revivedAnyone = false;
    bool hurtAnyEnemy = false;
    bool healedAtAll = false;
    bool skippedARoom = false;

    std::vector<LocalPlayerActor> localPlayers;
    int activeActorIdx = 0;
    LocalPlayerActor& curActor() { return localPlayers[activeActorIdx]; }
    PlayerStateSnapshot& curPlayer() { return localPlayers[activeActorIdx].state; }

    std::map<std::string, RemotePlayerState> remotePlayers;
    std::map<std::string, std::pair<int, PlayerStateSnapshot>> disconnectedPlayers;

    // Room entities
    std::vector<std::pair<int, int>> solidWallTiles; // tx, ty
    std::vector<ActiveCrate> crates;
    std::vector<DoorZone> doorZones;
    std::vector<ActiveEnemy> enemies;
    std::vector<ActiveProjectile> projectiles;
    std::vector<ActiveHazard> hazards;
    std::vector<ActiveSpikeTrap> spikes;
    std::vector<ActiveLoot> loot;
    std::vector<ActiveSkeleton> skeletons;
    ActivePet playerPet;
    std::vector<SlimeSplatter> slimeSplatters;
    std::vector<CometNode> cometNodes;
    std::vector<PrismBeam> prismBeams;
    std::vector<TransientFx> fxList;
    std::vector<ScriptFx> scriptFx;

    // Beam mirror puzzle rays
    std::vector<std::pair<float, float>> mirrorBeamPts;
    bool mirrorBeamLit = false;

    // Simon puzzle playback
    bool simonPlaying = false;
    float simonPlayMs = 0.0f;
    int simonFlashRune = -1;

    // Ambient fireflies & weather
    struct Firefly { float x, y, vx, vy, phase; };
    std::vector<Firefly> fireflies;
    float floorWeatherElapsedMs = 0.0f;
    std::map<std::string, float> roomWeatherOffsets;
    std::map<std::string, float> roomWindTimers;
    float acidRainDmgTimerMs = 7000.0f;
    struct RainDrop { float x, y, vx, vy, len, targetY; };
    struct RainSplash { float x, y, lifeMs, maxLifeMs; uint32_t color; bool acid = false; };
    struct WindStreak { float x, y, vx, len, lifeMs, maxLifeMs; };
    std::vector<RainDrop> rainDrops;
    std::vector<RainSplash> rainSplashes;
    std::vector<WindStreak> windStreaks;

    // Boss special states
    int witchLaserState = 0; // 0=idle, 1=telegraph, 2=sweeping
    float witchLaserTimerMs = 0.0f;
    float witchLaserAngle = 0.0f;
    int witchLaserSweepDir = 1;
    float witchLaserHitCdMs = 0.0f;
    float witchEndX = 0.0f, witchEndY = 0.0f;

    std::vector<EverheartThorn> everheartThorns;
    std::vector<EverheartPulse> everheartPulses;
    float everheartTetherMs = 0.0f;
    float everheartTetherTargetX = 0.0f, everheartTetherTargetY = 0.0f;
    float everheartSecondPulseMs = -1.0f;

    bool l7BossGateToastShown = false;
    bool nyarSummonPending = false;
    std::string nyarOpening;
    std::vector<std::string> nyarTaunts;
    int nyarTauntIdx = 0;
    float nyarTauntTimerMs = 0.0f;
    int l7WhisperStep = 0;
    bool nyarSummoning = false;
    float nyarSummonTimerMs = 0.0f;
    float nyarWaitToastCdMs = 0.0f;
    int nyarGrabbedIdx = 0;
    int nyarArmState = 0; // 0=idle, 1=extending, 2=holding, 3=recoiling
    float nyarArmAngle = 0.0f;
    float nyarArmLength = 0.0f;
    float nyarArmCooldownMs = 2600.0f;
    float nyarGrabbedMs = 0.0f;
    float nyarThrowMs = 0.0f;
    float nyarThrowVx = 0.0f, nyarThrowVy = 0.0f;
    int nyarBeamState = 0; // 0=idle, 1=telegraph, 2=sweeping
    float nyarBeamTimerMs = 0.0f;
    float nyarBeamAngle = 0.0f;
    int nyarBeamSweepDir = 1;
    float nyarBeamHitCdMs = 0.0f;
    float nyarBeamCooldownMs = 4500.0f;
    float nyarBeamEndX = 0.0f, nyarBeamEndY = 0.0f;
    float nyarSpawnTimerMs = 7000.0f;
    float nyarRainTimerMs = 4000.0f;
    bool nyarRainHeartAlt = false;
    float nyarDialogueTimerMs = 5500.0f;
    int nyarDialogueIdx = 0;
    std::vector<std::string> nyarDialoguePool;

    // Cooldowns & timers
    float doorCooldownMs = 0.0f;
    float roomEntryGraceMs = 0.0f;
    float timeWarpMs = 0.0f; // Pocket Watch: enemies, bosses and all projectiles run at quarter speed while above 0
    float timeWarpFade = 0.0f; // 0..1 blue vignette strength
    float timeWarpClockMs = 0.0f; // real-time clock for the vignette's clock face
    float plateCooldownMs = 0.0f;
    std::string plateHeldId; // plate ignored until the player steps off (reset under them)
    float blockPushCooldownMs = 0.0f;
    float giantStompCooldownMs = 0.0f;
    float bossSupplyMs = 0.0f;
    float pstateTimerMs = 0.0f;
    Net::Json ownStateJson;
    std::map<std::string, Net::Json> remoteStateJson;
    float wsyncTimerMs = 0.0f;
    float rsyncTimerMs = 0.0f;
    float heldWeaponBroadcastMs = 0.0f;
    float shakeMs = 0.0f;
    float shakeIntensity = 0.0f;
    float testSpawnCdMs = 0.0f;
    int testWaveCount = 4;
    float testHealCdMs = 0.0f;
    int projSeq = 0;

    // Camera
    float camX = 88.0f, camY = 88.0f, camZoom = 1.18f;

    // Spectate
    std::string spectateTargetId;

    // HUD & Overlays
    bool mapOpen = false;
    bool shopOpen = false;
    int shopFocusIdx = 0;
    int shopBuyerActorIdx = 0;
    bool pauseOpen = false;
    int pauseFocusIdx = 0;
    std::string toastMsg;
    uint32_t toastColor = 0x66ffd9;
    float toastMs = 0.0f;
    std::vector<ChatBubble> chatBubbles;
    // Another player's Umbral Lance charge, drawn at their synced position for its duration
    struct RemoteLance { float msLeft = 0.0f; float angle = 0.0f; std::vector<std::pair<float, float>> trail; };
    std::map<std::string, RemoteLance> remoteLances;
    std::vector<std::string> chatHistory;
    VirtualKeyboard chatVkb;

    bool netBossFxActive = false;
    float netBossFxAgeMs = 0.0f;
    float followerBossHitCdMs = 0.0f;
};

extern GameCtx g_game;

// Shared helpers across game modules
bool isRoomAuthority();
void saveRoomEnemies();
bool isPointSolid(float x, float y, bool includeDoors = true);
bool isWallSolid(float x, float y);
void resolveCircleWalls(float& x, float& y, float radius, bool includeDoors);
void triggerCameraShake(float ms, float intensityPx);
void showToast(const std::string& msg, uint32_t color = 0x66ffd9);
void spawnParticles(float x, float y, uint32_t color, int count);
void spawnFireParticles(float x, float y, int count, bool acid = false);
void spawnRoomLoot(const std::string& uid, LootSpawnState::Kind kind, float x, float y,
                   const std::string& itemId = "", int amount = 1, int uses = 0, bool broadcast = true);
void updateBossSupplyDrops(float dt);
void loadRoom(int gx, int gy, float spawnX, float spawnY, bool isSpectating = false);
bool syncAnvilDoors();
void smashCrate(ActiveCrate& c);
void destroyCrateByKey(const std::string& key, bool particles);
void updateMirrorBeam(bool checkSolve);
void solvePuzzle(const std::string& msg);
void resetPuzzleBlocks(bool playSound);
void triggerStarBomb(float x, float y, bool visualOnly = false, bool opensSecretWalls = true);

// game_fx.cpp: scripted visual effects ported from the Phaser tweens
void fxSpawn(float delayMs, float durMs, int layer, std::function<void(float)> draw,
             std::function<void()> done = nullptr, bool roomBound = true);
void fxDelay(float ms, std::function<void()> fn);
void updateScriptFx(float dt);
void renderScriptFx(int layer);
void clearRoomScriptFx();
float fxProg(float t, float start, float dur);
float easeQuadOut(float p);
float easeQuadIn(float p);
float easeCubicOut(float p);
float easeSineInOut(float p);
float easeBackOut(float p);
inline float fxLerp(float a, float b, float t) { return a + (b - a) * t; }
bool ownerPosition(const std::string& ownerId, float& x, float& y);
inline float phaserShake(float v) { return v * 128.0f; }
void fxRing(float x, float y, float r0, float r1, uint32_t fill, float fillA, uint32_t stroke, float strokeW,
            float strokeA, float durMs, int layer = 1, float delayMs = 0.0f);
void fxSlashCircle(float x, float y, float radius, uint32_t color, float alpha, float scaleTo, float durMs);
void fxLightningBolt(float x1, float y1, float x2, float y2);
void fxSkyBolt(float tx, float ty);
void fxPierceThrust(float x, float y, float angle, float reach, float thrust, const char* tex, float rotOffset,
                    float scale, uint32_t streakColor, uint32_t streakCore, float streakW, float coreW,
                    float streakMs, float thrustMs, float retractMs);
void fxCrescentSwipe(const std::string& ownerId, float ox, float oy, float angle, const std::string& tex,
                     uint32_t trailColor, uint32_t coreColor);
void fxObsidianSlam(const std::string& ownerId, float ox, float oy, float angle);
void fxThornWhip(const std::string& ownerId, float ox, float oy, float angle, float range);
void fxEchoWave(float ox, float oy, float angle);
void fxCloudbreakerTremor(float px, float py, float angle, int step);
void fxStarBombBlast(float x, float y);
void fxMeteor(float mx, float my, std::function<void()> onImpact);
void fxDecoyPlush(float x, float y, bool visualOnly);
void fxChaosDice(float px, float py);
void fxHeldWeaponPulse(float x, float y, float angle, float reach, int flameCount = 5); // flamethrower
void fxGrappleLine(float x0, float y0, float x1, float y1);
void spawnSlimeDropParticle(float x, float y);
void fxRipOut(const std::string& paletteId, float ax, float ay, uint32_t accent, std::function<void()> onDone = nullptr);
void playRipOutRemote(const std::string& peerId, uint32_t accent);
void playRipOutSelf(LocalPlayerActor& a, uint32_t accent);
void updateCapes(float dt);
void drawPlayerCape(const CapeRig& rig, const PlayerStateSnapshot& ps);
void drawPlayerFlames(const PlayerStateSnapshot& ps, float x, float y, bool front);
void damagePlayer(LocalPlayerActor& actor, int rawDmg, bool fromBurn = false, bool fromProjectile = false, bool ignoreGiant = false);
void damageEnemy(ActiveEnemy& enemy, float dmg, bool hasKb = false, float kbAngle = 0.0f);
// Status durations travel with enemy_hit / enemy_move so the room's simulating peer applies the effects a follower caused
void putEnemyStatus(Net::Json& ev, const ActiveEnemy& e);
void applyEnemyStatus(ActiveEnemy& e, const Net::Json& st);
void sendEnemyMove(const ActiveEnemy& e, float x = -1.0f, float y = -1.0f);
bool tryLanceCharge(LocalPlayerActor& actor, float angle);
void updateLanceCharge(LocalPlayerActor& actor, float dt);
void endLanceCharge(LocalPlayerActor& actor, bool grantInvuln);
void drawLanceShape(float x, float y, float angle, const std::vector<std::pair<float, float>>& trail);
void updateRemoteLances(float dt);
void drawRemoteLances();
void killEnemy(ActiveEnemy& enemy);
void onRoomCleared();
void tryAdvanceLevel(bool forceSkip = false);
void triggerGameOver(bool victory);
bool anyTeammateStanding(); // one not heard from yet (a new floor starts with none) counts as standing

// Combat module
void handlePrimaryAttack(LocalPlayerActor& actor);
void handleSecondaryAction(LocalPlayerActor& actor);
void useConsumable(LocalPlayerActor& actor, int slotIdx);
void spawnWeaponAttack(float x, float y, float angle, const std::string& weaponId, const std::string& ownerId, bool isLocal);
void createPlayerProjectile(float x, float y, float angle, float speed, float damage, uint32_t color,
                            bool homing, bool boomerang, int bouncesLeft, bool slows, bool bubbles,
                            const std::string& ownerId, bool burns = false, bool cometBoost = false,
                            float customLifeMs = 1600.0f, bool slimeSplatter = false,
                            bool healsAlly = false, int healAmount = 3, bool freezes = false);
void createEnemyProjectile(float x, float y, float angle, float speed, int damage, uint32_t color,
                           bool burns = false, const std::string& shooterUid = "",
                           const std::string& texKey = "proj_orb", float scale = 1.0f, float lifeMs = 2600.0f,
                           int bouncesLeft = 0, bool homing = false, float spinSpeed = 0.0f,
                           bool rotateToVel = false, float wobbleAmp = 0.0f, float wobbleFreq = 0.0f,
                           float accel = 0.0f, float curveRate = 0.0f, bool sporeBurst = false,
                           bool slimeSplatter = false, bool hasInflict = false,
                           StatusEffectId inflict = StatusEffectId::Moonblessed, float inflictMs = 0.0f);
void updateHeldWeapons(LocalPlayerActor& actor, float dt);
void updatePrismBeams(float dt);
void updateProjectiles(float dt);
void updateSummonedSkeletons(float dt);
void cycleSpectateTarget(int dir);
void updateGrapples(float dt);
void updateCometTrail(float dt);
void updateSlimeSplatters(float dt);
void updateFxList(float dt);
void damageSkeleton(ActiveSkeleton& sk, float dmg);
void spawnSlimeSplatter(float x, float y, bool fromEnemy);
bool replayRemoteItemFx(const Net::Json& ev, const std::string& ownerId);

// Enemies module
int getCrystalShieldOrbs(const ActiveEnemy& e, float ox[3], float oy[3], float oa[3]);
void spawnEnemyEntity(const std::string& uid, const std::string& defId, float x, float y,
                      float hp, float maxHp, bool isElite, bool isBoss, bool spawnIn = false);
void updateEnemies(float dt);
void renderEnemiesAndBossFx(const std::function<void(float, std::function<void()>)>& queueDraw);
bool hitNyarlathotepArm(float x, float y, float radius, float dmg);
void startNyarlathotepSummon(bool broadcast);
void reviveLongestDownedOnBossDefeat();
void buildNyarDialogue(int fought, int beaten);
Net::Json buildNetBossFx();
void applyNetBossFx(const Net::Json& fx);
void clearBossFxState();
int countClearedLevel7Chambers();
bool areAllLevel7ChambersCleared();

// HUD module
void updateHudAndOverlays(float dt);
void renderHudAndOverlays();
void updateGamepadTouch();
void renderGamepadScreen();
void addChatMessage(const std::string& sender, const std::string& text);

} // namespace GameSceneMod
