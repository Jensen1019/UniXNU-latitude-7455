#pragma once
#include <stddef.h>
#include <stdint.h>

namespace dell7455 {

enum class GeniFifoOperation : uint8_t { Write, Read, WriteRead };
enum class GeniFifoPhase : uint8_t { None, Transmit, Receive };
enum class GeniFifoState : uint8_t { Idle, Running, AbortPending, Complete, Failed, Aborted };
enum class GeniFifoError : uint8_t {
    None, InvalidArgument, UnsupportedAddress, LengthLimit, UnexpectedEvent,
    Nack, BusError, Timeout, ShortTransfer, ReceiveOverflow, FifoCapacityExceeded
};
enum class GeniFifoEvent : uint8_t {
    TxWatermark, TxPhaseDone, RxBytesAvailable, CommandDone,
    Nack, BusError, Timeout, AbortDone
};

struct GeniFifoConfig {
    size_t fifoBytes;
    size_t maxTransferBytes;
};

struct GeniFifoSnapshot {
    GeniFifoState state;
    GeniFifoError error;
    uint8_t address;
    GeniFifoOperation operation;
    size_t txLength;
    size_t rxLength;
    size_t txAccounted;
    size_t rxAccounted;
    GeniFifoPhase phase;
    size_t ignoredEvents;
};

// Pure host-side accounting model. Event values are abstract observations;
// this class does not define GENI register programming, IRQ masks, or timing.
class GeniFifoModel {
public:
    explicit GeniFifoModel(const GeniFifoConfig &config)
        : config_(config), snapshot_{} {
        snapshot_.state = GeniFifoState::Idle;
        snapshot_.error = GeniFifoError::None;
        snapshot_.phase = GeniFifoPhase::None;
    }

    bool begin(uint8_t address, GeniFifoOperation operation,
               size_t txLength, size_t rxLength) {
        // A duplicate begin must never destroy an active transfer.
        if (snapshot_.state == GeniFifoState::Running ||
            snapshot_.state == GeniFifoState::AbortPending)
            return false;

        reset();
        if (config_.fifoBytes == 0 || (config_.fifoBytes % 4) != 0 ||
            config_.maxTransferBytes == 0)
            return fail(GeniFifoError::InvalidArgument, GeniFifoState::Failed);
        if (address != 0x05 && address != 0x2c)
            return fail(GeniFifoError::UnsupportedAddress, GeniFifoState::Failed);
        if (txLength > config_.maxTransferBytes ||
            rxLength > config_.maxTransferBytes)
            return fail(GeniFifoError::LengthLimit, GeniFifoState::Failed);

        const bool shapeValid =
            (operation == GeniFifoOperation::Write && txLength > 0 && rxLength == 0) ||
            (operation == GeniFifoOperation::Read && txLength == 0 && rxLength > 0) ||
            (operation == GeniFifoOperation::WriteRead && txLength > 0 && rxLength > 0);
        if (!shapeValid)
            return fail(GeniFifoError::InvalidArgument, GeniFifoState::Failed);

        snapshot_.address = address;
        snapshot_.operation = operation;
        snapshot_.txLength = txLength;
        snapshot_.rxLength = rxLength;
        snapshot_.phase = hasTx() ? GeniFifoPhase::Transmit : GeniFifoPhase::Receive;
        snapshot_.state = GeniFifoState::Running;
        return true;
    }

    // Returns the number of bytes accounted for one TX watermark.
    // A duplicate watermark after the TX payload is drained is treated as stale.
    size_t onTxWatermark() {
        if (snapshot_.state == GeniFifoState::AbortPending) {
            ignoreEvent();
            return 0;
        }
        if (snapshot_.state != GeniFifoState::Running) {
            fail(GeniFifoError::UnexpectedEvent, GeniFifoState::Failed);
            return 0;
        }
        if (!hasTx() || snapshot_.phase != GeniFifoPhase::Transmit) {
            fail(GeniFifoError::UnexpectedEvent, GeniFifoState::Failed);
            return 0;
        }
        if (snapshot_.txAccounted >= snapshot_.txLength) {
            ignoreEvent();
            return 0;
        }

        const size_t remaining = snapshot_.txLength - snapshot_.txAccounted;
        const size_t chunk = remaining < config_.fifoBytes ? remaining : config_.fifoBytes;
        snapshot_.txAccounted += chunk;
        return chunk;
    }

    bool onRxBytesAvailable(size_t bytes) {
        if (snapshot_.state == GeniFifoState::AbortPending) {
            ignoreEvent();
            return false;
        }
        if (snapshot_.state != GeniFifoState::Running || !hasRx() ||
            snapshot_.phase != GeniFifoPhase::Receive || bytes == 0)
            return fail(GeniFifoError::UnexpectedEvent, GeniFifoState::Failed);
        if (bytes > config_.fifoBytes)
            return fail(GeniFifoError::FifoCapacityExceeded, GeniFifoState::AbortPending);
        if (snapshot_.rxAccounted > snapshot_.rxLength ||
            bytes > snapshot_.rxLength - snapshot_.rxAccounted)
            return fail(GeniFifoError::ReceiveOverflow, GeniFifoState::AbortPending);
        snapshot_.rxAccounted += bytes;
        return true;
    }

    bool onEvent(GeniFifoEvent event, size_t rxBytes = 0) {
        // Preserve the first fault until abort completion. Ignore late IRQs.
        if (snapshot_.state == GeniFifoState::AbortPending) {
            if (event == GeniFifoEvent::AbortDone) {
                snapshot_.state = GeniFifoState::Aborted;
                snapshot_.phase = GeniFifoPhase::None;
                return true;
            }
            ignoreEvent();
            return false;
        }

        switch (event) {
        case GeniFifoEvent::TxWatermark:
            return onTxWatermark() != 0;
        case GeniFifoEvent::TxPhaseDone:
            if (snapshot_.state != GeniFifoState::Running ||
                snapshot_.operation != GeniFifoOperation::WriteRead ||
                snapshot_.phase != GeniFifoPhase::Transmit)
                return fail(GeniFifoError::UnexpectedEvent, GeniFifoState::Failed);
            if (snapshot_.txAccounted != snapshot_.txLength)
                return fail(GeniFifoError::ShortTransfer, GeniFifoState::Failed);
            snapshot_.phase = GeniFifoPhase::Receive;
            return true;
        case GeniFifoEvent::RxBytesAvailable:
            return onRxBytesAvailable(rxBytes);
        case GeniFifoEvent::CommandDone:
            if (snapshot_.state != GeniFifoState::Running)
                return fail(GeniFifoError::UnexpectedEvent, GeniFifoState::Failed);
            if (snapshot_.txAccounted != snapshot_.txLength ||
                snapshot_.rxAccounted != snapshot_.rxLength ||
                (snapshot_.operation == GeniFifoOperation::WriteRead &&
                 snapshot_.phase != GeniFifoPhase::Receive))
                return fail(GeniFifoError::ShortTransfer, GeniFifoState::Failed);
            snapshot_.state = GeniFifoState::Complete;
            snapshot_.phase = GeniFifoPhase::None;
            snapshot_.error = GeniFifoError::None;
            return true;
        case GeniFifoEvent::Nack:
            return fail(GeniFifoError::Nack, GeniFifoState::AbortPending);
        case GeniFifoEvent::BusError:
            return fail(GeniFifoError::BusError, GeniFifoState::AbortPending);
        case GeniFifoEvent::Timeout:
            return fail(GeniFifoError::Timeout, GeniFifoState::AbortPending);
        case GeniFifoEvent::AbortDone:
            return fail(GeniFifoError::UnexpectedEvent, GeniFifoState::Failed);
        }
        return fail(GeniFifoError::UnexpectedEvent, GeniFifoState::Failed);
    }

    const GeniFifoSnapshot &snapshot() const { return snapshot_; }

private:
    bool hasTx() const {
        return snapshot_.operation == GeniFifoOperation::Write ||
               snapshot_.operation == GeniFifoOperation::WriteRead;
    }
    bool hasRx() const {
        return snapshot_.operation == GeniFifoOperation::Read ||
               snapshot_.operation == GeniFifoOperation::WriteRead;
    }
    bool fail(GeniFifoError error, GeniFifoState state) {
        snapshot_.error = error;
        snapshot_.state = state;
        return false;
    }
    void ignoreEvent() { ++snapshot_.ignoredEvents; }
    void reset() {
        snapshot_ = {};
        snapshot_.state = GeniFifoState::Idle;
        snapshot_.error = GeniFifoError::None;
        snapshot_.phase = GeniFifoPhase::None;
    }

    GeniFifoConfig config_;
    GeniFifoSnapshot snapshot_;
};

} // namespace dell7455
