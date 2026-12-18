// The five merchants (16x22): 0 Mimi (atlas sprite obj_merchant) plus four recoloured variants, some with facial hair.
// Variants 1-4 are drawn as cached horizontal colour runs. Rows and palettes mirror the Phaser reference.
#pragma once
#include <cstdint>
#include <vector>

static const char* const MERCHANT_NAMES[5] = { "Mimi", "Bram", "Odette", "Gus", "Pip" };
constexpr int MERCHANT_COUNT = 5;

static inline int clampMerchantId(int id) { return (id >= 0 && id < MERCHANT_COUNT) ? id : 0; }
static inline const char* merchantName(int id) { return MERCHANT_NAMES[clampMerchantId(id)]; }

struct MerchantRun { int x, y, w; uint32_t col; };

static const std::vector<MerchantRun>& merchantRuns(int id) {
    static const char* const base[15] = {
        ".....oooooo.....",
        "....oHHHHHHo....",
        "...oHHHHHHHHo...",
        "..oHHHHHHHHHHo..",
        ".oTTTTTTTTTTTTo.",
        "..oSSSSSSSSSSo..",
        "..oSSeSSSSSeSo..",
        "..oSSSSSSSSSSo..",
        "...oCCCCCCCCo...",
        "..oCCCCCCCCCCo..",
        "..oCCGGGGGGCCo..",
        "..oCCCCCCCCCCo..",
        "..oCCCCCCCCCCo..",
        "...oCCooooCCo...",
        "...ooo....ooo...",
    };
    struct Edit { int row; const char* text; };
    struct Variant { Edit edits[3]; int editCount; uint32_t o, H, T, S, e, C, G, extraKey, extra; };
    // extraKey: 'B' beard, 'M' moustache, 'W' white beard (0 = none)
    static const Variant variants[5] = {
        { {}, 0, 0x100d24, 0x5b3a70, 0xffd275, 0xffe5d9, 0x100d24, 0xe0569c, 0xffd275, 0, 0 },
        { { { 7, "..oSBBBBBBBBSo.." }, { 8, "...oCBBBBBBCo..." } }, 2, 0x100d24, 0x1e3a8a, 0xffd275, 0xf1d0b0, 0x100d24, 0x3b82f6, 0xffd275, 'B', 0x5b3a1e },
        { {}, 0, 0x100d24, 0x14532d, 0xfde68a, 0xe0ac69, 0x100d24, 0x22c55e, 0xfde68a, 0, 0 },
        { { { 7, "..oSSMMSSMMSSo.." } }, 1, 0x100d24, 0x7c2d12, 0xfbbf24, 0xf1c27d, 0x100d24, 0xf97316, 0xfde68a, 'M', 0x2b1a0e },
        { { { 7, "..oSWWWWWWWWSo.." }, { 8, "...oWWWWWWWWo..." }, { 9, "..oCCWWWWWWCCo.." } }, 3, 0x100d24, 0x4c1d95, 0xfcd34d, 0x8d5524, 0x100d24, 0xa855f7, 0xfcd34d, 'W', 0xe5e7eb },
    };
    static std::vector<MerchantRun> cache[5];
    static bool built[5] = {};
    const int slot = clampMerchantId(id);
    auto& runs = cache[slot];
    if (built[slot]) return runs;
    built[slot] = true;

    const Variant& v = variants[slot];
    for (int y = 0; y < 15; ++y) {
        const char* row = base[y];
        for (int i = 0; i < v.editCount; ++i) if (v.edits[i].row == y) row = v.edits[i].text;
        auto colourOf = [&](char c) -> int64_t {
            switch (c) {
                case 'o': return v.o;
                case 'H': return v.H;
                case 'T': return v.T;
                case 'S': return v.S;
                case 'e': return v.e;
                case 'C': return v.C;
                case 'G': return v.G;
                default: return (v.extraKey && c == static_cast<char>(v.extraKey)) ? static_cast<int64_t>(v.extra) : -1;
            }
        };
        int x = 0;
        while (x < 16) {
            int64_t col = colourOf(row[x]);
            if (col < 0) { ++x; continue; }
            int start = x;
            while (x < 16 && colourOf(row[x]) == col) ++x;
            runs.push_back({ start, y, x - start, static_cast<uint32_t>(col) });
        }
    }
    return runs;
}

// Centred like the atlas sprite: (cx, cy) is the middle of the 16x22 canvas.
template <typename Gfx>
static void drawMerchantVariant(Gfx& gfx, int id, float cx, float cy) {
    for (const auto& r : merchantRuns(id)) {
        gfx.fillRect(cx - 8.0f + r.x, cy - 11.0f + r.y, static_cast<float>(r.w), 1.0f, r.col);
    }
}
