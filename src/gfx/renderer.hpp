#pragma once
#include "assets_meta.hpp"
#include <cstdint>
#include <string>
#include <vector>

enum class BlendMode : uint8_t { Alpha = 0, Additive };
enum class TintMode : uint8_t { Multiply = 0, Fill };
enum class RenderTarget : uint8_t { Tv = 0, Gamepad };

// Software renderer: scenes draw in a logical pixel space (the TV is 360x270 or 480x270, the GamePad 427x240) and the
// result is scaled with nearest-neighbour to the Wii U's 1280x720 TV and 854x480 GamePad OSScreen framebuffers.
class Renderer {
public:
    static constexpr int GAMEPAD_W = 427;
    static constexpr int GAMEPAD_H = 240;

    void init();
    void shutdown();

    // ProcUI foreground hand-over: the OSScreen buffers live in MEM1 and are only valid while in the foreground
    void acquireScreens();
    void releaseScreens();

    int viewWidth() const { return viewW_; }
    int viewHeight() const { return 270; }
    bool isWidescreen() const { return viewW_ == 480; }
    float menuOffsetX() const { return static_cast<float>(viewW_ - 360) * 0.5f; }

    // beginFrame clears the TV; beginGamepadFrame clears the GamePad and selects it as the draw target until the next call.
    void beginFrame(uint32_t clearColor = 0x0b0917);
    void beginGamepadFrame(uint32_t clearColor = 0x0b0917);
    void endFrame();
    bool gamepadDrawn() const { return gamepadDrawn_; }

    // Switch between screen space and world space (camera centered at camX, camY with zoom)
    void setScreenSpace();
    void setWorldSpace(float camX, float camY, float zoom);

    // Primitives
    void fillRect(float x, float y, float w, float h, uint32_t rgb, float alpha = 1.0f);
    void strokeRect(float x, float y, float w, float h, float thickness, uint32_t rgb, float alpha = 1.0f);
    void fillCircle(float cx, float cy, float radius, uint32_t rgb, float alpha = 1.0f, int segments = 20);
    void strokeCircle(float cx, float cy, float radius, float thickness, uint32_t rgb, float alpha = 1.0f, int segments = 24);
    void fillEllipse(float cx, float cy, float rx, float ry, uint32_t rgb, float alpha = 1.0f, int segments = 20);
    void strokeEllipse(float cx, float cy, float rx, float ry, float thickness, uint32_t rgb, float alpha = 1.0f, int segments = 20);
    void drawLine(float x0, float y0, float x1, float y1, float thickness, uint32_t rgb, float alpha = 1.0f);
    void fillTriangle(float x0, float y0, float x1, float y1, float x2, float y2, uint32_t rgb, float alpha = 1.0f);
    void drawArc(float cx, float cy, float radius, float startAng, float endAng, float thickness, uint32_t rgb, float alpha = 1.0f, int segments = 16);

    // Sprites & Splash
    void drawSplash(float x, float y, float w, float h, float alpha = 1.0f);

    void drawSprite(
        Assets::TexId id,
        float x,
        float y,
        int frame = 0,
        float scaleX = 1.0f,
        float scaleY = 1.0f,
        float rotationRad = 0.0f,
        uint32_t tintRgb = 0xffffff,
        float alpha = 1.0f,
        bool flipX = false,
        float originX = 0.5f,
        float originY = 0.5f,
        BlendMode blend = BlendMode::Alpha,
        TintMode tintMode = TintMode::Multiply,
        float cropTopFrac = 1.0f // draw only the top fraction of the frame (0..1)
    );

    void drawSpriteSized(
        Assets::TexId id,
        float x,
        float y,
        float w,
        float h,
        int frame = 0,
        uint32_t tintRgb = 0xffffff,
        float alpha = 1.0f,
        float originX = 0.5f,
        float originY = 0.5f
    );

    void drawSpriteKey(
        const char* key,
        float x,
        float y,
        int frame = 0,
        float scaleX = 1.0f,
        float scaleY = 1.0f,
        float rotationRad = 0.0f,
        uint32_t tintRgb = 0xffffff,
        float alpha = 1.0f,
        bool flipX = false,
        float originX = 0.5f,
        float originY = 0.5f,
        BlendMode blend = BlendMode::Alpha,
        TintMode tintMode = TintMode::Multiply,
        float cropTopFrac = 1.0f
    );

    // Pixel Font (matches Phaser PixelFont.ts)
    void drawText(
        float x,
        float y,
        const std::string& text,
        float size = 8.0f,
        uint32_t color = 0xffffff,
        float originX = 0.0f,
        float originY = 0.0f,
        float maxWidth = 0.0f,
        float alpha = 1.0f
    );

    void drawOutlinedText(
        float x,
        float y,
        const std::string& text,
        float size = 8.0f,
        uint32_t color = 0xffffff,
        uint32_t borderColor = 0x000000,
        float originX = 0.0f,
        float originY = 0.0f,
        float maxWidth = 0.0f,
        float alpha = 1.0f
    );

    void measureText(const std::string& text, float size, float maxWidth, float& outW, float& outH) const;

private:
    void drawTextLines(float x, float y, const std::vector<std::string>& lines, float size, uint32_t color,
                       float originX, float originY, float alpha);

    struct Surface {
        uint32_t* px = nullptr;
        int w = 0;
        int h = 0;
    };
    struct Texture {
        const uint32_t* px = nullptr;
        int w = 0;
        int h = 0;
    };


    void solidTriangle(float x0, float y0, float x1, float y1, float x2, float y2, uint32_t rgb, float alpha);
    void solidQuad(const float* xs, const float* ys, uint32_t rgb, float alpha);
    // Draws the parallelogram p0 (top-left), p1 (top-right), p3 (bottom-left) sampling texels [tu0,tu1] x [tv0,tv1] (texel units, tu0 > tu1 flips)
    void texturedQuad(const Texture& tex, float p0x, float p0y, float p1x, float p1y, float p3x, float p3y,
                      float tu0, float tv0, float tu1, float tv1, float clampU0, float clampU1, float clampV0, float clampV1,
                      uint32_t tintRgb, float alpha, BlendMode blend, TintMode tintMode, bool opaqueTex = false);
    void xf(float x, float y, float& ox, float& oy) const {
        ox = x * xfScale_ + xfX_;
        oy = y * xfScale_ + xfY_;
    }

    int viewW_ = 480;
    RenderTarget target_ = RenderTarget::Tv;
    bool gamepadDrawn_ = false;
    bool hasForeground_ = false;

    Surface tv_;
    Surface drc_;
    Surface* cur_ = nullptr;
    float xfScale_ = 1.0f;
    float xfX_ = 0.0f;
    float xfY_ = 0.0f;

    uint32_t* atlas_ = nullptr;
    std::vector<uint8_t> opaque_;
    int maxFrames_ = 1;
    uint32_t* splash_ = nullptr;
    Texture atlasTex_;
    Texture splashTex_;

    void* osTv_ = nullptr;
    void* osDrc_ = nullptr;
    uint32_t osTvSize_ = 0;
    uint32_t osDrcSize_ = 0;
};

extern Renderer g_gfx;
