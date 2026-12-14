#include "core/gc_adapter.hpp"
#include <coreinit/cache.h>
#include <cstdlib>
#include <cstring>
#include <malloc.h>
#include <nsyshid/hid.h>

namespace GcAdapter {

namespace {

constexpr uint16_t ADAPTER_VID = 0x057e;
constexpr uint16_t ADAPTER_PID = 0x0337;
constexpr uint32_t PACKET_SIZE = 37;

HIDClient s_client;
bool s_hidUp = false;
volatile uint32_t s_handle = 0;
uint8_t* s_readBuf = nullptr;
uint8_t* s_writeBuf = nullptr;
volatile uint8_t s_raw[PACKET_SIZE];

void onRead(uint32_t handle, int32_t error, uint8_t* buffer, uint32_t transferred, void*) {
    if (error < 0 || s_handle != handle) return; // adapter removed
    DCInvalidateRange(buffer, 0x40);
    if (transferred >= PACKET_SIZE && buffer[0] == 0x21) {
        for (uint32_t i = 0; i < PACKET_SIZE; ++i) s_raw[i] = buffer[i];
    }
    HIDRead(handle, s_readBuf, PACKET_SIZE, onRead, nullptr);
}

void onWrite(uint32_t, int32_t, uint8_t*, uint32_t, void*) {}

int32_t onAttach(HIDClient*, HIDDevice* device, HIDAttachEvent event) {
    if (event == HID_DEVICE_DETACH) {
        if (s_handle == device->handle) {
            s_handle = 0;
            std::memset(const_cast<uint8_t*>(s_raw), 0, sizeof(s_raw));
        }
        return 0;
    }
    if (device->vid != ADAPTER_VID || device->pid != ADAPTER_PID) return 1; // DONT_BIND
    if (s_handle != 0) return 1;

    s_handle = device->handle;
    s_writeBuf[0] = 0x13; // start polling the four ports
    DCFlushRange(s_writeBuf, 0x40);
    HIDWrite(device->handle, s_writeBuf, 1, onWrite, nullptr);
    HIDRead(device->handle, s_readBuf, PACKET_SIZE, onRead, nullptr);
    return 0;
}

} // namespace

void init() {
    if (s_hidUp) return;
    s_readBuf = static_cast<uint8_t*>(memalign(0x40, 0x40));
    s_writeBuf = static_cast<uint8_t*>(memalign(0x40, 0x40));
    std::memset(s_readBuf, 0, 0x40);
    std::memset(s_writeBuf, 0, 0x40);
    std::memset(const_cast<uint8_t*>(s_raw), 0, sizeof(s_raw));
    if (HIDSetup() < 0) return;
    std::memset(&s_client, 0, sizeof(s_client));
    HIDAddClient(&s_client, onAttach);
    s_hidUp = true;
}

void shutdown() {
    if (!s_hidUp) return;
    s_hidUp = false;
    s_handle = 0;
    HIDDelClient(&s_client);
    HIDTeardown();
    std::free(s_readBuf);
    std::free(s_writeBuf);
    s_readBuf = s_writeBuf = nullptr;
}

PortState read(int port) {
    PortState st;
    if (port < 0 || port > 3 || s_handle == 0) return st;
    const volatile uint8_t* p = s_raw + 1 + 9 * port;
    uint8_t status = p[0];
    if ((status & 0x30) == 0) return st;
    st.connected = true;
    uint8_t b1 = p[1], b2 = p[2];
    if (b1 & 0x01) st.buttons |= A;
    if (b1 & 0x02) st.buttons |= B;
    if (b1 & 0x04) st.buttons |= X;
    if (b1 & 0x08) st.buttons |= Y;
    if (b1 & 0x10) st.buttons |= Left;
    if (b1 & 0x20) st.buttons |= Right;
    if (b1 & 0x40) st.buttons |= Down;
    if (b1 & 0x80) st.buttons |= Up;
    if (b2 & 0x01) st.buttons |= Start;
    if (b2 & 0x02) st.buttons |= Z;
    if (b2 & 0x04) st.buttons |= R;
    if (b2 & 0x08) st.buttons |= L;
    st.stickX = static_cast<int8_t>(static_cast<int>(p[3]) - 128);
    st.stickY = static_cast<int8_t>(static_cast<int>(p[4]) - 128);
    st.cStickX = static_cast<int8_t>(static_cast<int>(p[5]) - 128);
    st.cStickY = static_cast<int8_t>(static_cast<int>(p[6]) - 128);
    st.triggerL = p[7];
    st.triggerR = p[8];
    return st;
}

} // namespace GcAdapter
