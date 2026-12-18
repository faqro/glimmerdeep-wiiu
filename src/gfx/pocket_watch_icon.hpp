// Pocket Watch item icon (16x16 canvas, art at offset 1,3), drawn as cached horizontal colour runs.
// Rows and palette mirror the Phaser reference (item_pocket_watch); it has no atlas sprite.
#pragma once
#include <cstdint>
#include <cstring>
#include <vector>

struct PocketWatchRun { int x, y, w; uint32_t col; };

static inline bool isPocketWatchIconKey(const char* key) { return key && std::strcmp(key, "item_pocket_watch") == 0; }

static const std::vector<PocketWatchRun>& pocketWatchRuns() {
    static const char* const rows[10] = {
        ".....ooo........",
        ".....oYo........",
        "...ooooooo......",
        "..oGGGGGGGo.....",
        ".oGWWWhWWWGo....",
        ".oGWWWhWWWGo....",
        ".oGWhhhWWWGo....",
        ".oGWWWWWWWGo....",
        "..oGGGGGGGo.....",
        "...ooooooo......",
    };
    static std::vector<PocketWatchRun> runs;
    static bool built = false;
    if (built) return runs;
    built = true;
    auto colourOf = [](char c) -> int64_t {
        switch (c) {
            case 'o': return 0x100d24;
            case 'Y': return 0xffe066;
            case 'G': return 0xffd275;
            case 'W': return 0xfff7d6;
            case 'h': return 0x6b4230;
            default: return -1;
        }
    };
    for (int y = 0; y < 10; ++y) {
        int x = 0;
        while (x < 16) {
            int64_t col = colourOf(rows[y][x]);
            if (col < 0) { ++x; continue; }
            int start = x;
            while (x < 16 && colourOf(rows[y][x]) == col) ++x;
            runs.push_back({ start + 1, y + 3, x - start, static_cast<uint32_t>(col) });
        }
    }
    return runs;
}

// (x, y) is placed like an atlas sprite with the given origin on its 16x16 canvas.
template <typename Gfx>
static void drawPocketWatchIcon(Gfx& gfx, float x, float y, float scaleX, float scaleY, float alpha, float originX, float originY, int64_t flatRgb = -1) {
    const float ox = x - 16.0f * scaleX * originX;
    const float oy = y - 16.0f * scaleY * originY;
    for (const auto& r : pocketWatchRuns()) {
        gfx.fillRect(ox + r.x * scaleX, oy + r.y * scaleY, r.w * scaleX, scaleY, flatRgb >= 0 ? static_cast<uint32_t>(flatRgb) : r.col, alpha);
    }
}
