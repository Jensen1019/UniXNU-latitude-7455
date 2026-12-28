#include "Dell7455ThermalMap.h"
#include "Dell7455EcProtocol.h"
#include "Dell7455ThermalReporter.h"
#include <cassert>
#include <cstdio>
#include <cstring>
using namespace dell7455;

static_assert(kEcI2cAddress == 0x3b && kEcI2cHz == 100000,
              "ECDV: 7-bit 0x3b at 100 kHz");
static_assert(kEcI2cBase == 0x00b94000 && kEcI2cIrq == 619,
              "I2C6 QUP_0_SE_5 resources");
static_assert(kEcTemperatureFrameBytes == 6, "STMP carries six payload bytes");
static_assert(kEcClass == 0xfb && kEcTemperatureCommand == 0x20 &&
              kEcTemperatureSubcommand == 0x02, "STMP command bytes");
static_assert(kEcFanRpmCommand == 0x22 && kEcFanIndexMask == 0x0f,
              "RFAN command bytes");
static_assert(kEcFanRpmAmlBufferBytes == 5, "RFAN readback buffer with header");
static_assert(ThermalReportPolicy{}.periodMs == 100, "Linux poll cadence");
static_assert(ThermalReportPolicy{}.staleAfterMs == 1000,
              "design assumption, not an EC measurement");
static_assert(ThermalReportPolicy{}.deciMin == 1, "zero is never a reportable reading");

namespace {

constexpr uint32_t kPeriod = ThermalReportPolicy{}.periodMs;
using Frame = uint8_t[kEcTemperatureFrameBytes];

struct MockSink {
    Frame frames[64] = {};
    size_t count = 0;
    uint32_t failNext = 0;
    uint32_t attempts = 0;

    static bool send(void *context, const uint8_t *frame, size_t bytes) {
        MockSink &sink = *static_cast<MockSink *>(context);
        assert(bytes == kEcTemperatureFrameBytes);
        ++sink.attempts;
        if (sink.failNext) {
            --sink.failNext;
            return false;
        }
        assert(sink.count < sizeof sink.frames / sizeof sink.frames[0]);
        std::memcpy(sink.frames[sink.count++], frame, bytes);
        return true;
    }

    ThermalReportSink api() { return ThermalReportSink{&MockSink::send, this}; }

    size_t countFor(uint8_t id) const {
        size_t found = 0;
        for (size_t i = 0; i < count; ++i)
            if (frames[i][2] == id)
                ++found;
        return found;
    }
};

bool same(const uint8_t *frame, const Frame &expected) {
    return std::memcmp(frame, expected, kEcTemperatureFrameBytes) == 0;
}

// Arms the cadence and then advances in whole report periods.
size_t run(ThermalReporter &reporter, MockSink &sink, uint32_t fromMs,
           uint32_t periods) {
    size_t offered = 0;
    for (uint32_t i = 0; i <= periods; ++i) {
        const size_t n = reporter.tick(fromMs + i * kPeriod, sink.api());
        if (i)
            offered += n;
    }
    return offered;
}

void testTemperatureReportFrame() {
    uint8_t out[kEcTemperatureFrameBytes] = {};
    assert(encodeTemperatureReport(0x03, 456, out, sizeof out));
    const Frame expected456 = {0xfb, 0x20, 0x03, 0x02, 0xc8, 0x01};
    assert(same(out, expected456));
    assert(encodeTemperatureReport(0x02, -55, out, sizeof out));
    const Frame expectedMinus55 = {0xfb, 0x20, 0x02, 0x02, 0xc9, 0xff};
    assert(same(out, expectedMinus55));
    assert(encodeTemperatureReport(0x08, 1500, out, sizeof out));
    const Frame expected1500 = {0xfb, 0x20, 0x08, 0x02, 0xdc, 0x05};
    assert(same(out, expected1500));
    assert(!encodeTemperatureReport(0x03, 456, nullptr, sizeof out));
    assert(!encodeTemperatureReport(0x03, 456, out, kEcTemperatureFrameBytes - 1));
    assert(!encodeTemperatureReport(0, 456, out, sizeof out));
}

void testFanRpmFrames() {
    uint8_t request[kEcFanRpmRequestBytes] = {};
    assert(encodeFanRpmRequest(0x1a, request, sizeof request));
    const uint8_t expectedRequest[kEcFanRpmRequestBytes] = {0xfb, 0x22, 0x0a};
    assert(std::memcmp(request, expectedRequest, sizeof request) == 0);
    assert(!encodeFanRpmRequest(1, nullptr, sizeof request));
    assert(!encodeFanRpmRequest(1, request, sizeof request - 1));

    // Wire layout. Neither layout has been seen on this board.
    uint16_t rpm = 0;
    uint8_t status = 0;
    const uint8_t wire[kEcFanRpmReplyBytes] = {0x00, 0x34, 0x12};
    assert(decodeFanRpmReply(wire, sizeof wire, rpm, status) && rpm == 0x1234 && !status);
    const uint8_t failed[kEcFanRpmReplyBytes] = {0x11, 0x00, 0x00};
    rpm = 99;
    assert(!decodeFanRpmReply(failed, sizeof failed, rpm, status) && status == 0x11);
    assert(!decodeFanRpmReply(wire, sizeof wire - 1, rpm, status) && !status);
    assert(!decodeFanRpmReply(nullptr, sizeof wire, rpm, status));

    // ACPI buffer layout: pad, length, then the three wire bytes.
    const uint8_t aml[kEcFanRpmAmlBufferBytes] = {0x00, 0x03, 0x00, 0x34, 0x12};
    assert(decodeFanRpmAmlBuffer(aml, sizeof aml, rpm, status) && rpm == 0x1234 && !status);
    const uint8_t amlError[kEcFanRpmAmlBufferBytes] = {0x00, 0x03, 0x11, 0x00, 0x00};
    assert(!decodeFanRpmAmlBuffer(amlError, sizeof amlError, rpm, status) && status == 0x11);
    // A set pad byte is what the DSDT itself treats as an error.
    const uint8_t padSet[kEcFanRpmAmlBufferBytes] = {0x02, 0x03, 0x00, 0x34, 0x12};
    assert(!decodeFanRpmAmlBuffer(padSet, sizeof padSet, rpm, status) && !status);
    const uint8_t badLength[kEcFanRpmAmlBufferBytes] = {0x00, 0x04, 0x00, 0x34, 0x12};
    assert(!decodeFanRpmAmlBuffer(badLength, sizeof badLength, rpm, status));
    assert(!decodeFanRpmAmlBuffer(aml, sizeof aml - 1, rpm, status));
    assert(!decodeFanRpmAmlBuffer(nullptr, sizeof aml, rpm, status));
}

void testDellThermalEvidence() {
    constexpr uint8_t channels[] = {0x4a, 0x4b, 0x44, 0x45, 0x46, 0x47, 0x48};
    static_assert(sizeof(kThermalRoutes) / sizeof(kThermalRoutes[0]) == 7);
    uint8_t verified[kThermalMaxThermistors] = {};
    size_t count = 0;
    for (size_t i = 0; i < 7; ++i) {
        const auto &r = kThermalRoutes[i];
        assert(r.ecId == i + 2 && r.zone == i + 71 && r.sysTherm == i + 1);
        assert(r.qcomDevice == 0x0c5e + i && r.uid == 1);
        assert(r.candidateChannel == channels[i]);
        assert(r.observedInWindows == (i < 6));
        assert(observedThermalZone(r.qcomDevice, 1) == (i < 6 ? &r : nullptr));
        assert(!observedThermalZone(r.qcomDevice, 0));
        assert(!observedThermalZone(r.qcomDevice, 257));
        if (hasVerifiedThermalSource(r.ecId))
            verified[count++] = r.ecId;
    }
    assert(!observedThermalZone(0x0c5a, 1));
    assert(!observedThermalZone(0x0c65, 1));
    assert(!hasVerifiedThermalSource(1) && count == 0);
    ThermalReporter reporter(verified, count);
    MockSink sink;
    for (const auto &r : kThermalRoutes)
        reporter.update(r.ecId, 350, 0);
    assert(reporter.tick(0, sink.api()) == 0);
    assert(reporter.tick(kPeriod, sink.api()) == 0);
    assert(sink.attempts == 0);
}

void testSilentWithoutVerifiedMapping() {
    ThermalReporter none(nullptr, 0);
    assert(none.mappedCount() == 0 && !none.mapped(0x03));
    none.update(0x03, 450, 0);
    MockSink sink;
    assert(none.tick(0, sink.api()) == 0 && none.tick(kPeriod, sink.api()) == 0);
    assert(sink.attempts == 0 && none.state(100) == ThermalState::Idle);

    const uint8_t mapped[] = {0x03};
    ThermalReporter only3(mapped, 1);
    only3.update(0x04, 450, 0);
    assert(run(only3, sink, 0, 3) == 0);
    assert(sink.count == 0 && only3.state(300) == ThermalState::Idle);
}

void testReportsOnlyValidFreshMappedReadings() {
    const uint8_t mapped[] = {0x03, 0x05};
    ThermalReporter reporter(mapped, 2);
    reporter.update(0x03, 456, 0);
    reporter.update(0x05, 455, 0);
    MockSink sink;
    assert(reporter.tick(0, sink.api()) == 0);  // first call only arms
    assert(reporter.tick(kPeriod, sink.api()) == 2);
    assert(sink.count == 2 && sink.countFor(0x03) == 1 && sink.countFor(0x05) == 1);
    const Frame id3 = {0xfb, 0x20, 0x03, 0x02, 0xc8, 0x01};
    const Frame id5 = {0xfb, 0x20, 0x05, 0x02, 0xc7, 0x01};
    assert(same(sink.frames[0], id3) && same(sink.frames[1], id5));
    assert(reporter.state(100) == ThermalState::Reporting && reporter.fullyDelivered(100));
    assert(reporter.lastFullDeliveryMs() == 100);
    uint32_t since = 0;
    assert(!reporter.notFullyDeliveredSince(150, since) && since == kThermalNeverMs);

    assert(reporter.tick(150, sink.api()) == 0);  // 50 ms: too soon
    assert(reporter.tick(199, sink.api()) == 0 && sink.attempts == 2);
    assert(reporter.tick(200, sink.api()) == 2);
    assert(sink.attempts == 4 && sink.count == 4);
}

// Valid data with a failing transport is not Reporting: the EC is told nothing.
void testReportingNeedsSuccessfulDelivery() {
    const uint8_t mapped[] = {0x03};
    ThermalReporter reporter(mapped, 1);
    reporter.update(0x03, 456, 0);
    MockSink sink;
    sink.failNext = 1;
    assert(reporter.tick(0, sink.api()) == 0);
    assert(reporter.tick(kPeriod, sink.api()) == 1);
    assert(sink.count == 0 && sink.attempts == 1);
    assert(reporter.state(100) == ThermalState::Blind);
    assert(!reporter.fullyDelivered(100));
    assert(reporter.lastFullDeliveryMs() == kThermalNeverMs);
    uint32_t since = 0;
    assert(!reporter.notFullyDeliveredSince(100, since));
    assert(reporter.tick(200, sink.api()) == 1);
    assert(reporter.state(200) == ThermalState::Reporting && sink.count == 1);
    assert(reporter.lastFullDeliveryMs() == 200);
}

// Reporting means delivered within the last two periods. Without new ticks
// the delivery lapses even though the reading is still fresh.
void testDeliveryLapsesWithoutTicks() {
    const uint8_t mapped[] = {0x03};
    ThermalReporter reporter(mapped, 1);
    reporter.update(0x03, 456, 0);
    MockSink sink;
    assert(reporter.tick(0, sink.api()) == 0 && reporter.tick(kPeriod, sink.api()) == 1);
    assert(reporter.state(299) == ThermalState::Reporting);
    assert(reporter.state(300) == ThermalState::Reporting);
    assert(reporter.state(301) == ThermalState::Blind);
    assert(reporter.tick(400, sink.api()) == 1);
    assert(reporter.state(400) == ThermalState::Reporting);
}

// Degraded and Blind carry the time since the last full delivery, so a caller
// can escalate instead of assuming the EC copes with a partial picture.
void testNotFullyDeliveredSinceTracksAnOutage() {
    const uint8_t mapped[] = {0x03};
    ThermalReporter reporter(mapped, 1);
    reporter.update(0x03, 456, 0);
    MockSink sink;
    assert(reporter.tick(0, sink.api()) == 0 && reporter.tick(kPeriod, sink.api()) == 1);
    sink.failNext = 1;
    assert(reporter.tick(200, sink.api()) == 1);
    assert(reporter.state(200) == ThermalState::Blind);
    uint32_t since = 0;
    assert(reporter.notFullyDeliveredSince(250, since) && since == 200);
    assert(reporter.lastFullDeliveryMs() == 100);
    assert(reporter.tick(300, sink.api()) == 1);
    assert(reporter.state(300) == ThermalState::Reporting);
    assert(!reporter.notFullyDeliveredSince(300, since));
    assert(reporter.lastFullDeliveryMs() == 300);
}

void testRejectsImplausibleReadings() {
    const uint8_t mapped[] = {0x03};
    const int16_t rejected[] = {0, -5, 1501, -32768, 32767};
    for (int16_t value : rejected) {
        ThermalReporter reporter(mapped, 1);
        reporter.update(0x03, value, 0);
        MockSink sink;
        assert(run(reporter, sink, 0, 2) == 0 && sink.attempts == 0);
        assert(reporter.state(200) == ThermalState::Idle);
    }
    ThermalReporter reporter(mapped, 1);
    reporter.update(0x03, 1, 0);
    MockSink sink;
    assert(reporter.tick(0, sink.api()) == 0);
    assert(reporter.tick(kPeriod, sink.api()) == 1);
    const Frame low = {0xfb, 0x20, 0x03, 0x02, 0x01, 0x00};
    assert(same(sink.frames[0], low));
    // The hottest plausible reading goes through unclamped.
    reporter.update(0x03, 1500, 200);
    assert(reporter.tick(300, sink.api()) == 1);
    const Frame high = {0xfb, 0x20, 0x03, 0x02, 0xdc, 0x05};
    assert(same(sink.frames[1], high));
    assert(reporter.state(300) == ThermalState::Reporting);
}

void testFailedReadBlanksSensorInsteadOfSubstituting() {
    const uint8_t mapped[] = {0x03, 0x05};
    ThermalReporter reporter(mapped, 2);
    reporter.update(0x03, 456, 0);
    reporter.update(0x05, 455, 0);
    MockSink sink;
    assert(run(reporter, sink, 0, 1) == 2);
    reporter.update(0x03, 0, 100);  // a failed ADC read
    assert(reporter.state(100) == ThermalState::Degraded);
    assert(reporter.tick(200, sink.api()) == 1);
    assert(sink.count == 3 && sink.frames[2][2] == 0x05);
    assert(sink.countFor(0x03) == 1);
    uint32_t since = 0;
    assert(reporter.notFullyDeliveredSince(200, since) && since == 100);
    reporter.update(0x05, 0, 150);
    assert(reporter.state(200) == ThermalState::Blind);
    assert(reporter.notFullyDeliveredSince(200, since) && since == 100);
    assert(reporter.tick(300, sink.api()) == 0 && sink.count == 3);
}

// A reading stops being sent once it is older than the staleness window, and
// the sensor stops counting as delivered at the same moment.
void testStaleReadingsStopBeingDelivered() {
    const uint8_t mapped[] = {0x03};
    ThermalReporter reporter(mapped, 1);
    reporter.update(0x03, 456, 0);
    MockSink sink;
    assert(reporter.tick(0, sink.api()) == 0);  // first call only arms
    size_t sent = 0;
    for (uint32_t t = kPeriod; t <= 1000; t += kPeriod)
        sent += reporter.tick(t, sink.api());
    assert(sent == 10);  // 100 through 1000, the last still inside the 1000 ms window
    assert(reporter.state(1000) == ThermalState::Reporting);
    assert(reporter.tick(1100, sink.api()) == 0);  // the reading taken at 0 is now stale
    assert(reporter.state(1100) == ThermalState::Blind);
    uint32_t since = 0;
    assert(reporter.notFullyDeliveredSince(1100, since) && since == 1100);
}

// The staleness window is a policy value, not a property of the EC.
void testStalenessWindowIsAPolicyValue() {
    const uint8_t mapped[] = {0x03};
    ThermalReportPolicy policy;
    policy.staleAfterMs = 200;
    ThermalReporter shortWindow(mapped, 1, policy);
    shortWindow.update(0x03, 456, 0);
    MockSink sink;
    assert(shortWindow.tick(0, sink.api()) == 0);
    assert(shortWindow.tick(100, sink.api()) == 1 && shortWindow.tick(200, sink.api()) == 1);
    assert(shortWindow.tick(300, sink.api()) == 0);
    assert(shortWindow.state(300) == ThermalState::Blind);
    assert(shortWindow.tick(500, sink.api()) == 0);
    assert(shortWindow.state(500) == ThermalState::Blind);

    ThermalReporter defaultWindow(mapped, 1);
    defaultWindow.update(0x03, 456, 0);
    assert(defaultWindow.tick(0, sink.api()) == 0);
    assert(defaultWindow.tick(300, sink.api()) == 1);
}

void testInvalidPolicyIsInert() {
    const uint8_t mapped[] = {0x03};
    ThermalReportPolicy policy;
    policy.periodMs = 0;
    ThermalReporter zeroPeriod(mapped, 1, policy);
    assert(!zeroPeriod.valid() && zeroPeriod.mappedCount() == 0);
    zeroPeriod.update(0x03, 450, 0);
    MockSink sink;
    assert(zeroPeriod.tick(0, sink.api()) == 0 && zeroPeriod.tick(100, sink.api()) == 0);
    assert(sink.attempts == 0 && zeroPeriod.state(100) == ThermalState::Idle);

    policy.periodMs = 100;
    policy.staleAfterMs = 50;
    ThermalReporter shortStale(mapped, 1, policy);
    assert(!shortStale.valid() && shortStale.mappedCount() == 0);

    ThermalReportPolicy inverted;
    inverted.deciMin = 2;
    inverted.deciMax = 1;
    ThermalReporter invertedRange(mapped, 1, inverted);
    assert(!invertedRange.valid() && invertedRange.mappedCount() == 0);
}

void testClockMovingBackwardsResyncsWithoutSending() {
    const uint8_t mapped[] = {0x03};
    ThermalReporter reporter(mapped, 1);
    reporter.update(0x03, 456, 0);
    MockSink sink;
    assert(run(reporter, sink, 0, 2) == 2);
    assert(reporter.tick(50, sink.api()) == 0 && sink.attempts == 2);
    reporter.update(0x03, 456, 150);
    assert(reporter.tick(150, sink.api()) == 1);
    assert(sink.count == 3 && sink.attempts == 3);
}

// SendFault is reported on its own, whatever the sensors read.
void testSendFaultIsIndependentOfData() {
    const uint8_t mapped[] = {0x03};
    ThermalReporter reporter(mapped, 1);
    reporter.update(0x03, 456, 0);
    MockSink sink;
    sink.failNext = ThermalReportPolicy{}.maxSendFailures;
    assert(reporter.tick(0, sink.api()) == 0);
    assert(reporter.tick(100, sink.api()) == 1);
    assert(reporter.consecutiveFailures(0x03) == 1 && !reporter.sendFault());
    assert(reporter.tick(200, sink.api()) == 1 && reporter.tick(300, sink.api()) == 1);
    assert(reporter.consecutiveFailures(0x03) == 3 && !reporter.sendFault());
    assert(reporter.tick(400, sink.api()) == 1 && reporter.tick(500, sink.api()) == 1);
    assert(reporter.consecutiveFailures(0x03) == ThermalReportPolicy{}.maxSendFailures);
    assert(reporter.sendFault() && sink.count == 0);
    assert(reporter.state(500) == ThermalState::SendFault);
    assert(reporter.tick(600, sink.api()) == 1);
    assert(reporter.consecutiveFailures(0x03) == 0 && !reporter.sendFault());
    assert(sink.count == 1 && reporter.state(600) == ThermalState::Reporting);
    assert(reporter.consecutiveFailures(0x04) == 0);
}

void testMappingIsBoundedAndDeduplicated() {
    const uint8_t duplicates[] = {0x03, 0x03, 0, 0x05, 0x03};
    ThermalReporter reporter(duplicates, 5);
    assert(reporter.mappedCount() == 2 && !reporter.mapped(0));
    const uint8_t nine[] = {1, 2, 3, 4, 5, 6, 7, 8, 9};
    ThermalReporter capped(nine, 9);
    assert(capped.mappedCount() == kThermalMaxThermistors);
    assert(capped.mapped(8) && !capped.mapped(9));
}

void testMissingSinkIsBlindThenASendFault() {
    const uint8_t mapped[] = {0x03};
    ThermalReporter reporter(mapped, 1);
    reporter.update(0x03, 456, 0);
    const ThermalReportSink none = {nullptr, nullptr};
    assert(reporter.tick(0, none) == 0 && reporter.tick(100, none) == 1);
    assert(reporter.state(100) == ThermalState::Blind);
    assert(reporter.consecutiveFailures(0x03) == 1);
    for (uint32_t t = 200; t <= 500; t += kPeriod)
        assert(reporter.tick(t, none) == 1);
    assert(reporter.state(500) == ThermalState::SendFault);
}

} // namespace

int main() {
    testTemperatureReportFrame();
    testFanRpmFrames();
    testDellThermalEvidence();
    testSilentWithoutVerifiedMapping();
    testReportsOnlyValidFreshMappedReadings();
    testReportingNeedsSuccessfulDelivery();
    testDeliveryLapsesWithoutTicks();
    testNotFullyDeliveredSinceTracksAnOutage();
    testRejectsImplausibleReadings();
    testFailedReadBlanksSensorInsteadOfSubstituting();
    testStaleReadingsStopBeingDelivered();
    testStalenessWindowIsAPolicyValue();
    testInvalidPolicyIsInert();
    testClockMovingBackwardsResyncsWithoutSending();
    testSendFaultIsIndependentOfData();
    testMappingIsBoundedAndDeduplicated();
    testMissingSinkIsBlindThenASendFault();
    std::puts("Dell 7455 EC framing and thermal reporter tests passed");
}
