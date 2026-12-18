#include <array>
// Floor-themed 16x20 shrine and altar sprites (2.5D: top and front faces), drawn as cached colour runs.
// Stone blends wallTop toward floorLight (lifted toward the accent when dark); the glow is the biome accent.
struct StoneRun { int x, y, w; uint32_t col; };

struct StonePalette { int32_t outline, top, hi, front, shadow, glow, glowHi, glowLo; };

static StonePalette themedStone(int levelIndex) {
    const auto& biome = Data::BIOMES[std::max(0, std::min(levelIndex, Data::BIOME_COUNT - 1))];
    using V3 = std::array<double, 3>;
    auto rgb = [](uint32_t c) { return V3{ double((c >> 16) & 255u), double((c >> 8) & 255u), double(c & 255u) }; };
    auto scale = [](V3 v, double f) { return V3{ v[0] * f, v[1] * f, v[2] * f }; };
    auto blend = [](V3 a, V3 b, double t) {
        return V3{ a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t, a[2] + (b[2] - a[2]) * t };
    };
    auto pack = [](V3 v) {
        auto cl = [](double n) { return std::max(0, std::min(255, static_cast<int>(std::floor(n + 0.5)))); };
        return static_cast<int32_t>((cl(v[0]) << 16) | (cl(v[1]) << 8) | cl(v[2]));
    };
    const V3 accent = rgb(biome.accent);
    V3 stone = blend(rgb(biome.wallTop), rgb(biome.floorLight), 0.2);
    const double lum = 0.3 * stone[0] + 0.59 * stone[1] + 0.11 * stone[2];
    if (lum < 70.0) stone = blend(stone, accent, 0.3);
    StonePalette p;
    p.outline = pack(scale(rgb(biome.floorDark), 0.5));
    p.top = pack(scale(stone, 1.1));
    p.hi = pack(scale(stone, 1.45));
    p.front = pack(scale(stone, 0.65));
    p.shadow = pack(scale(stone, 0.45));
    p.glow = pack(accent);
    p.glowHi = pack(blend(accent, V3{ 255, 255, 255 }, 0.6));
    p.glowLo = pack(scale(accent, 0.6));
    return p;
}

static const std::vector<StoneRun>& stoneSpriteRuns(int levelIndex, bool altar) {
    static std::vector<StoneRun> cache[2][7];
    static bool built[2][7] = {};
    const int slot = std::max(0, std::min(levelIndex, 6));
    auto& runs = cache[altar ? 1 : 0][slot];
    if (built[altar ? 1 : 0][slot]) return runs;
    built[altar ? 1 : 0][slot] = true;

    constexpr int W = 16, H = 20;
    int32_t px[H][W];
    for (auto& row : px) for (auto& v : row) v = -1;
    auto rect = [&](int x, int y, int w, int h, int32_t col) {
        for (int yy = std::max(0, y); yy < std::min(H, y + h); ++yy)
            for (int xx = std::max(0, x); xx < std::min(W, x + w); ++xx) px[yy][xx] = col;
    };

    const StonePalette t = themedStone(levelIndex);
    if (!altar) {
        static const char* heart[] = { ".oo..oo.", "oHHooGGo", "oHGGGGGo", "oGGGGGGo", ".oGGGGo.", "..oGGo..", "...oo..." };
        for (int y = 0; y < 7; ++y)
            for (int x = 0; heart[y][x]; ++x) {
                const char ch = heart[y][x];
                if (ch == '.') continue;
                rect(4 + x, y, 1, 1, ch == 'o' ? t.glowLo : ch == 'H' ? t.glowHi : t.glow);
            }
        rect(1, 8, 14, 11, t.outline);
        rect(2, 9, 12, 4, t.top);
        rect(2, 9, 12, 1, t.hi);
        rect(2, 13, 12, 5, t.front);
        rect(2, 17, 12, 1, t.shadow);
        rect(8, 14, 1, 3, t.shadow);
        rect(4, 15, 1, 1, t.shadow);
        rect(6, 10, 4, 2, t.glowLo);
        rect(7, 10, 2, 1, t.glow);
        rect(7, 14, 2, 3, t.glow);
        rect(6, 15, 4, 1, t.glow);
    } else {
        rect(3, 1, 10, 14, t.outline);
        rect(4, 2, 8, 3, t.top);
        rect(4, 2, 8, 1, t.hi);
        rect(4, 5, 8, 9, t.front);
        rect(4, 13, 8, 1, t.shadow);
        rect(5, 5, 1, 2, t.shadow);
        rect(11, 9, 1, 3, t.shadow);
        rect(7, 6, 2, 1, t.glow);
        rect(6, 7, 1, 3, t.glow);
        rect(9, 7, 1, 3, t.glow);
        rect(7, 10, 2, 1, t.glow);
        rect(7, 8, 2, 1, t.glowHi);
        rect(1, 13, 14, 6, t.outline);
        rect(2, 14, 12, 2, t.top);
        rect(2, 14, 12, 1, t.hi);
        rect(2, 16, 12, 2, t.front);
        rect(2, 17, 12, 1, t.shadow);
    }
    for (int y = 0; y < H; ++y) {
        int x = 0;
        while (x < W) {
            if (px[y][x] < 0) { ++x; continue; }
            int start = x;
            while (x < W && px[y][x] == px[y][start]) ++x;
            runs.push_back({ start, y, x - start, static_cast<uint32_t>(px[y][start]) });
        }
    }
    return runs;
}

// Centred on (cx, cy) like the 16x20 sprites they replace
static void drawStoneSprite(bool altar, int levelIndex, float cx, float cy, float alpha) {
    for (const auto& r : stoneSpriteRuns(levelIndex, altar)) {
        g_gfx.fillRect(cx - 8.0f + r.x, cy - 10.0f + r.y, static_cast<float>(r.w), 1.0f, r.col, alpha);
    }
}
