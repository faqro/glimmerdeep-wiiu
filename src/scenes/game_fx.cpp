#include "scenes/game_internal.hpp"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <memory>

namespace GameSceneMod {

namespace {

constexpr float PI_F = 3.14159265f;

float frand(float a, float b) { return a + (b - a) * (static_cast<float>(std::rand() % 10000) / 10000.0f); }

void disc(float x, float y, float r, uint32_t fill, float fa, uint32_t stroke, float sw, float sa) {
    if (r <= 0.0f) return;
    if (fa > 0.0f) g_gfx.fillCircle(x, y, r, fill, fa);
    if (sw > 0.0f && sa > 0.0f) g_gfx.strokeCircle(x, y, r, sw, stroke, sa);
}

void polyline(const std::vector<std::pair<float, float>>& pts, float w, uint32_t c, float a) {
    for (size_t i = 1; i < pts.size(); ++i)
        g_gfx.drawLine(pts[i - 1].first, pts[i - 1].second, pts[i].first, pts[i].second, w, c, a);
}

void drawWhipShape(float px0, float py0, float cosA, float sinA, float len, float waveAmp, float alpha) {
    const float perpX = -sinA, perpY = cosA;
    std::vector<std::pair<float, float>> pts;
    for (int i = 0; i <= 8; ++i) {
        float t = i / 8.0f;
        float along = 6.0f + len * t;
        float wave = std::sin(t * PI_F * 2.0f) * waveAmp * (1.0f - t * 0.25f);
        pts.push_back({ px0 + cosA * along + perpX * wave, py0 + sinA * along + perpY * wave });
    }
    polyline(pts, 3.0f, 0x15803d, alpha);
    polyline(pts, 1.4f, 0x34d399, alpha);
    for (int i = 2; i < 9; i += 2) {
        float side = (i % 4 == 0) ? 1.0f : -1.0f;
        g_gfx.fillCircle(pts[i].first + perpX * side * 2.0f, pts[i].second + perpY * side * 2.0f, 1.1f, 0xa7f3d0, alpha);
    }
    g_gfx.fillCircle(pts[8].first, pts[8].second, 2.2f, 0x6ee7b7, alpha);
}

} // namespace

float fxProg(float t, float start, float dur) {
    if (dur <= 0.0f) return 1.0f;
    return std::max(0.0f, std::min(1.0f, (t - start) / dur));
}
float easeQuadOut(float p) { return 1.0f - (1.0f - p) * (1.0f - p); }
float easeQuadIn(float p) { return p * p; }
float easeCubicOut(float p) { float q = 1.0f - p; return 1.0f - q * q * q; }
float easeSineInOut(float p) { return -(std::cos(PI_F * p) - 1.0f) * 0.5f; }
float easeBackOut(float p) {
    const float c1 = 1.70158f, c3 = c1 + 1.0f;
    float q = p - 1.0f;
    return 1.0f + c3 * q * q * q + c1 * q * q;
}

bool ownerPosition(const std::string& ownerId, float& x, float& y) {
    if (ownerId.empty()) return false;
    for (const auto& lp : g_game.localPlayers) {
        if (lp.state.id == ownerId) { x = lp.state.x; y = lp.state.y; return true; }
    }
    auto it = g_game.remotePlayers.find(ownerId);
    if (it != g_game.remotePlayers.end()) { x = it->second.displayX; y = it->second.displayY; return true; }
    return false;
}

void fxSpawn(float delayMs, float durMs, int layer, std::function<void(float)> draw,
             std::function<void()> done, bool roomBound) {
    ScriptFx fx;
    fx.delayMs = delayMs; fx.durMs = durMs; fx.layer = layer; fx.roomBound = roomBound;
    fx.draw = std::move(draw); fx.done = std::move(done);
    g_game.scriptFx.push_back(std::move(fx));
}

void fxDelay(float ms, std::function<void()> fn) {
    fxSpawn(ms, 0.0f, 1, nullptr, std::move(fn), false);
}

void updateScriptFx(float dt) {
    std::vector<std::function<void()>> finished;
    for (size_t i = 0; i < g_game.scriptFx.size();) {
        auto& fx = g_game.scriptFx[i];
        if (fx.delayMs > 0.0f) {
            fx.delayMs -= dt;
            if (fx.delayMs > 0.0f) { ++i; continue; }
            fx.t += -fx.delayMs; // carry over the remainder
            fx.delayMs = 0.0f;
        } else {
            fx.t += dt;
        }
        if (fx.t >= fx.durMs) {
            if (fx.done) finished.push_back(std::move(fx.done));
            g_game.scriptFx.erase(g_game.scriptFx.begin() + i);
        } else {
            ++i;
        }
    }
    for (auto& f : finished) f();
}

void renderScriptFx(int layer) {
    for (const auto& fx : g_game.scriptFx) {
        if (fx.layer != layer || fx.delayMs > 0.0f || !fx.draw) continue;
        fx.draw(fx.t);
    }
}

void clearRoomScriptFx() {
    g_game.scriptFx.erase(std::remove_if(g_game.scriptFx.begin(), g_game.scriptFx.end(),
                                         [](const ScriptFx& f) { return f.roomBound; }),
                          g_game.scriptFx.end());
}

void fxRing(float x, float y, float r0, float r1, uint32_t fill, float fillA, uint32_t stroke, float strokeW,
            float strokeA, float durMs, int layer, float delayMs) {
    fxSpawn(delayMs, durMs, layer, [=](float t) {
        float p = easeCubicOut(fxProg(t, 0.0f, durMs));
        float a = 1.0f - p;
        disc(x, y, fxLerp(r0, r1, p), fill, fillA * a, stroke, strokeW, strokeA * a);
    });
}

void fxSlashCircle(float x, float y, float radius, uint32_t color, float alpha, float scaleTo, float durMs) {
    fxSpawn(0.0f, durMs, 1, [=](float t) {
        float p = fxProg(t, 0.0f, durMs);
        g_gfx.fillCircle(x, y, radius * fxLerp(1.0f, scaleTo, p), color, alpha * (1.0f - p));
    });
}

void fxLightningBolt(float x1, float y1, float x2, float y2) {
    float dx = x2 - x1, dy = y2 - y1;
    float len = std::max(1.0f, std::hypot(dx, dy));
    float nx = -dy / len, ny = dx / len;
    std::vector<std::pair<float, float>> pts;
    pts.push_back({ x1, y1 });
    for (int i = 1; i < 5; ++i) {
        float t = i / 5.0f;
        float jitter = frand(-5.0f, 5.0f);
        pts.push_back({ x1 + dx * t + nx * jitter, y1 + dy * t + ny * jitter });
    }
    pts.push_back({ x2, y2 });
    fxSpawn(0.0f, 240.0f, 1, [=](float t) {
        float a = 1.0f - fxProg(t, 0.0f, 240.0f);
        polyline(pts, 3.0f, 0x6ef3ff, 0.45f * a);
        polyline(pts, 1.4f, 0xffffff, 0.95f * a);
    });
}

void fxSkyBolt(float tx, float ty) {
    std::vector<std::pair<float, float>> pts = { { tx, std::max(0.0f, ty - 90.0f) }, { tx - 6, ty - 56 }, { tx + 7, ty - 28 }, { tx, ty } };
    fxSpawn(0.0f, 240.0f, 1, [=](float t) {
        float a = 1.0f - fxProg(t, 0.0f, 240.0f);
        polyline(pts, 4.0f, 0x6ef3ff, 0.45f * a);
        polyline(pts, 1.6f, 0xffffff, 0.95f * a);
    });
}

void fxPierceThrust(float x, float y, float angle, float reach, float thrust, const char* tex, float rotOffset,
                    float scale, uint32_t streakColor, uint32_t streakCore, float streakW, float coreW,
                    float streakMs, float thrustMs, float retractMs) {
    const float c = std::cos(angle), s = std::sin(angle);
    std::string key = tex;
    fxSpawn(0.0f, streakMs, 1, [=](float t) {
        float a = 1.0f - fxProg(t, 0.0f, streakMs);
        g_gfx.drawLine(x + c * 8.0f, y + s * 8.0f, x + c * reach, y + s * reach, streakW, streakColor, 0.7f * a);
        g_gfx.drawLine(x + c * 8.0f, y + s * 8.0f, x + c * reach, y + s * reach, coreW, streakCore, 0.9f * a);
    });
    fxSpawn(0.0f, thrustMs + retractMs, 1, [=](float t) {
        float px, py, a = 1.0f;
        if (t < thrustMs) {
            float p = easeCubicOut(fxProg(t, 0.0f, thrustMs));
            px = fxLerp(x + c * 6.0f, x + c * thrust, p);
            py = fxLerp(y + s * 6.0f, y + s * thrust, p);
        } else {
            float p = easeQuadIn(fxProg(t, thrustMs, retractMs));
            px = fxLerp(x + c * thrust, x + c * 10.0f, p);
            py = fxLerp(y + s * thrust, y + s * 10.0f, p);
            a = 1.0f - p;
        }
        g_gfx.drawSpriteKey(key.c_str(), px, py, 0, scale, scale, angle + rotOffset, 0xffffff, a);
    });
}

void fxCrescentSwipe(const std::string& ownerId, float ox, float oy, float angle, const std::string& tex,
                     uint32_t trailColor, uint32_t coreColor) {
    const bool isScythe = (tex == "fx_vine_scythe");
    const bool isGreat = (tex == "item_astral_greatsword");
    const float scale = isGreat ? 2.2f : isScythe ? 1.58f : 1.15f;
    const float radial = isGreat ? 12.0f : isScythe ? 12.0f : 6.0f;
    const float innerR = isGreat ? 42.0f : isScythe ? 34.0f : 20.0f;
    const float outerR = isGreat ? 46.0f : isScythe ? 37.0f : 22.0f;
    const float rotOff = isScythe ? PI_F / 2.0f : PI_F / 4.0f;
    const float swipeMs = isGreat ? 145.0f : 105.0f;
    const float startA = angle - PI_F / 8.0f, endA = angle + PI_F / 8.0f;
    const float ox0 = isScythe ? 6.5f / 16.0f : 0.25f, oy0 = isScythe ? 15.0f / 16.0f : 0.75f;
    fxSpawn(0.0f, swipeMs + 75.0f, 1, [=](float t) {
        float px = ox, py = oy;
        ownerPosition(ownerId, px, py);
        float a = fxLerp(startA, endA, easeCubicOut(fxProg(t, 0.0f, swipeMs)));
        float alpha = (t < swipeMs) ? 1.0f : 1.0f - fxProg(t, swipeMs, 75.0f);
        g_gfx.drawArc(px, py, innerR, startA, a, 3.5f, trailColor, 0.75f * alpha);
        g_gfx.drawArc(px, py, outerR, startA, a, 1.5f, coreColor, 0.9f * alpha);
        g_gfx.drawSpriteKey(tex.c_str(), px + std::cos(a) * radial, py + std::sin(a) * radial, 0, scale, scale,
                            a + rotOff, 0xffffff, alpha, false, ox0, oy0);
    });
}

void fxObsidianSlam(const std::string& ownerId, float ox, float oy, float angle) {
    const float c = std::cos(angle), s = std::sin(angle);
    const float slamX = ox + c * 24.0f, slamY = oy + s * 24.0f;
    fxSpawn(0.0f, 110.0f, 1, [=](float t) {
        float p = easeQuadIn(fxProg(t, 0.0f, 110.0f));
        float sc = fxLerp(1.65f, 1.25f, p);
        g_gfx.drawSpriteKey("item_obsidian_axe", fxLerp(ox + c * 8.0f, slamX, p), fxLerp(oy + s * 8.0f, slamY, p), 0,
                            sc, sc, angle + PI_F / 4.0f, 0xffffff, 1.0f, false, 0.35f, 0.75f);
    }, [=]() {
        triggerCameraShake(95.0f, phaserShake(0.007f));
        spawnParticles(slamX, slamY, 0xa855f7, 6);
        fxSpawn(0.0f, 220.0f, 0, [=](float t) {
            float p = easeQuadOut(fxProg(t, 0.0f, 220.0f));
            float a = 1.0f - p;
            disc(slamX, slamY, 12.0f * fxLerp(1.0f, 1.6f, p), 0xa855f7, 0.45f * a, 0xe9d5ff, 1.5f, 0.9f * a);
        });
        auto curPos = [=](float e, float& cx, float& cy) {
            float px = ox, py = oy;
            ownerPosition(ownerId, px, py);
            cx = fxLerp(slamX, px + c * 6.0f, e);
            cy = fxLerp(slamY, py + s * 6.0f, e);
        };
        fxSpawn(0.0f, 460.0f, 0, [=](float t) {
            float e = easeSineInOut(fxProg(t, 0.0f, 370.0f));
            float cx, cy; curPos(e, cx, cy);
            float f = (t < 370.0f) ? 1.0f : 1.0f - fxProg(t, 370.0f, 90.0f);
            g_gfx.drawLine(slamX, slamY, cx, cy, 2.5f, 0x4a4e69, 0.6f * (1.0f - e * 0.5f) * f);
            g_gfx.drawLine(slamX, slamY, cx, cy, 1.0f, 0xa855f7, 0.5f * (1.0f - e * 0.5f) * f);
        });
        fxSpawn(0.0f, 460.0f, 1, [=](float t) {
            float e = easeSineInOut(fxProg(t, 0.0f, 370.0f));
            float cx, cy; curPos(e, cx, cy);
            float a = (1.0f - e * 0.4f) * ((t < 370.0f) ? 1.0f : 1.0f - fxProg(t, 370.0f, 90.0f));
            g_gfx.drawSpriteKey("item_obsidian_axe", cx, cy, 0, 1.25f, 1.25f, angle + PI_F / 4.0f, 0xffffff, a, false, 0.35f, 0.75f);
        });
    });
}

void fxThornWhip(const std::string& ownerId, float ox, float oy, float angle, float range) {
    const float c = std::cos(angle), s = std::sin(angle);
    const float maxLen = range + 12.0f;
    fxSpawn(0.0f, 85.0f, 1, [=](float t) {
        float p = easeCubicOut(fxProg(t, 0.0f, 85.0f));
        float px = ox, py = oy;
        ownerPosition(ownerId, px, py);
        drawWhipShape(px, py, c, s, fxLerp(4.0f, maxLen, p), fxLerp(5.0f, 0.0f, p), 1.0f);
    }, [=]() {
        float px = ox, py = oy;
        ownerPosition(ownerId, px, py);
        spawnParticles(px + c * maxLen, py + s * maxLen, 0x34d399, 3);
        fxSpawn(0.0f, 125.0f, 1, [=](float t) {
            float p = easeQuadIn(fxProg(t, 0.0f, 125.0f));
            float qx = ox, qy = oy;
            ownerPosition(ownerId, qx, qy);
            drawWhipShape(qx, qy, c, s, fxLerp(maxLen, 6.0f, p), 0.0f, 1.0f - p);
        });
    });
}

void fxEchoWave(float ox, float oy, float angle) {
    const float half = PI_F / 8.0f;
    for (int i = 0; i < 3; ++i) {
        fxSpawn(i * 90.0f, 480.0f, 1, [=](float t) {
            float p = easeCubicOut(fxProg(t, 0.0f, 480.0f));
            float r = fxLerp(14.0f, 88.0f, p);
            float a = fxLerp(0.9f - i * 0.15f, 0.0f, p);
            g_gfx.drawArc(ox, oy, r, angle - half, angle + half, 2.5f, 0xc084fc, a);
            g_gfx.drawArc(ox, oy, std::max(4.0f, r - 2.0f), angle - half, angle + half, 1.2f, 0xe9d5ff, a);
        });
    }
}

void fxCloudbreakerTremor(float px, float py, float angle, int step) {
    const float c = std::cos(angle), s = std::sin(angle);
    const float perpX = -s, perpY = c;
    (void)step;
    fxSpawn(0.0f, 360.0f, 0, [=](float t) {
        float p1 = easeQuadOut(fxProg(t, 0.0f, 280.0f));
        float a1 = 1.0f - p1;
        disc(px, py, 8.0f * fxLerp(1.0f, 1.55f, p1), 0x7c65d6, 0.38f * a1, 0xb8a1ff, 1.5f, 0.9f * a1);
        float a2 = 1.0f - easeQuadOut(fxProg(t, 0.0f, 360.0f));
        g_gfx.drawLine(px - c * 6.0f + perpX * 2.0f, py - s * 6.0f + perpY * 2.0f, px + c * 6.0f - perpX * 2.0f,
                       py + s * 6.0f - perpY * 2.0f, 2.0f, 0x1e1633, 0.95f * a2);
        g_gfx.drawLine(px - perpX * 5.0f, py - perpY * 5.0f, px + perpX * 5.0f, py + perpY * 5.0f, 1.0f, 0xb8a1ff, 0.85f * a2);
    });
}

void fxStarBombBlast(float x, float y) {
    fxSpawn(0.0f, 160.0f, 1, [=](float t) {
        float p = easeQuadOut(fxProg(t, 0.0f, 160.0f));
        g_gfx.fillCircle(x, y, 14.0f * fxLerp(1.0f, 2.2f, p), 0xffffff, 0.85f * (1.0f - p));
    });
    fxRing(x, y, 12.0f, 68.0f, 0xff9f1c, 0.32f, 0xffe066, 3.0f, 0.95f, 280.0f);

    struct Piece { float a, dist, s0, spin, dur; const char* tex; uint32_t tint; };
    static const uint32_t tints[4] = { 0xffe066, 0xffd275, 0xff9f1c, 0xffffff };
    auto pieces = std::make_shared<std::vector<Piece>>();
    for (int i = 0; i < 24; ++i) {
        Piece p;
        p.a = (PI_F * 2.0f * i) / 24.0f + frand(-0.15f, 0.15f);
        p.dist = frand(24.0f, 72.0f);
        p.tex = (i % 3 == 0) ? "proj_star" : (i % 2 == 0) ? "particle_star" : "particle_spark";
        p.tint = tints[i % 4];
        p.s0 = (i % 3 == 0) ? frand(0.75f, 1.1f) : frand(1.0f, 1.5f);
        p.spin = frand(-240.0f, 240.0f);
        p.dur = frand(280.0f, 460.0f);
        pieces->push_back(p);
    }
    fxSpawn(0.0f, 460.0f, 1, [=](float t) {
        for (const auto& p : *pieces) {
            float e = easeQuadOut(fxProg(t, 0.0f, p.dur));
            if (e >= 1.0f) continue;
            float sc = fxLerp(p.s0, 0.2f, e);
            g_gfx.drawSpriteKey(p.tex, x + std::cos(p.a) * p.dist * e, y + std::sin(p.a) * p.dist * e, 0, sc, sc,
                                p.spin * e * PI_F / 180.0f, p.tint, 1.0f - e);
        }
    });
}

void fxMeteor(float mx, float my, std::function<void()> onImpact) {
    const float startX = mx - 44.0f, startY = my - 115.0f;
    fxSpawn(0.0f, 260.0f, 0, [=](float t) {
        float p = easeQuadIn(fxProg(t, 0.0f, 260.0f));
        g_gfx.fillCircle(mx, my, 12.0f * fxLerp(0.25f, 1.0f, p), 0x0b0917, 0.5f);
        disc(mx, my, 18.0f * fxLerp(0.3f, 1.0f, p), 0xff6b35, 0.12f, 0xff9f1c, 1.2f, 0.75f);
    });
    fxSpawn(0.0f, 260.0f, 1, [=](float t) {
        float p = easeQuadIn(fxProg(t, 0.0f, 260.0f));
        float x = fxLerp(startX, mx, p), y = fxLerp(startY, my, p);
        g_gfx.drawLine(x - 16.0f, y - 42.0f, x, y, 8.0f, 0xff4500, 0.45f);
        g_gfx.drawLine(x - 10.0f, y - 26.0f, x, y, 4.0f, 0xffe066, 0.85f);
        g_gfx.fillCircle(x, y, 14.0f, 0xff4500, 0.45f);
        g_gfx.fillCircle(x, y, 11.0f, 0xff6b35, 0.9f);
        g_gfx.fillCircle(x, y, 8.0f, 0x4a2511, 1.0f);
        g_gfx.fillCircle(x - 2.0f, y + 2.0f, 4.0f, 0xffe066, 0.95f);
    }, [=]() {
        g_audio.playSfx(SfxId::MeteorCrash);
        triggerCameraShake(120.0f, phaserShake(0.011f));
        spawnParticles(mx, my, 0xff6b35, 16);
        spawnFireParticles(mx, my, 5);
        fxSpawn(0.0f, 440.0f, 0, [=](float t) {
            float p = (t < 220.0f) ? 0.0f : easeQuadOut(fxProg(t, 220.0f, 220.0f));
            float a = 1.0f - p;
            float sc = fxLerp(1.0f, 0.85f, p);
            disc(mx, my, 26.0f * sc, 0xff4500, 0.48f * a, 0xffe066, 2.0f, 0.9f * a);
            g_gfx.fillCircle(mx, my, 15.0f * sc, 0xff9f1c, 0.55f * a);
            g_gfx.drawSprite(Assets::TexId::glow_soft, mx, my, 0, 2.0f * sc, 2.0f * sc, 0.0f, 0xff6b35, 0.45f * a,
                             false, 0.5f, 0.5f, BlendMode::Additive);
        });
        if (onImpact) onImpact();
    });
}

void fxDecoyPlush(float x, float y, bool visualOnly) {
    fxSpawn(0.0f, 2600.0f, 1, [=](float t) {
        float u = std::fmod(t, 500.0f) / 250.0f;
        float tri = (u < 1.0f) ? u : 2.0f - u;
        float sc = 1.0f + 0.25f * tri;
        g_gfx.drawSpriteKey("item_decoy_plush", x, y, 0, sc, sc);
    // The Decoy Plush blast hurts enemies and crates but must not open secret walls
    }, [=]() { triggerStarBomb(x, y, visualOnly, false); });
}

void fxChaosDice(float px, float py) {
    fxSpawn(0.0f, 420.0f, 1, [=](float t) {
        float p = easeQuadOut(fxProg(t, 0.0f, 420.0f));
        g_gfx.drawSpriteKey("item_chaos_dice", px, fxLerp(py - 12.0f, py - 24.0f, p), 0, 1.1f, 1.1f, PI_F * 2.0f * p,
                            0xffffff, 1.0f - p);
    });
}

void fxHeldWeaponPulse(float x, float y, float angle, bool isPrism, float reach, int flameCount) {
    const float c = std::cos(angle), s = std::sin(angle);
    if (isPrism) {
        const float ex = x + c * reach, ey = y + s * reach;
        fxSpawn(0.0f, 130.0f, 1, [=](float t) {
            float a = 1.0f - fxProg(t, 0.0f, 130.0f);
            g_gfx.drawLine(x, y, ex, ey, 9.0f, 0xff8c1a, 0.32f * a);
            g_gfx.drawLine(x, y, ex, ey, 4.8f, 0xffe066, 0.85f * a);
            g_gfx.drawLine(x, y, ex, ey, 2.1f, 0xffffff, a);
            g_gfx.fillCircle(ex, ey, 5.25f, 0xffe066, 0.8f * a);
            g_gfx.fillCircle(ex, ey, 2.7f, 0xffffff, a);
        });
        spawnFireParticles(ex, ey, 1);
        return;
    }
    static const uint32_t cols[4] = { 0xff4500, 0xff6b35, 0xff9f1c, 0xffe066 };
    for (int i = 0; i < flameCount; ++i) {
        float a = angle + frand(-0.2f, 0.2f);
        float travel = std::max(12.0f, reach * frand(0.75f, 1.0f));
        uint32_t col = cols[std::rand() % 4];
        float s0 = frand(1.1f, 1.5f);
        float dur = frand(200.0f, 310.0f);
        const char* tex = (i % 2 == 0) ? "particle_spark" : "particle_star";
        float sx = x + std::cos(a) * 8.0f, sy = y + std::sin(a) * 8.0f;
        fxSpawn(0.0f, dur, 1, [=](float t) {
            float p = easeQuadOut(fxProg(t, 0.0f, dur));
            float sc = fxLerp(s0, 0.45f, p);
            g_gfx.drawSpriteKey(tex, fxLerp(sx, x + std::cos(a) * travel, p), fxLerp(sy, y + std::sin(a) * travel, p), 0,
                                sc, sc, 0.0f, col, 0.95f * (1.0f - p));
        });
    }
}

void spawnSlimeDropParticle(float x, float y) {
    static const uint32_t cols[3] = { 0x55ff88, 0x80ed99, 0x38b000 };
    float sx = x + frand(-5.0f, 5.0f), sy = y + frand(-2.0f, 4.0f);
    uint32_t col = cols[std::rand() % 3];
    float r = frand(1.1f, 1.8f), drop = frand(5.0f, 9.0f), dur = frand(260.0f, 380.0f);
    fxSpawn(0.0f, dur, 1, [=](float t) {
        float p = easeQuadIn(fxProg(t, 0.0f, dur));
        g_gfx.fillCircle(sx, sy + drop * p, r * fxLerp(1.0f, 0.4f, p), col, 0.9f * (1.0f - p));
    });
}

void fxGrappleLine(float x0, float y0, float x1, float y1) {
    fxSpawn(0.0f, 140.0f, 1, [=](float) { g_gfx.drawLine(x0, y0, x1, y1, 2.0f, 0xcbd5e1, 0.9f); });
}

void fxRipOut(const std::string& paletteId, float ax, float ay, uint32_t accent, std::function<void()> onDone) {
    g_audio.playSfx(SfxId::BreakItem);
    fxDelay(160.0f, []() { g_audio.playSfx(SfxId::Heal); });
    triggerCameraShake(130.0f, phaserShake(0.008f));

    // Ground crack & mound
    fxSpawn(0.0f, 540.0f, 0, [=](float t) {
        float s, a = 1.0f;
        if (t < 180.0f) s = fxLerp(1.0f, 1.35f, easeCubicOut(fxProg(t, 0.0f, 180.0f)));
        else { float p = fxProg(t, 180.0f, 360.0f); s = fxLerp(1.35f, 0.7f, p); a = 1.0f - p; }
        g_gfx.fillEllipse(ax, ay + 7.0f, 9.0f * s, 4.0f * s, 0x5c4033, 0.7f * a);
        g_gfx.fillEllipse(ax, ay + 7.0f, 6.0f * s, 2.5f * s, 0x100d24, 0.92f * a);
    });
    fxSpawn(0.0f, 320.0f, 1, [=](float t) {
        float p = easeCubicOut(fxProg(t, 0.0f, 320.0f));
        g_gfx.fillCircle(ax, ay + 5.0f, 4.0f * fxLerp(1.0f, 3.2f, p), accent, 0.45f * (1.0f - p));
    });

    // Dirt clods & spectral sparks
    static const uint32_t dirt[3] = { 0x5c4033, 0x8b5a2b, 0x3b2618 };
    struct Clod { float sx, vx, peakY, endY; uint32_t col; bool dirt; };
    auto clods = std::make_shared<std::vector<Clod>>();
    for (int i = 0; i < 10; ++i) {
        bool isDirt = i < 6;
        clods->push_back({ ax + frand(-4.0f, 4.0f), frand(-18.0f, 18.0f), ay - frand(12.0f, 24.0f), ay + frand(3.0f, 9.0f),
                           isDirt ? dirt[i % 3] : accent, isDirt });
    }
    fxSpawn(0.0f, 410.0f, 1, [=](float t) {
        for (const auto& c : *clods) {
            float x, y, a = 1.0f;
            if (t < 210.0f) {
                float p = easeCubicOut(fxProg(t, 0.0f, 210.0f));
                x = fxLerp(c.sx, ax + c.vx, p); y = fxLerp(ay + 6.0f, c.peakY, p);
            } else {
                float p = easeQuadIn(fxProg(t, 210.0f, 200.0f));
                x = ax + c.vx; y = fxLerp(c.peakY, c.endY, p); a = 1.0f - p;
            }
            g_gfx.drawSpriteKey(c.dirt ? "particle_spark" : "particle_star", x, y, 0, 1.0f, 1.0f, 0.0f, c.col, a);
        }
    });

    // Body: tug -> rip upward -> slam down -> settle
    std::string key = "player_" + paletteId;
    fxSpawn(0.0f, 560.0f, 1, [=](float t) {
        float x = ax, y = ay, sx, sy, tint = 0;
        int frame = 0; uint32_t tc = 0xffffff;
        if (t < 120.0f) {
            float u = (t < 60.0f) ? t / 60.0f : (120.0f - t) / 60.0f;
            x = ax - 2.0f * u; y = ay + 7.0f - 2.0f * u;
            sx = 1.2f; sy = 0.35f; frame = 5; tc = 0x8b7355;
        } else if (t < 280.0f) {
            float p = easeCubicOut(fxProg(t, 120.0f, 160.0f));
            y = fxLerp(ay + 7.0f, ay - 15.0f, p);
            sx = fxLerp(1.2f, 0.72f, p); sy = fxLerp(0.35f, 1.38f, p);
        } else if (t < 430.0f) {
            float p = easeQuadIn(fxProg(t, 280.0f, 150.0f));
            y = fxLerp(ay - 15.0f, ay, p);
            sx = fxLerp(0.72f, 1.25f, p); sy = fxLerp(1.38f, 0.78f, p);
        } else {
            float p = easeBackOut(fxProg(t, 430.0f, 130.0f));
            sx = fxLerp(1.25f, 1.0f, p); sy = fxLerp(0.78f, 1.0f, p);
        }
        (void)tint;
        g_gfx.drawSpriteKey(key.c_str(), x, y, frame, sx, sy, 0.0f, tc, 1.0f);
    }, [=]() {
        spawnParticles(ax, ay + 6.0f, 0x8b5a2b, 5);
        if (onDone) onDone();
    });
}

void playRipOutRemote(const std::string& peerId, uint32_t accent) {
    auto it = g_game.remotePlayers.find(peerId);
    if (it == g_game.remotePlayers.end()) return;
    auto& rp = it->second;
    rp.reviveAnimMs = 580.0f;
    fxRipOut(rp.snap.paletteId, rp.displayX, rp.displayY, accent, [peerId]() {
        auto jt = g_game.remotePlayers.find(peerId);
        if (jt != g_game.remotePlayers.end()) jt->second.reviveAnimMs = 0.0f;
    });
}

void playRipOutSelf(LocalPlayerActor& a, uint32_t accent) {
    a.respawnAnimMs = 560.0f;
    std::string id = a.state.id;
    fxRipOut(a.state.paletteId, a.state.x, a.state.y, accent, [id]() {
        for (auto& lp : g_game.localPlayers) if (lp.state.id == id) lp.respawnAnimMs = 0.0f;
    });
}

namespace {

// Each strip chases the one above it, so the chain streams out behind a moving player and settles when they stop
void stepCape(CapeRig& rig, const Data::CapeSet& set, float px, float py, float scale, float dt) {
    const float s = std::max(0.5f, scale);
    const float k = 1.0f - std::exp(-std::min(64.0f, dt) * 0.036f);

    for (int t = 0; t < CapeRig::TRAILS; ++t) {
        if (t >= set.count) { rig.valid[t] = false; continue; }
        const float seg = (set.trails[t].anchor > 0.0f ? 1.25f : 2.0f) * s; // capes hang shorter than hair
        const int strips = set.trails[t].strips;
        float* rx = rig.x[t];
        float* ry = rig.y[t];
        const float ax = px;
        const float ay = py + set.trails[t].anchor * s;

        if (!rig.valid[t] || std::hypot(rx[0] - ax, ry[0] - ay) > 28.0f) {
            for (int i = 0; i < strips; ++i) { rx[i] = ax; ry[i] = ay + static_cast<float>(i) * seg; }
            rig.valid[t] = true;
        }

        rx[0] = ax;
        ry[0] = ay;
        for (int i = 1; i < strips; ++i) {
            const float prevX = rx[i - 1], prevY = ry[i - 1];
            rx[i] += (prevX - rx[i]) * k;
            ry[i] += (prevY + seg - ry[i]) * k;
            rx[i] = std::min(std::max(rx[i], prevX - 5.0f * s), prevX + 5.0f * s);
            ry[i] = std::min(std::max(ry[i], prevY + 0.5f * seg), prevY + 1.7f * seg);
        }
    }
}

float capeScaleOf(const PlayerStateSnapshot& ps) {
    return (!ps.downed && StatusEffects::has(ps.statusEffects, StatusEffectId::Giant)) ? 1.85f : 1.0f;
}

float roundHalfUp(float v) { return std::floor(v + 0.5f); }

} // namespace

void updateCapes(float dt) {
    for (auto& lp : g_game.localPlayers) {
        if (const Data::CapeSet* set = Data::capeStyleFor(lp.state.paletteId)) stepCape(lp.cape, *set, lp.state.x, lp.state.y, capeScaleOf(lp.state), dt);
        else for (bool& v : lp.cape.valid) v = false;
    }
    for (auto& kv : g_game.remotePlayers) {
        auto& rp = kv.second;
        if (const Data::CapeSet* set = Data::capeStyleFor(rp.snap.paletteId)) stepCape(rp.cape, *set, rp.displayX, rp.displayY, capeScaleOf(rp.snap), dt);
        else for (bool& v : rp.cape.valid) v = false;
    }

    // The Flames skin sheds embers like a burning player does
    static float flamesFxMs = 0.0f;
    flamesFxMs += dt;
    if (flamesFxMs >= 110.0f) {
        flamesFxMs = 0.0f;
        for (const auto& lp : g_game.localPlayers) {
            if (!lp.state.downed && lp.state.paletteId == "flames") spawnFireParticles(lp.state.x, lp.state.y - 3.0f, 1);
        }
        for (const auto& kv : g_game.remotePlayers) {
            const auto& rp = kv.second;
            if (!rp.snap.downed && rp.snap.paletteId == "flames") spawnFireParticles(rp.displayX, rp.displayY - 3.0f, 1);
        }
    }
}

void drawPlayerCape(const CapeRig& rig, const PlayerStateSnapshot& ps) {
    const Data::CapeSet* set = Data::capeStyleFor(ps.paletteId);
    if (!set || ps.downed) return;
    const float s = std::max(0.5f, capeScaleOf(ps));
    const float sway = std::sin(g_game.visualMs * 0.006f) * 0.5f * s;

    // Trails are drawn in order, so later ones (hair) sit over earlier ones (cape)
    for (int t = 0; t < set->count; ++t) {
        if (!rig.valid[t]) continue;
        const Data::CapeStyle& st = set->trails[t];
        const int strips = st.strips;
        const float h = std::ceil((st.anchor > 0.0f ? 1.25f : 2.0f) * s * 1.5f);

        float rx[CapeRig::STRIPS], ry[CapeRig::STRIPS], rw[CapeRig::STRIPS];
        for (int i = 0; i < strips; ++i) {
            rw[i] = roundHalfUp(st.widths[i] * s);
            rx[i] = roundHalfUp(rig.x[t][i] + sway * (static_cast<float>(i) / static_cast<float>(strips - 1)) - st.widths[i] * s * 0.5f);
            ry[i] = roundHalfUp(rig.y[t][i]);
        }

        for (int i = 0; i < strips; ++i) g_gfx.fillRect(rx[i] - 1.0f, ry[i], rw[i] + 2.0f, h, 0x100d24);
        for (int i = 0; i < strips; ++i) {
            const bool last = (i == strips - 1);
            g_gfx.fillRect(rx[i], ry[i], rw[i], h, last ? st.trim : st.color);
            if (!last) g_gfx.fillRect(rx[i] + roundHalfUp(rw[i] * 0.5f) - 1.0f, ry[i], 2.0f, h, st.shade);
            g_gfx.fillRect(rx[i], ry[i], 1.0f, h, st.edge);
            g_gfx.fillRect(rx[i] + rw[i] - 1.0f, ry[i], 1.0f, h, st.edge);
        }
    }
}

namespace {

// A pixel-art flame: three stacked bars narrowing to a tip, with a brighter core nested inside
void flameTongue(float x, float baseY, float h, float widthScale, const uint32_t (&cols)[3], float alpha) {
    const int px = std::max(1, static_cast<int>(roundHalfUp(widthScale)));
    auto bar = [&](int w, float from, float to, uint32_t color) {
        g_gfx.fillRect(roundHalfUp(x - static_cast<float>(w * px) * 0.5f), roundHalfUp(baseY - to),
                       static_cast<float>(w * px), std::max(1.0f, roundHalfUp(to - from)), color, alpha);
    };
    bar(3, 0.0f, h * 0.55f, cols[0]);
    bar(2, h * 0.55f, h * 0.82f, cols[0]);
    bar(1, h * 0.82f, h, cols[0]);
    bar(2, 0.0f, h * 0.4f, cols[1]);
    bar(1, h * 0.4f, h * 0.65f, cols[1]);
    bar(1, 0.0f, h * 0.28f, cols[2]);
}

} // namespace

// Animated fire of the Flames skin (see FlameSystem.ts): tongues behind the sprite, small licks in front of it
void drawPlayerFlames(const PlayerStateSnapshot& ps, float x, float y, bool front) {
    if (ps.downed || ps.paletteId != "flames") return;
    const float s = std::max(0.5f, capeScaleOf(ps));
    const float t = g_game.visualMs;

    if (!front) {
        static constexpr float TONGUE_X[9] = { -8, -6, -4, -2, 0, 2, 4, 6, 8 };
        static constexpr float TONGUE_H[9] = { 8, 11, 14, 17, 18, 17, 14, 11, 8 };
        static constexpr uint32_t COLS[3] = { 0xdc2626, 0xf97316, 0xfbbf24 };
        for (int i = 0; i < 9; ++i) {
            const float phase = static_cast<float>(i) * 1.7f;
            const float flick = std::sin(t * 0.011f + phase) * 0.6f + std::sin(t * 0.0173f + phase * 1.3f) * 0.4f;
            const float h = std::max(4.0f, TONGUE_H[i] + flick * 4.0f);
            const float sway = std::sin(t * 0.008f + phase) * 1.3f;
            flameTongue(x + (TONGUE_X[i] + sway) * s, y + 7.0f * s, h * s, s, COLS, 1.0f);
        }
    } else {
        static constexpr float FRONT_X[4] = { -6, -3, 3, 6 };
        static constexpr float FRONT_H[4] = { 5, 7, 7, 5 };
        static constexpr uint32_t COLS[3] = { 0xf97316, 0xfbbf24, 0xfff7c2 };
        for (int i = 0; i < 4; ++i) {
            const float phase = 3.0f + static_cast<float>(i) * 2.3f;
            const float flick = std::sin(t * 0.014f + phase) * 0.6f + std::sin(t * 0.021f + phase * 1.1f) * 0.4f;
            const float h = std::max(2.0f, FRONT_H[i] + flick * 3.0f);
            flameTongue(x + FRONT_X[i] * s, y + 9.0f * s, h * s, s * 0.7f, COLS, 0.9f);
        }
    }
}

} // namespace GameSceneMod
