#include "core/audio.hpp"
#include "core/input.hpp"
#include "core/save.hpp"
#include "gfx/renderer.hpp"
#include "net/net.hpp"
#include "scenes/scene_manager.hpp"
#include "wiistero/wiistero.hpp"
#include <coreinit/debug.h>
#include <coreinit/thread.h>
#include <coreinit/time.h>
#include <cstdlib>
#include <whb/proc.h>

namespace {
constexpr float FRAME_MS = 1000.0f / 60.0f;
}

int main() {
    WHBProcInit();

    g_save.init();
    g_gfx.init();
    g_input.init();
    g_audio.init();

    OSTime t0 = OSGetSystemTime();
    std::srand(static_cast<unsigned int>(t0 ^ (t0 >> 32)));
    {
        uint32_t seedEnt[2] = { static_cast<uint32_t>(t0), static_cast<uint32_t>(t0 >> 32) };
        wiistero::addEntropy(reinterpret_cast<const uint8_t*>(seedEnt), sizeof(seedEnt));
    }

    g_scenes.goMenu();

    OSTime lastTick = OSGetSystemTime();
    while (WHBProcIsRunning() && !g_scenes.wantsExit()) {
        OSTime now = OSGetSystemTime();
        float deltaMs = static_cast<float>(OSTicksToMicroseconds(now - lastTick)) / 1000.0f;
        lastTick = now;
        if (deltaMs < 1.0f) deltaMs = FRAME_MS;
        if (deltaMs > 33.4f) deltaMs = 33.4f; // keeps per-frame movement small enough for wall collision

        g_input.poll(deltaMs);

        // Feed controller + timer jitter into Wiistero CSPRNG
        uint32_t jitter[2] = { static_cast<uint32_t>(now), g_input.rawJitter() };
        wiistero::addEntropy(reinterpret_cast<const uint8_t*>(jitter), sizeof(jitter));

        g_scenes.updateAndRender(deltaMs);

        // OSScreen flips do not wait for the vertical sync, so cap the frame rate here
        float spentMs = static_cast<float>(OSTicksToMicroseconds(OSGetSystemTime() - now)) / 1000.0f;
        if (spentMs < FRAME_MS - 1.0f) OSSleepTicks(OSMicrosecondsToTicks(static_cast<int64_t>((FRAME_MS - 1.0f - spentMs) * 1000.0f)));
    }

    g_net.shutdown();
    g_audio.shutdown();
    g_gfx.shutdown();
    g_input.shutdown();
    WHBProcShutdown();
    return 0;
}
