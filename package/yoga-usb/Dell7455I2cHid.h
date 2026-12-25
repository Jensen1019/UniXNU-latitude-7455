#pragma once
#include <stddef.h>
#include <stdint.h>

namespace dell7455 {
// HID-over-I2C v1.0 transport framing; no MMIO, bus transactions,
// HID report interpretation, or kernel registration.
constexpr size_t kHidDescriptorBytes = 30;
constexpr size_t kMaxHidTransfer = 4096;

struct HidDescriptor {
    uint16_t reportLength, reportRegister, inputRegister, maxInputLength;
    uint16_t outputRegister, maxOutputLength, commandRegister, dataRegister;
    uint16_t vendor, product, version;
};

inline uint16_t readLe16(const uint8_t *p) {
    return static_cast<uint16_t>(p[0] | (static_cast<uint16_t>(p[1]) << 8));
}

inline bool decodeHidDescriptor(const uint8_t *p, size_t n, HidDescriptor &out) {
    out = {};
    if (!p || n < kHidDescriptorBytes ||
        readLe16(p) != kHidDescriptorBytes || readLe16(p + 2) != 0x0100)
        return false;
    const HidDescriptor d = {
        readLe16(p + 4), readLe16(p + 6), readLe16(p + 8), readLe16(p + 10),
        readLe16(p + 12), readLe16(p + 14), readLe16(p + 16), readLe16(p + 18),
        readLe16(p + 20), readLe16(p + 22), readLe16(p + 24)
    };
    if (!d.reportLength || d.reportLength > kMaxHidTransfer ||
        d.maxInputLength < 3 || d.maxInputLength > kMaxHidTransfer ||
        d.maxOutputLength > kMaxHidTransfer)
        return false;
    out = d;
    return true;
}

enum class HidFrameStatus { Invalid, ResetComplete, Report };
struct HidFrame {
    HidFrameStatus status;
    const uint8_t *payload;
    size_t bytes;
};

// The length includes the two-byte prefix. Ignore transport padding;
// retain report ID (if present) for the descriptor-driven HID layer.
inline HidFrame decodeHidInput(const uint8_t *p, size_t n, size_t maxInput) {
    const HidFrame invalid = {HidFrameStatus::Invalid, nullptr, 0};
    if (!p || n < 2 || maxInput < 3 || maxInput > kMaxHidTransfer)
        return invalid;
    const size_t length = readLe16(p);
    if (!length)
        return {HidFrameStatus::ResetComplete, nullptr, 0};
    if (length < 3 || length > n || length > maxInput)
        return invalid;
    return {HidFrameStatus::Report, p + 2, length - 2};
}
} // namespace dell7455
