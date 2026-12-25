#!/usr/bin/env python3
"""Cross-check the Dell 7455 board headers against the owner's DSDT.

The DSDT is private local evidence and is never committed, so this check runs
locally only and is not part of CI. It parses controller resources, device
connections, interrupt pins and the EC STMP/RFAN byte constants straight from
the disassembly and compares each with the matching constant in
package/yoga-usb/Dell7455EcProtocol.h and Dell7455BoardResources.h, so a
mistyped value is caught before any code depends on it. It reads the file
given with --dsl and prints those constants only; no other DSDT content is
copied.

Usage (host, read-only):
    python tests/dell7455-dsdt-evidence.py --dsl <path to Dell7455-DSDT.dsl>
"""
import argparse
import pathlib
import re
import sys

VALUE = r"(0x[0-9A-Fa-f]+|\d+)"


def block(text, start):
    """Return the brace-balanced body that begins at the '{' after start."""
    opening = text.index("{", start)
    depth = 0
    for index in range(opening, len(text)):
        if text[index] == "{":
            depth += 1
        elif text[index] == "}":
            depth -= 1
            if not depth:
                return text[opening + 1 : index]
    raise ValueError("unbalanced block starting at offset %d" % start)


def capture(pattern, text, label):
    match = re.search(pattern, text, re.S)
    if not match:
        raise ValueError("not found in the DSDT: " + label)
    return [int(group, 0) for group in match.groups()]


def assigned(name, body):
    """Value of `name = 0x..` inside an ASL method body."""
    return capture(r"\b%s = %s\b" % (re.escape(name), VALUE), body, name)[0]


def controller(text, name):
    """Memory base, length and interrupt of a QCOM0C10 controller device."""
    crs = block(text, text.index("Name (RBUF, ResourceTemplate ()", text.index("Device (%s)" % name)))
    base = capture(
        r"Memory32Fixed \(ReadWrite,\s*%s,\s*// Address Base\s*%s," % (VALUE, VALUE),
        crs,
        "%s memory resource" % name,
    )
    return base + capture(
        r"Interrupt \(ResourceConsumer[^)]*\)\s*\{\s*%s" % VALUE, crs, "%s interrupt" % name
    )


def hid_device(text, name, controller_name):
    """I2C address, bus frequency, interrupt pin and descriptor register."""
    body = block(text, text.index("Device (%s)" % name))
    crs = block(body, body.index("Name (RBUF, ResourceTemplate ()"))
    address, hz = capture(
        r"I2cSerialBusV2\s*\(\s*%s\s*,\s*ControllerInitiated\s*,\s*%s"
        r"\s*,\s*AddressingMode7Bit\s*,\s*\"\\\\_SB\.%s\"" % (VALUE, VALUE, controller_name),
        crs,
        "%s I2cSerialBusV2 to %s" % (name, controller_name),
    )
    pin = capture(
        r"GpioInt \(Level, ActiveLow, ExclusiveAndWake, PullUp, 0x0000,"
        r"\s*\"\\\\_SB\.GIO0\", 0x00, ResourceConsumer, ,\s*\)\s*"
        r"\{\s*// Pin list\s*%s" % VALUE,
        crs,
        "%s GpioInt" % name,
    )[0]
    dsm = block(body, body.index("Method (_DSM"))
    register = capture(r"Return \(%s\)" % VALUE, dsm, "%s _DSM descriptor register" % name)[0]
    return {"address": address, "hz": hz, "pin": pin, "register": register}


def dsl_values(text):
    values = {}
    ecdv = block(text, text.index("Name (ECDV, ResourceTemplate ()"))
    values["ec_address"], values["ec_hz"] = capture(
        r"I2cSerialBusV2\s*\(\s*%s\s*,\s*ControllerInitiated\s*,\s*%s"
        r"\s*,\s*AddressingMode7Bit\s*,\s*\"\\\\_SB\.I2C6\"" % (VALUE, VALUE),
        ecdv,
        "ECDV I2cSerialBusV2 to I2C6",
    )
    values["i2c6_base"], values["i2c6_bytes"], values["i2c6_irq"] = controller(text, "I2C6")
    values["i2c1_base"], values["i2c1_bytes"], values["i2c1_irq"] = controller(text, "I2C1")

    connection = text.index(r"Connection (\_SB.I2C6.ECDV)")
    field = block(text, text.rindex("Field (DVUM", 0, connection))
    values["stmp_access"] = capture(
        r"AttribRawBytes \(%s\)" % VALUE, field, "RB20 access length"
    )[0]
    values["rfan_access"] = capture(
        r"AttribRawProcessBytes \(%s\)" % VALUE, field, "RB22 access length"
    )[0]

    stmp = block(text, text.index("Method (STMP", connection))
    values["stmp_length"] = assigned("CFB1", stmp)
    values["ec_class"] = assigned("CFB2", stmp)
    values["temperature_command"] = assigned("CFB3", stmp)
    values["temperature_subcommand"] = assigned("CFB5", stmp)

    rfan = block(text, text.index("Method (RFAN", connection))
    values["rfan_length"] = assigned("CFB1", rfan)
    if assigned("CFB2", rfan) != values["ec_class"]:
        raise ValueError("STMP and RFAN use different class bytes")
    values["fan_rpm_command"] = assigned("CFB3", rfan)
    values["fan_index_mask"] = capture(
        r"CFB4 = \(Arg0 & %s\)" % VALUE, rfan, "RFAN index mask"
    )[0]
    capture(r"Return \(\(\(CFB4 << 0x08\) \| CFB3\)\)", rfan, "RFAN rpm assembly")

    for device, prefix in (("ECKB", "keyboard"), ("TCPD", "touchpad")):
        for key, value in hid_device(text, device, "I2C1").items():
            values["%s_%s" % (prefix, key)] = value
    return values


def header_values(path):
    text = path.read_text(encoding="utf-8")
    return {
        match.group(1): int(match.group(2), 0)
        for match in re.finditer(r"constexpr\s+\w+\s+(k\w+)\s*=\s*%s\s*;" % VALUE, text)
    }


EC = "Dell7455EcProtocol.h"
BOARD = "Dell7455BoardResources.h"

# (DSDT key, header file, header constant, description)
CHECKS = [
    ("ec_address", EC, "kEcI2cAddress", "ECDV 7-bit address"),
    ("ec_hz", EC, "kEcI2cHz", "ECDV bus frequency"),
    ("i2c6_base", EC, "kEcI2cBase", "I2C6 QUP_0_SE_5 base"),
    ("i2c6_bytes", EC, "kEcI2cBytes", "I2C6 register length"),
    ("i2c6_irq", EC, "kEcI2cIrq", "I2C6 interrupt"),
    ("stmp_access", EC, "kEcTemperatureFrameBytes", "STMP RawBytes access length"),
    ("stmp_length", EC, "kEcTemperatureFrameBytes", "STMP buffer header length"),
    ("ec_class", EC, "kEcClass", "STMP/RFAN class byte"),
    ("temperature_command", EC, "kEcTemperatureCommand", "STMP command byte"),
    ("temperature_subcommand", EC, "kEcTemperatureSubcommand", "STMP fixed byte"),
    ("rfan_access", EC, "kEcFanRpmReplyBytes", "RFAN RawProcessBytes access length"),
    ("rfan_length", EC, "kEcFanRpmRequestBytes", "RFAN buffer header length"),
    ("fan_rpm_command", EC, "kEcFanRpmCommand", "RFAN command byte"),
    ("fan_index_mask", EC, "kEcFanIndexMask", "RFAN index mask"),
    ("i2c1_base", BOARD, "kInputI2c", "I2C1 QUP_0_SE_0 base"),
    ("i2c1_bytes", BOARD, "kInputI2cBytes", "I2C1 register length"),
    ("i2c1_irq", BOARD, "kInputI2cIrq", "I2C1 interrupt"),
    ("keyboard_address", BOARD, "kKeyboardAddress", "ECKB 7-bit address"),
    ("touchpad_address", BOARD, "kTouchpadAddress", "TCPD 7-bit address"),
    ("keyboard_hz", BOARD, "kInputI2cHz", "ECKB bus frequency"),
    ("touchpad_hz", BOARD, "kInputI2cHz", "TCPD bus frequency"),
    ("keyboard_register", BOARD, "kHidDescriptorRegister", "ECKB _DSM descriptor register"),
    ("touchpad_register", BOARD, "kHidDescriptorRegister", "TCPD _DSM descriptor register"),
    ("keyboard_pin", BOARD, "kKeyboardInterruptGpio", "ECKB interrupt pin"),
    ("touchpad_pin", BOARD, "kTouchpadInterruptGpio", "TCPD interrupt pin"),
]


def main():
    parser = argparse.ArgumentParser(description="Cross-check the Dell 7455 board headers against a DSDT")
    parser.add_argument("--dsl", required=True, type=pathlib.Path)
    parser.add_argument(
        "--package",
        type=pathlib.Path,
        default=pathlib.Path(__file__).resolve().parents[1] / "package/yoga-usb",
    )
    arguments = parser.parse_args()
    try:
        observed = dsl_values(arguments.dsl.read_text(encoding="utf-8", errors="replace"))
        declared = {
            name: header_values(arguments.package / name) for name in (EC, BOARD)
        }
    except (ValueError, OSError) as error:
        print("DSDT evidence check FAILED: %s" % error)
        return 1

    failures = 0
    for key, header, name, description in CHECKS:
        expected = observed[key]
        actual = declared[header].get(name)
        if actual == expected:
            print("ok        %-34s 0x%X" % (description, expected))
        else:
            failures += 1
            print("MISMATCH  %-34s DSDT 0x%X, %s has %s" % (description, expected, header, actual))
    print(
        "DSDT evidence check: %d of %d constants match the DSDT"
        % (len(CHECKS) - failures, len(CHECKS))
    )
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
