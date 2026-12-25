#pragma once
#include <stddef.h>
#include <stdint.h>

namespace dell7455 {
// PMIC5 Gen3 ADC (ADC5 Gen3), modelled on Linux v7.4: the drivers
// qcom-spmi-adc5-gen3, qcom-vadc-common and spmi-pmic-arb, and the device tree
// hamoa-pmics.dtsi. This is a model only. Every register access goes through
// the caller's bus callbacks, nothing here touches SPMI, no kernel source
// includes it, and no PMIC register has ever been accessed from macOS.
//
// The register offsets and the conversion sequence are facts taken from that
// source, which is GPL-2.0. This file is an independent implementation under
// this repository's licence and reproduces none of it. The 100k thermistor
// table is not reproduced either: pass one in at integration time.
//
// Owner DSDT ADC1 (QCOM0C11) depends on SPMI and PMIC and declares two SPMI
// resources whose bases decode to 0x9000 and 0x9100. hamoa-pmics.dtsi agrees:
// reg <0x9000>, <0x9100>, SPMI peripheral 0x90 and 0x91 on SID 0, IRQ 1.
//
// Ownership: the Linux driver shares its interrupt with the ADC thermal
// monitoring driver and serialises conversions with a lock. Which software
// owns these registers while Windows runs is not established here, and under
// macOS nothing else uses them. Access remains disabled until the owner
// authorises a hardware step.

constexpr uint16_t kAdcSdamVadc = 0x9000;            // Conversions. Linux ADC5_GEN3_VADC_SDAM.
constexpr uint16_t kAdcSdamThermalMonitor = 0x9100;  // Thermal monitoring SDAM; not used here.
constexpr uint8_t kAdcSpmiSid = 0x00;                // PMK8550.
constexpr uint8_t kAdcSpmiPeripheral = 0x90;
constexpr uint8_t kAdcSpmiIrq = 1;

constexpr uint16_t kAdcRegHandshake = 0x45;
constexpr uint8_t kAdcHandshakeBusy = 0x80;
constexpr uint8_t kAdcHandshakeReady = 0x01;
constexpr uint16_t kAdcRegStatus1 = 0x46;
constexpr uint8_t kAdcStatus1ConvFault = 0x80;
constexpr uint8_t kAdcStatus1Eoc = 0x01;
constexpr uint16_t kAdcRegEocStatus = 0x4a;
constexpr uint8_t kAdcEocChannel0 = 0x01;
constexpr uint16_t kAdcRegEocClear = 0x4b;
constexpr uint16_t kAdcRegConvErrorClear = 0x4e;
constexpr uint8_t kAdcConvErrorClearRequest = 0x01;
constexpr uint16_t kAdcRegSid = 0x4f;  // Start of the seven-byte configuration block.
constexpr uint8_t kAdcConfigBytes = 7;
constexpr uint8_t kAdcSidMask = 0x0f;
constexpr uint16_t kAdcRegPeripheralChannel = 0x50;
constexpr uint8_t kAdcChannelConvRequest = 0x80;
constexpr uint16_t kAdcRegTimerSelect = 0x51;
constexpr uint8_t kAdcTimeImmediate = 0x01;
constexpr uint16_t kAdcRegDigitalParam = 0x52;
constexpr uint8_t kAdcCalSelectShift = 4;
constexpr uint8_t kAdcCalSelectMask = 0x30;
constexpr uint8_t kAdcDecimationShift = 2;
constexpr uint8_t kAdcDecimationMask = 0x0c;
constexpr uint16_t kAdcRegFastAverage = 0x53;
constexpr uint8_t kAdcFastAverageEnable = 0x80;
constexpr uint8_t kAdcFastAverageSamplesMask = 0x07;
constexpr uint16_t kAdcRegChannelSelect = 0x54;
constexpr uint16_t kAdcRegDelayControl = 0x55;
constexpr uint8_t kAdcHwSettleDelayMask = 0x0f;
constexpr uint16_t kAdcRegChannelData0 = 0x5c;  // Two bytes per channel.
constexpr uint16_t kAdcRegConvRequest = 0xe5;
constexpr uint8_t kAdcConvRequestReq = 0x01;
constexpr uint16_t kAdcInvalidData = 0x8000;

// Linux: up to 15 ms for the handshake (150 polls of 100 us) and 501 ms for a conversion.
constexpr uint32_t kAdcHandshakeTimeoutUs = 15000;
constexpr uint32_t kAdcConversionTimeoutUs = 501000;

// Channel numbers on the PMIC that owns the thermistors (SID 1 in the device tree).
constexpr uint8_t kAdcChannelDieTemp = 0x03;
constexpr uint8_t kAdcChannelAmux1Thm = 0x44;
constexpr uint8_t kAdcChannelAmux6Thm = 0x49;
constexpr uint8_t kAdcChannelAmux1Gpio = 0x4a;
constexpr uint8_t kAdcChannelAmux4Gpio = 0x4d;
constexpr uint8_t kAdcCalRatiometric = 1;  // Used by the thermistor channels.
constexpr uint8_t kAdcCalAbsolute = 2;

// Ratiometric conversion of a 100k pull-up channel.
constexpr uint32_t kAdcThermistorPullupOhms = 100000;
constexpr uint32_t kAdcRatioMax = 1u << 14;

struct AdcSpmiBus {
    // Return false when the SPMI transfer fails. Offsets are relative to the SDAM base.
    bool (*read)(void *context, uint16_t sdamBase, uint16_t offset, uint8_t *bytes, size_t count);
    bool (*write)(void *context, uint16_t sdamBase, uint16_t offset, const uint8_t *bytes, size_t count);
    void *context;
};

struct AdcChannelConfig {
    uint8_t sid;              // Four bits.
    uint8_t channel;          // ADC5_GEN3 channel number.
    uint8_t calMethod;        // kAdcCalRatiometric or kAdcCalAbsolute.
    uint8_t decimation;       // Two bits: index into the decimation ratios.
    uint8_t averageSamples;  // Three bits.
    uint8_t hwSettle;        // Four bits.
};

enum class AdcStatus { Busy, Done, BusError, HandshakeTimeout, ConversionTimeout, ConversionFault, InvalidData };

// One immediate conversion on channel 0 of the VADC SDAM. Call step() with the
// current time until it returns anything but Busy. Every terminal state is
// final; construct a new object for the next conversion.
class Adc5Gen3Read {
public:
    explicit Adc5Gen3Read(const AdcChannelConfig &config, uint32_t startedAtUs,
                         uint16_t sdamBase = kAdcSdamVadc)
        : config_(config), sdamBase_(sdamBase), startedAtUs_(startedAtUs) {}

    AdcStatus step(const AdcSpmiBus &bus, uint32_t nowUs) {
        if (done_ != AdcStatus::Busy)
            return done_;
        if (!bus.read || !bus.write)
            return finish(AdcStatus::BusError);
        if (!configured_) {
            uint8_t status = 0, request = 1;
            if (!read(bus, kAdcRegHandshake, &status) || !read(bus, kAdcRegConvRequest, &request))
                return finish(AdcStatus::BusError);
            if (status != kAdcHandshakeReady || request != 0) {
                if (nowUs - startedAtUs_ >= kAdcHandshakeTimeoutUs)
                    return finish(AdcStatus::HandshakeTimeout);
                return AdcStatus::Busy;
            }
            if (!configure(bus) || !write(bus, kAdcRegConvRequest, kAdcConvRequestReq))
                return finish(AdcStatus::BusError);
            configured_ = true;
            requestedAtUs_ = nowUs;
            return AdcStatus::Busy;
        }
        uint8_t status = 0, eoc = 0;
        if (!read(bus, kAdcRegStatus1, &status) || !read(bus, kAdcRegEocStatus, &eoc))
            return finish(AdcStatus::BusError);
        if (status & kAdcStatus1ConvFault) {
            // Leave the device in a state that accepts the next conversion.
            write(bus, kAdcRegConvErrorClear, kAdcConvErrorClearRequest);
            return finish(AdcStatus::ConversionFault);
        }
        if (!(status & kAdcStatus1Eoc) || !(eoc & kAdcEocChannel0)) {
            if (nowUs - requestedAtUs_ >= kAdcConversionTimeoutUs)
                return finish(AdcStatus::ConversionTimeout);
            return AdcStatus::Busy;
        }
        uint8_t data[2] = {};
        if (!read(bus, kAdcRegChannelData0, data, sizeof data))
            return finish(AdcStatus::BusError);
        code_ = static_cast<uint16_t>(data[0] | (static_cast<uint16_t>(data[1]) << 8));
        // End of conversion: clear the status, drop the channel request, issue the clearing request.
        const bool cleared = write(bus, kAdcRegEocClear, 0x01) &&
                             write(bus, kAdcRegPeripheralChannel, 0x00) &&
                             write(bus, kAdcRegConvRequest, kAdcConvRequestReq);
        if (!cleared)
            return finish(AdcStatus::BusError);
        return finish(code_ == kAdcInvalidData ? AdcStatus::InvalidData : AdcStatus::Done);
    }

    AdcStatus status() const { return done_; }
    uint16_t code() const { return code_; }

private:
    AdcStatus finish(AdcStatus status) {
        done_ = status;
        return status;
    }

    bool read(const AdcSpmiBus &bus, uint16_t offset, uint8_t *bytes, size_t count = 1) {
        return bus.read(bus.context, sdamBase_, offset, bytes, count);
    }

    bool write(const AdcSpmiBus &bus, uint16_t offset, uint8_t value) {
        return bus.write(bus.context, sdamBase_, offset, &value, 1);
    }

    // Reads the block first because the digital parameter byte keeps fields
    // this conversion does not set.
    bool configure(const AdcSpmiBus &bus) {
        uint8_t block[kAdcConfigBytes] = {};
        if (!read(bus, kAdcRegSid, block, sizeof block))
            return false;
        block[0] = static_cast<uint8_t>(config_.sid & kAdcSidMask);
        block[1] = kAdcChannelConvRequest;  // Channel 0: the immediate conversion.
        block[2] = kAdcTimeImmediate;
        block[3] = static_cast<uint8_t>((block[3] & ~(kAdcCalSelectMask | kAdcDecimationMask)) |
                                        ((config_.calMethod << kAdcCalSelectShift) & kAdcCalSelectMask) |
                                        ((config_.decimation << kAdcDecimationShift) & kAdcDecimationMask));
        block[4] = static_cast<uint8_t>(kAdcFastAverageEnable |
                                        (config_.averageSamples & kAdcFastAverageSamplesMask));
        block[5] = config_.channel;
        block[6] = static_cast<uint8_t>(config_.hwSettle & kAdcHwSettleDelayMask);
        return bus.write(bus.context, sdamBase_, kAdcRegSid, block, sizeof block);
    }

    AdcChannelConfig config_;
    uint16_t sdamBase_;
    uint32_t startedAtUs_;
    uint32_t requestedAtUs_ = 0;
    uint16_t code_ = 0;
    AdcStatus done_ = AdcStatus::Busy;
    bool configured_ = false;
};

// Ratiometric: the code divides the pull-up resistance. At or above the ratio
// maximum the divider is open and there is no reading.
inline bool adcCodeToResistance(uint16_t code, uint32_t &ohms) {
    ohms = 0;
    if (code >= kAdcRatioMax)
        return false;
    ohms = static_cast<uint32_t>(static_cast<uint64_t>(code) * kAdcThermistorPullupOhms /
                                 (kAdcRatioMax - code));
    return true;
}

struct ThermistorPoint {
    uint32_t ohms;     // Decreasing from row to row.
    int32_t milliC;
};

// Linear interpolation on a resistance table sorted by decreasing resistance.
// Values beyond the ends take the end value, as the Linux table lookup does.
inline bool resistanceToMilliC(uint32_t ohms, const ThermistorPoint *table, size_t count,
                               int32_t &milliC) {
    milliC = 0;
    if (!table || !count)
        return false;
    size_t i = 0;
    while (i < count && table[i].ohms > ohms)
        ++i;
    if (i == 0) {
        milliC = table[0].milliC;
        return true;
    }
    if (i == count) {
        milliC = table[count - 1].milliC;
        return true;
    }
    const int64_t above = table[i - 1].milliC, below = table[i].milliC;
    const int64_t span = static_cast<int64_t>(table[i - 1].ohms) - table[i].ohms;
    milliC = static_cast<int32_t>(above + (below - above) * (static_cast<int64_t>(table[i - 1].ohms) - ohms) / span);
    return true;
}
} // namespace dell7455
