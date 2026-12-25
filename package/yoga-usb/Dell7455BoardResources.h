#pragma once
#include <stdint.h>

namespace dell7455 {
// Owner-unit Windows PnP resources, corroborated by firmware DSDT.
// Only the root USB-A controller has been tested with the macOS root path.
constexpr uint64_t kExternalUsbA = 0x0a400000;
constexpr uint64_t kLeftRearUsbC = 0x0a600000;
constexpr uint64_t kLeftFrontUsbC = 0x0a800000;
constexpr uint64_t kInternalFingerprintUsb = 0x0a200000;
constexpr uint64_t kInputI2c = 0x00b80000;
constexpr uint32_t kInputI2cBytes = 0x4000;
constexpr uint32_t kInputI2cIrq = 405;
constexpr uint32_t kInputI2cHz = 400000;
constexpr uint8_t kKeyboardAddress = 0x05;
constexpr uint8_t kTouchpadAddress = 0x2c;
constexpr uint16_t kHidDescriptorRegister = 0x20;
// DSDT ECKB and TCPD _CRS: GpioInt (Level, ActiveLow, ExclusiveAndWake,
// PullUp) on GIO0. Levels and polarity are recorded, not applied.
constexpr uint32_t kKeyboardInterruptGpio = 384;
constexpr uint32_t kTouchpadInterruptGpio = 896;

// An allowlist, not permission to initialize hardware. Refuse unknown
// root controllers as well as the controller carrying the live root.
constexpr bool isSecondaryInputController(uint64_t candidate, uint64_t root) {
    return root == kExternalUsbA &&
           (candidate == kLeftRearUsbC || candidate == kLeftFrontUsbC);
}
} // namespace dell7455
