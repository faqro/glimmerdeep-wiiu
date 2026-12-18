// Pocket Watch screen-edge vignette: radial, elliptical over the view, built from cached alpha-blended cells.
// Mirrors the Phaser 'vignette_blue' gradient: clear in the middle, ~0.18 at 55% radius, ~0.6 in the corners.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

struct TimeWarpCell { float x, y, w, h; uint32_t col; float alpha; };

static const std::vector<TimeWarpCell>& timeWarpVignetteCells(int viewW, int viewH) {
    static std::vector<TimeWarpCell> cells;
    static int cachedW = 0, cachedH = 0;
    if (cachedW == viewW && cachedH == viewH) return cells;
    cachedW = viewW; cachedH = viewH;
    cells.clear();
    constexpr int CELL = 8;
    for (int y = 0; y < viewH; y += CELL) {
        for (int x = 0; x < viewW; x += CELL) {
            const int w = std::min(CELL, viewW - x), h = std::min(CELL, viewH - y);
            const float nx = ((x + w * 0.5f) / viewW - 0.5f) * 2.0f;
            const float ny = ((y + h * 0.5f) / viewH - 0.5f) * 2.0f;
            const float r = 64.0f * std::sqrt(nx * nx + ny * ny); // radius on the reference 128px texture
            const float t = std::min(1.0f, (r - 28.0f) / 63.0f);
            if (t <= 0.0f) continue;
            // Gradient stops: 0 -> (40,110,255,0), .55 -> (40,110,255,.18), .85 -> (50,120,255,.42), 1 -> (120,200,255,.65)
            static constexpr float STOP_T[4] = { 0.0f, 0.55f, 0.85f, 1.0f };
            static constexpr float STOP_R[4] = { 40, 40, 50, 120 }, STOP_G[4] = { 110, 110, 120, 200 };
            static constexpr float STOP_A[4] = { 0.0f, 0.18f, 0.42f, 0.65f };
            int s = t < STOP_T[1] ? 0 : (t < STOP_T[2] ? 1 : 2);
            const float k = (t - STOP_T[s]) / (STOP_T[s + 1] - STOP_T[s]);
            const float a = STOP_A[s] + (STOP_A[s + 1] - STOP_A[s]) * k;
            const uint32_t rr = static_cast<uint32_t>(STOP_R[s] + (STOP_R[s + 1] - STOP_R[s]) * k + 0.5f);
            const uint32_t g = static_cast<uint32_t>(STOP_G[s] + (STOP_G[s + 1] - STOP_G[s]) * k + 0.5f);
            const uint32_t b = 255u;
            cells.push_back({ static_cast<float>(x), static_cast<float>(y), static_cast<float>(w), static_cast<float>(h),
                              (rr << 16) | (g << 8) | b, a });
        }
    }
    return cells;
}

// Quick fade in (~0.25s), slower fade out (~0.5s).
static inline float stepTimeWarpFade(float fade, bool active, float dtMs) {
    const float k = 1.0f - std::exp(-dtMs * (active ? 0.012f : 0.006f));
    fade += ((active ? 1.0f : 0.0f) - fade) * k;
    return fade < 0.005f && !active ? 0.0f : fade;
}

// Blue gradient plus the clock-face overlay: two rings, 60 ticks turning counter-clockwise, and a sweeping hand with a wake.
// clockSec is real time (not the slowed clock).
template <typename Gfx>
static void drawTimeWarpVignette(Gfx& gfx, int viewW, int viewH, float fade, float clockSec) {
    if (fade <= 0.0f) return;
    for (const auto& c : timeWarpVignetteCells(viewW, viewH)) {
        gfx.fillRect(c.x, c.y, c.w, c.h, c.col, c.alpha * fade);
    }
    const float cx = viewW * 0.5f, cy = viewH * 0.5f;
    const float R = std::min(viewW, viewH) * 0.5f - 3.0f;
    gfx.strokeEllipse(cx, cy, R, R, 1.0f, 0x9bd0ff, 0.4f * fade, 48);
    gfx.strokeEllipse(cx, cy, R - 6.0f, R - 6.0f, 1.0f, 0x6ea8ff, 0.22f * fade, 48);
    const float TAU = 6.28318530718f;
    const float spin = -clockSec * 0.12f;
    for (int i = 0; i < 60; ++i) {
        const float ang = spin + (static_cast<float>(i) / 60.0f) * TAU;
        const bool hour = (i % 5) == 0;
        const float inner = R - (hour ? 9.0f : 4.0f);
        const float ca = std::cos(ang), sa = std::sin(ang);
        gfx.drawLine(cx + ca * inner, cy + sa * inner, cx + ca * R, cy + sa * R, hour ? 1.5f : 1.0f,
                     hour ? 0xd6ecff : 0x7fb4ff, (hour ? 0.6f : 0.3f) * fade);
    }
    const float hand = clockSec * (TAU / 3.0f);
    for (int k = 0; k < 8; ++k) {
        const float ang = hand - static_cast<float>(k) * 0.05f;
        const float ca = std::cos(ang), sa = std::sin(ang);
        gfx.drawLine(cx + ca * (R - 22.0f), cy + sa * (R - 22.0f), cx + ca * (R - 2.0f), cy + sa * (R - 2.0f),
                     k == 0 ? 2.0f : 1.2f, 0x9bd0ff, (k == 0 ? 0.65f : 0.28f - static_cast<float>(k) * 0.03f) * fade);
    }
}
