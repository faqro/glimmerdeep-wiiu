// Crumbling stone slab under the spawn shrine (floors 2-7): 58x38 canvas with the 34x32 slab shifted +12px in x,
// a 22px top face, a 10px front face and stairs on the front and both sides.
// Built once per floor as horizontal colour runs; the top-face centre sits on the room centre (88,88), or (64,72) in floor 7's hallway.
struct PlatformRun { int x, y, w; uint32_t col; };

static const std::vector<PlatformRun>& spawnPlatformRuns(const Data::BiomeConfig& biome, int levelIndex) {
    static std::vector<PlatformRun> cache[8];
    static bool built[8] = {};
    const int slot = std::max(0, std::min(levelIndex, 7));
    auto& runs = cache[slot];
    if (built[slot]) return runs;
    built[slot] = true;

    constexpr int W = 34, H = 32, CH = 38, TOP_H = 22, OX = 12, CW = 58;
    int32_t px[CH][CW];
    for (auto& row : px) for (auto& v : row) v = -1;

    auto chan = [](uint32_t c, int s) { return static_cast<int>((c >> s) & 255u); };
    auto pack = [](int r, int g, int b) { return static_cast<int32_t>((r << 16) | (g << 8) | b); };
    auto shade = [&](uint32_t c, float f) {
        auto cl = [f](int v) { return std::max(0, std::min(255, static_cast<int>(std::lround(v * f)))); };
        return pack(cl(chan(c, 16)), cl(chan(c, 8)), cl(chan(c, 0)));
    };
    auto mix = [&](uint32_t a, uint32_t b, float t) {
        auto m = [t](int x, int y) { return static_cast<int>(std::lround(x + (y - x) * t)); };
        return pack(m(chan(a, 16), chan(b, 16)), m(chan(a, 8), chan(b, 8)), m(chan(a, 0), chan(b, 0)));
    };
    uint32_t seed = static_cast<uint32_t>(0x51ab + levelIndex * 7919);
    auto rnd = [&seed]() {
        seed = seed * 1664525u + 1013904223u;
        return static_cast<double>(seed) / 4294967296.0;
    };
    auto rect = [&](int x, int y, int w, int h, int32_t col) {
        for (int yy = std::max(0, y); yy < std::min(CH, y + h); ++yy)
            for (int xx = std::max(0, x + OX); xx < std::min(CW, x + OX + w); ++xx) px[yy][xx] = col;
    };
    auto chip = [&](int x, int y, int w, int h) { rect(x, y, w, h, -1); };

    // Floor 7's wallTop is nearly black, so its platform uses a lifted colour
    const uint32_t wallTop = levelIndex == 6 ? 0x5a4a8au : biome.wallTop;
    const int32_t outline = shade(biome.floorDark, 0.55f);
    const int32_t topBase = mix(wallTop, biome.floorLight, 0.25f);
    const int32_t topHi = shade(wallTop, 1.35f);
    const int32_t topLo = shade(wallTop, 0.8f);
    const int32_t frontBase = shade(wallTop, 0.55f);
    const int32_t frontLo = shade(wallTop, 0.38f);
    const int32_t crack = shade(wallTop, 0.6f);
    const int32_t mossColor = mix(wallTop, biome.accent, 0.35f);

    rect(0, 0, W, H, outline);
    rect(1, 1, W - 2, TOP_H - 1, topBase);
    rect(1, TOP_H, W - 2, H - TOP_H - 1, frontBase);

    rect(1, 1, W - 2, 1, topHi);
    rect(1, 1, 1, TOP_H - 1, topHi);
    for (int sy : { 8, 15 }) rect(1, sy, W - 2, 1, topLo);
    struct SeamRow { int y; int h; std::vector<int> xs; };
    for (const auto& sr : { SeamRow{ 1, 7, { 12, 24 } }, SeamRow{ 9, 6, { 7, 19, 28 } }, SeamRow{ 16, 5, { 13, 23 } } }) {
        for (int sx : sr.xs) rect(sx, sr.y, 1, sr.h, topLo);
    }
    for (int i = 0; i < 40; ++i) {
        int x = 2 + static_cast<int>(rnd() * (W - 4));
        int y = 2 + static_cast<int>(rnd() * (TOP_H - 3));
        rect(x, y, 1, 1, rnd() < 0.5 ? topHi : topLo);
    }

    rect(1, TOP_H, W - 2, 1, shade(wallTop, 0.9f));
    rect(1, H - 4, W - 2, 3, frontLo);
    for (int sx : { 10, 22 }) rect(sx, TOP_H + 1, 1, H - TOP_H - 5, frontLo);
    rect(1, TOP_H + 4, W - 2, 1, frontLo);
    for (int i = 0; i < 16; ++i) {
        int x = 2 + static_cast<int>(rnd() * (W - 4));
        int y = TOP_H + 1 + static_cast<int>(rnd() * (H - TOP_H - 3));
        rect(x, y, 1, 1, rnd() < 0.5 ? frontLo : shade(wallTop, 0.7f));
    }

    for (int c = 0; c < 3; ++c) {
        int x = 4 + static_cast<int>(rnd() * (W - 8));
        int y = 2 + static_cast<int>(rnd() * 4);
        int len = 8 + static_cast<int>(rnd() * 8);
        for (int i = 0; i < len && y < TOP_H + 4; ++i) {
            rect(x, y, 1, 1, crack);
            y += 1;
            if (rnd() < 0.5) x += rnd() < 0.5 ? -1 : 1;
            if (x < 2 || x > W - 3) break;
        }
    }

    for (int i = 0; i < 7; ++i) {
        int x = 2 + static_cast<int>(rnd() * (W - 4));
        int y = 2 + static_cast<int>(rnd() * (H - 5));
        rect(x, y, 1 + (rnd() < 0.4 ? 1 : 0), 1, mossColor);
    }

    chip(0, 0, 3, 2);
    chip(0, 0, 1, 4);
    chip(W - 4, 0, 4, 2);
    chip(W - 1, 0, 1, 5);
    chip(0, H - 3, 4, 3);
    chip(W - 5, H - 2, 5, 2);
    chip(W - 2, H - 5, 2, 5);
    for (int i = 0; i < 6; ++i) {
        int x = 4 + static_cast<int>(rnd() * (W - 8));
        int y = H - 1 - (rnd() < 0.5 ? 1 : 0);
        int w = 1 + static_cast<int>(rnd() * 2);
        chip(x, y, w, 2);
    }
    for (int i = 0; i < 4; ++i) {
        int x = 3 + static_cast<int>(rnd() * (W - 6));
        rect(x, 0, 1, 1, outline);
        chip(x + 1, 0, 1, 1);
    }

    for (int i = 0; i < 3; ++i) {
        int w = 12 + i * 4;
        int x = (W - w) / 2;
        int y = TOP_H + i * 5;
        rect(x - 1, y, w + 2, i == 2 ? 6 : 5, outline);
        rect(x, y, w, 2, topBase);
        rect(x, y + 2, w, 3, frontBase);
        rect(x, y + 4, w, 1, frontLo);
    }
    for (int side : { -1, 1 }) {
        for (int i = 0; i < 3; ++i) {
            int x = side < 0 ? -4 * (i + 1) : W + 4 * i;
            int y = TOP_H + 3 + i * 2;
            int h = H - y;
            rect(x - (side < 0 ? 1 : 0), y - 1, 5, h + 1, outline);
            rect(x, y, 4, 2, topBase);
            rect(x, y + 2, 4, h - 2, frontBase);
            rect(x, H - 1, 4, 1, frontLo);
        }
    }

    for (int y = 0; y < CH; ++y) {
        int x = 0;
        while (x < CW) {
            if (px[y][x] < 0) { ++x; continue; }
            int start = x;
            while (x < CW && px[y][x] == px[y][start]) ++x;
            runs.push_back({ start, y, x - start, static_cast<uint32_t>(px[y][start]) });
        }
    }
    return runs;
}

// Centred like the Phaser image (origin 0.5, 11/38): (cx, cy) is the middle of the top face.
static void drawSpawnPlatform(const Data::BiomeConfig& biome, int levelIndex, float cx = 88.0f, float cy = 88.0f) {
    for (const auto& r : spawnPlatformRuns(biome, levelIndex)) {
        g_gfx.fillRect(cx - 29.0f + r.x, cy - 11.0f + r.y, static_cast<float>(r.w), 1.0f, r.col);
    }
}

