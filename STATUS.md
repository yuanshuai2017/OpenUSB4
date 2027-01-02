# 雷电 4 / USB4 线进度状态（H3C MegaBook 14）

> **最后更新**：2027-01-02  
> **适用基线**：macOS 26.7.3 Tahoe（`Darwin 25.6.0`），OpenCore 1.0.8，SMBIOS `MacBookPro16,2`  
> **说明**：本文件供总仓 `H3C-MegaBook-Hackintosh` 按 `SYNC_GUIDE.md` 读取汇总，本模块未直接修改或推送总仓，也未触碰任何 macOS 系统目录 / AuxKC。
>
> **v0.13.0（合入社区 PR #17：独立 Intel Titan Ridge 4C/2C 雷电 3 支持 + 修复 Issue #16 板载控制器 `OpenUSB4BridgePrep` 启动卡死）**：
> - **独立 Intel Titan Ridge 雷电 3 ICM 支持（PR #17，`@Lonsho`）**：新增独立式 **Titan Ridge 4C（`JHL7540 8086:15eb` / 桥 `15ea` / xHCI `15ec`）** 与 **2C（`JHL7340 8086:15e8` / 桥 `15e7` / xHCI `15e9`）** 平台表、PCI 匹配及 `OpenUSB4BridgePrep` 免 SSDT 注入，复用 `kUSB4PlatDiscrete + kUSB4IcmOpsIcl`（TR 风格 ICM 协议）。已在 ASUS ROG Z490 + ThunderboltEX 3-TR（macOS 26.7.6）实机验证 ICM 握手、系统信息、双机 `bridge0`（iperf3 双向对称聚合 `~16.6 Gbps`）及外设识别（TBU405Pro）。
> - **修复板载 Maple Ridge / Titan Ridge 笔记本 `OpenUSB4BridgePrep` 启动卡死（Issue #16，`@zenghongfei1`）**：在 [BridgePrep.cpp](BridgePrep.cpp) 新增 `hasAcpiChild(upsb)` 检测，当 UPSB 下已存在原厂 BIOS ACPI 子树（如 ThinkBook 16p `RP25@1a0000 -> PXSX@0 -> TBDU@20000 -> XHCI@0`）时自动跳过 `PCI-Thunderbolt = 1` 注入（`skipped_acpi=1`），避免触发 `IOPCIConfigurator` 的 `kIOPCIRangeFlagMaximizeRoot` 重排同根桥大 BAR 独显（RTX 4060 / `NVRM`）；无 ACPI 子树的台式机雷电扩展卡行为不变；新增 `-openusb4_forcebridge` 排障覆盖开关。已在联想 ThinkBook 16p 2024（板载 Maple Ridge + RTX 4060，macOS 26.7.5）去掉 `-openusb4_nobridge` 实机验证一次通过。
>
> **v0.12.1（修复 Tiger Lake 集成 ICM 睡眠/唤醒严重问题 + Maple Ridge / Titan Ridge 雷电 3 热插拔与菊花链修复）**：
> - **Intel 11 代 Tiger Lake 集成 ICM 睡眠/唤醒与电源树修复**：对照 Linux `icl_nhi_suspend()`，解析 BIOS `_DSD` 的 `WAKE_SUPPORTED` 属性，在空载或 S0ix 睡眠时改发 `ICL_LC_PREPARE_FOR_RESET (0x21)` 并无条件释放 `VS_CAP_22 FORCE_POWER`（bit 1），带外设 S3 且禁用唤醒时改发 `ICL_LC_GO2SX_NO_WAKE (0x03)`（绝不发带唤醒的 `GO2SX 0x02`）；入睡进 D3hot 时显式清除 `PME_En` 并写 1 清除 `PME_Status`，且通过 `enablePCIPowerManagement(D0)` → `D3 | kPCIPMCSPMEDisableInS3` 防止 `IOPCIFamily` 重新打开 `PME_En`；保护 ICM 平台标识 `fIsIcmPlatform` 避免唤醒 `DRIVER_READY` 超时后误降级进 SW CM，唤醒路径改用短超时探测 + `pollTimer` 异步重试彻底消除 23.4s PM 线程卡死；休眠前通过 `fWorkLoop->runAction()` 同步停止定时器/中断并补齐 `fSleeping` 防护；为 `TBNetController` 实现 `registerWithPolicyMaker()` / `setPowerState()` 并修正 `OpenUSB4::start()` 中 `changePowerStateToPriv(1)` / `changePowerStateTo(0)` 顺序，彻底消除开机 `addPowerChild3 not in power plane` 告警与多余的开机睡醒跳变。已在 Tiger Lake 双 NHI（`8086:9a1b` + `8086:9a1d`，`@qqaoshi888`）真机实测通过（入睡 `prepare_reset_ok` / `FORCE_POWER=0` / `PMCSR=0x000b` 无 581ms 超时、整机唤醒 `1.73s` 无 23s 卡死、`bridge0` 正常、零 `addPowerChild3` 告警）。
> - **Maple Ridge / Titan Ridge 雷电 3 热插拔与菊花链修复（Issue #6）**：热插拔后增加下游 `cfgRead` 信息补全重试、检查 `PORT_CS_18.TCM` 并允许 Watchdog 补齐；启动/唤醒窗口内用 `fIcmEventsBlocked` 门控 `hotPlugTimer` 与延迟 ICM 事件派发；缓存并应用 Depth-2 菊花链 TB3 事件元数据；改用 `USB4_VERSION_MAJOR_MASK`（`ver >= 0x20`）判定 USB4，确保 Titan Ridge TB3（`ver=0x10`）保留真实 VSS ID 与 `Mode: Thunderbolt 3` 显示。
>
> **v0.12.0（合入社区 PR #7：独立 Intel Alpine Ridge C 雷电 3 `8086:15d9`/`15d2` ICM 支持 + 通用 `clearArPciEjectableTree` + NUC8 ACPI 补丁）**：
> - 合入 `@qqaoshi888` 的 PR #7 并在最新 `main`（`v0.11.1`）上完成完整整合与四路隔离（集成 SW CM / 集成 Tiger Lake ICM / 独立 Maple Ridge ICM / 独立 Alpine Ridge C ICM）：`USB4PlatformEntry` 采用正交 `flags`（`kUSB4PlatDiscrete`）与 `icmOps`（`kUSB4IcmOpsIcl` vs `kUSB4IcmOpsAlpineRidge`），为独立式 Alpine Ridge C 2C（`JHL6340 8086:15d9`）/ 4C（`JHL6540 8086:15d2`）提供 BAR0 `DP2T/DT2P` OSUP 握手、`icm_ar_ops` ICM 协议（`DRIVER_READY`、`APPROVE_PCI`、`connectionKey`、32 字节 `APPROVE_XDOMAIN`、`NHI_MAILBOX_DISCONNECT_PA/PB`）、TB3 速率上限钳位（`0x08` / 20 Gb/s/lane）、以及基于上游交换桥（`8086:15da`/`15d3`）自动定位 PCIe Root Port 的通用 `removable/ejectable` 清理；完整拦截雷电 3 不支持的 USB4 DROM（`0x20`/`0x24`）与 Maple Ridge Depth 1/2 轮询，并保留 `Models/NUC8/` 下的 NUC8 ACPI 补丁与双语文档。
> - 双端真机回归验收全部通过：Intel NUC8i5BEK（`8086:15d9`，macOS 15.8.2，`@qqaoshi888`）冷启动/无缆启动/热插拔/S3 睡眠唤醒自动重连 `bridge0`（`16.2/19.1 Gbps`）/防误退全部正常；本机 H3C MegaBook 14（Lunar Lake `8086:a833`，SW CM）冷启识别 `ASM2464PD` 40 Gb/s、插盘与空载两次 S0ix 睡眠唤醒（`Stage5_Sleep_PMCSR = 0x000b`、`Stage5_TDM0_PS3 = ok`、`Stage5_WakeCount = 2`）及拔出 LTR 复位零回归。
>
> **v0.11.1（修复冷启动与唤醒 `cfgRead`/`cfgWrite` 误丢弃 ICM 固件事件包）**：`cfgRead()` 与 `cfgWrite()` 在校验 USB4 CRC-32C 之前优先转发 `PDF=10`（`kUSB4PkgIcmEvent`，固件事件本身不带 USB4 CRC-32C），解决冷启动与唤醒后 `ICM_EVENT_DEVICE_CONNECTED` 在枚举配置读取窗口内被静默丢弃的问题（彻底解决雷电 3 扩展坞冷启动未拔插时不显示真名/真实 VID/DID/UID 的问题，Issue #6 `@FakeSMC`）。
>
> **v0.11.0（独立 Maple Ridge 零 SSDT 自动注入 + 雷电 3 下游设备显示与唤醒修复）**：
> - 新增纯 IOKit 预配置钩子 `OpenUSB4BridgePrep`（[BridgePrep.cpp](BridgePrep.cpp)，`IOACPIPlatformDevice` `PNP0A08`/`PNP0A03` `IOProbeScore = 10000`、`OSBundleRequired = Root`），抢在 `AppleACPIPCI` / `IOPCIConfigurator` 启动前只读扫描 PCI 桥，自动定位任意插槽下的独立 Maple Ridge `UPSB`（`8086:1136`/`1133`）并向 `IODeviceTree` 注入 `PCI-Thunderbolt = 1` 及内部 xHCI 桥（`8086:1138`/`1135`）的 `PCIHotplugCapable = 0`，随后始终返回 `nullptr` 交还 `AppleACPIPCI`（已有 `PCI-Thunderbolt` 时自动跳过；新增 `-openusb4_nobridge` 应急开关）。已在 Lunar Lake（`ok_no_maple_ridge (pre_pci=1)` 零回归）与 MSI Z590 Maple Ridge 桌面扩展卡（`@jzrodriguez98` 禁用整个 `SSDT-THB4-RP21` 后 `found=1 injected=1 last_rp=1b.4 upsb=0x1136 xhci_dsb=2`、双口热插拔/换口、`IOPCITunnelled = Yes`、USB 与 `bridge0` 全部正常）双端实机验证通过。
> - 修复 Issue #6（`@FakeSMC`）反馈的两个雷电 3 下游设备显示问题：新增 `IOThunderboltSwitchType4` 上报类使 TB3 外设（`ver < 0x10`）在系统信息中原生显示 `Mode: Thunderbolt 3`（不再显示 `Unknown Thunderbolt Version`）；并在睡眠唤醒后完整保留缓存的 TB3 真实 `VID`/`DID`/`UID`（不再被 `0x8086:0x15D3` 或无效 `ROUTER_CS_7..8` 覆盖，仅在真实拔出时清空）。
>
> **v0.10.0（新增独立 Intel Maple Ridge JHL8540/JHL8340 固件 ICM 适配 + USB4 DROM 读取，三台社区真机实测通过）**：基于 `fIsDiscrete` 严格隔离所有集成平台专属寄存器（`VS_CAP_*` / `TDM0._PS0/_PS3` / `_OSC` / `ForcePower` / `LTR` / `PHY_PORT_CS1`），新增独立式 **Intel Maple Ridge 4C (`8086:1137`) / 2C (`8086:1134`)** 固件 ICM 支持；联合社区贡献者 `@jzrodriguez98`（`jlrycm`）实现 **Depth 1 / Depth 2 只读拓扑探测**、`ICM_EVENT_DEVICE_CONNECTED/DISCONNECTED` 事件修复、以及基于 `ICM_USB4_SWITCH_OP` (`0x20` / `DROM_READ 0x24`) 的**只读 USB4 DROM 解析**（读取外设真实厂商名、产品名与硬件修订号），同时完善了独立芯片睡眠唤醒（`NHI_MAILBOX_DRV_UNLOADS` + 唤醒重建）、事件触发 RX0 屏蔽保护与 5 秒只读拓扑刷新。现有集成平台（Tiger Lake ～ Panther Lake）零行为改动。
> - **社区三台独立 Maple Ridge (`8086:1137`) 真机实测全部通过**：
>   - `@jzrodriguez98`（MSI Z590-A Pro + i9-10900K + MSI TB4 Maple Ridge 扩展卡，macOS 26.7.4）：`Sabrent SSD` 与 `Gopod Group Limited. USB4 NVMe SSD Pro Enclosure` 双口 40 Gb/s DROM 真名与修订号（`0x5A`）与真机 MacBook Air 完全一致，DP-in 2K 144Hz 10-bit 与原生 `bridge0` 正常；
>   - `@hongyizhuangyuan`（HP ZBook Fury 16 G9 i9-12950HX + 板载 Maple Ridge，无额外 SSDT，macOS 26.7.3，Issue #6）：`ACASIS TBU405Pro` + SN850X PCIe 3.0 x4 + TRIM/SMART + 双口热插拔 + 连续 4 次合盖睡眠唤醒（5 min / 30 min）不断盘免拔插 + `bridge0` 正常；
>   - `@FakeSMC`（MSI MEG Z690I UNIFY + i9-13900K + 板载 MS-4476 Maple Ridge，macOS 15.8.3，Issue #6）：`StarTech.com TB3DOCK2DPPD` 40 Gb/s 热插拔重建拓扑与 `bridge0` 正常。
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
  - **多设备兼容**：外接雷电扩展坞 / PCIe eGPU / USB4 Hub 时再补充多协议与多级拓扑测试；
  - **系统信息实时协商速率与 `Link Status: 0x2`（TODO / 低优先级）**：当前报告节点采用 `CurrentPowerState = 0` + `RTPC = Yes`（macOS `SPThunderboltReporter` 静态查表固定显示理论上限 `Up to 40 Gb/s` 与 `Link Status: 0x101`，实际 20G/40G 协商速率已在 `ioreg` `Stage8_Link` 中如实上报）。若需在「系统信息」中直接显示实时速率（如 20G 半速线显示 `20 Gb/s`）及 `Link Status: 0x2`，需为 `IOThunderboltController` 实现兼容系统 `IOThunderboltLib.plugin` 的 `IOUserClient`（支持 `FindCapability` / `ConfigRead`）并将 `CurrentPowerState` 置为 `1`。因 x86 macOS 止步 Tahoe，后续按需再评估实现。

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
