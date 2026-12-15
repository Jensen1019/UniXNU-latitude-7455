# NOTICE

This repository is a device port derived from
[ccmd16/UniXNU-yoga-slim7x](https://github.com/ccmd16/UniXNU-yoga-slim7x), the Lenovo Yoga
Slim 7x (Snapdragon X Elite X1E-78-100) Stage 1 bring-up repository for
[UniXNU](https://github.com/UniXNU/UniXNU).

The upstream device repository does not carry an explicit license file. In the spirit of the
UniXNU ecosystem and the attribution practice used between related projects:

- Board-specific structure (`board.toml`, defconfig, DTS, packaging tools, XNU patch series,
  USB console packages) is **adapted, not authored, by this repository**. Copyright of the
  adapted files remains with their original authors.
- The Dell-specific content authored here: `dts/latitude_7455.dts`, the Dell porting record,
  README, issue templates and board-identity wiring in `board.toml`,
  `configs/latitude_7455_macos_defconfig`, the workflows and `tools/pack-stage1-esp.py`
  board-identity changes.
- Inherited identifiers that remain yoga-prefixed in code and files (the `yoga-gpu` chosen
  node, `yoga-*` boot arguments, `build-yoga-*.py` scripts, `package/yoga-usb`,
  `package/yoga-cdc`, `tests/yoga-*.py`, `tools/*yoga*.py`, `patches/xnu/yoga-*.patch`) are
  kept byte-identical to the upstream baseline on purpose: they encode platform behavior
  consumed by XNU patches and build scripts, and renaming them would risk silent divergence
  from the verified Stage 1 baseline of the same SoC. They are Lenovo-board-agnostic,
  X1E-platform code.

Other sources of facts used in this port:

- Linux mainline device trees (BSD-3-Clause):
  `arch/arm64/boot/dts/qcom/x1e80100-dell-latitude-7455.dts`, `x1-dell-thena.dtsi`,
  `hamoa.dtsi` — hardware addresses, peripheral wiring, audio topology.
- [mcclory/ubuntu-latitude-7455](https://github.com/mcclory/ubuntu-latitude-7455) —
  field observations (touchscreen at 0x34/1FD2:B011, firmware extraction bugs, panel ID,
  BIOS version).

If you are an author of the upstream material and want files removed, renamed or
re-attributed differently, open an issue and it will be handled promptly.
