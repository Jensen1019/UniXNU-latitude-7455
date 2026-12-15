# UniXNU · Dell Latitude 7455 开发约定

本文件适用于 `haol666/-UniXNU-latitude-7455`。项目目标是在 Dell Latitude 7455（Snapdragon
X Elite X1E-80-100）上用原厂 ARM64 UEFI、DarwinBoot 和原生 EL1、4 KiB 页表的 XNU 实现
macOS 兼容。机主当前没有实机，仓库处于 Stage 0（CI-only），全部移植结论以
[porting.toml](porting.toml) 为准，所有 area 均为 `planned`、`Hardware: NOT RUN`。

## 接手与工作方式

- 这是一个**社区驱动**的端口：真机信息（固件哈希、Linux dump、启动日志）全部来自 issue 贡献者。
  每收到一份材料，把事实写进 porting.toml 对应 area 的 `findings`/`evidence`，并注明来源与采集者。
- 基线是 [ccmd16/UniXNU-yoga-slim7x](https://github.com/ccmd16/UniXNU-yoga-slim7x)（同 SoC、同
  GPU 的已验证移植）。**任何从 Yoga 继承的值（内核参数、ADT 属性、chosen 节点名）在实机证据
  到来前都不算验证过**，不得把基线行为表述为 Dell 上的行为。
- 构建纪律：**一切构建走 GitHub Actions**（stage1-kernel.yml），本地不编译。修改后 push，
  以 CI 结果为准；CI 绿 ≠ 真机可用，每次汇报分列「CI 结果」与「实机状态」。
- 校验 [porting.toml](porting.toml)（在 UniXNU 检出目录执行）：

```sh
python3 scripts/porting-record.py check --device ../UniXNU-latitude-7455
```

## 设备信息纪律

- 专有固件（DriverStore 提取物）一律走私密渠道，仓库只登记 SHA-256；公开 issue/PR 里出现固件
  二进制要立即删除。
- 公开材料（dmesg、DTS dump、EDID、照片）可以贴 issue，但要提醒贡献者脱敏（序列号、WiFi 密码）。
- 引导测试只允许外置 USB ESP，不触碰内置 NVMe、不改 Windows 引导项。

## 修改范围

- 新增 Dell 事实 → 更新 [porting.toml](porting.toml) 相应 area + [README.md](README.md) 采集指南。
- 板级改动 → [board.toml](board.toml)、[dts/latitude_7455.dts](dts/latitude_7455.dts)、
  [configs/latitude_7455_macos_defconfig](configs/latitude_7455_macos_defconfig)。
- **不要重命名**继承的 `yoga-*` 标识符（chosen 节点、boot 参数、脚本与包名）：它们是 X1E 平台
  级代码的接口，见 [NOTICE.md](NOTICE.md)。

## 每轮汇报

1. 上轮卡点（最后成功阶段、首个失败、日志证据）
2. 本轮改动（文件、原因、影响；继承行为 vs Dell 事实分列）
3. 验证结果（CI run 链接、实机状态——没有就写 `Hardware: NOT RUN`）
4. 下一轮计划与所需材料（哪个 area、缺什么信息、找谁要）
