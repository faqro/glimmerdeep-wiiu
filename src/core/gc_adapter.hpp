#pragma once
#include <cstdint>

// Nintendo GameCube controller adapter for Wii U (USB, VID 057E / PID 0337), read through nsyshid.
namespace GcAdapter {

enum Button : uint16_t {
    A = 0x0001,
    B = 0x0002,
    X = 0x0004,
    Y = 0x0008,
    Left = 0x0010,
    Right = 0x0020,
    Down = 0x0040,
    Up = 0x0080,
    Start = 0x0100,
    Z = 0x0200,
    R = 0x0400,
    L = 0x0800,
};

struct PortState {
    bool connected = false;
    uint16_t buttons = 0;
    int8_t stickX = 0; // signed, centred on 0, up/right positive
    int8_t stickY = 0;
    int8_t cStickX = 0;
    int8_t cStickY = 0;
    uint8_t triggerL = 0; // 0..~200 analog
    uint8_t triggerR = 0;
};

void init();
void shutdown();
PortState read(int port); // port 0..3

} // namespace GcAdapter
