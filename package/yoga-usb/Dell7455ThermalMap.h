#pragma once
#include <stdint.h>

namespace dell7455 {

// Host evidence only. The candidate byte is neither a complete ADC
// configuration nor permission to send a temperature to the EC.
struct ThermalRouteEvidence {
    uint8_t ecId;
    uint8_t zone;
    uint16_t qcomDevice;
    uint8_t uid;
    uint8_t sysTherm;
    uint8_t candidateChannel;
    bool observedInWindows;
};

// Owner DSDT, qcpep NSTC resources and ADC1 CHAN/VTCH observations.
// 0x01 (SoC junction) is a separate source, outside this table.
inline constexpr ThermalRouteEvidence kThermalRoutes[] = {
    {0x02, 71, 0x0c5e, 1, 1, 0x4a, true},
    {0x03, 72, 0x0c5f, 1, 2, 0x4b, true},
    {0x04, 73, 0x0c60, 1, 3, 0x44, true},
    {0x05, 74, 0x0c61, 1, 4, 0x45, true},
    {0x06, 75, 0x0c62, 1, 5, 0x46, true},
    {0x07, 76, 0x0c63, 1, 6, 0x47, true},
    {0x08, 77, 0x0c64, 1, 7, 0x48, false},
};

constexpr const ThermalRouteEvidence *observedThermalZone(uint16_t device, uint32_t uid) {
    for (const auto &route : kThermalRoutes)
        if (route.observedInWindows && route.qcomDevice == device && route.uid == uid)
            return &route;
    return nullptr;
}

// Separate allowlist. No physical channel has been verified on this board.
constexpr bool hasVerifiedThermalSource(uint32_t /*ecId*/) {
    return false;
}

} // namespace dell7455
