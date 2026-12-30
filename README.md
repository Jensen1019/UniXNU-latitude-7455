# UniXNU · Dell Latitude 7455 (macOS on Snapdragon X Elite)

[![Stage 1 ESP](https://github.com/haol666/UniXNU-latitude-7455/actions/workflows/stage1-kernel.yml/badge.svg?branch=main)](../../actions/workflows/stage1-kernel.yml)

Native **macOS 27.3 (`26C5035r`, arm64e, EL1 4 KiB XNU)** bring-up device repository for the
**Dell Latitude 7455** (Qualcomm Snapdragon X Elite `X1E-80-100`, Adreno X1-85), built on
[UniXNU](https://github.com/UniXNU/UniXNU) and derived from the verified same-SoC baseline
[ccmd16/UniXNU-yoga-slim7x](https://github.com/ccmd16/UniXNU-yoga-slim7x).

**In Chinese:** 这是在戴尔 Latitude 7455（骁龙 X Elite X1E-80-100，Adreno X1-85）上通过 UniXNU
原生 EL1 4KB 内核运行 macOS 27.3 的设备仓库。它与联想 Yoga Slim 7x（X1E-78-100）是同一颗
hamoa SoC、同一颗 GPU，Stage 1 基线完整继承自已实机验证的 ccmd16 仓库。

> **当前状态：仓库由 Linux 公开源码推导构建，机主暂时没有实机，全部 area 处于 `planned`。**
> GitHub Actions 全流程编译已经打通（内核 → 预链接 → UniXNU.efi/DarwinBoot.efi → GPU addon →
> 可部署的 USB ESP 包）。**下一步唯一缺的就是真机信息**——如果你有一台 Latitude 7455，
> 请看下面的「设备信息采集指南」，你贡献的一份固件/日志就能推进一整个阶段。

## Hardware target

| Component | Dell Latitude 7455 | 与 Yoga Slim 7x 基线的关系 |
| --- | --- | --- |
| SoC | Snapdragon X Elite `X1E-80-100`（12× Oryon v1，3 簇，双核 boost 4.0 GHz） | 同硅片，仅频率 bin 不同 |
| GPU | Adreno X1-85（chip id `0x43050c01`，A7xx） | **完全相同** |
| DRAM | 高配 32 GiB，hamoa 内存布局（低窗 + 0x8_8000_4000 高窗） | 相同 |
| Display | 14″ 2560×1600 eDP 触摸屏，面板 ID **LGD 0x0754**（走 mdss_dp3） | 面板不同；Stage 1 只用 UEFI GOP |
| Keyboard/Touchpad | HID-over-I²C：i2c0 `0x5` / `0x2c`，描述符寄存器 `0x20` | 地址不同（Yoga 是 0x15/0x3a/0x2c@0x1） |
| Touchscreen | 实际枚举在 `0x34`，VID:PID `1FD2:B011`（DT 里写 0x09 是错的） | 无对应（Yoga 是 Goodix 27C6:0123） |
| Audio | 4× WSA8845（swr0/swr3，**拓扑与 Yoga 逐字节一致**）+ **WCD9385** 耳机 codec（swr1/swr2）+ VA DMIC | 扬声器完全一致；WCD9385 是 Yoga 没有的独有部件 |
| Camera | OV02E10 RGB + Himax HM1092 IR（CCI/MIPI，未列入任何阶段） | 同架构，均不计划支持 |
| Wi-Fi/BT | WCN7850（pci `17cb:1107`），BT 走 uart14 | **完全相同** |
| Storage | NVMe（pcie6a）；Stage 1 外置 USB 根 | 相同方案 |
| UEFI | Insyde，BIOS 2.16.0 起步，GOP + 外置 USB ESP 引导 | 同机制 |

Board facts 的出处：主线 Linux
[`x1e80100-dell-latitude-7455.dts`](https://github.com/torvalds/linux/blob/master/arch/arm64/boot/dts/qcom/x1e80100-dell-latitude-7455.dts)
与 [`x1-dell-thena.dtsi`](https://github.com/torvalds/linux/blob/master/arch/arm64/boot/dts/qcom/x1-dell-thena.dtsi)，
以及 [mcclory/ubuntu-latitude-7455](https://github.com/mcclory/ubuntu-latitude-7455) 的实测记录。

## Bring-up stages

- **Stage 0（当前，CI-only）**：设备仓库成型，Actions 出完整的 Stage 1 USB root ESP 产物。
- **Stage 1**：真机首次从外置 USB ESP 引导，EL1 内核 + GOP 控制台出字（`vc-text=1`）。
- **Stage 2**：USB 根 → 内置 NVMe，进 macOS 基础系统（BaseSystem）。
- **Stage 3**：Adreno X1-85 硬件加速（继承 Yoga 的 NativeMetal addon）。
- **Stage 4**：I²C-HID 键盘/触控板（thena 地址）、电源/电池。
- **Stage 5**：Wi-Fi（WCN7850）、音频外放（WSA8845 拓扑一致）、可选 WCD9385 耳机。

## Building (CI)

每次 push 到 `main` 自动触发 [stage1-kernel.yml](.github/workflows/stage1-kernel.yml)
（macOS runner，约 1–2 小时），产出：

- `latitude-7455-usb-root-esp` — 可部署到外置 FAT32 ESP 的完整包
- `latitude-7455-prelinked-kernel` — 预链接内核 + 绑定报告
- `latitude-7455-usb-root-logs` — 构建日志

本地不需要任何构建环境；仓库严格 CI-only。

## 现在能不能安装？/ Can I install it now?

**分两档，请对号入座：**

| 能力 | 现在 | 说明 |
| --- | --- | --- |
| 外置 USB 引导试验（看 UniXNU 菜单、看内核日志） | ✅ 可以 | 从 [Releases](https://github.com/haol666/UniXNU-latitude-7455/releases) 下载预发布包（免登录、长期保存），或取 Actions 工件，5 分钟准备，**不写内置盘**。这是当前最需要的贡献 |
| 进入 macOS 基础系统（USB 根 + APFS） | ⚠️ 流程完整但未验证 | 需要额外构建 USB 根媒体（见下文阶段 B），Dell 上没人跑过 |
| 装到内置 NVMe / 日常使用 | ❌ 不能 | 没有输入驱动、没有 GPU 加速、没有电池报告；Stage 1 范围不含这些 |

> Releases 里的 `v0.1.0-stage1` 是同一个包，免登录下载并长期保存，附 `SHA256SUMS`；Actions 工件绑定 macOS 27.3 `26C5035r`，**7 天后过期**。所有实验只碰外置 USB，内置盘与 Windows 引导项保持不动。

### 阶段 A — 只验证引导（推荐所有机主先做，5 分钟）

1. 准备一个 U 盘（≥ 1 GB），在 Windows 上用 `diskpart` 建 **GPT + FAT32** 分区（分区类型设为 EFI System），或直接用 Rufus 生成空白的 GPT/FAT32 盘。
2. 解压 `latitude-7455-usb-root-esp.zip` 到该 FAT32 分区**根目录**，保持相对路径（应有 `EFI/BOOT/BOOTAA64.EFI`、`EFI/UniXNU/…`、`manifest.json`）。
3. 开机按 **F12**，选 USB 设备引导，进入 UniXNU 菜单（两项：「UniXNU macOS 27.3 (Latitude 7455)」与「Restart」）。
4. 选第一项。控制台会开始打印内核早期日志（`vc-text=1`）。**Stage 1 没有可挂载的根卷，预期在内核启动后半段 panic** —— 这不是失败，是我们要的第一份数据。
5. 回传：屏幕照片/录像 + U 盘上的 `EFI/UniXNU/yoga-boot.log`（如果生成）。

这一步能回答三个关键未知数：UEFI 交给 DarwinBoot 时是否在 EL2、内存图是否与 Yoga 基线一致、内核能否在 X1E-80-100 上跑到 root mount。

### 阶段 B — 完整 USB 根（阶段 A 通过后再做）

目的：把 macOS SystemOS/Data 放到外置盘的**连续分区**上，让 `ShengUfs` 源存储运行时挂载根卷。
流程与工具全部继承自验证过的 Yoga 基线（`tools/build-usb-root.py`、`tools/deploy-usb-root.ps1`），
**但从未在 Latitude 7455 上执行过**：

1. 同一块 USB 盘：**exFAT 数据分区 + FAT32 ESP**（512 字节逻辑扇区、GPT）。
2. 从 26C5035r IPSW 解出三个窗口镜像放到 exFAT 分区：`plain/141-22233-021.dmg`（OS）、
   `plain/141-22145-021.dmg`（SystemOS）、`restore/141-22106-021.dmg`（App），并准备对应 root pins。
3. `python3 tools/build-usb-root.py` 生成 `root-windows.img` 与 `usb-media-layout.json`（要求连续 extent）。
4. Windows PowerShell：`.\deploy-usb.ps1 -Bundle <esp.zip> -DataDrive <盘符> -EspId <ESP 分区 GUID> -Revision <提交短哈希>`，
   脚本会校验 exFAT/FAT32 归属、连续 extent、逐文件回读哈希后才切换菜单。
5. 结果与日志回传方式同阶段 A。

> 该阶段的每一步都有脚本内自校验（卷身份、GUID、连续块、读回校验）。任何校验拒绝都不是 bug，
> 是防止写错盘；把报错原文发 issue 即可。

## 设备信息采集指南 / Device information collection guide

以下按**优先级**列出我们需要的材料。原则：**任何人在自己机器上合法采集、非公开的固件只走私密渠道，公开 issue 里只发哈希与日志。**

### P0 - 固件备份（Windows 还在的话，装 Linux 前务必做）

Qualcomm 板级固件只随 Windows 驱动发行，仓库不分发。需要从 **Latitude 7455 自己的**
`C:\Windows\System32\DriverStore\FileRepository` 提取（整目录拷贝到 U 盘即可，约几百 MB），然后：

```bash
# 在任意 Linux/x86 机器上
sudo apt install qcom-firmware-extract   # 或从 Ubuntu Concept PPA 获得 v20
# v20 有两个已知 bug，先打这两个补丁（各一行）：
#   LP#2171350: -d 模式先查分区再查搜索路径 → 调换 if 条件
#   LP#2171351: 文件清单缺 qcvss8380.mbn → 清单里补一行（不存在的文件会被跳过）
qcom-firmware-extract -d /path/to/FileRepository_backup
```

产出目录中我们需要（**不要上传到公开渠道**，见文末提交方式）：

| 文件 | 用途 | 消费方 |
| --- | --- | --- |
| `qcom/x1e80100/dell/latitude-7455/qcdxkmsuc8380.mbn` | GPU ZAP 固件 | Stage 3 GPU |
| `qcom/x1e80100/dell/latitude-7455/qcadsp8380.mbn` + `adsp_dtbs.elf` | ADSP 音频拓扑 | Stage 5 音频 |
| `qcom/x1e80100/dell/latitude-7455/qccdsp8380.mbn` + `cdsp_dtbs.elf` | CDSP | 后续 |
| `qcom/x1e80100/dell/latitude-7455/qcvss8380.mbn` | Iris 视频解码 | 后续 |

同时在 [proprietary-files.txt](proprietary-files.txt) 里记录每个文件的 SHA-256（这个可以公开）。

### P0 - Linux 侧基准 dump（U 盘启动 Ubuntu 26.10 ARM64 即可）

参考 [mcclory 的实测帖](https://discourse.ubuntu.com/t/latitude-7455-on-26-10-built-it-twice-used-it-for-a-week-heres-whats-left/89825)装好 Concept 内核后，跑：

```bash
# 设备树与已加载驱动快照
sudo dtc -I fs -O dts /sys/firmware/devicetree/base > my-latitude-7455.dts
lsmod > loaded-modules.txt
sudo dmesg > dmesg-boot.txt          # 开机后立刻执行，含 ath12k/音频/面板枚举
sudo lspci -nnvv > lspci.txt         # WCN7850: 17cb:1107
sudo lsusb -v > lsusb.txt 2>&1

# 屏幕面板 EDID
for c in /sys/class/drm/card*-*; do
  cat "$c/edid" | edid-decode > "edid-$(basename $c).txt" 2>&1
done

# 键盘/触控板 HID 报告描述符（后续输入驱动必需）
for d in /sys/bus/i2c/devices/*/; do
  echo "== $d" >> i2c-hid.txt; ls -la "$d" >> i2c-hid.txt
done
sudo hexdump -C /sys/bus/hid/drivers/i2c-hid/*/report_descriptor >> i2c-hid.txt 2>/dev/null

# 触摸屏确认（重点：DT 写 0x09，真机在 0x34）
sudo dmesg | grep -i -E "touch|1fd2|hid" > touchscreen.txt

# 音频拓扑
cat /proc/asound/cards > audio-cards.txt
aplay -l >> audio-cards.txt

# 电池/电源（供 power area 参考）
upower -d > upower.txt
cat /sys/class/power_supply/BAT*/uevent > battery.txt 2>/dev/null
```

把以上产物一起打包。

### P1 - 引导/固件信息

- **UEFI 版本**（BIOS setup 首页照片即可）
- 首次引导 UniXNU 时的照片 + `EFI/UniXNU/yoga-boot.log`（部署方式见上文 [阶段 A](#阶段-a--只验证引导推荐所有机主先做5-分钟)）
- UEFI shell 里 `dh` 与 `memmap` 输出照片（如方便）

### 如何提交 / How to submit

1. **公开材料**（dmesg、EDID、DTS dump、日志、哈希、照片）：开 issue，用 **Device info** 模板
   （[.github/ISSUE_TEMPLATE/device-info.md](.github/ISSUE_TEMPLATE/device-info.md)），中文英文均可。
2. **固件二进制**（DriverStore 提取产物）：不在公开渠道传播。联系仓库 owner（issue 里说一句
   "我有固件"，我们会给你私密上传方式），仓库只登记哈希与用途。
3. **首次引导测试**：下载 Actions 的 `latitude-7455-usb-root-esp` 工件，按上文
   [阶段 A](#阶段-a--只验证引导推荐所有机主先做5-分钟) 部署到外置 U 盘 FAT32 ESP，开机按 F12 选 USB 引导，拍照/录像回来。**全程不写内置盘。**

## Repository layout

| Path | Contents |
| --- | --- |
| [board.toml](board.toml) | Format 2 board definition（组件、内核参数、ADT、payload） |
| [dts/latitude_7455.dts](dts/latitude_7455.dts) | Stage 1 设备树（hamoa SoC 子集） |
| [configs/latitude_7455_macos_defconfig](configs/latitude_7455_macos_defconfig) | 内核 defconfig |
| [patches/](patches/) | XNU/ArmCpu 补丁序列（继承自 X1E 基线，SoC 级） |
| [tools/](tools/) | 打包、部署、日志解码（继承，板名已适配） |
| [porting.toml](porting.toml) | Format 2 移植记录（13 area，全部 planned，诚实记录） |
| [.github/workflows/stage1-kernel.yml](.github/workflows/stage1-kernel.yml) | 主构建链 |

## Attribution & relationship

- **[ccmd16/UniXNU-yoga-slim7x](https://github.com/ccmd16/UniXNU-yoga-slim7x)** — Stage 1 基线的
  来源：板卡结构、XNU 补丁序列、USB 根运行时、打包与部署工具全部继承自此，本仓库只替换板卡
  身份（DTS / defconfig / payload）并按 thena 设备树重写移植记录。所有实质性脚本与补丁的著作权
  归原作者，见 [NOTICE.md](NOTICE.md)。
- **[mcclory/ubuntu-latitude-7455](https://github.com/mcclory/ubuntu-latitude-7455)** — 本机 Linux
  事实来源：触摸屏地址、固件提取坑、亮度 bug、设备矩阵。
- **[UniXNU](https://github.com/UniXNU/UniXNU)** 及其 sm8750 / sheng 组件上游。

## Safety & scope

- Stage 1 只从**外置 USB** 的 FAT32 ESP 引导，不触碰内置 NVMe、不修改 Windows 引导项。
- 仓库不包含任何 Apple、Qualcomm 或戴尔的专有二进制；macOS 镜像由 CI 按官方公开渠道拉取，
  固件由贡献者自备。

## Local Latitude 7455 Stage 3 evidence (2026-12-25)

- Owner unit reached macOS welcome; actual input, GPU presentation, and thermal control are not validated.
- Local firmware DSDT and boot log remain private; relevant hardware facts are recorded in `porting.toml`.
- Keep Windows operational while investigating the fan EC. No EC register writes, stress tests, or internal disk changes.
- Input follow-up: collect HID report descriptors from a native Linux session if available; WSL does not expose the laptop I2C devices directly.
- CI: not run for this local evidence-only update. No runtime changes or new EFI artifact.
- Windows read-only follow-up: collect PnP properties, stack, relationships and resources for QTEC0001, DELL04F3, QCOM0D05, PNP0C0B, I2C1/I2C6 and USB controllers. Keep raw outputs private. The original GPU firmware is locally verified; do not commit it. Ubuntu GPU initialization and desktop responsiveness remain unresolved. Windows boot recovered after external devices were disconnected.
- Power follow-up: EC static address 0x3b on I2C6; Linux EC work is a reference only, with Dell thermistor mapping unverified. Battery uses Qualcomm PMIC GLink / ADSP, not a direct host SMBus probe. Keep GPIO 65 and I2C20 reserved; avoid EC reset, thermal writes, direct battery-bus access and boot testing until safety prerequisites are satisfied.
- Downstream addressing requires an independently initialized left rear host, configured high-speed hub and fresh post-reset port state. The helper is not called at boot. Capture the actual slot and TT mode separately from Windows device addresses.
- USB diagnostics. In a newly built Stage 1 kernel log, collect only the Dell USB registry lines at sampler reports 11, 46 and 61. Counts cover all controllers. A missing line is inconclusive, -1 means no iterator, and a positive HID count alone cannot identify the rear port or the mouse. Hardware: NOT RUN.
- Wired mouse reader. Poll only after Boot protocol and endpoint setup. Track valid reports, dropped packets and faults separately. On stop or fault, deliver any button release and quiesce the endpoint before reclaiming memory. No boot or IOHID hook is enabled.
- USB 2 hub diagnostics. Record the controller, root port and per-port power, connection, enable and over-current bits without serial numbers. The standalone reader requires an already configured hub. No boot hook is enabled. A port power bit is not a voltage measurement.
- Latitude 7455 owner Windows capture, 2026-12-28. Parent hub port 1 leads to 05e3:0610. Port 3 has 1c4f:0034, port 4 has 046d:c539. Repeat with the same cable layout and record speed, EP0, IN packet size and bInterval. Omit serials. Enumerate ports and slots again at boot.
- Windows mouse evidence (2026-12-28). The owner observed 1c4f:0034 and 046d:c539 via 05e3:0610 on QCOM0C8B. Windows reports class 03, subclass 01, protocol 02 for the wired 1c4f:0034. Record root and downstream port numbers without serial numbers. A mouse-class node alone does not establish boot protocol support. The host decoder has no live controller or macOS event connection.
- Owner-assisted external USB port map captured in Windows: right USB-A 0x0a400000; left Type-C near hinge 0x0a600000; left Type-C near front 0x0a800000. Preserve the active root transport; test any future secondary-controller path independently.

### Local Stage 3 input groundwork (not a deployable driver)

- Dell board resource constants: external root USB-A 0x0a400000 (unchanged), secondary left USB-C controllers 0x0a600000 and 0x0a800000; internal fingerprint controller excluded. The allowlist is not used to initialize a secondary controller yet.
- I2C1 / GENI resource 0x00b80000, IRQ 405, 400 kHz; keyboard 0x05 and touchpad 0x2c, descriptor register 0x20. Implemented a bounded HID-over-I2C descriptor and input frame decoder; no assumptions about device-specific HID report layouts.
- Synthetic host test: tests/dell7455-input.cpp, registered in stage1-kernel.yml. CI: NOT RUN. New runtime behavior: NOT RUN. No USB HID enumeration, GENI bus access, IOHID registration, EC writes, or battery bus access added.
- DSDT interrupt resources for the two devices: keyboard GIO0 pin 384 and touchpad pin 896, both level-triggered, active low, pull-up. Recorded only; the GENI transport is still a design outline in `porting.toml`.
- Do not deploy these changes until build verification and thermal safety prerequisites are satisfied. Preserve the existing bootable Stage 2 external media.

### Local Stage 3 thermal groundwork (not a fan driver)

- Why the fan stays off: the Linux dell-xps-ec driver shows this EC does not read the thermistors itself. The SoC must report each sensor to it over I2C (7-bit 0x3b, 100 kHz) as `FB 20 <id> 02 <little-endian 16-bit tenth-degree Celsius>` every 50 to 100 ms, and the EC drives the fans from those reports. The owner DSDT carries the same frame. macOS reports nothing, so the EC has no fan input. This explains the observation; it is not a validated fan driver.
- `package/yoga-usb/Dell7455EcProtocol.h`: wire constants and the single temperature report encoder, plus fan speed request and readback helpers. No MMIO, I2C, clock or GPIO, and no kernel source includes it.
- `package/yoga-usb/Dell7455ThermalReporter.h`: a pure policy state machine. It emits only for a thermistor that is explicitly mapped and has a valid, fresh reading. It never substitutes a value for a failed read and never clamps a high reading, so the EC's own protection is never misled. An empty mapping emits nothing, which is the default.
- Deliberately not encoded: the DSDT fan profile, lookup table, trip point, threshold, sample rate and enable/disable writes.
- `tests/dell7455-thermal.cpp` is registered in stage1-kernel.yml. With the CI flags it compiles and links cleanly for x86-64 and for an ARM64 target. It has not been executed: the Code Integrity policy on the owner's Windows machine blocks freshly built programs, so the assertions have not run anywhere. CI: NOT RUN. Hardware: NOT RUN.
- `tests/dell7455-dsdt-evidence.py --dsl <local DSDT>` cross-checks the board headers against the private DSDT. Run locally: 25 of 25 constants match. It is not part of CI.
- Dell 7455 evidence from 2026-12-28 is recorded in `Dell7455ThermalMap.h`. The Windows UID 1 observations cover TZ71 through TZ76. TZ77 is excluded from observed lookups. No route is approved for native reporting.
- For follow-up evidence, record the driver revision and configuration hash, then compare timestamped ADC channel readings with the UID 1 zones and EC reports in the same capture. Preserve units and missing samples. Keep raw ETL files, driver resources and identifiers private.
- Unconfirmed: the thermistor id to sensor mapping on this board, the EC's handling of missing or out-of-range reports, and the layout of the fan speed readback (see `porting.toml`). No EC transaction has been executed from macOS, and the native boot pause remains in force.
- Passive capture on the owner's Windows (2026-12-25): Windows sends `FB 20 <id> 02 <little-endian 16-bit tenth-degree Celsius>` for seven thermistor ids, 0x01 through 0x07, each about once a second. The wire format is confirmed on this machine; which physical sensor sits behind each id is still unknown, and the XPS 13 9345 table does not apply.
- Revised after review: the policy values live in `ThermalReportPolicy`, each marked evidence or unverified design assumption. `Reporting` now requires that every sensor was actually delivered within the last two periods; `SendFault` is a separate state; `Degraded` and `Blind` expose how long delivery has been incomplete.
- `package/yoga-usb/Dell7455PmicAdc.h`: a model of the PMIC5 Gen3 ADC conversion over SPMI, with every access through caller-supplied bus callbacks. No PMIC register has been accessed from macOS. The 100k thermistor table is not reproduced.
- `package/yoga-usb/Dell7455GeniI2c.h`: command word, clock timing and FIFO word encoding for the I2C1 serial engine. Only the 19.2 MHz timing table is encoded; the GPIO clock setup is not established and no GENI register has been accessed.
- Reference: Linux tag v7.4 (commit 87b69755cfd3), kept privately outside this repository. The Stage 3 code is an independent implementation of the register offsets and arithmetic.
- All four host tests (`dell7455-thermal`, `dell7455-input`, `dell7455-pmic-adc`, `dell7455-geni`) compile and link without a diagnostic for x86-64 and compile cleanly for ARM64. None has been executed: the Code Integrity policy on the owner's machine blocks freshly built programs. CI: NOT RUN. Hardware: NOT RUN.
- `tools/dell7455-presentation-diag.py <kernel-boot-log.bin>` [--json]: read-only diagnosis of the display presentation chain. Run locally on snapshot 103: WindowServer opened 6 framebuffer clients but submitted no swap (`offers=0 copies=0 vsync=0 validated=0`), and `NativeAdrenoMetal` sent zero progress markers (`marks=0`, `starter=-`); the bottleneck is upstream of both the CPU copy path and the recovered BoMap failure. The script itself ran and passed a text/JSON/negative test locally; no kernel or boot-arg change was made.

### Dell XR10 timing capture

The owner saw slowly changing Setup Assistant greetings on build 22 with the earlier GPU addon and matching TrustCache. Snapshot 828 lacks console display counters after the GUI transition. This diagnostic change has not run on the Dell yet.

Read two or more stable USB writer checkpoints from the same boot after the greeting appears. Use differences over several seconds. Completed CPU transfers/s = Δxr_done × xr_hz / Δxr_now. Mean prepare, conversion and drain time in ms = 1000 × Δxr_ticks / (Δxr_done × xr_hz). Require a constant positive counter frequency, increasing time, nonzero completion delta for mean time and no increase in xr_fail. Samples are approximate at frame boundaries. These counts exclude GPU rendering, compositor scheduling and physical panel refresh. If xr_unavailable=1, the display hook is absent. Do not interpret missing fields as zeros.
