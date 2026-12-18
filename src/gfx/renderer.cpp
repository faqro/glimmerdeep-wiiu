#include "gfx/renderer.hpp"
#include "core/save.hpp"
#include "gfx/pocket_watch_icon.hpp"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <coreinit/cache.h>
#include <coreinit/memfrmheap.h>
#include <coreinit/memheap.h>
#include <coreinit/screen.h>
#include <coreinit/semaphore.h>
#include <coreinit/thread.h>
#include <coreinit/time.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <proc_ui/procui.h>
#include <sstream>
#include <vector>

Renderer g_gfx;

namespace {

// Software rasteriser work is recorded as commands during the frame and executed in three horizontal bands
// (two worker threads on cores 0 and 2 plus the main thread) at endFrame().
struct RS {
    uint32_t* px = nullptr;
    int w = 0;
    int h = 0;
};

struct Cmd {
    enum Type : uint8_t { Rect, Tri, Quad, AAQuad } type = Rect;
    uint8_t surf = 0; // 0 = TV, 1 = GamePad
    int minY = 0, maxY = 0; // conservative pixel row range touched
    uint32_t rgb = 0;       // fill colour / tint
    int a = 255;
    int ix0 = 0, iy0 = 0, ix1 = 0, iy1 = 0;
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0, x2 = 0, y2 = 0, x3 = 0, y3 = 0;
    const uint32_t* tex = nullptr;
    int texW = 0;
    float p0x = 0, p0y = 0, p1x = 0, p1y = 0, p3x = 0, p3y = 0;
    float tu0 = 0, tv0 = 0, tu1 = 0, tv1 = 0;
    int cu0 = 0, cu1 = 0, cv0 = 0, cv1 = 0;
    bool fill = false, additive = false, opaqueTex = false, aa = false;
    float blk = 1.0f; // surface pixels per logical pixel; shapes rasterise on the logical grid like Phaser
};

std::vector<Cmd> s_cmds;

struct FrameJob {
    RS surf[2];
    uint32_t clear[2] = { 0, 0 };
    bool draw[2] = { false, false };
    uint8_t* osTv = nullptr;
    size_t osTvSize = 0;
    uint8_t* osDrc = nullptr;
    size_t osDrcSize = 0;
};
FrameJob s_job;

void rasterTri(const RS& s, const Cmd& c, int cy0, int cy1);
void rasterRect(const RS& s, const Cmd& c, int cy0, int cy1);
void rasterQuad(const RS& s, const Cmd& c, int cy0, int cy1);
void rasterAAQuad(const RS& s, const Cmd& c, int cy0, int cy1);
void startWorkers();
void stopWorkers();

} // namespace

namespace {

constexpr float PI_F = 3.14159265f;
constexpr uint32_t FRAME_HEAP_TAG = 0x4744454D; // "GDEM"
constexpr int TV_W = 1280;
constexpr int TV_H = 720;
constexpr int DRC_W = 854;
constexpr int DRC_H = 480;
constexpr int DRC_PITCH = 896;
constexpr int LOGICAL_H = 270;

const char FONT_CHARS[] =
    "0123456789 !\"#$%&'()*+,-./:;<=>?@"
    "ABCDEFGHIJKLMNOPQRSTUVWXYZ[\\]^_`"
    "abcdefghijklmnopqrstuvwxyz{|}~";

int glyphIndex(char ch) {
    for (int i = 0; FONT_CHARS[i] != '\0'; ++i) {
        if (FONT_CHARS[i] == ch) return i;
    }
    return 10; // space
}

void lzssDecompress(const uint8_t* src, uint32_t srcSize, uint8_t* dst, uint32_t dstSize) {
    uint32_t si = 0, di = 0;
    while (si < srcSize && di < dstSize) {
        uint8_t flags = src[si++];
        for (int bit = 0; bit < 8 && si < srcSize && di < dstSize; ++bit) {
            if (flags & (1 << bit)) {
                dst[di++] = src[si++];
            } else {
                if (si + 1 >= srcSize) break;
                uint16_t code = (static_cast<uint16_t>(src[si]) << 8) | src[si + 1];
                si += 2;
                uint32_t dist = (code >> 4) + 1;
                uint32_t len = (code & 0x0F) + 3;
                for (uint32_t k = 0; k < len && di < dstSize; ++k) {
                    dst[di] = dst[di - dist];
                    ++di;
                }
            }
        }
    }
}

inline int div255(int v) { return ((v + 128) * 257) >> 16; }

inline int clampi(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

inline int alpha8(float alpha) {
    int ia = static_cast<int>(alpha * 255.0f + 0.5f);
    return clampi(ia, 0, 255);
}

inline uint32_t blendPixel(uint32_t d, int sr, int sg, int sb, int a, bool additive) {
    int dr = (d >> 24) & 0xff, dg = (d >> 16) & 0xff, db = (d >> 8) & 0xff;
    int r, g, b;
    if (additive) {
        r = std::min(255, dr + div255(sr * a));
        g = std::min(255, dg + div255(sg * a));
        b = std::min(255, db + div255(sb * a));
    } else {
        const uint32_t ia = static_cast<uint32_t>(255 - a), ua = static_cast<uint32_t>(a);
        // R and B share one 32-bit multiply (16-bit lanes); G uses its own
        uint32_t t = ((static_cast<uint32_t>(sr) << 16) | static_cast<uint32_t>(sb)) * ua + ((d >> 8) & 0x00ff00ffu) * ia + 0x00800080u;
        t = ((t + ((t >> 8) & 0x00ff00ffu)) >> 8) & 0x00ff00ffu;
        uint32_t tg = static_cast<uint32_t>(sg) * ua + static_cast<uint32_t>(dg) * ia + 128u;
        tg = (tg + (tg >> 8)) >> 8;
        return (t << 8 & 0xff000000u) | ((tg & 0xffu) << 16) | ((t & 0xffu) << 8) | 0xffu;
    }
    return (static_cast<uint32_t>(r) << 24) | (static_cast<uint32_t>(g) << 16) | (static_cast<uint32_t>(b) << 8) | 0xffu;
}

std::vector<std::string> wrapTextLines(const std::string& text, float size, float maxWidth) {
    const float charAdv = 6.0f * (size / 8.0f);
    std::vector<std::string> lines;
    lines.reserve(4);

    size_t start = 0;
    while (start <= text.size()) {
        size_t nl = text.find('\n', start);
        size_t end = (nl == std::string::npos) ? text.size() : nl;

        if (maxWidth <= 0.0f || end == start || static_cast<float>(end - start) * charAdv <= maxWidth) {
            lines.emplace_back(text, start, end - start);
        } else {
            // Greedy word wrap over the paragraph [start, end)
            std::string cur;
            size_t i = start;
            while (i < end) {
                while (i < end && std::isspace(static_cast<unsigned char>(text[i]))) ++i;
                size_t j = i;
                while (j < end && !std::isspace(static_cast<unsigned char>(text[j]))) ++j;
                if (j == i) break;
                size_t wlen = j - i;
                size_t candLen = cur.empty() ? wlen : cur.size() + 1 + wlen;
                if (static_cast<float>(candLen) * charAdv <= maxWidth || cur.empty()) {
                    if (!cur.empty()) cur += ' ';
                    cur.append(text, i, wlen);
                } else {
                    lines.push_back(cur);
                    cur.assign(text, i, wlen);
                }
                i = j;
            }
            lines.push_back(cur);
        }

        if (nl == std::string::npos) break;
        start = nl + 1;
    }
    return lines;
}

uint32_t onProcAcquire(void*) {
    g_gfx.acquireScreens();
    return 0;
}

uint32_t onProcRelease(void*) {
    g_gfx.releaseScreens();
    return 0;
}

} // namespace

void Renderer::acquireScreens() {
    MEMHeapHandle heap = MEMGetBaseHeapHandle(MEM_BASE_HEAP_MEM1);
    MEMRecordStateForFrmHeap(heap, FRAME_HEAP_TAG);
    osTv_ = MEMAllocFromFrmHeapEx(heap, osTvSize_, 0x100);
    osDrc_ = MEMAllocFromFrmHeapEx(heap, osDrcSize_, 0x100);
    if (!osTv_ || !osDrc_) {
        MEMFreeByStateToFrmHeap(heap, FRAME_HEAP_TAG);
        osTv_ = osDrc_ = nullptr;
        return;
    }
    OSScreenSetBufferEx(SCREEN_TV, osTv_);
    OSScreenSetBufferEx(SCREEN_DRC, osDrc_);
    OSScreenEnableEx(SCREEN_TV, 1);
    OSScreenEnableEx(SCREEN_DRC, 1);
    for (int i = 0; i < 2; ++i) {
        OSScreenClearBufferEx(SCREEN_TV, 0);
        OSScreenClearBufferEx(SCREEN_DRC, 0);
        OSScreenFlipBuffersEx(SCREEN_TV);
        OSScreenFlipBuffersEx(SCREEN_DRC);
    }
    hasForeground_ = true;
}

void Renderer::releaseScreens() {
    if (!hasForeground_) return;
    MEMHeapHandle heap = MEMGetBaseHeapHandle(MEM_BASE_HEAP_MEM1);
    MEMFreeByStateToFrmHeap(heap, FRAME_HEAP_TAG);
    osTv_ = osDrc_ = nullptr;
    hasForeground_ = false;
}

void Renderer::init() {
    // Atlas: GX_TF_RGBA8 4x4 tiles (16 AR pairs, then 16 GB pairs) -> linear 0xRRGGBBAA
    {
        std::vector<uint8_t> raw(Assets::ATLAS_RAW_SIZE);
        lzssDecompress(g_atlas_lzss, g_atlas_lzss_size, raw.data(), Assets::ATLAS_RAW_SIZE);
        atlas_ = static_cast<uint32_t*>(std::malloc(static_cast<size_t>(Assets::ATLAS_W) * Assets::ATLAS_H * 4));
        const uint8_t* t = raw.data();
        for (int ty = 0; ty < Assets::ATLAS_H; ty += 4) {
            for (int tx = 0; tx < Assets::ATLAS_W; tx += 4) {
                for (int i = 0; i < 16; ++i) {
                    uint32_t a = t[i * 2], r = t[i * 2 + 1], g = t[32 + i * 2], b = t[32 + i * 2 + 1];
                    atlas_[(ty + (i >> 2)) * Assets::ATLAS_W + tx + (i & 3)] = (r << 24) | (g << 16) | (b << 8) | a;
                }
                t += 64;
            }
        }
        atlasTex_ = { atlas_, Assets::ATLAS_W, Assets::ATLAS_H };

        // Which sprite frames are fully opaque (copied without per-pixel alpha handling)
        maxFrames_ = 1;
        for (int i = 0; i < static_cast<int>(Assets::TexId::COUNT); ++i) maxFrames_ = std::max<int>(maxFrames_, Assets::SPRITES[i].frameCount);
        opaque_.assign(static_cast<size_t>(Assets::TexId::COUNT) * maxFrames_, 0);
        for (int i = 0; i < static_cast<int>(Assets::TexId::COUNT); ++i) {
            const auto& sp = Assets::SPRITES[i];
            for (int f = 0; f < sp.frameCount; ++f) {
                bool all = true;
                for (int yy = 0; yy < sp.frameH && all; ++yy) {
                    const uint32_t* r = atlas_ + static_cast<size_t>(sp.y + yy) * Assets::ATLAS_W + sp.x + f * sp.frameW;
                    for (int xx = 0; xx < sp.frameW; ++xx) {
                        if ((r[xx] & 0xff) != 0xff) { all = false; break; }
                    }
                }
                opaque_[static_cast<size_t>(i) * maxFrames_ + f] = all ? 1 : 0;
            }
        }
    }
    // Splash: GX_TF_RGB565 4x4 tiles, big-endian
    {
        std::vector<uint8_t> raw(Assets::SPLASH_RAW_SIZE);
        lzssDecompress(g_splash_lzss, g_splash_lzss_size, raw.data(), Assets::SPLASH_RAW_SIZE);
        splash_ = static_cast<uint32_t*>(std::malloc(static_cast<size_t>(Assets::SPLASH_W) * Assets::SPLASH_H * 4));
        const uint8_t* t = raw.data();
        for (int ty = 0; ty < Assets::SPLASH_H; ty += 4) {
            for (int tx = 0; tx < Assets::SPLASH_W; tx += 4) {
                for (int i = 0; i < 16; ++i) {
                    uint32_t v = (static_cast<uint32_t>(t[i * 2]) << 8) | t[i * 2 + 1];
                    uint32_t r = ((v >> 11) & 31) * 255 / 31, g = ((v >> 5) & 63) * 255 / 63, b = (v & 31) * 255 / 31;
                    splash_[(ty + (i >> 2)) * Assets::SPLASH_W + tx + (i & 3)] = (r << 24) | (g << 16) | (b << 8) | 0xffu;
                }
                t += 32;
            }
        }
        splashTex_ = { splash_, Assets::SPLASH_W, Assets::SPLASH_H };
    }

    tv_.px = static_cast<uint32_t*>(std::malloc(static_cast<size_t>(TV_W) * TV_H * 4));
    tv_.w = TV_W;
    tv_.h = TV_H;
    drc_.px = static_cast<uint32_t*>(std::malloc(static_cast<size_t>(DRC_W) * DRC_H * 4));
    drc_.w = DRC_W;
    drc_.h = DRC_H;
    cur_ = &tv_;

    OSScreenInit();
    osTvSize_ = OSScreenGetBufferSizeEx(SCREEN_TV);
    osDrcSize_ = OSScreenGetBufferSizeEx(SCREEN_DRC);
    acquireScreens();
    ProcUIRegisterCallback(PROCUI_CALLBACK_ACQUIRE, onProcAcquire, nullptr, 100);
    ProcUIRegisterCallback(PROCUI_CALLBACK_RELEASE, onProcRelease, nullptr, 100);
    startWorkers();
}

void Renderer::shutdown() {
    stopWorkers();
    if (hasForeground_) {
        OSScreenShutdown();
        releaseScreens();
    }
    std::free(atlas_); atlas_ = nullptr;
    std::free(splash_); splash_ = nullptr;
    std::free(tv_.px); tv_.px = nullptr;
    std::free(drc_.px); drc_.px = nullptr;
}

namespace {

constexpr int NUM_BANDS = 3;
constexpr size_t WORKER_STACK = 64 * 1024;
OSThread s_workers[NUM_BANDS - 1];
alignas(16) uint8_t s_workerStacks[NUM_BANDS - 1][WORKER_STACK];
OSSemaphore s_start[NUM_BANDS - 1];
OSSemaphore s_done[NUM_BANDS - 1];
volatile bool s_workersQuit = false;
bool s_workersUp = false;

// Renders rows [h*k/3, h*(k+1)/3) of every surface drawn this frame and copies them into the OSScreen buffers
void runBand(int k) {
    for (int si = 0; si < 2; ++si) {
        if (!s_job.draw[si]) continue;
        const RS& s = s_job.surf[si];
        const int y0 = s.h * k / NUM_BANDS, y1 = s.h * (k + 1) / NUM_BANDS;
        const uint32_t clearPx = (s_job.clear[si] << 8) | 0xffu;
        for (int y = y0; y < y1; ++y) {
            uint32_t* row = s.px + static_cast<size_t>(y) * s.w;
            for (int x = 0; x < s.w; ++x) row[x] = clearPx;
        }
        for (const Cmd& c : s_cmds) {
            if (c.surf != si || c.maxY <= y0 || c.minY >= y1) continue;
            switch (c.type) {
                case Cmd::Rect: rasterRect(s, c, y0, y1); break;
                case Cmd::Tri:  rasterTri(s, c, y0, y1); break;
                case Cmd::Quad: rasterQuad(s, c, y0, y1); break;
                case Cmd::AAQuad: rasterAAQuad(s, c, y0, y1); break;
            }
        }
        // Mirror into both halves of the OSScreen buffer so it is right whichever half is the back buffer
        if (si == 0) {
            const size_t rowBytes = static_cast<size_t>(TV_W) * 4;
            const size_t full = rowBytes * TV_H;
            for (int pass = 0; pass < 2; ++pass) {
                if (pass == 1 && s_job.osTvSize < full * 2) break;
                uint8_t* base = s_job.osTv + (pass ? s_job.osTvSize / 2 : 0) + static_cast<size_t>(y0) * rowBytes;
                std::memcpy(base, s.px + static_cast<size_t>(y0) * s.w, static_cast<size_t>(y1 - y0) * rowBytes);
                DCFlushRange(base, static_cast<size_t>(y1 - y0) * rowBytes);
            }
        } else {
            const size_t pitchBytes = static_cast<size_t>(DRC_PITCH) * 4;
            const size_t full = pitchBytes * DRC_H;
            for (int pass = 0; pass < 2; ++pass) {
                if (pass == 1 && s_job.osDrcSize < full * 2) break;
                uint8_t* base = s_job.osDrc + (pass ? s_job.osDrcSize / 2 : 0);
                for (int y = y0; y < y1; ++y) std::memcpy(base + static_cast<size_t>(y) * pitchBytes, s.px + static_cast<size_t>(y) * s.w, static_cast<size_t>(DRC_W) * 4);
                DCFlushRange(base + static_cast<size_t>(y0) * pitchBytes, static_cast<size_t>(y1 - y0) * pitchBytes);
            }
        }
    }
}

int workerMain(int idx, void*) {
    for (;;) {
        OSWaitSemaphore(&s_start[idx]);
        if (s_workersQuit) break;
        runBand(idx);
        OSSignalSemaphore(&s_done[idx]);
    }
    return 0;
}

void startWorkers() {
    s_cmds.reserve(16384);
    s_workersQuit = false;
    static const OSThreadAttributes cpus[NUM_BANDS - 1] = { OS_THREAD_ATTRIB_AFFINITY_CPU0, OS_THREAD_ATTRIB_AFFINITY_CPU2 };
    for (int i = 0; i < NUM_BANDS - 1; ++i) {
        OSInitSemaphore(&s_start[i], 0);
        OSInitSemaphore(&s_done[i], 0);
        OSCreateThread(&s_workers[i], workerMain, i, nullptr, s_workerStacks[i] + WORKER_STACK, WORKER_STACK, 16, cpus[i]);
        OSSetThreadName(&s_workers[i], "Glimmerdeep raster worker");
        OSResumeThread(&s_workers[i]);
    }
    s_workersUp = true;
}

void stopWorkers() {
    if (!s_workersUp) return;
    s_workersQuit = true;
    for (int i = 0; i < NUM_BANDS - 1; ++i) {
        OSSignalSemaphore(&s_start[i]);
        OSJoinThread(&s_workers[i], nullptr);
    }
    s_workersUp = false;
}

} // namespace

void Renderer::beginFrame(uint32_t clearColor) {
    target_ = RenderTarget::Tv;
    cur_ = &tv_;
    gamepadDrawn_ = false;
    s_cmds.clear();
    s_job.clear[0] = clearColor;
    s_job.draw[0] = true;
    s_job.draw[1] = false;
    setScreenSpace();
}

void Renderer::beginGamepadFrame(uint32_t clearColor) {
    target_ = RenderTarget::Gamepad;
    cur_ = &drc_;
    gamepadDrawn_ = true;
    s_job.clear[1] = clearColor;
    s_job.draw[1] = true;
    setScreenSpace();
}

void Renderer::endFrame() {
    cur_ = &tv_;
    target_ = RenderTarget::Tv;
    if (!hasForeground_) {
        s_cmds.clear();
        return;
    }
    s_job.surf[0] = { tv_.px, tv_.w, tv_.h };
    s_job.surf[1] = { drc_.px, drc_.w, drc_.h };
    s_job.osTv = static_cast<uint8_t*>(osTv_);
    s_job.osTvSize = osTvSize_;
    s_job.osDrc = static_cast<uint8_t*>(osDrc_);
    s_job.osDrcSize = osDrcSize_;

    for (int i = 0; i < NUM_BANDS - 1; ++i) OSSignalSemaphore(&s_start[i]);
    runBand(NUM_BANDS - 1);
    for (int i = 0; i < NUM_BANDS - 1; ++i) OSWaitSemaphore(&s_done[i]);
    s_cmds.clear();

    OSScreenFlipBuffersEx(SCREEN_TV);
    if (gamepadDrawn_) OSScreenFlipBuffersEx(SCREEN_DRC);
}

void Renderer::setScreenSpace() {
    // Scenes draw in logical units (480x270 TV, 427x240 GamePad); the surfaces are native resolution
    xfScale_ = (cur_ == &tv_) ? static_cast<float>(TV_H) / static_cast<float>(LOGICAL_H) : 2.0f;
    xfX_ = 0.0f;
    xfY_ = 0.0f;
}

void Renderer::setWorldSpace(float camX, float camY, float zoom) {
    const float base = (cur_ == &tv_) ? static_cast<float>(TV_H) / static_cast<float>(LOGICAL_H) : 2.0f;
    xfScale_ = zoom * base;
    xfX_ = -camX * xfScale_ + static_cast<float>(cur_->w) * 0.5f;
    xfY_ = -camY * xfScale_ + static_cast<float>(cur_->h) * 0.5f;
}

void Renderer::solidTriangle(float x0, float y0, float x1, float y1, float x2, float y2, uint32_t rgb, float alpha) {
    int a = alpha8(alpha);
    if (a == 0) return;
    xf(x0, y0, x0, y0);
    xf(x1, y1, x1, y1);
    xf(x2, y2, x2, y2);
    const float blk = (cur_ == &tv_) ? static_cast<float>(TV_H) / static_cast<float>(LOGICAL_H) : 2.0f;
    {
        const float inv = 1.0f / blk;
        x0 *= inv; y0 *= inv; x1 *= inv; y1 *= inv; x2 *= inv; y2 *= inv;
    }
    float area = (x1 - x0) * (y2 - y0) - (x2 - x0) * (y1 - y0);
    if (std::fabs(area) < 1e-5f) return;
    if (area < 0.0f) {
        std::swap(x1, x2);
        std::swap(y1, y2);
    }
    const Surface& s = *cur_;
    Cmd c;
    c.type = Cmd::Tri;
    c.surf = (cur_ == &tv_) ? 0 : 1;
    c.x0 = x0; c.y0 = y0; c.x1 = x1; c.y1 = y1; c.x2 = x2; c.y2 = y2;
    c.rgb = rgb;
    c.a = a;
    c.blk = blk;
    c.minY = std::max(0, static_cast<int>(std::floor(std::min({ y0, y1, y2 }) * blk)) - 1);
    c.maxY = std::min(s.h, static_cast<int>(std::ceil((std::max({ y0, y1, y2 }) + 1.0f) * blk)) + 1);
    if (c.minY >= c.maxY) return;
    s_cmds.push_back(c);
}

namespace {
void rasterTri(const RS& s, const Cmd& c, int cy0, int cy1) {
    const float x0 = c.x0, y0 = c.y0, x1 = c.x1, y1 = c.y1, x2 = c.x2, y2 = c.y2;
    const uint32_t rgb = c.rgb;
    const int a = c.a;
    const float B = c.blk;
    auto toSurf = [B](int l) { return static_cast<int>(std::lround(static_cast<float>(l) * B)); };
    const int lw = static_cast<int>(std::ceil(static_cast<float>(s.w) / B));
    int minX = std::max(0, static_cast<int>(std::floor(std::min({ x0, x1, x2 }))));
    int maxX = std::min(lw - 1, static_cast<int>(std::ceil(std::max({ x0, x1, x2 }))));
    int minY = std::max(0, std::max(static_cast<int>(std::floor(static_cast<float>(cy0) / B)) - 1, static_cast<int>(std::floor(std::min({ y0, y1, y2 })))));
    int maxY = std::min(static_cast<int>(std::ceil(static_cast<float>(cy1) / B)), static_cast<int>(std::ceil(std::max({ y0, y1, y2 }))));
    if (minX > maxX || minY > maxY) return;

    const int sr = (rgb >> 16) & 0xff, sg = (rgb >> 8) & 0xff, sb = rgb & 0xff;
    // Edge functions E_i(p) = A_i * px + B_i * py + C_i
    const float A0 = -(y2 - y1), B0 = (x2 - x1), C0 = -(A0 * x1 + B0 * y1);
    const float A1 = -(y0 - y2), B1 = (x0 - x2), C1 = -(A1 * x2 + B1 * y2);
    const float A2 = -(y1 - y0), B2 = (x1 - x0), C2 = -(A2 * x0 + B2 * y0);
    const float As[3] = { A0, A1, A2 }, Bs[3] = { B0, B1, B2 }, Cs[3] = { C0, C1, C2 };
    const uint32_t solid = (rgb << 8) | 0xffu;
    for (int y = minY; y <= maxY; ++y) {
        const float py = static_cast<float>(y) + 0.5f;
        // Solve each edge inequality for x so only covered pixels are visited
        float lo = static_cast<float>(minX), hi = static_cast<float>(maxX);
        bool empty = false;
        for (int i = 0; i < 3; ++i) {
            const float v = Bs[i] * py + Cs[i];
            if (As[i] > 1e-9f) lo = std::max(lo, std::ceil(-v / As[i] - 0.5f));
            else if (As[i] < -1e-9f) hi = std::min(hi, std::floor(-v / As[i] - 0.5f));
            else if (v < 0.0f) { empty = true; break; }
        }
        if (empty || lo > hi) continue;
        const int yy0 = std::max(toSurf(y), cy0), yy1 = std::min(toSurf(y + 1), cy1);
        const int xx0 = toSurf(static_cast<int>(lo)), xx1 = std::min(toSurf(static_cast<int>(hi) + 1), s.w);
        for (int yy = yy0; yy < yy1; ++yy) {
            uint32_t* row = s.px + static_cast<size_t>(yy) * s.w;
            for (int x = xx0; x < xx1; ++x)
                row[x] = (a == 255) ? solid : blendPixel(row[x], sr, sg, sb, a, false);
        }
    }
}
} // namespace

// Anti-aliased convex quad (thin lines): 4x4 sub-samples per pixel so slim, slanted strokes move smoothly
namespace {
void rasterAAQuad(const RS& s, const Cmd& c, int cy0, int cy1) {
    const float vx[4] = { c.x0, c.x1, c.x2, c.x3 }, vy[4] = { c.y0, c.y1, c.y2, c.y3 };
    int minX = std::max(0, static_cast<int>(std::floor(std::min({ vx[0], vx[1], vx[2], vx[3] }))));
    int maxX = std::min(s.w - 1, static_cast<int>(std::ceil(std::max({ vx[0], vx[1], vx[2], vx[3] }))));
    int minY = std::max(cy0, static_cast<int>(std::floor(std::min({ vy[0], vy[1], vy[2], vy[3] }))));
    int maxY = std::min(cy1 - 1, static_cast<int>(std::ceil(std::max({ vy[0], vy[1], vy[2], vy[3] }))));
    const int sr = (c.rgb >> 16) & 0xff, sg = (c.rgb >> 8) & 0xff, sb = c.rgb & 0xff;
    static const float off[4] = { 0.125f, 0.375f, 0.625f, 0.875f };
    // Edge functions f = EA*px + EB*py + EC (>= 0 inside)
    float EA[4], EB[4], EC[4];
    for (int e = 0; e < 4; ++e) {
        const int n = (e + 1) & 3;
        const float dx = vx[n] - vx[e], dy = vy[n] - vy[e];
        EA[e] = -dy; EB[e] = dx; EC[e] = dy * vx[e] - dx * vy[e];
    }
    for (int y = minY; y <= maxY; ++y) {
        uint32_t* row = s.px + static_cast<size_t>(y) * s.w;
        // Horizontal extent of the quad inside this pixel row (clip each edge to the strip)
        float xlo = 1e30f, xhi = -1e30f;
        const float ya = static_cast<float>(y), yb = ya + 1.0f;
        for (int e = 0; e < 4; ++e) {
            const int n = (e + 1) & 3;
            float x0 = vx[e], y0 = vy[e], x1 = vx[n], y1 = vy[n];
            if ((y0 < ya && y1 < ya) || (y0 > yb && y1 > yb)) continue;
            const float dyy = y1 - y0;
            float t0 = 0.0f, t1 = 1.0f;
            if (std::fabs(dyy) > 1e-9f) {
                float ta = (ya - y0) / dyy, tb = (yb - y0) / dyy;
                if (ta > tb) std::swap(ta, tb);
                t0 = std::max(0.0f, ta); t1 = std::min(1.0f, tb);
                if (t0 > t1) continue;
            }
            const float xa = x0 + (x1 - x0) * t0, xb = x0 + (x1 - x0) * t1;
            xlo = std::min(xlo, std::min(xa, xb));
            xhi = std::max(xhi, std::max(xa, xb));
        }
        if (xlo > xhi) continue;
        const int rx0 = std::max(minX, static_cast<int>(std::floor(xlo)));
        const int rx1 = std::min(maxX, static_cast<int>(std::ceil(xhi)));
        for (int x = rx0; x <= rx1; ++x) {
            int hits = 0;
            for (int j = 0; j < 4; ++j) {
                const float py = static_cast<float>(y) + off[j];
                for (int i = 0; i < 4; ++i) {
                    const float px = static_cast<float>(x) + off[i];
                    hits += (EA[0] * px + EB[0] * py + EC[0] >= 0.0f && EA[1] * px + EB[1] * py + EC[1] >= 0.0f &&
                             EA[2] * px + EB[2] * py + EC[2] >= 0.0f && EA[3] * px + EB[3] * py + EC[3] >= 0.0f) ? 1 : 0;
                }
            }
            if (hits == 0) continue;
            int a = div255(c.a * hits * 255 / 16);
            if (a > 0) row[x] = blendPixel(row[x], sr, sg, sb, a, false);
        }
    }
}
} // namespace

void Renderer::solidQuad(const float* xs, const float* ys, uint32_t rgb, float alpha) {
    solidTriangle(xs[0], ys[0], xs[1], ys[1], xs[2], ys[2], rgb, alpha);
    solidTriangle(xs[0], ys[0], xs[2], ys[2], xs[3], ys[3], rgb, alpha);
}

void Renderer::texturedQuad(const Texture& tex, float p0x, float p0y, float p1x, float p1y, float p3x, float p3y,
                            float tu0, float tv0, float tu1, float tv1, float clampU0, float clampU1, float clampV0, float clampV1,
                            uint32_t tintRgb, float alpha, BlendMode blend, TintMode tintMode, bool opaqueTex) {
    int a8 = alpha8(alpha);
    if (a8 == 0) return;
    xf(p0x, p0y, p0x, p0y);
    xf(p1x, p1y, p1x, p1y);
    xf(p3x, p3y, p3x, p3y);

    const Surface& s = *cur_;
    Cmd c;
    c.type = Cmd::Quad;
    c.surf = (cur_ == &tv_) ? 0 : 1;
    c.tex = tex.px;
    c.texW = tex.w;
    c.p0x = p0x; c.p0y = p0y; c.p1x = p1x; c.p1y = p1y; c.p3x = p3x; c.p3y = p3y;
    c.tu0 = tu0; c.tv0 = tv0; c.tu1 = tu1; c.tv1 = tv1;
    c.cu0 = static_cast<int>(clampU0); c.cu1 = static_cast<int>(clampU1);
    c.cv0 = static_cast<int>(clampV0); c.cv1 = static_cast<int>(clampV1);
    c.rgb = tintRgb;
    c.a = a8;
    c.fill = (tintMode == TintMode::Fill);
    c.additive = (blend == BlendMode::Additive);
    c.opaqueTex = opaqueTex;
    const float p2y = p1y + p3y - p0y;
    c.minY = std::max(0, static_cast<int>(std::floor(std::min({ p0y, p1y, p2y, p3y }))) - 1);
    c.maxY = std::min(s.h, static_cast<int>(std::ceil(std::max({ p0y, p1y, p2y, p3y }))) + 2);
    if (c.minY >= c.maxY) return;
    s_cmds.push_back(c);
}

namespace {
void rasterQuad(const RS& s, const Cmd& c, int cy0, int cy1) {
    const struct { const uint32_t* px; int w; } tex = { c.tex, c.texW };
    const float p0x = c.p0x, p0y = c.p0y, p1x = c.p1x, p1y = c.p1y, p3x = c.p3x, p3y = c.p3y;
    const float tu0 = c.tu0, tv0 = c.tv0, tu1 = c.tu1, tv1 = c.tv1;
    const uint32_t tintRgb = c.rgb;
    const int a8 = c.a;
    const bool opaqueTex = c.opaqueTex;
    const int tr = (tintRgb >> 16) & 0xff, tg = (tintRgb >> 8) & 0xff, tb = tintRgb & 0xff;
    const bool fill = c.fill;
    const bool plainTint = !fill && tintRgb == 0xffffffu;
    const bool additive = c.additive;
    const int cu0 = c.cu0, cu1 = c.cu1, cv0 = c.cv0, cv1 = c.cv1;

    auto shade = [&](uint32_t& dstPx, uint32_t texel) {
        int ta = texel & 0xff;
        if (ta == 0) return;
        int a = (a8 == 255) ? ta : div255(ta * a8);
        if (a == 0) return;
        int r, g, b;
        if (fill) {
            r = tr; g = tg; b = tb;
        } else if (plainTint) {
            r = (texel >> 24) & 0xff; g = (texel >> 16) & 0xff; b = (texel >> 8) & 0xff;
        } else {
            r = div255(((texel >> 24) & 0xff) * tr);
            g = div255(((texel >> 16) & 0xff) * tg);
            b = div255(((texel >> 8) & 0xff) * tb);
        }
        if (a == 255 && !additive) dstPx = (static_cast<uint32_t>(r) << 24) | (static_cast<uint32_t>(g) << 16) | (static_cast<uint32_t>(b) << 8) | 0xffu;
        else dstPx = blendPixel(dstPx, r, g, b, a, additive);
    };

    const float e1x = p1x - p0x, e1y = p1y - p0y, e2x = p3x - p0x, e2y = p3y - p0y;
    const bool aligned = std::fabs(e1y) < 1e-4f && std::fabs(e2x) < 1e-4f && e1x > 0.0f && e2y > 0.0f;
    if (aligned) {
        const float x0 = p0x, x1 = p1x, y0 = p0y, y1 = p3y;
        int ix0 = std::max(0, static_cast<int>(std::ceil(x0 - 0.5f)));
        int ix1 = std::min(s.w, static_cast<int>(std::ceil(x1 - 0.5f)));
        int iy0 = std::max(cy0, static_cast<int>(std::ceil(y0 - 0.5f)));
        int iy1 = std::min(cy1, static_cast<int>(std::ceil(y1 - 0.5f)));
        if (ix0 >= ix1 || iy0 >= iy1) return;
        const float dudx = (tu1 - tu0) / (x1 - x0);
        const float dvdy = (tv1 - tv0) / (y1 - y0);
        int prevTy = -1;
        int deltaTy = -1;
        uint32_t deltaRow[1280];
        const uint32_t* prevRow = nullptr;
        for (int y = iy0; y < iy1; ++y) {
            float v = tv0 + (static_cast<float>(y) + 0.5f - y0) * dvdy;
            int ty = clampi(static_cast<int>(v), cv0, cv1);
            const uint32_t* trow = tex.px + static_cast<size_t>(ty) * tex.w;
            uint32_t* row = s.px + static_cast<size_t>(y) * s.w;
            // Opaque magnified sprites: rows that sample the same texel row are identical, so copy the previous one
            if (opaqueTex && plainTint && a8 == 255 && !additive && ty == prevTy) {
                std::memcpy(row + ix0, prevRow + ix0, static_cast<size_t>(ix1 - ix0) * 4);
                prevRow = row;
                continue;
            }
            prevTy = ty;
            prevRow = row;
            // 16.16 fixed-point u: float->int conversions are slow on the Espresso
            const float uStart = tu0 + (static_cast<float>(ix0) + 0.5f - x0) * dudx;
            int32_t uFix = static_cast<int32_t>(uStart * 65536.0f);
            const int32_t duFix = static_cast<int32_t>(dudx * 65536.0f);
            const int n = ix1 - ix0;
            const int tx0 = uFix >> 16, txN = (uFix + duFix * (n - 1)) >> 16;
            const bool inRange = tx0 >= cu0 && tx0 <= cu1 && txN >= cu0 && txN <= cu1;
            if (fill && a8 == 255 && !additive && inRange) {
                // Solid-colour cutout (font glyphs)
                const uint32_t solid = (tintRgb << 8) | 0xffu;
                uint32_t* d = row + ix0;
                for (int i = 0; i < n; ++i, uFix += duFix) {
                    uint32_t ta = trow[uFix >> 16] & 0xff;
                    if (ta == 0xff) d[i] = solid;
                    else if (ta) d[i] = blendPixel(d[i], tr, tg, tb, static_cast<int>(ta), false);
                }
                continue;
            }
            if (plainTint && a8 == 255 && !additive && inRange) {
                // Opaque-or-cutout fast path: no clamping, no tint, no per-pixel blend setup
                uint32_t* d = row + ix0;
                if (opaqueTex) {
                    if (duFix == 65536) std::memcpy(d, trow + tx0, static_cast<size_t>(n) * 4);
                    else for (int i = 0; i < n; ++i, uFix += duFix) d[i] = trow[uFix >> 16];
                } else if (duFix == 65536) {
                    const uint32_t* t = trow + tx0;
                    for (int i = 0; i < n; ++i) {
                        uint32_t tp = t[i];
                        uint32_t ta = tp & 0xff;
                        if (ta == 0xff) d[i] = tp;
                        else if (ta) d[i] = blendPixel(d[i], static_cast<int>(tp >> 24), static_cast<int>((tp >> 16) & 0xff), static_cast<int>((tp >> 8) & 0xff), static_cast<int>(ta), false);
                    }
                } else {
                    for (int i = 0; i < n; ++i, uFix += duFix) {
                        uint32_t tp = trow[uFix >> 16];
                        uint32_t ta = tp & 0xff;
                        if (ta == 0xff) d[i] = tp;
                        else if (ta) d[i] = blendPixel(d[i], static_cast<int>(tp >> 24), static_cast<int>((tp >> 16) & 0xff), static_cast<int>((tp >> 8) & 0xff), static_cast<int>(ta), false);
                    }
                }
                continue;
            }
            if (additive && inRange) {
                // Additive sprites (glows): rows sampling the same texel row add an identical delta, so build it once
                if (ty != deltaTy) {
                    uint32_t u = uFix;
                    for (int i = 0; i < n; ++i, u += duFix) {
                        const uint32_t tp = trow[u >> 16];
                        const int ta = static_cast<int>(tp & 0xff);
                        uint32_t dl = 0;
                        if (ta) {
                            const int a = (a8 == 255) ? ta : div255(ta * a8);
                            if (a) {
                                int r, g, b;
                                if (fill) { r = tr; g = tg; b = tb; }
                                else if (plainTint) { r = (tp >> 24) & 0xff; g = (tp >> 16) & 0xff; b = (tp >> 8) & 0xff; }
                                else { r = div255(((tp >> 24) & 0xff) * tr); g = div255(((tp >> 16) & 0xff) * tg); b = div255(((tp >> 8) & 0xff) * tb); }
                                dl = (static_cast<uint32_t>(div255(r * a)) << 24) | (static_cast<uint32_t>(div255(g * a)) << 16) | (static_cast<uint32_t>(div255(b * a)) << 8);
                            }
                        }
                        deltaRow[i] = dl;
                    }
                    deltaTy = ty;
                }
                uint32_t* d = row + ix0;
                for (int i = 0; i < n; ++i) {
                    const uint32_t b = deltaRow[i];
                    if (!b) continue;
                    const uint32_t a = d[i] & 0xffffff00u;
                    const uint32_t hi = 0x80808000u;
                    uint32_t sum = ((a & ~hi) + (b & ~hi)) ^ ((a ^ b) & hi);
                    const uint32_t carry = ((a & b) | ((a | b) & ~sum)) & hi;
                    sum |= (carry >> 7) * 0xffu;
                    d[i] = (sum & 0xffffff00u) | 0xffu;
                }
                continue;
            }
            for (int x = ix0; x < ix1; ++x, uFix += duFix) {
                int tx = clampi(uFix >> 16, cu0, cu1);
                shade(row[x], trow[tx]);
            }
        }
        return;
    }

    const float det = e1x * e2y - e1y * e2x;
    if (std::fabs(det) < 1e-6f) return;
    const float p2x = p1x + p3x - p0x, p2y = p1y + p3y - p0y;
    int minX = std::max(0, static_cast<int>(std::floor(std::min({ p0x, p1x, p2x, p3x }))));
    int maxX = std::min(s.w - 1, static_cast<int>(std::ceil(std::max({ p0x, p1x, p2x, p3x }))));
    int minY = std::max(cy0, static_cast<int>(std::floor(std::min({ p0y, p1y, p2y, p3y }))));
    int maxY = std::min(cy1 - 1, static_cast<int>(std::ceil(std::max({ p0y, p1y, p2y, p3y }))));
    if (minX > maxX || minY > maxY) return;

    const float invDet = 1.0f / det;
    const float dsdx = e2y * invDet, dtdx = -e1y * invDet;
    for (int y = minY; y <= maxY; ++y) {
        float cy = static_cast<float>(y) + 0.5f - p0y;
        float cx = static_cast<float>(minX) + 0.5f - p0x;
        float sp = (cx * e2y - cy * e2x) * invDet;
        float tp = (e1x * cy - e1y * cx) * invDet;
        uint32_t* row = s.px + static_cast<size_t>(y) * s.w;
        for (int x = minX; x <= maxX; ++x, sp += dsdx, tp += dtdx) {
            if (sp < 0.0f || sp >= 1.0f || tp < 0.0f || tp >= 1.0f) continue;
            int tx = clampi(static_cast<int>(tu0 + sp * (tu1 - tu0)), cu0, cu1);
            int ty = clampi(static_cast<int>(tv0 + tp * (tv1 - tv0)), cv0, cv1);
            shade(row[x], tex.px[static_cast<size_t>(ty) * tex.w + tx]);
        }
    }
}
} // namespace

void Renderer::fillRect(float x, float y, float w, float h, uint32_t rgb, float alpha) {
    if (w <= 0.0f || h <= 0.0f) return;
    int a = alpha8(alpha);
    if (a == 0) return;
    float x0, y0, x1, y1;
    xf(x, y, x0, y0);
    xf(x + w, y + h, x1, y1);
    const Surface& s = *cur_;
    int ix0 = static_cast<int>(std::ceil(x0 - 0.5f)), ix1 = static_cast<int>(std::ceil(x1 - 0.5f));
    int iy0 = static_cast<int>(std::ceil(y0 - 0.5f)), iy1 = static_cast<int>(std::ceil(y1 - 0.5f));
    // Keep sub-pixel slivers visible instead of letting them vanish between pixel centres
    if (ix1 <= ix0) ix1 = ix0 + 1;
    if (iy1 <= iy0) iy1 = iy0 + 1;
    ix0 = std::max(0, ix0);
    iy0 = std::max(0, iy0);
    ix1 = std::min(s.w, ix1);
    iy1 = std::min(s.h, iy1);
    if (ix0 >= ix1 || iy0 >= iy1) return;

    Cmd c;
    c.type = Cmd::Rect;
    c.surf = (cur_ == &tv_) ? 0 : 1;
    c.ix0 = ix0; c.iy0 = iy0; c.ix1 = ix1; c.iy1 = iy1;
    c.minY = iy0; c.maxY = iy1;
    c.rgb = rgb;
    c.a = a;
    s_cmds.push_back(c);
}

namespace {
void rasterRect(const RS& s, const Cmd& c, int cy0, int cy1) {
    const int ix0 = c.ix0, ix1 = c.ix1;
    const int iy0 = std::max(c.iy0, cy0), iy1 = std::min(c.iy1, cy1);
    const uint32_t rgb = c.rgb;
    const int a = c.a;
    const int sr = (rgb >> 16) & 0xff, sg = (rgb >> 8) & 0xff, sb = rgb & 0xff;
    const uint32_t solid = (rgb << 8) | 0xffu;
    for (int yy = iy0; yy < iy1; ++yy) {
        uint32_t* row = s.px + static_cast<size_t>(yy) * s.w;
        if (a == 255) {
            for (int xx = ix0; xx < ix1; ++xx) row[xx] = solid;
        } else {
            for (int xx = ix0; xx < ix1; ++xx) row[xx] = blendPixel(row[xx], sr, sg, sb, a, false);
        }
    }
}
} // namespace

void Renderer::strokeRect(float x, float y, float w, float h, float t, uint32_t rgb, float alpha) {
    if (w <= 0.0f || h <= 0.0f || alpha <= 0.0f) return;
    fillRect(x, y, w, t, rgb, alpha);
    fillRect(x, y + h - t, w, t, rgb, alpha);
    fillRect(x, y + t, t, std::max(0.0f, h - 2.0f * t), rgb, alpha);
    fillRect(x + w - t, y + t, t, std::max(0.0f, h - 2.0f * t), rgb, alpha);
}

void Renderer::fillEllipse(float cx, float cy, float rx, float ry, uint32_t rgb, float alpha, int segments) {
    if (rx <= 0.0f || ry <= 0.0f || alpha <= 0.0f || segments < 3) return;
    for (int i = 0; i < segments; ++i) {
        float a0 = (2.0f * PI_F * i) / static_cast<float>(segments);
        float a1 = (2.0f * PI_F * (i + 1)) / static_cast<float>(segments);
        solidTriangle(cx, cy, cx + std::cos(a0) * rx, cy + std::sin(a0) * ry,
                      cx + std::cos(a1) * rx, cy + std::sin(a1) * ry, rgb, alpha);
    }
}

void Renderer::fillCircle(float cx, float cy, float radius, uint32_t rgb, float alpha, int segments) {
    fillEllipse(cx, cy, radius, radius, rgb, alpha, segments);
}

void Renderer::strokeEllipse(float cx, float cy, float rx, float ry, float thickness, uint32_t rgb, float alpha, int segments) {
    if (rx <= 0.0f || ry <= 0.0f || alpha <= 0.0f) return;
    for (int i = 0; i < segments; ++i) {
        float a0 = (2.0f * PI_F * i) / static_cast<float>(segments);
        float a1 = (2.0f * PI_F * (i + 1)) / static_cast<float>(segments);
        drawLine(cx + std::cos(a0) * rx, cy + std::sin(a0) * ry,
                 cx + std::cos(a1) * rx, cy + std::sin(a1) * ry,
                 thickness, rgb, alpha);
    }
}

void Renderer::strokeCircle(float cx, float cy, float radius, float thickness, uint32_t rgb, float alpha, int segments) {
    strokeEllipse(cx, cy, radius, radius, thickness, rgb, alpha, segments);
}

void Renderer::drawLine(float x0, float y0, float x1, float y1, float thickness, uint32_t rgb, float alpha) {
    if (alpha <= 0.0f) return;
    float dx = x1 - x0;
    float dy = y1 - y0;
    float len = std::hypot(dx, dy);
    if (len < 0.001f) return;
    float hw = std::max(thickness, 1.0f) * 0.5f;
    float nx = (-dy / len) * hw;
    float ny = (dx / len) * hw;
    const float xs[4] = { x0 + nx, x1 + nx, x1 - nx, x0 - nx };
    const float ys[4] = { y0 + ny, y1 + ny, y1 - ny, y0 - ny };
    solidQuad(xs, ys, rgb, alpha);
}

void Renderer::fillTriangle(float x0, float y0, float x1, float y1, float x2, float y2, uint32_t rgb, float alpha) {
    solidTriangle(x0, y0, x1, y1, x2, y2, rgb, alpha);
}

void Renderer::drawArc(float cx, float cy, float radius, float startAng, float endAng, float thickness, uint32_t rgb, float alpha, int segments) {
    if (radius <= 0.0f || alpha <= 0.0f || segments <= 0) return;
    for (int i = 0; i < segments; ++i) {
        float t0 = static_cast<float>(i) / static_cast<float>(segments);
        float t1 = static_cast<float>(i + 1) / static_cast<float>(segments);
        float a0 = startAng + (endAng - startAng) * t0;
        float a1 = startAng + (endAng - startAng) * t1;
        drawLine(cx + std::cos(a0) * radius, cy + std::sin(a0) * radius,
                 cx + std::cos(a1) * radius, cy + std::sin(a1) * radius,
                 thickness, rgb, alpha);
    }
}

void Renderer::drawSplash(float x, float y, float w, float h, float alpha) {
    if (alpha <= 0.0f) return;
    texturedQuad(splashTex_, x, y, x + w, y, x, y + h,
                 0.0f, 0.0f, static_cast<float>(Assets::SPLASH_W), static_cast<float>(LOGICAL_H),
                 0.0f, static_cast<float>(Assets::SPLASH_W - 1), 0.0f, static_cast<float>(Assets::SPLASH_H - 1),
                 0xffffff, alpha, BlendMode::Alpha, TintMode::Multiply);
}

void Renderer::drawSprite(
    Assets::TexId id,
    float x,
    float y,
    int frame,
    float scaleX,
    float scaleY,
    float rotationRad,
    uint32_t tintRgb,
    float alpha,
    bool flipX,
    float originX,
    float originY,
    BlendMode blend,
    TintMode tintMode,
    float cropTopFrac
) {
    if (id >= Assets::TexId::COUNT || alpha <= 0.0f || cropTopFrac <= 0.0f) return;
    const auto& sp = Assets::SPRITES[static_cast<int>(id)];
    int fc = sp.frameCount > 0 ? sp.frameCount : 1;
    int f = ((frame % fc) + fc) % fc;

    float fw = static_cast<float>(sp.frameW);
    float fh = static_cast<float>(sp.frameH);
    float w = fw * scaleX;
    float h = fh * scaleY;

    float sx = static_cast<float>(sp.x + f * sp.frameW);
    float sy = static_cast<float>(sp.y);
    float u0 = sx, u1 = sx + fw;
    float v0 = sy, v1 = sy + fh;
    if (flipX) std::swap(u0, u1);

    float lx0 = -originX * w;
    float ly0 = -originY * h;
    float lx1 = lx0 + w;
    float ly1 = ly0 + h;
    if (cropTopFrac < 1.0f) {
        ly1 = ly0 + h * cropTopFrac;
        v1 = v0 + (v1 - v0) * cropTopFrac;
    }
    float p0x, p0y, p1x, p1y, p3x, p3y;
    if (std::fabs(rotationRad) < 0.0001f) {
        p0x = x + lx0; p0y = y + ly0;
        p1x = x + lx1; p1y = y + ly0;
        p3x = x + lx0; p3y = y + ly1;
    } else {
        float c = std::cos(rotationRad);
        float s = std::sin(rotationRad);
        p0x = x + lx0 * c - ly0 * s; p0y = y + lx0 * s + ly0 * c;
        p1x = x + lx1 * c - ly0 * s; p1y = y + lx1 * s + ly0 * c;
        p3x = x + lx0 * c - ly1 * s; p3y = y + lx0 * s + ly1 * c;
    }
    texturedQuad(atlasTex_, p0x, p0y, p1x, p1y, p3x, p3y, u0, v0, u1, v1,
                 sx, sx + fw - 1.0f, sy, sy + fh - 1.0f,                  tintRgb, alpha, blend, tintMode,
                 opaque_[static_cast<size_t>(id) * maxFrames_ + f] != 0);
}

void Renderer::drawSpriteSized(
    Assets::TexId id,
    float x,
    float y,
    float w,
    float h,
    int frame,
    uint32_t tintRgb,
    float alpha,
    float originX,
    float originY
) {
    if (id >= Assets::TexId::COUNT) return;
    const auto& sp = Assets::SPRITES[static_cast<int>(id)];
    drawSprite(id, x, y, frame, w / static_cast<float>(sp.frameW), h / static_cast<float>(sp.frameH),
               0.0f, tintRgb, alpha, false, originX, originY);
}

void Renderer::drawSpriteKey(
    const char* key,
    float x,
    float y,
    int frame,
    float scaleX,
    float scaleY,
    float rotationRad,
    uint32_t tintRgb,
    float alpha,
    bool flipX,
    float originX,
    float originY,
    BlendMode blend,
    TintMode tintMode,
    float cropTopFrac
) {
    Assets::TexId id = Assets::findTexId(key);
    if (id != Assets::TexId::COUNT) {
        drawSprite(id, x, y, frame, scaleX, scaleY, rotationRad, tintRgb, alpha, flipX, originX, originY, blend, tintMode, cropTopFrac);
    } else if (isPocketWatchIconKey(key)) {
        drawPocketWatchIcon(*this, x, y, scaleX, scaleY, alpha, originX, originY);
    }
}

void Renderer::measureText(const std::string& text, float size, float maxWidth, float& outW, float& outH) const {
    auto lines = wrapTextLines(text, size, maxWidth);
    float scale = size / 8.0f;
    float charAdv = 6.0f * scale;
    float lineStep = 10.0f * scale;
    float maxL = 0.0f;
    for (const auto& ln : lines) {
        float lw = static_cast<float>(ln.size()) * charAdv;
        if (lw > maxL) maxL = lw;
    }
    outW = maxL;
    outH = lines.empty() ? 0.0f : (static_cast<float>(lines.size() - 1) * lineStep + 7.0f * scale);
}

void Renderer::drawText(
    float x,
    float y,
    const std::string& text,
    float size,
    uint32_t color,
    float originX,
    float originY,
    float maxWidth,
    float alpha
) {
    if (text.empty() || alpha <= 0.0f) return;
    drawTextLines(x, y, wrapTextLines(text, size, maxWidth), size, color, originX, originY, alpha);
}

void Renderer::drawTextLines(
    float x,
    float y,
    const std::vector<std::string>& lines,
    float size,
    uint32_t color,
    float originX,
    float originY,
    float alpha
) {
    if (lines.empty() || alpha <= 0.0f) return;
    const auto& fsp = Assets::SPRITES[static_cast<int>(Assets::TexId::pixel_font)];
    float scale = size / 8.0f;
    float cellW = 6.0f * scale;
    float cellH = 8.0f * scale;
    float lineStep = 10.0f * scale;

    float maxL = 0.0f;
    for (const auto& ln : lines) {
        float lw = static_cast<float>(ln.size()) * cellW;
        if (lw > maxL) maxL = lw;
    }
    float totalH = static_cast<float>(lines.size() - 1) * lineStep + 7.0f * scale;

    float baseX = std::round(x) - originX * maxL;
    float baseY = std::round(y) - originY * totalH;


    for (size_t li = 0; li < lines.size(); ++li) {
        const auto& ln = lines[li];
        if (ln.empty()) continue;
        float lw = static_cast<float>(ln.size()) * cellW;
        float lx = baseX + ((originX == 0.5f) ? (maxL - lw) * 0.5f : (originX == 1.0f ? (maxL - lw) : 0.0f));
        float ly = baseY + static_cast<float>(li) * lineStep;

        for (size_t ci = 0; ci < ln.size(); ++ci) {
            if (ln[ci] == ' ') continue;
            int idx = glyphIndex(ln[ci]);
            int col = idx % 16;
            int row = idx / 16;
            float sx = static_cast<float>(fsp.x + col * 6);
            float sy = static_cast<float>(fsp.y + row * 8);
            float px = lx + static_cast<float>(ci) * cellW;
            texturedQuad(atlasTex_, px, ly, px + cellW, ly, px, ly + cellH,
                         sx, sy, sx + 6.0f, sy + 8.0f, sx, sx + 5.0f, sy, sy + 7.0f,
                         color, alpha, BlendMode::Alpha, TintMode::Fill);
        }
    }
}

void Renderer::drawOutlinedText(
    float x,
    float y,
    const std::string& text,
    float size,
    uint32_t color,
    uint32_t borderColor,
    float originX,
    float originY,
    float maxWidth,
    float alpha
) {
    float bw = std::max(1.0f, std::round(size / 8.0f));
    static const int offs[8][2] = { {-1,-1},{0,-1},{1,-1},{-1,0},{1,0},{-1,1},{0,1},{1,1} };
    if (text.empty() || alpha <= 0.0f) return;
    const auto lines = wrapTextLines(text, size, maxWidth);
    for (const auto& o : offs) {
        drawTextLines(x + o[0] * bw, y + o[1] * bw, lines, size, borderColor, originX, originY, alpha);
    }
    drawTextLines(x, y, lines, size, color, originX, originY, alpha);
}
