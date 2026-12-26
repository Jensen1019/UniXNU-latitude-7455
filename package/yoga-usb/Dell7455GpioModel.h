#pragma once

#include <stddef.h>
#include <stdint.h>

namespace dell7455 {

enum class GpioPinKind : uint8_t {
    Ordinary,
    UfsReset,
    Unsupported
};

enum class GpioDirection : uint8_t {
    Input,
    Output
};

enum class GpioPull : uint8_t {
    None,
    Down,
    Keeper,
    Up
};

enum class GpioIrqTrigger : uint8_t {
    Rising,
    Falling,
    BothEdges,
    LevelHigh,
    LevelLow
};

enum class GpioError : uint8_t {
    None,
    InvalidArgument,
    InvalidPin,
    UnsupportedOperation,
    InvalidRegister,
    InvalidMapping
};

struct GpioConfig {
    size_t ordinaryGpioCount;
    size_t linuxNgpios;
    size_t registerStride;
    size_t maxRegisterBytes;
    size_t ufsResetIndex;
};

struct GpioRegisterLayout {
    uint32_t ctl;
    uint32_t io;
    uint32_t intrCfg;
    uint32_t intrStatus;

    uint32_t pullMask;
    uint32_t muxMask;
    uint32_t driveMask;
    uint32_t outputEnableMask;
    uint32_t inputMask;
    uint32_t outputMask;

    uint32_t interruptEnableMask;
    uint32_t interruptPolarityMask;
    uint32_t interruptDetectionMask;
    uint32_t rawStatusEnableMask;
    uint32_t interruptStatusMask;
};

struct GpioRegisterBank {
    uint32_t ctl = 0;
    uint32_t io = 0;
    uint32_t intrCfg = 0;
    uint32_t intrStatus = 0;
};

struct GpioWakeMapping {
    uint16_t gpio;
    uint16_t wakeIrq;
};

struct GpioAckOperation {
    uint32_t value;
    bool valid;
};

class GpioModel {
public:
    GpioModel(const GpioConfig &config,
              const GpioRegisterLayout &layout)
        : config_(config), layout_(layout), error_(GpioError::None) {}

    bool validConfiguration() const {
        if (config_.ordinaryGpioCount == 0 ||
            config_.registerStride == 0 ||
            config_.maxRegisterBytes == 0)
            return false;

        if (config_.ordinaryGpioCount >
            config_.maxRegisterBytes / config_.registerStride)
            return false;

        if (config_.ufsResetIndex < config_.ordinaryGpioCount)
            return false;

        if (!layout_.pullMask || !layout_.muxMask ||
            !layout_.driveMask || !layout_.outputEnableMask ||
            !layout_.inputMask || !layout_.outputMask ||
            !layout_.interruptEnableMask ||
            !layout_.interruptPolarityMask ||
            !layout_.interruptDetectionMask ||
            !layout_.rawStatusEnableMask ||
            !layout_.interruptStatusMask)
            return false;

        return true;
    }

    GpioError lastError() const {
        return error_;
    }

    size_t ordinaryGpioCount() const {
        return config_.ordinaryGpioCount;
    }

    size_t linuxNgpios() const {
        return config_.linuxNgpios;
    }

    GpioPinKind pinKind(size_t gpio) const {
        if (gpio < config_.ordinaryGpioCount)
            return GpioPinKind::Ordinary;

        if (gpio == config_.ufsResetIndex)
            return GpioPinKind::UfsReset;

        return GpioPinKind::Unsupported;
    }

    bool registerOffset(size_t gpio, uint32_t reg,
                        uint64_t &offset) {
        if (!validConfiguration())
            return fail(GpioError::InvalidArgument);

        if (pinKind(gpio) != GpioPinKind::Ordinary)
            return fail(GpioError::InvalidPin);

        if (reg != layout_.ctl && reg != layout_.io &&
            reg != layout_.intrCfg && reg != layout_.intrStatus)
            return fail(GpioError::InvalidRegister);

        if (gpio > UINT64_MAX / config_.registerStride)
            return fail(GpioError::InvalidArgument);

        const uint64_t base =
            static_cast<uint64_t>(gpio) * config_.registerStride;

        if (base > UINT64_MAX - reg)
            return fail(GpioError::InvalidArgument);

        offset = base + reg;

        if (offset > config_.maxRegisterBytes ||
            config_.maxRegisterBytes - offset < sizeof(uint32_t))
            return fail(GpioError::InvalidRegister);

        error_ = GpioError::None;
        return true;
    }

    bool configureDirection(size_t gpio,
                            GpioRegisterBank &bank,
                            GpioDirection direction) {
        if (!ordinary(gpio))
            return false;

        if (direction == GpioDirection::Input) {
            bank.ctl &= ~layout_.outputEnableMask;
        } else {
            bank.ctl |= layout_.outputEnableMask;
        }

        error_ = GpioError::None;
        return true;
    }

    bool setOutput(size_t gpio, GpioRegisterBank &bank,
                   bool high) {
        if (!ordinary(gpio))
            return false;

        if (!(bank.ctl & layout_.outputEnableMask))
            return fail(GpioError::UnsupportedOperation);

        if (high)
            bank.io |= layout_.outputMask;
        else
            bank.io &= ~layout_.outputMask;

        error_ = GpioError::None;
        return true;
    }

    bool readInput(size_t gpio, const GpioRegisterBank &bank,
                   bool &high) {
        if (!ordinary(gpio))
            return false;

        if (bank.ctl & layout_.outputEnableMask)
            return fail(GpioError::UnsupportedOperation);

        high = (bank.io & layout_.inputMask) != 0;
        error_ = GpioError::None;
        return true;
    }

    bool configurePull(size_t gpio, GpioRegisterBank &bank,
                       GpioPull pull) {
        if (!ordinary(gpio))
            return false;

        const uint32_t encoded = static_cast<uint32_t>(pull);

        if (encoded > 3)
            return fail(GpioError::InvalidArgument);

        bank.ctl = (bank.ctl & ~layout_.pullMask) |
                   ((encoded << firstBit(layout_.pullMask)) &
                    layout_.pullMask);

        error_ = GpioError::None;
        return true;
    }

    bool configureMux(size_t gpio, GpioRegisterBank &bank,
                      uint32_t function) {
        if (!ordinary(gpio))
            return false;

        const unsigned shift = firstBit(layout_.muxMask);
        const uint32_t encoded = function << shift;

        if ((encoded & ~layout_.muxMask) != 0)
            return fail(GpioError::InvalidArgument);

        bank.ctl = (bank.ctl & ~layout_.muxMask) | encoded;
        error_ = GpioError::None;
        return true;
    }

    bool configureInterrupt(size_t gpio,
                            GpioRegisterBank &bank,
                            GpioIrqTrigger trigger) {
        if (!ordinary(gpio))
            return false;

        uint32_t encoding = 0;

        switch (trigger) {
        case GpioIrqTrigger::Rising:
            encoding = 0x06;
            break;
        case GpioIrqTrigger::Falling:
            encoding = 0x0A;
            break;
        case GpioIrqTrigger::BothEdges:
            encoding = 0x0E;
            break;
        case GpioIrqTrigger::LevelHigh:
            encoding = 0x02;
            break;
        case GpioIrqTrigger::LevelLow:
            encoding = 0x00;
            break;
        default:
            return fail(GpioError::InvalidArgument);
        }

        const uint32_t irqMask =
            layout_.interruptPolarityMask |
            layout_.interruptDetectionMask;

        if (layout_.interruptPolarityMask != 0x02u ||
            layout_.interruptDetectionMask != 0x0Cu ||
            irqMask != 0x0Eu)
            return fail(GpioError::InvalidArgument);

        bank.intrCfg =
            (bank.intrCfg & ~irqMask) |
            (encoding & irqMask);

        error_ = GpioError::None;
        return true;
    }

    bool maskInterrupt(size_t gpio, GpioRegisterBank &bank,
                       bool levelTriggered) {
        if (!ordinary(gpio))
            return false;

        if (levelTriggered)
            bank.intrCfg &= ~layout_.rawStatusEnableMask;

        bank.intrCfg &= ~layout_.interruptEnableMask;
        error_ = GpioError::None;
        return true;
    }

    bool unmaskInterrupt(size_t gpio, GpioRegisterBank &bank) {
        if (!ordinary(gpio))
            return false;

        bank.intrCfg |= layout_.rawStatusEnableMask;
        bank.intrCfg |= layout_.interruptEnableMask;
        error_ = GpioError::None;
        return true;
    }

    // X1E80100 PINGROUP leaves intr_ack_high unset.
    // Linux therefore acknowledges GPIO interrupt status by writing zero.
    GpioAckOperation acknowledgeInterrupt() const {
        return {0u, true};
    }

    static bool findWakeIrq(size_t gpio,
                            const GpioWakeMapping *map,
                            size_t count,
                            uint16_t &wakeIrq) {
        if (!map && count != 0)
            return false;

        for (size_t i = 0; i < count; ++i) {
            if (map[i].gpio == gpio) {
                wakeIrq = map[i].wakeIrq;
                return true;
            }
        }

        return false;
    }

private:
    GpioConfig config_;
    GpioRegisterLayout layout_;
    GpioError error_;

    bool ordinary(size_t gpio) {
        if (!validConfiguration())
            return fail(GpioError::InvalidArgument);

        if (pinKind(gpio) != GpioPinKind::Ordinary)
            return fail(GpioError::InvalidPin);

        return true;
    }

    bool fail(GpioError error) {
        error_ = error;
        return false;
    }

    static unsigned firstBit(uint32_t mask) {
        unsigned shift = 0;
        while (shift < 32 && !(mask & (uint32_t(1) << shift)))
            ++shift;
        return shift;
    }
};

} // namespace dell7455
