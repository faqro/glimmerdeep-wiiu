#pragma once
#include "core/gc_adapter.hpp"
#include "core/types.hpp"
#include <cstdint>
#include <vector>

enum class NavDir : uint8_t { None = 0, Up, Down, Left, Right };

enum class GameAction : uint8_t {
    Attack = 0,
    Secondary,
    Dodge,
    Interact,
    Drop,
    PrevSlot,
    NextSlot,
    Map,
    Pause
};

struct PlayerInputSample {
    float moveX = 0.0f;
    float moveY = 0.0f;
    float aimX = 0.0f;
    float aimY = 0.0f;
    bool aimActive = false;

    bool attackDown = false;
    bool attackHeld = false;
    bool secondaryDown = false;
    bool dodgeDown = false;
    bool interactDown = false;
    bool dropDown = false;
    bool prevSlotDown = false;
    bool nextSlotDown = false;
    bool mapDown = false;
    bool pauseDown = false;
};

struct MenuInputState {
    NavDir nav = NavDir::None;
    bool select = false;
    bool back = false;
    bool prevTab = false;
    bool nextTab = false;
    bool openChat = false;
};

// GamePad touch screen, in the GamePad's logical 427x240 space (see Renderer::GAMEPAD_W/H)
struct TouchState {
    bool held = false;
    bool pressed = false; // finger went down this frame
    bool released = false;
    float x = 0.0f;
    float y = 0.0f;
};

class InputManager {
public:
    void init();
    void shutdown();
    void poll(float deltaMs);

    const MenuInputState& menu() const { return menu_; }
    const TouchState& touch() const { return touch_; }

    // Active scheme for solo/online co-op (auto-detected or overridden by settings)
    WiiControlScheme activeScheme() const { return activeScheme_; }
    int activeDeviceChannel() const { return activeChannel_; }

    PlayerInputSample samplePlayer(WiiControlScheme scheme, int channel) const;
    PlayerInputSample sampleSoloPlayer() const;

    // For Local Co-op party menu: detect any controller pressing a join button not already claimed
    struct JoinCandidate {
        bool found = false;
        WiiControlScheme scheme = WiiControlScheme::ClassicController;
        int channel = 0;
    };
    JoinCandidate pollJoinCandidate(const std::vector<std::pair<WiiControlScheme, int>>& usedDevices) const;

    // Horizontal nav for local co-op card skin cycling
    int pollChannelHorizontalNav(WiiControlScheme scheme, int channel) const;
    bool pollChannelSwitchScheme(WiiControlScheme scheme, int channel) const;
    bool pollChannelStart(WiiControlScheme scheme, int channel) const;

    bool isClassicConnected(int ch) const;
    bool isGameCubeConnected(int ch) const;
    bool isGamePadConnected() const { return drc_.present; }

    // Control icon texture key for a given scheme + action
    static const char* iconForAction(WiiControlScheme scheme, GameAction act);
    static const char* actionText(WiiControlScheme scheme, GameAction act);
    static const char* schemeLabel(WiiControlScheme scheme);

    uint32_t rawJitter() const;

private:
    // Classic Controller, Wii U Pro Controller and GamePad all report the same button layout (WPAD_CLASSIC_BUTTON_* bits)
    struct Pad {
        bool present = false;
        uint32_t held = 0;
        uint32_t down = 0;
        float lx = 0.0f, ly = 0.0f; // left stick, y down positive
        float rx = 0.0f, ry = 0.0f;
    };
    struct GcPad {
        bool present = false;
        uint16_t held = 0;
        uint16_t down = 0;
        float lx = 0.0f, ly = 0.0f;
        float rx = 0.0f, ry = 0.0f;
        bool l = false, r = false, prevL = false, prevR = false;
    };

    const Pad* padFor(WiiControlScheme scheme, int channel) const;
    void pollKpad(int ch);
    void pollGamepad();
    void pollGc(int port);

    MenuInputState menu_;
    TouchState touch_;
    WiiControlScheme activeScheme_ = WiiControlScheme::GamePad;
    int activeChannel_ = 0;

    Pad kpad_[4];
    Pad drc_;
    GcPad gc_[4];

    NavDir lastNav_ = NavDir::None;
    float navRepeatMs_ = 0.0f;

    // Horizontal nav edge tracking per device (0..3 KPAD, 4..7 GC, 8 GamePad)
    mutable int lastHNav_[9] = {};
};

extern InputManager g_input;
extern std::vector<LocalPlayerConfig> g_localCoopPlayers;
extern bool g_localCoopActive;
