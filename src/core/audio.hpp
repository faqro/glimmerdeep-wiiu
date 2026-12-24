#pragma once
#include <cstdint>

enum class MusicTrack : uint8_t {
    Menu = 0,
    Normal,
    Boss,
    DarkCave,
    NyarBoss,
    Credits,
    None
};

enum class SfxId : uint8_t {
    Swing = 0,
    Shoot,
    EnemyShoot,
    Hit,
    PlayerHurt,
    Dodge,
    Pickup,
    BreakItem,
    Unlock,
    Heal,
    Explosion,
    Stomp,
    MeteorCrash,
    GrappleHit,
    ArrowHit,
    BowDraw,
    BubblePop,
    HeavySlam,
    LaserPowerup,
    Lightning,
    MagicShoot,
    MerchantBuy,
    Necromancy,
    PuzzleSuccess,
    SlimeJump,
    SporePoof,
    FloorSlam,
    Slash,
    Stab,
    Whip,
    WindGust,
    BossAwaken,
    BossSpawn,
    EnemySpawn,
    Squeak,
    BossDead,
    BossLaugh,
    GrappleReel,
    Flamethrower,
    LaserLoop,
    RainLoop,
    CicadaLoop,
    COUNT
};

class AudioSystem {
public:
    void init();
    void shutdown();
    void update(float deltaMs);
    void applySettings();

    void setMusicTrack(MusicTrack track);
    MusicTrack currentTrack() const { return currentTrack_; }

    void playSfx(SfxId sfx);

    void setRainActive(bool active, bool acid = false);
    void setCicadaActive(bool active);
    void setFlamethrowerActive(bool active);
    void setLaserActive(bool active);
    void setGrappleReelActive(bool active);
    void stopAllGameplayLoops();

    void startBossLaughLoop();
    void stopBossLaughLoop();

private:
    bool ready_ = false;
    MusicTrack currentTrack_ = MusicTrack::None;
};

extern AudioSystem g_audio;
