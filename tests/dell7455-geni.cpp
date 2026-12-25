#include "Dell7455GeniI2c.h"
#include <cassert>
#include <cstdio>
using namespace dell7455;

static_assert(kSeMasterCommand == 0x600 && kSeI2cSclCounters == 0x278, "GENI SE registers");
static_assert(kSeOpcodeShift == 27 && kI2cSlaveAddressShift == 9, "Command word layout");
static_assert(kGeniI2cBase == 0x00b80000 && kGeniI2cIrq == 405, "DSDT I2C1 QUP_0_SE_0");

namespace {

void testCommandWord() {
    // Write to the touchpad (0x2c) with a stretched stop, then a read.
    assert(geniMasterCommand(kI2cOpcodeWrite, geniI2cParams(0x2c, true)) == 0x08005804u);
    assert(geniMasterCommand(kI2cOpcodeRead, geniI2cParams(0x2c, false)) == 0x10005800u);
    // Keyboard at 0x05, address only.
    assert(geniMasterCommand(kI2cOpcodeAddrOnly, geniI2cParams(0x05, false)) == 0x20000a00u);
    // Parameters cannot reach the opcode field: all 27 parameter bits set, plus
    // the write opcode at bit 27, leaving bits 28..31 clear.
    assert(geniMasterCommand(kI2cOpcodeWrite, 0xffffffffu) == 0x0fffffffu);
    assert(geniMasterCommand(kI2cOpcodeWrite, geniI2cParams(0xff, true)) ==
           ((1u << kSeOpcodeShift) | kI2cSlaveAddressMask | kI2cParamStopStretch));
}

void testTimingComesFromThe19p2MHzTable() {
    GeniTiming timing = {};
    assert(!geniTimingFor(400000, kGeniSourceClock32MHz, timing) && !timing.busHz);
    assert(!geniTimingFor(300000, kGeniSourceClock19p2MHz, timing) && !timing.busHz);

    assert(geniTimingFor(400000, kGeniSourceClock19p2MHz, timing));
    assert(timing.divider == 2 && timing.highCount == 5 && timing.lowCount == 11 &&
           timing.cycleCount == 22);
    assert(geniClockConfig(timing) == 0x21);
    assert(geniSclCounters(timing) == 0x502c16);

    assert(geniTimingFor(100000, kGeniSourceClock19p2MHz, timing));
    assert(geniClockConfig(timing) == 0x71);
    assert(geniSclCounters(timing) == 0xa0301a);
    assert(geniTimingFor(1000000, kGeniSourceClock19p2MHz, timing));
    assert(geniClockConfig(timing) == 0x11);
    assert(geniSclCounters(timing) == 0x202012);
}

void testFifoWords() {
    const uint8_t bytes[] = {0xfb, 0x20, 0x03, 0x02, 0xc8, 0x01};
    assert(geniPackFifoWord(bytes, 4) == 0x020320fbu);
    assert(geniPackFifoWord(bytes + 4, 2) == 0x000001c8u);
    assert(geniPackFifoWord(bytes, 0) == 0);
    assert(geniPackFifoWord(nullptr, 4) == 0);

    uint8_t out[6] = {};
    assert(geniUnpackFifoWord(0x020320fbu, out, 4) == 4);
    assert(out[0] == 0xfb && out[1] == 0x20 && out[2] == 0x03 && out[3] == 0x02);
    assert(geniUnpackFifoWord(0x000001c8u, out + 4, 2) == 2);
    assert(out[4] == 0xc8 && out[5] == 0x01);
    assert(geniUnpackFifoWord(0xdeadbeefu, out, 2) == 2 && out[0] == 0xef && out[1] == 0xbe);
    assert(geniUnpackFifoWord(1u, nullptr, 4) == 0);
}

} // namespace

int main() {
    testCommandWord();
    testTimingComesFromThe19p2MHzTable();
    testFifoWords();
    std::puts("Dell 7455 GENI I2C encoding tests passed");
}
