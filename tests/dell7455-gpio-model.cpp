#include "Dell7455GpioModel.h"

#include <assert.h>
#include <stdint.h>
#include <stdio.h>

using namespace dell7455;

static const GpioConfig config = {
    238, 239, 0x1000, 0x00F00000, 238
};

static const GpioRegisterLayout layout = {
    0x00, 0x04, 0x08, 0x0C,
    0x03, 0x3C, 0x1C0, 0x200,
    0x01, 0x02,
    0x01, 0x02, 0x0C, 0x10, 0x01
};

int main() {
    GpioModel model(config, layout);

    assert(layout.interruptPolarityMask == 0x02);
    assert(layout.interruptDetectionMask == 0x0C);
    assert((layout.interruptPolarityMask |
            layout.interruptDetectionMask) == 0x0E);

    assert(model.validConfiguration());
    assert(model.ordinaryGpioCount() == 238);
    assert(model.linuxNgpios() == 239);

    assert(model.pinKind(0) == GpioPinKind::Ordinary);
    assert(model.pinKind(237) == GpioPinKind::Ordinary);
    assert(model.pinKind(238) == GpioPinKind::UfsReset);
    assert(model.pinKind(239) == GpioPinKind::Unsupported);

    uint64_t offset = 0;
    assert(model.registerOffset(0, layout.ctl, offset));
    assert(offset == 0);

    assert(model.registerOffset(1, layout.io, offset));
    assert(offset == 0x1004);

    assert(model.registerOffset(237, layout.intrCfg, offset));
    assert(offset == 0xED008);

    assert(!model.registerOffset(238, layout.ctl, offset));
    assert(!model.registerOffset(0, 0x10, offset));

    GpioRegisterBank bank{};

    assert(model.configureDirection(5, bank, GpioDirection::Output));
    assert((bank.ctl & layout.outputEnableMask) != 0);

    assert(model.setOutput(5, bank, true));
    assert((bank.io & layout.outputMask) != 0);

    assert(model.setOutput(5, bank, false));
    assert((bank.io & layout.outputMask) == 0);

    assert(model.configureDirection(5, bank, GpioDirection::Input));
    assert(!model.setOutput(5, bank, true));

    bool high = false;
    bank.io |= layout.inputMask;
    assert(model.readInput(5, bank, high));
    assert(high);

    assert(model.configurePull(5, bank, GpioPull::Up));
    assert((bank.ctl & layout.pullMask) == 3);

    assert(model.configureMux(5, bank, 2));
    assert((bank.ctl & layout.muxMask) == 8);

    assert(model.configureInterrupt(5, bank, GpioIrqTrigger::Rising));
    assert((bank.intrCfg & layout.interruptPolarityMask) != 0);
    assert((bank.intrCfg & layout.interruptDetectionMask) != 0);

    assert(model.maskInterrupt(5, bank, true));
    assert((bank.intrCfg & layout.interruptEnableMask) == 0);
    assert((bank.intrCfg & layout.rawStatusEnableMask) == 0);

    assert(model.unmaskInterrupt(5, bank));
    assert((bank.intrCfg & layout.interruptEnableMask) != 0);
    assert((bank.intrCfg & layout.rawStatusEnableMask) != 0);

    // Verify all five hardware interrupt encodings using
    // the same register while preserving unrelated bits.
    GpioRegisterBank irqBank{};
    const uint32_t unrelatedBits = 0xA5A500F1u & ~0x0Eu;
    irqBank.intrCfg = unrelatedBits;

    struct IrqCase {
        GpioIrqTrigger trigger;
        uint32_t expected;
    };

    const IrqCase irqCases[] = {
        {GpioIrqTrigger::Rising,    0x06},
        {GpioIrqTrigger::Falling,   0x0A},
        {GpioIrqTrigger::BothEdges, 0x0E},
        {GpioIrqTrigger::LevelHigh, 0x02},
        {GpioIrqTrigger::LevelLow,  0x00}
    };

    for (const auto &test : irqCases) {
        assert(model.configureInterrupt(5, irqBank, test.trigger));
        assert((irqBank.intrCfg & 0x0Eu) == test.expected);
        assert((irqBank.intrCfg & ~0x0Eu) == unrelatedBits);
    }

    const GpioAckOperation ack = model.acknowledgeInterrupt();
    assert(ack.valid);
    assert(ack.value == 0);

    const GpioWakeMapping mappings[] = {
        {0, 72}, {2, 70}, {3, 71}, {232, 162}
    };

    uint16_t irq = 0;
    assert(GpioModel::findWakeIrq(
        232, mappings, sizeof(mappings) / sizeof(mappings[0]), irq));
    assert(irq == 162);

    assert(!GpioModel::findWakeIrq(
        1, mappings, sizeof(mappings) / sizeof(mappings[0]), irq));

    assert(!GpioModel::findWakeIrq(0, nullptr, 1, irq));

    GpioRegisterBank special{};
    assert(!model.configureDirection(238, special, GpioDirection::Output));
    assert(!model.configureInterrupt(238, special, GpioIrqTrigger::Rising));

    printf("Dell 7455 GPIO host model tests passed\n");
    return 0;
}
