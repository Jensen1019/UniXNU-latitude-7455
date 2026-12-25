#pragma once
#include <stddef.h>
#include <stdint.h>

namespace dell7455 {

// Qualcomm GENI serial engine in I2C master mode, FIFO transfers, modelled on
// Linux v7.4: drivers/i2c/busses/i2c-qcom-geni.c and
// include/linux/soc/qcom/geni-se.h. Encoding only: no MMIO, no clock, no
// interrupt, no DMA, no kernel source includes it, and no GENI register has
// been accessed from macOS.
//
// Register offsets and field layouts are facts from that source, which is
// GPL-2.0. This file is an independent implementation under this repository's
// licence and reproduces none of it.
//
// Owner DSDT I2C1 is QUP_0_SE_0: 0x00b80000 + 0x4000, IRQ 0x195 (405),
// dependent on PEP0. Keyboard 0x05 and touchpad 0x2c run at 400 kHz on it,
// with interrupt pins 384 and 896. The GPIO clock identifiers that must be
// enabled before this block works are not established here; the DSDT carries
// them only in an undocumented clock package.
//
// Disabled: nothing may write these registers on hardware until the clock
// setup, the interrupt ownership and one read-only transaction have been
// validated with the owner's approval.

constexpr uint64_t kGeniI2cBase = 0x00b80000;
constexpr uint32_t kGeniI2cBytes = 0x4000;
constexpr uint32_t kGeniI2cIrq = 405;

// Serial engine registers.
constexpr uint16_t kSeClkConfig = 0x48;          // GENI_SER_M_CLK_CFG
constexpr uint16_t kSeStatus = 0x40;            // SE_GENI_STATUS
constexpr uint16_t kSeClkSelect = 0x7c;         // SE_GENI_CLK_SEL
constexpr uint16_t kSeConfigSeqStart = 0x84;    // SE_GENI_CFG_SEQ_START
constexpr uint16_t kSeDmaModeEnable = 0x258;    // SE_GENI_DMA_MODE_EN
constexpr uint16_t kSeMasterCommand = 0x600;    // SE_GENI_M_CMD0
constexpr uint16_t kSeMasterIrqStatus = 0x610;
constexpr uint16_t kSeMasterIrqEnable = 0x614;
constexpr uint16_t kSeMasterIrqClear = 0x618;
constexpr uint16_t kSeMasterCommandError = 0x624;
constexpr uint16_t kSeTxFifo = 0x700;          // SE_GENI_TX_FIFOn
constexpr uint16_t kSeRxFifo = 0x780;          // SE_GENI_RX_FIFOn
constexpr uint16_t kSeTxFifoStatus = 0x800;
constexpr uint16_t kSeRxFifoStatus = 0x804;
constexpr uint16_t kSeTxWatermark = 0x80c;
constexpr uint16_t kSeRxWatermark = 0x810;
constexpr uint32_t kSeRxFifoByteCountMask = 0x01ffffff;  // RX_FIFO_WC_MSK

// I2C extension registers.
constexpr uint16_t kSeI2cTxTransferLength = 0x26c;
constexpr uint16_t kSeI2cRxTransferLength = 0x270;
constexpr uint16_t kSeI2cSclCounters = 0x278;

// Master command word: opcode above bit 26, parameters below.
constexpr uint32_t kSeOpcodeShift = 27;
constexpr uint32_t kSeParamsMask = 0x07ffffff;
constexpr uint8_t kI2cOpcodeWrite = 0x1;
constexpr uint8_t kI2cOpcodeRead = 0x2;
constexpr uint8_t kI2cOpcodeWriteRead = 0x3;
constexpr uint8_t kI2cOpcodeAddrOnly = 0x4;
constexpr uint8_t kI2cOpcodeBusClear = 0x6;
constexpr uint8_t kI2cOpcodeStopOnBus = 0x7;
constexpr uint32_t kI2cParamStopStretch = 1u << 2;  // Leave the stop for the next message.
constexpr uint32_t kI2cSlaveAddressShift = 9;
constexpr uint32_t kI2cSlaveAddressMask = 0x7e00;   // GENMASK(15, 9)

// Clock configuration register and SCL counter fields.
constexpr uint32_t kSeSerClockEnable = 1u << 0;
constexpr uint32_t kSeClockDividerShift = 4;
constexpr uint32_t kSeHighCounterShift = 20;
constexpr uint32_t kSeLowCounterShift = 10;
constexpr uint32_t kSeCycleCounterMask = 0x3ff;

constexpr uint32_t kGeniSourceClock19p2MHz = 19200000;  // Use this one on X1E.
constexpr uint32_t kGeniSourceClock32MHz = 32000000;     // Breaks transfers on X1E80100.

struct GeniTiming {
    uint32_t busHz;
    uint8_t divider;
    uint8_t highCount;
    uint8_t lowCount;
    uint8_t cycleCount;
};

// The 19.2 MHz table of the Linux driver for 100 kHz, 400 kHz and 1 MHz. The
// 32 MHz table is deliberately absent: the driver notes that choosing 32 MHz
// merely because dynamic frequency scaling offers it breaks I2C transfers on
// the X1E80100 reference design.
inline bool geniTimingFor(uint32_t busHz, uint32_t sourceHz, GeniTiming &timing) {
    timing = {};
    if (sourceHz != kGeniSourceClock19p2MHz)
        return false;
    switch (busHz) {
    case 100000:
        timing = GeniTiming{100000, 7, 10, 12, 26};
        return true;
    case 400000:
        timing = GeniTiming{400000, 2, 5, 11, 22};
        return true;
    case 1000000:
        timing = GeniTiming{1000000, 1, 2, 8, 18};
        return true;
    default:
        return false;
    }
}

inline uint32_t geniClockConfig(const GeniTiming &timing) {
    return (static_cast<uint32_t>(timing.divider) << kSeClockDividerShift) | kSeSerClockEnable;
}

inline uint32_t geniSclCounters(const GeniTiming &timing) {
    return (static_cast<uint32_t>(timing.highCount) << kSeHighCounterShift) |
           (static_cast<uint32_t>(timing.lowCount) << kSeLowCounterShift) |
           (static_cast<uint32_t>(timing.cycleCount) & kSeCycleCounterMask);
}

// Value for SE_GENI_M_CMD0.
inline uint32_t geniMasterCommand(uint8_t opcode, uint32_t params) {
    return (static_cast<uint32_t>(opcode) << kSeOpcodeShift) | (params & kSeParamsMask);
}

// Per-message parameter: the 7-bit address and whether the stop is stretched.
inline uint32_t geniI2cParams(uint8_t slaveAddress, bool stopStretch) {
    const uint32_t address =
        (static_cast<uint32_t>(slaveAddress) << kI2cSlaveAddressShift) & kI2cSlaveAddressMask;
    return address | (stopStretch ? kI2cParamStopStretch : 0);
}

// FIFO words carry four data bytes, least significant byte first.
constexpr size_t kGeniFifoBytesPerWord = 4;

inline uint32_t geniPackFifoWord(const uint8_t *bytes, size_t count) {
    uint32_t word = 0;
    for (size_t i = 0; bytes && i < count && i < kGeniFifoBytesPerWord; ++i)
        word |= static_cast<uint32_t>(bytes[i]) << (8 * i);
    return word;
}

inline size_t geniUnpackFifoWord(uint32_t word, uint8_t *bytes, size_t count) {
    const size_t n = count < kGeniFifoBytesPerWord ? count : kGeniFifoBytesPerWord;
    for (size_t i = 0; bytes && i < n; ++i)
        bytes[i] = static_cast<uint8_t>(word >> (8 * i));
    return bytes ? n : 0;
}

} // namespace dell7455
