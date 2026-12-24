import json
import math
import os
import struct
import subprocess
import zlib
from pathlib import Path
from PIL import Image

ROOT = Path(__file__).resolve().parent.parent
RAW_DIR = ROOT / "_tmp" / "raw_sprites"
AUDIO_SRC = ROOT.parent / "glimmerdeep" / "src" / "audio"
CACERT_SRC = ROOT.parent / "glimmerdeep-3ds" / "romfs" / "cacert.pem"
OUT_DIR = ROOT / "assets_gen"
OUT_DIR.mkdir(parents=True, exist_ok=True)

# ---------------------------------------------------------------------------
# 1. Pack all sprites (except menu_splash) into a 512x512 (or 512x1024) atlas
# ---------------------------------------------------------------------------
manifest = json.loads((RAW_DIR / "manifest.json").read_text(encoding="utf-8"))
# The 8 newer DLC skins come from extract_phaser_assets.mjs (or tools/extract_custom_skins.mjs, which needs no Electron)
CUSTOM_SKIN_KEYS = [f"player_{s}" for s in (
    "raider", "nyarlathotep", "emperor", "chicken_man", "banana_man", "biohazard",
    "demoness", "flames")]
CUSTOM_SKIN_KEYS += [f"pet_{p}" for p in ("snow_bunny", "cocoa_bunny", "lop_bunny", "sleepy_turtle", "garden_snake")]
missing_skins = [k for k in CUSTOM_SKIN_KEYS if not any(e["key"] == k for e in manifest)]
if missing_skins:
    raise SystemExit(f"Missing sheets {missing_skins}: run tools/extract_custom_skins.mjs for skins, or update the Phaser repo and re-run extract_phaser_assets.mjs (required for pet_* sheets)")
sprites = [e for e in manifest if e["key"] != "menu_splash"]

# Sort tallest first for tight shelf packing
sprites.sort(key=lambda s: (-s["h"], -s["w"], s["key"]))

ATLAS_W = 512
pad = 1
x_cur, y_cur, row_h = 1, 1, 0
placements = []
for s in sprites:
    w, h = s["w"], s["h"]
    if x_cur + w + pad > ATLAS_W:
        x_cur = 1
        y_cur += row_h + pad
        row_h = 0
    placements.append((s, x_cur, y_cur))
    x_cur += w + pad
    if h > row_h:
        row_h = h

req_h = y_cur + row_h + pad
ATLAS_H = 1
while ATLAS_H < req_h:
    ATLAS_H *= 2
print(f"Packed {len(placements)} sprites into {ATLAS_W}x{ATLAS_H} (used height {req_h})")

atlas_img = Image.new("RGBA", (ATLAS_W, ATLAS_H), (0, 0, 0, 0))
for s, px, py in placements:
    im = Image.open(RAW_DIR / f"{s['key']}.png").convert("RGBA")
    atlas_img.paste(im, (px, py))

# Convert RGBA8 image to Wii GX_TF_RGBA8 (4x4 tiles, 64 bytes/tile: 32 bytes AR, 32 bytes GB)
def to_gx_rgba8(img: Image.Image) -> bytes:
    w, h = img.size
    assert w % 4 == 0 and h % 4 == 0
    pix = img.tobytes()
    out = bytearray((w * h) * 4)
    pos = 0
    for ty in range(0, h, 4):
        for tx in range(0, w, 4):
            # First 32 bytes: A, R
            for y in range(4):
                row_off = ((ty + y) * w + tx) * 4
                for x in range(4):
                    i = row_off + x * 4
                    out[pos] = pix[i + 3]     # A
                    out[pos + 1] = pix[i + 0] # R
                    pos += 2
            # Next 32 bytes: G, B
            for y in range(4):
                row_off = ((ty + y) * w + tx) * 4
                for x in range(4):
                    i = row_off + x * 4
                    out[pos] = pix[i + 1]     # G
                    out[pos + 1] = pix[i + 2] # B
                    pos += 2
    return bytes(out)

# Convert RGB565 image to Wii GX_TF_RGB565 (4x4 tiles, 32 bytes/tile, big-endian u16)
def to_gx_rgb565(img: Image.Image) -> bytes:
    w, h = img.size
    assert w % 4 == 0 and h % 4 == 0
    pix = img.convert("RGB").tobytes()
    out = bytearray((w * h) * 2)
    pos = 0
    for ty in range(0, h, 4):
        for tx in range(0, w, 4):
            for y in range(4):
                row_off = ((ty + y) * w + tx) * 3
                for x in range(4):
                    i = row_off + x * 3
                    r, g, b = pix[i], pix[i + 1], pix[i + 2]
                    val = ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)
                    out[pos] = (val >> 8) & 0xFF
                    out[pos + 1] = val & 0xFF
                    pos += 2
    return bytes(out)

# Simple byte LZSS compressor (extremely fast 25-line C++ decompressor on Wii, ~8:1 compression for pixel art)
# Format: flags byte (bit i = 1 -> literal byte; bit i = 0 -> 2-byte match: 12-bit dist-1 (1..4096), 4-bit len-3 (3..18))
def lzss_compress(data: bytes) -> bytes:
    n = len(data)
    out = bytearray()
    i = 0
    while i < n:
        flag_pos = len(out)
        out.append(0)
        flags = 0
        for bit in range(8):
            if i >= n:
                break
            best_len = 0
            best_dist = 0
            start = max(0, i - 4096)
            max_l = min(18, n - i)
            if max_l >= 3:
                # Hash-free fast search using rfind for 3-byte prefix
                sub3 = data[i:i+3]
                pos = data.rfind(sub3, start, i)
                while pos != -1:
                    l = 3
                    while l < max_l and data[pos + l] == data[i + l]:
                        l += 1
                    if l > best_len:
                        best_len = l
                        best_dist = i - pos
                        if best_len == 18:
                            break
                    pos = data.rfind(sub3, start, pos)
            if best_len >= 3:
                code = ((best_dist - 1) << 4) | (best_len - 3)
                out.append((code >> 8) & 0xFF)
                out.append(code & 0xFF)
                i += best_len
            else:
                flags |= (1 << bit)
                out.append(data[i])
                i += 1
        out[flag_pos] = flags
    return bytes(out)

atlas_gx = to_gx_rgba8(atlas_img)
atlas_comp = lzss_compress(atlas_gx)
print(f"Atlas GX_TF_RGBA8: {len(atlas_gx)} bytes -> LZSS {len(atlas_comp)} bytes")

splash_src = Image.open(RAW_DIR / "menu_splash.png").convert("RGB")
splash_pad = Image.new("RGB", (480, 272), (11, 9, 23))
splash_pad.paste(splash_src, (0, 0))
splash_gx = to_gx_rgb565(splash_pad)
splash_comp = lzss_compress(splash_gx)
print(f"Splash GX_TF_RGB565 (480x272): {len(splash_gx)} bytes -> LZSS {len(splash_comp)} bytes")

# ---------------------------------------------------------------------------
# 2. Generate synthesized SFX tones (from SoundSystem.ts) + encode all audio to IMA-ADPCM
# ---------------------------------------------------------------------------
IMA_INDEX_TABLE = [-1, -1, -1, -1, 2, 4, 6, 8, -1, -1, -1, -1, 2, 4, 6, 8]
IMA_STEP_TABLE = [
    7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45,
    50, 55, 60, 66, 73, 80, 88, 97, 107, 118, 130, 143, 157, 173, 190, 209, 230,
    253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963,
    1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327,
    3660, 4026, 4428, 4871, 5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487,
    12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767
]

def encode_ima_adpcm(samples: list[int]) -> bytes:
    if not samples:
        return b""
    predictor = 0
    step_index = 0
    out = bytearray()
    cur_byte = 0
    low_nibble = True
    for s in samples:
        step = IMA_STEP_TABLE[step_index]
        diff = s - predictor
        nibble = 0
        if diff < 0:
            nibble = 8
            diff = -diff
        delta = step >> 3
        if diff >= step:
            nibble |= 4
            diff -= step
            delta += step
        if diff >= (step >> 1):
            nibble |= 2
            diff -= (step >> 1)
            delta += (step >> 1)
        if diff >= (step >> 2):
            nibble |= 1
            delta += (step >> 2)
        if nibble & 8:
            predictor -= delta
        else:
            predictor += delta
        if predictor > 32767:
            predictor = 32767
        elif predictor < -32768:
            predictor = -32768
        step_index += IMA_INDEX_TABLE[nibble]
        if step_index < 0:
            step_index = 0
        elif step_index > 88:
            step_index = 88
        if low_nibble:
            cur_byte = nibble & 0x0F
            low_nibble = False
        else:
            cur_byte |= (nibble & 0x0F) << 4
            out.append(cur_byte)
            low_nibble = True
    if not low_nibble:
        out.append(cur_byte)
    return bytes(out)

def synth_tone(segs, rate=22050):
    # segs: list of (f0, f1, dur, wave, gain)
    samples = []
    for f0, f1, dur, wave, gain in segs:
        n = int(rate * dur)
        phase = 0.0
        for i in range(n):
            t = i / max(1, n - 1)
            # exponential frequency ramp like WebAudio exponentialRampToValueAtTime
            freq = f0 * ((max(20.0, f1) / max(20.0, f0)) ** t)
            # exponential gain ramp from gain to 0.001
            amp = gain * ((0.001 / max(0.001, gain)) ** t)
            phase += freq / rate
            p = phase % 1.0
            if wave == "sine":
                v = math.sin(2.0 * math.pi * p)
            elif wave == "square":
                v = 1.0 if p < 0.5 else -1.0
            elif wave == "sawtooth":
                v = 2.0 * p - 1.0
            else: # triangle
                v = 4.0 * p if p < 0.25 else (2.0 - 4.0 * p if p < 0.75 else 4.0 * p - 4.0)
            s = int(max(-32767, min(32767, v * amp * 32767.0)))
            samples.append(s)
    return samples

def synth_mix(layers, rate=22050):
    # layers: list of (f0, f1, dur, wave, gain, start_sec); overlapped (summed), peak-normalized.
    # Returns (samples, peak) where peak is the pre-normalization peak (use it to scale the sfx volume).
    mixed = []
    for f0, f1, dur, wave, gain, start in layers:
        off = int(rate * start)
        seg = synth_tone([(f0, f1, dur, wave, gain)], rate)
        if len(mixed) < off + len(seg):
            mixed.extend([0] * (off + len(seg) - len(mixed)))
        for i, s in enumerate(seg):
            mixed[off + i] += s
    peak = max(1, max(abs(s) for s in mixed)) / 32767.0
    if peak <= 1.0:
        return mixed, 1.0
    return [int(s / peak) for s in mixed], peak

def ogg_to_pcm(path: Path, rate: int) -> list[int]:
    proc = subprocess.run(
        ["ffmpeg", "-v", "error", "-i", str(path), "-ac", "1", "-ar", str(rate), "-f", "s16le", "-"],
        capture_output=True,
        check=True,
    )
    raw = proc.stdout
    count = len(raw) // 2
    return list(struct.unpack(f"<{count}h", raw[:count * 2]))

AUDIO_TRACKS = [
    ("bgm_menu", AUDIO_SRC / "menutheme.ogg", 14000),
    ("bgm_normal", AUDIO_SRC / "lakeshrine.ogg", 12000),
    ("bgm_boss", AUDIO_SRC / "suspicious.ogg", 16000),
    ("bgm_darkcave", AUDIO_SRC / "darkcave.ogg", 14000),
    ("bgm_nyar_boss", AUDIO_SRC / "bossmusic.ogg", 16000),
    ("bgm_credits", AUDIO_SRC / "credittheme.ogg", 16000),
]

OGG_SFX = [
    ("sfx_explosion", "explosion.ogg", 22050),
    ("sfx_stomp", "stomp.ogg", 22050),
    ("sfx_meteor_crash", "meteorcrash.ogg", 22050),
    ("sfx_grapple_hit", "grapplehit.ogg", 22050),
    ("sfx_arrow_hit", "arrowhit.ogg", 22050),
    ("sfx_bow_draw", "bowdraw.ogg", 22050),
    ("sfx_bubble_pop", "bubblepop.ogg", 22050),
    ("sfx_heavy_slam", "heavyslam.ogg", 22050),
    ("sfx_laser_powerup", "laserpowerup.ogg", 22050),
    ("sfx_lightning", "lightningelectric.ogg", 22050),
    ("sfx_magic_shoot", "magicshoot.ogg", 22050),
    ("sfx_merchant_buy", "merchantpurchase.ogg", 22050),
    ("sfx_necromancy", "necromancysummon.ogg", 22050),
    ("sfx_puzzle_success", "puzzlesuccess.ogg", 22050),
    ("sfx_slime_jump", "slimejump.ogg", 22050),
    ("sfx_spore_poof", "sporepoof.ogg", 22050),
    ("sfx_floor_slam", "weaponfloorslam.ogg", 22050),
    ("sfx_slash", "weaponslash.ogg", 22050),
    ("sfx_stab", "weaponstab.ogg", 22050),
    ("sfx_whip", "weaponwhip.ogg", 22050),
    ("sfx_wind_gust", "windgust.ogg", 22050),
    ("sfx_boss_awaken", "bossawaken.ogg", 22050),
    ("sfx_boss_spawn", "bossspawn.ogg", 22050),
    ("sfx_boss_dead", "bossdead.ogg", 22050),
    ("sfx_boss_laugh", "bossevillaugh.ogg", 22050),
    ("sfx_grapple_reel", "grapplereel.ogg", 16000),
    ("sfx_flamethrower", "flamethrowerloop.ogg", 16000),
    ("sfx_laser_loop", "laserloop.ogg", 16000),
    ("sfx_rain_loop", "rainloop.ogg", 14000),
    ("sfx_acid_rain_loop", "acidrainloop.ogg", 14000),
    ("sfx_cicada_loop", "cicadaloop.ogg", 16000),
]

SYNTH_SFX = [
    ("sfx_tone_swing", [(360, 140, 0.09, "triangle", 0.5)]),
    ("sfx_tone_shoot", [(580, 260, 0.10, "square", 0.35)]),
    ("sfx_tone_enemy_shoot", [(420, 170, 0.075, "square", 0.30)]),
    ("sfx_tone_hit", [(180, 70, 0.11, "sawtooth", 0.5)]),
    ("sfx_tone_player_hurt", [(140, 55, 0.18, "sawtooth", 0.65)]),
    ("sfx_tone_dodge", [(300, 520, 0.12, "sine", 0.45)]),
    ("sfx_tone_pickup", [(523, 784, 0.11, "sine", 0.5)]),
    ("sfx_tone_break", [(240, 80, 0.22, "square", 0.55)]),
    ("sfx_tone_unlock", [(440, 660, 0.09, "triangle", 0.5), (660, 880, 0.16, "triangle", 0.5)]),
    ("sfx_tone_heal", [(440, 587, 0.10, "sine", 0.5), (587, 880, 0.18, "sine", 0.5)]),
]

# Layered tones (playEnemySpawn): the shimmer starts 110 ms after the swell. Gains keep the
# TS tone() ratios (0.09 : 0.035 : 0.035); audio.cpp's SfxId::EnemySpawn volume carries the loudness.
MIX_SFX = [
    ("sfx_tone_enemy_spawn", [
        (80, 240, 0.36, "sine", 1.0, 0.0),
        (160, 420, 0.30, "triangle", 0.39, 0.0),
        (720, 190, 0.26, "triangle", 0.39, 0.11),
    ]),
    # playSqueak (Chicken Man hurt): two rising square chirps 70 ms apart. TS gains 0.05 / 0.045 scaled
    # by the same ~6.5x as sfx_tone_player_hurt (TS 0.1 -> 0.65).
    ("sfx_tone_squeak", [
        (1250, 2300, 0.07, "square", 0.325, 0.0),
        (1500, 2700, 0.09, "square", 0.2925, 0.07),
    ]),
]

audio_entries = []
audio_blob = bytearray()

for name, path, rate in AUDIO_TRACKS:
    pcm = ogg_to_pcm(path, rate)
    adpcm = encode_ima_adpcm(pcm)
    audio_entries.append((name, rate, len(pcm), len(audio_blob), len(adpcm)))
    audio_blob.extend(adpcm)

for name, fname, rate in OGG_SFX:
    pcm = ogg_to_pcm(AUDIO_SRC / fname, rate)
    adpcm = encode_ima_adpcm(pcm)
    audio_entries.append((name, rate, len(pcm), len(audio_blob), len(adpcm)))
    audio_blob.extend(adpcm)

for name, segs in SYNTH_SFX:
    rate = 22050
    pcm = synth_tone(segs, rate)
    adpcm = encode_ima_adpcm(pcm)
    audio_entries.append((name, rate, len(pcm), len(audio_blob), len(adpcm)))
    audio_blob.extend(adpcm)

for name, layers in MIX_SFX:
    rate = 22050
    pcm, _peak = synth_mix(layers, rate)
    adpcm = encode_ima_adpcm(pcm)
    audio_entries.append((name, rate, len(pcm), len(audio_blob), len(adpcm)))
    audio_blob.extend(adpcm)

print(f"Total audio ADPCM blob: {len(audio_blob)} bytes ({len(audio_entries)} clips)")

# ---------------------------------------------------------------------------
# 3. Write generated C++ headers & data sources into assets_gen/
# ---------------------------------------------------------------------------
def write_c_bytes(f, sym: str, data: bytes):
    f.write(f"extern const unsigned char {sym}[{len(data)}] = {{\n")
    for i in range(0, len(data), 16):
        chunk = data[i:i+16]
        f.write("  " + ",".join(f"0x{b:02x}" for b in chunk) + ",\n")
    f.write("};\n")
    f.write(f"extern const unsigned int {sym}_size = {len(data)};\n\n")

# gfx_data.cpp
with (OUT_DIR / "gfx_data.cpp").open("w", encoding="utf-8") as f:
    f.write("// Auto-generated by tools/pack_wii_assets.py\n")
    write_c_bytes(f, "g_atlas_lzss", atlas_comp)
    write_c_bytes(f, "g_splash_lzss", splash_comp)

# audio_data.cpp
with (OUT_DIR / "audio_data.cpp").open("w", encoding="utf-8") as f:
    f.write("// Auto-generated by tools/pack_wii_assets.py\n")
    write_c_bytes(f, "g_audio_adpcm_blob", bytes(audio_blob))

# cacert_data.cpp
cacert_bytes = CACERT_SRC.read_bytes() + b"\x00"
with (OUT_DIR / "cacert_data.cpp").open("w", encoding="utf-8") as f:
    f.write("// Auto-generated by tools/pack_wii_assets.py\n")
    write_c_bytes(f, "g_cacert_pem", cacert_bytes)

# assets_meta.hpp
with (OUT_DIR / "assets_meta.hpp").open("w", encoding="utf-8") as f:
    f.write("#pragma once\n#include <cstdint>\n#include <cstring>\n\nnamespace Assets {\n\n")
    f.write(f"inline constexpr int ATLAS_W = {ATLAS_W};\n")
    f.write(f"inline constexpr int ATLAS_H = {ATLAS_H};\n")
    f.write(f"inline constexpr int ATLAS_RAW_SIZE = {len(atlas_gx)};\n")
    f.write(f"inline constexpr int SPLASH_W = 480;\n")
    f.write(f"inline constexpr int SPLASH_H = 272;\n")
    f.write(f"inline constexpr int SPLASH_RAW_SIZE = {len(splash_gx)};\n\n")

    f.write("enum class TexId : uint16_t {\n")
    for s, _, _ in placements:
        f.write(f"    {s['key']},\n")
    f.write("    COUNT\n};\n\n")

    f.write("struct SpriteMeta {\n")
    f.write("    const char* key;\n")
    f.write("    uint16_t x, y, w, h;\n")
    f.write("    uint8_t frameCount;\n")
    f.write("    uint16_t frameW, frameH;\n")
    f.write("};\n\n")

    f.write("inline const SpriteMeta SPRITES[static_cast<int>(TexId::COUNT)] = {\n")
    for s, px, py in placements:
        frames = s["frames"]
        fc = max(1, len(frames))
        fw = frames[0]["w"] if frames else s["w"]
        fh = frames[0]["h"] if frames else s["h"]
        f.write(f'    {{ "{s["key"]}", {px}, {py}, {s["w"]}, {s["h"]}, {fc}, {fw}, {fh} }},\n')
    f.write("};\n\n")

    f.write("inline TexId findTexId(const char* key) {\n")
    f.write("    if (!key) return TexId::COUNT;\n")
    f.write("    for (int i = 0; i < static_cast<int>(TexId::COUNT); ++i) {\n")
    f.write("        if (std::strcmp(SPRITES[i].key, key) == 0) return static_cast<TexId>(i);\n")
    f.write("    }\n")
    f.write("    return TexId::COUNT;\n")
    f.write("}\n\n")

    f.write("enum class AudioId : uint16_t {\n")
    for name, _, _, _, _ in audio_entries:
        f.write(f"    {name},\n")
    f.write("    COUNT\n};\n\n")

    f.write("struct AudioClipMeta {\n")
    f.write("    const char* key;\n")
    f.write("    uint32_t rate;\n")
    f.write("    uint32_t numSamples;\n")
    f.write("    uint32_t offset;\n")
    f.write("    uint32_t adpcmBytes;\n")
    f.write("};\n\n")

    f.write("inline const AudioClipMeta AUDIO_CLIPS[static_cast<int>(AudioId::COUNT)] = {\n")
    for name, rate, nsamp, off, abytes in audio_entries:
        f.write(f'    {{ "{name}", {rate}u, {nsamp}u, {off}u, {abytes}u }},\n')
    f.write("};\n\n")

    f.write("} // namespace Assets\n\n")
    f.write("extern const unsigned char g_atlas_lzss[];\nextern const unsigned int g_atlas_lzss_size;\n")
    f.write("extern const unsigned char g_splash_lzss[];\nextern const unsigned int g_splash_lzss_size;\n")
    f.write("extern const unsigned char g_audio_adpcm_blob[];\nextern const unsigned int g_audio_adpcm_blob_size;\n")
    f.write("extern const unsigned char g_cacert_pem[];\nextern const unsigned int g_cacert_pem_size;\n")

print("Generated assets_gen/ successfully!")
