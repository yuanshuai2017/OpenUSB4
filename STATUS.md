# 雷电 4 / USB4 线进度状态（H3C MegaBook 14）

> **最后更新**：2026-12-26  
> **适用基线**：macOS 26.7.3 Tahoe（`Darwin 25.6.0`），OpenCore 1.0.8，SMBIOS `MacBookPro16,2`  
> **说明**：本文件供总仓 `H3C-MegaBook-Hackintosh` 按 `SYNC_GUIDE.md` 读取汇总，本模块未直接修改或推送总仓，也未触碰任何 macOS 系统目录 / AuxKC。
>
> **v0.9.0（合入社区 PR #4，已完成 Lunar Lake 单机全链路与 Tiger Lake ↔ M4 Mac mini 双机雷雳网桥实机验收）**：基于社区 PR #4（`@qqaoshi888`：Tiger Lake ICM 与 ThunderboltIP 移植）重构并彻底隔离 SW CM 与 ICM 路径，修复了 Lunar Lake `REG_FW_STS` 误进 ICM、`cmuv` 降级、TX0 虚假中断、唤醒 RX0 提前解屏蔽导致 `enumerateHostRouter()` 超时等回归问题；补齐了面向 Intel 11 代～Panther Lake 的 **SW CM XDomain 协议发现 + 双向 DMA Hop 隧道**，并通过 `AppleThunderboltIPPort` 抽象父类 + `IOBuiltin`/`IOLocation` 实现 macOS 原生 **「雷雳 1 (`en6`)」与「雷雳网桥 (`bridge0`)」全自动注册**。
> - **Tiger Lake ↔ M4 Mac mini 双机实机联调通过（感谢 `@qqaoshi888` 提供真机远程联调）**：修复 `bridge0` 下 `if_tso_v4_mtu` 默认归零导致 TSO 退化的问题，恢复 64 KB IPv4 TSO 与校验和卸载，实测 **`18.3 Gbps`** 满速且零 RX 错误；开启 Linux 主线标准的 **`TBNET_E2E` 端到端硬件流控**并对齐 Ring 1 启动顺序与 `ifconfig down/up` 断开重连，将冷启动首次建链从 `1005 ms` 卡顿 + 25% 丢包彻底治到 **`5.5 ms`（0% 丢包）**，并发流量下 **`0.4 ms`**、热插拔后 **`0.5 ms`**（新增 `-openusb4_nonet` 与 `-openusb4_noe2e` 应急开关）。
> - **H3C MegaBook 14（Lunar Lake）本机实机验收通过**：原生 `Thunderbolt Bridge (bridge0)` 自动生成、睡眠 `139 s` 达成 `SLP_S0` 驻留 **`136.53 s`（`98.2%`）**、唤醒后 `Stage2_HostRouter_Status = "ok"`、`Stage5_Sleep_PMCSR = 0x000b` → `Stage5_Wake_PMCSR = 0x0008`、双口热插拔/换口与 `Stage5_TRP_LtrReset_P01/03` 全部 `ok`。
>
> **v0.8.0 演进说明（`main` 稳定基线，已实机全链路验收通过）**：合入 PR #2（`@daliansky`：Z890 Arrow Lake-S、`-fno-use-cxa-atexit`、TX IRQ 清理、下游热插拔 `NOTIFY_ACK` 防风暴），重构为统一 Intel 11 代～Panther Lake 平台映射表，并将驱动由 `LNLUSB4.kext` 正式更名为通用项目 **`OpenUSB4.kext`**（Bundle ID：`io.github.yuanshuai2017.OpenUSB4`，保留 `-openusb4_off` 与旧版 `-lnlusb4_off` 应急开关）。实机回归验证全部通过：双口热插拔/换口、`P01/P03` 拔空 LTR 复位后 S0ix `SLP_S0` 驻留 `405.3 s`（累计 8 次睡眠 `8,787 s`）、插盘重启免拔插自动建立 `40 Gbps` 双通道绑定 PCIe 隧道、稳态 `Stage2_IRQ_Count = 2` 零虚假中断。

---

## 1. 当前状态与已完成功能

- **整体状态**：✅ **原生 USB4 / 雷电 4 双口 40 Gbps PCIe 隧道（实测裸盘读 `1802.3 MB/s`）+ 热插拔/换口 + 冷启动/重启免拔插 + 纯 MSI 事件驱动低功耗模式 + 全场景 S0ix 深度低功耗（冷启与热拔出后均达 `SLP_S0 98%–99.9%`）睡眠/唤醒 + macOS「系统信息 → 雷雳/USB4」原生显示 + 原生「雷雳网桥 (`bridge0`)」64 KB TSO + `TBNET_E2E` 硬件流控（Tiger Lake ↔ M4 双机实测 `18.3 Gbps` 满速零错误）+ Intel 11 代～Panther Lake 统一多平台映射表全部实机验收通过**（`v0.9.0` 已合入 `main`，源码产物 SHA-256 前 12 位：`cf181072fe94`）
- **硬件对象**：
  - Intel Lunar Lake-M 集成 Thunderbolt 4 / USB4 Native Host Interface（NHI）：`TDM0@D,2`（PCI `8086:a833`，Class `0c0340`，Host Router `8087:a000`，USB4 v2 `ver=0x20`，13 端口）
  - 两个全功能 Type-C 雷电 4 接口：
    - **Port 1（插孔 1）**：Lane 0/1（Host Port 1/2）↔ `PCIE_DOWN`（Host Port 8）↔ PCIe Root Port `TRP0@7`（`8086:a84e`）
    - **Port 2（插孔 2）**：Lane 0/1（Host Port 3/4）↔ `PCIE_DOWN`（Host Port 9）↔ PCIe Root Port `TRP1@7,1`（`8086:a84f`）
  - 实机测试外设：麦沃（MAIWO）`ASM2464PD` USB4 硬盘盒（`174c:2463`，USB4 v2 `ver=0x20`）+ SK hynix 128 GB M.2 NVMe SSD（`1c5c:1327`，`HFB1M8MQ331C0MR`）

### ✅ 核心成果（从零编写原生内核驱动 `LNLUSB4.kext`）

1. **Stage 1–2：Lunar Lake NHI 软件连接管理器（SW CM）接管（`v0.1.0` → `v0.3.2`）**
   - 完整实现并验证 Lunar Lake-M 无固件 ICM 模式下的原生软件接管时序（**无需修改 `SSDT-XOSI.aml` 或 DSDT**）：
     1. 评估 `TDM0._PS0` 唤醒 NHI；
     2. 评估 Platform-Wide `\_SB._OSC`（`0811B06E-4A27-44F9-8D60-3CBBC22E7B48`，`Query=1 → Query=0`，`BIT(1)|BIT(2)|BIT(18)`）；
     3. 评估 USB4 `\_SB._OSC`（`23A0D13A-26AB-486C-9C5F-0FFA525A575A`，`Query=1 → Query=0`，`ctrl=0x0f`），获得 BIOS 完整 USB3 + DP + PCIe + XDomain 原生控制权；
     4. 等待 PMC/IOM 固件移交（`100 ms`）→ 置位 `ForcePower`（`VS_CAP_22 |= BIT(1) | (0x22 << 24)`）→ 配置 `LTR`（`VS_CAP_15`）；
     5. 初始化 Control Ring 0（32-bit 对齐 MMIO doorbell、`RX_OPT4 = 0xffffffff`、`TX/RX_OPT0 = ENABLE | RAW`、`SOF=0 / EOF=PDF`、CRC-32C 校验与 MSI 中断 + 热插拔事件 ACK）。

2. **Stage 3–4：40 Gbps 双通道绑定 + 双向 PCIe 隧道 + 双口热插拔（`v0.4.0` → `v0.5.0`）**
   - 自动解锁 Host 下行 Lane 0（清除 `ADP_CS_4_LCK`），完成下游 Router 配置（`ROUTER_CS_1..4`、`PTO|UTO|CV`、等待 `RR`/`CR`）；
   - 自动启用 **Dual-Lane Bonding（40 Gbps，Gen3 20 Gbps × 2）**；
   - 编程 4 条 `HopID = 8` 双向 PCIe 转发路径（`cred = 32/32`）并按规范顺序启用 `PCIE_UP` → `PCIE_DOWN`；
   - **修复双口切换 `IOPCIFamily` 总线号残留冲突（`v0.5.0`）**：实现 `discoverTRPBridges()` + `shrinkEmptyTRPSubordinate()`，在激活新端口 PCIe 隧道前自动收缩空置兄弟 TRP 的陈旧硬件 `Subordinate Bus` 寄存器，彻底解决拔掉 Port 1 再插 Port 2 时无反应的问题；
   - **实机验证**：Port 1（`TRP0`）与 Port 2（`TRP1`）均原生识别 `IONVMeController`（`PCI-Express`、`Link Width: x4`、`Link Speed: 8.0 GT/s`，TRIM 与 S.M.A.R.T. 正常），热插拔/反复换口均稳定；实测多队列只读裸盘压测（`256 KiB` 块）：`QD=1` **`740.4 MB/s`**、`QD=4` **`1730.6 MB/s`**、`QD=8` **`1789.4 MB/s`**、**`QD=16` `1802.3 MB/s`**（已跑满所装 128 GB SK hynix OEM 盘极限，远超 USB 3.2 10 Gbps 上限）。

3. **Stage 5：S0ix 睡眠/唤醒生命周期与深度低功耗全链路修复（`v0.5.0` → `v0.7.2`，已实机验收通过）**
   - 接入 `PMinit()` / `joinPMtree()` / `registerPowerDriver()` / `setPowerState()`，并在 `start()` 调用 `enablePCIPowerManagement(kPCIPMCSPowerStateD3)`（动态查找 PCI PM Capability 偏移），休眠前有序拆除 PCIe 隧道、执行 USB4 `DPR` 复位、停用 Control Ring 0、释放 `ForcePower`、将 `00:0d.2` 置入 `D3hot`（`PMCSR[1:0] = 3`）并对称调用 `TDM0._PS3`（通知 IOM）；唤醒后恢复 `D0` → `MSE/BME` → `TDM0._PS0`（兼容 D3cold 二次校验）→ `_OSC` → `ForcePower` → `LTR` → 重建控制环与外设枚举。
   - **热拔出后 `TRP0/TRP1` 残留 LTR 阻塞 S0ix 根治（`v0.7.2`）**：
     - 定位到热拔出后 `IOPCIFamily` 清零 `TRP0/TRP1 (00:07.0 / 00:07.1)` 的 `DevCtl2.LTR_EN` 且睡眠时保持 `D0`，导致 Intel BIOS 预置 `LTROVR (0x400) = 0x88c888c8`（`204.8 µs`）在 PMC `0x1ba8` / `0x1c28` 永久锁死、`SLP_S0` 跌回 `0%`；
     - 新增 `ensureTRPLtrEnabled()`（开机/唤醒自动恢复 `TRP0/1` `DevCtl2.LTR_EN = 1`）与 `resetEmptyTRPLtr()`（热拔出拆隧道及睡前 `ltrDirty` 兜底时，待链路 `DLLLA == 0` 且子设备卸载完毕后，脉冲翻转 `DevCtl2.LTR_EN` `1 → 0 → 1` 并对空置 `TRP` 执行无损 `D0 → D3hot (10 ms) → D0 (10 ms)`，同时完整保护 `CMD`/`BUS`/`LinkCtl`/`SlotCtl`/`DevCtl2`，将 PMC `0x1ba8` 清零）。
   - **实机 `S0ixStandby` 验收（`v0.7.1` → `v0.7.2`）**：
     - 冷启首睡：`00:0d.2 (TDM0, 8086:a833)` 进入 `D3`（`Stage5_Sleep_PMCSR = "0x000b"`、`Stage5_TDM0_PS3 = "ok"`），**`SLP_S0` 驻留 `99.7%`–`99.9%`**（`1,157.59 s / 1,161 s`、`755.09 s / 755.7 s`）；
     - **双口（Port 1 + Port 2）热插拔 + 换口 + 全部热拔出后再睡（`v0.7.2`）**：`Stage5_TRP_LtrReset_P01/03` 均成功执行 `ctl2=0x0000->0x0400 pm=0x0000->0x0003->0x0000 rst=0x0`，热拔出后实测 **`SLP_S0` 驻留从 `v0.7.1` 的 `0 ticks (0%)` 彻底恢复为 `119.88 s / 123 s`（`97.5%`，有效 halt 窗口约 `99.5%`）**；
     - 唤醒后 `00:0d.2` 恢复 `D0`（`Stage5_Wake_PMCSR = "0x0008"`），双口 `TRP0/1` 保持 `LTR_EN = 0x0400`，醒后热插拔 `ASM2464PD` 硬盘盒经纯 MSI 秒建 `40 Gbps` 双通道绑定 PCIe 隧道（`bonded=1 cred=32/32`），原生挂载 NVMe 与 `SPThunderboltDataType` 正常显示。
   - 实机排查确认休眠偶发 panic 为既有 `VoodooUSBPTP`（`hookedDidTerminate`）问题，与 `LNLUSB4` 无关。

4. **Stage 6：原生 macOS「系统信息 → 雷雳/USB4」显示与冷启动/重启免拔插（`v0.6.0` → `v0.6.4`）**
   - 逆向分析 macOS 26 `SPThunderboltReporter` 并确认本机未加载 `IOThunderboltFamily`（零类名冲突），在不触发任何系统雷电驱动加载的前提下（仅 `IOThunderboltController` 与 `Depth=0` 的 `IOThunderboltSwitchUSB4` 调用 `registerService()`，其余子节点仅挂载于 `gIOServicePlane`），发布原生 IORegistry 节点树：
     - `IOThunderboltController`（`Generation`、`Domain UUID`）
     - `IOThunderboltLocalNode`（提供 `Domain UUID`）
     - `IOThunderboltSwitchUSB4 : IOThunderboltSwitchOS : IOThunderboltSwitch`（`Thunderbolt Version = 0x20`，显示为原生 **雷雳/USB4 总线** 与 **USB4** 模式，读取硬件 `ROUTER_CS_7..8` 64-bit `UID`）
     - `IOThunderboltPort`（按插孔实时反映连接状态与协商速率 `40 Gb/s`，热插拔动态增删下游设备节点）
   - **冷启动 / 重启免拔插全链路修复（`v0.6.3` → `v0.6.4`，已实机验收通过）**：
     - 实现 USB4 §6.9 下行端口复位 `usb4PortReset()`（操作 USB4 Port Cap `0x06` 的 `PORT_CS_19.DPR` 与 `PORT_CS_19.PC`，并清除 `LANE_ADP_CS_1.LD`）：在休眠/关机拆除隧道时主动通知下游路由器断开，开机 `1.5 s` 轮询检测到 `CLd` 锁死端口时执行一次性 `DPR` 脉冲唤醒；
     - 同步解锁 Lane 0/1、修复控制通道 `kUSB4PkgError` 路由匹配，并支持无缝接管 BIOS 预启动已挂载的 PCIe 隧道（避免弹窗「磁盘未正确推出」）；
     - **实机插盘重启验证（`v0.6.4`）**：开机不拔插，Port 2（`P03`）自动经 `Stage4_BootDPR_P03` 唤醒 → 枚举下游路由器（`VID=0x174c DID=0x2463 UID=0x174C3A0E6BC007C0`）→ 建立 40 Gbps 双通道绑定 PCIe 隧道（`bonded=1 cred=32/32`）→ `IONVMeController`（`x4 8.0 GT/s`）与 `SPThunderboltDataType` 原生显示（`ASM2464PD USB4 NVMe Enclosure`、`Mode: USB4`、`Up to 40 Gb/s`）全部一次到位，且 `IntelXe` 核显完全不受影响。

5. **Stage 7：纯 MSI 事件驱动与功耗优化（`v0.7.0`，已实机验收通过）**
   - 新增硬件级 RX0 中断屏蔽 helper `setRx0InterruptMask()`（同步 `cfgRead`/`cfgWrite` 前直接屏蔽 `NHI_REG_RING_INTERRUPT_BASE` 对应位，结束后执行「drain → 清 `NOTIFY` → 开硬件中断 → 二次 drain」无竞争恢复），彻底消除同步配置读写产生的虚假 MSI；
   - 取消常驻 2 秒轮询，升级为两阶段自适应状态机：启动/唤醒初期（`boot_settle`）快速完成 `DPR` 恢复与建链，稳态后自动切换为纯 MSI 事件驱动（空闲 `event_driven_idle` 每 60 s 纯内存 `drainRxRing()`、零 DMA/零 MMIO；有设备 `event_driven_active` 每 30 s 无中断健康兜底）；
   - 将单端口待探测变量升级为多端口位图 `fPendingProbeMask`，拔出同时监听 Lane 0/1，并支持 `TRAINING` 链路自动重试（`300 ms × 6`）；
   - **实机验证（`v0.7.0`）**：插盘重启至 Port 1（`TRP0`）自动唤醒建链（`bonded=1 cred=32/32`）并正常上报 `SPThunderboltDataType`；运行 2 分钟（`Stage5_WatchdogTicks = 4`）后 `Stage5_PowerMode = "event_driven_active"`，全机累计 `Stage2_IRQ_Count` 仅 **2 次**（对比 `v0.6.4` 每 2 秒 +1 次），稳态零虚假中断。

### ⚠️ 已知现象 / 后续可选扩展

- **菜单栏 `ExpressCard` 图标（正常现象）**：因外置 NVMe 走原生热插拔 PCIe 根端口（`TRP0/TRP1`），macOS `SystemUIServer` 会自动显示原生 `ExpressCard.menu` 安全弹出图标；不需要时按住 `⌘` 拖出菜单栏即可隐藏；
- **日常功能均已就绪**：原生 USB4 链路管理 + 40 Gbps 双通道绑定 + 双向 PCIe 隧道 + 双口热插拔/换口 + 冷启动/重启免拔插 + 纯 MSI 低功耗事件驱动 + 睡眠唤醒 + 系统信息原生展示；
- **后续按需可扩展项（非阻塞）**：
  - **社区多平台通用化**：内置 Intel 11 代～Arrow Lake 集成 NHI/TRP ID 映射表与 Release 打包；
  - **协议扩展**：USB4 内部 DisplayPort 隧道（本机 Type-C DP Alt Mode 走独立物理通道不受影响）、USB4 XDomain（雷电网络）及多级菊花链（`Depth >= 2`）；
  - **多设备兼容**：外接雷电扩展坞 / PCIe eGPU / USB4 Hub 时再补充多协议与多级拓扑测试。

---

## 2. 本次涉及的 EFI 改动概述

- **新增/更新驱动**：`/Volumes/OC/EFI/OC/Kexts/OpenUSB4.kext`（Bundle ID：`io.github.yuanshuai2017.OpenUSB4`，版本 `0.9.0`；当前本机 EFI 运行 `v0.9.0-beta` `85591ad76636`，最新 `v0.9.0` 正式编译产物位于 `build/OpenUSB4.kext` SHA-256 前 12 位 `cf181072fe94`；`v0.8.0` 稳定版备份于 `OpenUSB4.kext.bak.v0.8.0`）。
- **`EFI/OC/config.plist`**：
  - `Kernel -> Add`：已启用 `OpenUSB4.kext`（无外部第三方 kext 依赖，仅依赖系统 `IOACPIFamily`、`IOPCIFamily`、`IONetworkingFamily` 及 KPI）；
  - 其余 `ACPI`（含 `SSDT-XOSI.aml`）、`DeviceProperties`、`NVRAM -> boot-args` **均未改动**；
  - 升级前 `config.plist` 备份位于 `/Volumes/OC/EFI/OC/config.plist.bak.before_openusb4`（同步总仓时按 `SYNC_GUIDE.md` 排除 `*.bak*`）。
- **紧急关闭开关**：驱动 `probe()` 内置 `-openusb4_off`（并向下兼容旧参数 `-lnlusb4_off`），另内置 `-openusb4_nonet`（关闭雷雳网桥 / ThunderboltIP 虚拟网卡）与 `-openusb4_noe2e`（关闭 ThunderboltIP RX 硬件端到端流控）。
- **系统盘零侵入**：全程通过 OpenCore EFI 注入，未执行 `kmutil load`，未修改系统盘或 AuxKC。

---

## 3. 需同步进总仓的源码 / 文档 / 产物路径

- **本线状态文件**：`/Users/yuanshuai/Desktop/thunderbolt/STATUS.md`
- **自研驱动源码与构建配置**（可整体归档至总仓 `kexts-and-tools/` 或独立仓库）：
  - `/Users/yuanshuai/Desktop/thunderbolt/USB4Regs.hpp`
  - `/Users/yuanshuai/Desktop/thunderbolt/TBReportNodes.hpp`
  - `/Users/yuanshuai/Desktop/thunderbolt/TBReportNodes.cpp`
  - `/Users/yuanshuai/Desktop/thunderbolt/OpenUSB4.hpp`
  - `/Users/yuanshuai/Desktop/thunderbolt/OpenUSB4.cpp`
  - `/Users/yuanshuai/Desktop/thunderbolt/XDomain.cpp`
  - `/Users/yuanshuai/Desktop/thunderbolt/TBNetwork.hpp`
  - `/Users/yuanshuai/Desktop/thunderbolt/TBNetwork.cpp`
  - `/Users/yuanshuai/Desktop/thunderbolt/OpenUSB4_info.c`
  - `/Users/yuanshuai/Desktop/thunderbolt/Info.plist`
  - `/Users/yuanshuai/Desktop/thunderbolt/Makefile`
- **编译产物**：`/Users/yuanshuai/Desktop/thunderbolt/build/OpenUSB4.kext`（`v0.9.0` 正式构建，SHA-256 `cf181072fe94`）
