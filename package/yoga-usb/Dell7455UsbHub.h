// SPDX-License-Identifier: MIT
#pragma once
#include "Dell7455BoardResources.h"
#include "xhci.h"

namespace dell7455 {
// USB 2.0 chapter 11. Read-only snapshots, never authorization to reset a port.
struct HubSnapshot {
    uint8_t ports;
    uint16_t status[15], change[15];
    uint16_t powered, connected, enabled, overCurrent; // bit 0 = downstream port 1
};

enum class HubRead { Ok, WrongController, InvalidHub, InvalidBuffer, Transfer, Descriptor };

// The owner must bind physicalBase to x's mapping, serialize EP0 and supply
// a dedicated 7-byte allocation in x's DMA arena. The hub must already be
// configured and directly on this high-speed root port. On transfer failure,
// quiesce the endpoint before reusing its buffer (a timeout can leave DMA live).
inline HubRead readHubPorts(uint64_t physicalBase, uint64_t storageBase,
                            xhci &x, xhci_device &hub, uint8_t *dma,
                            HubSnapshot &out) {
    out = {};
    if (!isSecondaryInputController(physicalBase, storageBase))
        return HubRead::WrongController;
    if (hub.speed != 3 || !hub.port || hub.port > x.max_ports ||
        !hub.slot || hub.slot > x.max_slots || !hub.ep[1].base)
        return HubRead::InvalidHub;
    const uintptr_t offset = reinterpret_cast<uintptr_t>(dma) -
                             reinterpret_cast<uintptr_t>(x.dma);
    if (!dma || !x.dma || x.dma_used > x.dma_size || x.dma_used < 7 ||
        offset > x.dma_used - 7 || ((x.dma_bus_base + offset) & 0xffff) > 65529)
        return HubRead::InvalidBuffer;
    // GET_DESCRIPTOR(HUB), fixed prefix only. Ignore unused trailing fields.
    for (unsigned i = 0; i < 7; ++i) dma[i] = 0;
    if (xhci_control(&x, &hub, 0xa0, 6, 0x2900, 0, dma, 7, 250) != 7)
        return HubRead::Transfer;
    HubSnapshot next{};
    next.ports = dma[2];
    if (dma[1] != 0x29 || !next.ports || next.ports > 15 ||
        dma[0] != 7 + 2 * ((next.ports + 8) / 8))
        return HubRead::Descriptor;
    for (unsigned i = 0; i < next.ports; ++i) {
        // GET_STATUS(PORT). No PORT_POWER, PORT_RESET or change acknowledgement.
        for (unsigned j = 0; j < 4; ++j) dma[j] = 0;
        if (xhci_control(&x, &hub, 0xa3, 0, 0, i + 1, dma, 4, 250) != 4)
            return HubRead::Transfer;
        const uint16_t status = dma[0] | (dma[1] << 8);
        next.status[i] = status;
        next.change[i] = dma[2] | (dma[3] << 8);
        if (status & 0x100) next.powered |= 1u << i;
        if (status & 1) next.connected |= 1u << i;
        if (status & 2) next.enabled |= 1u << i;
        if (status & 8) next.overCurrent |= 1u << i;
    }
    out = next;
    return HubRead::Ok;
}
} // namespace dell7455
