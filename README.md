<h1 align="center">OpenUSB4</h1>

<p align="center"><b>Native macOS Thunderbolt 3 / 4 / USB4 driver for Intel integrated &amp; discrete Maple Ridge / Alpine Ridge C / Titan Ridge controllers</b><br>macOS 15 Sequoia &amp; 26 Tahoe · 40 Gb/s PCIe · Native Thunderbolt Bridge · S0ix · Intel 11th Gen to Core Ultra + JHL8540/JHL8340 + JHL6340/JHL6540 + JHL7540/JHL7340</p>

<p align="center"><a href="https://github.com/yuanshuai2017/OpenUSB4/releases/latest"><img src="https://img.shields.io/github/v/release/yuanshuai2017/OpenUSB4?label=release"></a> <img src="https://img.shields.io/badge/macOS-15%20%26%2026-blue"> <img src="https://img.shields.io/badge/arch-x86__64-lightgrey"> <img src="https://img.shields.io/badge/license-BSD--3--Clause-green"></p>

<p align="center"><a href="README_CN.md">简体中文</a></p>

If it works for you, a ⭐ on [GitHub](https://github.com/yuanshuai2017/OpenUSB4) helps other Intel users find it.

---

OpenUSB4 is a native macOS Software Connection Manager (SW CM) and Firmware ICM kernel driver for Intel integrated Thunderbolt 4 / USB4 controllers and discrete Intel Maple Ridge (`JHL8540` / `JHL8340`), Alpine Ridge C (`JHL6340` / `JHL6540`) &amp; Titan Ridge 4C (`JHL7540`) controllers. On integrated platforms and discrete Maple Ridge / Titan Ridge no DSDT or `SSDT-XOSI` edits are required — it negotiates ACPI `_PS0`/`_OSC`, establishes 40 Gb/s dual-lane PCIe tunnels, publishes native System Information topology (including read-only USB4 DROM vendor/model details), and registers macOS's built-in Thunderbolt Bridge (`bridge0`).

**Intel NUC8 (Alpine Ridge C TB3 ICM)**: the onboard controller is power-gated when no cable is attached, so it needs a small set of OpenCore ACPI patches to force power and run the OEM `OSUP` handshake before PCI enumeration. See [Models/NUC8/README.md](Models/NUC8/README.md) (English) / [Models/NUC8/README_CN.md](Models/NUC8/README_CN.md) (中文) for the complete, verified setup.

## What works

| Feature | Scope | Status |
| --- | --- | --- |
| 40 Gb/s Dual-Lane Bonding & PCIe tunneling (NVMe, docks, etc.) | SW CM (12th Gen – Core Ultra) | ✅ Works |
| Hot-plug, dual-port swap & cold-boot / reboot without replugging | SW CM | ✅ Works |
| Native **System Information → Thunderbolt/USB4** (`SPThunderboltDataType`, USB4 DROM real vendor/model/rev & Depth 1–2 ICM reporting) | SW CM & ICM (incl. Maple Ridge, Alpine Ridge C & Titan Ridge 4C) | ✅ Works |
| Pure MSI event-driven mode & S0ix sleep / wake (`D3hot` + `TDM0._PS3` + TRP LTR reset) | Lunar Lake / SW CM | ✅ Works |
| Discrete **Maple Ridge** firmware ICM coexistence, hot-plug reporting, Sleep/Wake & `bridge0` | Maple Ridge (`1137`/`1134`) | ✅ Works |
| Discrete **Alpine Ridge C** TB3 ICM cold boot, hot-plug, sleep/wake, Type-C drive/dock/DP & `bridge0` (`0.5 ms`, `16.2 / 19.1 Gbps`) | Intel NUC8 Alpine Ridge C (`15d9`/`15d2`, with [ACPI patches](Models/NUC8/README.md)) | ✅ Works |
| Native **Thunderbolt Bridge (`bridge0`)** with 64 KB IPv4 TSO & `TBNET_E2E` | Tiger Lake, Maple Ridge, Alpine Ridge C & Titan Ridge 4C ICM | ✅ Works |
| Native **Thunderbolt Bridge (`bridge0`)** via SW CM XDomain + DMA Hop | SW CM (12th Gen – Core Ultra) | 🧪 Experimental — single-host `bridge0` verified; dual-host link testing welcomed |
| USB4 internal DisplayPort tunneling (note: Type-C DP Alt Mode & Maple Ridge firmware DP-in work independently) | SW CM | ⏳ Not yet |
| Multi-hop daisy chains (`Depth >= 2`) | SW CM (Maple Ridge ICM read-only Depth-2 reporting works) | ⏳ Not yet |

**40 Gb/s link · 1802 MB/s NVMe read · 18.3 Gbps Thunderbolt Bridge · 99.7% S0ix `SLP_S0`**

Measured on an H3C MegaBook 14 (Lunar Lake Core Ultra 5 228V, macOS 26.7.3, `ASM2464PD` + 128 GB OEM SK hynix SSD, `S0ixStandby`) and Tiger Lake ICM (`9a1b`/`9a1d`, macOS 15.8.2) connected directly to an M4 Mac mini over `bridge0`.

<p align="center">
  <img width="820" alt="System Information Thunderbolt/USB4" src="https://github.com/user-attachments/assets/d7ca8cf9-f2ee-4108-bafa-255f9c9306ad" />
  <br>
  <img width="517" alt="PCIe NVMe 8.0 GT/s x4" src="https://github.com/user-attachments/assets/9d1fddd7-812f-4eca-bfff-21cde795149a" />
</p>

## Supported controllers

| Generation | NHI PCI IDs (`8086:xxxx`) | Paired TRP IDs | Status |
| --- | --- | --- | --- |
| **Lunar Lake-M** (Core Ultra 200V) | `a833`, `a834` | `a84e`, `a84f`, `a860`, `a837` | ✅ Verified (`a833`, macOS 26.7.3) |
| **Arrow Lake-S/H & Meteor Lake-P/H** | `7ec2`, `7ec3` | `7ec4`, `7ec5`, `7ec6`, `7ec7` | ✅ Verified (`7ec2`, Z890 / B860G, 265K / 270K Plus, macOS 15 & 26) |
| **Alder Lake** (12th Gen) | `463e`, `466d` | `466e`, `463f`, `462f`, `461f` | ✅ Verified (`463e`, Y9000X / ROG M16 2022, macOS 26) |
| **Tiger Lake** (11th Gen UP3/UP4/H) | `9a1b`, `9a1d`, `9a1f`, `9a21` | `9a23`–`9a29`, `9a2b`–`9a31` | ✅ Verified (`9a1b`/`9a1d` PR #4; `9a1f` Issue #5; MateBook E / X1C9 / Precision 7560) |
| **Maple Ridge 4C** (Discrete JHL8540) | `1137` | Firmware ICM (`1136` bridge) | ✅ Verified (ZBook Fury 16 G9 / MSI Z590 / MEG Z690I, macOS 15 & 26, Issue #6) |
| **Maple Ridge 2C** (Discrete JHL8340) | `1134` | Firmware ICM (`1133` bridge) | 🧪 Built-in (awaiting test) |
| **Alpine Ridge C** (Discrete JHL6340 2C / JHL6540 4C, TB3 ICM) | `15d9`, `15d2` | Firmware ICM (`15da`, `15d3` bridges) | ✅ Verified (`15d9`, Intel NUC8i5BEK, macOS 15.8.2, ICM + `bridge0` `16.2 / 19.1 Gbps`, PR #7 — [NUC8 setup guide](Models/NUC8/README.md)) |
| **Titan Ridge 4C** (Discrete JHL7540, TB3 ICM, e.g. ASUS ThunderboltEX 3-TR) | `15eb` | Firmware ICM (`15ea` bridges; `15ec` xHCI) | 🧪 Bring-up verified (ASUS ROG Z490, macOS 26.7.6, ICM + System Info + dual-host `bridge0`; peripherals recognized, throughput / DP / wake pending) |
| **Titan Ridge 2C** (Discrete JHL7340, TB3 ICM) | `15e8` | Firmware ICM (`15e7` bridge) | 🧪 Built-in (awaiting test) |
| **Meteor Lake-M** | `7eb2` | `7eb4`, `7eb5` | 🧪 Built-in (awaiting test) |
| **Raptor Lake** (13th/14th Gen) | `a73e`, `a76d` | `a76e`, `a73f`, `a72f`, `a71f` | 🧪 Built-in (awaiting test) |
| **Panther Lake-M/P** (Core Ultra Series 3) | `e333`, `e334`, `e433`, `e434` | `e34e`/`e34f`/`e360`/`e337`, `e44e`/`e44f`/`e460`/`e437` | 🧪 Built-in (awaiting test) |

<details>
<summary><b>Community-verified machines (click to expand)</b></summary>

#### Full peripheral / bridge / sleep-wake verified
| Machine / Motherboard | CPU / Controller | macOS | Verified Scope |
| --- | --- | --- | --- |
| H3C MegaBook 14 | Core Ultra 5 228V (Lunar Lake `a833`) | 26.7.3 | 40 Gb/s NVMe (`1802 MB/s`), hot-plug/swap, cold-boot, S0ix `98–99.9%`, System Info, `bridge0` |
| ASUS TUF GAMING Z890-PLUS WIFI | Core Ultra 7 265K (Arrow Lake-S `7ec2`) | 15.8.1 | 40 Gb/s TB3 dock (`8086:15ef` XHCI + 2.5G LAN), System Info (PR #2) |
| Lenovo Legion Y9000X 2022 | i7-12700H (Alder Lake `463e`) | 26.7.3 | 40 Gb/s `ASM2464PD` NVMe, cold-boot / reboot adoption, System Info (Issue #1) |
| Tiger Lake-UP3 laptop | 11th Gen Tiger Lake (`9a1b`/`9a1d`) | 15.8.2 | ICM + dual-host native `bridge0` (`18.3 Gbps` 64 KB TSO + `TBNET_E2E`), sleep/wake (PR #4) |
| HP ZBook Fury 16 G9 | i9-12950HX + Maple Ridge (`1137`, no SSDT) | 26.7.3 | 40 Gb/s `TBU405Pro` NVMe, dual-port hot-plug, 4× lid sleep/wake, USB4 DROM, `bridge0` (Issue #6) |
| MSI Z590-A Pro + MSI TB4 AIC | i9-10900K + Maple Ridge (`1137`) | 26.7.4 | Dual-port 40 Gb/s NVMe, USB4 DROM names/rev, DP-in 2K 144Hz, `bridge0` |
| MSI MEG Z690I UNIFY | i9-13900K + Maple Ridge (`1137`) | 15.8.3 | 40 Gb/s `TB3DOCK2DPPD` hot-plug, System Info, `bridge0` (Issue #6) |
| Intel NUC8i5BEK | i5-8259U + Alpine Ridge C (`15d9`, with NUC8 SSDT) | 15.8.2 | TB3 ICM, no-cable detection, cold boot, hot-plug, sleep/wake, Type-C drive/dock/DP, `bridge0` (`16.2 / 19.1 Gbps`, PR #7) |

#### Controller bring-up & System Info / `bridge0` verified (external peripherals not fully verified)
| Machine / Motherboard | CPU / Controller | macOS | Verified Scope |
| --- | --- | --- | --- |
| Alienware m15 R6 | i7-11800H (Tiger Lake-H `9a1f`) | 15.8.4 | ICM handshake, System Info, native `bridge0` (Issue #5) |
| ASUS ROG B860-G Strix | 15th Gen Arrow Lake-S (`7ec2`) | 26 | Dual-port 40 Gb/s bus + hardware UID in System Info (PCBeta) |
| ASUS PRIME Z890-A | Core Ultra 7 270K Plus (Arrow Lake Refresh `7ec2`) | 26.7.5 | Dual-port 40 Gb/s bus + hardware UID in System Info (PCBeta) |
| ASUS ROG Zephyrus M16 2022 | 12th Gen Alder Lake (`463e`) | 26 | Dual-port 40 Gb/s bus in System Info + native `bridge0` (PCBeta) |
| Huawei MateBook E 2022 | 11th Gen Tiger Lake | — | Dual-port 40 Gb/s bus in System Info + native `bridge0` (PCBeta) |
| Lenovo ThinkPad X1 Carbon Gen 9 | i5-1135G7 (Tiger Lake-U, dual NHI) | — | Dual Thunderbolt/USB4 buses (`Bus 0` & `Bus 1`) in System Info (PCBeta) |
| Dell Precision 7560 | 11th Gen Tiger Lake-H | — | Dual-port 40 Gb/s bus + hardware UID in System Info (PCBeta) |
| ASUS ROG Z490 + ThunderboltEX 3-TR | i9-10900K + Titan Ridge 4C JHL7540 (`15eb`) | 26.7.6 | ICM handshake, System Info topology, dual-host `bridge0` (iperf3 multi-stream aggregate ~16.6 Gbps, bidirectional); external TB peripheral recognized (TBU405Pro NVMe enclosure; an LG UltraFine 5K was enumerated in a community report on another host); NVMe throughput, DP video output & sleep/wake reconnect still pending (PR #17) |

</details>

Not supported yet: **10th Gen Ice Lake** (`8a17`/`8a0d`, excluded because Apple's native `IOThunderboltFamily.kext` already handles it) and **other legacy discrete controllers** (earlier Alpine Ridge steppings).

## Install

1. Download `OpenUSB4.kext` from [Releases](https://github.com/yuanshuai2017/OpenUSB4/releases) (or build from source).
2. Copy `OpenUSB4.kext` to `EFI/OC/Kexts/` and add it under `Kernel → Add` in `EFI/OC/config.plist` (replace `LNLUSB4.kext` if upgrading).
3. Do **not** install into `/Library/Extensions` or load via `kmutil load` / AuxKC.
4. Keep a backup EFI and verify Apple's `IOThunderboltFamily.kext` is not loaded (`kextstat | grep IOThunderbolt`) to avoid class-name conflicts with `TBReportNodes`. `IOProbeScore=1000` lets OpenUSB4 win over `AppleThunderboltNHI` on `0x15xx`.
5. **On NUC8 only**: apply the ACPI patches and OpenCore settings from [Models/NUC8/README.md](Models/NUC8/README.md) (中文版：[Models/NUC8/README_CN.md](Models/NUC8/README_CN.md)). They are not needed on Tiger Lake or newer platforms.

### Boot arguments

| Argument | Effect |
| --- | --- |
| `-openusb4_off` | Completely skips loading OpenUSB4 (emergency kill switch; legacy `-lnlusb4_off` also works). |
| `-openusb4_nonet` | Disables the Thunderbolt Bridge (`bridge0`) virtual Ethernet device while keeping USB4 PCIe tunneling. |
| `-openusb4_noe2e` | Disables NHI hardware E2E flow control (`TBNET_E2E`) on the ThunderboltIP RX ring (enabled by default). |
| `-openusb4_nobridge` | Disables the pre-`IOPCIConfigurator` automatic `PCI-Thunderbolt` DeviceTree injection for discrete Maple Ridge / Titan Ridge controllers. |
| `-openusb4_forcebridge` | Forces `OpenUSB4BridgePrep` injection even when OEM BIOS ACPI already defines a switch subtree under UPSB (for testing). |

## Known notes

- **Discrete Maple Ridge / Titan Ridge — zero Thunderbolt SSDT**: `OpenUSB4` includes a pure-IOKit pre-`IOPCIConfigurator` hook (`OpenUSB4BridgePrep`) that automatically locates discrete Maple Ridge (`8086:1136`/`1133`) and Titan Ridge (`8086:15ea`/`15e7`) upstream switches on any PCIe slot and injects `PCI-Thunderbolt = 1` (plus `PCIHotplugCapable = 0` on the internal xHCI bridge) into `IODeviceTree` before `AppleACPIPCI` starts. Desktop add-in cards and onboard Maple Ridge / Titan Ridge controllers work with **no Thunderbolt SSDT** (for Maple Ridge, disable any legacy Titan Ridge `0x15eb` spoof SSDT; for native Titan Ridge `0x15eb`/`0x15e8`, `IOProbeScore = 1000` wins over `AppleThunderboltNHI`, and if `IOThunderboltFamily.kext` still loads due to other Thunderbolt devices or SMBIOS, block it in OpenCore `Kernel → Block`). Existing BIOS/SSDT `PCI-Thunderbolt` configurations and OEM onboard controllers whose BIOS ACPI already models the internal switch subtree (e.g. `PXSX@0 -> TBDU@20000 -> XHCI@0`) are automatically detected and left untouched so `IOPCIConfigurator` does not relocate sibling root ports / large-BAR dGPUs.
- **Titan Ridge 4C — *Up to 40 Gb/s* is a capability value**: the Host Router advertises the full 2 × 20 Gb/s (`Speed = 0x0c` / `Width = 0x03`), so System Information shows it regardless of measured results; measured dual-host `bridge0` throughput is ~`16.6 Gbps` aggregate (iperf3 multi-stream, see the machine table).
- **Discrete Alpine Ridge C (Intel NUC8) TB3 ICM**: In BIOS, disable "Thunderbolt BIOS Assist Mode" and set Security Level to `No Security` / `Legacy`. On NUC8, the onboard controller is power-gated by default and stays cloaked (`0xFFFFFFFF`) until `TBFP` + OEM `OSUP` handshake runs via the [NUC8 ACPI patches](Models/NUC8/README.md) (guarded with `_OSI("Darwin")` so Windows is unaffected); force power remains asserted in S0 (~1–2 W idle) because Alpine Ridge has no AR-specific RTD3/D3 path. OpenUSB4 relies on `IOProbeScore = 1000` to win over Apple's native `AppleThunderboltNHI` on `0x15d9`/`0x15d2`; if your machine still loads `IOThunderboltFamily.kext` due to other Thunderbolt devices or SMBIOS, block it in OpenCore `Kernel → Block` to avoid class-name conflicts. Link speed is `20 Gb/s` (2 × 10 Gb/s), and the driver strips `IOPCIEjectable` across the Alpine Ridge PCIe subtree automatically so no "Eject USB controller" menu appears.
- **Tiger Lake ICM first-link idle ping**: On 11th Gen Tiger Lake (ICM firmware), the first link after boot sees ~`5.5 ms` idle ping (0% loss; drops to ~`0.4 ms` under load / `18.3 Gbps`). Replugging the cable once brings idle ping down to ~`0.5 ms`. SW CM platforms (12th Gen+) are unaffected.
- **NullMoth NVIDIA driver compatibility**: When an NVIDIA dGPU shares the `PC00` root bridge with Thunderbolt, `IOPCIFamily` bridge reconfiguration on hot-plug/wake can trigger a NullMoth CE hang ([nullmoth/nvidia-macos-driver#769](https://github.com/nullmoth/nvidia-macos-driver/issues/769)).
- **ExpressCard menu bar icon**: on platforms other than NUC8, macOS may show the native ExpressCard eject icon when a hot-pluggable PCIe NVMe is attached; hold `⌘` and drag it off the menu bar to hide it.

## Reporting a problem

Open a [GitHub Issue](https://github.com/yuanshuai2017/OpenUSB4/issues) with your CPU / motherboard, macOS version, connected device, and the output of:

```sh
ioreg -l -w0 -c OpenUSB4 | grep -E "Stage|Probe"
system_profiler SPThunderboltDataType
```

## Build

Requires Xcode Command Line Tools (macOS SDK with `Kernel.framework`). Default target is `MACOS_MIN=15.5` (works on macOS 15 Sequoia and macOS 26 Tahoe; override via `make MACOS_MIN=26.5`).

```sh
make clean && make
```

The built kext is placed at `build/OpenUSB4.kext`. To add a new Intel integrated controller, add its PCI ID to `Info.plist` (`IOPCIMatch`) and one row to `kUSB4PlatformTable` in [USB4Regs.hpp](USB4Regs.hpp).

## Credits

- [@jzrodriguez98](https://github.com/jzrodriguez98) (`jlrycm`) — Discrete Intel Maple Ridge (`8086:1137`) real-hardware bring-up on MSI Z590, Depth-1/Depth-2 read-only probing & event fixes, USB4 DROM & DP-in verification
- [@hongyizhuangyuan](https://github.com/hongyizhuangyuan) — HP ZBook Fury 16 G9 (Alder Lake-HX + onboard Maple Ridge `8086:1137`) verification including 4× Sleep/Wake & zero-SSDT testing (Issue #6)
- [@FakeSMC](https://github.com/FakeSMC) — MSI MEG Z690I UNIFY (onboard Maple Ridge `8086:1137`) + TB3 dock hot-plug & `bridge0` verification (Issue #6)
- [@qqaoshi888](https://github.com/qqaoshi888) — Tiger Lake firmware ICM support, ThunderboltIP networking ported from Linux & dual-host `18.3 Gbps` `bridge0` verification (PR #4); Intel NUC8 discrete Alpine Ridge C (`8086:15d9`/`15d2`) TB3 ICM support, ACPI patches & `16.2 / 19.1 Gbps` `bridge0` verification (PR #7)
- [@daliansky](https://github.com/daliansky) — Arrow Lake-S (Z890) verification, `-fno-use-cxa-atexit` macOS 15 prelink fix, TX IRQ cleanup, and downstream HotPlug `NOTIFY_ACK` storm fix (PR #2)
- [@bmwisbmw](https://github.com/bmwisbmw) — 12th Gen Alder Lake (`8086:463e`) verification and NullMoth compatibility investigation (Issue #1)
- [@yimaochem](https://github.com/yimaochem) — Tiger Lake-H (`8086:9a1f`) ICM & native `bridge0` verification (Issue #5)
- Linux `drivers/thunderbolt` & `thunderbolt-net` — protocol and hardware register reference

## License

BSD 3-Clause. See [LICENSE](LICENSE).
