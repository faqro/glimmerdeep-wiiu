// Floor-themed replacements for the mushroom prop on floors 2-6 (12x14 each), drawn as colour runs.
struct DecoRun { int x, y, w; uint32_t col; };

static const std::vector<DecoRun>& decoPropRuns(int levelIndex) {
    struct Art { std::vector<const char*> rows; std::vector<std::pair<char, uint32_t>> palette; };
    static const Art arts[5] = {
        { { // Floor 2: crystal cluster
            ".....oo.....",
            "....oCCo.oo.",
            "...oCwCCooCo",
            ".o.oCCCCoCCo",
            "oCooCCwCCCCo",
            "oCCoCCCCCCDo",
            "oCCCCCCCCDDo",
            "oCCCCCCDDDo.",
            ".oCCCDDDDoo.",
            "..ooDDDDoo..",
            ".oBBBBBBBBo.",
            "oBBBBBBBBBBo",
            ".oooooooooo.",
          }, { { 'o', 0x0e1a33 }, { 'C', 0x6ef3ff }, { 'w', 0xffffff }, { 'D', 0x2f8fc9 }, { 'B', 0x4a6fa5 } } },
        { { // Floor 3: teal bracket fungus on a mossy stump
            "............",
            "..oooooooo..",
            ".oTTwTTTTTo.",
            "oTTTTTTwTTTo",
            "oSSSSSSSSSSo",
            ".ooooSSooooo",
            "....oSSo.oo.",
            "....oSSooTTo",
            "..oo.oSSoooo",
            ".oMMMMSSMMo.",
            "oMMMMMMMMMMo",
            ".oooooooooo.",
          }, { { 'o', 0x100d24 }, { 'T', 0x34d399 }, { 'w', 0xd1fae5 }, { 'S', 0xecfdf5 }, { 'M', 0x3f6b4f } } },
        { { // Floor 4: corroded copper urn bubbling with acid
            ".....o.o....",
            "....oAo.oo..",
            "...oAwAoAAo.",
            ".oooooooooo.",
            ".oAAwAAAAAo.",
            ".oCCPCCCCCo.",
            "oCCCCCCPCCCo",
            "oCCPCCCCCCCo",
            "oCCCCCCCCPCo",
            ".oCCCCCCCCo.",
            "..oDDDDDDo..",
            "..oooooooo..",
          }, { { 'o', 0x0b1f1a }, { 'A', 0xa6ff4d }, { 'w', 0xf7ffd9 }, { 'C', 0xb45309 }, { 'P', 0x5eead4 }, { 'D', 0x78350f } } },
        { { // Floor 5: golden clockwork gear on a stand
            ".....oo.....",
            "..oo.GG.oo..",
            ".oGGoGGoGGo.",
            "..oGGGGGGo..",
            "ooGGwGGoGGoo",
            "oGGGGooGGGGo",
            "ooGGwGGoGGoo",
            "..oGGGGGGo..",
            ".oGGoGGoGGo.",
            "..oo.GG.oo..",
            ".....oo.....",
            "..oSSSSSSo..",
            ".oSSSSSSSSo.",
            ".oooooooooo.",
          }, { { 'o', 0x100d24 }, { 'G', 0xffd275 }, { 'w', 0xfff3c4 }, { 'S', 0x82556b } } },
        { { // Floor 6: withered thorn rose with a magenta glow
            "....oooo....",
            "...oMMMMo...",
            "..oMmMMmMo..",
            "..oMMhhMMo..",
            "..oMmMMmMo..",
            "...oMMMMo...",
            "....oSSo..o.",
            ".o..oSSo.oo.",
            "oo.oSSSo....",
            ".oooSSoo.o..",
            "....oSSo.oo.",
            "..oooSSooo..",
            ".oSSSSSSSSo.",
            ".oooooooooo.",
          }, { { 'o', 0x0b0917 }, { 'M', 0xff47b6 }, { 'm', 0xc026a0 }, { 'h', 0xffd1ec }, { 'S', 0x5b3a70 } } },
    };
    static std::vector<DecoRun> cache[5];
    static bool built[5] = {};
    const int slot = std::max(1, std::min(levelIndex, 5)) - 1;
    auto& runs = cache[slot];
    if (built[slot]) return runs;
    built[slot] = true;

    const Art& art = arts[slot];
    for (size_t y = 0; y < art.rows.size(); ++y) {
        const char* row = art.rows[y];
        const int len = static_cast<int>(std::char_traits<char>::length(row));
        int x = 0;
        while (x < len) {
            if (row[x] == '.') { ++x; continue; }
            const int start = x;
            while (x < len && row[x] == row[start]) ++x;
            for (const auto& kv : art.palette) {
                if (kv.first == row[start]) { runs.push_back({ start, static_cast<int>(y), x - start, kv.second }); break; }
            }
        }
    }
    return runs;
}

// Same anchor as the 12x14 mushroom sprite (centred on the prop position)
static void drawDecoProp(int levelIndex, float px, float py) {
    for (const auto& r : decoPropRuns(levelIndex)) {
        g_gfx.fillRect(px - 6.0f + r.x, py - 7.0f + r.y, static_cast<float>(r.w), 1.0f, r.col);
    }
}
