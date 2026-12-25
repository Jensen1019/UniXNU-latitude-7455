#pragma once
#include <stddef.h>
#include <stdint.h>

namespace dell7455 {
// Fan EC wire format for the Latitude 7455. Framing only: this file has no
// MMIO, I2C transaction, clock, GPIO, interrupt or kernel registration, and no
// kernel source includes it. Nothing here talks to hardware.
//
// Evidence (owner DSDT, 2026-12-25):
//   I2C6   QCOM0C10 UID 6 "QUP_0_SE_5": 0x00b94000 + 0x4000, IRQ 0x26b,
//          depends on PEP0.
//   ECDV   I2cSerialBusV2 (0x003b, ControllerInitiated, 100000, 7-bit, I2C6).
//   STMP   writes 00 06 FB 20 <id> 02 <le16>. The leading 00 06 is the ACPI
//          GenericSerialBus buffer header (pad, length); it is not on the wire.
//   RFAN   writes 00 03 FB 22 <idx & 0x0f> and reads three bytes back.
// Evidence (Linux dell-xps-ec, v9 thread, XPS 13 9345): the same
//   FB 20 <id> 02 <le16 tenth-degree Celsius> report at 0x3b, 100 kHz. The EC
//   does not sample the thermistors; the SoC reports them and the EC drives
//   the fans from what it is told. Without reports there is no fan input.
// Unconfirmed on this board:
//   - which thermistor id maps to which physical sensor, except for id 0x01.
//     Passive traces of the owner's Windows (2026-12-25, 22:09 and 22:24)
//     showed ids 0x01..0x07 in use as FB 20 <id> 02 <le16 tenth-degree Celsius>.
//     In the 22:24 trace the Microsoft-Windows-Kernel-Pep event 4 named counter
//     9081 ("AC SocTj Temperature(10s of deg)") matched id 0x01 frames within
//     0.2 ms and to the exact same value (533 and 462, i.e. 53.3 and 46.2 C),
//     identifying 0x01 as the SoC junction temperature. Ids 0x02..0x07 still
//     have no named sensor or PMIC ADC channel evidence: Kernel-Pep only exposes
//     Bamon/Lagg relative levels for them, and Microsoft-Windows-Thermal-Polling
//     plus Qualcomm-Combined-Subsystem-Driver emitted no events. The XPS 13 9345
//     table (0x02..0x08) does not apply to this machine. No temperature may be
//     reported from macOS on the strength of a guess,
//   - what the EC does with a missing, partial or out-of-range report,
//   - the fan index meaning of RFAN, and where the EC status byte really sits
//     in the readback (see decodeFanRpmReadback).
constexpr uint64_t kEcI2cBase = 0x00b94000;
constexpr uint32_t kEcI2cBytes = 0x4000;
constexpr uint32_t kEcI2cIrq = 619;
constexpr uint8_t kEcI2cAddress = 0x3b;
constexpr uint32_t kEcI2cHz = 100000;

constexpr uint8_t kEcClass = 0xfb;
constexpr uint8_t kEcTemperatureCommand = 0x20;
constexpr uint8_t kEcTemperatureSubcommand = 0x02;
constexpr size_t kEcTemperatureFrameBytes = 6;

constexpr uint8_t kEcFanRpmCommand = 0x22;
constexpr uint8_t kEcFanIndexMask = 0x0f;
constexpr size_t kEcFanRpmRequestBytes = 3;
constexpr size_t kEcFanRpmReplyBytes = 3;

// The only encoder here is the temperature report. The DSDT also carries fan
// profile, lookup table, trip-point, threshold, sample-rate and enable/disable
// writes and a profile blob with unknown semantics. They are deliberately not
// encoded: none has been read back or understood on this board.
inline bool encodeTemperatureReport(uint8_t thermistorId, int16_t deciCelsius,
                                    uint8_t *out, size_t bytes) {
    if (!out || bytes < kEcTemperatureFrameBytes || !thermistorId)
        return false;
    const uint16_t raw = static_cast<uint16_t>(deciCelsius);
    out[0] = kEcClass;
    out[1] = kEcTemperatureCommand;
    out[2] = thermistorId;
    out[3] = kEcTemperatureSubcommand;
    out[4] = static_cast<uint8_t>(raw);
    out[5] = static_cast<uint8_t>(raw >> 8);
    return true;
}

inline bool encodeFanRpmRequest(uint8_t fanIndex, uint8_t *out, size_t bytes) {
    if (!out || bytes < kEcFanRpmRequestBytes)
        return false;
    out[0] = kEcClass;
    out[1] = kEcFanRpmCommand;
    out[2] = static_cast<uint8_t>(fanIndex & kEcFanIndexMask);
    return true;
}

// The RFAN readback has two candidate layouts and neither has been observed on
// the wire. RFAN builds its answer from bytes 3 and 4 of the returned ACPI
// buffer, which only fits if that buffer carries the two-byte GenericSerialBus
// header. Under that reading the three wire bytes are status, rpm low, rpm
// high, byte 0 of the buffer is the pad byte, and the DSDT test of byte 0 for
// an error is ineffective because the EC status is the third byte. If instead
// the buffer has no header, the DSDT's byte 3 and 4 are not the rpm at all.
// Use the function that matches the layout the transport actually produces,
// treat any nonzero status as an error, and do not trust a value from either
// until it has been compared with a known fan speed on this board.
constexpr size_t kEcFanRpmAmlBufferBytes = kEcFanRpmReplyBytes + 2;
constexpr uint8_t kAmlPadByte = 0x00;

// Wire layout: three bytes read from the EC.
inline bool decodeFanRpmReply(const uint8_t *reply, size_t bytes, uint16_t &rpm,
                             uint8_t &status) {
    status = 0;
    if (!reply || bytes < kEcFanRpmReplyBytes)
        return false;
    status = reply[0];
    if (status)
        return false;
    rpm = static_cast<uint16_t>(reply[1] |
                                (static_cast<uint16_t>(reply[2]) << 8));
    return true;
}

// ACPI buffer layout: pad, length, then the three wire bytes.
inline bool decodeFanRpmAmlBuffer(const uint8_t *buffer, size_t bytes,
                                 uint16_t &rpm, uint8_t &status) {
    status = 0;
    if (!buffer || bytes < kEcFanRpmAmlBufferBytes ||
        buffer[0] != kAmlPadByte ||
        buffer[1] != static_cast<uint8_t>(kEcFanRpmReplyBytes))
        return false;
    return decodeFanRpmReply(buffer + 2, bytes - 2, rpm, status);
}
} // namespace dell7455
