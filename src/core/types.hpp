#pragma once
#include <array>
#include <cstdint>
#include <string>
#include <vector>

enum class Direction : uint8_t { North = 0, South, East, West };

enum class RoomType : uint8_t {
    Start = 0,
    Combat,
    Hazard,
    Treasure,
    Puzzle,
    Merchant,
    Healing,
    Event,
    Elite,
    Boss,
    Secret,
    Maze,
    Anvil
};

enum class BiomeId : uint8_t {
    MoonlitGrove = 0,
    CrystalHollows,
    FungalKingdom,
    VerdigrisDepths,
    ForgottenReliquary,
    TheEvernight,
    TheCrawlingChaos
};

enum class LevelModifierId : uint8_t {
    None = 0,
    LunarBloom,
    MischievousSpirits,
    Starfall,
    EnchantedFloors,
    GreedyShadows,
    SleepyNight,
    WildMagic
};

enum class ItemCategory : uint8_t { Weapon = 0, Consumable, Artifact };
enum class ItemRarity : uint8_t { Common = 0, Uncommon, Rare, SuperRare, Secret };

struct InventoryItem {
    std::string instanceId;
    std::string id;
    std::string name;
    ItemCategory category = ItemCategory::Weapon;
    ItemRarity rarity = ItemRarity::Common;
    std::string description;
    int uses = 0;
    int maxUses = 0;
    std::string iconKey;
    bool valid = false;
};

enum class WeaponStyle : uint8_t {
    MeleeArc = 0,
    HeavySlam,
    HeavySword,
    EchoBlade,
    WhipPull,
    SpinFlail,
    HoneySlam,
    FrostBlade,
    VenomBlade,
    Bow,
    HomingStaff,
    Fireball,
    Boomerang,
    PrismBounce,
    FrostNeedle,
    Bubble,
    HeavyCannon,
    BounceSpore,
    CometShot,
    FanSpread,
    Flamethrower,
    LightningHorn,
    LanceCharge,
    NecromancyStaff,
    BeamPrism
};

struct WeaponDef {
    const char* id;
    const char* name;
    ItemRarity rarity;
    const char* description;
    WeaponStyle style;
    float damage;
    int maxUses;
    int cooldownMs;
    float range;
    int staminaCost;
    float projectileSpeed;
    const char* iconKey;
    uint32_t color;
    int price;
    bool merchantOnly;
};

struct ConsumableDef {
    const char* id;
    const char* name;
    ItemRarity rarity;
    const char* description;
    int maxUses;
    const char* iconKey;
    int price;
    bool merchantOnly;
};

enum class ArtifactTrigger : uint8_t { Dodge = 0, Hit, Level, RoomClear, EliteKill };

struct ArtifactDef {
    const char* id;
    const char* name;
    ItemRarity rarity;
    const char* description;
    int maxUses;
    ArtifactTrigger triggerType;
    const char* iconKey;
    int price;
    bool merchantOnly;
};

enum class StatusEffectId : uint8_t {
    Moonblessed = 0,
    Starlit,
    Featherlight,
    Warmth,
    Sparkling,
    Starward,
    Vitality,
    Giant,
    Burning,
    Poisoned,
    Sluggish,
    Fragile,
    Blinded,
    AcidBurning,
    Fireproof,
    COUNT
};

struct ActiveStatusEffect {
    StatusEffectId id = StatusEffectId::Moonblessed;
    float remainingMs = 0.0f;
    bool isPositive = true;
};

enum class EnemyAIBehavior : uint8_t {
    Chase = 0,
    Orbit,
    Strafe,
    Charge,
    Ambush,
    Zone,
    Shielded
};

struct EnemyDef {
    const char* id;
    const char* name;
    int hp;
    float speed;
    int damage;
    EnemyAIBehavior behavior;
    const char* spriteKey;
    uint32_t projectileColor;
    int attackCooldownMs;
    int shardDrop;
};

struct BossDef {
    const char* id;
    const char* name;
    const char* subtitle;
    int hp;
    float speed;
    int damage;
    const char* spriteKey;
    uint32_t accentColor;
};

struct RoomConnection {
    bool north = false;
    bool south = false;
    bool east = false;
    bool west = false;
    bool secretNorth = false;
    bool secretSouth = false;
    bool secretEast = false;
    bool secretWest = false;
};

struct EnemySpawnState {
    std::string uid;
    std::string defId;
    float x = 88.0f;
    float y = 88.0f;
    float hp = 4.0f;
    float maxHp = 4.0f;
    bool alive = true;
    bool isElite = false;
};

struct LootSpawnState {
    std::string uid;
    enum class Kind : uint8_t { Shard = 0, Item, Heart, Chest } kind = Kind::Shard;
    float x = 88.0f;
    float y = 88.0f;
    std::string itemId;
    std::string bonusItemId;
    int uses = 0;
    int amount = 1;
    bool collected = false;
};

struct ShopStockItem {
    std::string itemId;
    int price = 0;
    bool sold = false;
};

enum class PuzzleKind : uint8_t { None = 0, Plates, MirrorBeam, BlockPush, LightsOut, MemorySimon };

struct PuzzlePlate {
    std::string id;
    int tx = 0, ty = 0;
    int order = 0;
    bool activated = false;
};

struct PuzzleMirror {
    std::string id;
    int tx = 0, ty = 0;
    bool backslash = false; // false = slash (/), true = backslash (\)
};

struct PuzzleBlock {
    std::string id;
    int tx = 0, ty = 0;
    int initialTx = 0, initialTy = 0;
    // Slide animation (matches Phaser's 110ms Quad.easeOut tween) towards tx/ty
    float slideFromX = 0.0f, slideFromY = 0.0f;
    float slideStartMs = -1000.0f;

    static constexpr float SLIDE_MS = 110.0f;

    void drawPos(float nowMs, float& x, float& y) const {
        float tgtX = tx * 16.0f + 8.0f, tgtY = ty * 16.0f + 8.0f;
        float t = (nowMs - slideStartMs) / SLIDE_MS;
        if (t >= 1.0f || t < 0.0f) { x = tgtX; y = tgtY; return; }
        float e = 1.0f - (1.0f - t) * (1.0f - t);
        x = slideFromX + (tgtX - slideFromX) * e;
        y = slideFromY + (tgtY - slideFromY) * e;
    }
    // Moves to a new tile, sliding from wherever the block is drawn right now
    void moveTo(int ntx, int nty, float nowMs) {
        drawPos(nowMs, slideFromX, slideFromY);
        tx = ntx;
        ty = nty;
        slideStartMs = nowMs;
    }
};

struct PuzzleGoal {
    int tx = 0, ty = 0;
};

struct PuzzleLight {
    std::string id;
    int tx = 0, ty = 0;
    int gx = 0, gy = 0;
    bool lit = false;
};

struct PuzzleSimonRune {
    std::string id;
    int idx = 0;
    int tx = 0, ty = 0;
    uint32_t color = 0xffffff;
};

struct HallwayDoor {
    Direction dir = Direction::North;
    int tx = 0, ty = 0;
    int targetGx = 0, targetGy = 0;
    float spawnX = 88.0f, spawnY = 88.0f;
    float returnX = 88.0f, returnY = 88.0f;
    bool isBossGate = false;
};

struct PillarState {
    int tx = 0, ty = 0;
    bool used = false;
};

enum class EventKind : uint8_t { FairyCircle = 0, WishingWell, CursedAltar, LoreStone };

struct RoomData {
    bool exists = false;
    int gx = 0, gy = 0;
    RoomType type = RoomType::Combat;
    uint32_t seed = 0;
    int templateId = 0;
    RoomConnection connections;
    bool visited = false;
    bool cleared = false;
    bool doorsLocked = false;
    bool secretRevealed = false;
    bool anvilWall = false;
    bool anvilUsed = false;

    std::vector<EnemySpawnState> enemies;
    std::vector<LootSpawnState> loot;
    std::vector<ShopStockItem> shopStock;
    int merchantId = 0;

    bool chamberShrine = false;
    bool healingUsed = false;
    std::vector<std::string> healingUsedBy;
    bool eventUsed = false;
    std::vector<std::string> eventUsedBy;
    EventKind eventKind = EventKind::LoreStone;

    PuzzleKind puzzleKind = PuzzleKind::None;
    bool puzzleSolved = false;
    std::vector<std::pair<int, int>> puzzleObstacles;
    std::vector<PuzzlePlate> puzzlePlates;

    bool hasBeam = false;
    int beamEmitterTx = 0, beamEmitterTy = 0;
    Direction beamEmitterDir = Direction::East;
    int beamTargetTx = 0, beamTargetTy = 0;
    std::vector<PuzzleMirror> puzzleMirrors;

    bool hasBlockPuzzle = false;
    std::vector<PuzzleBlock> puzzleBlocks;
    std::vector<PuzzleGoal> puzzleGoals;
    int blockResetTx = 0, blockResetTy = 0;

    std::vector<PuzzleLight> puzzleLights;
    std::vector<int> simonSequence;
    int simonProgress = 0;
    std::vector<PuzzleSimonRune> simonRunes;

    bool bossDefeated = false;
    // The boss as last seen (bossHp 0: not fought yet), so re-entering the room doesn't heal it
    float bossHp = 0.0f, bossX = 0.0f, bossY = 0.0f;
    // A teammate has already had these enemies moving, so they don't spawn in again
    bool engaged = false;
    std::vector<std::string> brokenCrates;
    int widthTiles = 11;
    int heightTiles = 11;
    bool isTestRoom = false;
    bool isTutorialRoom = false;
    int tutorialStep = -1;
    bool tutorialExitDoor = false;
    bool tutorialSkipDoor = false;
    std::vector<HallwayDoor> hallwayDoors;
    std::vector<PillarState> pillars;
};

struct PlayerStateSnapshot {
    std::string id = "local";
    std::string name = "Wanderer";
    std::string paletteId = "lavender";
    std::string petId;
    int gx = 0, gy = 2;
    float x = 88.0f, y = 88.0f;
    float vx = 0.0f, vy = 0.0f;
    float aimAngle = 0.0f;
    int hp = 16;
    int maxHp = 16;
    int shield = 0;
    float stamina = 4.0f;
    float maxStamina = 4.0f;
    int shards = 0;
    bool downed = false;
    float downedTimerMs = 0.0f;
    bool dodging = false;
    int activeSlot = 0;
    std::array<InventoryItem, 3> inventory;
    std::vector<ActiveStatusEffect> statusEffects;
    bool inExitReady = false;
    std::string animState = "idle";
    bool flipX = false;
    bool chilled = false; // slowed by a floor 2 wind gust
};

// Classic Controller and Wii U Pro Controller share ClassicController (twin-stick, same buttons); the GamePad uses the same layout.
enum class WiiControlScheme : uint8_t {
    ClassicController = 0,
    GameCube,
    GamePad
};

struct LocalPlayerConfig {
    int slotIndex = 0;
    std::string name;
    std::string paletteId = "lavender";
    WiiControlScheme scheme = WiiControlScheme::ClassicController;
    int deviceChannel = 0; // 0..3 KPAD (Classic/Pro) or GameCube adapter port; unused for the GamePad
};
