#include "Dell7455UsbMouse.h"
#include "Dell7455BoardResources.h"
#include "Dell7455I2cHid.h"
#include <cassert>
#include <cstdio>
#include <initializer_list>
using namespace dell7455;

static_assert(kExternalUsbA == 0x0a400000, "preserve root controller");
static_assert(isSecondaryInputController(kLeftRearUsbC, kExternalUsbA));
static_assert(isSecondaryInputController(kLeftFrontUsbC, kExternalUsbA));
static_assert(!isSecondaryInputController(kExternalUsbA, kExternalUsbA));
static_assert(!isSecondaryInputController(kInternalFingerprintUsb, kExternalUsbA));
static_assert(!isSecondaryInputController(kLeftFrontUsbC, kLeftRearUsbC));
static_assert(!isSecondaryInputController(0, kExternalUsbA));
static_assert(!isSecondaryInputController(kLeftFrontUsbC, 0));
static_assert(kInputI2c == 0x00b80000 && kInputI2cIrq == 405);
static_assert(kKeyboardAddress == 0x05 && kTouchpadAddress == 0x2c);
static_assert(kHidDescriptorRegister == 0x20);
static_assert(kInputI2cHz == 400000);
static_assert(kKeyboardInterruptGpio == 384 && kTouchpadInterruptGpio == 896);

static void put16(uint8_t *p, uint16_t v) {
    p[0] = static_cast<uint8_t>(v);
    p[1] = static_cast<uint8_t>(v >> 8);
}

// Synthetic USB descriptors, not a capture of the owner's mouse.
static void testUsbBootMouse() {
    uint8_t cfg[] = {
        9,2,34,0,1,1,0,0x80,50,
        9,4,0,0,1,3,1,2,0,
        9,0x21,0x11,1,0,1,0x22,52,0,
        7,5,0x81,3,8,0,10
    };
    BootMousePipe pipe{};
    auto parse = [&]() {
        return findBootMouse(kLeftRearUsbC, kExternalUsbA, true, cfg, sizeof cfg, pipe);
    };
    assert(!findBootMouse(kExternalUsbA, kExternalUsbA, true, cfg, sizeof cfg, pipe));
    assert(!findBootMouse(kInternalFingerprintUsb, kExternalUsbA, true, cfg, sizeof cfg, pipe));
    assert(!findBootMouse(kLeftRearUsbC, kLeftRearUsbC, true, cfg, sizeof cfg, pipe));
    for (size_t n = 0; n < sizeof cfg; ++n) {
        cfg[2] = static_cast<uint8_t>(n);
        assert(!findBootMouse(kLeftFrontUsbC, kExternalUsbA, false, cfg, n, pipe));
    }
    cfg[2] = sizeof cfg;
    auto reject = [&](size_t index, uint8_t value) {
        const uint8_t saved = cfg[index];
        cfg[index] = value;
        assert(!parse() && !pipe.endpoint);
        cfg[index] = saved;
    };
    reject(9, 0);
    reject(16, 1); // Keyboard
    reject(15, 0); // Report-only HID
    reject(18, 255);
    reject(24, 0);
    reject(29, 0x80);
    reject(29, 1);
    reject(30, 2);
    reject(31, 2);
    reject(31, 9);
    reject(33, 0);
    assert(parse() && pipe.endpoint == 0x81 && pipe.intervalMs == 10 && pipe.packetBytes == 8);
    BootMouseDecoder decoder;
    BootMouseEvent e{};
    uint8_t data[9] = {0xf9, 0xfe, 127, 99};
    decoder.begin(pipe, false);
    assert(!decoder.decode(data, 3, e));
    decoder.begin(pipe, true);
    assert(decoder.decode(data, 4, e) && e.buttons == 1 && e.changed == 1);
    assert(e.dx == -2 && e.dy == 127);
    assert(!decoder.decode(data, 2, e) && !e.changed);
    assert(!decoder.decode(nullptr, 3, e));
    assert(!decoder.decode(data, 9, e));
    data[0] = 6;
    assert(decoder.decode(data, 3, e) && e.changed == 7);
    assert(decoder.decode(data, 3, e) && e.changed == 0);
    assert(decoder.disconnect(e) && e.changed == 6 && e.buttons == 0);
    assert(!decoder.decode(data, 3, e) && !decoder.disconnect(e));
}

static void testMouseSlotPlan() {
    MouseSlotPlan plan{};
    auto route = [&](unsigned root, unsigned slot, unsigned ports,
                     unsigned port, unsigned speed, bool multi) {
        return planMouseSlot(kLeftRearUsbC, kExternalUsbA, root, slot,
                             ports, port, speed, multi, plan);
    };
    // Synthetic numbers only. Hub slot 7, root port 2, child port 3.
    assert(route(2, 7, 4, 3, 2, false));
    assert(plan.info == 0x08200003 && plan.rootPort == 0x20000 &&
           plan.translator == 0x307);
    assert(route(2, 7, 4, 4, 1, true));
    assert(plan.info == 0x0a100004 && plan.rootPort == 0x20000 &&
           plan.translator == 0x407);
    assert(!route(2, 7, 4, 5, 1, false));
    assert(!plan.info && !plan.rootPort && !plan.translator);
    assert(!route(2, 7, 4, 0, 1, false));
    assert(!route(2, 7, 16, 1, 1, false));
    assert(!route(2, 7, 4, 1, 3, false));
    assert(!route(0, 7, 4, 1, 1, false));
    assert(!route(2, 0, 4, 1, 1, false));
    assert(!planMouseSlot(kExternalUsbA, kExternalUsbA, 2, 7, 4, 1, 1, false, plan));
}

int main() {
    testMouseSlotPlan();
    testUsbBootMouse();
    // Synthetic fixture, not a captured Dell descriptor.
    uint8_t raw[30] = {};
    put16(raw, 30); put16(raw + 2, 0x0100);
    put16(raw + 4, 128); put16(raw + 6, 0x21);
    put16(raw + 8, 0x22); put16(raw + 10, 64);
    put16(raw + 12, 0x23); put16(raw + 14, 32);
    put16(raw + 16, 0x24); put16(raw + 18, 0x25);
    put16(raw + 20, 0x1234); put16(raw + 22, 0x5678);
    put16(raw + 24, 0x0102);
    HidDescriptor d = {};
    assert(decodeHidDescriptor(raw, sizeof raw, d));
    assert(d.reportLength == 128 && d.reportRegister == 0x21);
    assert(d.inputRegister == 0x22 && d.maxInputLength == 64);
    assert(d.outputRegister == 0x23 && d.maxOutputLength == 32);
    assert(d.commandRegister == 0x24 && d.dataRegister == 0x25);
    assert(d.vendor == 0x1234 && d.product == 0x5678 && d.version == 0x0102);
    assert(!decodeHidDescriptor(raw, 29, d) && !d.reportLength);
    assert(!decodeHidDescriptor(nullptr, 30, d));
    put16(raw + 2, 0x0200);
    assert(!decodeHidDescriptor(raw, sizeof raw, d));
    put16(raw + 2, 0x0100);
    put16(raw + 4, 4097);
    assert(!decodeHidDescriptor(raw, sizeof raw, d));
    put16(raw + 4, 128);
    put16(raw + 10, 2);
    assert(!decodeHidDescriptor(raw, sizeof raw, d));
    put16(raw + 10, 64);
    put16(raw + 14, 4097);
    assert(!decodeHidDescriptor(raw, sizeof raw, d));
    put16(raw + 14, 0);
    assert(decodeHidDescriptor(raw, sizeof raw, d));

    // Boundary acceptance at the 4096-byte transfer limit.
    put16(raw + 4, 4096); put16(raw + 10, 4096); put16(raw + 14, 4096);
    assert(decodeHidDescriptor(raw, sizeof raw, d));
    assert(d.reportLength == 4096 && d.maxInputLength == 4096);
    assert(d.maxOutputLength == 4096);
    // A zero-length report descriptor and an input below the 2-byte prefix
    // plus one byte are refused; the minimum input length is accepted.
    put16(raw + 4, 0);
    assert(!decodeHidDescriptor(raw, sizeof raw, d) && !d.maxInputLength);
    put16(raw + 4, 128); put16(raw + 10, 3);
    assert(decodeHidDescriptor(raw, sizeof raw, d) && d.maxInputLength == 3);
    // Only a 30-byte HID 1.0 descriptor is accepted.
    put16(raw, 31);
    assert(!decodeHidDescriptor(raw, sizeof raw, d));
    put16(raw, 30); put16(raw + 2, 0x0101);
    assert(!decodeHidDescriptor(raw, sizeof raw, d));
    put16(raw + 2, 0x0000);
    assert(!decodeHidDescriptor(raw, sizeof raw, d));
    put16(raw + 2, 0x0100);
    assert(decodeHidDescriptor(raw, sizeof raw, d));

    uint8_t frame[] = {5, 0, 7, 0xab, 0xcd, 0xee, 0xee};
    auto f = decodeHidInput(frame, sizeof frame, 64);
    assert(f.status == HidFrameStatus::Report && f.bytes == 3);
    assert(f.payload == frame + 2 && f.payload[0] == 7 && f.payload[2] == 0xcd);
    auto invalid = [](HidFrame x) {
        assert(x.status == HidFrameStatus::Invalid && !x.payload && !x.bytes);
    };
    invalid(decodeHidInput(frame, 4, 64));
    invalid(decodeHidInput(frame, sizeof frame, 4));
    invalid(decodeHidInput(frame, 1, 64));
    invalid(decodeHidInput(nullptr, sizeof frame, 64));
    invalid(decodeHidInput(frame, sizeof frame, 4097));
    for (uint16_t length : {uint16_t(1), uint16_t(2), uint16_t(65535)}) {
        put16(frame, length);
        invalid(decodeHidInput(frame, sizeof frame, 64));
    }
    put16(frame, 0);
    f = decodeHidInput(frame, sizeof frame, 64);
    assert(f.status == HidFrameStatus::ResetComplete && !f.payload && !f.bytes);
    // A report that exactly fills maxInput is accepted, with or without
    // transport padding; one byte more is refused.
    put16(frame, 3);
    f = decodeHidInput(frame, sizeof frame, 3);
    assert(f.status == HidFrameStatus::Report && f.bytes == 1 && f.payload[0] == 7);
    uint8_t padded[70] = {};
    put16(padded, 64);
    f = decodeHidInput(padded, 64, 64);
    assert(f.status == HidFrameStatus::Report && f.bytes == 62 && f.payload == padded + 2);
    f = decodeHidInput(padded, sizeof padded, 64);
    assert(f.status == HidFrameStatus::Report && f.bytes == 62);
    put16(padded, 65);
    invalid(decodeHidInput(padded, sizeof padded, 64));
    invalid(decodeHidInput(padded, 63, 64));
    std::puts("Dell 7455 board-resource and HID framing tests passed");
}
