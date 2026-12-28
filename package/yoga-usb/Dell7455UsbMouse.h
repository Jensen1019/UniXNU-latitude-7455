#pragma once
#include "Dell7455BoardResources.h"
#include "Dell7455UsbHub.h"
#include "xhci.h"
#include <stddef.h>
#include <stdint.h>

namespace dell7455 {

// USB HID 1.11, Appendix B.2. Only USB 2 low/full speed, alt setting zero.
// Caller supplies a complete configuration descriptor from the child device.
struct BootMousePipe {
    uint8_t configuration, interfaceNumber, endpoint, packetBytes, intervalMs;
};

inline bool findBootMouse(uint64_t controller, uint64_t root, bool lowSpeed,
                          const uint8_t *p, size_t size, BootMousePipe &out) {
    out = {};
    if (!isSecondaryInputController(controller, root) || !p || size < 9 ||
        p[0] != 9 || p[1] != 2 || !p[4] || !p[5] ||
        size != static_cast<size_t>(p[2] | (p[3] << 8)))
        return false;
    BootMousePipe candidate{};
    bool mouse = false, hid = false;
    unsigned interfaces = 0, endpoints = 0;
    for (size_t i = 9; i < size;) {
        const auto *d = p + i;
        if (size - i < 2 || d[0] < 2 || d[0] > size - i)
            return false;
        if (d[1] == 2)
            return false;
        if (d[1] == 4) {
            if (d[0] != 9 || endpoints || (mouse && !candidate.endpoint))
                return false;
            if (d[3] == 0)
                ++interfaces;
            endpoints = d[4];
            mouse = d[3] == 0 && d[5] == 3 && d[6] == 1 && d[7] == 2;
            if (mouse) {
                if (candidate.endpoint || !endpoints)
                    return false;
                candidate.interfaceNumber = d[2];
                candidate.configuration = p[5];
                hid = false;
            }
        } else if (mouse && d[1] == 0x21) {
            if (hid || d[0] < 9 || !d[5] || d[0] != 6 + 3 * d[5] ||
                d[6] != 0x22 || !(d[7] || d[8]))
                return false;
            hid = true;
        } else if (d[1] == 5) {
            if (d[0] < 7 || !endpoints)
                return false;
            --endpoints;
            if (mouse && (d[2] & 0x80)) {
                const unsigned packet = d[4] | (d[5] << 8);
                if (!hid || candidate.endpoint || (d[2] & 0x70) || !(d[2] & 15) ||
                    d[3] != 3 || packet < 3 || packet > (lowSpeed ? 8u : 64u) || !d[6])
                    return false;
                candidate.endpoint = d[2];
                candidate.packetBytes = static_cast<uint8_t>(packet);
                candidate.intervalMs = d[6];
            }
        }
        i += d[0];
    }
    if (!candidate.endpoint || endpoints || interfaces != p[4])
        return false;
    out = candidate;
    return true;
}

// Only for the enumerated single-interface low-speed mouse. The caller
// binds controller to its mapping, sets configuration and confirms Boot
// protocol. Never use this one-endpoint path on a composite receiver.
inline int configureWiredMouse(uint64_t controller, uint64_t storage,
                                xhci &x, xhci_device &child,
                                const BootMousePipe &pipe, bool bootConfirmed,
                                unsigned interfaceCount, unsigned endpointCount) {
    if (!isSecondaryInputController(controller, storage) || !bootConfirmed ||
        !pipe.configuration || interfaceCount != 1 || endpointCount != 1 ||
        child.speed != 2 || child.packet0 != 8 || pipe.packetBytes < 3)
        return -1;
    return xhci_configure_interrupt_in(&x, &child, pipe.endpoint,
                                       pipe.packetBytes, pipe.intervalMs);
}

struct BootMouseEvent {
    uint8_t buttons, changed;
    int16_t dx, dy;
};

class BootMouseDecoder {
    uint8_t buttons_ = 0;
    uint8_t limit_ = 0;
    static int16_t delta(uint8_t v) { return v < 128 ? v : int(v) - 256; }
public:
    // Only enable after successful SET_PROTOCOL(Boot) on this interface.
    void begin(const BootMousePipe &pipe, bool bootConfirmed) {
        buttons_ = 0;
        limit_ = bootConfirmed && pipe.packetBytes >= 3 && pipe.packetBytes <= 64
                     ? pipe.packetBytes : 0;
    }
    bool decode(const uint8_t *p, size_t actual, BootMouseEvent &event) {
        event = {};
        if (!p || actual < 3 || actual > limit_)
            return false;
        event.buttons = p[0] & 7;
        event.changed = event.buttons ^ buttons_;
        event.dx = delta(p[1]);
        event.dy = delta(p[2]);
        buttons_ = event.buttons;
        return true;
    }
    // Return a release event if unplugged while a button was down.
    bool disconnect(BootMouseEvent &event) {
        event = {0, buttons_, 0, 0};
        limit_ = buttons_ = 0;
        return event.changed != 0;
    }
};
} // namespace dell7455

namespace dell7455 {
// One external high-speed USB 2 hub directly on a root
// port. The caller must establish the topology and active TT mode first.
// Words are host-order xHCI slot context DW0..2 for Address Device.
struct MouseSlotPlan {
    uint32_t info, rootPort, translator;
};

inline bool planMouseSlot(uint64_t controller, uint64_t storage,
                          unsigned rootPort, unsigned hubSlot, unsigned ports,
                          unsigned downstream, unsigned childSpeed,
                          bool multiTT, MouseSlotPlan &out) {
    out = {};
    if (!isSecondaryInputController(controller, storage) ||
        !rootPort || rootPort > 255 || !hubSlot || hubSlot > 255 ||
        !ports || ports > 15 || !downstream || downstream > ports ||
        (childSpeed != 1 && childSpeed != 2))
        return false;
    // The child's speed is full (1) or low (2), never inherited from the hub.
    out.info = downstream | (childSpeed << 20) | (multiTT ? 1u << 25 : 0u) |
               (1u << 27);
    out.rootPort = rootPort << 16;
    out.translator = hubSlot | (downstream << 8);
    return true;
}

// Caller must bind the physical controller, configure the hub and its TT,
// reset one port, acknowledge changes, then take a fresh snapshot under the
// same lock. Identity is unknown until descriptors are fetched after address.
inline int addressLowSpeedCandidate(uint64_t controller, uint64_t storage,
                                    xhci &x, const xhci_device &hub,
                                    const HubSnapshot &snapshot, unsigned port,
                                    xhci_device &child) {
    if (controller != kLeftRearUsbC || !isSecondaryInputController(controller, storage) ||
        !port || port > snapshot.ports || snapshot.ports > 15 ||
        !hub.device_context || hub.speed != 3 || !hub.slot ||
        hub.slot > x.max_slots || !hub.port || hub.port > x.max_ports ||
        &hub == &child || child.slot || snapshot.change[port - 1])
        return -1;
    // Require connection, enable, power and low speed. Reject suspend,
    // over-current, reset, test, high speed and any unknown status bits.
    if ((snapshot.status[port - 1] & ~0x1000u) != 0x303u)
        return -1;
    const auto *ctx = reinterpret_cast<const volatile uint32_t *>(hub.device_context);
    if ((ctx[1] >> 24) != snapshot.ports || !(ctx[0] & (1u << 26)))
        return -1;
    MouseSlotPlan plan{};
    if (!planMouseSlot(controller, storage, hub.port, hub.slot, snapshot.ports,
                       port, 2, (ctx[0] & (1u << 25)) != 0, plan))
        return -1;
    return xhci_address_ls_child(&x, &hub, &child, plan.info, plan.rootPort, plan.translator);
}
} // namespace dell7455
