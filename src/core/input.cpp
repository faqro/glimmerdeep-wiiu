#include "core/input.hpp"
#include "core/save.hpp"
#include "gfx/renderer.hpp"
#include <algorithm>
#include <cmath>
#include <padscore/kpad.h>
#include <padscore/wpad.h>
#include <vpad/input.h>

InputManager g_input;
std::vector<LocalPlayerConfig> g_localCoopPlayers;
bool g_localCoopActive = false;

namespace {

constexpr float STICK_DEADZONE = 0.22f;
constexpr float AIM_DEADZONE = 0.25f;
constexpr float NAV_THRESHOLD = 0.55f;

constexpr uint32_t B_UP = WPAD_CLASSIC_BUTTON_UP;
constexpr uint32_t B_DOWN = WPAD_CLASSIC_BUTTON_DOWN;
constexpr uint32_t B_LEFT = WPAD_CLASSIC_BUTTON_LEFT;
constexpr uint32_t B_RIGHT = WPAD_CLASSIC_BUTTON_RIGHT;
constexpr uint32_t B_A = WPAD_CLASSIC_BUTTON_A;
constexpr uint32_t B_B = WPAD_CLASSIC_BUTTON_B;
constexpr uint32_t B_X = WPAD_CLASSIC_BUTTON_X;
constexpr uint32_t B_Y = WPAD_CLASSIC_BUTTON_Y;
constexpr uint32_t B_L = WPAD_CLASSIC_BUTTON_L;
constexpr uint32_t B_R = WPAD_CLASSIC_BUTTON_R;
constexpr uint32_t B_ZL = WPAD_CLASSIC_BUTTON_ZL;
constexpr uint32_t B_ZR = WPAD_CLASSIC_BUTTON_ZR;
constexpr uint32_t B_PLUS = WPAD_CLASSIC_BUTTON_PLUS;
constexpr uint32_t B_MINUS = WPAD_CLASSIC_BUTTON_MINUS;

// Radial dead zone; (x, y) in, y already pointing down.
void applyDeadzone(float x, float y, float deadzone, float& outX, float& outY) {
    float mag = std::hypot(x, y);
    if (mag < deadzone) {
        outX = 0.0f;
        outY = 0.0f;
        return;
    }
    if (mag > 1.0f) {
        x /= mag;
        y /= mag;
    }
    outX = x;
    outY = y;
}

uint32_t mapVpadButtons(uint32_t v) {
    uint32_t b = 0;
    if (v & VPAD_BUTTON_UP) b |= B_UP;
    if (v & VPAD_BUTTON_DOWN) b |= B_DOWN;
    if (v & VPAD_BUTTON_LEFT) b |= B_LEFT;
    if (v & VPAD_BUTTON_RIGHT) b |= B_RIGHT;
    if (v & VPAD_BUTTON_A) b |= B_A;
    if (v & VPAD_BUTTON_B) b |= B_B;
    if (v & VPAD_BUTTON_X) b |= B_X;
    if (v & VPAD_BUTTON_Y) b |= B_Y;
    if (v & VPAD_BUTTON_L) b |= B_L;
    if (v & VPAD_BUTTON_R) b |= B_R;
    if (v & VPAD_BUTTON_ZL) b |= B_ZL;
    if (v & VPAD_BUTTON_ZR) b |= B_ZR;
    if (v & VPAD_BUTTON_PLUS) b |= B_PLUS;
    if (v & VPAD_BUTTON_MINUS) b |= B_MINUS;
    return b;
}

NavDir navFromPad(uint32_t held, float lx, float ly) {
    if (held & B_UP) return NavDir::Up;
    if (held & B_DOWN) return NavDir::Down;
    if (held & B_LEFT) return NavDir::Left;
    if (held & B_RIGHT) return NavDir::Right;
    float cx = 0.0f, cy = 0.0f;
    applyDeadzone(lx, ly, NAV_THRESHOLD, cx, cy);
    if (cy < -NAV_THRESHOLD) return NavDir::Up;
    if (cy > NAV_THRESHOLD) return NavDir::Down;
    if (cx < -NAV_THRESHOLD) return NavDir::Left;
    if (cx > NAV_THRESHOLD) return NavDir::Right;
    return NavDir::None;
}

NavDir navFromGc(uint16_t held, float lx, float ly) {
    if (held & GcAdapter::Up) return NavDir::Up;
    if (held & GcAdapter::Down) return NavDir::Down;
    if (held & GcAdapter::Left) return NavDir::Left;
    if (held & GcAdapter::Right) return NavDir::Right;
    float cx = 0.0f, cy = 0.0f;
    applyDeadzone(lx, ly, NAV_THRESHOLD, cx, cy);
    if (cy < -NAV_THRESHOLD) return NavDir::Up;
    if (cy > NAV_THRESHOLD) return NavDir::Down;
    if (cx < -NAV_THRESHOLD) return NavDir::Left;
    if (cx > NAV_THRESHOLD) return NavDir::Right;
    return NavDir::None;
}

} // namespace

void InputManager::init() {
    KPADInit();
    WPADEnableURCC(true); // Wii U Pro Controllers
    VPADInit();
    GcAdapter::init();
}

void InputManager::shutdown() {
    GcAdapter::shutdown();
    KPADShutdown();
    VPADShutdown();
}

bool InputManager::isClassicConnected(int ch) const {
    return ch >= 0 && ch < 4 && kpad_[ch].present;
}

bool InputManager::isGameCubeConnected(int ch) const {
    return ch >= 0 && ch < 4 && gc_[ch].present;
}

uint32_t InputManager::rawJitter() const {
    uint32_t j = 0;
    for (int i = 0; i < 4; ++i) {
        j ^= kpad_[i].held << i;
        j ^= static_cast<uint32_t>(kpad_[i].lx * 1000.0f);
        j ^= static_cast<uint32_t>(gc_[i].held) << 16;
    }
    j ^= drc_.held;
    j ^= static_cast<uint32_t>(drc_.lx * 1000.0f) << 8;
    j ^= static_cast<uint32_t>(touch_.x * 100.0f) ^ static_cast<uint32_t>(touch_.y * 100.0f) << 12;
    return j;
}

void InputManager::pollKpad(int ch) {
    Pad& p = kpad_[ch];
    p.down = 0;
    KPADStatus st[8];
    KPADError err = KPAD_ERROR_OK;
    int32_t n = KPADReadEx(static_cast<KPADChan>(ch), st, 8, &err);
    if (err == KPAD_ERROR_INVALID_CONTROLLER || err == KPAD_ERROR_UNINITIALIZED) {
        p = Pad{};
        return;
    }
    if (n <= 0) return;

    const uint8_t ext = st[0].extensionType;
    const bool classic = (ext == WPAD_EXT_CLASSIC || ext == WPAD_EXT_MPLUS_CLASSIC);
    const bool pro = (ext == WPAD_EXT_PRO_CONTROLLER);
    if (!classic && !pro) {
        // Plain Wii Remotes / Nunchuks are not supported
        p = Pad{};
        return;
    }
    for (int i = 0; i < n; ++i) p.down |= pro ? st[i].pro.trigger : st[i].classic.trigger;
    p.present = true;
    p.held = pro ? st[0].pro.hold : st[0].classic.hold;
    const KPADVec2D ls = pro ? st[0].pro.leftStick : st[0].classic.leftStick;
    const KPADVec2D rs = pro ? st[0].pro.rightStick : st[0].classic.rightStick;
    p.lx = ls.x;
    p.ly = -ls.y;
    p.rx = rs.x;
    p.ry = -rs.y;
}

void InputManager::pollGamepad() {
    Pad& p = drc_;
    p.down = 0;
    touch_.pressed = false;
    touch_.released = false;

    VPADStatus st[8];
    VPADReadError err = VPAD_READ_SUCCESS;
    int32_t n = VPADRead(VPAD_CHAN_0, st, 8, &err);
    if (err == VPAD_READ_INVALID_CONTROLLER || err == VPAD_READ_UNINITIALIZED) {
        p = Pad{};
        touch_ = TouchState{};
        return;
    }
    if (n <= 0 || err != VPAD_READ_SUCCESS) return;

    p.present = true;
    for (int i = 0; i < n; ++i) p.down |= mapVpadButtons(st[i].trigger);
    p.held = mapVpadButtons(st[0].hold);
    p.lx = st[0].leftStick.x;
    p.ly = -st[0].leftStick.y;
    p.rx = st[0].rightStick.x;
    p.ry = -st[0].rightStick.y;

    bool wasHeld = touch_.held;
    bool touched = false;
    if (st[0].tpNormal.touched) {
        VPADTouchData cal;
        VPADGetTPCalibratedPointEx(VPAD_CHAN_0, VPAD_TP_854X480, &cal, &st[0].tpNormal);
        if (cal.touched) {
            touched = true;
            touch_.x = static_cast<float>(cal.x) * 0.5f;
            touch_.y = static_cast<float>(cal.y) * 0.5f;
        }
    }
    touch_.held = touched;
    touch_.pressed = touched && !wasHeld;
    touch_.released = !touched && wasHeld;
}

void InputManager::pollGc(int port) {
    GcPad& g = gc_[port];
    GcAdapter::PortState s = GcAdapter::read(port);
    g.prevL = g.l;
    g.prevR = g.r;
    uint16_t prevHeld = g.held;
    g.present = s.connected;
    if (!s.connected) {
        g = GcPad{};
        return;
    }
    g.held = s.buttons;
    g.down = static_cast<uint16_t>(g.held & ~prevHeld);
    g.lx = static_cast<float>(s.stickX) / 90.0f;
    g.ly = -static_cast<float>(s.stickY) / 90.0f;
    g.rx = static_cast<float>(s.cStickX) / 90.0f;
    g.ry = -static_cast<float>(s.cStickY) / 90.0f;
    g.l = (s.buttons & GcAdapter::L) || s.triggerL > 128;
    g.r = (s.buttons & GcAdapter::R) || s.triggerR > 128;
}

const InputManager::Pad* InputManager::padFor(WiiControlScheme scheme, int channel) const {
    if (scheme == WiiControlScheme::GamePad) return &drc_;
    if (scheme == WiiControlScheme::ClassicController && channel >= 0 && channel < 4) return &kpad_[channel];
    return nullptr;
}

void InputManager::poll(float deltaMs) {
    for (int ch = 0; ch < 4; ++ch) {
        pollKpad(ch);
        pollGc(ch);
    }
    pollGamepad();

    // Auto-detect active solo scheme based on recent input (or user preference)
    int pref = g_save.settings().preferredScheme;
    if (pref == 1) { activeScheme_ = WiiControlScheme::ClassicController; if (activeChannel_ > 3) activeChannel_ = 0; }
    else if (pref == 2) { activeScheme_ = WiiControlScheme::GameCube; if (activeChannel_ > 3) activeChannel_ = 0; }
    else if (pref == 3) { activeScheme_ = WiiControlScheme::GamePad; activeChannel_ = 0; }
    if (pref == 0 || pref == 1 || pref == 2) {
        for (int ch = 0; ch < 4; ++ch) {
            if (pref != 2 && kpad_[ch].present && (kpad_[ch].down || std::hypot(kpad_[ch].lx, kpad_[ch].ly) > 0.5f)) {
                activeChannel_ = ch;
                activeScheme_ = WiiControlScheme::ClassicController;
            }
            if (pref != 1 && gc_[ch].present && (gc_[ch].down || std::hypot(gc_[ch].lx, gc_[ch].ly) > 0.5f)) {
                activeChannel_ = ch;
                activeScheme_ = WiiControlScheme::GameCube;
            }
        }
        if (pref == 0 && drc_.present && (drc_.down || std::hypot(drc_.lx, drc_.ly) > 0.5f)) {
            activeChannel_ = 0;
            activeScheme_ = WiiControlScheme::GamePad;
        }
    }

    // Menu navigation & buttons across all connected controllers
    menu_ = MenuInputState{};
    NavDir rawNav = NavDir::None;
    auto scanPad = [&](const Pad& p) {
        if (!p.present) return;
        if (rawNav == NavDir::None) rawNav = navFromPad(p.held, p.lx, p.ly);
        if (p.down & B_A) menu_.select = true;
        if (p.down & B_B) menu_.back = true;
        if (p.down & (B_L | B_MINUS)) menu_.prevTab = true;
        if (p.down & (B_R | B_PLUS)) menu_.nextTab = true;
        if (p.down & B_X) menu_.openChat = true;
    };
    for (int ch = 0; ch < 4; ++ch) scanPad(kpad_[ch]);
    scanPad(drc_);
    for (int ch = 0; ch < 4; ++ch) {
        const GcPad& g = gc_[ch];
        if (!g.present) continue;
        if (rawNav == NavDir::None) rawNav = navFromGc(g.held, g.lx, g.ly);
        if (g.down & GcAdapter::A) menu_.select = true;
        if (g.down & GcAdapter::B) menu_.back = true;
        if (g.l && !g.prevL) menu_.prevTab = true;
        if (g.r && !g.prevR) menu_.nextTab = true;
        if (g.down & GcAdapter::Y) menu_.openChat = true;
    }

    if (rawNav != NavDir::None) {
        if (rawNav != lastNav_) {
            lastNav_ = rawNav;
            navRepeatMs_ = 280.0f;
            menu_.nav = rawNav;
        } else {
            navRepeatMs_ -= deltaMs;
            if (navRepeatMs_ <= 0.0f) {
                navRepeatMs_ = 130.0f;
                menu_.nav = rawNav;
            }
        }
    } else {
        lastNav_ = NavDir::None;
        navRepeatMs_ = 0.0f;
    }
}

PlayerInputSample InputManager::samplePlayer(WiiControlScheme scheme, int channel) const {
    PlayerInputSample s;

    if (scheme == WiiControlScheme::ClassicController || scheme == WiiControlScheme::GamePad) {
        const Pad* p = padFor(scheme, channel);
        if (!p || !p->present) return s;

        applyDeadzone(p->lx, p->ly, STICK_DEADZONE, s.moveX, s.moveY);
        applyDeadzone(p->rx, p->ry, AIM_DEADZONE, s.aimX, s.aimY);
        s.aimActive = (std::hypot(s.aimX, s.aimY) > 0.0f);
        // D-pad movement fallback if left stick is neutral (matches InputSystem.ts)
        if (s.moveX == 0.0f && s.moveY == 0.0f) {
            if (p->held & B_LEFT)  s.moveX -= 1.0f;
            if (p->held & B_RIGHT) s.moveX += 1.0f;
            if (p->held & B_UP)    s.moveY -= 1.0f;
            if (p->held & B_DOWN)  s.moveY += 1.0f;
            float mm = std::hypot(s.moveX, s.moveY);
            if (mm > 1.0f) { s.moveX /= mm; s.moveY /= mm; }
        }

        // Identical to Phaser twin_stick: RT=ZR / alt X=Y attack, LT=ZL secondary, A=B interact, B=A dodge, Y=X drop, LB=L prev, RB=R next, BACK=- map, START=+ pause
        s.attackDown    = (p->down & (B_ZR | B_Y)) != 0;
        s.attackHeld    = (p->held & (B_ZR | B_Y)) != 0;
        s.secondaryDown = (p->down & B_ZL) != 0;
        s.interactDown  = (p->down & B_B) != 0;
        s.dodgeDown     = (p->down & B_A) != 0;
        s.dropDown      = (p->down & B_X) != 0;
        s.prevSlotDown  = (p->down & B_L) != 0;
        s.nextSlotDown  = (p->down & B_R) != 0;
        s.mapDown       = (p->down & B_MINUS) != 0;
        s.pauseDown     = (p->down & B_PLUS) != 0;
        return s;
    }

    // GameCube Controller (through the USB adapter)
    if (channel < 0 || channel >= 4 || !gc_[channel].present) return s;
    const GcPad& g = gc_[channel];
    applyDeadzone(g.lx, g.ly, STICK_DEADZONE, s.moveX, s.moveY);
    if (s.moveX == 0.0f && s.moveY == 0.0f) {
        if (g.held & GcAdapter::Left)  s.moveX -= 1.0f;
        if (g.held & GcAdapter::Right) s.moveX += 1.0f;
        if (g.held & GcAdapter::Up)    s.moveY -= 1.0f;
        if (g.held & GcAdapter::Down)  s.moveY += 1.0f;
        float mm = std::hypot(s.moveX, s.moveY);
        if (mm > 1.0f) { s.moveX /= mm; s.moveY /= mm; }
    }
    applyDeadzone(g.rx, g.ry, AIM_DEADZONE, s.aimX, s.aimY);
    s.aimActive = (std::hypot(s.aimX, s.aimY) > 0.0f);

    // Twin-stick, attack=A, interact=B, dodge=Z, drop=X, map=Y, start=pause, L/R=scroll inventory
    s.attackDown   = (g.down & GcAdapter::A) != 0;
    s.attackHeld   = (g.held & GcAdapter::A) != 0;
    s.interactDown = (g.down & GcAdapter::B) != 0;
    s.dodgeDown    = (g.down & GcAdapter::Z) != 0;
    s.dropDown     = (g.down & GcAdapter::X) != 0;
    s.mapDown      = (g.down & GcAdapter::Y) != 0;
    s.pauseDown    = (g.down & GcAdapter::Start) != 0;
    s.prevSlotDown = g.l && !g.prevL;
    s.nextSlotDown = g.r && !g.prevR;
    return s;
}

PlayerInputSample InputManager::sampleSoloPlayer() const {
    return samplePlayer(activeScheme_, activeChannel_);
}

InputManager::JoinCandidate InputManager::pollJoinCandidate(const std::vector<std::pair<WiiControlScheme, int>>& usedDevices) const {
    auto isUsed = [&](WiiControlScheme sc, int ch) {
        for (const auto& u : usedDevices) {
            if (u.first != sc) continue;
            if (sc == WiiControlScheme::GamePad || u.second == ch) return true;
        }
        return false;
    };

    for (int ch = 0; ch < 4; ++ch) {
        if (kpad_[ch].present && kpad_[ch].down && !isUsed(WiiControlScheme::ClassicController, ch)) {
            return { true, WiiControlScheme::ClassicController, ch };
        }
        if (gc_[ch].present && gc_[ch].down && !isUsed(WiiControlScheme::GameCube, ch)) {
            return { true, WiiControlScheme::GameCube, ch };
        }
    }
    if (drc_.present && drc_.down && !isUsed(WiiControlScheme::GamePad, 0)) {
        return { true, WiiControlScheme::GamePad, 0 };
    }
    return {};
}

int InputManager::pollChannelHorizontalNav(WiiControlScheme scheme, int channel) const {
    int dir = 0;
    int idx = 0;
    if (scheme == WiiControlScheme::GameCube) {
        if (channel < 0 || channel >= 4) return 0;
        const GcPad& g = gc_[channel];
        NavDir n = g.present ? navFromGc(g.held, g.lx, g.ly) : NavDir::None;
        dir = (n == NavDir::Left) ? -1 : (n == NavDir::Right ? 1 : 0);
        idx = 4 + channel;
    } else {
        const Pad* p = padFor(scheme, channel);
        if (!p) return 0;
        NavDir n = p->present ? navFromPad(p->held, p->lx, p->ly) : NavDir::None;
        dir = (n == NavDir::Left) ? -1 : (n == NavDir::Right ? 1 : 0);
        idx = (scheme == WiiControlScheme::GamePad) ? 8 : channel;
    }
    int prev = lastHNav_[idx];
    lastHNav_[idx] = dir;
    return (dir != 0 && prev == 0) ? dir : 0;
}

bool InputManager::pollChannelSwitchScheme(WiiControlScheme scheme, int channel) const {
    if (scheme == WiiControlScheme::GameCube) {
        return channel >= 0 && channel < 4 && (gc_[channel].down & (GcAdapter::X | GcAdapter::Y)) != 0;
    }
    const Pad* p = padFor(scheme, channel);
    return p && p->present && (p->down & (B_X | B_Y)) != 0;
}

bool InputManager::pollChannelStart(WiiControlScheme scheme, int channel) const {
    if (scheme == WiiControlScheme::GameCube) {
        return channel >= 0 && channel < 4 && (gc_[channel].down & GcAdapter::Start) != 0;
    }
    const Pad* p = padFor(scheme, channel);
    return p && p->present && (p->down & B_PLUS) != 0;
}

const char* InputManager::iconForAction(WiiControlScheme scheme, GameAction act) {
    if (scheme == WiiControlScheme::ClassicController || scheme == WiiControlScheme::GamePad) {
        switch (act) {
            case GameAction::Attack:    return "cc_zr";
            case GameAction::Secondary: return "cc_zl";
            case GameAction::Dodge:     return "cc_a";
            case GameAction::Interact:  return "cc_b";
            case GameAction::Drop:      return "cc_x";
            case GameAction::PrevSlot:  return "cc_l";
            case GameAction::NextSlot:  return "cc_r";
            case GameAction::Map:       return "cc_minus";
            case GameAction::Pause:     return "cc_plus";
        }
    } else {
        switch (act) {
            case GameAction::Attack:    return "gc_a";
            case GameAction::Secondary: return "gc_z";
            case GameAction::Dodge:     return "gc_z";
            case GameAction::Interact:  return "gc_b";
            case GameAction::Drop:      return "gc_x";
            case GameAction::PrevSlot:  return "gc_l";
            case GameAction::NextSlot:  return "gc_r";
            case GameAction::Map:       return "gc_y";
            case GameAction::Pause:     return "gc_start";
        }
    }
    return "cc_a";
}

const char* InputManager::actionText(WiiControlScheme scheme, GameAction act) {
    if (scheme == WiiControlScheme::ClassicController || scheme == WiiControlScheme::GamePad) {
        switch (act) {
            case GameAction::Attack:    return "ZR";
            case GameAction::Secondary: return "ZL";
            case GameAction::Dodge:     return "A";
            case GameAction::Interact:  return "B";
            case GameAction::Drop:      return "X";
            case GameAction::PrevSlot:  return "L";
            case GameAction::NextSlot:  return "R";
            case GameAction::Map:       return "-";
            case GameAction::Pause:     return "+";
        }
    } else {
        switch (act) {
            case GameAction::Attack:    return "A";
            case GameAction::Secondary: return "Z";
            case GameAction::Dodge:     return "Z";
            case GameAction::Interact:  return "B";
            case GameAction::Drop:      return "X";
            case GameAction::PrevSlot:  return "L";
            case GameAction::NextSlot:  return "R";
            case GameAction::Map:       return "Y";
            case GameAction::Pause:     return "START";
        }
    }
    return "A";
}

const char* InputManager::schemeLabel(WiiControlScheme scheme) {
    switch (scheme) {
        case WiiControlScheme::ClassicController: return "PRO/CC";
        case WiiControlScheme::GameCube:          return "GAMECUBE";
        case WiiControlScheme::GamePad:           return "GAMEPAD";
    }
    return "PRO/CC";
}
