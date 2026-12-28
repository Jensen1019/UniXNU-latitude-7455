#include "Dell7455UsbHub.h"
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

// Replace EP0 only in this host executable. No hardware access.
static unsigned hubCalls, failAt, fixturePorts;
extern "C" int xhci_control(xhci *, xhci_device *, uint32_t type, uint32_t request,
                            uint32_t value, uint32_t index, uint8_t *buf,
                            uint32_t length, uint32_t timeout) {
    assert(timeout == 250);
    ++hubCalls;
    if (hubCalls == 1) {
        assert(type == 0xa0 && request == 6 && value == 0x2900 && !index && length == 7);
        buf[0] = 9; buf[1] = 0x29; buf[2] = fixturePorts;
    } else {
        assert(type == 0xa3 && !request && !value && length == 4);
        assert(index == hubCalls - 1 && index <= fixturePorts);
        buf[0] = index == 1 ? 3 : 8;
        buf[1] = index == 1 ? 1 : 0;
        buf[2] = 1; buf[3] = 0;
    }
    return hubCalls == failAt ? -1 : static_cast<int>(length);
}

static void testHubPorts() {
    xhci x{};
    xhci_device hub{};
    uint8_t arena[64]{};
    x.dma = arena; x.dma_size = x.dma_used = sizeof arena;
    x.max_ports = 4; x.max_slots = 8;
    hub.speed = 3; hub.port = 2; hub.slot = 4; hub.ep[1].base = arena;
    HubSnapshot out{};
    auto readPorts = [&](uint64_t base, unsigned offset) {
        hubCalls = 0;
        return readHubPorts(base, kExternalUsbA, x, hub, arena + offset, out);
    };
    fixturePorts = 2;
    assert(readPorts(kExternalUsbA, 32) == HubRead::WrongController && !hubCalls);
    assert(readPorts(kLeftRearUsbC, 58) == HubRead::InvalidBuffer && !hubCalls);
    hub.speed = 2;
    assert(readPorts(kLeftRearUsbC, 32) == HubRead::InvalidHub && !hubCalls);
    hub.speed = 3;
    assert(readPorts(kLeftRearUsbC, 32) == HubRead::Ok && hubCalls == 3);
    assert(out.ports == 2 && out.powered == 1 && out.connected == 1);
    assert(out.enabled == 1 && out.overCurrent == 2 && out.change[1] == 1);
    failAt = 3;
    assert(readPorts(kLeftRearUsbC, 32) == HubRead::Transfer && hubCalls == 3);
    assert(!out.ports && !out.connected && !out.status[0]);
    failAt = 0;
    fixturePorts = 16;
    assert(readPorts(kLeftRearUsbC, 32) == HubRead::Descriptor && hubCalls == 1);
}

// Windows owner capture: port 3, low speed, EP0 8, interrupt IN 81/4/10.
// Interface number, HID report length and slot are synthetic.
static unsigned irqCalls;
extern "C" int xhci_configure_interrupt_in(xhci *, xhci_device *d, uint32_t addr,
                                           uint32_t packet, uint32_t ms) {
    ++irqCalls;
    xhci_interrupt_plan plan{};
    assert(xhci_plan_interrupt_in(d->speed, addr, packet, ms, &plan) == 0);
    assert(plan.dci == 3 && plan.dw0 == 0x60000);
    assert(plan.dw1 == 0x4003e && plan.dw4 == 0x40004);
    return 0;
}

static void testWiredEndpoint() {
    const uint8_t cfg[] = {
        9,2,34,0,1,1,0,0x80,50, 9,4,0,0,1,3,1,2,0,
        9,0x21,0x11,1,0,1,0x22,52,0, 7,5,0x81,3,4,0,10
    };
    BootMousePipe pipe{};
    assert(findBootMouse(kLeftRearUsbC,kExternalUsbA,true,cfg,sizeof cfg,pipe));
    xhci x{};
    xhci_device child{};
    child.speed = 2;
    child.packet0 = 8;
    assert(configureWiredMouse(kExternalUsbA,kExternalUsbA,x,child,pipe,true,1,1) < 0);
    assert(configureWiredMouse(kLeftRearUsbC,kExternalUsbA,x,child,pipe,false,1,1) < 0);
    assert(configureWiredMouse(kLeftRearUsbC,kExternalUsbA,x,child,pipe,true,3,3) < 0);
    assert(irqCalls == 0);
    assert(configureWiredMouse(kLeftRearUsbC,kExternalUsbA,x,child,pipe,true,1,1) == 0);
    assert(irqCalls == 1);
    xhci_interrupt_plan p{};
    assert(xhci_plan_interrupt_in(1,0x83,32,1,&p) == 0 && p.dci == 7 && p.dw0 == 0x30000);
    assert(xhci_plan_interrupt_in(2,0x8f,8,255,&p) == 0 && p.dci == 31 && p.dw0 == 0xa0000);
    assert(xhci_plan_interrupt_in(2,0x81,9,10,&p) < 0 && !p.dci);
    assert(xhci_plan_interrupt_in(2,0x81,4,0,&p) < 0);
    assert(xhci_plan_interrupt_in(2,0x01,4,1,&p) < 0);
    assert(xhci_plan_interrupt_in(3,0x81,4,1,&p) < 0);
}

static unsigned addressCalls;
extern "C" int xhci_address_ls_child(xhci *, const xhci_device *hub,
                                      xhci_device *, uint32_t info,
                                      uint32_t root, uint32_t tt) {
    ++addressCalls;
    assert(root == (hub->port << 16));
    assert(tt == (hub->slot | (3u << 8)));
    assert(info == (addressCalls == 1 ? 0x08200003u : 0x0a200003u));
    return addressCalls == 1 ? 0 : -5;
}

static void testLowSpeedCandidate() {
    xhci x{};
    x.max_ports = 2; x.max_slots = 12;
    xhci_device hub{}, child{};
    uint32_t ctx[8] = {0x04300000u, 0x04010000u};
    hub.device_context = reinterpret_cast<uint8_t *>(ctx);
    hub.speed = 3; hub.slot = 7; hub.port = 1;
    HubSnapshot snap{};
    snap.ports = 4;
    auto attempt = [&](uint64_t base, unsigned port) {
        return addressLowSpeedCandidate(base, kExternalUsbA, x, hub, snap, port, child);
    };
    snap.status[2] = 0x303;
    snap.status[3] = 0x103; // full-speed receiver
    assert(attempt(kExternalUsbA, 3) < 0 && attempt(kLeftFrontUsbC, 3) < 0);
    assert(attempt(kLeftRearUsbC, 0) < 0 && attempt(kLeftRearUsbC, 5) < 0);
    assert(attempt(kLeftRearUsbC, 4) < 0);
    snap.change[2] = 1;
    assert(attempt(kLeftRearUsbC, 3) < 0);
    snap.change[2] = 0;
    for (unsigned bad : {0x302u,0x301u,0x203u,0x307u,0x30bu,0x313u,0x703u}) {
        snap.status[2] = bad;
        assert(attempt(kLeftRearUsbC, 3) < 0);
    }
    snap.status[2] = 0x303;
    assert(!addressCalls && attempt(kLeftRearUsbC, 3) == 0);
    hub.slot = 9; hub.port = 2; ctx[1] = 0x04020000u;
    ctx[0] |= 1u << 25;
    assert(attempt(kLeftRearUsbC, 3) == -5 && addressCalls == 2);
}

static unsigned pollPosts, pollAllocs;
static int pollLength;
static bool pollFailPost;
static uint8_t *pollBuf;
extern "C" uint8_t *xhci_alloc(xhci *x, uint64_t bytes, uint64_t alignment) {
    assert(bytes == 8 && alignment == 8);
    ++pollAllocs;
    return x->dma + 32;
}
extern "C" int xhci_post(xhci *, xhci_device *d, uint32_t ep, uint8_t *p, uint32_t len) {
    assert(ep == 3 && len == 4 && !d->pending[ep]);
    if (pollFailPost) return -1;
    pollBuf = p;
    for (unsigned i = 0; i < len; ++i) p[i] = 0;
    d->pending[ep] = ++pollPosts;
    return 1;
}
extern "C" int xhci_reap(xhci *, xhci_device *d, uint32_t ep, uint32_t len) {
    assert(ep == 3 && len == 4 && d->pending[ep]);
    if (pollLength == -2) return 0; // still pending
    d->pending[ep] = 0;
    pollBuf[0] = 1; pollBuf[1] = 0xfe; pollBuf[2] = 3; pollBuf[3] = 0xff;
    return pollLength;
}
static void testWiredReader() {
    xhci x{};
    xhci_device d{};
    alignas(8) uint8_t arena[64]{};
    x.dma = arena; x.max_slots = 8;
    d.slot = 5; d.speed = 2; d.packet0 = 8; d.ep[3].base = arena;
    BootMousePipe pipe{1,0,0x81,4,10};
    WiredMouseReader reader;
    BootMouseEvent e{};
    assert(!reader.start(kExternalUsbA,kExternalUsbA,x,d,pipe,true));
    assert(!reader.start(kLeftFrontUsbC,kExternalUsbA,x,d,pipe,true));
    assert(!reader.start(kLeftRearUsbC,kExternalUsbA,x,d,pipe,false));
    assert(!pollAllocs && !pollPosts);
    assert(reader.start(kLeftRearUsbC,kExternalUsbA,x,d,pipe,true));
    assert(!reader.start(kLeftRearUsbC,kExternalUsbA,x,d,pipe,true));
    pollLength = -2;
    assert(reader.poll(e) == MousePoll::Waiting && pollPosts == 1);
    pollLength = 4;
    assert(reader.poll(e) == MousePoll::Report && pollPosts == 2);
    assert(e.buttons == 1 && e.changed == 1 && e.dx == -2 && e.dy == 3);
    for (int n : {0,1,2}) {
        pollLength = n;
        assert(reader.poll(e) == MousePoll::Dropped && !e.changed);
    }
    pollLength = 3;
    assert(reader.poll(e) == MousePoll::Report && !e.changed && e.buttons == 1);
    assert(pollAllocs == 1 && pollPosts == 6);
    assert(reader.stop(e) && e.changed == 1 && !e.buttons && d.pending[3]);
    assert(reader.poll(e) == MousePoll::Stopped && !e.changed);
    for (int n : {-1,5,4}) {
        WiredMouseReader next;
        d.pending[3] = 0; // simulate quiesced endpoint after teardown
        assert(next.start(kLeftRearUsbC,kExternalUsbA,x,d,pipe,true));
        pollLength = 4;
        assert(next.poll(e) == MousePoll::Report && e.buttons == 1);
        pollLength = n;
        pollFailPost = n == 4;
        assert(next.poll(e) == MousePoll::Fault && e.changed == 1 && !e.buttons);
        assert(next.poll(e) == MousePoll::Stopped && !e.changed);
        pollFailPost = false;
    }
}

int main() {
    testHubPorts();
    testWiredEndpoint();
    testWiredReader();
    testLowSpeedCandidate();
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
