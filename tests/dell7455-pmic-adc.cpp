#include "Dell7455PmicAdc.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <initializer_list>
using namespace dell7455;

static_assert(kAdcSdamVadc == 0x9000 && kAdcSdamThermalMonitor == 0x9100,
              "DSDT ADC1 and hamoa-pmics.dtsi bases");
static_assert(kAdcRegSid == 0x4f && kAdcRegConvRequest == 0xe5 && kAdcRegChannelData0 == 0x5c,
              "ADC5 Gen3 SDAM register offsets");
static_assert(kAdcRatioMax == 16384 && kAdcInvalidData == 0x8000, "ADC7 constants");
static_assert(kAdcChannelAmux1Thm == 0x44 && kAdcChannelAmux4Gpio == 0x4d, "100k pull-up channels");

namespace {

struct MockPmic {
    uint8_t regs[256] = {};
    uint32_t failReads = 0, failWrites = 0;
    uint32_t reads = 0, writes = 0;
    uint16_t lastBase = 0;
    struct Entry { uint16_t offset; uint8_t value; };
    Entry log[64] = {};
    size_t logged = 0;

    static bool read(void *context, uint16_t base, uint16_t offset, uint8_t *bytes, size_t count) {
        MockPmic &pmic = *static_cast<MockPmic *>(context);
        pmic.lastBase = base;
        if (pmic.failReads) {
            --pmic.failReads;
            return false;
        }
        if (offset + count > sizeof pmic.regs)
            return false;
        for (size_t i = 0; i < count; ++i)
            bytes[i] = pmic.regs[offset + i];
        ++pmic.reads;
        return true;
    }

    static bool write(void *context, uint16_t base, uint16_t offset, const uint8_t *bytes, size_t count) {
        MockPmic &pmic = *static_cast<MockPmic *>(context);
        pmic.lastBase = base;
        if (pmic.failWrites) {
            --pmic.failWrites;
            return false;
        }
        if (offset + count > sizeof pmic.regs)
            return false;
        for (size_t i = 0; i < count; ++i) {
            pmic.regs[offset + i] = bytes[i];
            if (pmic.logged < sizeof pmic.log / sizeof pmic.log[0])
                pmic.log[pmic.logged++] = Entry{static_cast<uint16_t>(offset + i), bytes[i]};
        }
        ++pmic.writes;
        return true;
    }

    AdcSpmiBus bus() { return AdcSpmiBus{&MockPmic::read, &MockPmic::write, this}; }

    size_t writesOf(uint16_t offset) const {
        size_t found = 0;
        for (size_t i = 0; i < logged; ++i)
            if (log[i].offset == offset)
                ++found;
        return found;
    }

    void handshakeReady() {
        regs[kAdcRegHandshake] = kAdcHandshakeReady;
        regs[kAdcRegConvRequest] = 0;
    }

    void conversionDone(uint16_t code) {
        regs[kAdcRegStatus1] = kAdcStatus1Eoc;
        regs[kAdcRegEocStatus] = kAdcEocChannel0;
        regs[kAdcRegChannelData0] = static_cast<uint8_t>(code);
        regs[kAdcRegChannelData0 + 1] = static_cast<uint8_t>(code >> 8);
    }
};

AdcChannelConfig thermistor() {
    return AdcChannelConfig{0x01, kAdcChannelAmux1Thm, kAdcCalRatiometric, 0x02, 0x01, 0x02};
}

// Host-only SPMI transaction model. The bus SID identifies the SDAM,
// independent of the sensor SID in the ADC configuration payload.
// Linux 87b69755cfd3 drivers/spmi/spmi-pmic-arb.c bounds transfers at
// eight bytes. Restrict this fixture to the single VADC peripheral.
struct VadcSpmiModel {
    MockPmic pmic;
    enum class Result { Ok, Denied, Timeout, Fault };
    Result result = Result::Ok;
    struct Transfer {
        uint16_t address;
        bool write;
        uint8_t countMinusOne;
        uint32_t words[2];
    };
    Transfer log[16] = {};
    size_t used = 0;

    bool transfer(uint32_t sid, uint16_t base, uint16_t offset,
                  uint8_t *dst, const uint8_t *src, size_t count) {
        if (sid != kAdcSpmiSid || base != kAdcSdamVadc ||
            (src == nullptr) == (dst == nullptr) ||
            count == 0 || count > 8 || offset > 256u - count ||
            used == sizeof(log) / sizeof(log[0]))
            return false;
        const auto address = static_cast<uint16_t>(base + offset);
        auto &t = log[used++];
        t = Transfer{address, src != nullptr, static_cast<uint8_t>(count - 1), {0, 0}};
        if (result != Result::Ok)
            return false;

        uint8_t bytes[8] = {};
        if (!src && !MockPmic::read(&pmic, base, offset, bytes, count))
            return false;
        for (size_t i = 0; i < count; ++i)
            t.words[i / 4] |= static_cast<uint32_t>(src ? src[i] : bytes[i]) << (8 * (i % 4));
        for (size_t i = 0; i < count; ++i)
            bytes[i] = static_cast<uint8_t>(t.words[i / 4] >> (8 * (i % 4)));
        if (src)
            return MockPmic::write(&pmic, base, offset, bytes, count);
        std::memcpy(dst, bytes, count);
        return true;
    }

    AdcSpmiBus bus() {
        return {
            [](void *ctx, uint16_t base, uint16_t off, uint8_t *p, size_t n) {
                return static_cast<VadcSpmiModel *>(ctx)->transfer(kAdcSpmiSid, base, off, p, nullptr, n);
            },
            [](void *ctx, uint16_t base, uint16_t off, const uint8_t *p, size_t n) {
                return static_cast<VadcSpmiModel *>(ctx)->transfer(kAdcSpmiSid, base, off, nullptr, p, n);
            },
            this
        };
    }
};

void testSpmiTransferBounds() {
    VadcSpmiModel m;
    uint8_t data[8] = {1, 2, 3, 0x84, 5, 6, 7, 0xff};
    for (size_t n : {size_t(0), size_t(9), static_cast<size_t>(-1)})
        assert(!m.transfer(0, 0x9000, 0, nullptr, data, n));
    assert(!m.transfer(1, 0x9000, 0, data, nullptr, 1));
    assert(!m.transfer(0, 0x9100, 0, nullptr, data, 1));
    assert(!m.transfer(0, 0x9000, 0xf9, nullptr, data, 8));
    assert(!m.transfer(0, 0x9000, 0xffff, data, nullptr, 1));
    assert(!m.transfer(0, 0x9000, 0, nullptr, nullptr, 1));
    assert(!m.transfer(0, 0x9000, 0, data, data, 1));
    assert(m.used == 0 && m.pmic.reads == 0 && m.pmic.writes == 0);
    uint8_t out[8] = {};
    for (size_t n = 1; n <= 8; ++n) {
        assert(m.transfer(0, 0x9000, 0xf8, nullptr, data, n));
        assert(m.transfer(0, 0x9000, 0xf8, out, nullptr, n));
        assert(std::memcmp(out, data, n) == 0);
        assert(m.log[m.used - 1].countMinusOne == n - 1);
    }
    assert(m.log[15].words[0] == 0x84030201u && m.log[15].words[1] == 0xff070605u);
    assert(!m.transfer(0, 0x9000, 0, out, nullptr, 1)); // Full log.
}

void testSpmiAdcSequence() {
    VadcSpmiModel m;
    Adc5Gen3Read adc(thermistor(), 0);
    m.pmic.handshakeReady();
    assert(adc.step(m.bus(), 0) == AdcStatus::Busy);
    assert(m.used == 5 && m.log[2].address == 0x904f && !m.log[2].write);
    const auto &cfg = m.log[3];
    assert(cfg.write && cfg.address == 0x904f && cfg.countMinusOne == 6);
    assert(cfg.words[0] == 0x18018001u && cfg.words[1] == 0x00024481u);
    assert(m.log[4].address == 0x90e5 && m.log[4].write);
    m.pmic.conversionDone(0x1234);
    assert(adc.step(m.bus(), 1) == AdcStatus::Done && adc.code() == 0x1234);
    assert(m.used == 11 && m.log[7].address == 0x905c && !m.log[7].write);
    assert(m.log[7].countMinusOne == 1 && m.log[7].words[0] == 0x1234);
    assert(adc.step(m.bus(), 2) == AdcStatus::Done && m.used == 11);
}

void testSpmiFailures() {
    using Result = VadcSpmiModel::Result;
    for (auto error : {Result::Denied, Result::Timeout, Result::Fault}) {
        VadcSpmiModel m;
        m.result = error;
        uint8_t value = 0x55;
        assert(!m.transfer(0, 0x9000, 0x45, &value, nullptr, 1) && value == 0x55);
        assert(!m.transfer(0, 0x9000, 0x45, nullptr, &value, 1));
        assert(m.pmic.writes == 0 && m.pmic.reads == 0);
        Adc5Gen3Read adc(thermistor(), 0);
        assert(adc.step(m.bus(), 0) == AdcStatus::BusError);
        m.result = Result::Ok;
        assert(adc.step(m.bus(), 1) == AdcStatus::BusError && m.used == 3);
    }
}

// Handshake accepted at atUs, then the seven-byte block and the conversion request.
void arm(MockPmic &pmic, Adc5Gen3Read &read, uint32_t atUs) {
    pmic.handshakeReady();
    assert(read.step(pmic.bus(), atUs) == AdcStatus::Busy);
}

void testSuccessfulConversionWritesTheDocumentedSequence() {
    MockPmic pmic;
    pmic.regs[kAdcRegDigitalParam] = 0xff;  // Fields this conversion does not set are kept.
    Adc5Gen3Read read(thermistor(), 1000);
    arm(pmic, read, 1000);
    assert(pmic.lastBase == kAdcSdamVadc);
    assert(pmic.reads == 3 && pmic.writes == 2);
    assert(pmic.regs[kAdcRegSid] == 0x01);                       // SID 1
    assert(pmic.regs[kAdcRegPeripheralChannel] == kAdcChannelConvRequest);
    assert(pmic.regs[kAdcRegTimerSelect] == kAdcTimeImmediate);
    // Kept bits 0xc0, ratiometric 0x10, decimation index 2 (0x08).
    assert(pmic.regs[kAdcRegDigitalParam] == 0xdb);
    assert(pmic.regs[kAdcRegFastAverage] == 0x81);   // enabled, one sample
    assert(pmic.regs[kAdcRegChannelSelect] == kAdcChannelAmux1Thm);
    assert(pmic.regs[kAdcRegDelayControl] == 0x02);
    assert(pmic.regs[kAdcRegConvRequest] == kAdcConvRequestReq);

    assert(read.step(pmic.bus(), 1100) == AdcStatus::Busy);  // no end of conversion yet
    pmic.conversionDone(4096);
    assert(read.step(pmic.bus(), 1200) == AdcStatus::Done);
    assert(read.status() == AdcStatus::Done && read.code() == 4096);
    // End of conversion cleared, channel request dropped, request issued.
    assert(pmic.writesOf(kAdcRegEocClear) == 1 && pmic.regs[kAdcRegEocClear] == 0x01);
    assert(pmic.regs[kAdcRegPeripheralChannel] == 0x00);
    assert(pmic.regs[kAdcRegConvRequest] == kAdcConvRequestReq);
    // Terminal: a finished conversion does nothing more.
    const uint32_t reads = pmic.reads;
    assert(read.step(pmic.bus(), 1300) == AdcStatus::Done && pmic.reads == reads);
}

void testBaseIsRoutedThroughTheBus() {
    MockPmic pmic;
    Adc5Gen3Read read(thermistor(), 0, kAdcSdamThermalMonitor);
    assert(read.step(pmic.bus(), 0) == AdcStatus::HandshakeTimeout || read.status() == AdcStatus::Busy);
    assert(pmic.lastBase == kAdcSdamThermalMonitor);
}

void testHandshakeWaitsThenTimesOut() {
    MockPmic pmic;
    pmic.regs[kAdcRegHandshake] = kAdcHandshakeBusy;
    Adc5Gen3Read busy(thermistor(), 1000);
    assert(busy.step(pmic.bus(), 1000) == AdcStatus::Busy);
    assert(busy.step(pmic.bus(), 1000 + kAdcHandshakeTimeoutUs - 1) == AdcStatus::Busy);
    assert(busy.step(pmic.bus(), 1000 + kAdcHandshakeTimeoutUs) == AdcStatus::HandshakeTimeout);
    assert(pmic.writes == 0);  // nothing is written to a device that is not ready

    // Ready but a conversion request still outstanding is also not ready.
    pmic.regs[kAdcRegHandshake] = kAdcHandshakeReady;
    pmic.regs[kAdcRegConvRequest] = kAdcConvRequestReq;
    Adc5Gen3Read outstanding(thermistor(), 0);
    assert(outstanding.step(pmic.bus(), kAdcHandshakeTimeoutUs) == AdcStatus::HandshakeTimeout);
    assert(pmic.writes == 0);
}

void testConversionTimesOut() {
    MockPmic pmic;
    Adc5Gen3Read read(thermistor(), 1000);
    arm(pmic, read, 1000);
    assert(read.step(pmic.bus(), 1001) == AdcStatus::Busy);
    assert(read.step(pmic.bus(), 1000 + kAdcConversionTimeoutUs - 1) == AdcStatus::Busy);
    assert(read.step(pmic.bus(), 1000 + kAdcConversionTimeoutUs) == AdcStatus::ConversionTimeout);
    assert(pmic.writesOf(kAdcRegEocClear) == 0);
}

// End of conversion on another channel does not finish this read.
void testAnotherChannelsEndIsIgnored() {
    MockPmic pmic;
    Adc5Gen3Read read(thermistor(), 1000);
    arm(pmic, read, 1000);
    pmic.regs[kAdcRegStatus1] = kAdcStatus1Eoc;
    pmic.regs[kAdcRegEocStatus] = 0x02;
    assert(read.step(pmic.bus(), 1001) == AdcStatus::Busy);
    assert(read.step(pmic.bus(), 1000 + kAdcConversionTimeoutUs) == AdcStatus::ConversionTimeout);
}

void testConversionFaultIsClearedAndReported() {
    MockPmic pmic;
    Adc5Gen3Read read(thermistor(), 1000);
    arm(pmic, read, 1000);
    pmic.regs[kAdcRegStatus1] = kAdcStatus1ConvFault;
    assert(read.step(pmic.bus(), 1001) == AdcStatus::ConversionFault);
    assert(pmic.writesOf(kAdcRegConvErrorClear) == 1);
    assert(pmic.regs[kAdcRegConvErrorClear] == kAdcConvErrorClearRequest);
}

void testInvalidDataIsRejectedAndStillCleared() {
    MockPmic pmic;
    Adc5Gen3Read read(thermistor(), 1000);
    arm(pmic, read, 1000);
    pmic.conversionDone(kAdcInvalidData);
    assert(read.step(pmic.bus(), 1001) == AdcStatus::InvalidData);
    assert(pmic.writesOf(kAdcRegEocClear) == 1);
}

void testBusErrorsAreTerminal() {
    MockPmic failingRead;
    failingRead.handshakeReady();
    failingRead.failReads = 1;
    Adc5Gen3Read duringHandshake(thermistor(), 0);
    assert(duringHandshake.step(failingRead.bus(), 0) == AdcStatus::BusError);
    assert(failingRead.writes == 0);

    MockPmic failingWrite;
    failingWrite.handshakeReady();
    failingWrite.failWrites = 1;
    Adc5Gen3Read duringConfigure(thermistor(), 0);
    assert(duringConfigure.step(failingWrite.bus(), 0) == AdcStatus::BusError);
    assert(duringConfigure.step(failingWrite.bus(), 1) == AdcStatus::BusError);

    MockPmic noBus;
    Adc5Gen3Read noCallbacks(thermistor(), 0);
    assert(noCallbacks.step(AdcSpmiBus{nullptr, nullptr, nullptr}, 0) == AdcStatus::BusError);
    assert(noBus.reads == 0);
}

// Synthetic table for the arithmetic only; not the PMIC thermistor curve.
const ThermistorPoint kTable[] = {
    {800000, 200000}, {400000, 50000}, {100000, 25000},
};

void testResistanceAndTemperatureConversion() {
    uint32_t ohms = 99;
    assert(adcCodeToResistance(0, ohms) && ohms == 0);
    assert(adcCodeToResistance(8192, ohms) && ohms == kAdcThermistorPullupOhms);
    assert(adcCodeToResistance(4096, ohms) && ohms == 33333);
    assert(adcCodeToResistance(16383, ohms) && ohms == 1638300000);
    ohms = 99;
    assert(!adcCodeToResistance(16384, ohms) && ohms == 0);

    int32_t milliC = 0;
    assert(!resistanceToMilliC(100000, nullptr, 3, milliC) && !milliC);
    assert(!resistanceToMilliC(100000, kTable, 0, milliC) && !milliC);
    assert(resistanceToMilliC(900000, kTable, 3, milliC) && milliC == 200000);  // above the top
    assert(resistanceToMilliC(800000, kTable, 3, milliC) && milliC == 200000);
    assert(resistanceToMilliC(600000, kTable, 3, milliC) && milliC == 125000);  // interpolated
    assert(resistanceToMilliC(400000, kTable, 3, milliC) && milliC == 50000);
    assert(resistanceToMilliC(250000, kTable, 3, milliC) && milliC == 37500);
    assert(resistanceToMilliC(100000, kTable, 3, milliC) && milliC == 25000);
    assert(resistanceToMilliC(50000, kTable, 3, milliC) && milliC == 25000);  // below the bottom
}

// Owner-supplied SYTB observations. Host fixture only, no sensor routing.
void testDellSytbCurve() {
    constexpr ThermistorPoint curve[] = {
        {4251000, -40000},
        {3004900, -35000},
        {2148900, -30000},
        {1553800, -25000},
        {1135300, -20000},
        {837800, -15000},
        {624100, -10000},
        {469100, -5000},
        {355600, 0},
        {271800, 5000},
        {209400, 10000},
        {162500, 15000},
        {127000, 20000},
        {100000, 25000},
        {79200, 30000},
        {63200, 35000},
        {50700, 40000},
        {40900, 45000},
        {33200, 50000},
        {27100, 55000},
        {22200, 60000},
        {18300, 65000},
        {15200, 70000},
        {12600, 75000},
        {10600, 80000},
        {8890, 85000},
        {7500, 90000},
        {6360, 95000},
        {5410, 100000},
        {4620, 105000},
        {3970, 110000},
        {3420, 115000},
        {2950, 120000},
        {2560, 125000},
    };
    constexpr size_t n = sizeof(curve) / sizeof(curve[0]);
    static_assert(n == 34, "complete SYTB fixture");
    int32_t temp = 0;
    for (size_t i = 0; i < n; ++i) {
        const int32_t expected = (static_cast<int32_t>(i) - 8) * 5000;
        assert(resistanceToMilliC(curve[i].ohms, curve, n, temp));
        assert(temp == expected);
        if (i + 1 == n)
            break;
        assert(curve[i].ohms > curve[i + 1].ohms);
        const uint32_t mid = (curve[i].ohms + curve[i + 1].ohms) / 2;
        assert(resistanceToMilliC(mid, curve, n, temp));
        assert(temp == expected + 2500);
    }
    // Exercise the existing model's endpoint clamping, not a hardware policy.
    assert(resistanceToMilliC(4251001, curve, n, temp) && temp == -40000);
    assert(resistanceToMilliC(2559, curve, n, temp) && temp == 125000);
    uint32_t ohms = 0;
    assert(adcCodeToResistance(8192, ohms) && ohms == 100000);
    assert(resistanceToMilliC(ohms, curve, n, temp) && temp == 25000);
}

} // namespace

int main() {
    testSpmiTransferBounds();
    testSpmiAdcSequence();
    testSpmiFailures();
    testSuccessfulConversionWritesTheDocumentedSequence();
    testBaseIsRoutedThroughTheBus();
    testHandshakeWaitsThenTimesOut();
    testConversionTimesOut();
    testAnotherChannelsEndIsIgnored();
    testConversionFaultIsClearedAndReported();
    testInvalidDataIsRejectedAndStillCleared();
    testBusErrorsAreTerminal();
    testResistanceAndTemperatureConversion();
    testDellSytbCurve();
    std::puts("Dell 7455 PMIC ADC5 Gen3 model tests passed");
}
