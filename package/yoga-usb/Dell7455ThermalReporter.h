#pragma once
#include "Dell7455EcProtocol.h"

namespace dell7455 {

// Reporting policy for the fan EC. Pure logic over a caller-supplied sink, so
// host tests drive it with a mock. Nothing in the kernel constructs it and
// nothing here reaches hardware.
//
// The reporter never invents a temperature. A frame is emitted only for a
// thermistor that is explicitly mapped and whose latest reading is valid and
// fresh. A failed read blanks that sensor instead of substituting a default,
// because a made-up cool value would mislead the EC's own protection. Real
// high readings are passed through unclamped for the same reason.
//
// Each value below is marked evidence or design assumption. A design
// assumption is not a measured property of the EC and must be revisited once
// the EC has been observed on this board.
struct ThermalReportPolicy {
    // Evidence: the Linux driver polls at 100 ms. A passive trace on the owner's
    // machine (2026-12-25) showed Windows there reporting each of the seven
    // thermistors (ids 0x01..0x07) about once per second, interleaved. Which
    // period this EC actually needs is unverified; 100 ms is the Linux choice.
    uint32_t periodMs = 100;
    // Design assumption, unverified: how long a reading stays usable. What the EC does when a
    // report is late or missing is unknown.
    uint32_t staleAfterMs = 1000;
    // Design assumption, unverified: a powered notebook's internal sensors read above 0.0 C;
    // zero is also what an uninitialized or failed read returns. 150.0 C is above any
    // plausible thermistor. Real readings inside the range are never clamped.
    int16_t deciMin = 1;
    int16_t deciMax = 1500;
    // Evidence: the DSDT retries five times before giving up on a report.
    uint32_t maxSendFailures = 5;

    bool valid() const {
        return periodMs != 0 && staleAfterMs >= periodMs && deciMin <= deciMax &&
               maxSendFailures != 0;
    }
};

constexpr size_t kThermalMaxThermistors = 8;  // Evidence: ids 0x01..0x08 are the observed range.
constexpr uint32_t kThermalNeverMs = 0xffffffffU;

enum class ThermalState {
    Idle,       // Nothing has been offered to the transport yet.
    Reporting,  // Every mapped thermistor was delivered within the last two periods.
    Degraded,   // Some mapped thermistors are being delivered and some are not.
    Blind,      // No mapped thermistor is being delivered; the EC is being told nothing.
    SendFault,  // A mapped thermistor hit the send failure limit. Independent of the data.
};

struct ThermalReportSink {
    bool (*send)(void *context, const uint8_t *frame, size_t bytes);
    void *context;
};

class ThermalReporter {
public:
    // Copies up to kThermalMaxThermistors distinct nonzero ids. An empty list
    // yields a reporter that can never emit: the thena sensor mapping is not
    // verified, so silence is the default. An invalid policy also yields an
    // inert reporter rather than a guess.
    explicit ThermalReporter(const uint8_t *mappedIds, size_t count,
                             const ThermalReportPolicy &policy = ThermalReportPolicy())
        : policy_(policy) {
        if (!policy_.valid())
            return;
        for (size_t i = 0; mappedIds && i < count; ++i) {
            const uint8_t id = mappedIds[i];
            if (!id || indexOf(id) != count_)
                continue;
            if (count_ == kThermalMaxThermistors)
                break;
            slots_[count_++].id = id;
        }
    }

    bool valid() const { return policy_.valid(); }
    bool mapped(uint8_t id) const { return indexOf(id) != count_; }
    size_t mappedCount() const { return count_; }

    // Unmapped ids are not stored, so they are never reported. A reading
    // outside the plausible range invalidates the previous one, and with it
    // the sensor's delivered state.
    void update(uint8_t id, int16_t deciCelsius, uint32_t nowMs) {
        const size_t index = indexOf(id);
        if (index == count_)
            return;
        Slot &slot = slots_[index];
        slot.valid = deciCelsius >= policy_.deciMin && deciCelsius <= policy_.deciMax;
        slot.value = slot.valid ? deciCelsius : 0;
        slot.stampMs = nowMs;
        if (!slot.valid)
            slot.delivered = false;
        track(nowMs);
    }

    // Emits at most one frame per mapped thermistor, and only when a period
    // has passed since the previous emission, so a caller in a loop cannot
    // hammer the bus. The first call only arms the cadence. A clock that
    // moves backwards resynchronizes without sending. Returns the number of
    // frames offered to the sink.
    size_t tick(uint32_t nowMs, const ThermalReportSink &sink) {
        if (!ticked_) {
            ticked_ = true;
            lastTickMs_ = nowMs;
            return 0;
        }
        const uint32_t elapsed = nowMs - lastTickMs_;
        if (elapsed > 0x7fffffffU) {
            // nowMs is behind lastTickMs_: unsigned wrap, so the clock went
            // backwards. Resynchronize and send nothing on this call.
            lastTickMs_ = nowMs;
            return 0;
        }
        if (elapsed < policy_.periodMs)
            return 0;
        lastTickMs_ = nowMs;
        size_t offered = 0;
        for (size_t i = 0; i < count_; ++i) {
            Slot &slot = slots_[i];
            if (!fresh(slot, nowMs))
                continue;
            uint8_t frame[kEcTemperatureFrameBytes];
            if (!encodeTemperatureReport(slot.id, slot.value, frame, sizeof frame))
                continue;
            ++offered;
            everOffered_ = true;
            if (sink.send && sink.send(sink.context, frame, sizeof frame)) {
                slot.failures = 0;
                slot.delivered = true;
                slot.lastOkMs = nowMs;
            } else {
                if (slot.failures < policy_.maxSendFailures)
                    ++slot.failures;
                slot.delivered = false;
            }
        }
        track(nowMs);
        return offered;
    }

    // What the EC is currently being told, not what the sensors read. Valid
    // data with a failing transport is not Reporting. Degraded and Blind mean
    // the EC has an incomplete or empty picture; what it does then is unknown,
    // so neither may be read as safe.
    ThermalState state(uint32_t nowMs) const {
        if (sendFault())
            return ThermalState::SendFault;
        if (!everOffered_)
            return ThermalState::Idle;
        size_t delivered = 0;
        for (size_t i = 0; i < count_; ++i)
            if (delivering(slots_[i], nowMs))
                ++delivered;
        if (delivered == count_)
            return ThermalState::Reporting;
        return delivered ? ThermalState::Degraded : ThermalState::Blind;
    }

    bool fullyDelivered(uint32_t nowMs) const {
        return state(nowMs) == ThermalState::Reporting;
    }

    // True once any mapped thermistor has reached the send failure limit in a
    // row. Sending continues at the normal cadence; it never stops or speeds up.
    bool sendFault() const {
        for (size_t i = 0; i < count_; ++i)
            if (slots_[i].failures >= policy_.maxSendFailures)
                return true;
        return false;
    }

    uint32_t consecutiveFailures(uint8_t id) const {
        const size_t index = indexOf(id);
        return index == count_ ? 0 : slots_[index].failures;
    }

    // Time of the last full delivery, or kThermalNeverMs if there was none.
    uint32_t lastFullDeliveryMs() const { return lastFullDeliveryMs_; }

    // For Degraded, Blind and SendFault: how long the reporter has been in
    // that condition, measured from the first observation after a full
    // delivery. False while Reporting or Idle, or before anything was ever
    // fully delivered. A caller uses this to escalate; the reporter itself
    // only reports.
    bool notFullyDeliveredSince(uint32_t nowMs, uint32_t &sinceMs) const {
        sinceMs = kThermalNeverMs;
        if (lastFullDeliveryMs_ == kThermalNeverMs || notFullSinceMs_ == kThermalNeverMs)
            return false;
        if (nowMs - notFullSinceMs_ > 0x7fffffffU)
            return false;
        sinceMs = notFullSinceMs_;
        return true;
    }

private:
    struct Slot {
        uint8_t id = 0;
        bool valid = false;
        bool delivered = false;
        int16_t value = 0;
        uint32_t stampMs = 0;
        uint32_t lastOkMs = 0;
        uint32_t failures = 0;
    };

    bool fresh(const Slot &slot, uint32_t nowMs) const {
        return slot.valid && (nowMs - slot.stampMs) <= policy_.staleAfterMs;
    }

    // Delivered means a frame for this sensor was accepted within the last two
    // periods. The two-period window is a design assumption.
    bool delivering(const Slot &slot, uint32_t nowMs) const {
        return fresh(slot, nowMs) && slot.delivered &&
               (nowMs - slot.lastOkMs) <= 2 * policy_.periodMs;
    }

    void track(uint32_t nowMs) {
        if (state(nowMs) == ThermalState::Reporting) {
            lastFullDeliveryMs_ = nowMs;
            notFullSinceMs_ = kThermalNeverMs;
        } else if (lastFullDeliveryMs_ != kThermalNeverMs &&
                   notFullSinceMs_ == kThermalNeverMs) {
            notFullSinceMs_ = nowMs;
        }
    }

    size_t indexOf(uint8_t id) const {
        for (size_t i = 0; i < count_; ++i)
            if (slots_[i].id == id)
                return i;
        return count_;
    }

    ThermalReportPolicy policy_;
    Slot slots_[kThermalMaxThermistors];
    size_t count_ = 0;
    uint32_t lastTickMs_ = 0;
    uint32_t lastFullDeliveryMs_ = kThermalNeverMs;
    uint32_t notFullSinceMs_ = kThermalNeverMs;
    bool ticked_ = false;
    bool everOffered_ = false;
};
} // namespace dell7455
