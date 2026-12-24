#include "core/audio.hpp"
#include "assets_meta.hpp"
#include "core/save.hpp"
#include <algorithm>
#include <coreinit/cache.h>
#include <coreinit/mutex.h>
#include <coreinit/thread.h>
#include <coreinit/time.h>
#include <cstdlib>
#include <cstring>
#include <malloc.h>
#include <sndcore2/core.h>
#include <sndcore2/voice.h>

AudioSystem g_audio;

namespace {

constexpr int VOICE_COUNT = 16;
constexpr int CH_BGM = 0;
constexpr int CH_FLAME = 1;
constexpr int CH_LASER = 2;
constexpr int CH_GRAPPLE = 3;
constexpr int CH_CICADA = 4;
constexpr int CH_RAIN = 5;
constexpr int CH_LAUGH = 6;
constexpr int CH_FIRST_ONESHOT = 7;

// Software mixer: every logical voice is decoded (IMA ADPCM) and resampled into one looping 48 kHz mono AX voice ring buffer
constexpr int OUT_RATE = 48000;
constexpr int HALF_SAMPLES = 1024;
constexpr int RING_SAMPLES = HALF_SAMPLES * 2;
constexpr size_t MIXER_STACK_SIZE = 64 * 1024;
const int8_t IMA_INDEX_TABLE[16] = { -1, -1, -1, -1, 2, 4, 6, 8, -1, -1, -1, -1, 2, 4, 6, 8 };
const int16_t IMA_STEP_TABLE[89] = {
    7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45,
    50, 55, 60, 66, 73, 80, 88, 97, 107, 118, 130, 143, 157, 173, 190, 209, 230,
    253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963,
    1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327,
    3660, 4026, 4428, 4871, 5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487,
    12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767
};

struct VoiceState {
    volatile bool active = false;
    volatile bool loop = false;
    volatile uint32_t clipIdx = 0;
    volatile uint32_t samplePos = 0;
    int32_t predictor = 0;
    int32_t stepIndex = 0;
    int32_t volume = 0; // 0..256
    uint32_t frac = 0;
    int32_t prev = 0;
    int32_t cur = 0;
};

VoiceState s_voices[VOICE_COUNT];
OSMutex s_mutex;
AXVoice* s_axVoice = nullptr;
int16_t* s_ring = nullptr;
OSThread s_mixerThread;
alignas(16) uint8_t s_mixerStack[MIXER_STACK_SIZE];
volatile bool s_mixerRun = false;
int s_nextOneShot = CH_FIRST_ONESHOT;
uint32_t s_elapsedMs = 0;
uint32_t s_lastSfxMs[static_cast<int>(SfxId::COUNT)] = {};
uint32_t s_trackSamplePos[static_cast<int>(MusicTrack::None)] = {};

bool s_flameActive = false;
bool s_laserActive = false;
bool s_grappleActive = false;
bool s_cicadaActive = false;
bool s_rainActive = false;
bool s_rainAcid = false;
bool s_rainVoiceAcid = false;
int s_rainFadeMs = 0;
constexpr int RAIN_FADE_TOTAL_MS = 800;
bool s_laughActive = false;
int s_laughWaitMs = 0;

struct SfxMeta {
    Assets::AudioId clip;
    uint16_t vol; // x1000
    uint16_t debounceMs;
    bool sfxScaled;
};

SfxMeta sfxMeta(SfxId id) {
    using A = Assets::AudioId;
    switch (id) {
        case SfxId::Swing:         return { A::sfx_tone_swing,        140, 0,   true };
        case SfxId::Shoot:         return { A::sfx_tone_shoot,        90,  0,   true };
        case SfxId::EnemyShoot:    return { A::sfx_tone_enemy_shoot,  76,  45,  true };
        case SfxId::Hit:           return { A::sfx_tone_hit,          140, 0,   true };
        case SfxId::PlayerHurt:    return { A::sfx_tone_player_hurt,  200, 0,   true };
        case SfxId::Dodge:         return { A::sfx_tone_dodge,        120, 0,   true };
        case SfxId::Pickup:        return { A::sfx_tone_pickup,       140, 0,   true };
        case SfxId::BreakItem:     return { A::sfx_tone_break,        160, 0,   true };
        case SfxId::Unlock:        return { A::sfx_tone_unlock,       140, 0,   true };
        case SfxId::Heal:          return { A::sfx_tone_heal,         140, 0,   true };
        case SfxId::Explosion:     return { A::sfx_explosion,         380, 60,  true };
        case SfxId::Stomp:         return { A::sfx_stomp,             380, 80,  true };
        case SfxId::MeteorCrash:   return { A::sfx_meteor_crash,      400, 80,  true };
        case SfxId::GrappleHit:    return { A::sfx_grapple_hit,       360, 60,  true };
        case SfxId::ArrowHit:      return { A::sfx_arrow_hit,         320, 40,  true };
        case SfxId::BowDraw:       return { A::sfx_bow_draw,          340, 60,  true };
        case SfxId::BubblePop:     return { A::sfx_bubble_pop,        340, 45,  true };
        case SfxId::HeavySlam:     return { A::sfx_heavy_slam,        380, 70,  true };
        case SfxId::LaserPowerup:  return { A::sfx_laser_powerup,     300, 180, true };
        case SfxId::Lightning:     return { A::sfx_lightning,         360, 70,  true };
        case SfxId::MagicShoot:    return { A::sfx_magic_shoot,       300, 45,  true };
        case SfxId::MerchantBuy:   return { A::sfx_merchant_buy,      380, 80,  true };
        case SfxId::Necromancy:    return { A::sfx_necromancy,        360, 120, true };
        case SfxId::PuzzleSuccess: return { A::sfx_puzzle_success,    400, 200, true };
        case SfxId::SlimeJump:     return { A::sfx_slime_jump,        280, 110, true };
        case SfxId::SporePoof:     return { A::sfx_spore_poof,        300, 110, true };
        case SfxId::FloorSlam:     return { A::sfx_floor_slam,        360, 70,  true };
        case SfxId::Slash:         return { A::sfx_slash,             320, 45,  true };
        case SfxId::Stab:          return { A::sfx_stab,              320, 45,  true };
        case SfxId::Whip:          return { A::sfx_whip,              340, 60,  true };
        case SfxId::WindGust:      return { A::sfx_wind_gust,         360, 0,   true };
        case SfxId::BossAwaken:    return { A::sfx_boss_awaken,       400, 0,   false };
        case SfxId::BossSpawn:     return { A::sfx_boss_spawn,        420, 0,   false };
        case SfxId::EnemySpawn:    return { A::sfx_tone_enemy_spawn,  195, 0,   true };
        case SfxId::Squeak:        return { A::sfx_tone_squeak,       200, 0,   true };
        case SfxId::BossDead:      return { A::sfx_boss_dead,         450, 0,   false };
        case SfxId::BossLaugh:     return { A::sfx_boss_laugh,        320, 0,   false };
        case SfxId::GrappleReel:   return { A::sfx_grapple_reel,      240, 0,   true };
        case SfxId::Flamethrower:  return { A::sfx_flamethrower,      240, 0,   true };
        case SfxId::LaserLoop:     return { A::sfx_laser_loop,        220, 0,   true };
        case SfxId::RainLoop:      return { A::sfx_rain_loop,         220, 0,   true };
        case SfxId::CicadaLoop:    return { A::sfx_cicada_loop,       110, 0,   true };
        default:                   return { A::sfx_tone_swing,        140, 0,   true };
    }
}

inline int16_t decodeAdpcmNibble(uint8_t nibble, VoiceState& v) {
    int32_t step = IMA_STEP_TABLE[v.stepIndex];
    int32_t diff = step >> 3;
    if (nibble & 4) diff += step;
    if (nibble & 2) diff += (step >> 1);
    if (nibble & 1) diff += (step >> 2);
    int32_t pred = v.predictor + ((nibble & 8) ? -diff : diff);
    if (pred > 32767) pred = 32767;
    else if (pred < -32768) pred = -32768;
    v.predictor = pred;

    int32_t si = v.stepIndex + IMA_INDEX_TABLE[nibble & 0x0F];
    if (si < 0) si = 0;
    else if (si > 88) si = 88;
    v.stepIndex = si;
    return static_cast<int16_t>(pred);
}

// Next source sample of a voice (nullable end handling: one-shots deactivate, loops restart). Caller holds s_mutex.
int32_t nextSourceSample(VoiceState& v) {
    if (!v.active || v.clipIdx >= static_cast<uint32_t>(Assets::AudioId::COUNT)) return 0;
    const auto& meta = Assets::AUDIO_CLIPS[v.clipIdx];
    uint32_t pos = v.samplePos;
    if (pos >= meta.numSamples) {
        if (!v.loop) {
            v.active = false;
            return 0;
        }
        pos = 0;
        v.predictor = 0;
        v.stepIndex = 0;
    }
    const uint8_t* adpcm = g_audio_adpcm_blob + meta.offset;
    uint8_t byte = adpcm[pos >> 1];
    uint8_t nib = (pos & 1) ? ((byte >> 4) & 0x0F) : (byte & 0x0F);
    v.samplePos = pos + 1;
    return decodeAdpcmNibble(nib, v);
}

void mixHalf(int half) {
    int16_t* out = s_ring + half * HALF_SAMPLES;
    int32_t acc[HALF_SAMPLES];
    std::memset(acc, 0, sizeof(acc));

    OSLockMutex(&s_mutex);
    for (int ch = 0; ch < VOICE_COUNT; ++ch) {
        VoiceState& v = s_voices[ch];
        if (!v.active) continue;
        const uint32_t stepFix = static_cast<uint32_t>(static_cast<float>(Assets::AUDIO_CLIPS[v.clipIdx].rate) * 65536.0f / static_cast<float>(OUT_RATE));
        for (int i = 0; i < HALF_SAMPLES; ++i) {
            if (!v.active) break;
            int32_t s = v.prev + (((v.cur - v.prev) * static_cast<int32_t>(v.frac >> 1)) >> 15);
            acc[i] += (s * v.volume) >> 8;
            v.frac += stepFix;
            while (v.frac >= 65536u) {
                v.frac -= 65536u;
                v.prev = v.cur;
                v.cur = nextSourceSample(v);
            }
        }
    }
    OSUnlockMutex(&s_mutex);

    for (int i = 0; i < HALF_SAMPLES; ++i) out[i] = static_cast<int16_t>(std::max(-32768, std::min(32767, acc[i])));
    DCFlushRange(out, HALF_SAMPLES * sizeof(int16_t));
}

int mixerThread(int, void*) {
    int lastPlayHalf = 0;
    while (s_mixerRun) {
        AXVoiceOffsets offs;
        AXGetVoiceOffsets(s_axVoice, &offs);
        int playHalf = offs.currentOffset >= static_cast<uint32_t>(HALF_SAMPLES) ? 1 : 0;
        if (playHalf != lastPlayHalf) {
            mixHalf(lastPlayHalf); // the half that just finished playing
            lastPlayHalf = playHalf;
        }
        OSSleepTicks(OSMillisecondsToTicks(2));
    }
    return 0;
}

void setChannelVol(int ch, float vol01) {
    if (vol01 < 0.0f) vol01 = 0.0f;
    if (vol01 > 1.0f) vol01 = 1.0f;
    OSLockMutex(&s_mutex);
    s_voices[ch].volume = static_cast<int32_t>(vol01 * 256.0f);
    OSUnlockMutex(&s_mutex);
}

void startClipOnChannel(int ch, Assets::AudioId clipId, float vol01, bool loop, uint32_t startSample = 0) {
    VoiceState& v = s_voices[ch];
    if (!s_axVoice) return;
    if (vol01 < 0.0f) vol01 = 0.0f;
    if (vol01 > 1.0f) vol01 = 1.0f;

    OSLockMutex(&s_mutex);
    v.active = false;
    const auto& meta = Assets::AUDIO_CLIPS[static_cast<int>(clipId)];
    v.clipIdx = static_cast<uint32_t>(clipId);
    v.loop = loop;
    v.samplePos = 0;
    v.predictor = 0;
    v.stepIndex = 0;
    v.frac = 0;
    v.prev = 0;
    v.cur = 0;
    v.volume = static_cast<int32_t>(vol01 * 256.0f);

    // Fast-forward ADPCM state if resuming BGM
    if (startSample > 0 && startSample < meta.numSamples) {
        const uint8_t* adpcm = g_audio_adpcm_blob + meta.offset;
        for (uint32_t p = 0; p < startSample; ++p) {
            uint8_t byte = adpcm[p >> 1];
            uint8_t nib = (p & 1) ? ((byte >> 4) & 0x0F) : (byte & 0x0F);
            (void)decodeAdpcmNibble(nib, v);
        }
        v.samplePos = startSample;
    }
    v.active = true;
    v.cur = nextSourceSample(v);
    OSUnlockMutex(&s_mutex);
}

void stopChannel(int ch) {
    OSLockMutex(&s_mutex);
    s_voices[ch].active = false;
    s_voices[ch].loop = false;
    OSUnlockMutex(&s_mutex);
}

float effectiveVol(const SfxMeta& m) {
    const auto& s = g_save.settings();
    if (s.muted) return 0.0f;
    float v = static_cast<float>(m.vol) / 1000.0f;
    if (m.sfxScaled) v *= static_cast<float>(s.sfxVolume) / 100.0f;
    return std::min(1.0f, v);
}

float rainVol() {
    const auto& s = g_save.settings();
    if (s.muted) return 0.0f;
    return (0.22f * static_cast<float>(s.sfxVolume) / 100.0f) *
           (static_cast<float>(s_rainFadeMs) / static_cast<float>(RAIN_FADE_TOTAL_MS));
}

float bgmVol() {
    const auto& s = g_save.settings();
    if (s.muted) return 0.0f;
    return 0.175f * (static_cast<float>(s.musicVolume) / 100.0f);
}

Assets::AudioId trackClip(MusicTrack t) {
    switch (t) {
        case MusicTrack::Menu:     return Assets::AudioId::bgm_menu;
        case MusicTrack::Normal:   return Assets::AudioId::bgm_normal;
        case MusicTrack::Boss:     return Assets::AudioId::bgm_boss;
        case MusicTrack::DarkCave: return Assets::AudioId::bgm_darkcave;
        case MusicTrack::NyarBoss: return Assets::AudioId::bgm_nyar_boss;
        case MusicTrack::Credits:  return Assets::AudioId::bgm_credits;
        default:                   return Assets::AudioId::bgm_menu;
    }
}

} // namespace

void AudioSystem::init() {
    OSInitMutex(&s_mutex);
    if (!AXIsInit()) {
        AXInitParams params = {};
        params.renderer = AX_INIT_RENDERER_48KHZ;
        params.pipeline = AX_INIT_PIPELINE_SINGLE;
        AXInitWithParams(&params);
    }

    s_ring = static_cast<int16_t*>(memalign(0x100, RING_SAMPLES * sizeof(int16_t)));
    std::memset(s_ring, 0, RING_SAMPLES * sizeof(int16_t));
    DCFlushRange(s_ring, RING_SAMPLES * sizeof(int16_t));

    s_axVoice = AXAcquireVoice(31, nullptr, nullptr);
    if (!s_axVoice) return;

    AXVoiceBegin(s_axVoice);
    AXSetVoiceType(s_axVoice, 0);
    AXVoiceEnd(s_axVoice);

    AXVoiceVeData ve = { 0x8000, 0 };
    AXSetVoiceVe(s_axVoice, &ve);

    // The mono ring feeds the left and right channels of both the TV and the GamePad
    AXVoiceDeviceMixData mix[6];
    std::memset(mix, 0, sizeof(mix));
    mix[0].bus[0].volume = 0x8000;
    mix[1].bus[0].volume = 0x8000;
    AXSetVoiceDeviceMix(s_axVoice, AX_DEVICE_TYPE_TV, 0, mix);
    AXSetVoiceDeviceMix(s_axVoice, AX_DEVICE_TYPE_DRC, 0, mix);

    AXVoiceOffsets offs = {};
    offs.dataType = AX_VOICE_FORMAT_LPCM16;
    offs.loopingEnabled = AX_VOICE_LOOP_ENABLED;
    offs.loopOffset = 0;
    offs.endOffset = RING_SAMPLES - 1;
    offs.currentOffset = 0;
    offs.data = s_ring;
    AXSetVoiceOffsets(s_axVoice, &offs);

    AXVoiceSrc src = {};
    src.ratio = static_cast<uint32_t>(static_cast<float>(OUT_RATE) / static_cast<float>(AXGetInputSamplesPerSec()) * 65536.0f);
    AXSetVoiceSrcType(s_axVoice, AX_VOICE_SRC_TYPE_NONE);
    AXSetVoiceSrc(s_axVoice, &src);
    AXSetVoiceState(s_axVoice, AX_VOICE_STATE_PLAYING);

    s_mixerRun = true;
    OSCreateThread(&s_mixerThread, mixerThread, 0, nullptr, s_mixerStack + MIXER_STACK_SIZE, MIXER_STACK_SIZE, 10, OS_THREAD_ATTRIB_AFFINITY_ANY);
    OSSetThreadName(&s_mixerThread, "Glimmerdeep audio mixer");
    OSResumeThread(&s_mixerThread);

    ready_ = true;
    applySettings();
}

void AudioSystem::shutdown() {
    if (!ready_) return;
    ready_ = false;
    s_mixerRun = false;
    OSJoinThread(&s_mixerThread, nullptr);
    AXSetVoiceState(s_axVoice, AX_VOICE_STATE_STOPPED);
    AXFreeVoice(s_axVoice);
    s_axVoice = nullptr;
    std::free(s_ring);
    s_ring = nullptr;
}

void AudioSystem::applySettings() {
    if (!ready_) return;
    if (s_voices[CH_BGM].active) setChannelVol(CH_BGM, bgmVol());
    if (s_voices[CH_FLAME].active) setChannelVol(CH_FLAME, effectiveVol(sfxMeta(SfxId::Flamethrower)));
    if (s_voices[CH_LASER].active) setChannelVol(CH_LASER, effectiveVol(sfxMeta(SfxId::LaserLoop)));
    if (s_voices[CH_GRAPPLE].active) setChannelVol(CH_GRAPPLE, effectiveVol(sfxMeta(SfxId::GrappleReel)));
    if (s_voices[CH_CICADA].active) setChannelVol(CH_CICADA, effectiveVol(sfxMeta(SfxId::CicadaLoop)));
    if (s_voices[CH_LAUGH].active) setChannelVol(CH_LAUGH, effectiveVol(sfxMeta(SfxId::BossLaugh)));
    if (s_voices[CH_RAIN].active) setChannelVol(CH_RAIN, rainVol());
}

void AudioSystem::setMusicTrack(MusicTrack track) {
    if (track == currentTrack_) return;
    if (currentTrack_ != MusicTrack::None && s_voices[CH_BGM].active) {
        s_trackSamplePos[static_cast<int>(currentTrack_)] = s_voices[CH_BGM].samplePos;
    }
    MusicTrack prev = currentTrack_;
    currentTrack_ = track;
    if (prev == MusicTrack::NyarBoss) stopBossLaughLoop();
    if (!ready_) return;

    if (track == MusicTrack::None) {
        stopChannel(CH_BGM);
        return;
    }
    bool restart = (track == MusicTrack::Boss || track == MusicTrack::NyarBoss || track == MusicTrack::Credits);
    uint32_t startPos = restart ? 0u : s_trackSamplePos[static_cast<int>(track)];
    startClipOnChannel(CH_BGM, trackClip(track), bgmVol(), true, startPos);
}

void AudioSystem::update(float deltaMs) {
    s_elapsedMs += static_cast<uint32_t>(std::max(1.0f, deltaMs));
    if (!ready_) return;

    // Rain fade 800ms
    int dMs = static_cast<int>(deltaMs);
    if (s_rainActive && s_rainFadeMs < RAIN_FADE_TOTAL_MS) {
        s_rainFadeMs = std::min(RAIN_FADE_TOTAL_MS, s_rainFadeMs + dMs);
    } else if (!s_rainActive && s_rainFadeMs > 0) {
        s_rainFadeMs = std::max(0, s_rainFadeMs - dMs);
    }
    if (s_rainActive || s_rainFadeMs > 0) {
        float v = rainVol();
        if (s_voices[CH_RAIN].active && s_rainVoiceAcid != s_rainAcid) stopChannel(CH_RAIN);
        if (!s_voices[CH_RAIN].active) {
            s_rainVoiceAcid = s_rainAcid;
            startClipOnChannel(CH_RAIN, s_rainAcid ? Assets::AudioId::sfx_acid_rain_loop : Assets::AudioId::sfx_rain_loop, v, true);
        } else {
            setChannelVol(CH_RAIN, v);
        }
    } else if (s_voices[CH_RAIN].active) {
        stopChannel(CH_RAIN);
    }

    // Boss evil laugh replays 1s after finishing
    if (s_laughActive && !s_voices[CH_LAUGH].active) {
        s_laughWaitMs += dMs;
        if (s_laughWaitMs >= 1000) {
            s_laughWaitMs = 0;
            SfxMeta m = sfxMeta(SfxId::BossLaugh);
            startClipOnChannel(CH_LAUGH, m.clip, effectiveVol(m), false);
        }
    }
}

void AudioSystem::playSfx(SfxId sfx) {
    if (!ready_ || g_save.settings().muted) return;
    if (sfx == SfxId::GrappleReel || sfx == SfxId::Flamethrower || sfx == SfxId::LaserLoop ||
        sfx == SfxId::RainLoop || sfx == SfxId::CicadaLoop || sfx == SfxId::BossLaugh) {
        return;
    }
    SfxMeta m = sfxMeta(sfx);
    if (m.sfxScaled && g_save.settings().sfxVolume == 0) return;

    int idx = static_cast<int>(sfx);
    if (m.debounceMs > 0) {
        if (s_lastSfxMs[idx] != 0 && (s_elapsedMs - s_lastSfxMs[idx]) < m.debounceMs) return;
        s_lastSfxMs[idx] = s_elapsedMs;
    }
    int ch = s_nextOneShot;
    s_nextOneShot = (ch + 1 >= VOICE_COUNT) ? CH_FIRST_ONESHOT : (ch + 1);
    startClipOnChannel(ch, m.clip, effectiveVol(m), false);
}

static void toggleSimpleLoop(int ch, SfxId sfx, bool& flag, bool active, bool ready) {
    if (!ready || flag == active) return;
    flag = active;
    if (active) {
        SfxMeta m = sfxMeta(sfx);
        startClipOnChannel(ch, m.clip, effectiveVol(m), true);
    } else {
        stopChannel(ch);
    }
}

void AudioSystem::setRainActive(bool active, bool acid) { if (!ready_) return; s_rainActive = active; if (active) s_rainAcid = acid; }
void AudioSystem::setCicadaActive(bool active) { toggleSimpleLoop(CH_CICADA, SfxId::CicadaLoop, s_cicadaActive, active, ready_); }
void AudioSystem::setFlamethrowerActive(bool active) { toggleSimpleLoop(CH_FLAME, SfxId::Flamethrower, s_flameActive, active, ready_); }
void AudioSystem::setLaserActive(bool active) { toggleSimpleLoop(CH_LASER, SfxId::LaserLoop, s_laserActive, active, ready_); }
void AudioSystem::setGrappleReelActive(bool active) { toggleSimpleLoop(CH_GRAPPLE, SfxId::GrappleReel, s_grappleActive, active, ready_); }

void AudioSystem::stopAllGameplayLoops() {
    setRainActive(false);
    setCicadaActive(false);
    setFlamethrowerActive(false);
    setLaserActive(false);
    setGrappleReelActive(false);
}

void AudioSystem::startBossLaughLoop() {
    if (!ready_ || s_laughActive) return;
    s_laughActive = true;
    s_laughWaitMs = 0;
    SfxMeta m = sfxMeta(SfxId::BossLaugh);
    startClipOnChannel(CH_LAUGH, m.clip, effectiveVol(m), false);
}

void AudioSystem::stopBossLaughLoop() {
    s_laughActive = false;
    s_laughWaitMs = 0;
    stopChannel(CH_LAUGH);
}
