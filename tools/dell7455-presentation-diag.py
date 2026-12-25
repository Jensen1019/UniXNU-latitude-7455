#!/usr/bin/env python3
"""Read-only presentation-chain diagnosis for a Latitude 7455 Yoga USB boot log.

Parses the verified XNU console snapshot with read-yoga-boot-log.py and reports
the framebuffer, GPU and WindowServer counters that decide where the display
pipeline stops. It never writes to the log or to any hardware.

Evidence for the rules below:
  - package/yoga-usb/YogaDisplay.cpp (yoga_display_report, native_legacy_gpu_offer)
  - drivers/GopFramebuffer/NativeLegacyDisplay.cpp (startHardware, vsyncWanted)
  - drivers/Adreno740/NativeAdrenoPublish.cpp (native_adreno_new_user_client marks)
  - package/yoga-usb/YogaAdrenoRuntime.cpp (publishMetalAccelerator, yoga_gpu_live_status_report)
  - drivers/Adreno740/NativeAdrenoPublish.cpp (NativeAdrenoPluginOpenType=0x4147, progress markers)
  - patches/xnu/zzy-native-gpu-addon-mount.patch (GPU addon install and union mount)
"""
import argparse
import importlib.util
import json
import re
import sys
from pathlib import Path

_decoder_path = Path(__file__).resolve().parent / "read-yoga-boot-log.py"
_spec = importlib.util.spec_from_file_location("read_yoga_boot_log", _decoder_path)
read_yoga_boot_log = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(read_yoga_boot_log)


def kv_pairs(text):
    return dict(re.findall(r"([A-Za-z0-9_]+)=([^\s]+)", text))


def last_match(lines, needle):
    for line in reversed(lines):
        if needle in line:
            return line
    return None


def to_int(value, default=None):
    try:
        return int(value, 0)
    except (TypeError, ValueError):
        return default


def diagnose(lines):
    """Return a structured diagnosis from decoded console lines."""
    fb = last_match(lines, "Yoga FB: clients=")
    fb2 = last_match(lines, "Yoga FB: requests=")
    live = last_match(lines, "Yoga GPU live: pub=")
    methods = last_match(lines, "Yoga GPU methods:")
    mapfail = last_match(lines, "Yoga GPU mapfail:")
    agx = [line for line in lines if "WindowServer open AGXAccelerator" in line]
    services = last_match(lines, "Yoga services: IOWatchdog=")
    panel = last_match(lines, "Yoga panel: manager=")
    providers = last_match(lines, "Yoga providers:")
    selftest = last_match(lines, "Yoga GPU selftest:")
    hw = last_match(lines, "Yoga GPU: X1-85")
    addon = last_match(lines, "owner Data: GPU addon ")
    shader_cache = last_match(lines, "owner Data: GPU shader cache ")
    metal = last_match(lines, "Yoga Metal: stage=")
    iogpu_load = last_match(lines, "Yoga panel: IOGPUFamily load=")

    fb_kv = kv_pairs(fb or "")
    fb2_kv = kv_pairs(fb2 or "")
    live_kv = kv_pairs(live or "")
    metal_kv = kv_pairs(metal or "")
    addon_m = re.search(
        r"GPU addon (\d+) files, (\d+) written, (\d+) same, (\d+) failed \((-?\d+)\);"
        r" GPUBundles stage (\d+), status (-?\d+), protected (\d+) \((-?\d+)\)",
        addon or "",
    )
    addon_d = ({
        "files": int(addon_m.group(1)),
        "written": int(addon_m.group(2)),
        "same": int(addon_m.group(3)),
        "failed": int(addon_m.group(4)),
        "error": int(addon_m.group(5)),
        "gpu_bundles_stage": int(addon_m.group(6)),
        "gpu_bundles_status": int(addon_m.group(7)),
        "protected": int(addon_m.group(8)),
        "protected_error": int(addon_m.group(9)),
    } if addon_m else None)
    agx_ok = any("AGXAccelerator type=16711 result=0" in line for line in agx)
    result = {
        "framebuffer": {
            "clients": to_int(fb_kv.get("clients")),
            "offers": to_int(fb_kv.get("offers")),
            "copies": to_int(fb_kv.get("copies")),
            "retired": to_int(fb_kv.get("retired")),
            "rejected": to_int(fb_kv.get("rejected")),
            "errors": to_int(fb_kv.get("errors")),
            "stage": to_int(fb_kv.get("stage")),
            "hz": to_int(fb_kv.get("hz")),
            "requests": to_int(fb2_kv.get("requests")),
            "power": to_int(fb2_kv.get("power")),
            "vsync": to_int(fb2_kv.get("vsync")),
            "late": to_int(fb2_kv.get("late")),
            "validated": to_int(fb2_kv.get("validated")),
            "invalidSurfaces": to_int(fb2_kv.get("invalidSurfaces")),
        },
        "gpu": {
            "metal_stage": to_int((live_kv.get("metal") or "").split("/")[0]),
            "registered": to_int(live_kv.get("reg")),
            "marks": to_int(live_kv.get("marks")),
            "starter": live_kv.get("start", "").split("(")[0],
            "opens": live_kv.get("open"),
            "rbbm": live_kv.get("rbbm"),
            "selftest": selftest.strip() if selftest else None,
            "hardware": hw.strip() if hw else None,
            "methods": methods.strip() if methods else None,
            "mapfail": mapfail.strip() if mapfail else None,
            "addon": addon_d,
            "shader_cache": shader_cache.strip() if shader_cache else None,
            "metal_discovery": metal.strip() if metal else None,
            "metal_kext": to_int(metal_kv.get("kext")),
        },
        "window_server": {
            "agx_opens": [line.strip() for line in agx],
            "agx_plugin_open_ok": agx_ok,
            "iogpu_family_load": to_int((iogpu_load or "").rsplit("load=", 1)[-1]),
            "services": services.strip() if services else None,
            "panel": panel.strip() if panel else None,
            "providers": providers.strip() if providers else None,
        },
        "findings": [],
        "unresolved": [],
    }

    fb_d = result["framebuffer"]
    if fb_d["clients"] and not fb_d["offers"] and not fb_d["copies"]:
        result["findings"].append(
            "WindowServer opened IOMobileFramebuffer clients but submitted no swap: "
            "the bottleneck is upstream of the CPU copy path, not in native_legacy_copy_layout."
        )
    if not fb_d["vsync"] and not fb_d["validated"]:
        result["findings"].append(
            "No vsync client and no validated swap: WindowServer never armed the display "
            "present loop (check display attributes / hotplug / primary)."
        )
    if result["gpu"]["marks"] == 0 and result["gpu"]["starter"] == "-":
        result["findings"].append(
            "NativeAdrenoMetal sent zero progress markers (marks=0, starter=-); marker 1 is optional "
            "diagnostics and does not by itself prove initWithAcceleratorPort: never started."
        )
    if agx_ok and not fb_d["offers"]:
        addon_note = ""
        if addon_d and addon_d["failed"] == 0 and addon_d["gpu_bundles_stage"] == 5 and addon_d["gpu_bundles_status"] == 0:
            addon_note = " The GPU addon was written and union-mounted cleanly (stage 5, status 0)."
        result["findings"].append(
            "WindowServer opened AGXAccelerator with type=0x4147 (NativeAdrenoPluginOpenType) "
            "successfully: the Metal userland plugin loaded and connected, so with offers=0 the "
            "remaining bottleneck is display/present negotiation or swap submission, not plugin loading."
            + addon_note
        )
    if result["gpu"]["mapfail"]:
        result["findings"].append(
            "A single recovered BoMap failure is recorded; see YogaAdrenoRuntime.cpp "
            "and NativeAdrenoVm::map guard. It is not by itself a display failure."
        )
    if panel and "manager=-1" in panel:
        result["unresolved"].append(
            "AppleDisplayManager is absent (lookup result=e00002f0); its role in the "
            "WindowServer presentation chain on 26C5035r is not established."
        )
    result["unresolved"].append(
        "YogaDisplay.cpp leaves native_legacy_gpu_offer() returning false and "
        "native_gop_handoff_call() returning kIOReturnUnsupported until "
        "NativeGOPPresenter + AdrenoMetal userland bundle are implemented."
    )
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path, help="path to kernel-boot-log.bin")
    parser.add_argument("--json", action="store_true", help="emit JSON instead of text")
    args = parser.parse_args()
    try:
        seq, panic, payload = read_yoga_boot_log.read_log(args.log.read_bytes())
    except (OSError, ValueError) as error:
        parser.exit(1, f"{error}\n")
    lines = payload.decode("utf-8", errors="replace").splitlines()
    report = diagnose(lines)
    report["snapshot"] = seq
    report["panic"] = panic
    if args.json:
        print(json.dumps(report, indent=2, ensure_ascii=False))
        return
    print(f"Snapshot {seq}, panic={panic}")
    print("Framebuffer:", report["framebuffer"])
    print("GPU:", report["gpu"])
    print("WindowServer:", report["window_server"])
    for item in report["findings"]:
        print("FINDING:", item)
    for item in report["unresolved"]:
        print("UNRESOLVED:", item)


if __name__ == "__main__":
    main()
