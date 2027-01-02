<h1 align="center">OpenUSB4</h1>

<p align="center"><b>Intel 集成 &amp; 独立 Maple Ridge / Alpine Ridge C / Titan Ridge 雷电 3 / 4 / USB4 的 macOS 原生驱动</b><br>macOS 15 Sequoia &amp; 26 Tahoe · 40 Gb/s PCIe 隧道 · 原生雷雳网桥 · S0ix 深度休眠 · Intel 11 代至酷睿 Ultra + JHL8540/JHL8340 + JHL6340/JHL6540 + JHL7540/JHL7340</p>

<p align="center"><a href="https://github.com/yuanshuai2017/OpenUSB4/releases/latest"><img src="https://img.shields.io/github/v/release/yuanshuai2017/OpenUSB4?label=release"></a> <img src="https://img.shields.io/badge/macOS-15%20%26%2026-blue"> <img src="https://img.shields.io/badge/arch-x86__64-lightgrey"> <img src="https://img.shields.io/badge/license-BSD--3--Clause-green"></p>

<p align="center"><a href="README.md">English</a></p>

如果对你有帮助，欢迎在 [GitHub](https://github.com/yuanshuai2017/OpenUSB4) 点个 ⭐ Star，让更多用户看到。

---

OpenUSB4 是面向 Intel 集成雷电 4 / USB4 控制器及独立 Intel Maple Ridge（`JHL8540` / `JHL8340`）、Alpine Ridge C（`JHL6340` / `JHL6540`）、Titan Ridge 4C（`JHL7540`）控制器的 macOS 原生内核驱动，同时支持软件连接管理器（SW CM）与固件 ICM 模式。在集成平台与独立 Maple Ridge / Titan Ridge 上无需修改 DSDT 或 `SSDT-XOSI`，自动接管控制权、建立 40 Gb/s 双通道 PCIe 隧道、在「系统信息」原生显示雷雳总线与外设真实型号（含只读 USB4 DROM 读取），并自动注册原生「雷雳网桥 (`bridge0`)」。

**Intel NUC8（Alpine Ridge C 雷电 3 ICM）**：该机未插线时控制器被 power gate，必须在 PCI 枚举前通过少量 OpenCore ACPI 补丁完成强制加电与 OEM `OSUP` 寄存器握手。完整、已实机验证的配置见 [Models/NUC8/README_CN.md](Models/NUC8/README_CN.md)（英文版：[Models/NUC8/README.md](Models/NUC8/README.md)）。

## 功能

| 功能 | 适用平台 | 状态 |
| --- | --- | --- |
| 40 Gb/s 双通道绑定与双向 PCIe 隧道（NVMe 硬盘盒、扩展坞等） | SW CM（12 代 ～ 酷睿 Ultra） | ✅ 可用 |
| 热插拔、双口换插、冷启动 / 重启免拔插 | SW CM | ✅ 可用 |
| 原生「系统信息 → 雷雳/USB4」显示（`SPThunderboltDataType`，含 USB4 DROM 真实厂商/型号/修订号与 ICM 1–2 级上报） | SW CM & ICM（含 Maple Ridge、Alpine Ridge C 与 Titan Ridge 4C） | ✅ 可用 |
| 纯 MSI 事件驱动零冗余中断 & S0ix 深度睡眠唤醒（`D3hot` + `TDM0._PS3` + TRP LTR 清理） | Lunar Lake / SW CM | ✅ 可用 |
| 独立 **Maple Ridge** 固件 ICM 协同、热插拔实时上报、睡眠唤醒与 `bridge0` | Maple Ridge（`1137`/`1134`） | ✅ 可用 |
| 独立 **Alpine Ridge C** 雷电 3 ICM 冷启动、热插拔、睡眠唤醒、Type-C 硬盘/扩展坞/DP 与 `bridge0`（`0.5 ms`，`16.2 / 19.1 Gbps`） | Intel NUC8 Alpine Ridge C（`15d9`/`15d2`，需配套 [ACPI 补丁](Models/NUC8/README_CN.md)） | ✅ 可用 |
| 原生「雷雳网桥 (`bridge0`)」（64 KB IPv4 TSO + `TBNET_E2E` 硬件流控） | Tiger Lake、Maple Ridge、Alpine Ridge C 与 Titan Ridge 4C ICM | ✅ 可用 |
| 原生「雷雳网桥 (`bridge0`)」（SW CM XDomain + 双向 DMA Hop 隧道） | SW CM（12 代 ～ 酷睿 Ultra） | 🧪 实验性 — 单机 `bridge0` 已验，欢迎双机直连实测 |
| USB4 内部 DisplayPort 隧道（注：Type-C DP Alt Mode 与 Maple Ridge 固件 DP-in 均独立可用） | SW CM | ⏳ 暂未实现 |
| 多级菊花链（`Depth >= 2`） | SW CM（Maple Ridge ICM 已支持 2 级只读上报） | ⏳ 暂未实现 |

**40 Gb/s 链路 · 1802 MB/s 外置 NVMe 读取 · 18.3 Gbps 雷雳网桥 · 99.7% S0ix `SLP_S0`**

实测环境：H3C MegaBook 14（Lunar Lake 酷睿 Ultra 5 228V、macOS 26.7.3、`ASM2464PD` + 128 GB OEM SK hynix 盘、`S0ixStandby`）与 Tiger Lake ICM（`9a1b`/`9a1d`、macOS 15.8.2）经原生 `bridge0` 直连 M4 Mac mini。

<p align="center">
  <img width="820" alt="系统信息 雷雳/USB4" src="https://github.com/user-attachments/assets/d7ca8cf9-f2ee-4108-bafa-255f9c9306ad" />
  <br>
  <img width="517" alt="PCIe NVMe 8.0 GT/s x4" src="https://github.com/user-attachments/assets/9d1fddd7-812f-4eca-bfff-21cde795149a" />
</p>

## 支持的控制器

| 平台代际 | NHI PCI ID（`8086:xxxx`） | 对应雷电根端口（TRP） | 验证状态 |
| --- | --- | --- | --- |
| **Lunar Lake-M**（酷睿 Ultra 200V） | `a833`、`a834` | `a84e`、`a84f`、`a860`、`a837` | ✅ 已实机验证（`a833`，macOS 26.7.3） |
| **Arrow Lake-S/H & Meteor Lake-P/H** | `7ec2`、`7ec3` | `7ec4`、`7ec5`、`7ec6`、`7ec7` | ✅ 已实机验证（`7ec2`，Z890 / B860G，265K / 270K Plus，macOS 15 & 26） |
| **Alder Lake**（12 代） | `463e`、`466d` | `466e`、`463f`、`462f`、`461f` | ✅ 已实机验证（`463e`，Y9000X / 幻 16 2022，macOS 26） |
| **Tiger Lake**（11 代 UP3/UP4/H） | `9a1b`、`9a1d`、`9a1f`、`9a21` | `9a23`～`9a29`、`9a2b`～`9a31` | ✅ 已实机验证（`9a1b`/`9a1d` PR #4；`9a1f` Issue #5；MateBook E / X1C9 / Precision 7560） |
| **Maple Ridge 4C**（独立 JHL8540） | `1137` | 固件 ICM（`1136` 桥） | ✅ 已实机验证（ZBook Fury 16 G9 / MSI Z590 / MEG Z690I，macOS 15 & 26，Issue #6） |
| **Maple Ridge 2C**（独立 JHL8340） | `1134` | 固件 ICM（`1133` 桥） | 🧪 已内置（待实机反馈） |
| **Alpine Ridge C**（独立 JHL6340 2C / JHL6540 4C，雷电 3 ICM） | `15d9`、`15d2` | 固件 ICM（`15da`、`15d3` 桥） | ✅ 已实机验证（`15d9`，Intel NUC8i5BEK，macOS 15.8.2，ICM + `bridge0` `16.2 / 19.1 Gbps`，PR #7 — [NUC8 配置指南](Models/NUC8/README_CN.md)） |
| **Titan Ridge 4C**（独立 JHL7540，雷电 3 ICM，如 ASUS ThunderboltEX 3-TR） | `15eb` | 固件 ICM（`15ea` 桥；`15ec` xHCI） | 🧪 已点亮（ASUS ROG Z490，macOS 26.7.6，ICM + 系统信息 + 双机 `bridge0`；外设已识别，读写 / DP / 唤醒待验） |
| **Titan Ridge 2C**（独立 JHL7340，雷电 3 ICM） | `15e8` | 固件 ICM（`15e7` 桥） | 🧪 已内置（待实机反馈） |
| **Meteor Lake-M** | `7eb2` | `7eb4`、`7eb5` | 🧪 已内置（待实机反馈） |
| **Raptor Lake**（13/14 代） | `a73e`、`a76d` | `a76e`、`a73f`、`a72f`、`a71f` | 🧪 已内置（待实机反馈） |
| **Panther Lake-M/P**（酷睿 Ultra 3 代） | `e333`、`e334`、`e433`、`e434` | `e34e`/`e34f`/`e360`/`e337`、`e44e`/`e44f`/`e460`/`e437` | 🧪 已内置（待实机反馈） |

<details>
<summary><b>社区已验证机型清单（点击展开）</b></summary>

#### 完整外设 / 网桥 / 睡眠唤醒实测通过
| 机型 / 主板 | CPU / 控制器 | macOS | 实测范围 |
| --- | --- | --- | --- |
| H3C MegaBook 14 | 酷睿 Ultra 5 228V（Lunar Lake `a833`） | 26.7.3 | 40 Gb/s NVMe（`1802 MB/s`）、双口热插拔/换口、冷启免拔插、S0ix `98–99.9%`、系统信息、`bridge0` |
| 华硕 TUF GAMING Z890-PLUS WIFI | 酷睿 Ultra 7 265K（Arrow Lake-S `7ec2`） | 15.8.1 | 40 Gb/s 雷电 3 扩展坞（`8086:15ef` XHCI + 2.5G 网卡）、系统信息（PR #2） |
| 联想拯救者 Y9000X 2022 | i7-12700H（Alder Lake `463e`） | 26.7.3 | 40 Gb/s `ASM2464PD` NVMe、冷启/重启接管、系统信息（Issue #1） |
| Tiger Lake-UP3 笔记本 | 11 代 Tiger Lake（`9a1b`/`9a1d`） | 15.8.2 | ICM + 双机原生 `bridge0`（`18.3 Gbps` 64 KB TSO + `TBNET_E2E`）、睡眠唤醒（PR #4） |
| HP ZBook Fury 16 G9 | i9-12950HX + 板载 Maple Ridge（`1137`，无 SSDT） | 26.7.3 | 40 Gb/s `TBU405Pro` NVMe、双口热插拔、4 次合盖睡眠唤醒不断盘、USB4 DROM、`bridge0`（Issue #6） |
| 微星 Z590-A Pro + MSI TB4 扩展卡 | i9-10900K + 独立 Maple Ridge（`1137`） | 26.7.4 | 双口 40 Gb/s NVMe、USB4 DROM 真实型号/修订号、DP-in 2K 144Hz、`bridge0` |
| 微星 MEG Z690I UNIFY | i9-13900K + 板载 Maple Ridge（`1137`） | 15.8.3 | 40 Gb/s `TB3DOCK2DPPD` 热插拔、系统信息、`bridge0`（Issue #6） |
| Intel NUC8i5BEK | i5-8259U + 板载 Alpine Ridge C（`15d9`，配 NUC8 SSDT） | 15.8.2 | 雷电 3 ICM、无设备识别、冷启/热插拔、睡眠唤醒、Type-C 硬盘/扩展坞/DP、`bridge0`（`16.2 / 19.1 Gbps`，PR #7） |

#### 控制器点亮 & 系统信息 / 雷雳网桥已验证（外设尚未完整实测）
| 机型 / 主板 | CPU / 控制器 | macOS | 实测范围 |
| --- | --- | --- | --- |
| 外星人 Alienware m15 R6 | i7-11800H（Tiger Lake-H `9a1f`） | 15.8.4 | ICM 握手、系统信息、原生 `bridge0`（Issue #5） |
| 华硕 ROG B860-G 小吹雪 | 15 代 Arrow Lake-S（`7ec2`） | 26 | 系统信息双口 40 Gb/s 总线与真实硬件 UID（远景论坛） |
| 华硕 Z890-A | 酷睿 Ultra 7 270K Plus（Arrow Lake Refresh `7ec2`） | 26.7.5 | 系统信息双口 40 Gb/s 总线与真实硬件 UID（远景论坛） |
| 华硕 ROG 幻 16 2022 | 12 代 Alder Lake（`463e`） | 26 | 系统信息双口 40 Gb/s 总线 + 原生 `bridge0`（远景论坛） |
| 华为 MateBook E 2022 | 11 代 Tiger Lake | — | 系统信息双口 40 Gb/s 总线 + 原生 `bridge0`（远景论坛） |
| 联想 ThinkPad X1 Carbon Gen 9 | i5-1135G7（Tiger Lake-U，双 NHI） | — | 系统信息双雷雳/USB4 总线（`总线 0` & `总线 1`）（远景论坛） |
| 戴尔 Precision 7560 | 11 代 Tiger Lake-H | — | 系统信息双口 40 Gb/s 总线与真实硬件 UID（远景论坛） |
| 华硕 ROG Z490 + ThunderboltEX 3-TR | i9-10900K + Titan Ridge 4C JHL7540（`15eb`） | 26.7.6 | ICM 握手、系统信息拓扑、双机 `bridge0`（iperf3 多流聚合 ~16.6 Gbps，双向）；外接雷电外设已识别（TBU405Pro NVMe 硬盘盒；LG UltraFine 5K 为另一台机器上的社区反馈）；NVMe 读写、DP 画面输出与睡眠唤醒重连仍待验（PR #17） |

</details>

暂不支持：**10 代 Ice Lake**（`8a17`/`8a0d`，苹果原生 `IOThunderboltFamily.kext` 已支持，主动排除以免冲突）以及**其他早期独立雷电芯片**（早期步进 Alpine Ridge）。

## 安装

1. 在 [Releases](https://github.com/yuanshuai2017/OpenUSB4/releases) 下载 `OpenUSB4.kext`（或自行编译）。
2. 复制到 `EFI/OC/Kexts/`，并在 `EFI/OC/config.plist` 的 `Kernel → Add` 中添加启用（从旧版 `LNLUSB4.kext` 升级请直接替换旧条目）。
3. **不要**安装到 `/Library/Extensions`，也不要用 `kmutil load` 写入 AuxKC。
4. 保留一份可启动的 EFI 备份；安装前可用 `kextstat | grep IOThunderbolt` 确认系统未加载官方 `IOThunderboltFamily.kext`（避免类名冲突）。本驱动 `IOProbeScore=1000` 可在 `0x15xx` 上优先于 `AppleThunderboltNHI` 胜出。
5. **仅 NUC8 需要**：按 [Models/NUC8/README_CN.md](Models/NUC8/README_CN.md)（英文版：[Models/NUC8/README.md](Models/NUC8/README.md)）应用配套 ACPI 补丁与 OpenCore 配置；Tiger Lake 及更新平台无需此步骤。

### 启动参数

| 参数 | 作用 |
| --- | --- |
| `-openusb4_off` | 应急关闭开关，完全跳过驱动加载（同时兼容旧参数 `-lnlusb4_off`）。 |
| `-openusb4_nonet` | 仅关闭雷雳网桥（`bridge0`）虚拟网卡，保留 USB4 PCIe 隧道功能。 |
| `-openusb4_noe2e` | 关闭 ThunderboltIP 接收环的 NHI 硬件端到端流控（`TBNET_E2E`，默认开启）。 |
| `-openusb4_nobridge` | 关闭独立 Maple Ridge / Titan Ridge 的开机前 `PCI-Thunderbolt` 自动注入钩子（`OpenUSB4BridgePrep`）。 |
| `-openusb4_forcebridge` | 即使原厂 BIOS ACPI 已在 UPSB 下声明内部交换桥子树，仍强制执行 `OpenUSB4BridgePrep` 注入（仅用于排障测试）。 |

## 已知说明

- **独立 Maple Ridge / Titan Ridge 免雷电 SSDT**：`OpenUSB4` 内置纯 IOKit 钩子 `OpenUSB4BridgePrep`，抢在 `AppleACPIPCI` / `IOPCIConfigurator` 启动前自动扫描任意 PCIe 插槽上的独立 Maple Ridge（`8086:1136`/`1133`）与 Titan Ridge（`8086:15ea`/`15e7`）上游交换桥，并向 `IODeviceTree` 自动注入 `PCI-Thunderbolt = 1` 及内部 xHCI 桥的 `PCIHotplugCapable = 0`。台式机雷电扩展卡和板载 Maple Ridge / Titan Ridge **均无需编写雷电 SSDT**（Maple Ridge 请禁用伪装 Titan Ridge `0x15eb` 的旧 SSDT；原生 Titan Ridge `0x15eb`/`0x15e8` 靠 `IOProbeScore = 1000` 自动抢赢 `AppleThunderboltNHI`，若因其他雷电设备或 SMBIOS 导致 `IOThunderboltFamily.kext` 仍被加载，请在 OpenCore `Kernel → Block` 中屏蔽）；若原厂 BIOS 或既有 SSDT 已配置 `PCI-Thunderbolt`，或板载控制器已在 BIOS ACPI 中完整建模内部交换桥子树（如 `PXSX@0 -> TBDU@20000 -> XHCI@0`），驱动会自动检测并跳过，避免触发 `IOPCIConfigurator` 重排同根桥大 BAR 独显。
- **Titan Ridge 4C — *Up to 40 Gb/s* 属能力值**：Host Router 上报了完整的 2 × 20 Gb/s 能力（`Speed = 0x0c` / `Width = 0x03`），因此无论实测结果如何，系统信息都会这样显示；本卡双机 `bridge0` 实测吞吐见上表。
- **独立 Alpine Ridge C（Intel NUC8）雷电 3 ICM**：建议 BIOS 中关闭「Thunderbolt BIOS Assist Mode」并将安全级别设为 `No Security` / `Legacy`。NUC8 板载控制器未插线时默认被 power gate，且强加电后仍处于 cloaked（`0xFFFFFFFF`）状态，需通过 [NUC8 ACPI 补丁](Models/NUC8/README_CN.md) 执行 `TBFP` + OEM `OSUP` 握手（已以 `_OSI("Darwin")` 守卫，不影响 Windows），S0 期间强制上电常驻（空闲功耗约增加 1–2 W，Alpine Ridge 无 AR 专属 RTD3 路径）。Alpine Ridge 依赖 `IOProbeScore = 1000` 抢赢苹果原生 `AppleThunderboltNHI`；如果机器因其他雷电设备或 SMBIOS 已加载 `IOThunderboltFamily.kext`，仍需在 OpenCore `Kernel → Block` 中屏蔽以避免类名冲突。链路上限 `20 Gb/s`（双通道 10 Gb/s/lane），驱动会自动清理 Alpine Ridge PCIe 子树的 `IOPCIEjectable` 属性以消除「推出 USB 控制器」菜单。
- **Tiger Lake ICM 首次建链空闲延迟**：11 代 Tiger Lake（ICM 固件模式）开机后首次连接雷雳网络，空闲单包 `ping` 约 `5.5 ms`（0% 丢包，有并发流量时约 `0.4 ms` / 满速 `18.3 Gbps`）；物理拔插一次雷电线后空闲延迟稳定在 `~0.5 ms`。12 代及以上 SW CM 平台无此现象。
- **NullMoth NVIDIA 驱动兼容**：若独显使用 NullMoth 且与雷电口同属 `PC00`，热插拔或唤醒触发 `IOPCIFamily` 重配置桥时可能导致显卡 CE 超时挂死，上游跟踪见 [nullmoth/nvidia-macos-driver#769](https://github.com/nullmoth/nvidia-macos-driver/issues/769)。
- **菜单栏 ExpressCard 图标**：在 NUC8 以外的平台上，外置 NVMe 走原生热插拔 PCIe 根端口，macOS 自动显示安全弹出图标属正常现象；按住 `⌘` 拖出菜单栏即可隐藏。

## 反馈问题

提交 [GitHub Issue](https://github.com/yuanshuai2017/OpenUSB4/issues) 时请附上 CPU / 主板型号、macOS 版本、外接设备，以及以下两条命令的输出：

```sh
ioreg -l -w0 -c OpenUSB4 | grep -E "Stage|Probe"
system_profiler SPThunderboltDataType
```

## 编译

需要安装 Xcode Command Line Tools（含 `Kernel.framework`）。默认 `MACOS_MIN=15.5`（兼容 macOS 15 Sequoia 与 macOS 26 Tahoe，也可按需执行 `make MACOS_MIN=26.5`）。

```sh
make clean && make
```

产物位于 `build/OpenUSB4.kext`。如需扩展新的 Intel 集成控制器，只需在 `Info.plist`（`IOPCIMatch`）和 [USB4Regs.hpp](USB4Regs.hpp) 的 `kUSB4PlatformTable` 中各加一条记录。

## 致谢

- [@jzrodriguez98](https://github.com/jzrodriguez98)（`jlrycm`）— 独立 Intel Maple Ridge（`8086:1137`）MSI Z590 实机适配、Depth 1/2 只读探测与 ICM 事件修复、USB4 DROM 与 DP-in 验证
- [@hongyizhuangyuan](https://github.com/hongyizhuangyuan) — HP ZBook Fury 16 G9（Alder Lake-HX + 板载 Maple Ridge `8086:1137`）无 SSDT 全功能及 4 次合盖睡眠唤醒实机验收（Issue #6）
- [@FakeSMC](https://github.com/FakeSMC) — MSI MEG Z690I UNIFY（板载 Maple Ridge `8086:1137`）+ TB3 扩展坞热插拔与 `bridge0` 实机验证（Issue #6）
- [@qqaoshi888](https://github.com/qqaoshi888) — Tiger Lake 固件 ICM 适配、参照 Linux 移植的 ThunderboltIP 雷雳网络实现及双机 `18.3 Gbps` `bridge0` 实机联调（PR #4）；Intel NUC8 独立 Alpine Ridge C（`8086:15d9`/`15d2`）雷电 3 ICM 适配、ACPI 补丁与 `16.2 / 19.1 Gbps` `bridge0` 实机验证（PR #7）
- [@daliansky](https://github.com/daliansky) — Arrow Lake-S（Z890）实机适配、macOS 15 prelink `-fno-use-cxa-atexit` 修复、TX IRQ 清理及下游热插拔 `NOTIFY_ACK` 防风暴修复（PR #2）
- [@bmwisbmw](https://github.com/bmwisbmw) — 12 代 Alder Lake（`8086:463e`）实机验证与 NullMoth 兼容性排查（Issue #1）
- [@yimaochem](https://github.com/yimaochem) — 11 代 Tiger Lake-H（`8086:9a1f`）ICM 与原生 `bridge0` 实机验证（Issue #5）
- Linux `drivers/thunderbolt` 与 `thunderbolt-net` — 协议与硬件寄存器行为参考

## 许可证

BSD 3-Clause，详见 [LICENSE](LICENSE)。
