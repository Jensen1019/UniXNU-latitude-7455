#include "Dell7455GeniFifoModel.h"
#include <cassert>
#include <cstdio>
using namespace dell7455;

namespace {
const GeniFifoConfig kConfig{16, 4096};

void testWriteChunkingAndFinalPartialChunk() {
    GeniFifoModel model(kConfig);
    assert(model.begin(0x05, GeniFifoOperation::Write, 37, 0));
    assert(model.onEvent(GeniFifoEvent::TxWatermark));
    assert(model.snapshot().txAccounted == 16);
    assert(model.onEvent(GeniFifoEvent::TxWatermark));
    assert(model.snapshot().txAccounted == 32);
    assert(model.onEvent(GeniFifoEvent::TxWatermark));
    assert(model.snapshot().txAccounted == 37);
    assert(!model.onEvent(GeniFifoEvent::TxWatermark));
    assert(model.snapshot().state == GeniFifoState::Running);
    assert(model.snapshot().ignoredEvents == 1);
    assert(model.onEvent(GeniFifoEvent::CommandDone));
    assert(model.snapshot().state == GeniFifoState::Complete);
}

void testReadAndCombinedAccounting() {
    GeniFifoModel read(kConfig);
    assert(read.begin(0x2c, GeniFifoOperation::Read, 0, 19));
    assert(read.onEvent(GeniFifoEvent::RxBytesAvailable, 16));
    assert(read.onEvent(GeniFifoEvent::RxBytesAvailable, 3));
    assert(read.onEvent(GeniFifoEvent::CommandDone));

    GeniFifoModel combined(kConfig);
    assert(combined.begin(0x2c, GeniFifoOperation::WriteRead, 5, 7));
    assert(combined.onEvent(GeniFifoEvent::TxWatermark));
    assert(combined.onEvent(GeniFifoEvent::TxPhaseDone));
    assert(combined.snapshot().phase == GeniFifoPhase::Receive);
    assert(combined.onEvent(GeniFifoEvent::RxBytesAvailable, 7));
    assert(combined.onEvent(GeniFifoEvent::CommandDone));
}

void testOperationSpecificEvents() {
    GeniFifoModel read(kConfig);
    assert(read.begin(0x05, GeniFifoOperation::Read, 0, 4));
    assert(!read.onEvent(GeniFifoEvent::TxWatermark));
    assert(read.snapshot().error == GeniFifoError::UnexpectedEvent);

    GeniFifoModel write(kConfig);
    assert(write.begin(0x05, GeniFifoOperation::Write, 4, 0));
    assert(!write.onEvent(GeniFifoEvent::RxBytesAvailable, 1));
    assert(write.snapshot().error == GeniFifoError::UnexpectedEvent);
}

void testValidationAndInFlightBeginDoesNotCorruptState() {
    GeniFifoModel badConfig(GeniFifoConfig{6, 128});
    assert(!badConfig.begin(0x05, GeniFifoOperation::Write, 4, 0));
    assert(badConfig.snapshot().error == GeniFifoError::InvalidArgument);

    GeniFifoModel badAddress(kConfig);
    assert(!badAddress.begin(0x20, GeniFifoOperation::Read, 0, 4));
    assert(badAddress.snapshot().error == GeniFifoError::UnsupportedAddress);

    GeniFifoModel tooLong(kConfig);
    assert(!tooLong.begin(0x05, GeniFifoOperation::Write, 4097, 0));
    assert(tooLong.snapshot().error == GeniFifoError::LengthLimit);

    GeniFifoModel active(kConfig);
    assert(active.begin(0x05, GeniFifoOperation::Write, 20, 0));
    assert(active.onEvent(GeniFifoEvent::TxWatermark));
    assert(!active.begin(0x2c, GeniFifoOperation::Read, 0, 8));
    assert(active.snapshot().state == GeniFifoState::Running);
    assert(active.snapshot().address == 0x05);
    assert(active.snapshot().txAccounted == 16);
}

void testShortTransferOverflowAndAbort() {
    GeniFifoModel shortRead(kConfig);
    assert(shortRead.begin(0x05, GeniFifoOperation::Read, 0, 8));
    assert(!shortRead.onEvent(GeniFifoEvent::CommandDone));
    assert(shortRead.snapshot().error == GeniFifoError::ShortTransfer);
    assert(shortRead.snapshot().state == GeniFifoState::Failed);

    GeniFifoModel overflow(kConfig);
    assert(overflow.begin(0x2c, GeniFifoOperation::Read, 0, 8));
    assert(!overflow.onEvent(GeniFifoEvent::RxBytesAvailable, 17));
    assert(overflow.snapshot().error == GeniFifoError::FifoCapacityExceeded);
    assert(overflow.snapshot().state == GeniFifoState::AbortPending);
    assert(overflow.onEvent(GeniFifoEvent::AbortDone));
    assert(overflow.snapshot().state == GeniFifoState::Aborted);
}

void testNackBusErrorTimeoutAndRecovery() {
    const GeniFifoEvent failures[] = {
        GeniFifoEvent::Nack, GeniFifoEvent::BusError, GeniFifoEvent::Timeout
    };
    const GeniFifoError errors[] = {
        GeniFifoError::Nack, GeniFifoError::BusError, GeniFifoError::Timeout
    };
    for (size_t i = 0; i < sizeof(failures) / sizeof(failures[0]); ++i) {
        GeniFifoModel model(kConfig);
        assert(model.begin(0x05, GeniFifoOperation::Write, 4, 0));
        assert(!model.onEvent(failures[i]));
        assert(model.snapshot().error == errors[i]);
        assert(model.snapshot().state == GeniFifoState::AbortPending);
        assert(model.onEvent(GeniFifoEvent::AbortDone));
        assert(model.snapshot().state == GeniFifoState::Aborted);
        assert(model.begin(0x2c, GeniFifoOperation::Read, 0, 1));
        assert(model.snapshot().state == GeniFifoState::Running);
    }
}

void testAbortPendingIgnoresLateEventsAndPreservesFirstError() {
    GeniFifoModel model(kConfig);
    assert(model.begin(0x05, GeniFifoOperation::WriteRead, 4, 4));
    assert(!model.onEvent(GeniFifoEvent::Nack));
    assert(model.snapshot().state == GeniFifoState::AbortPending);
    assert(model.snapshot().error == GeniFifoError::Nack);

    assert(!model.onEvent(GeniFifoEvent::TxWatermark));
    assert(!model.onEvent(GeniFifoEvent::RxBytesAvailable, 2));
    assert(!model.onEvent(GeniFifoEvent::CommandDone));
    assert(!model.onEvent(GeniFifoEvent::Timeout));
    assert(model.snapshot().state == GeniFifoState::AbortPending);
    assert(model.snapshot().error == GeniFifoError::Nack);
    assert(model.snapshot().ignoredEvents == 4);

    assert(model.onEvent(GeniFifoEvent::AbortDone));
    assert(model.snapshot().state == GeniFifoState::Aborted);
    assert(model.snapshot().error == GeniFifoError::Nack);
}

void testWriteReadCannotReceiveBeforeTxPhaseDone() {
    GeniFifoModel model(kConfig);
    assert(model.begin(0x2c, GeniFifoOperation::WriteRead, 4, 3));
    assert(model.onEvent(GeniFifoEvent::TxWatermark));
    assert(!model.onEvent(GeniFifoEvent::RxBytesAvailable, 1));
    assert(model.snapshot().state == GeniFifoState::Failed);
    assert(model.snapshot().error == GeniFifoError::UnexpectedEvent);
}

void testUnexpectedAbortDone() {
    GeniFifoModel model(kConfig);
    assert(!model.onEvent(GeniFifoEvent::AbortDone));
    assert(model.snapshot().error == GeniFifoError::UnexpectedEvent);
}
}

int main() {
    testWriteChunkingAndFinalPartialChunk();
    testReadAndCombinedAccounting();
    testOperationSpecificEvents();
    testValidationAndInFlightBeginDoesNotCorruptState();
    testShortTransferOverflowAndAbort();
    testNackBusErrorTimeoutAndRecovery();
    testAbortPendingIgnoresLateEventsAndPreservesFirstError();
    testWriteReadCannotReceiveBeforeTxPhaseDone();
    testUnexpectedAbortDone();
    std::puts("Dell 7455 GENI FIFO host model tests passed (stage 3.6 host model)");
}
