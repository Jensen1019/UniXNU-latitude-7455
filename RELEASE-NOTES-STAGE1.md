# Stage 1 USB root ESP — Dell Latitude 7455 (macOS 27.3, 26C5035r)

**这是给机主做“第一次引导试验”用的 ESP 包，不是可用的 macOS 安装。**
**This is a boot-test ESP for the machine owner. It is NOT a usable macOS installation.**

## 里面是什么 / What is inside

| 文件 / File | 说明 / Notes |
| --- | --- |
| `EFI/BOOT/BOOTAA64.EFI` | 原生 ARM64 UEFI 引导链（UniXNU + DarwinBoot，EL2 补丁） |
| `EFI/UniXNU/UniXNU.efi` | UniXNU 引导菜单 `UniXNU macOS 27.3 (Latitude 7455)` / `Restart` |
| `EFI/UniXNU/Payloads/kernel.macho` | 为 X1E-80-100 构建并完成 System/Data prelink 的 macOS 内核 |
| `EFI/UniXNU/Payloads/kernel.macho.gpuaddon` | NativeMetal V2（Adreno X1-85）GPU 加载器，2,885,368 B，GpuAddon ADT slot 已校验 |
| TrustCache / root policies / data seed | 继承自 26C5035r IPSW 的信任链与空 Data 策略 |
| `manifest.json` | 每个文件的尺寸与 SHA-256 |

构建来源 / Built by GitHub Actions run `49694968428`（attempt 2），commit `063baf1`。

## 适用条件 / Requirements

- 仅限 **Dell Latitude 7455（骁龙 X Elite X1E-80-100，Adreno X1-85）**；同 SoC 的其他机型不保证。
- 一块 ≥ 1 GB 的 U 盘，**GPT + FAT32** 的 EFI 分区。
- 目标机 BIOS 中关闭 Secure Boot，并允许外部介质引导。
- **全程只写外置 U 盘，不碰内置 NVMe 与 Windows 引导项。**

## 状态 / Status

| 能力 | 现在 |
| --- | --- |
| 外置 USB 引导、看内核日志 | ✅ 可以试，这是当前最需要的贡献 |
| 进入 macOS 基础系统（USB 根 + APFS） | ⚠️ 流程完整但**从未在 Latitude 7455 上执行** |
| 装到内置盘 / 日常使用 | ❌ 不行，Stage 1 不含输入、GPU 加速、电池等驱动 |

**关键事实：这套固件从未在任何 Latitude 7455 上引导过。** 所有硬件相关结论都继承自同 SoC 的
Yoga Slim 7x 基线（ccmd16/UniXNU-yoga-slim7x），并在本仓库 `porting.toml` 中标注为 `planned`
（`Hardware: NOT RUN`）。内核跑到后半段 panic 是**预期结果**，不是打包错了。

## 怎么试 / How to try (5 分钟)

1. 把 `latitude-7455-usb-root-esp.zip` 解压到 FAT32 分区根目录，保持相对路径。
2. 开机按 **F12** 选 USB，进入 UniXNU 菜单，选第一项。
3. 控制台会打印内核早期日志（`vc-text=1`），随后预期 panic。
4. 回传：屏幕照片/录像 + U 盘上的 `EFI/UniXNU/yoga-boot.log`（如生成），以及本机固件与内存信息。

详细步骤与采集清单见仓库 README 的「现在能不能安装？」与「设备信息采集指南」章节。

## 不含什么 / What is NOT included

- 不含任何 Apple 商业组件、IPSW 原文件或专有固件；需要的固件由使用者在 CI 中按 SHA-256 自行从本机提取。
- 不含可引导的 macOS 安装器；本包只做引导链与内核启动验证。

## 校验 / Verify

```
shasum -a 256 -c SHA256SUMS
```

任何与本说明不符的差异请开 issue 并附 `manifest.json` 与日志。
