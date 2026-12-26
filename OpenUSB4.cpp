#include "OpenUSB4.hpp"
#include "TBNetwork.hpp"
#include <IOKit/IOLib.h>
#include <libkern/OSByteOrder.h>
#include <pexpert/pexpert.h>

#define super IOService
OSDefineMetaClassAndStructors(OpenUSB4, IOService)

#define LOG(fmt, ...) IOLog("OpenUSB4: " fmt "\n", ##__VA_ARGS__)

static IOPMPowerState gPowerStates[2] = {
    { kIOPMPowerStateVersion1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 },
    { kIOPMPowerStateVersion1, kIOPMPowerOn | kIOPMDeviceUsable, kIOPMPowerOn, kIOPMPowerOn, 0, 0, 0, 0, 0, 0, 0, 0 }
};

static inline void memoryBarrier() {
    __asm__ volatile("mfence" ::: "memory");
}

bool OpenUSB4::init(OSDictionary *dict) {
    if (!super::init(dict)) {
        return false;
    }
    fPCIDevice = nullptr;
    fBar0Map = nullptr;
    fBar0Base = nullptr;
    fBar0Len = 0;
    fPCIOpened = false;
    fHopCount = 0;
    fForcePowerAsserted = false;
    fPmCapOffset = 0;

    fTxRingDescMem = nullptr;
    fRxRingDescMem = nullptr;
    fTxBufMem = nullptr;
    fRxBufMem = nullptr;
    fTxRing = nullptr;
    fRxRing = nullptr;
    fTxRingPhys = 0;
    fRxRingPhys = 0;
    fTxBufVirt = nullptr;
    fRxBufVirt = nullptr;
    fTxBufPhys = 0;
    fRxBufPhys = 0;
    fTxHead = 0;
    fRxCons = 0;
    fRxNext = 0;
    fCfgSeq = 0;
    fRingsStarted = false;
    fUseZeroSof = true; // Match Windows Usb4HostRouter.sys (SOF=0, EOF=PDF)
    fIcmMode = false;
    fNativeUsb4Granted = false;
    fNetEnabled = true;
    fTbipE2eEnabled = true;
    fIcmMsiVector = 0;
    fPlatOscSupport = 0;
    fIcmProtoVersion = 0;
    fIcmSecurityLevel = 0;

    bzero(fPorts, sizeof(fPorts));
    fPortCount = 0;
    fHostVer = 0;
    fHostUpPort = 0;
    bzero(fSwCmLocalUuid, sizeof(fSwCmLocalUuid));
    fSleeping = false;
    fWakeCount = 0;

    fTbController = nullptr;
    fTbLocalNode = nullptr;
    fTbRootSwitch = nullptr;
    fTbGeneration = 0;
    fDomainUuid[0] = '\0';

    fWorkLoop = nullptr;
    fInterruptSource = nullptr;
    fHotPlugTimer = nullptr;
    fPollTimer = nullptr;
    fTbipRxIrqCount = 0;
    fTbipTxIrqCount = 0;
    fTbipRxOverflowCount = 0;
    fTbipServiceCalls = 0;
    fTbipLastNotify0 = 0;
    fTbipLastNotify1 = 0;
    fLastOutUptime = 0;
    fLastOutToRxUs = 0;
    fTbipLastStatsNs = 0;
    fIrqCount = 0;
    fEventCount = 0;
    fPollRxCount = 0;
    fXDomainReqCount = 0;
    fXDomainRespCount = 0;
    bzero(fDeferredIcmQueue, sizeof(fDeferredIcmQueue));
    bzero(fDeferredIcmQueueLen, sizeof(fDeferredIcmQueueLen));
    fDeferredIcmHead = 0;
    fDeferredIcmTail = 0;
    fIcmRescanPending = false;
    fIcmEventsBlocked = false;
    fIcmPhyPortResetDone = false;

    fTxTail = 0;
    fXdUp = false;
    fXdRoute = 0;
    bzero(fXdLocalUuid, sizeof(fXdLocalUuid));
    bzero(fXdRemoteUuid, sizeof(fXdRemoteUuid));
    bzero(fXdRootUuid, sizeof(fXdRootUuid));
    fLocalMaxHop = 15;
    bzero(fXdLocalMac, sizeof(fXdLocalMac));
    bzero(fXdPropBlock, sizeof(fXdPropBlock));
    fXdPropBlockLen = 0;
    fXdPropGen = 0;
    fTbipLoginSent = false;
    fTbipLoginReceived = false;
    fColdBootPretrainedLink = false;
    fColdBootLoginKicks = 0;
    fColdBootKickTicks = 0;
    fTbipStartLoginPending = false;
    fTbipPathTeardownFailed = false;
    fTbipTxStallTicks = 0;
    fTbipTxStallRebuilds = 0;
    fTbipTxWatchCons = 0;
    fTbipLocalTxPath = 0;
    fTbipRemoteTxPath = 0;
    fTbipCmdId = 0;
    fTbipLoginRetries = 0;
    fTbipLoginTicks = 0;
    fTbipAcceptLogin = false;
    fTbipLoginWorkArmed = false;
    fTbipTearDownPending = false;
    fTbipTearDownRearm = false;
    fTbipTearDownSendLogout = false;
    fNetFrameId = 0;
    fTbipReasmActive = false;
    fTbipReasmFrameCount = 0;
    fTbipReasmFrameId = 0;
    fTbipReasmNextIndex = 0;
    fTbipRxCrcErr = 0;
    fTbipRxOverErr = 0;
    fTbipRxLenErr = 0;
    fTbipRxMissedErr = 0;
    fNetPollTimer = nullptr;
    bzero(fTbipPeerMac, sizeof(fTbipPeerMac));
    fTbipPeerMacLen = 0;
    fXdTimer = nullptr;
    fNetController = nullptr;
    fNetLock = IOLockAlloc();
    fNetRingStarted = false;
    fNetTxRingDescMem = nullptr;
    fNetRxRingDescMem = nullptr;
    fNetTxBufMem = nullptr;
    fNetRxBufMem = nullptr;
    fNetTxRing = nullptr;
    fNetRxRing = nullptr;
    fNetTxBufVirt = nullptr;
    fNetRxBufVirt = nullptr;
    fNetTxRingPhys = 0;
    fNetRxRingPhys = 0;
    fNetTxBufPhys = 0;
    fNetRxBufPhys = 0;
    fNetTxProd = 0;
    fNetTxCons = 0;
    fNetRxHead = 0;
    fNetRxNext = 0;
    fTbipTxCount = 0;
    fTbipRxCount = 0;
    fTbipRxDrop = 0;
    fXdUuidRespSent = 0;
    fXdPropsRespSent = 0;
    fXdErrRespSent = 0;
    fXdLastReqType = 0;
    fXdLastReqOffset = 0;
    fXdLastRespType = 0;
    fXdLastRespErr = 0;
    fXdLastRespLen = 0;
    fTbipLastRespType = 0;
    fTbipLastRespStatus = 0;
    fTbipConnectCooldown = 0;
    fXdTxCount = 0;
    fXdTxDropCount = 0;
    fTbipLoginReqSent = 0;
    fTbipLoginRespSent = 0;
    fTbipReasmLen = 0;
    fTbipReasmFrameId = 0;
    fTbipReasmFrameCount = 0;
    fTbipReasmNextIndex = 0;
    fLinkDiagDirty = false;
    fLinkDiagValid = false;
    fLinkDiagTicks = 0;
    fLinkDiagLast[0] = '\0';
    fXdState = 0;
    fXdBondingPossible = false;
    fXdTargetLinkWidth = 0;
    fXdPendLinkReq = 0;
    fXdPendLinkSeq = 0;
    fXdPendLinkTlw = 0;
    fXdPendLinkTls = 0;
    fXdPendLinkRoute = 0;
    fXdPendLinkLen = 0;
    fTbipPathsActive = false;
    fTbipLoginDelayTicks = 0;
    fTbipLoginPending = false;
    fTbipDisconnectPending = false;
    fInAsyncPacket = false;
    fPendingProbeMask = 0;
    fBootSettling = true;
    fBootSettleTicks = 0;
    fWatchdogTicks = 0;
    fLastCfgDiag[0] = '\0';
    return true;
}

IOService *OpenUSB4::probe(IOService *provider, SInt32 *score) {
    int disabled = 0;
    if (PE_parse_boot_argn("-openusb4_off", &disabled, sizeof(disabled)) ||
        PE_parse_boot_argn("-lnlusb4_off", &disabled, sizeof(disabled))) {
        LOG("probe: disabled via boot-arg (-openusb4_off / -lnlusb4_off)");
        return nullptr;
    }

    IOService *res = super::probe(provider, score);
    if (!res) {
        return nullptr;
    }

    IOPCIDevice *pci = OSDynamicCast(IOPCIDevice, provider);
    if (!pci) {
        return nullptr;
    }

    uint16_t vid = pci->configRead16(kIOPCIConfigVendorID);
    uint16_t did = pci->configRead16(kIOPCIConfigDeviceID);
    uint32_t classRev = pci->configRead32(kIOPCIConfigRevisionID);
    uint32_t classCode = classRev >> 8;

    LOG("probe: vid=0x%04x did=0x%04x class=0x%06x rev=0x%02x",
        vid, did, classCode, classRev & 0xff);

    const USB4PlatformEntry *plat = usb4FindPlatformByNhi(vid, did);
    if (!plat) {
        return nullptr;
    }

    LOG("probe: matched %s (0x%04x:0x%04x)", plat->modelName, vid, did);

    return res;
}

uint32_t OpenUSB4::readMMIO32(uint32_t offset) const {
    if (!fBar0Base || offset + 4 > fBar0Len) {
        return 0xffffffffU;
    }
    return OSReadLittleInt32(fBar0Base, offset);
}

void OpenUSB4::writeMMIO32(uint32_t offset, uint32_t val) const {
    if (!fBar0Base || offset + 4 > fBar0Len) {
        return;
    }
    OSWriteLittleInt32(fBar0Base, offset, val);
}

void OpenUSB4::publishHexProp(const char *key, uint64_t val, unsigned int bits) {
    char buf[32];
    if (bits == 64) {
        snprintf(buf, sizeof(buf), "0x%016llx", (unsigned long long)val);
    } else if (bits == 16) {
        snprintf(buf, sizeof(buf), "0x%04x", (unsigned int)(val & 0xffff));
    } else {
        snprintf(buf, sizeof(buf), "0x%08x", (unsigned int)(val & 0xffffffffU));
    }
    setProperty(key, buf);
}

void OpenUSB4::probePCIConfig() {
    uint16_t vid = fPCIDevice->configRead16(kIOPCIConfigVendorID);
    uint16_t did = fPCIDevice->configRead16(kIOPCIConfigDeviceID);
    uint16_t cmd = fPCIDevice->configRead16(kIOPCIConfigCommand);
    uint16_t sts = fPCIDevice->configRead16(kIOPCIConfigStatus);
    uint32_t bar0Lo = fPCIDevice->configRead32(kIOPCIConfigBaseAddress0);
    uint32_t bar0Hi = fPCIDevice->configRead32(kIOPCIConfigBaseAddress1);
    uint64_t bar0 = ((uint64_t)bar0Hi << 32) | (bar0Lo & ~0xfULL);

    UInt8 pmCapOffset = 0;
    uint32_t pmCsr = 0xffffffffU;
    if (fPCIDevice->findPCICapability(kIOPCIPowerManagementCapability, &pmCapOffset)) {
        fPmCapOffset = pmCapOffset;
        pmCsr = fPCIDevice->configRead32(static_cast<UInt8>(pmCapOffset + 4));
    }

    uint32_t vsCap9  = fPCIDevice->configRead32(NHI_CFG_VS_CAP_9);
    uint32_t vsCap10 = fPCIDevice->configRead32(NHI_CFG_VS_CAP_10);
    uint32_t vsCap11 = fPCIDevice->configRead32(NHI_CFG_VS_CAP_11);
    uint32_t vsCap18 = fPCIDevice->configRead32(NHI_CFG_VS_CAP_18);
    uint32_t vsCap19 = fPCIDevice->configRead32(NHI_CFG_VS_CAP_19);
    uint32_t vsCap22 = fPCIDevice->configRead32(NHI_CFG_VS_CAP_22);

    LOG("PCI: VID=0x%04x DID=0x%04x CMD=0x%04x STS=0x%04x BAR0=0x%016llx PMCSR=0x%08x",
        vid, did, cmd, sts, (unsigned long long)bar0, pmCsr);
    LOG("PCI: VS_CAP_9=0x%08x (FW_READY=%u) VS_CAP_22=0x%08x (FP=%u DELAY=0x%02x)",
        vsCap9, (vsCap9 & VS_CAP_9_FW_READY) ? 1 : 0,
        vsCap22, (vsCap22 & VS_CAP_22_FORCE_POWER) ? 1 : 0,
        (vsCap22 & VS_CAP_22_DMA_DELAY_MASK) >> VS_CAP_22_DMA_DELAY_SHIFT);

    publishHexProp("Probe_PCI_CMD", cmd, 16);
    publishHexProp("Probe_PCI_PMCSR", pmCsr, 32);
    publishHexProp("Probe_VS_CAP_9", vsCap9, 32);
    publishHexProp("Probe_VS_CAP_10", vsCap10, 32);
    publishHexProp("Probe_VS_CAP_11", vsCap11, 32);
    publishHexProp("Probe_VS_CAP_18", vsCap18, 32);
    publishHexProp("Probe_VS_CAP_19", vsCap19, 32);
    publishHexProp("Probe_VS_CAP_22", vsCap22, 32);
}

void OpenUSB4::probeMMIO() {
    fPCIDevice->setMemoryEnable(true);
    fPCIDevice->setBusMasterEnable(true);

    fBar0Map = fPCIDevice->mapDeviceMemoryWithIndex(0);
    if (!fBar0Map) {
        LOG("MMIO: mapDeviceMemoryWithIndex(0) FAILED");
        setProperty("Probe_MMIO_Status", "map_failed");
        return;
    }

    fBar0Base = reinterpret_cast<volatile uint8_t *>(fBar0Map->getVirtualAddress());
    fBar0Len = static_cast<uint32_t>(fBar0Map->getLength());
    publishHexProp("Probe_BAR0_Len", fBar0Len, 32);

    if (fBar0Len < NHI_BAR0_MIN_LEN) {
        setProperty("Probe_MMIO_Status", "too_small");
        return;
    }

    uint32_t hopReg     = readMMIO32(NHI_REG_HOP_COUNT);
    uint32_t dmaMisc    = readMMIO32(NHI_REG_DMA_MISC);
    uint32_t fwSts      = readMMIO32(NHI_REG_FW_STS);
    uint32_t outMail    = readMMIO32(NHI_REG_OUTMAIL_CMD);
    uint32_t ringNotify = readMMIO32(NHI_REG_RING_NOTIFY_BASE);
    uint32_t ringIntMsk = readMMIO32(NHI_REG_RING_INTERRUPT_BASE);

    fHopCount = hopReg & NHI_REG_HOP_COUNT_MASK;

    LOG("MMIO: REG_CAPS=0x%08x hops=%u DMA_MISC=0x%08x FW_STS=0x%08x OUTMAIL=0x%08x NOTIFY0=0x%08x INT_MASK0=0x%08x",
        hopReg, fHopCount, dmaMisc, fwSts, outMail, ringNotify, ringIntMsk);

    setProperty("Probe_MMIO_Status", (hopReg == 0xffffffffU) ? "all_ones" : "ok");
    publishHexProp("Probe_REG_CAPS", hopReg, 32);
    setProperty("Probe_Hop_Count", (uint64_t)fHopCount, 32);
    publishHexProp("Probe_REG_DMA_MISC", dmaMisc, 32);
    publishHexProp("Probe_REG_RESET", readMMIO32(NHI_REG_RESET), 32);
    publishHexProp("Probe_REG_FW_STS", fwSts, 32);
    publishHexProp("Probe_REG_OUTMAIL", outMail, 32);
    publishHexProp("Probe_RING_NOTIFY0", ringNotify, 32);
    publishHexProp("Probe_RING_INT_MASK0", ringIntMsk, 32);
}

void OpenUSB4::probeACPI() {
    // 1. Inspect TDM0 _DSD (read-only)
    OSObject *acpiProp = fPCIDevice->copyProperty("acpi-device");
    IOACPIPlatformDevice *tdmAcpi = OSDynamicCast(IOACPIPlatformDevice, acpiProp);
    if (tdmAcpi && tdmAcpi->validateObject("_DSD") == kIOReturnSuccess) {
        OSObject *dsdRes = nullptr;
        if (tdmAcpi->evaluateObject("_DSD", &dsdRes) == kIOReturnSuccess && dsdRes) {
            setProperty("Probe_ACPI_TDM0_DSD", dsdRes);
        }
        OSSafeReleaseNULL(dsdRes);
    }
    OSSafeReleaseNULL(acpiProp);

    // 2. Check Platform-Wide _SB._OSC (UUID 0811B06E-4A27-44F9-8D60-3CBBC22E7B48, Query=1)
    IORegistryEntry *sbEntry = IORegistryEntry::fromPath("IOACPIPlane:/_SB");
    IOACPIPlatformDevice *sbAcpi = OSDynamicCast(IOACPIPlatformDevice, sbEntry);
    if (sbAcpi && sbAcpi->validateObject("_OSC") == kIOReturnSuccess) {
        static const uint8_t platUuid[16] = {
            0x6e, 0xb0, 0x11, 0x08,
            0x27, 0x4a,
            0xf9, 0x44,
            0x8d, 0x60,
            0x3c, 0xbb, 0xc2, 0x2e, 0x7b, 0x48
        };
        // Query=1, Support: BIT(18) = Native USB4 Support
        uint32_t caps[2] = { 0x00000001U, (1U << 18) };
        OSData *uuidData = OSData::withBytes(platUuid, sizeof(platUuid));
        OSNumber *revNum = OSNumber::withNumber(1ULL, 32);
        OSNumber *cntNum = OSNumber::withNumber(2ULL, 32);
        OSData *capData  = OSData::withBytes(caps, sizeof(caps));
        if (uuidData && revNum && cntNum && capData) {
            OSObject *params[4] = { uuidData, revNum, cntNum, capData };
            OSObject *result = nullptr;
            if (sbAcpi->evaluateObject("_OSC", &result, params, 4) == kIOReturnSuccess && result) {
                OSData *outData = OSDynamicCast(OSData, result);
                if (outData && outData->getLength() >= 8) {
                    const uint32_t *out = reinterpret_cast<const uint32_t *>(outData->getBytesNoCopy());
                    LOG("ACPI(_SB._OSC Platform Query): status=0x%08x support=0x%08x (USB4_BIT18=%u)",
                        out[0], out[1], (out[1] & (1U << 18)) ? 1 : 0);
                    fPlatOscSupport = out[1];
                    publishHexProp("Probe_PlatOSC_Status", out[0], 32);
                    publishHexProp("Probe_PlatOSC_Support", out[1], 32);
                }
            }
            OSSafeReleaseNULL(result);
        }
        OSSafeReleaseNULL(uuidData);
        OSSafeReleaseNULL(revNum);
        OSSafeReleaseNULL(cntNum);
        OSSafeReleaseNULL(capData);
    }
    OSSafeReleaseNULL(sbEntry);
}

bool OpenUSB4::assertForcePower(bool enable) {
    uint32_t val = fPCIDevice->configRead32(NHI_CFG_VS_CAP_22);
    if (enable) {
        val |= VS_CAP_22_FORCE_POWER;
        val &= ~VS_CAP_22_DMA_DELAY_MASK;
        val |= (0x22U << VS_CAP_22_DMA_DELAY_SHIFT);
    } else {
        val &= ~VS_CAP_22_FORCE_POWER;
    }
    fPCIDevice->configWrite32(NHI_CFG_VS_CAP_22, val);
    fForcePowerAsserted = enable;
    publishHexProp("Stage2_VS_CAP_22_After", fPCIDevice->configRead32(NHI_CFG_VS_CAP_22), 32);

    if (!enable) {
        return true;
    }

    // Match Linux icl_nhi_force_power(): 350 x 3ms (~1.05s recommended timeout)
    // instead of 500ms, which can be too short on Tiger Lake NHI firmware load.
    for (int i = 0; i < 350; i++) {
        uint32_t cap9 = fPCIDevice->configRead32(NHI_CFG_VS_CAP_9);
        if (cap9 & VS_CAP_9_FW_READY) {
            LOG("ForcePower: FW_READY asserted after %dms (cap9=0x%08x)", i * 3, cap9);
            publishHexProp("Stage2_VS_CAP_9_After", cap9, 32);
            publishHexProp("Stage2_REG_FW_STS_After", readMMIO32(NHI_REG_FW_STS), 32);
            publishHexProp("Stage2_REG_OUTMAIL_After", readMMIO32(NHI_REG_OUTMAIL_CMD), 32);
            return true;
        }
        IOSleep(3);
    }
    uint32_t cap9 = fPCIDevice->configRead32(NHI_CFG_VS_CAP_9);
    publishHexProp("Stage2_VS_CAP_9_After", cap9, 32);
    publishHexProp("Stage2_REG_FW_STS_After", readMMIO32(NHI_REG_FW_STS), 32);
    publishHexProp("Stage2_REG_OUTMAIL_After", readMMIO32(NHI_REG_OUTMAIL_CMD), 32);
    LOG("ForcePower: timeout waiting for FW_READY (cap9=0x%08x fw_sts=0x%08x outmail=0x%08x)",
        cap9, readMMIO32(NHI_REG_FW_STS), readMMIO32(NHI_REG_OUTMAIL_CMD));
    return false;
}

void OpenUSB4::configureLTR() {
    // Matches Linux icl_nhi_set_ltr()
    uint32_t maxLtr = fPCIDevice->configRead32(NHI_CFG_VS_CAP_16) & 0xffffU;
    uint32_t ltr = (maxLtr << 16) | maxLtr;
    fPCIDevice->configWrite32(NHI_CFG_VS_CAP_15, ltr);
    publishHexProp("Stage2_VS_CAP_16", maxLtr, 32);
    publishHexProp("Stage2_VS_CAP_15_After", fPCIDevice->configRead32(NHI_CFG_VS_CAP_15), 32);
}

void OpenUSB4::evalTDM0PS0() {
    OSObject *acpiProp = fPCIDevice->copyProperty("acpi-device");
    IOACPIPlatformDevice *tdmAcpi = OSDynamicCast(IOACPIPlatformDevice, acpiProp);
    if (tdmAcpi && tdmAcpi->validateObject("_PS0") == kIOReturnSuccess) {
        IOReturn ret = tdmAcpi->evaluateObject("_PS0");
        setProperty("Stage2_TDM0_PS0", (ret == kIOReturnSuccess) ? "ok" : "err");
    } else {
        setProperty("Stage2_TDM0_PS0", "missing");
    }
    OSSafeReleaseNULL(acpiProp);
}

void OpenUSB4::evalTDM0PS3() {
    OSObject *acpiProp = fPCIDevice->copyProperty("acpi-device");
    IOACPIPlatformDevice *tdmAcpi = OSDynamicCast(IOACPIPlatformDevice, acpiProp);
    if (tdmAcpi && tdmAcpi->validateObject("_PS3") == kIOReturnSuccess) {
        IOReturn ret = tdmAcpi->evaluateObject("_PS3");
        setProperty("Stage5_TDM0_PS3", (ret == kIOReturnSuccess) ? "ok" : "err");
    } else {
        setProperty("Stage5_TDM0_PS3", "missing");
    }
    OSSafeReleaseNULL(acpiProp);
}

uint16_t OpenUSB4::setPCIPowerStateD3(bool toD3) {
    if (!fPCIDevice) {
        return 0xffffU;
    }
    if (fPmCapOffset == 0) {
        UInt8 off = 0;
        if (fPCIDevice->findPCICapability(kIOPCIPowerManagementCapability, &off)) {
            fPmCapOffset = off;
        }
    }
    if (fPmCapOffset == 0) {
        return 0xffffU;
    }

    UInt8 pmcsrOff = static_cast<UInt8>(fPmCapOffset + 4);
    uint16_t pmcsr = fPCIDevice->configRead16(pmcsrOff);
    if (pmcsr == 0xffffU) {
        return pmcsr;
    }

    uint16_t targetState = toD3 ? static_cast<uint16_t>(kPCIPMCSPowerStateD3)
                                : static_cast<uint16_t>(kPCIPMCSPowerStateD0);
    if ((pmcsr & kPCIPMCSPowerStateMask) != targetState) {
        // Clear bits [1:0] and set target D-state; do not write 1 to RW1C PME_Status (bit 15)
        uint16_t newPmcsr = static_cast<uint16_t>((pmcsr & ~(kPCIPMCSPowerStateMask | 0x8000U)) | targetState);
        fPCIDevice->configWrite16(pmcsrOff, newPmcsr);
        IOSleep(10); // PCI PM spec D0<->D3hot transition delay
        pmcsr = fPCIDevice->configRead16(pmcsrOff);
    }
    return pmcsr;
}

void OpenUSB4::negotiateUSB4OSC() {
    IORegistryEntry *sbEntry = IORegistryEntry::fromPath("IOACPIPlane:/_SB");
    IOACPIPlatformDevice *sbAcpi = OSDynamicCast(IOACPIPlatformDevice, sbEntry);
    if (!sbAcpi || sbAcpi->validateObject("_OSC") != kIOReturnSuccess) {
        setProperty("Stage3_OSC_State", "no_sb_osc");
        OSSafeReleaseNULL(sbEntry);
        return;
    }

    // 1. Platform-Wide _OSC (0811B06E-4A27-44F9-8D60-3CBBC22E7B48): Query=1 then Query=0
    // Keep common platform support bits (PR3=BIT(2), HotplugOST=BIT(1), NativeUSB4=BIT(18))
    static const uint8_t platUuid[16] = {
        0x6e, 0xb0, 0x11, 0x08, 0x27, 0x4a, 0xf9, 0x44,
        0x8d, 0x60, 0x3c, 0xbb, 0xc2, 0x2e, 0x7b, 0x48
    };
    uint32_t platCaps[2] = { 0x00000001U, (1U << 1) | (1U << 2) | (1U << 18) };
    {
        OSData *u = OSData::withBytes(platUuid, 16);
        OSNumber *r = OSNumber::withNumber(1ULL, 32);
        OSNumber *c = OSNumber::withNumber(2ULL, 32);
        OSData *b = OSData::withBytes(platCaps, sizeof(platCaps));
        if (u && r && c && b) {
            OSObject *p[4] = { u, r, c, b };
            OSObject *res = nullptr;
            if (sbAcpi->evaluateObject("_OSC", &res, p, 4) == kIOReturnSuccess && res) {
                OSData *od = OSDynamicCast(OSData, res);
                if (od && od->getLength() >= 8) {
                    const uint32_t *o = reinterpret_cast<const uint32_t *>(od->getBytesNoCopy());
                    platCaps[1] &= o[1];
                }
            }
            OSSafeReleaseNULL(res);
        }
        OSSafeReleaseNULL(u); OSSafeReleaseNULL(r); OSSafeReleaseNULL(c); OSSafeReleaseNULL(b);
    }

    if (platCaps[1] & (1U << 18)) {
        platCaps[0] = 0x00000000U; // Query=0 (commit)
        OSData *u = OSData::withBytes(platUuid, 16);
        OSNumber *r = OSNumber::withNumber(1ULL, 32);
        OSNumber *c = OSNumber::withNumber(2ULL, 32);
        OSData *b = OSData::withBytes(platCaps, sizeof(platCaps));
        if (u && r && c && b) {
            OSObject *p[4] = { u, r, c, b };
            OSObject *res = nullptr;
            if (sbAcpi->evaluateObject("_OSC", &res, p, 4) == kIOReturnSuccess && res) {
                OSData *od = OSDynamicCast(OSData, res);
                if (od && od->getLength() >= 8) {
                    const uint32_t *o = reinterpret_cast<const uint32_t *>(od->getBytesNoCopy());
                    publishHexProp("Stage3_PlatOSC_Q0_Sts", o[0], 32);
                    publishHexProp("Stage3_PlatOSC_Q0_Sup", o[1], 32);
                }
            }
            OSSafeReleaseNULL(res);
        }
        OSSafeReleaseNULL(u); OSSafeReleaseNULL(r); OSSafeReleaseNULL(c); OSSafeReleaseNULL(b);
    }

    // 2. USB4 _OSC (23A0D13A-26AB-486C-9C5F-0FFA525A575A): Query=1 then Query=0
    static const uint8_t usb4Uuid[16] = {
        0x3a, 0xd1, 0xa0, 0x23, 0xab, 0x26, 0x6c, 0x48,
        0x9c, 0x5f, 0x0f, 0xfa, 0x52, 0x5a, 0x57, 0x5a
    };
    uint32_t usbCaps[3] = { 0x00000001U, 0x00000000U, 0x0000000fU };
    bool usb4Ok = false;
    {
        OSData *u = OSData::withBytes(usb4Uuid, 16);
        OSNumber *r = OSNumber::withNumber(1ULL, 32);
        OSNumber *c = OSNumber::withNumber(3ULL, 32);
        OSData *b = OSData::withBytes(usbCaps, sizeof(usbCaps));
        if (u && r && c && b) {
            OSObject *p[4] = { u, r, c, b };
            OSObject *res = nullptr;
            if (sbAcpi->evaluateObject("_OSC", &res, p, 4) == kIOReturnSuccess && res) {
                OSData *od = OSDynamicCast(OSData, res);
                if (od && od->getLength() >= 12) {
                    const uint32_t *o = reinterpret_cast<const uint32_t *>(od->getBytesNoCopy());
                    publishHexProp("Stage3_USB4OSC_Q1_Sts", o[0], 32);
                    publishHexProp("Stage3_USB4OSC_Q1_Ctrl", o[2], 32);
                    if ((o[0] & ~0x1U) == 0 && (o[2] & 0x0fU) != 0) {
                        usbCaps[2] &= o[2];
                        usb4Ok = true;
                    }
                }
            }
            OSSafeReleaseNULL(res);
        }
        OSSafeReleaseNULL(u); OSSafeReleaseNULL(r); OSSafeReleaseNULL(c); OSSafeReleaseNULL(b);
    }

    if (usb4Ok) {
        usbCaps[0] = 0x00000000U; // Query=0 (grant USB4 native control!)
        OSData *u = OSData::withBytes(usb4Uuid, 16);
        OSNumber *r = OSNumber::withNumber(1ULL, 32);
        OSNumber *c = OSNumber::withNumber(3ULL, 32);
        OSData *b = OSData::withBytes(usbCaps, sizeof(usbCaps));
        if (u && r && c && b) {
            OSObject *p[4] = { u, r, c, b };
            OSObject *res = nullptr;
            if (sbAcpi->evaluateObject("_OSC", &res, p, 4) == kIOReturnSuccess && res) {
                OSData *od = OSDynamicCast(OSData, res);
                if (od && od->getLength() >= 12) {
                    const uint32_t *o = reinterpret_cast<const uint32_t *>(od->getBytesNoCopy());
                    publishHexProp("Stage3_USB4OSC_Q0_Sts", o[0], 32);
                    publishHexProp("Stage3_USB4OSC_Q0_Ctrl", o[2], 32);
                    if ((o[0] & ~0x1U) == 0 && (o[2] & 0x0fU) != 0) {
                        fNativeUsb4Granted = true;
                    }
                }
            }
            OSSafeReleaseNULL(res);
        }
        OSSafeReleaseNULL(u); OSSafeReleaseNULL(r); OSSafeReleaseNULL(c); OSSafeReleaseNULL(b);
    }

    OSSafeReleaseNULL(sbEntry);
}

IOBufferMemoryDescriptor *OpenUSB4::allocDMABuffer(size_t bytes, uint64_t *outPhys, void **outVirt) {
    // Prefer 32-bit addressable physically contiguous page-aligned DMA buffer; fallback to 64-bit
    IOBufferMemoryDescriptor *mem = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(
        kernel_task,
        kIODirectionInOut | kIOMemoryPhysicallyContiguous,
        bytes,
        0x00000000fffff000ULL);
    if (!mem) {
        mem = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(
            kernel_task,
            kIODirectionInOut | kIOMemoryPhysicallyContiguous,
            bytes,
            0xfffffffffffff000ULL);
    }
    if (!mem) {
        // v0.9.60 diagnostic: record which contiguous-DMA allocation failed,
        // so a reconnect failure can be distinguished from a BAR0/hopCount fault.
        char d[128];
        snprintf(d, sizeof(d), "alloc_null bytes=%zu (32bit+64bit physical contiguous)", bytes);
        setProperty("Stage7_DmaAllocFail", d);
        return nullptr;
    }
    if (mem->prepare(kIODirectionInOut) != kIOReturnSuccess) {
        mem->release();
        char d[128];
        snprintf(d, sizeof(d), "prepare_fail bytes=%zu", bytes);
        setProperty("Stage7_DmaAllocFail", d);
        return nullptr;
    }

    IOByteCount segLen = 0;
    IOPhysicalAddress phys = mem->getPhysicalSegment(0, &segLen);
    if (!phys || segLen < bytes) {
        mem->complete(kIODirectionInOut);
        mem->release();
        char d[128];
        snprintf(d, sizeof(d), "segment_fail bytes=%zu segLen=%llu",
                 bytes, (unsigned long long)segLen);
        setProperty("Stage7_DmaAllocFail", d);
        return nullptr;
    }

    void *virt = mem->getBytesNoCopy();
    bzero(virt, bytes);
    *outPhys = phys;
    *outVirt = virt;
    return mem;
}

bool OpenUSB4::initControlRings() {
    if (!fBar0Base || fHopCount == 0 || fHopCount > 64) {
        LOG("initControlRings: invalid hop count %u", fHopCount);
        return false;
    }

    void *txRingV = nullptr;
    void *rxRingV = nullptr;
    void *txBufV  = nullptr;
    void *rxBufV  = nullptr;

    fTxRingDescMem = allocDMABuffer(CTRL_TX_RING_SIZE * sizeof(NHIRingDesc), &fTxRingPhys, &txRingV);
    fRxRingDescMem = allocDMABuffer(CTRL_RX_RING_SIZE * sizeof(NHIRingDesc), &fRxRingPhys, &rxRingV);
    fTxBufMem      = allocDMABuffer(CTRL_TX_RING_SIZE * CTRL_FRAME_SIZE, &fTxBufPhys, &txBufV);
    fRxBufMem      = allocDMABuffer(CTRL_RX_RING_SIZE * CTRL_FRAME_SIZE, &fRxBufPhys, &rxBufV);

    if (!fTxRingDescMem || !fRxRingDescMem || !fTxBufMem || !fRxBufMem) {
        LOG("initControlRings: DMA buffer allocation failed");
        stopControlRings();
        return false;
    }

    fTxRing = reinterpret_cast<volatile NHIRingDesc *>(txRingV);
    fRxRing = reinterpret_cast<volatile NHIRingDesc *>(rxRingV);
    fTxBufVirt = reinterpret_cast<uint8_t *>(txBufV);
    fRxBufVirt = reinterpret_cast<uint8_t *>(rxBufV);

    reprogramControlRings();
    return true;
}

// Exact match for Linux nhi_disable_interrupts() (drivers/thunderbolt/nhi.c):
// mask all ring interrupt bits, then read/clear ALL notify registers.
void OpenUSB4::nhiDisableInterruptsHardware() {
    if (!fBar0Base || fHopCount == 0 || fHopCount > 64) {
        return;
    }
    uint32_t intRegs = NHI_RING_INTERRUPT_REG_COUNT(fHopCount);
    for (uint32_t r = 0; r < intRegs; r++) {
        writeMMIO32(NHI_REG_RING_INTERRUPT_BASE + r * 4U, 0);
    }
    uint32_t notifyRegs = NHI_RING_NOTIFY_REG_COUNT(fHopCount);
    for (uint32_t r = 0; r < notifyRegs; r++) {
        (void)readMMIO32(NHI_REG_RING_NOTIFY_BASE + r * 4U);
    }
    (void)readMMIO32(NHI_REG_RING_INTERRUPT_BASE); // flush posted MMIO writes
}

void OpenUSB4::reprogramControlRings() {
    if (!fBar0Base || !fTxRing || !fRxRing) {
        return;
    }

    // Linux nhi_probe(): stop rings, then nhi_disable_interrupts()
    writeMMIO32(NHI_REG_TX_OPTIONS_BASE, 0);
    writeMMIO32(NHI_REG_RX_OPTIONS_BASE, 0);
    (void)readMMIO32(NHI_REG_TX_OPTIONS_BASE);
    nhiDisableInterruptsHardware();

    // Linux nhi_probe(): nhi_disable_interrupts() -> init_interrupts() before
    // any ring is started. Program throttling, DMA_MISC auto-clear, and all
    // ring INT_VEC_ALLOC entries (single-MSI fallback uses vector 0 for every
    // ring) before starting TX0/RX0, matching Linux ring_interrupt_active().
    (void)programRing0InterruptVector();

    // Linux tb_ctl_start(): start TX first (used to ack hotplug packets), then RX,
    // then submit posted RX descriptors (tb_ctl_rx_submit -> tb_ring_rx).
    bzero(const_cast<NHIRingDesc *>(fTxRing), CTRL_TX_RING_SIZE * sizeof(NHIRingDesc));
    bzero(const_cast<NHIRingDesc *>(fRxRing), CTRL_RX_RING_SIZE * sizeof(NHIRingDesc));
    fTxHead = 0;
    fTxTail = 0;
    fRxNext = 0; // ring->tail: first descriptor not consumed by host
    fRxCons = 0; // ring->head: first NOT posted descriptor

    // --- tb_ring_start(ctl->tx) ---
    writeMMIO32(NHI_REG_TX_RING_BASE + 0, static_cast<uint32_t>(fTxRingPhys & 0xffffffffULL));
    writeMMIO32(NHI_REG_TX_RING_BASE + 4, static_cast<uint32_t>(fTxRingPhys >> 32));
    writeMMIO32(NHI_REG_TX_RING_BASE + 8, 0); // cons=0, prod=0
    writeMMIO32(NHI_REG_TX_RING_BASE + 12, CTRL_TX_RING_SIZE);
    writeMMIO32(NHI_REG_TX_OPTIONS_BASE + 4, 0);
    writeMMIO32(NHI_REG_TX_OPTIONS_BASE + 0, NHI_RING_FLAG_ENABLE | NHI_RING_FLAG_RAW);

    // Keep TX0 interrupt masked (ensureControlTxSlot polls COMPLETED in RAM;
    // unmasking TX0 causes spurious MSIs on every control packet).
    programRingInterruptVector(0);

    // --- tb_ring_start(ctl->rx) ---
    writeMMIO32(NHI_REG_RX_RING_BASE + 0, static_cast<uint32_t>(fRxRingPhys & 0xffffffffULL));
    writeMMIO32(NHI_REG_RX_RING_BASE + 4, static_cast<uint32_t>(fRxRingPhys >> 32));
    writeMMIO32(NHI_REG_RX_RING_BASE + 8, 0);
    writeMMIO32(NHI_REG_RX_RING_BASE + 12, (CTRL_FRAME_SIZE << 16) | CTRL_RX_RING_SIZE);
    // Linux tb_ctl_alloc(): sof_mask=0xffff, eof_mask=0xffff -> 0xffffffff
    writeMMIO32(NHI_REG_RX_OPTIONS_BASE + 4, 0xffffffffU);
    writeMMIO32(NHI_REG_RX_OPTIONS_BASE + 0, NHI_RING_FLAG_ENABLE | NHI_RING_FLAG_RAW);

    // Program RX0 interrupt vector, but keep hardware ring interrupts MASKED
    // until enableInterruptsHardware() runs after synchronous enumeration/icmInit.
    // Unmasking RX0 here causes wake-time MSIs to steal cfgRead() responses!
    uint32_t rxBit = fHopCount;
    programRingInterruptVector(rxBit);
    publishHexProp("Stage2_RING_INT_MASK0_Init", readMMIO32(NHI_REG_RING_INTERRUPT_BASE), 32);

    // --- tb_ctl_rx_submit(): post RX descriptors and ring_iowrite_cons(head) ---
    // Linux ring_full(): ((head + 1) % size) == tail, so at most size - 1
    // descriptors may be posted at once. ring_write_descriptors() writes the
    // descriptor at head, advances head, then calls ring_iowrite_cons(ring, head).
    for (uint16_t i = 0; i < CTRL_RX_RING_SIZE - 1; i++) {
        fRxRing[fRxCons].phys = fRxBufPhys + static_cast<uint64_t>(fRxCons) * CTRL_FRAME_SIZE;
        fRxRing[fRxCons].meta = nhiMakeDescMeta(0, 0, 0, NHI_DESC_FLAG_POSTED | NHI_DESC_FLAG_INTERRUPT);
        fRxRing[fRxCons].time = 0;
        fRxCons = (fRxCons + 1) % CTRL_RX_RING_SIZE;
    }
    memoryBarrier();
    writeMMIO32(NHI_REG_RX_RING_BASE + 8, static_cast<uint32_t>(fRxCons));

    fRingsStarted = true;

    uint32_t txOptRead = readMMIO32(NHI_REG_TX_OPTIONS_BASE);
    uint32_t rxOptRead = readMMIO32(NHI_REG_RX_OPTIONS_BASE);
    uint32_t rxOpt4    = readMMIO32(NHI_REG_RX_OPTIONS_BASE + 4);
    uint32_t rxCpRead  = readMMIO32(NHI_REG_RX_RING_BASE + 8);
    LOG("initControlRings: started! TX0_OPT=0x%08x RX0_OPT=0x%08x RX0_OPT4=0x%08x RX_CP=0x%08x",
        txOptRead, rxOptRead, rxOpt4, rxCpRead);
    publishHexProp("Stage2_TX0_OPT", txOptRead, 32);
    publishHexProp("Stage2_RX0_OPT", rxOptRead, 32);
    publishHexProp("Stage2_RX0_OPT4", rxOpt4, 32);
    publishHexProp("Stage2_RX_CP_Init", rxCpRead, 32);
    publishHexProp("Stage2_TxRingPhys", fTxRingPhys, 64);
    publishHexProp("Stage2_RxRingPhys", fRxRingPhys, 64);
    publishHexProp("Stage2_TxBufPhys", fTxBufPhys, 64);
    publishHexProp("Stage2_RxBufPhys", fRxBufPhys, 64);
}

// Linux nhi_enable_int_throttling() + ring_interrupt_active()
// (drivers/thunderbolt/nhi.c). REG_INT_VEC_ALLOC_BASE holds 4 bits per ring
// interrupt index: TX interrupt_index = hop (0..hop_count-1), RX
// interrupt_index = hop + hop_count (hop_count..2*hop_count-1).
//
// In the single-MSI fallback Linux still has ring->irq > 0 (a valid Linux IRQ
// number) and ring->vector == 0, so ring_interrupt_active() runs for EVERY
// ring: it sets REG_DMA_MISC_INT_AUTO_CLEAR, clears/assigns that ring's
// INT_VEC_ALLOC field to vector 0, and writes REG_INT_THROTTLING_RATE[0] = 500.
//
// The previous version only programmed INT_VEC_ALLOC for control TX0/RX0 and
// never for TBIP TX1/RX1. On a cold boot the BIOS/firmware can leave stale
// non-zero vectors in those fields; then TBIP ring completions raise an MSI
// for the wrong vector and the handler only drains RX on some unrelated
// interrupt (~1s ping latency). Clearing all ring vector fields up front
// matches Linux and removes the cold-boot dependence on reset register state.
bool OpenUSB4::programRing0InterruptVector() {
    if (!fBar0Base || fHopCount == 0 || fHopCount > 64) {
        return false;
    }

    // Linux nhi_enable_int_throttling(): 128us / 256ns = 500 for all 16 vectors.
    for (uint32_t v = 0; v < 16; v++) {
        writeMMIO32(NHI_REG_INT_THROTTLING_RATE + v * 4U,
                    500U & NHI_REG_INT_THROTTLING_RATE_INTERVAL_MASK);
    }

    // Intel NHI has QUIRK_AUTO_CLEAR_INT: REG_DMA_MISC bit2 must be set so
    // reading REG_RING_NOTIFY_BASE actually clears the status bits. Linux does
    // this for every ring with an IRQ assigned, including single-MSI vector 0.
    uint32_t dmaMisc = readMMIO32(NHI_REG_DMA_MISC);
    if (!(dmaMisc & NHI_REG_DMA_MISC_INT_AUTO_CLEAR)) {
        writeMMIO32(NHI_REG_DMA_MISC, dmaMisc | NHI_REG_DMA_MISC_INT_AUTO_CLEAR);
    }

    // One INT_VEC_ALLOC dword holds 8 four-bit interrupt indices, so BAR0
    // covers 8 * 8 = 64 interrupt indices (2 * hop_count for hop_count <= 32).
    uint32_t indexCount = 2U * fHopCount;
    if (indexCount > 64U) {
        indexCount = 64U;
    }
    for (uint32_t interruptIndex = 0; interruptIndex < indexCount; interruptIndex++) {
        programRingInterruptVector(interruptIndex);
    }
    (void)readMMIO32(NHI_REG_RING_INTERRUPT_BASE); // flush posted MMIO writes

    publishHexProp("Stage2_DMA_MISC_After", readMMIO32(NHI_REG_DMA_MISC), 32);
    publishHexProp("Stage2_INT_VEC0", readMMIO32(NHI_REG_INT_VEC_ALLOC_BASE), 32);
    publishHexProp("Stage2_INT_VEC1", readMMIO32(NHI_REG_INT_VEC_ALLOC_BASE + 4), 32);
    publishHexProp("Stage2_INT_VEC_Throttle", readMMIO32(NHI_REG_INT_THROTTLING_RATE), 32);
    return true;
}

// Exact equivalent of Linux ring_interrupt_active(ring, true) when ring->irq > 0
// (nhi.c:104-143), called for each ring as it is started (control rings and
// TBIP data rings). Keeps auto-clear, the ring's MSI vector assignment, and
// its vector's interrupt throttling consistent with Linux for every ring.
void OpenUSB4::programRingInterruptVector(uint32_t interruptIndex) {
    if (!fBar0Base || interruptIndex >= 64U) {
        return;
    }
    uint32_t dmaMisc = readMMIO32(NHI_REG_DMA_MISC);
    if (!(dmaMisc & NHI_REG_DMA_MISC_INT_AUTO_CLEAR)) {
        writeMMIO32(NHI_REG_DMA_MISC, dmaMisc | NHI_REG_DMA_MISC_INT_AUTO_CLEAR);
    }

    uint32_t off = NHI_REG_INT_VEC_ALLOC_BASE +
                   (interruptIndex / NHI_REG_INT_VEC_ALLOC_REGS) * 4U;
    uint32_t shift = (interruptIndex % NHI_REG_INT_VEC_ALLOC_REGS) * NHI_REG_INT_VEC_ALLOC_BITS;
    uint32_t val = readMMIO32(off);
    val &= ~(NHI_REG_INT_VEC_ALLOC_MASK << shift);
    val |= ((static_cast<uint32_t>(fIcmMsiVector) & NHI_REG_INT_VEC_ALLOC_MASK) << shift);
    writeMMIO32(off, val);

    // Linux indexes throttling by ring->vector (0 for the single-MSI case).
    writeMMIO32(NHI_REG_INT_THROTTLING_RATE +
                static_cast<uint32_t>(fIcmMsiVector) * 4U,
                500U & NHI_REG_INT_THROTTLING_RATE_INTERVAL_MASK);
}

// Linux nhi_mailbox_cmd(): write INMAIL_DATA then set OP_REQUEST|cmd in INMAIL_CMD,
// poll until firmware clears OP_REQUEST (500 ms timeout). Required by ICM firmware
// in NHI_FW_CM_MODE (OPMODE=3) before it will answer control ring packets.
bool OpenUSB4::nhiMailboxCmd(uint8_t cmd, uint32_t data) {
    if (!fBar0Base) {
        return false;
    }

    writeMMIO32(NHI_REG_INMAIL_DATA, data);
    uint32_t val = readMMIO32(NHI_REG_INMAIL_CMD);
    val &= ~(NHI_REG_INMAIL_CMD_MASK | NHI_REG_INMAIL_ERROR);
    val |= NHI_REG_INMAIL_OP_REQUEST | cmd;
    writeMMIO32(NHI_REG_INMAIL_CMD, val);

    for (uint32_t i = 0; i < 50; i++) {
        val = readMMIO32(NHI_REG_INMAIL_CMD);
        if (!(val & NHI_REG_INMAIL_OP_REQUEST)) {
            publishHexProp("Stage2_Inmail_Cmd_After", val, 32);
            LOG("Mailbox: cmd=0x%02x data=0x%08x done (inmail=0x%08x)", cmd, data, val);
            return (val & NHI_REG_INMAIL_ERROR) == 0;
        }
        IOSleep(10);
    }
    publishHexProp("Stage2_Inmail_Cmd_After", val, 32);
    LOG("Mailbox: cmd=0x%02x timeout (inmail=0x%08x)", cmd, val);
    return false;
}

// Linux pci.c:icl_nhi_lc_mailbox_cmd() + icl_nhi_lc_mailbox_cmd_complete().
// The Ice Lake+/Tiger Lake LC (LifeCycle) controller has a separate mailbox in
// PCI config space: write (cmd << 1) | VALID to VS_CAP_19, wait for DONE in
// VS_CAP_18, then clear VALID. On S3 suspend Linux sends ICL_LC_GO2SX so the
// firmware preserves its state across the sleep transition; without it, the
// firmware can lose the XDomain context and no re-plug can recover the control
// channel until a full reboot.
bool OpenUSB4::iclNhiLcMailboxCmd(uint8_t cmd) {
    if (!fPCIDevice) {
        return false;
    }
    uint32_t out = (static_cast<uint32_t>(cmd) << VS_CAP_19_CMD_SHIFT) & VS_CAP_19_CMD_MASK;
    fPCIDevice->configWrite32(NHI_CFG_VS_CAP_19, out | VS_CAP_19_VALID);

    for (uint32_t i = 0; i < ICL_LC_MAILBOX_TIMEOUT_MS / 10U; i++) {
        uint32_t sts = fPCIDevice->configRead32(NHI_CFG_VS_CAP_18);
        if (sts & VS_CAP_18_DONE) {
            fPCIDevice->configWrite32(NHI_CFG_VS_CAP_19, 0); // clear VALID
            publishHexProp("Stage5_LC_Mailbox_18", sts, 32);
            LOG("LC Mailbox: cmd=0x%02x done (VS_CAP_18=0x%08x)", cmd, sts);
            return true;
        }
        IOSleep(10);
    }
    fPCIDevice->configWrite32(NHI_CFG_VS_CAP_19, 0);
    publishHexProp("Stage5_LC_Mailbox_18", fPCIDevice->configRead32(NHI_CFG_VS_CAP_18), 32);
    LOG("LC Mailbox: cmd=0x%02x timeout", cmd);
    return false;
}

// Linux icm.c:icm_complete() + icm_rescan_work(): re-send ICM_DRIVER_READY so
// firmware re-reports the current switch/XDomain topology. Firmware emits
// ICM_EVENT_XDOMAIN_CONNECTED only once when a link is established, so a cold
// boot with the cable already attached (or a resume) can silently miss that
// event; this one-shot rescan reconciles driver state with the firmware.
void OpenUSB4::icmRescan() {
    if (!fRingsStarted || !fBar0Base || fSleeping) {
        return;
    }
    uint32_t fwSts = readMMIO32(NHI_REG_FW_STS);
    if (!(fwSts & NHI_REG_FW_STS_ICM_EN)) {
        return; // SW CM platform, no ICM firmware handshake
    }
    // A second ICM_DRIVER_READY makes firmware re-emit XDOMAIN_CONNECTED.
    // Once we have either started the TBIP data rings OR already dispatched an
    // XDOMAIN_CONNECTED event (fXdUp), re-sending it would only re-trigger the
    // XDomain event and disturb the in-flight two-way TBIP_LOGIN handshake
    // (Linux icm_rescan_work() only reconciles stale devices, it never
    // re-emits an already-established XDomain). Only rescan when we have
    // neither an active data path nor a dispatched XDomain event, i.e. the
    // cold-boot notification was genuinely missed.
    if (fNetRingStarted || fXdUp) {
        setProperty("Stage2_ICM_Rescan", "skipped_link_up");
        return;
    }
    (void)drainRxRing();
    if (icmDriverReady()) {
        fIcmMode = true;
        setProperty("Stage2_ICM_Rescan", "driver_ready_ok");
        // Process DEVICE_CONNECTED / XDOMAIN_CONNECTED re-emitted by firmware.
        (void)drainRxRing();
    } else {
        setProperty("Stage2_ICM_Rescan", "driver_ready_timeout");
    }
}

// Targeted Stage 2 diagnostics: verify DMA/BusMaster, interrupt unmask/notify,
// ring producer/consumer and first RX descriptor after TX packets have been sent.
void OpenUSB4::publishStage2Diag(const char *tag) {
    if (!fPCIDevice || !fBar0Base) {
        return;
    }
    char key[64];
    auto pub = [&](const char *suffix, uint64_t val, unsigned int bits) {
        snprintf(key, sizeof(key), "Stage2_%s_%s", tag, suffix);
        publishHexProp(key, val, bits);
    };

    pub("PCI_CMD", fPCIDevice->configRead16(kIOPCIConfigCommand), 16);
    pub("DMA_MISC", readMMIO32(NHI_REG_DMA_MISC), 32);
    pub("INT_MASK0", readMMIO32(NHI_REG_RING_INTERRUPT_BASE), 32);
    pub("INT_VEC0", readMMIO32(NHI_REG_INT_VEC_ALLOC_BASE), 32);
    pub("RING_NOTIFY0", readMMIO32(NHI_REG_RING_NOTIFY_BASE), 32);
    pub("RING_NOTIFY1", readMMIO32(NHI_REG_RING_NOTIFY_BASE + 4), 32);
    pub("TX_CP", readMMIO32(NHI_REG_TX_RING_BASE + 8), 32);
    pub("RX_CP", readMMIO32(NHI_REG_RX_RING_BASE + 8), 32);
    pub("INMAIL_CMD", readMMIO32(NHI_REG_INMAIL_CMD), 32);
    pub("OUTMAIL_CMD", readMMIO32(NHI_REG_OUTMAIL_CMD), 32);
    pub("FW_STS", readMMIO32(NHI_REG_FW_STS), 32);
    pub("IRQ_Count", static_cast<uint64_t>(fIrqCount), 32);
    pub("RX_Head", fRxCons, 16);
    pub("RX_Tail", fRxNext, 16);
    pub("TX_Head", fTxHead, 16);
    if (fRxRing) {
        pub("RX0_Desc_Meta", fRxRing[0].meta, 32);
    }
}

void OpenUSB4::stopControlRings() {
    if (fBar0Base && fRingsStarted) {
        writeMMIO32(NHI_REG_TX_OPTIONS_BASE, 0);
        writeMMIO32(NHI_REG_RX_OPTIONS_BASE, 0);
        (void)readMMIO32(NHI_REG_TX_OPTIONS_BASE);
        IOSleep(10);
    }
    fRingsStarted = false;

    if (fTxRingDescMem) { fTxRingDescMem->complete(kIODirectionInOut); OSSafeReleaseNULL(fTxRingDescMem); }
    if (fRxRingDescMem) { fRxRingDescMem->complete(kIODirectionInOut); OSSafeReleaseNULL(fRxRingDescMem); }
    if (fTxBufMem)      { fTxBufMem->complete(kIODirectionInOut);      OSSafeReleaseNULL(fTxBufMem); }
    if (fRxBufMem)      { fRxBufMem->complete(kIODirectionInOut);      OSSafeReleaseNULL(fRxBufMem); }

    fTxRing = nullptr;
    fRxRing = nullptr;
    fTxBufVirt = nullptr;
    fRxBufVirt = nullptr;
}

bool OpenUSB4::ensureControlTxSlot() {
    if (!fTxRing) {
        return false;
    }
    for (int tries = 0; tries < 50; tries++) {
        while (fTxTail != fTxHead) {
            uint32_t meta = fTxRing[fTxTail].meta;
            if (nhiDescFlags(meta) & NHI_DESC_FLAG_COMPLETED) {
                fTxTail = (fTxTail + 1) % CTRL_TX_RING_SIZE;
            } else {
                break;
            }
        }
        if (((fTxHead + 1) % CTRL_TX_RING_SIZE) != fTxTail) {
            return true;
        }
        IOSleep(1);
    }
    return false;
}

bool OpenUSB4::txControlPacket(uint8_t pdf, const uint32_t *beWords, uint32_t wordCount) {
    if (!fRingsStarted || !beWords || wordCount == 0 || (wordCount + 1) * 4 > CTRL_FRAME_SIZE) {
        return false;
    }
    if (!ensureControlTxSlot()) {
        LOG("txControlPacket: TX ring full (pdf=%u)", pdf);
        return false;
    }

    uint16_t slot = fTxHead;
    uint8_t *buf = fTxBufVirt + static_cast<size_t>(slot) * CTRL_FRAME_SIZE;
    uint32_t payloadBytes = wordCount * 4;

    memcpy(buf, beWords, payloadBytes);
    uint32_t crc = usb4Crc32c(buf, payloadBytes);
    uint32_t crcBe = OSSwapHostToBigInt32(crc);
    memcpy(buf + payloadBytes, &crcBe, 4);

    uint32_t totalBytes = payloadBytes + 4;
    uint8_t sofVal = fUseZeroSof ? 0 : pdf;

    if (slot == 0 && payloadBytes == 12) {
        char pktHex[64];
        snprintf(pktHex, sizeof(pktHex), "%02x%02x%02x%02x %02x%02x%02x%02x %02x%02x%02x%02x %02x%02x%02x%02x",
                 buf[0], buf[1], buf[2], buf[3], buf[4], buf[5], buf[6], buf[7],
                 buf[8], buf[9], buf[10], buf[11], buf[12], buf[13], buf[14], buf[15]);
        setProperty("Stage2_TxPkt0", pktHex);
    }

    fTxRing[slot].phys = fTxBufPhys + static_cast<uint64_t>(slot) * CTRL_FRAME_SIZE;
    fTxRing[slot].time = 0;
    // Omit NHI_DESC_FLAG_INTERRUPT on control TX0 to avoid spurious MSIs (TX
    // completion is reclaimed by polling COMPLETED in ensureControlTxSlot()).
    fTxRing[slot].meta = nhiMakeDescMeta(totalBytes, pdf, sofVal,
                                         NHI_DESC_FLAG_POSTED);
    memoryBarrier();

    fTxHead = (fTxHead + 1) % CTRL_TX_RING_SIZE;
    // 32-bit aligned MMIO write: upper 16 bits = TX producer index (matching Linux ring_iowrite_prod)
    writeMMIO32(NHI_REG_TX_RING_BASE + 8, static_cast<uint32_t>(fTxHead) << 16);
    return true;
}

// Linux icm_request() + tb_ctl_tx(): send TB_CFG_PKG_ICM_CMD (PDF=11) with CRC32C
// and collect TB_CFG_PKG_ICM_RESP (PDF=12) packets matching hdr.code.
bool OpenUSB4::icmRequest(const uint8_t *reqBytes, uint32_t reqLen,
                          uint8_t *respBuf, uint32_t respBufCap,
                          uint32_t *outRespLen, uint8_t expectedCode,
                          uint32_t timeoutMs) {
    if (!fRingsStarted || !fTxRing || !fRxRing || !reqBytes ||
        reqLen == 0 || (reqLen % 4) != 0 || (reqLen + 4) > CTRL_FRAME_SIZE) {
        return false;
    }
    if (respBuf && respBufCap == 0) {
        return false;
    }

    uint8_t lastPdf = 0;
    uint8_t lastCode = 0;
    uint32_t lastLen = 0;

    // Wire encode exactly like Linux tb_ctl_tx(): host-order struct bytes are
    // byte-swapped per 32-bit word (e.g. ICM_DRIVER_READY {0x03,0,0,0} becomes
    // 00 00 00 03 on the wire), then CRC32C is computed over the swapped bytes.
    uint8_t wireReq[CTRL_FRAME_SIZE];
    memcpy(wireReq, reqBytes, reqLen);
    usb4SwapDwords(wireReq, reqLen);
    uint32_t wireCrcBe = OSSwapHostToBigInt32(usb4Crc32c(wireReq, reqLen));

    {
        char wireHex[32];
        snprintf(wireHex, sizeof(wireHex), "%02x%02x%02x%02x%02x%02x%02x%02x",
                 wireReq[0], wireReq[1], wireReq[2], wireReq[3],
                 reqLen > 4 ? wireReq[4] : 0, reqLen > 5 ? wireReq[5] : 0,
                 reqLen > 6 ? wireReq[6] : 0, reqLen > 7 ? wireReq[7] : 0);
        setProperty("Stage2_ICM_TxWire", wireHex);
    }

    for (uint32_t attempt = 0; attempt < 3; attempt++) {
        if (!ensureControlTxSlot()) {
            LOG("ICM: TX ring full");
            break;
        }
        uint16_t slot = fTxHead;
        uint8_t *buf = fTxBufVirt + static_cast<size_t>(slot) * CTRL_FRAME_SIZE;
        memcpy(buf, wireReq, reqLen);
        memcpy(buf + reqLen, &wireCrcBe, 4);

        fTxRing[slot].phys = fTxBufPhys + static_cast<uint64_t>(slot) * CTRL_FRAME_SIZE;
        fTxRing[slot].time = 0;
        // Linux tb_ring_tx(): SOF = EOF = PDF, flags = POSTED | INTERRUPT
        fTxRing[slot].meta = nhiMakeDescMeta(reqLen + 4, kUSB4PkgIcmCmd, kUSB4PkgIcmCmd,
                                             NHI_DESC_FLAG_POSTED | NHI_DESC_FLAG_INTERRUPT);
        memoryBarrier();

        fTxHead = (fTxHead + 1) % CTRL_TX_RING_SIZE;
        writeMMIO32(NHI_REG_TX_RING_BASE + 8, static_cast<uint32_t>(fTxHead) << 16);
        LOG("ICM: CMD code=0x%02x len=%u attempt=%u/%u",
            reqBytes[0], reqLen, attempt + 1, 3);

        uint32_t gotPackets = 0;
        uint32_t totalPackets = 1;
        uint32_t elapsed = 0;
        for (; elapsed < timeoutMs; elapsed++) {
            memoryBarrier();
            uint32_t meta = fRxRing[fRxNext].meta;
            if (!(nhiDescFlags(meta) & NHI_DESC_FLAG_COMPLETED)) {
                IOSleep(1);
                continue;
            }
            uint16_t idx = fRxNext;
            fRxNext = (fRxNext + 1) % CTRL_RX_RING_SIZE;
            uint32_t len = nhiDescLength(meta);
            uint8_t pdf = nhiDescEOF(meta);
            const uint8_t *rxBuf = fRxBufVirt + static_cast<size_t>(idx) * CTRL_FRAME_SIZE;
            lastPdf = pdf;
            lastLen = len;

            // Linux tb_ctl_rx_callback(): subtract the 4-byte checksum, then
            // be32_to_cpu_array() the whole frame before parsing struct fields.
            // Note Linux deliberately does NOT verify the checksum for
            // TB_CFG_PKG_ICM_EVENT / TB_CFG_PKG_ICM_RESP (switch default), so do
            // not reject ICM frames on CRC mismatch.
            bool validShape = (len >= 8 && (len % 4) == 0 && len <= CTRL_FRAME_SIZE);
            bool crcOk = false;
            if (validShape) {
                uint32_t calcCrc = usb4Crc32c(rxBuf, len - 4);
                uint32_t pktCrc = 0;
                memcpy(&pktCrc, rxBuf + len - 4, 4);
                pktCrc = OSSwapBigToHostInt32(pktCrc);
                crcOk = (calcCrc == pktCrc);
            }
            uint8_t hostPkt[CTRL_FRAME_SIZE];
            uint32_t payloadLen = validShape ? (len - 4) : 0;
            if (validShape) {
                memcpy(hostPkt, rxBuf, payloadLen);
                usb4SwapDwords(hostPkt, payloadLen);
                lastCode = hostPkt[0];
            } else {
                lastCode = 0;
            }
            {
                char crcDiag[64];
                snprintf(crcDiag, sizeof(crcDiag), "pdf=%u len=%u crcMatch=%u code=0x%02x",
                         pdf, len, crcOk ? 1 : 0, lastCode);
                setProperty("Stage2_ICM_RxDiag", crcDiag);
            }

            if (validShape && pdf == kUSB4PkgIcmResp &&
                hostPkt[0] == expectedCode) {
                uint8_t packetId = hostPkt[2];
                uint8_t pktTotal = hostPkt[3] ? hostPkt[3] : 1;
                if (pktTotal > 16) {
                    pktTotal = 16;
                }
                if (gotPackets == 0) {
                    totalPackets = pktTotal;
                }
                if (respBuf && packetId < 16 && respBufCap >= 256 &&
                    (static_cast<uint32_t>(packetId) + 1) * respBufCap <= 16 * 256) {
                    // Multi-packet response buffer: indexed by packet_id (Linux icm_copy)
                    uint32_t copyLen = payloadLen < respBufCap ? payloadLen : respBufCap;
                    memcpy(respBuf + static_cast<size_t>(packetId) * respBufCap,
                           hostPkt, copyLen);
                } else if (respBuf && packetId == 0) {
                    uint32_t copyLen = payloadLen < respBufCap ? payloadLen : respBufCap;
                    memcpy(respBuf, hostPkt, copyLen);
                }
                if (outRespLen && packetId + 1 == totalPackets) {
                    *outRespLen = totalPackets;
                }
                gotPackets++;
                repostRxSlot(idx);
                if (gotPackets >= totalPackets) {
                    char val[64];
                    snprintf(val, sizeof(val), "ok code=0x%02x flags=0x%02x pkts=%u len=%u",
                             hostPkt[0], hostPkt[1], gotPackets, len);
                    setProperty("Stage2_ICM_LastResp", val);
                    LOG("ICM: RESP %s", val);
                    return true;
                }
                continue;
            }
            // Asynchronous ICM event or unrelated packet: record it here but do
            // not dispatch while icmRequest() owns the control ring (the event
            // handler may issue its own ICM_CMD request and re-enter us).
            if (validShape && pdf == kUSB4PkgIcmEvent) {
                char evt[64];
                snprintf(evt, sizeof(evt), "code=0x%02x words=%u", hostPkt[0], payloadLen / 4);
                setProperty("Stage2_LastICMEvent", evt);
                LOG("ICM: deferred event %s", evt);
                enqueueIcmEvent(hostPkt, payloadLen);
            } else {
                LOG("ICM: async rx pdf=%u len=%u crc=%u code=0x%02x",
                    pdf, len, crcOk ? 1 : 0, lastCode);
            }
            repostRxSlot(idx);
        }
        char attemptStr[32];
        snprintf(attemptStr, sizeof(attemptStr), "attempt %u/%u", attempt + 1, 3);
        setProperty("Stage2_ICM_Attempts", attemptStr);
    }

    publishHexProp("Stage2_ICM_TX_CP", readMMIO32(NHI_REG_TX_RING_BASE + 8), 32);
    publishHexProp("Stage2_ICM_RX_CP", readMMIO32(NHI_REG_RX_RING_BASE + 8), 32);
    char diag[96];
    snprintf(diag, sizeof(diag), "timeout last_rx pdf=%u len=%u code=0x%02x",
             lastPdf, lastLen, lastCode);
    setProperty("Stage2_ICM_LastResp", diag);
    LOG("ICM: request code=0x%02x timeout (%s)", expectedCode, diag);
    return false;
}

// Linux icm_icl_driver_ready(): struct icm_pkg_driver_ready (4 bytes) gets
// CRC32C appended by tb_ctl_tx(); reply is struct icm_tr_pkg_driver_ready_response.
bool OpenUSB4::icmDriverReady() {
    uint8_t req[4] = { USB4_ICM_DRIVER_READY, 0, 0, 0 };
    uint8_t resp[16] = {0};
    uint32_t respLen = 0;

    if (!icmRequest(req, sizeof(req), resp, sizeof(resp), &respLen,
                    USB4_ICM_DRIVER_READY, 6500)) {
        setProperty("Stage2_ICM_DriverReady", "timeout");
        publishStage2Diag("ICM_Fail");
        return false;
    }
    if (resp[1] & USB4_ICM_FLAGS_ERROR) {
        setProperty("Stage2_ICM_DriverReady", "fw_error");
        return false;
    }

    // struct icm_tr_pkg_driver_ready_response: hdr[4], reserved1[2], info[2],
    // nvm_version[4], device_id[2], reserved2[2]
    uint16_t info = static_cast<uint16_t>(static_cast<uint16_t>(resp[6]) |
                                          (static_cast<uint16_t>(resp[7]) << 8));
    uint16_t devId = static_cast<uint16_t>(static_cast<uint16_t>(resp[12]) |
                                           (static_cast<uint16_t>(resp[13]) << 8));
    fIcmSecurityLevel = static_cast<uint16_t>(info & USB4_ICM_TR_INFO_SLEVEL_MASK);
    fIcmProtoVersion  = static_cast<uint8_t>((info & USB4_ICM_TR_INFO_PROTO_VERSION_MASK)
                                           >> USB4_ICM_TR_INFO_PROTO_VERSION_SHIFT);
    char val[96];
    snprintf(val, sizeof(val),
             "ok flags=0x%02x slevel=%u proto=%u nvm=0x%02x%02x%02x%02x did=0x%04x",
             resp[1], fIcmSecurityLevel, fIcmProtoVersion,
             resp[8], resp[9], resp[10], resp[11], devId);
    setProperty("Stage2_ICM_DriverReady", val);
    LOG("ICM: driver ready accepted (%s)", val);
    return true;
}

// Queue an ICM event (host-order bytes, same layout as icmRequest()'s hostPkt)
// for dispatch once the host router / control ring ownership is established.
void OpenUSB4::enqueueIcmEvent(const uint8_t *hostPkt, uint32_t payloadLen) {
    if (!hostPkt || payloadLen == 0 || payloadLen > sizeof(fDeferredIcmQueue[0])) {
        return;
    }
    uint8_t next = static_cast<uint8_t>((fDeferredIcmHead + 1) % kDeferredIcmQueueSize);
    if (next != fDeferredIcmTail) {
        memcpy(fDeferredIcmQueue[fDeferredIcmHead], hostPkt, payloadLen);
        fDeferredIcmQueueLen[fDeferredIcmHead] = payloadLen;
        fDeferredIcmHead = next;
    } else {
        LOG("ICM: deferred event queue full, dropping code=0x%02x", hostPkt[0]);
    }
}

// Linux drivers/thunderbolt/icm.c:icm_reset_phy_port() (lines 1889-1955),
// called by icm_firmware_init() before __icm_driver_ready(). Linux reaches
// PHY_PORT_CS1 through the upstream PCIe port's PCIe2CIO mailbox; on Tiger
// Lake icm->upstream_port is NULL so Linux skips it, but the underlying
// TB_CFG_PORT registers (null port pairs 1/2 and 3/4) are identical and can
// be accessed over our live control ring with cfgRead()/cfgWrite().
//
// On a cold boot with the cable already attached, BIOS/ICM firmware has
// already trained the link and created its XDomain before our RX ring has
// descriptors posted, so it has no fresh XDOMAIN_CONNECTED event to report.
// Toggling PHY_PORT_CS1_LINK_DISABLE forces the same physical link retrain as
// a manual cable replug, so the firmware re-emits DEVICE_CONNECTED and
// XDOMAIN_CONNECTED once we are ready to receive them.
bool OpenUSB4::icmResetPhyPort(uint8_t phyPort) {
    uint8_t port0 = phyPort ? 3 : 1;
    uint8_t port1 = phyPort ? 4 : 2;
    uint32_t val0 = 0, val1 = 0;
    char key[48], diag[128];
    snprintf(key, sizeof(key), "Stage2_ICM_PhyPort%uReset", phyPort);

    // Read link status of both null ports belonging to a single physical port.
    if (!cfgRead(0, kUSB4SpacePort, port0, PHY_PORT_CS1, 1, &val0, 120) ||
        !cfgRead(0, kUSB4SpacePort, port1, PHY_PORT_CS1, 1, &val1, 120)) {
        snprintf(diag, sizeof(diag), "read_fail p%u/p%u", port0, port1);
        setProperty(key, diag);
        return false;
    }
    uint32_t state0 = (val0 & PHY_PORT_CS1_LINK_STATE_MASK) >> PHY_PORT_CS1_LINK_STATE_SHIFT;
    uint32_t state1 = (val1 & PHY_PORT_CS1_LINK_STATE_MASK) >> PHY_PORT_CS1_LINK_STATE_SHIFT;
    snprintf(diag, sizeof(diag), "p%u=%u p%u=%u cs1=0x%08x/0x%08x",
             port0, state0, port1, state1, val0, val1);
    setProperty(key, diag);
    LOG("ICM: phyPort%u pre-reset %s", phyPort, diag);

    // Only both-UP links need a retrain (cable attached before driver loaded).
    if (state0 != TB_PORT_UP || state1 != TB_PORT_UP) {
        return true;
    }

    val0 |= PHY_PORT_CS1_LINK_DISABLE;
    if (!cfgWrite(0, kUSB4SpacePort, port0, PHY_PORT_CS1, 1, &val0, 120)) {
        setProperty(key, "disable_p0_fail");
        return false;
    }
    val1 |= PHY_PORT_CS1_LINK_DISABLE;
    if (!cfgWrite(0, kUSB4SpacePort, port1, PHY_PORT_CS1, 1, &val1, 120)) {
        setProperty(key, "disable_p1_fail");
        return false;
    }

    // Linux usleep_range(10, 100): let the physical link go down first.
    IOSleep(1);

    // Linux re-reads both registers before clearing LINK_DISABLE.
    if (!cfgRead(0, kUSB4SpacePort, port0, PHY_PORT_CS1, 1, &val0, 120) ||
        !cfgRead(0, kUSB4SpacePort, port1, PHY_PORT_CS1, 1, &val1, 120)) {
        setProperty(key, "reread_fail");
        return false;
    }
    val0 &= ~PHY_PORT_CS1_LINK_DISABLE;
    if (!cfgWrite(0, kUSB4SpacePort, port0, PHY_PORT_CS1, 1, &val0, 120)) {
        setProperty(key, "enable_p0_fail");
        return false;
    }
    val1 &= ~PHY_PORT_CS1_LINK_DISABLE;
    if (!cfgWrite(0, kUSB4SpacePort, port1, PHY_PORT_CS1, 1, &val1, 120)) {
        setProperty(key, "enable_p1_fail");
        return false;
    }
    // A link that was already UP when the driver loaded means BIOS/ICM firmware
    // pre-built the XDomain before we were ready to receive its notifications.
    // Flag this so xdomainOnConnect() can send a single TBIP_LOGOUT to reset
    // the peer's login state (Linux tbnet_shutdown() equivalent).
    fColdBootPretrainedLink = true;
    setProperty("Stage2_ICM_ColdBootPretrained", "yes");
    setProperty(key, "retrained");
    LOG("ICM: phyPort%u link retrained", phyPort);
    return true;
}

// Linux icm_firmware_init(): reset port0 (1,2) then port1 (3,4); failures are
// only warnings there, and we likewise continue with the handshake.
void OpenUSB4::icmResetConnectedPhyPorts() {
    (void)icmResetPhyPort(0);
    (void)icmResetPhyPort(1);
}

// Linux __icm_driver_ready(): after ICM_DRIVER_READY succeeds, poll the root
// switch config space until the firmware opens it to TB_CFG_PKG_READ.
bool OpenUSB4::icmInit() {
    if (!fRingsStarted || !fBar0Base) {
        return false;
    }
    // Linux icm_tgl_is_supported() / icm_firmware_start(): wait for
    // REG_FW_STS_NVM_AUTH_DONE before expecting ICM_DRIVER_READY to work.
    // On a cold boot with a cable attached, NVM auth can still be in flight
    // when our kext starts; sending the handshake too early loses the boot-time
    // XDOMAIN_CONNECTED notification.
    uint32_t fwSts = readMMIO32(NHI_REG_FW_STS);
    for (int i = 0; i < 100 && !(fwSts & NHI_REG_FW_STS_NVM_AUTH); i++) {
        IOSleep(1);
        fwSts = readMMIO32(NHI_REG_FW_STS);
    }
    publishHexProp("Stage2_ICM_FW_STS", fwSts, 32);
    setProperty("Stage2_ICM_NVM_Auth",
                (fwSts & NHI_REG_FW_STS_NVM_AUTH) ? "done" : "pending");
    if (!(fwSts & NHI_REG_FW_STS_ICM_EN)) {
        setProperty("Stage2_ICM_Mode", "sw_cm");
        return false;
    }
    fIcmMode = false;
    setProperty("Stage2_ICM_Mode", "firmware_icm");
    // Linux tb_domain_add() holds tb->lock from tb_ctl_start() through
    // icm_start() (root switch + ports enumerated); ICM event work is queued
    // but not dispatched until that lock is released. Mirror that ordering so
    // a boot-time XDOMAIN_CONNECTED cannot be handled before the host router
    // exists in our driver state.
    fIcmEventsBlocked = true;

    // Linux icm_firmware_init(): reset already-UP physical links once before
    // sending ICM_DRIVER_READY so cold-boot pre-trained links retrain and
    // re-emit XDOMAIN_CONNECTED. Linux icm_complete() (resume) does not do
    // this, hence the one-shot flag.
    if (!fIcmPhyPortResetDone) {
        fIcmPhyPortResetDone = true;
        icmResetConnectedPhyPorts();
    }
    if (!icmDriverReady()) {
        // Even if this attempt failed, let the one-shot rescan retry once the
        // firmware finishes coming up.
        fIcmRescanPending = true;
        return false;
    }
    fIcmMode = true;
    // Dispatch of queued ICM events is deferred until enumerateHostRouterICM()
    // has completed (the Linux tb->lock release point).

    fUseZeroSof = false; // Linux tb_ctl_tx() uses SOF = PDF
    uint32_t tmp = 0;
    for (int i = 0; i < 50; i++) {
        if (cfgRead(0, kUSB4SpaceSwitch, 0, 0, 1, &tmp, 100)) {
            setProperty("Stage2_ICM_RootSwitch", "readable");
            LOG("ICM: root switch config space accessible (sw0=0x%08x)", tmp);
            // Linux icm_rescan_work(): one-shot re-handshake on the first boot
            // settle tick so a boot-time XDOMAIN event emitted before our RX
            // ring was live is re-reported by the firmware.
            fIcmRescanPending = true;
            return true;
        }
        IOSleep(50);
    }
    setProperty("Stage2_ICM_RootSwitch", "timeout");
    fIcmRescanPending = true;
    return false;
}

// Process all ICM events that arrived while icmRequest() owned the control
// ring, in FIFO order. Advance the tail before dispatch because icmHandleEvent()
// may issue its own icmRequest() and enqueue further events.
void OpenUSB4::dispatchDeferredIcmEvent() {
    while (fDeferredIcmTail != fDeferredIcmHead) {
        uint8_t idx = fDeferredIcmTail;
        uint32_t len = fDeferredIcmQueueLen[idx];
        fDeferredIcmTail = static_cast<uint8_t>((fDeferredIcmTail + 1) % kDeferredIcmQueueSize);
        fDeferredIcmQueueLen[idx] = 0;
        if (len < 8 || (len % 4) != 0) {
            continue;
        }
        uint32_t words[CTRL_FRAME_SIZE / 4];
        uint32_t n = len / 4;
        if (n > CTRL_FRAME_SIZE / 4) {
            n = CTRL_FRAME_SIZE / 4;
        }
        memcpy(words, fDeferredIcmQueue[idx], n * 4);
        icmHandleEvent(words, n);
    }
}

// Linux icm_tr_approve_switch(): ICM_APPROVE_DEVICE (code=0x04), payload is
// struct icm_tr_pkg_approve_device (32 bytes). Fields are host-order here;
// icmRequest() performs the wire dword swap like Linux tb_ctl_tx().
bool OpenUSB4::icmApproveDevice(const uint8_t *hostUuid, uint32_t routeHi,
                                uint32_t routeLo, uint8_t connectionId) {
    uint8_t req[32] = {0};
    req[0] = USB4_ICM_APPROVE_DEVICE;
    if (hostUuid) {
        memcpy(req + 4, hostUuid, 16);
    }
    memcpy(req + 20, &routeHi, 4);
    memcpy(req + 24, &routeLo, 4);
    req[28] = connectionId;

    uint8_t resp[32] = {0};
    uint32_t respLen = 0;
    if (!icmRequest(req, sizeof(req), resp, sizeof(resp), &respLen,
                    USB4_ICM_APPROVE_DEVICE, 10000)) {
        return false;
    }
    if (resp[1] & USB4_ICM_FLAGS_ERROR) {
        LOG("ICM: approve device rejected (flags=0x%02x)", resp[1]);
        return false;
    }
    setProperty("Stage2_ICM_ApproveDevice", "ok");
    return true;
}

// Linux icm_handle_notification(): dispatch ICM_EVENT packets (PDF=10).
// hostWords are already host-order (dword-swapped from the wire), matching
// pkg->buffer after Linux be32_to_cpu_array().
void OpenUSB4::icmHandleEvent(const uint32_t *hostWords, uint32_t wordCount) {
    if (!hostWords || wordCount < 2) {
        return;
    }
    uint8_t code = static_cast<uint8_t>(hostWords[0] & 0xffU);
    uint8_t flags = static_cast<uint8_t>((hostWords[0] >> 8) & 0xffU);
    char info[96];
    snprintf(info, sizeof(info), "code=0x%02x flags=0x%02x words=%u",
             code, flags, wordCount);
    setProperty("Stage2_LastICMEvent", info);
    LOG("ICM EVENT: %s", info);

    if (code == USB4_ICM_EVENT_DEVICE_CONNECTED && wordCount >= 8) {
        // struct icm_tr_event_device_connected (host byte order):
        // hdr[4], ep_uuid[16], route_hi[4], route_lo[4], connection_id[1],
        // reserved[1], link_info[2], ep_name[220]
        const uint32_t *w = hostWords;
        const uint8_t *uuid = reinterpret_cast<const uint8_t *>(&w[1]);
        uint32_t routeHi = w[5];
        uint32_t routeLo = w[6];
        uint8_t connectionId = static_cast<uint8_t>(w[7] & 0xffU);
        uint16_t linkInfo = static_cast<uint16_t>((w[7] >> 16) & 0xffffU);
        char ev[128];
        snprintf(ev, sizeof(ev),
                 "connect route=0x%08x%08x conn=%u link=0x%04x approved=%u",
                 routeHi, routeLo, connectionId, linkInfo,
                 (linkInfo & USB4_ICM_LINK_INFO_APPROVED) ? 1 : 0);
        setProperty("Stage2_ICM_LastConnect", ev);
        LOG("ICM: %s", ev);

        if (!(linkInfo & USB4_ICM_LINK_INFO_APPROVED)) {
            (void)icmApproveDevice(uuid, routeHi, routeLo, connectionId);
        }
        // ICM firmware owns link/tunnel setup; SW CM probe path is not used here.
    } else if (code == USB4_ICM_EVENT_DEVICE_DISCONNECTED && wordCount >= 3) {
        uint32_t routeHi = hostWords[1];
        uint32_t routeLo = hostWords[2];
        char ev[96];
        snprintf(ev, sizeof(ev), "disconnect route=0x%08x%08x", routeHi, routeLo);
        setProperty("Stage2_ICM_LastDisconnect", ev);
        LOG("ICM: %s", ev);
    } else if (code == USB4_ICM_EVENT_RTD3_VETO && wordCount >= 2) {
        char ev[64];
        snprintf(ev, sizeof(ev), "rtd3_veto reason=0x%08x", hostWords[1]);
        LOG("ICM: %s", ev);
    } else if (code == USB4_ICM_EVENT_XDOMAIN_CONNECTED && wordCount >= 14) {
        // struct icm_tr_event_xdomain_connected (host byte order):
        // hdr[4], reserved[2], link_info[2], remote_uuid[16], local_uuid[16],
        // local_route_hi[4], local_route_lo[4], remote_route_hi[4], remote_route_lo[4]
        uint16_t linkInfo = static_cast<uint16_t>((hostWords[1] >> 16) & 0xffffU);
        const uint8_t *remoteUuid = reinterpret_cast<const uint8_t *>(&hostWords[2]);
        const uint8_t *localUuid  = reinterpret_cast<const uint8_t *>(&hostWords[6]);
        uint32_t localRouteHi  = hostWords[10];
        uint32_t localRouteLo  = hostWords[11];
        uint32_t remoteRouteHi = hostWords[12];
        uint32_t remoteRouteLo = hostWords[13];
        char ev[192];
        snprintf(ev, sizeof(ev),
                 "xdomain_connect link=0x%04x localRoute=0x%08x%08x remoteRoute=0x%08x%08x "
                 "remoteUuid=%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x",
                 linkInfo, localRouteHi, localRouteLo, remoteRouteHi, remoteRouteLo,
                 remoteUuid[0], remoteUuid[1], remoteUuid[2], remoteUuid[3],
                 remoteUuid[4], remoteUuid[5], remoteUuid[6], remoteUuid[7],
                 remoteUuid[8], remoteUuid[9], remoteUuid[10], remoteUuid[11],
                 remoteUuid[12], remoteUuid[13], remoteUuid[14], remoteUuid[15]);
        setProperty("Stage2_ICM_LastXDomainConnect", ev);
        LOG("ICM: %s", ev);
        uint64_t route = (static_cast<uint64_t>(localRouteHi) << 32) | localRouteLo;
        xdomainOnConnect(localUuid, remoteUuid, route);
        // Linux icm_tr_xdomain_connected(): remote_uuid is provided, so
        // tb_xdomain_alloc() skips tb_xdomain_link_init() and never enters
        // the XDomain lane bonding states (bonding_possible = false).
        fXdBondingPossible = false;
        fXdState = 0;
        fXdTargetLinkWidth = 0;
    } else if (code == USB4_ICM_EVENT_XDOMAIN_DISCONNECTED && wordCount >= 3) {
        uint32_t routeHi = hostWords[1];
        uint32_t routeLo = hostWords[2];
        char ev[96];
        snprintf(ev, sizeof(ev), "xdomain_disconnect route=0x%08x%08x", routeHi, routeLo);
        setProperty("Stage2_ICM_LastXDomainDisconnect", ev);
        LOG("ICM: %s", ev);
        xdomainOnDisconnect();
    }
}

void OpenUSB4::sendNotifyAck(uint64_t route) {
    uint32_t words[2];
    words[0] = OSSwapHostToBigInt32(static_cast<uint32_t>((route >> 32) & 0x3fffffU));
    words[1] = OSSwapHostToBigInt32(static_cast<uint32_t>(route & 0xffffffffULL));
    txControlPacket(kUSB4PkgNotifyAck, words, 2);
}

void OpenUSB4::sendPlugEventAck(uint64_t route, uint8_t port, bool unplug) {
    // Matches Linux tb_cfg_ack_plug(): PDF=TB_CFG_PKG_ERROR (3), error=7, port, pg=2(plug)/3(unplug)
    uint32_t pg = unplug ? 3U : 2U;
    uint32_t dw2 = 7U | ((static_cast<uint32_t>(port) & 0x3fU) << 8) | (pg << 30);
    uint32_t words[3];
    words[0] = OSSwapHostToBigInt32(static_cast<uint32_t>((route >> 32) & 0x3fffffU));
    words[1] = OSSwapHostToBigInt32(static_cast<uint32_t>(route & 0xffffffffULL));
    words[2] = OSSwapHostToBigInt32(dw2);
    txControlPacket(kUSB4PkgError, words, 3);
}

void OpenUSB4::repostRxSlot(uint16_t idx) {
    (void)idx;
    // Linux ring_write_descriptors() / tb_ctl_rx_submit(): repost one descriptor
    // at ring->head (the first NOT posted slot), advance head by one, then call
    // ring_iowrite_cons(ring, ring->head). The slot is deliberately NOT idx:
    // posting at idx+1 makes head move backwards in the hardware's ring model.
    if (fRxCons == fRxNext) {
        return; // ring_empty(): no free slot to post
    }
    uint16_t slot = fRxCons;
    fRxRing[slot].phys = fRxBufPhys + static_cast<uint64_t>(slot) * CTRL_FRAME_SIZE;
    fRxRing[slot].time = 0;
    fRxRing[slot].meta = nhiMakeDescMeta(0, 0, 0, NHI_DESC_FLAG_POSTED | NHI_DESC_FLAG_INTERRUPT);
    memoryBarrier();
    fRxCons = (fRxCons + 1) % CTRL_RX_RING_SIZE;
    // 32-bit aligned MMIO write: lower 16 bits = RX head (ring_iowrite_cons)
    writeMMIO32(NHI_REG_RX_RING_BASE + 8, static_cast<uint32_t>(fRxCons));
}

void OpenUSB4::handleAsyncPacket(uint8_t pdf, const uint32_t *beWords, uint32_t wordCount) {
    bool prevInAsync = fInAsyncPacket;
    fInAsyncPacket = true;
    if (pdf == kUSB4PkgEvent && wordCount >= 3) {
        uint32_t dw0 = OSSwapBigToHostInt32(beWords[0]);
        uint32_t dw1 = OSSwapBigToHostInt32(beWords[1]);
        uint32_t dw2 = OSSwapBigToHostInt32(beWords[2]);
        uint64_t route = (static_cast<uint64_t>(dw0 & 0x3fffffU) << 32) | dw1;
        uint8_t port = static_cast<uint8_t>(dw2 & 0x3fU);
        bool unplug = (dw2 & (1U << 31)) != 0;

        fEventCount++;
        LOG("HOTPLUG EVENT #%u: route=0x%llx port=%u unplug=%u",
            fEventCount, (unsigned long long)route, port, unplug ? 1 : 0);

        char info[96];
        snprintf(info, sizeof(info), "count=%u route=0x%llx port=%u unplug=%u",
                 fEventCount, (unsigned long long)route, port, unplug ? 1 : 0);
        setProperty("Stage2_LastHotPlugEvent", info);
        setProperty("Stage2_EventCount", (uint64_t)fEventCount, 32);

        sendPlugEventAck(route, port, unplug);
        if (route != 0) {
            // Downstream routers (e.g. Intel Titan Ridge 8086:15ef) also require USB4 NOTIFY_ACK
            // (PDF=4) to stop 4 Hz HotPlug retransmission storms.
            sendNotifyAck(route);
        }
        fLinkDiagDirty = true;
        if (fHotPlugTimer) {
            fHotPlugTimer->setTimeoutMS(80);
        }
        if (route == 0 && port > 0) {
            for (uint8_t i = 0; i < fPortCount; i++) {
                USB4PortSlot *slot = &fPorts[i];
                if (slot->lane0Port != port && slot->lane1Port != port) {
                    continue;
                }
                if (fHotPlugTimer) {
                    if (!unplug && !slot->tunnelActive && !slot->xdomainActive) {
                        fPendingProbeMask |= (1U << i);
                        slot->hotPlugRetries = 0;
                        fHotPlugTimer->setTimeoutMS(250);
                    } else if (unplug && (slot->tunnelActive || slot->xdomainActive || slot->xdomainProbed)) {
                        // Match either lane0 or lane1 unplug event to cleanly tear down PCIe or XDomain
                        fPendingProbeMask |= (1U << i);
                        fHotPlugTimer->setTimeoutMS(100);
                    }
                }
                break;
            }
        }
    } else if (pdf == kUSB4PkgError && wordCount >= 3) {
        uint32_t dw0 = OSSwapBigToHostInt32(beWords[0]);
        uint32_t dw1 = OSSwapBigToHostInt32(beWords[1]);
        uint32_t dw2 = OSSwapBigToHostInt32(beWords[2]);
        uint64_t route = (static_cast<uint64_t>(dw0 & 0x3fffffU) << 32) | dw1;
        LOG("NOTIFY/ERR: route=0x%llx dw2=0x%08x", (unsigned long long)route, dw2);
        sendNotifyAck(route);
    } else if (pdf == kUSB4PkgIcmEvent && wordCount >= 1) {
        // Linux ctl.c be32_to_cpu_array(): ICM EVENT packets are big-endian dwords.
        uint32_t hostWords[60];
        uint32_t n = wordCount > 60 ? 60 : wordCount;
        for (uint32_t i = 0; i < n; i++) {
            hostWords[i] = OSSwapBigToHostInt32(beWords[i]);
        }
        // Linux tb_domain_add() keeps tb->lock until icm_start() (root switch
        // enumeration) completes, so boot-time events are queued, not handled.
        if (fIcmEventsBlocked) {
            uint8_t hostPkt[sizeof(fDeferredIcmQueue[0])];
            if (n * 4 <= sizeof(hostPkt)) {
                for (uint32_t i = 0; i < n; i++) {
                    hostPkt[4 * i + 0] = static_cast<uint8_t>(hostWords[i] & 0xffU);
                    hostPkt[4 * i + 1] = static_cast<uint8_t>((hostWords[i] >> 8) & 0xffU);
                    hostPkt[4 * i + 2] = static_cast<uint8_t>((hostWords[i] >> 16) & 0xffU);
                    hostPkt[4 * i + 3] = static_cast<uint8_t>((hostWords[i] >> 24) & 0xffU);
                }
                enqueueIcmEvent(hostPkt, n * 4);
            }
        } else {
            icmHandleEvent(hostWords, n);
        }
        fLinkDiagDirty = true;
        if (fHotPlugTimer) {
            fHotPlugTimer->setTimeoutMS(80);
        }
    } else if (pdf == kUSB4PkgXDomainReq || pdf == kUSB4PkgXDomainResp) {
        bool isReq = (pdf == kUSB4PkgXDomainReq);
        if (isReq) fXDomainReqCount++; else fXDomainRespCount++;
        setProperty(isReq ? "Stage2_XDomainReqCount" : "Stage2_XDomainRespCount",
                    (uint64_t)(isReq ? fXDomainReqCount : fXDomainRespCount), 32);
        xdomainHandlePacket(pdf, beWords, wordCount);
    } else {
        LOG("ASYNC RX: pdf=%u words=%u", pdf, wordCount);
    }
    fInAsyncPacket = prevInAsync;
}

bool OpenUSB4::cfgRead(uint64_t route, uint8_t space, uint8_t port, uint16_t offset,
                      uint8_t dwordCount, uint32_t *outHostDwords, uint32_t timeoutMs,
                      uint8_t *outRespPort) {
    if (!fRingsStarted || dwordCount == 0 || dwordCount > 60 || !outHostDwords) {
        return false;
    }

    uint8_t seq = (fCfgSeq++) & 0x3U;
    uint32_t routeHi = static_cast<uint32_t>((route >> 32) & 0x3fffffU);
    uint32_t routeLo = static_cast<uint32_t>(route & 0xffffffffULL);
    uint32_t addrWord = (static_cast<uint32_t>(offset) & 0x1fffU)
                      | ((static_cast<uint32_t>(dwordCount) & 0x3fU) << 13)
                      | ((static_cast<uint32_t>(port) & 0x3fU) << 19)
                      | ((static_cast<uint32_t>(space) & 0x3U) << 25)
                      | ((static_cast<uint32_t>(seq) & 0x3U) << 27);
    const uint32_t addrMaskNoPort = ~(0x3fU << 19);

    uint32_t reqBe[3];
    reqBe[0] = OSSwapHostToBigInt32(routeHi);
    reqBe[1] = OSSwapHostToBigInt32(routeLo);
    reqBe[2] = OSSwapHostToBigInt32(addrWord);

    if (!txControlPacket(kUSB4PkgRead, reqBe, 3)) {
        snprintf(fLastCfgDiag, sizeof(fLastCfgDiag), "tx_fail");
        return false;
    }
    snprintf(fLastCfgDiag, sizeof(fLastCfgDiag), "timeout");

    for (uint32_t elapsed = 0; elapsed < timeoutMs; elapsed++) {
        memoryBarrier();
        uint32_t meta = fRxRing[fRxNext].meta;
        if (nhiDescFlags(meta) & NHI_DESC_FLAG_COMPLETED) {
            uint16_t idx = fRxNext;
            fRxNext = (fRxNext + 1) % CTRL_RX_RING_SIZE;

            uint32_t len = nhiDescLength(meta);
            uint8_t pdf = nhiDescEOF(meta);
            const uint8_t *rxBuf = fRxBufVirt + static_cast<size_t>(idx) * CTRL_FRAME_SIZE;

            bool matched = false;
            if (len >= 16 && (len % 4) == 0 && len <= CTRL_FRAME_SIZE) {
                uint32_t calcCrc = usb4Crc32c(rxBuf, len - 4);
                uint32_t pktCrc = 0;
                memcpy(&pktCrc, rxBuf + len - 4, 4);
                pktCrc = OSSwapBigToHostInt32(pktCrc);

                const uint32_t *beWords = reinterpret_cast<const uint32_t *>(rxBuf);
                uint32_t wordsNoCrc = (len / 4) - 1;

                if (calcCrc != pktCrc) {
                    snprintf(fLastCfgDiag, sizeof(fLastCfgDiag), "crc pdf=%u len=%u", pdf, len);
                    LOG("cfgRead: CRC mismatch pdf=%u len=%u calc=0x%08x pkt=0x%08x",
                        pdf, len, calcCrc, pktCrc);
                } else if (pdf == kUSB4PkgRead && wordsNoCrc == static_cast<uint32_t>(3 + dwordCount)) {
                    uint32_t rDw0 = OSSwapBigToHostInt32(beWords[0]);
                    uint32_t rDw1 = OSSwapBigToHostInt32(beWords[1]);
                    uint32_t rAddr = OSSwapBigToHostInt32(beWords[2]);
                    // Hardware sets rAddr.port [24:19] to sender's upstream port, so mask port bits
                    if ((rDw0 & 0x3fffffU) == routeHi && rDw1 == routeLo &&
                        (rAddr & addrMaskNoPort) == (addrWord & addrMaskNoPort)) {
                        if (outRespPort) {
                            *outRespPort = static_cast<uint8_t>((rAddr >> 19) & 0x3fU);
                        }
                        for (uint8_t i = 0; i < dwordCount; i++) {
                            outHostDwords[i] = OSSwapBigToHostInt32(beWords[3 + i]);
                        }
                        matched = true;
                        snprintf(fLastCfgDiag, sizeof(fLastCfgDiag), "ok");
                    } else {
                        snprintf(fLastCfgDiag, sizeof(fLastCfgDiag), "mismatch r=%08x:%08x a=%08x e=%08x",
                                 rDw0, rDw1, rAddr, addrWord);
                        LOG("cfgRead: read resp mismatch rAddr=0x%08x exp=0x%08x", rAddr, addrWord);
                    }
                } else if (pdf == kUSB4PkgError && wordsNoCrc >= 3) {
                    uint32_t eDw0 = OSSwapBigToHostInt32(beWords[0]);
                    uint32_t eDw1 = OSSwapBigToHostInt32(beWords[1]);
                    uint32_t errDw2 = OSSwapBigToHostInt32(beWords[2]);
                    uint64_t eRoute = (static_cast<uint64_t>(eDw0 & 0x3fffffU) << 32) | eDw1;
                    uint8_t errPort = static_cast<uint8_t>((errDw2 >> 8) & 0x3fU);
                    bool forThisReq = (eRoute == route) ||
                                      (route != 0 && eRoute == 0 &&
                                       (errPort == static_cast<uint8_t>(route & 0x3fULL) || errPort == 0));
                    if (forThisReq) {
                        snprintf(fLastCfgDiag, sizeof(fLastCfgDiag), "err r=0x%llx dw2=0x%08x",
                                 (unsigned long long)eRoute, errDw2);
                        LOG("cfgRead: error packet route=0x%llx eRoute=0x%llx port=%u space=%u off=0x%x err=0x%08x",
                            (unsigned long long)route, (unsigned long long)eRoute, port, space, offset, errDw2);
                        repostRxSlot(idx);
                        return false;
                    }
                    handleAsyncPacket(pdf, beWords, wordsNoCrc);
                } else {
                    handleAsyncPacket(pdf, beWords, wordsNoCrc);
                }
            }

            repostRxSlot(idx);
            if (matched) {
                return true;
            }
            continue; // check if another RX packet is already waiting
        }
        IOSleep(1);
    }

    return false;
}

bool OpenUSB4::cfgWrite(uint64_t route, uint8_t space, uint8_t port, uint16_t offset,
                       uint8_t dwordCount, const uint32_t *hostDwords, uint32_t timeoutMs) {
    if (!fRingsStarted || dwordCount == 0 || dwordCount > 56 || !hostDwords) {
        return false;
    }

    uint8_t seq = (fCfgSeq++) & 0x3U;
    uint32_t routeHi = static_cast<uint32_t>((route >> 32) & 0x3fffffU);
    uint32_t routeLo = static_cast<uint32_t>(route & 0xffffffffULL);
    uint32_t addrWord = (static_cast<uint32_t>(offset) & 0x1fffU)
                      | ((static_cast<uint32_t>(dwordCount) & 0x3fU) << 13)
                      | ((static_cast<uint32_t>(port) & 0x3fU) << 19)
                      | ((static_cast<uint32_t>(space) & 0x3U) << 25)
                      | ((static_cast<uint32_t>(seq) & 0x3U) << 27);
    const uint32_t addrMaskNoPort = ~(0x3fU << 19);

    uint32_t reqBe[60];
    reqBe[0] = OSSwapHostToBigInt32(routeHi);
    reqBe[1] = OSSwapHostToBigInt32(routeLo);
    reqBe[2] = OSSwapHostToBigInt32(addrWord);
    for (uint8_t i = 0; i < dwordCount; i++) {
        reqBe[3 + i] = OSSwapHostToBigInt32(hostDwords[i]);
    }

    if (!txControlPacket(kUSB4PkgWrite, reqBe, static_cast<uint32_t>(3 + dwordCount))) {
        return false;
    }

    for (uint32_t elapsed = 0; elapsed < timeoutMs; elapsed++) {
        memoryBarrier();
        uint32_t meta = fRxRing[fRxNext].meta;
        if (nhiDescFlags(meta) & NHI_DESC_FLAG_COMPLETED) {
            uint16_t idx = fRxNext;
            fRxNext = (fRxNext + 1) % CTRL_RX_RING_SIZE;

            uint32_t len = nhiDescLength(meta);
            uint8_t pdf = nhiDescEOF(meta);
            const uint8_t *rxBuf = fRxBufVirt + static_cast<size_t>(idx) * CTRL_FRAME_SIZE;

            bool matched = false;
            if (len >= 16 && (len % 4) == 0 && len <= CTRL_FRAME_SIZE) {
                uint32_t calcCrc = usb4Crc32c(rxBuf, len - 4);
                uint32_t pktCrc = 0;
                memcpy(&pktCrc, rxBuf + len - 4, 4);
                pktCrc = OSSwapBigToHostInt32(pktCrc);

                const uint32_t *beWords = reinterpret_cast<const uint32_t *>(rxBuf);
                uint32_t wordsNoCrc = (len / 4) - 1;

                if (calcCrc != pktCrc) {
                    LOG("cfgWrite: CRC mismatch pdf=%u len=%u calc=0x%08x pkt=0x%08x",
                        pdf, len, calcCrc, pktCrc);
                } else if (pdf == kUSB4PkgWrite && wordsNoCrc == 3) {
                    uint32_t rDw0 = OSSwapBigToHostInt32(beWords[0]);
                    uint32_t rDw1 = OSSwapBigToHostInt32(beWords[1]);
                    uint32_t rAddr = OSSwapBigToHostInt32(beWords[2]);
                    if ((rDw0 & 0x3fffffU) == routeHi && rDw1 == routeLo &&
                        (rAddr & addrMaskNoPort) == (addrWord & addrMaskNoPort)) {
                        matched = true;
                    } else {
                        LOG("cfgWrite: resp mismatch rAddr=0x%08x exp=0x%08x", rAddr, addrWord);
                    }
                } else if (pdf == kUSB4PkgError && wordsNoCrc >= 3) {
                    uint32_t errDw2 = OSSwapBigToHostInt32(beWords[2]);
                    LOG("cfgWrite: error packet route=0x%llx port=%u space=%u off=0x%x err=0x%08x",
                        (unsigned long long)route, port, space, offset, errDw2);
                    repostRxSlot(idx);
                    return false;
                } else {
                    handleAsyncPacket(pdf, beWords, wordsNoCrc);
                }
            }

            repostRxSlot(idx);
            if (matched) {
                return true;
            }
            continue;
        }
        IOSleep(1);
    }

    return false;
}

void OpenUSB4::dumpCapList(uint64_t route, uint8_t space, uint8_t port, uint8_t firstCap,
                          char *outBuf, size_t outBufLen,
                          uint8_t *outLaneCapOff, uint8_t *outAdapCapOff,
                          uint8_t *outUsb4CapOff) {
    if (!outBuf || outBufLen == 0) {
        return;
    }
    outBuf[0] = '\0';
    if (outLaneCapOff) {
        *outLaneCapOff = 0;
    }
    if (outAdapCapOff) {
        *outAdapCapOff = 0;
    }
    if (outUsb4CapOff) {
        *outUsb4CapOff = 0;
    }

    uint8_t off = firstCap;
    size_t pos = 0;
    for (int step = 0; step < 16 && off != 0; step++) {
        uint32_t capDw = 0;
        if (!cfgRead(route, space, port, off, 1, &capDw, 120)) {
            break;
        }
        uint8_t nextOff = static_cast<uint8_t>(capDw & 0xffU);
        uint8_t capId   = static_cast<uint8_t>((capDw >> 8) & 0xffU);

        // TB_PORT_CAP_PHY (Lane Adapter Cap) = 0x01, TB_PORT_CAP_ADAP = 0x04, TB_PORT_CAP_USB4 = 0x06
        if (outLaneCapOff && *outLaneCapOff == 0 && capId == 0x01) {
            *outLaneCapOff = off;
        }
        if (outAdapCapOff && *outAdapCapOff == 0 && capId == 0x04) {
            *outAdapCapOff = off;
        }
        if (outUsb4CapOff && *outUsb4CapOff == 0 && capId == 0x06) {
            *outUsb4CapOff = off;
        }

        int n = snprintf(outBuf + pos, outBufLen - pos, "%s0x%02x@0x%02x",
                         (pos > 0) ? "," : "", capId, off);
        if (n > 0 && static_cast<size_t>(n) < outBufLen - pos) {
            pos += static_cast<size_t>(n);
        }
        if (nextOff == off) {
            break;
        }
        off = nextOff;
    }
}

USB4PortSlot *OpenUSB4::findSlotByLanePort(uint8_t port) {
    for (uint8_t i = 0; i < fPortCount; i++) {
        if (fPorts[i].lane0Port == port || fPorts[i].lane1Port == port) {
            return &fPorts[i];
        }
    }
    return nullptr;
}

bool OpenUSB4::unlockHostPort(uint8_t port) {
    // Matches Linux usb4_port_unlock(): clear ADP_CS_4_LCK (BIT(31))
    uint32_t val = 0;
    if (!cfgRead(0, kUSB4SpacePort, port, USB4_ADP_CS_4, 1, &val, 200)) {
        return false;
    }
    if (val & USB4_ADP_CS_4_LCK) {
        val &= ~USB4_ADP_CS_4_LCK;
        return cfgWrite(0, kUSB4SpacePort, port, USB4_ADP_CS_4, 1, &val, 200);
    }
    return true;
}

bool OpenUSB4::waitForRouterBit(uint64_t route, uint16_t regOff, uint32_t mask,
                               uint32_t expected, uint32_t timeoutMs) {
    uint32_t steps = (timeoutMs + 9) / 10;
    for (uint32_t i = 0; i < steps; i++) {
        uint32_t val = 0;
        if (cfgRead(route, kUSB4SpaceSwitch, 0, regOff, 1, &val, 150)) {
            if ((val & mask) == expected) {
                return true;
            }
        }
        IOSleep(10);
    }
    return false;
}

uint8_t OpenUSB4::calcLaneCredits(uint64_t route, uint8_t lanePort, bool bonded) {
    uint32_t desired = bonded ? 32U : 16U;
    uint32_t cs4 = 0;
    if (cfgRead(route, kUSB4SpacePort, lanePort, USB4_ADP_CS_4, 1, &cs4, 150)) {
        uint32_t total = (cs4 & USB4_ADP_CS_4_TOTAL_MASK) >> USB4_ADP_CS_4_TOTAL_SHIFT;
        uint32_t nfc   = cs4 & USB4_ADP_CS_4_NFC_MASK;
        if (total > nfc + 2) {
            uint32_t avail = total - nfc - 2;
            if (desired > avail) {
                desired = avail;
            }
        }
    }
    if (desired < USB4_MIN_PCIE_CREDITS) {
        desired = USB4_MIN_PCIE_CREDITS;
    }
    if (desired > 64U) {
        desired = 64U;
    }
    return static_cast<uint8_t>(desired);
}

// Strict port of Linux switch.c:
//   tb_switch_lane_bonding_enable() (lines 2970-3012)
//   tb_port_lane_bonding_enable()   (lines 1139-1188)
//   tb_port_width_supported()       (lines 1019-1040)
//   tb_wait_for_port()              (lines 504-560)
//   tb_port_wait_for_link_width()   (lines 1223-1249)
bool OpenUSB4::enableLaneBonding(USB4PortSlot *slot, uint64_t dsRoute,
                                uint8_t dsLane0, uint8_t dsLane0Cap,
                                uint8_t dsLane1, uint8_t dsLane1Cap) {
    if (!slot || slot->lane1Port == 0 || slot->lane1CapOff == 0 ||
        dsLane0Cap == 0 || dsLane1Cap == 0) {
        return false;
    }

    auto getWidth = [this](uint64_t r, uint8_t p, uint8_t capOff) -> int {
        uint32_t val = 0;
        if (!p || !capOff ||
            !cfgRead(r, kUSB4SpacePort, p, capOff + USB4_LANE_ADP_CS_1, 1, &val, 150)) {
            return -1;
        }
        return static_cast<int>((val & USB4_LANE_CS_1_CURRENT_WIDTH_MASK) >>
                                USB4_LANE_CS_1_CURRENT_WIDTH_SHIFT);
    };
    auto widthSupported = [this](uint64_t r, uint8_t p, uint8_t capOff,
                                 uint32_t width) -> bool {
        uint32_t phy = 0;
        if (!p || !capOff ||
            !cfgRead(r, kUSB4SpacePort, p, capOff + USB4_LANE_ADP_CS_0, 1, &phy, 150)) {
            return false;
        }
        uint32_t widths = (phy & USB4_LANE_CS_0_SUP_WIDTH_MASK) >>
                          USB4_LANE_CS_0_SUP_WIDTH_SHIFT;
        return (widths & width) != 0;
    };
    auto setLinkWidth = [this](uint64_t r, uint8_t p, uint8_t capOff,
                               uint32_t width) -> bool {
        uint32_t val = 0;
        if (!p || !capOff ||
            !cfgRead(r, kUSB4SpacePort, p, capOff + USB4_LANE_ADP_CS_1, 1, &val, 150)) {
            return false;
        }
        val &= ~USB4_LANE_CS_1_TARGET_WIDTH_MASK;
        if (width == TB_LINK_WIDTH_SINGLE) {
            val |= (USB4_LANE_TARGET_W_SINGLE << USB4_LANE_CS_1_TARGET_WIDTH_SHIFT);
        } else if (width == TB_LINK_WIDTH_DUAL) {
            val |= (USB4_LANE_TARGET_W_DUAL << USB4_LANE_CS_1_TARGET_WIDTH_SHIFT);
        } else {
            return false;
        }
        return cfgWrite(r, kUSB4SpacePort, p, capOff + USB4_LANE_ADP_CS_1, 1, &val, 150);
    };
    auto setLaneBonding = [this](uint64_t r, uint8_t p, uint8_t capOff,
                                 bool bonding) -> bool {
        uint32_t val = 0;
        if (!p || !capOff ||
            !cfgRead(r, kUSB4SpacePort, p, capOff + USB4_LANE_ADP_CS_1, 1, &val, 150)) {
            return false;
        }
        if (bonding) {
            val |= USB4_LANE_CS_1_LB;
        } else {
            val &= ~USB4_LANE_CS_1_LB;
        }
        return cfgWrite(r, kUSB4SpacePort, p, capOff + USB4_LANE_ADP_CS_1, 1, &val, 150);
    };

    // Linux tb_switch_lane_bonding_enable(): width check on up (device) and
    // down (host) ports.
    if (!widthSupported(dsRoute, dsLane0, dsLane0Cap, TB_LINK_WIDTH_DUAL) ||
        !widthSupported(0, slot->lane0Port, slot->lane0CapOff, TB_LINK_WIDTH_DUAL)) {
        setProperty("Stage3_LaneBond", "width_dual_unsupported");
        return false;
    }

    // Linux tb_wait_for_port(down->dual_link_port, false): 10 retries x 100ms.
    // States: 0 disabled -> 0, 7 unplugged -> 0; 2 UP, 3 TX_CL0S, 4 RX_CL0S,
    // 5 CL1, 6 CL2 are "connected, link is up" -> 1; anything else retries.
    bool lane1Up = false;
    for (int retries = 0; retries < 10; retries++) {
        uint32_t h1[2] = {0, 0};
        if (!cfgRead(0, kUSB4SpacePort, slot->lane1Port, slot->lane1CapOff, 2, h1, 150)) {
            setProperty("Stage3_LaneBond", "lane1_read_fail");
            return false;
        }
        uint32_t state = (h1[1] >> 26) & 0xfU;
        if (state == 0U || state == 7U) {
            break;
        }
        if (state == 2U || state == 3U || state == 4U || state == 5U || state == 6U) {
            lane1Up = true;
            break;
        }
        IOSleep(100);
    }
    if (!lane1Up) {
        setProperty("Stage3_LaneBond", "lane1_not_up");
        return false;
    }

    // Linux tb_port_lane_bonding_enable(): per port (primary lane0 + dual lane1).
    auto portLaneBondingEnable = [&](uint64_t r, uint8_t p, uint8_t capOff,
                                     uint8_t dualP, uint8_t dualCapOff,
                                     bool isUpstream) -> bool {
        int width = getWidth(r, p, capOff);
        if (width == static_cast<int>(TB_LINK_WIDTH_SINGLE)) {
            if (!setLinkWidth(r, p, capOff, TB_LINK_WIDTH_DUAL)) {
                return false;
            }
        }
        width = getWidth(r, dualP, dualCapOff);
        if (width == static_cast<int>(TB_LINK_WIDTH_SINGLE)) {
            if (!setLinkWidth(r, dualP, dualCapOff, TB_LINK_WIDTH_DUAL)) {
                (void)setLinkWidth(r, dualP, dualCapOff, TB_LINK_WIDTH_SINGLE);
                return false;
            }
        }
        if (width == static_cast<int>(TB_LINK_WIDTH_SINGLE) && !isUpstream) {
            if (!setLaneBonding(r, p, capOff, true)) {
                (void)setLinkWidth(r, dualP, dualCapOff, TB_LINK_WIDTH_SINGLE);
                (void)setLinkWidth(r, p, capOff, TB_LINK_WIDTH_SINGLE);
                return false;
            }
        }
        return true;
    };

    // up = downstream device upstream port (dsRoute), down = our host port.
    if (!portLaneBondingEnable(dsRoute, dsLane0, dsLane0Cap,
                               dsLane1, dsLane1Cap, true)) {
        setProperty("Stage3_LaneBond", "enable_up_failed");
        return false;
    }
    if (!portLaneBondingEnable(0, slot->lane0Port, slot->lane0CapOff,
                               slot->lane1Port, slot->lane1CapOff, false)) {
        setProperty("Stage3_LaneBond", "enable_down_failed");
        // Linux tb_port_lane_bonding_disable(up)
        (void)setLaneBonding(dsRoute, dsLane0, dsLane0Cap, false);
        (void)setLinkWidth(dsRoute, dsLane1, dsLane1Cap, TB_LINK_WIDTH_SINGLE);
        (void)setLinkWidth(dsRoute, dsLane0, dsLane0Cap, TB_LINK_WIDTH_SINGLE);
        return false;
    }

    // Linux tb_port_wait_for_link_width(down,
    //     TB_LINK_WIDTH_DUAL | TB_LINK_WIDTH_ASYM_TX | TB_LINK_WIDTH_ASYM_RX, 100)
    const uint32_t widthMask = TB_LINK_WIDTH_DUAL | TB_LINK_WIDTH_ASYM_TX |
                               TB_LINK_WIDTH_ASYM_RX;
    for (int t = 0; t < 100; t++) {
        int w = getWidth(0, slot->lane0Port, slot->lane0CapOff);
        if (w > 0 && (static_cast<uint32_t>(w) & widthMask)) {
            char msg[64];
            snprintf(msg, sizeof(msg), "ok width=0x%x", static_cast<unsigned>(w));
            setProperty("Stage3_LaneBond", msg);
            return true;
        }
        IOSleep(1);
    }
    setProperty("Stage3_LaneBond", "wait_width_timeout");
    return false;
}

bool OpenUSB4::programHop(uint64_t route, uint8_t inPort, uint16_t inHop,
                         uint16_t nextHop, uint8_t outPort, bool enable,
                         bool isLaneIngress, uint8_t initialCredits,
                         bool ingressFc, bool egressFc) {
    uint32_t hop[2] = {0, 0};
    uint16_t off = static_cast<uint16_t>(2U * inHop);
    if (!cfgRead(route, kUSB4SpaceHops, inPort, off, 2, hop, 200)) {
        return false;
    }
    usb4BuildHopEntry(hop, nextHop, outPort, enable, isLaneIngress,
                      initialCredits, ingressFc, egressFc);
    return cfgWrite(route, kUSB4SpaceHops, inPort, off, 2, hop, 200);
}

bool OpenUSB4::programDmaHop(uint64_t route, uint8_t inPort, uint16_t inHop,
                             uint16_t nextHop, uint8_t outPort, bool enable,
                             bool isLaneIngress, uint8_t initialCredits,
                             bool ingressFc, bool egressFc) {
    uint32_t hop[2] = {0, 0};
    uint16_t off = static_cast<uint16_t>(2U * inHop);
    if (!cfgRead(route, kUSB4SpaceHops, inPort, off, 2, hop, 200)) {
        return false;
    }
    usb4BuildHopEntryEx(hop, nextHop, outPort, enable, isLaneIngress,
                        initialCredits, USB4_DMA_PRIORITY, USB4_DMA_WEIGHT,
                        ingressFc, egressFc);
    return cfgWrite(route, kUSB4SpaceHops, inPort, off, 2, hop, 200);
}

bool OpenUSB4::deactivateHop(uint64_t route, uint8_t inPort, uint16_t inHop) {
    uint32_t hop[2] = {0, 0};
    uint16_t off = static_cast<uint16_t>(2U * inHop);
    if (!cfgRead(route, kUSB4SpaceHops, inPort, off, 2, hop, 150)) {
        return false;
    }
    hop[0] &= ~(1U << 31); // Clear enable bit
    return cfgWrite(route, kUSB4SpaceHops, inPort, off, 2, hop, 150);
}

void OpenUSB4::discoverTRPBridges() {
    for (uint8_t i = 0; i < MAX_USB4_PORTS; i++) {
        OSSafeReleaseNULL(fPorts[i].trpBridge);
    }

    IORegistryEntry *parent = fPCIDevice ? fPCIDevice->getParentEntry(gIOServicePlane) : nullptr;
    if (!parent) {
        return;
    }

    uint16_t nhiVid = fPCIDevice->configRead16(kIOPCIConfigVendorID);
    uint16_t nhiDid = fPCIDevice->configRead16(kIOPCIConfigDeviceID);
    const USB4PlatformEntry *plat = usb4FindPlatformByNhi(nhiVid, nhiDid);
    if (!plat || (plat->trpDid0 == 0 && plat->trpDid1 == 0)) {
        setProperty("Stage4_TRP_Found", "unmapped_platform");
        return;
    }
    uint16_t wantDid0 = plat->trpDid0;
    uint16_t wantDid1 = plat->trpDid1;

    IOPCIDevice *fallbackDevs[MAX_USB4_PORTS] = {nullptr};
    uint16_t fallbackDids[MAX_USB4_PORTS] = {0};
    uint8_t fallbackCount = 0;

    OSIterator *iter = parent->getChildIterator(gIOServicePlane);
    if (!iter) {
        return;
    }
    OSObject *obj = nullptr;
    while ((obj = iter->getNextObject()) != nullptr) {
        IOPCIDevice *dev = OSDynamicCast(IOPCIDevice, obj);
        if (!dev) {
            continue;
        }
        uint16_t vid = dev->configRead16(kIOPCIConfigVendorID);
        uint16_t did = dev->configRead16(kIOPCIConfigDeviceID);
        if (vid != plat->vendorId) {
            continue;
        }
        // Pass 1: strict slot0=trpDid0 / slot1=trpDid1 pairing (preserves exact
        // receptacle-to-TRP mapping on Lunar Lake / Arrow Lake / Alder Lake).
        if (wantDid0 != 0 && did == wantDid0 && fPortCount >= 1 && !fPorts[0].trpBridge) {
            dev->retain();
            fPorts[0].trpBridge = dev;
        } else if (wantDid1 != 0 && did == wantDid1 && fPortCount >= 2 && !fPorts[1].trpBridge) {
            dev->retain();
            fPorts[1].trpBridge = dev;
        } else if (((wantDid0 != 0 && did == wantDid0) || (wantDid1 != 0 && did == wantDid1)) &&
                   fallbackCount < MAX_USB4_PORTS) {
            // Pass 2 fallback for platforms like Tiger Lake-LP where only one
            // interleaved TRP function is present per NHI.
            dev->retain();
            fallbackDevs[fallbackCount] = dev;
            fallbackDids[fallbackCount] = did;
            fallbackCount++;
        }
    }
    iter->release();

    for (uint8_t k = 0; k < fallbackCount; k++) {
        for (uint8_t i = 0; i < fPortCount && i < MAX_USB4_PORTS; i++) {
            if (!fPorts[i].trpBridge) {
                fPorts[i].trpBridge = fallbackDevs[k];
                fallbackDevs[k] = nullptr;
                LOG("TRP: fallback matched 0x%04x for slot %u", fallbackDids[k], i);
                break;
            }
        }
        OSSafeReleaseNULL(fallbackDevs[k]);
    }

    char trpInfo[64];
    snprintf(trpInfo, sizeof(trpInfo), "slot0=%u slot1=%u",
             (fPortCount >= 1 && fPorts[0].trpBridge) ? 1 : 0,
             (fPortCount >= 2 && fPorts[1].trpBridge) ? 1 : 0);
    setProperty("Stage4_TRP_Found", trpInfo);

    // Ensure DevCtl2.LTR_EN is enabled on discovered TRPs (IOPCIFamily does not restore LTR_EN
    // after deep S0ix / TCSS power-gating wakes).
    ensureTRPLtrEnabled();
}

bool OpenUSB4::trpHasPciChildren(USB4PortSlot *slot) {
    if (!slot || !slot->trpBridge) {
        return false;
    }
    bool hasPciChildren = false;
    OSIterator *it1 = slot->trpBridge->getChildIterator(gIOServicePlane);
    if (it1) {
        OSObject *c1 = nullptr;
        while ((c1 = it1->getNextObject()) != nullptr && !hasPciChildren) {
            IORegistryEntry *bridgeEntry = OSDynamicCast(IORegistryEntry, c1);
            if (!bridgeEntry) {
                continue;
            }
            OSIterator *it2 = bridgeEntry->getChildIterator(gIOServicePlane);
            if (it2) {
                if (it2->getNextObject() != nullptr) {
                    hasPciChildren = true;
                }
                it2->release();
            }
        }
        it1->release();
    }
    return hasPciChildren;
}

void OpenUSB4::ensureTRPLtrEnabled() {
    char buf[128] = "";
    size_t pos = 0;
    for (uint8_t i = 0; i < fPortCount; i++) {
        IOPCIDevice *trp = fPorts[i].trpBridge;
        if (!trp || trp->configRead16(kIOPCIConfigVendorID) == 0xffffU) {
            continue;
        }
        UInt8 pcieCapOff = 0;
        if (!trp->findPCICapability(kIOPCIPCIExpressCapability, &pcieCapOff)) {
            continue;
        }
        uint32_t devCap2 = trp->configRead32(static_cast<UInt8>(pcieCapOff + 0x24));
        uint16_t devCtl2 = trp->configRead16(static_cast<UInt8>(pcieCapOff + 0x28));
        uint16_t afterCtl2 = devCtl2;
        if ((devCap2 & 0x0800U) && !(devCtl2 & 0x0400U)) {
            trp->configWrite16(static_cast<UInt8>(pcieCapOff + 0x28), static_cast<UInt16>(devCtl2 | 0x0400U));
            afterCtl2 = trp->configRead16(static_cast<UInt8>(pcieCapOff + 0x28));
        }
        int n = snprintf(buf + pos, sizeof(buf) - pos, "%sslot%u:0x%04x->0x%04x",
                         (pos > 0) ? " " : "", i, devCtl2, afterCtl2);
        if (n > 0 && static_cast<size_t>(n) < sizeof(buf) - pos) {
            pos += static_cast<size_t>(n);
        }
    }
    if (pos > 0) {
        setProperty("Stage5_TRP_LTR_Init", buf);
    }
}

bool OpenUSB4::resetEmptyTRPLtr(USB4PortSlot *slot, const char *reason, bool allowD3Bounce) {
    // Work around Intel TCSS/iTBT Root Port (TRP0/TRP1) retaining the last downstream endpoint's
    // low-latency LTR (e.g. 204.8 us in PMC 0x1ba8) after a surprise hot-unplug, which otherwise
    // permanently blocks Lunar Lake S0ix (SLP_S0 / S0i2.1 = 0%) until reboot.
    if (!slot || !slot->trpBridge || slot->tunnelActive) {
        return false;
    }
    IOPCIDevice *trp = slot->trpBridge;
    if (trp->configRead16(kIOPCIConfigVendorID) == 0xffffU) {
        return false;
    }

    UInt8 pcieCapOff = 0;
    UInt8 pmCapOff = 0;
    (void)trp->findPCICapability(kIOPCIPCIExpressCapability, &pcieCapOff);
    (void)trp->findPCICapability(kIOPCIPowerManagementCapability, &pmCapOff);

    // Wait briefly (up to 200 ms) for IOPCIFamily to finish detaching dead child & link-down
    bool hasChildren = trpHasPciChildren(slot);
    uint16_t lnkSts = pcieCapOff ? trp->configRead16(static_cast<UInt8>(pcieCapOff + 0x12)) : 0;
    for (int wait = 0; wait < 20 && (hasChildren || (lnkSts & 0x2000U)); wait++) {
        IOSleep(10);
        hasChildren = trpHasPciChildren(slot);
        lnkSts = pcieCapOff ? trp->configRead16(static_cast<UInt8>(pcieCapOff + 0x12)) : 0;
    }

    uint32_t devCap2 = pcieCapOff ? trp->configRead32(static_cast<UInt8>(pcieCapOff + 0x24)) : 0;
    uint16_t devCtl2Before = pcieCapOff ? trp->configRead16(static_cast<UInt8>(pcieCapOff + 0x28)) : 0;
    uint16_t pmcsrBefore = pmCapOff ? trp->configRead16(static_cast<UInt8>(pmCapOff + 4)) : 0xffffU;
    uint32_t ltrovr = trp->extendedConfigRead32(0x400);
    uint32_t ltrovr2 = trp->extendedConfigRead32(0x404);

    bool hasPs3 = false;
    OSObject *acpiProp = trp->copyProperty("acpi-device");
    IOACPIPlatformDevice *trpAcpi = OSDynamicCast(IOACPIPlatformDevice, acpiProp);
    if (trpAcpi && trpAcpi->validateObject("_PS3") == kIOReturnSuccess) {
        hasPs3 = true;
    }
    OSSafeReleaseNULL(acpiProp);

    char key[48];
    snprintf(key, sizeof(key), "Stage5_TRP_LtrReset_P%02u", slot->lane0Port);

    if (hasChildren || (lnkSts & 0x2000U)) {
        char skipBuf[192];
        snprintf(skipBuf, sizeof(skipBuf),
                 "%s skipped_busy child=%u lnk=0x%04x ctl2=0x%04x pm=0x%04x ovr=0x%08x/%08x ps3=%u",
                 reason ? reason : "?", hasChildren ? 1 : 0, lnkSts,
                 devCtl2Before, pmcsrBefore, ltrovr, ltrovr2, hasPs3 ? 1 : 0);
        setProperty(key, skipBuf);
        LOG("resetEmptyTRPLtr(P%02u): %s", slot->lane0Port, skipBuf);
        return false;
    }

    // Step 1: PCIe §6.18 LTR_EN 1 -> 0 -> 1 pulse forces an upstream "No Requirement" LTR message
    // and leaves LTR_EN = 1 (matching BIOS cold-boot state).
    bool ltrSupported = (pcieCapOff != 0 && (devCap2 & 0x0800U) != 0);
    if (ltrSupported) {
        UInt8 ctl2Off = static_cast<UInt8>(pcieCapOff + 0x28);
        if (!(devCtl2Before & 0x0400U)) {
            trp->configWrite16(ctl2Off, static_cast<UInt16>(devCtl2Before | 0x0400U));
            (void)trp->configRead16(ctl2Off);
            IODelay(100);
        }
        trp->configWrite16(ctl2Off, static_cast<UInt16>(devCtl2Before & ~0x0400U));
        (void)trp->configRead16(ctl2Off);
        IOSleep(2);
        trp->configWrite16(ctl2Off, static_cast<UInt16>(devCtl2Before | 0x0400U));
        (void)trp->configRead16(ctl2Off);
        IODelay(100);
    }

    // Step 2: Bounce empty TRP D0 -> D3hot (10 ms) -> D0 (10 ms) so the Intel Root Port PMU
    // unconditionally flushes cached downstream LTR (PMC 0x1ba8 -> req=0), while preserving all
    // PCIe bridge / hot-plug configuration registers.
    uint16_t pmcsrD3 = 0xffffU;
    uint16_t pmcsrD0 = pmcsrBefore;
    uint32_t restoredMask = 0;

    if (allowD3Bounce && pmCapOff != 0 && pmcsrBefore != 0xffffU) {
        uint16_t savedCmd     = trp->configRead16(kIOPCIConfigCommand);
        uint32_t savedBus     = trp->configRead32(0x18);
        uint16_t savedLinkCtl = pcieCapOff ? trp->configRead16(static_cast<UInt8>(pcieCapOff + 0x10)) : 0;
        uint16_t savedSlotCtl = pcieCapOff ? trp->configRead16(static_cast<UInt8>(pcieCapOff + 0x18)) : 0;
        uint16_t savedDevCtl2 = ltrSupported ? static_cast<uint16_t>(devCtl2Before | 0x0400U) : devCtl2Before;

        UInt8 pmcsrOff = static_cast<UInt8>(pmCapOff + 4);
        uint16_t d3Val = static_cast<uint16_t>((pmcsrBefore & ~(kPCIPMCSPowerStateMask | 0x8000U)) | kPCIPMCSPowerStateD3);
        trp->configWrite16(pmcsrOff, d3Val);
        (void)trp->configRead16(pmcsrOff);
        IOSleep(10);
        pmcsrD3 = trp->configRead16(pmcsrOff);

        uint16_t d0Val = static_cast<uint16_t>((pmcsrD3 & ~(kPCIPMCSPowerStateMask | 0x8000U)) | kPCIPMCSPowerStateD0);
        trp->configWrite16(pmcsrOff, d0Val);
        (void)trp->configRead16(pmcsrOff);
        IOSleep(10);
        pmcsrD0 = trp->configRead16(pmcsrOff);

        if (trp->configRead32(0x18) != savedBus) {
            trp->configWrite32(0x18, savedBus);
            restoredMask |= 0x01U;
        }
        if (trp->configRead16(kIOPCIConfigCommand) != savedCmd) {
            trp->configWrite16(kIOPCIConfigCommand, savedCmd);
            restoredMask |= 0x02U;
        }
        if (pcieCapOff) {
            if (trp->configRead16(static_cast<UInt8>(pcieCapOff + 0x10)) != savedLinkCtl) {
                trp->configWrite16(static_cast<UInt8>(pcieCapOff + 0x10), savedLinkCtl);
                restoredMask |= 0x04U;
            }
            if (trp->configRead16(static_cast<UInt8>(pcieCapOff + 0x18)) != savedSlotCtl) {
                trp->configWrite16(static_cast<UInt8>(pcieCapOff + 0x18), savedSlotCtl);
                restoredMask |= 0x08U;
            }
            if (trp->configRead16(static_cast<UInt8>(pcieCapOff + 0x28)) != savedDevCtl2) {
                trp->configWrite16(static_cast<UInt8>(pcieCapOff + 0x28), savedDevCtl2);
                restoredMask |= 0x10U;
            }
        }
    }

    uint16_t devCtl2After = pcieCapOff ? trp->configRead16(static_cast<UInt8>(pcieCapOff + 0x28)) : 0;
    slot->ltrDirty = false;

    char diagBuf[224];
    snprintf(diagBuf, sizeof(diagBuf),
             "%s ok ctl2=0x%04x->0x%04x pm=0x%04x->0x%04x->0x%04x rst=0x%x ovr=0x%08x/%08x ps3=%u",
             reason ? reason : "?", devCtl2Before, devCtl2After,
             pmcsrBefore, pmcsrD3, pmcsrD0, restoredMask, ltrovr, ltrovr2, hasPs3 ? 1 : 0);
    setProperty(key, diagBuf);
    LOG("resetEmptyTRPLtr(P%02u): %s", slot->lane0Port, diagBuf);
    return true;
}

bool OpenUSB4::findLiveTRPChildPciId(USB4PortSlot *slot, uint16_t *outVid, uint16_t *outDid, uint8_t *outRev) {
    if (outVid) *outVid = 0;
    if (outDid) *outDid = 0;
    if (outRev) *outRev = 0;
    if (!slot || !slot->trpBridge) {
        return false;
    }
    bool found = false;
    OSIterator *it1 = slot->trpBridge->getChildIterator(gIOServicePlane);
    if (it1) {
        OSObject *c1 = nullptr;
        while ((c1 = it1->getNextObject()) != nullptr && !found) {
            IORegistryEntry *br = OSDynamicCast(IORegistryEntry, c1);
            if (!br) {
                continue;
            }
            OSIterator *it2 = br->getChildIterator(gIOServicePlane);
            if (it2) {
                OSObject *c2 = nullptr;
                while ((c2 = it2->getNextObject()) != nullptr && !found) {
                    IOPCIDevice *childPci = OSDynamicCast(IOPCIDevice, c2);
                    if (childPci) {
                        uint16_t vid = childPci->configRead16(kIOPCIConfigVendorID);
                        uint16_t did = childPci->configRead16(kIOPCIConfigDeviceID);
                        uint8_t  rev = childPci->configRead8(kIOPCIConfigRevisionID);
                        if (vid != 0 && vid != 0xffffU) {
                            if (outVid) *outVid = vid;
                            if (outDid) *outDid = did;
                            if (outRev) *outRev = rev;
                            found = true;
                        }
                    }
                }
                it2->release();
            }
        }
        it1->release();
    }
    return found;
}

void OpenUSB4::shrinkEmptyTRPSubordinate(USB4PortSlot *excludeSlot) {
    // Work around IOPCIFamily leaving stale hardware Subordinate Bus numbers on an unplugged TRP
    // while freeing those bus numbers in software (which otherwise causes bus collisions when
    // the sibling TRP hotplugs!).
    for (uint8_t i = 0; i < fPortCount; i++) {
        USB4PortSlot *other = &fPorts[i];
        if (other == excludeSlot || other->tunnelActive || !other->trpBridge) {
            continue;
        }

        // Verify the TRP's IOPCI2PCIBridge child has no active PCI children
        bool hasPciChildren = false;
        OSIterator *it1 = other->trpBridge->getChildIterator(gIOServicePlane);
        if (it1) {
            OSObject *c1 = nullptr;
            while ((c1 = it1->getNextObject()) != nullptr) {
                IORegistryEntry *bridgeEntry = OSDynamicCast(IORegistryEntry, c1);
                if (!bridgeEntry) {
                    continue;
                }
                OSIterator *it2 = bridgeEntry->getChildIterator(gIOServicePlane);
                if (it2) {
                    if (it2->getNextObject() != nullptr) {
                        hasPciChildren = true;
                    }
                    it2->release();
                }
                if (hasPciChildren) {
                    break;
                }
            }
            it1->release();
        }
        if (hasPciChildren) {
            continue;
        }

        uint32_t busReg = other->trpBridge->configRead32(0x18);
        uint8_t sec = static_cast<uint8_t>((busReg >> 8) & 0xffU);
        uint8_t sub = static_cast<uint8_t>((busReg >> 16) & 0xffU);
        if (sec > 0 && sub > sec) {
            uint32_t newBusReg = (busReg & 0xff00ffffU) | (static_cast<uint32_t>(sec) << 16);
            other->trpBridge->configWrite32(0x18, newBusReg);

            char msg[80];
            snprintf(msg, sizeof(msg), "slot%u_P%02u: %u:%u -> %u:%u",
                     i, other->lane0Port, sec, sub, sec, sec);
            setProperty("Stage4_TRP_Shrink", msg);
            LOG("shrinkEmptyTRPSubordinate: %s", msg);
        }
    }
}

void OpenUSB4::usb4PortSetConfigured(USB4PortSlot *slot, bool configured) {
    if (!slot || slot->lane0Port == 0 || slot->usb4CapOff == 0) {
        return;
    }
    uint32_t cs19 = 0;
    if (!cfgRead(0, kUSB4SpacePort, slot->lane0Port, slot->usb4CapOff + USB4_PORT_CS_19, 1, &cs19, 150)) {
        return;
    }
    if (configured) {
        cs19 |= USB4_PORT_CS_19_PC;
    } else {
        cs19 &= ~USB4_PORT_CS_19_PC;
    }
    (void)cfgWrite(0, kUSB4SpacePort, slot->lane0Port, slot->usb4CapOff + USB4_PORT_CS_19, 1, &cs19, 150);
}

void OpenUSB4::usb4PortSetXDomain(USB4PortSlot *slot, bool configured) {
    // Matches Linux drivers/thunderbolt/usb4.c:usb4_set_xdomain_configured()
    if (!slot || slot->lane0Port == 0 || slot->usb4CapOff == 0) {
        return;
    }
    uint32_t cs19 = 0;
    if (!cfgRead(0, kUSB4SpacePort, slot->lane0Port, slot->usb4CapOff + USB4_PORT_CS_19, 1, &cs19, 150)) {
        return;
    }
    if (configured) {
        cs19 |= USB4_PORT_CS_19_PID;
    } else {
        cs19 &= ~USB4_PORT_CS_19_PID;
    }
    (void)cfgWrite(0, kUSB4SpacePort, slot->lane0Port, slot->usb4CapOff + USB4_PORT_CS_19, 1, &cs19, 150);
}

bool OpenUSB4::usb4PortReset(USB4PortSlot *slot) {
    // USB4 Spec §6.9 / Linux usb4_port_reset(): assert PORT_CS_19.DPR for >=10ms to drive SBTX low
    // so any wedged downstream USB4 router (e.g. ASM2464PD across reboot/cold-boot) cleanly resets
    // and re-runs sideband initialization + link training.
    if (!slot || slot->lane0Port == 0 || slot->usb4CapOff == 0) {
        return false;
    }
    uint32_t cs19 = 0;
    if (!cfgRead(0, kUSB4SpacePort, slot->lane0Port, slot->usb4CapOff + USB4_PORT_CS_19, 1, &cs19, 150)) {
        return false;
    }
    cs19 &= ~USB4_PORT_CS_19_PC;
    cs19 |= USB4_PORT_CS_19_DPR;
    if (!cfgWrite(0, kUSB4SpacePort, slot->lane0Port, slot->usb4CapOff + USB4_PORT_CS_19, 1, &cs19, 150)) {
        return false;
    }

    IOSleep(20);

    if (!cfgRead(0, kUSB4SpacePort, slot->lane0Port, slot->usb4CapOff + USB4_PORT_CS_19, 1, &cs19, 150)) {
        return false;
    }
    cs19 &= ~USB4_PORT_CS_19_DPR;
    bool ok = cfgWrite(0, kUSB4SpacePort, slot->lane0Port, slot->usb4CapOff + USB4_PORT_CS_19, 1, &cs19, 150);

    // Ensure Lane Disable (LD) is clear so the lane can train out of CLd
    if (slot->lane0CapOff != 0) {
        uint32_t lc1 = 0;
        if (cfgRead(0, kUSB4SpacePort, slot->lane0Port, slot->lane0CapOff + USB4_LANE_ADP_CS_1, 1, &lc1, 120)) {
            if (lc1 & USB4_LANE_CS_1_LD) {
                lc1 &= ~USB4_LANE_CS_1_LD;
                (void)cfgWrite(0, kUSB4SpacePort, slot->lane0Port, slot->lane0CapOff + USB4_LANE_ADP_CS_1, 1, &lc1, 120);
            }
        }
    }
    return ok;
}

void OpenUSB4::tearDownDownstreamPCIe(USB4PortSlot *slot) {
    if (!slot || !slot->tunnelActive) {
        return;
    }
    if (slot->hostPciePort && slot->hostPcieCapOff) {
        uint32_t zero = 0;
        (void)cfgWrite(0, kUSB4SpacePort, slot->hostPciePort,
                       slot->hostPcieCapOff + USB4_ADP_PCIE_CS_0, 1, &zero, 150);
        (void)deactivateHop(0, slot->hostPciePort, USB4_PCI_HOPID);
    }
    if (slot->lane0Port) {
        (void)deactivateHop(0, slot->lane0Port, USB4_PCI_HOPID);
    }
    usb4PortSetConfigured(slot, false);
    slot->tunnelActive = false;
    removeDownstreamTbNode(slot);
    (void)resetEmptyTRPLtr(slot, "unplug", true);

    char key[40];
    snprintf(key, sizeof(key), "Stage4_PCIe_P%02u", slot->lane0Port);
    setProperty(key, "torn_down_unplug");
    LOG("tearDownDownstreamPCIe: Port %02u PCIe tunnel torn down", slot->lane0Port);
}

static void detachAndReleaseTbNode(IOService *node, IOService *parent) {
    if (!node) {
        return;
    }
    node->terminate(kIOServiceRequired);
    if (parent) {
        node->detach(parent);
    }
    node->release();
}

uint64_t OpenUSB4::readRouterUID(uint64_t route, uint16_t vid, uint16_t did, bool allowCfgRead) {
    if (allowCfgRead) {
        uint32_t dw[2] = {0, 0};
        if (cfgRead(route, kUSB4SpaceSwitch, 0, USB4_ROUTER_CS_7, 2, dw, 150)) {
            // USB4 ROUTER_CS_7 = UID High (contains Vendor OUI), ROUTER_CS_8 = UID Low
            uint64_t uid = (static_cast<uint64_t>(dw[0]) << 32) | dw[1];
            if (uid != 0 && uid != 0xffffffffffffffffULL) {
                return uid;
            }
        }
    }
    if (route == 0 && fPCIDevice) {
        uint32_t c10 = fPCIDevice->configRead32(NHI_CFG_VS_CAP_10);
        uint32_t c11 = fPCIDevice->configRead32(NHI_CFG_VS_CAP_11);
        uint64_t uid = (static_cast<uint64_t>(c11) << 32) | c10;
        if (uid != 0 && uid != 0xffffffffffffffffULL) {
            return uid;
        }
        return (static_cast<uint64_t>(vid) << 48) | (static_cast<uint64_t>(did) << 32);
    }
    return (static_cast<uint64_t>(vid) << 48)
         | (static_cast<uint64_t>(did) << 32)
         | 0x00010000ULL
         | (route & 0xffffULL);
}

void OpenUSB4::readLaneLinkCaps(uint64_t route, uint8_t port, uint8_t capOff,
                               uint32_t *supSpeed, uint32_t *supWidth,
                               uint32_t *curSpeed, uint32_t *curWidth) {
    if (supSpeed) *supSpeed = 0x0cU; // Gen2 + Gen3 (up to 20 Gb/s/lane)
    if (supWidth) *supWidth = 0x03U; // x1 + x2
    if (curSpeed) *curSpeed = 0;
    if (curWidth) *curWidth = 0;

    if (port == 0 || capOff == 0) {
        return;
    }
    uint32_t lc[2] = {0, 0};
    if (!cfgRead(route, kUSB4SpacePort, port, capOff, 2, lc, 150)) {
        return;
    }
    uint32_t sSpd = (lc[0] >> 16) & 0xfU;
    uint32_t sWid = (lc[0] >> 20) & 0x3fU;
    uint32_t cSpd = (lc[1] >> 16) & 0xfU;
    uint32_t cWid = (lc[1] >> 20) & 0x3fU;
    uint32_t st   = (lc[1] >> 26) & 0xfU;

    if (supSpeed && sSpd != 0) *supSpeed = sSpd;
    if (supWidth && sWid != 0) *supWidth = sWid;
    if (st == 2U) { // CL0 active link
        if (curSpeed) *curSpeed = cSpd;
        if (curWidth) *curWidth = cWid;
    }
}

void OpenUSB4::bumpTbGeneration() {
    fTbGeneration++;
    if (fTbController) {
        fTbController->setProperty("Generation", static_cast<unsigned long long>(fTbGeneration), 32);
    }
    if (fTbRootSwitch) {
        fTbRootSwitch->setProperty("Generation", static_cast<unsigned long long>(fTbGeneration), 32);
    }
}

void OpenUSB4::publishHostTbTopology(uint16_t vid, uint16_t did, uint8_t rev,
                                    uint8_t upPort, uint8_t hrVer) {
    uint64_t hostUid = readRouterUID(0, vid, did);
    if (fDomainUuid[0] == '\0') {
        snprintf(fDomainUuid, sizeof(fDomainUuid),
                 "%08X-%04X-4%03X-8%03X-%04X%08X",
                 static_cast<unsigned int>((hostUid >> 32) & 0xffffffffU),
                 static_cast<unsigned int>(vid),
                 static_cast<unsigned int>(did & 0x0fffU),
                 static_cast<unsigned int>((hostUid >> 16) & 0x0fffU),
                 static_cast<unsigned int>(hostUid & 0xffffU),
                 static_cast<unsigned int>(0x4f553430U)); // "OU40"
    }

    fTbController = OSTypeAlloc(IOThunderboltController);
    if (!fTbController || !fTbController->init()) {
        OSSafeReleaseNULL(fTbController);
        return;
    }
    fTbController->setName("IOThunderboltController");
    if (!fTbController->attach(this)) {
        OSSafeReleaseNULL(fTbController);
        return;
    }
    fTbController->setProperty("Domain UUID", fDomainUuid);
    tbSetPowerStateProperty(fTbController, 0);

    // SPThunderboltBus walks up 2 parents from Root Switch (RootSwitch -> Controller -> OpenUSB4)
    // and looks for child IOThunderboltLocalNode to read "Domain UUID".
    // Do NOT call registerService() on IOThunderboltLocalNode so AppleThunderboltIP/EDM never match it.
    fTbLocalNode = OSTypeAlloc(IOThunderboltLocalNode);
    if (fTbLocalNode && fTbLocalNode->init() && fTbLocalNode->attach(this)) {
        fTbLocalNode->setName("IOThunderboltLocalNode");
        fTbLocalNode->setProperty("Domain UUID", fDomainUuid);
    } else {
        OSSafeReleaseNULL(fTbLocalNode);
    }

    fTbRootSwitch = OSTypeAlloc(IOThunderboltSwitchUSB4);
    if (!fTbRootSwitch || !fTbRootSwitch->init() || !fTbRootSwitch->attach(fTbController)) {
        OSSafeReleaseNULL(fTbRootSwitch);
        fTbController->registerService();
        return;
    }
    fTbRootSwitch->setName("IOThunderboltSwitchUSB4");
    uint32_t reportVer = (hrVer >= 0x10U) ? 0x20U : 0x03U; // 0x20 => "Thunderbolt/USB4 Bus"
    tbSetSwitchProperties(fTbRootSwitch, 0, 0, hostUid, vid, did, rev,
                          reportVer, upPort,
                          tbLookupVendorName(vid), tbLookupModelName(vid, did));
    fTbRootSwitch->setProperty("Domain UUID", fDomainUuid);

    for (uint8_t i = 0; i < fPortCount; i++) {
        USB4PortSlot *slot = &fPorts[i];
        slot->receptacleId = static_cast<uint8_t>(i + 1);

        uint32_t curSpd0 = 0, curW0 = 0;
        readLaneLinkCaps(0, slot->lane0Port, slot->lane0CapOff,
                         &slot->lane0SupSpeed, &slot->lane0SupWidth, &curSpd0, &curW0);
        uint32_t curSpd1 = 0, curW1 = 0;
        if (slot->lane1Port > 0 && slot->lane1CapOff > 0) {
            readLaneLinkCaps(0, slot->lane1Port, slot->lane1CapOff,
                             &slot->lane1SupSpeed, &slot->lane1SupWidth, &curSpd1, &curW1);
        }

        // Publish 1 clean IOThunderboltPort per physical USB-C Receptacle (avoids duplicate Port rows)
        IOThunderboltPort *p0 = OSTypeAlloc(IOThunderboltPort);
        if (p0 && p0->init() && p0->attach(fTbRootSwitch)) {
            char pname[24];
            snprintf(pname, sizeof(pname), "IOThunderboltPort@%u", slot->lane0Port);
            p0->setName(pname);
            tbSetPortLinkProperties(p0, slot->lane0Port, 0, slot->receptacleId,
                                    slot->lane0SupSpeed, slot->lane0SupWidth, 0, 0);
            slot->hostLane0Node = p0;
        } else {
            OSSafeReleaseNULL(p0);
        }
    }

    bumpTbGeneration();
    fTbRootSwitch->registerService();
    fTbController->registerService();
    setProperty("Stage6_TBReport", "published");
    LOG("Stage 6: Published native IOThunderboltController/SwitchUSB4/Ports (ports=%u, uuid=%s)",
        fPortCount, fDomainUuid);
}

void OpenUSB4::publishDownstreamTbNode(USB4PortSlot *slot, uint64_t dsRoute,
                                      uint16_t dsVid, uint16_t dsDid, uint8_t dsRev,
                                      uint8_t dsVer, uint8_t dsUpPort, uint8_t dsLane0Cap,
                                      uint8_t dsLane1Port, uint8_t dsLane1Cap) {
    if (!slot || !slot->hostLane0Node) {
        return;
    }
    removeDownstreamTbNode(slot);

    // Refresh live Host Lane 0 speed & width (after lane bonding!)
    uint32_t hSpd0 = 0, hW0 = 0, hSupSpd0 = slot->lane0SupSpeed, hSupW0 = slot->lane0SupWidth;
    readLaneLinkCaps(0, slot->lane0Port, slot->lane0CapOff, &hSupSpd0, &hSupW0, &hSpd0, &hW0);
    if (hSpd0 == 0) hSpd0 = 0x04U;
    if (hW0 == 0)   hW0   = 0x01U;
    // Reflect actual negotiated speed/width on the active port
    tbSetPortLinkProperties(slot->hostLane0Node, slot->lane0Port, 0, slot->receptacleId,
                            hSpd0, hW0, hSpd0, hW0);

    // Read Downstream Lane 0 capabilities & live speed/width
    uint32_t dsSupSpd0 = 0x0cU, dsSupW0 = 0x03U, dsCurSpd0 = hSpd0, dsCurW0 = hW0;
    readLaneLinkCaps(dsRoute, dsUpPort, dsLane0Cap, &dsSupSpd0, &dsSupW0, &dsCurSpd0, &dsCurW0);
    if (dsCurSpd0 == 0) dsCurSpd0 = hSpd0;
    if (dsCurW0 == 0)   dsCurW0   = hW0;
    (void)dsLane1Port;
    (void)dsLane1Cap;

    // SPThunderboltReporter expects:
    //   Host IOThunderboltPort -> child IOThunderboltPort (upstream link) -> child IOThunderboltSwitchUSB4 (Depth=1)
    IOThunderboltPort *linkPort = OSTypeAlloc(IOThunderboltPort);
    if (!linkPort || !linkPort->init() || !linkPort->attach(slot->hostLane0Node)) {
        OSSafeReleaseNULL(linkPort);
        return;
    }
    char lpName[32];
    snprintf(lpName, sizeof(lpName), "IOThunderboltPort@%u", dsUpPort);
    linkPort->setName(lpName);
    tbSetPortLinkProperties(linkPort, dsUpPort, 0, 1,
                            dsCurSpd0, dsCurW0, dsCurSpd0, dsCurW0);
    slot->dsLinkPortNode = linkPort;

    IOThunderboltSwitchUSB4 *dsSw = OSTypeAlloc(IOThunderboltSwitchUSB4);
    if (!dsSw || !dsSw->init() || !dsSw->attach(linkPort)) {
        OSSafeReleaseNULL(dsSw);
        removeDownstreamTbNode(slot);
        return;
    }
    const char *vName = tbLookupVendorName(dsVid);
    const char *mName = tbLookupModelName(dsVid, dsDid);
    uint64_t dsUid = readRouterUID(dsRoute, dsVid, dsDid, dsLane0Cap != 0);
    uint32_t dsReportVer = (dsVer >= 0x10U) ? 0x20U : 0x03U;

    dsSw->setName("IOThunderboltSwitchUSB4");
    tbSetSwitchProperties(dsSw, 1, dsRoute, dsUid, dsVid, dsDid, dsRev,
                          dsReportVer, dsUpPort, vName, mName);
    slot->dsSwitchNode = dsSw;

    bumpTbGeneration();
    LOG("Stage 6: Published downstream %s %s on Receptacle %u (route=0x%llx uid=0x%llx spd=0x%x w=0x%x)",
        vName, mName, slot->receptacleId, (unsigned long long)dsRoute,
        (unsigned long long)dsUid, dsCurSpd0, dsCurW0);
}

void OpenUSB4::removeDownstreamTbNode(USB4PortSlot *slot) {
    if (!slot) {
        return;
    }
    bool hadDs = (slot->dsLinkPortNode != nullptr || slot->dsSwitchNode != nullptr);

    if (slot->dsSwPort1Node) {
        detachAndReleaseTbNode(slot->dsSwPort1Node, slot->dsSwitchNode);
        slot->dsSwPort1Node = nullptr;
    }
    if (slot->dsSwPort0Node) {
        detachAndReleaseTbNode(slot->dsSwPort0Node, slot->dsSwitchNode);
        slot->dsSwPort0Node = nullptr;
    }
    if (slot->dsSwitchNode) {
        detachAndReleaseTbNode(slot->dsSwitchNode, slot->dsLinkPortNode);
        slot->dsSwitchNode = nullptr;
    }
    if (slot->dsLinkPortNode) {
        detachAndReleaseTbNode(slot->dsLinkPortNode, slot->hostLane0Node);
        slot->dsLinkPortNode = nullptr;
    }

    // Reset Host Lane 0 back to full supported capability (Up to 40 Gb/s) when disconnected
    if (slot->hostLane0Node) {
        tbSetPortLinkProperties(slot->hostLane0Node, slot->lane0Port, 0, slot->receptacleId,
                                slot->lane0SupSpeed, slot->lane0SupWidth, 0, 0);
    }
    if (hadDs) {
        bumpTbGeneration();
    }
}

void OpenUSB4::teardownHostTbTopology() {
    for (uint8_t i = 0; i < MAX_USB4_PORTS; i++) {
        removeDownstreamTbNode(&fPorts[i]);
        if (fPorts[i].hostLane1Node) {
            detachAndReleaseTbNode(fPorts[i].hostLane1Node, fTbRootSwitch);
            fPorts[i].hostLane1Node = nullptr;
        }
        if (fPorts[i].hostLane0Node) {
            detachAndReleaseTbNode(fPorts[i].hostLane0Node, fTbRootSwitch);
            fPorts[i].hostLane0Node = nullptr;
        }
    }
    if (fTbRootSwitch) {
        detachAndReleaseTbNode(fTbRootSwitch, fTbController);
        fTbRootSwitch = nullptr;
    }
    if (fTbLocalNode) {
        detachAndReleaseTbNode(fTbLocalNode, this);
        fTbLocalNode = nullptr;
    }
    if (fTbController) {
        detachAndReleaseTbNode(fTbController, this);
        fTbController = nullptr;
    }
}

bool OpenUSB4::bringUpDownstreamPCIe(USB4PortSlot *slot) {
    if (!slot || slot->lane0Port == 0) {
        return false;
    }

    uint64_t dsRoute = slot->lane0Port;
    char prefix[32];
    snprintf(prefix, sizeof(prefix), "Stage3_DS_P%02u", slot->lane0Port);
    char pcieKey[40];
    snprintf(pcieKey, sizeof(pcieKey), "Stage4_PCIe_P%02u", slot->lane0Port);

    // Step 3.1: Unlock Host Router downstream Lane 0 (and Lane 1 if present) (Clears ADP_CS_4_LCK!)
    if (!unlockHostPort(slot->lane0Port)) {
        setProperty(pcieKey, "fail_unlock_host_port");
        return false;
    }
    if (slot->lane1Port != 0) {
        (void)unlockHostPort(slot->lane1Port);
    }
    IOSleep(20);

    uint32_t adpCs4L0 = 0;
    uint32_t preHostPcieCs0 = 0;
    (void)cfgRead(0, kUSB4SpacePort, slot->lane0Port, USB4_ADP_CS_4, 1, &adpCs4L0, 120);
    if (slot->hostPciePort != 0 && slot->hostPcieCapOff != 0) {
        (void)cfgRead(0, kUSB4SpacePort, slot->hostPciePort,
                      slot->hostPcieCapOff + USB4_ADP_PCIE_CS_0, 1, &preHostPcieCs0, 120);
    }
    uint16_t livePciVid = 0, livePciDid = 0;
    uint8_t  livePciRev = 0;
    bool hasLivePci = findLiveTRPChildPciId(slot, &livePciVid, &livePciDid, &livePciRev);

    // Step 3.2: Discover downstream router upstream port & Switch Header (with retries)
    uint32_t dw0 = 0;
    uint8_t dsUpPort = 0;
    bool gotDs = false;
    for (int attempt = 0; attempt < 5; attempt++) {
        if (cfgRead(dsRoute, kUSB4SpaceSwitch, 0, 0, 1, &dw0, 250, &dsUpPort)) {
            gotDs = true;
            break;
        }
        IOSleep(100);
    }
    if (!gotDs) {
        char diagKey[40], diagVal[192];
        snprintf(diagKey, sizeof(diagKey), "Stage4_DS_Diag_P%02u", slot->lane0Port);
        snprintf(diagVal, sizeof(diagVal), "rx=[%s] l0cs4=0x%08x hostPcie=0x%08x livePci=%u(%04x:%04x)",
                 fLastCfgDiag, adpCs4L0, preHostPcieCs0,
                 hasLivePci ? 1 : 0, livePciVid, livePciDid);
        setProperty(diagKey, diagVal);

        // If BIOS pre-boot already brought up a working 40G USB4 PCIe tunnel on this port's TRP
        // (e.g. NVMe already mounted at full speed) but the downstream control channel is muted,
        // adopt the active tunnel cleanly so System Information reports it and unplug/sleep teardown works!
        if (hasLivePci) {
            slot->tunnelActive = true;
            slot->ltrDirty = true;
            publishDownstreamTbNode(slot, dsRoute, livePciVid, livePciDid, livePciRev,
                                    0x20U, 1, 0, 0, 0);
            char adoptBuf[160];
            snprintf(adoptBuf, sizeof(adoptBuf),
                     "ACTIVE_PREBOOT_ADOPT hostP%u<->laneP%u pci=%04x:%04x hostCs0=0x%08x",
                     slot->hostPciePort, slot->lane0Port, livePciVid, livePciDid, preHostPcieCs0);
            setProperty(pcieKey, adoptBuf);
            LOG("STAGE 4 PCIE TUNNEL (PREBOOT ADOPTED): %s", adoptBuf);
            return true;
        }
        // Linux tb_scan_port() -> tb_scan_xdomain(): when an active CL0 lane has
        // no downstream switch reply and no pre-boot PCIe child, it may be a peer
        // Thunderbolt/USB4 host. Configure PORT_CS_19.PID and probe XDP UUID_REQUEST.
        if (!fIcmMode && fNetEnabled) {
            usb4PortSetXDomain(slot, true);
            slot->xdomainProbed = true;
            xdomainSendUuidRequest(dsRoute);
            setProperty(pcieKey, "xdomain_probing");
            LOG("SW CM: P%02u has no downstream switch; probing XDomain peer (route=0x%llx)",
                slot->lane0Port, (unsigned long long)dsRoute);
            return false;
        }
        setProperty(pcieKey, "fail_ds_no_reply");
        return false;
    }

    uint32_t dsSw[7] = {0};
    if (!cfgRead(dsRoute, kUSB4SpaceSwitch, 0, 0, 5, dsSw, 300)) {
        setProperty(pcieKey, "fail_ds_header_read");
        return false;
    }
    (void)cfgRead(dsRoute, kUSB4SpaceSwitch, 0, 5, 2, &dsSw[5], 200);

    uint16_t vid      = static_cast<uint16_t>(dsSw[0] & 0xffffU);
    uint16_t did      = static_cast<uint16_t>((dsSw[0] >> 16) & 0xffffU);
    uint8_t  firstCap = static_cast<uint8_t>(dsSw[1] & 0xffU);
    uint8_t  maxPort  = static_cast<uint8_t>((dsSw[1] >> 14) & 0x3fU);
    uint8_t  rev      = static_cast<uint8_t>((dsSw[1] >> 24) & 0xffU);
    uint8_t  dsVer    = static_cast<uint8_t>((dsSw[4] >> 24) & 0xffU);

    // Step 3.3: Configure Downstream Router (tb_switch_configure + usb4_switch_setup + CV)
    uint8_t dsCmuv = (dsVer >= 0x20U) ? USB4_VERSION_2_0 : USB4_VERSION_1_0;
    uint32_t cfgSw[4];
    cfgSw[0] = (dsSw[1] & ~((0x3fU << 8) | (0x7U << 20)))
             | ((static_cast<uint32_t>(dsUpPort) & 0x3fU) << 8)
             | (1U << 20); // depth = 1
    cfgSw[1] = static_cast<uint32_t>(dsRoute & 0xffffffffULL); // route_lo
    cfgSw[2] = USB4_ROUTER_CS_3_V;                             // route_hi = 0, enabled = 1
    cfgSw[3] = (dsSw[4] & 0xffff0000U) | (static_cast<uint32_t>(dsCmuv) << 8) | 0xffU;

    if (!cfgWrite(dsRoute, kUSB4SpaceSwitch, 0, USB4_ROUTER_CS_1, 4, cfgSw, 300)) {
        setProperty(pcieKey, "fail_ds_cfg_write");
        return false;
    }

    bool dsSetupOk = true;
    if (dsVer >= 0x10U) {
        // usb4_switch_setup(): enable PTO + UTO, clear CNS, wait for RR
        uint32_t cs5 = 0;
        if (cfgRead(dsRoute, kUSB4SpaceSwitch, 0, USB4_ROUTER_CS_5, 1, &cs5, 200)) {
            cs5 |= USB4_ROUTER_CS_5_PTO | USB4_ROUTER_CS_5_UTO;
            cs5 &= ~USB4_ROUTER_CS_5_CNS;
            if (!cfgWrite(dsRoute, kUSB4SpaceSwitch, 0, USB4_ROUTER_CS_5, 1, &cs5, 200) ||
                !waitForRouterBit(dsRoute, USB4_ROUTER_CS_6, USB4_ROUTER_CS_6_RR, USB4_ROUTER_CS_6_RR, 500)) {
                dsSetupOk = false;
            }
        } else {
            dsSetupOk = false;
        }

        // usb4_switch_configuration_valid(): set CV, wait for CR
        if (dsSetupOk) {
            if (cfgRead(dsRoute, kUSB4SpaceSwitch, 0, USB4_ROUTER_CS_5, 1, &cs5, 200)) {
                cs5 |= USB4_ROUTER_CS_5_CV;
                if (!cfgWrite(dsRoute, kUSB4SpaceSwitch, 0, USB4_ROUTER_CS_5, 1, &cs5, 200) ||
                    !waitForRouterBit(dsRoute, USB4_ROUTER_CS_6, USB4_ROUTER_CS_6_CR, USB4_ROUTER_CS_6_CR, 500)) {
                    dsSetupOk = false;
                }
            } else {
                dsSetupOk = false;
            }
        }
    }

    // Re-read CS5 & CS6 after setup
    (void)cfgRead(dsRoute, kUSB4SpaceSwitch, 0, 5, 2, &dsSw[5], 200);

    char summary[240];
    snprintf(summary, sizeof(summary),
             "route=0x%llx VID=0x%04x DID=0x%04x up=%u maxPort=%u rev=0x%02x ver=0x%02x setup=%u cs5=0x%08x cs6=0x%08x",
             (unsigned long long)dsRoute, vid, did, dsUpPort, maxPort, rev,
             dsVer, dsSetupOk ? 1 : 0, dsSw[5], dsSw[6]);
    setProperty(prefix, summary);
    LOG("DOWNSTREAM ROUTER: %s", summary);

    char capsStr[128];
    dumpCapList(dsRoute, kUSB4SpaceSwitch, 0, firstCap, capsStr, sizeof(capsStr));
    if (capsStr[0] != '\0') {
        char capKey[48];
        snprintf(capKey, sizeof(capKey), "%s_Caps", prefix);
        setProperty(capKey, capsStr);
    }

    // Step 3.4: Enumerate ALL active Downstream Router ports
    uint8_t dsLane0Cap = 0;
    uint8_t dsLane1Port = static_cast<uint8_t>(dsUpPort + 1);
    uint8_t dsLane1Cap = 0;
    uint8_t dsPcieUpPort = 0;
    uint8_t dsPcieCapOff = 0;

    uint8_t limit = (maxPort > 24) ? 24 : maxPort;
    for (uint8_t p = 1; p <= limit; p++) {
        uint32_t ph[8] = {0};
        if (!cfgRead(dsRoute, kUSB4SpacePort, p, 0, 8, ph, 150)) {
            continue;
        }
        uint16_t pVid  = static_cast<uint16_t>(ph[0] & 0xffffU);
        uint16_t pDid  = static_cast<uint16_t>((ph[0] >> 16) & 0xffffU);
        uint8_t  pCap  = static_cast<uint8_t>(ph[1] & 0xffU);
        uint32_t pType = ph[2] & 0xffffffU;
        uint16_t inHop = static_cast<uint16_t>(ph[5] & 0x7ffU);
        uint16_t outHop= static_cast<uint16_t>((ph[5] >> 11) & 0x7ffU);
        if (pType == kUSB4PortInactive) {
            continue;
        }

        char pCaps[96];
        uint8_t laneCapOff = 0;
        uint8_t adapCapOff = 0;
        dumpCapList(dsRoute, kUSB4SpacePort, p, pCap, pCaps, sizeof(pCaps), &laneCapOff, &adapCapOff);

        char extra[80] = "";
        if (pType == kUSB4PortLane && laneCapOff != 0) {
            if (p == dsUpPort) {
                dsLane0Cap = laneCapOff;
            } else if (p == dsLane1Port) {
                dsLane1Cap = laneCapOff;
            }
            uint32_t lc[2] = {0};
            if (cfgRead(dsRoute, kUSB4SpacePort, p, laneCapOff, 2, lc, 120)) {
                uint32_t state = (lc[1] >> 26) & 0xfU;
                uint32_t speed = (lc[1] >> 16) & 0xfU;
                uint32_t width = (lc[1] >> 20) & 0x3fU;
                snprintf(extra, sizeof(extra), " st=%u(%s) spd=%u w=%u",
                         state, usb4LaneStateName(state), speed, width);
            }
        } else if (pType == kUSB4PortPCIeUp && dsPcieUpPort == 0) {
            dsPcieUpPort = p;
            dsPcieCapOff = adapCapOff;
        }

        char pKey[48];
        char pVal[224];
        snprintf(pKey, sizeof(pKey), "%s_P%02u", prefix, p);
        snprintf(pVal, sizeof(pVal), "%s(0x%06x) vid=0x%04x did=0x%04x hops=%u/%u caps=[%s]%s",
                 usb4PortTypeName(pType), pType, pVid, pDid, inHop, outHop, pCaps, extra);
        setProperty(pKey, pVal);
        LOG("  DS route=0x%llx Port %02u: %s", (unsigned long long)dsRoute, p, pVal);
    }

    // Step 3.5: Attempt Dual-Lane Bonding (40 Gbps)
    bool bonded = enableLaneBonding(slot, dsRoute, dsUpPort, dsLane0Cap, dsLane1Port, dsLane1Cap);
    char bondKey[40];
    snprintf(bondKey, sizeof(bondKey), "Stage3_Bonding_P%02u", slot->lane0Port);
    setProperty(bondKey, bonded ? "bonded_dual_lane" : "single_lane");

    // Step 4: Build & Activate Bidirectional PCIe Tunnel!
    if (slot->hostPciePort == 0 || slot->hostPcieCapOff == 0) {
        setProperty(pcieKey, "fail_no_host_pcie_down");
        return false;
    }
    if (dsPcieUpPort == 0 || dsPcieCapOff == 0) {
        setProperty(pcieKey, "fail_no_ds_pcie_up");
        return false;
    }

    uint8_t hostLaneCred = calcLaneCredits(0, slot->lane0Port, bonded);
    uint8_t dsLaneCred   = calcLaneCredits(dsRoute, dsUpPort, bonded);

    // Check existing pre-boot PCIe tunnel state before programming hops:
    // - If TRP already has a live working PCIe device AND both ends have PE=1, adopt it cleanly
    //   without bouncing PE=0 (avoids "Disk Not Ejected Properly" on cold-booted NVMe drives!).
    // - Only bounce PE=0 if PE=1 is wedged WITHOUT any live PCI child on TRP.
    uint32_t preHostCs0 = 0;
    uint32_t preDsCs0   = 0;
    (void)cfgRead(0, kUSB4SpacePort, slot->hostPciePort,
                  slot->hostPcieCapOff + USB4_ADP_PCIE_CS_0, 1, &preHostCs0, 150);
    (void)cfgRead(dsRoute, kUSB4SpacePort, dsPcieUpPort,
                  dsPcieCapOff + USB4_ADP_PCIE_CS_0, 1, &preDsCs0, 150);
    if (hasLivePci && (preHostCs0 & USB4_ADP_PCIE_CS_0_PE) && (preDsCs0 & USB4_ADP_PCIE_CS_0_PE)) {
        usb4PortSetConfigured(slot, true);
        slot->tunnelActive = true;
        slot->ltrDirty = true;
        publishDownstreamTbNode(slot, dsRoute, vid, did, rev, dsVer,
                                dsUpPort, dsLane0Cap, dsLane1Port, dsLane1Cap);
        char adoptSummary[200];
        snprintf(adoptSummary, sizeof(adoptSummary),
                 "ACTIVE_ADOPTED hostP%u<->laneP%u<->dsLaneP%u<->dsPcieP%u bonded=%u hostCs0=0x%08x dsCs0=0x%08x",
                 slot->hostPciePort, slot->lane0Port, dsUpPort, dsPcieUpPort,
                 bonded ? 1 : 0, preHostCs0, preDsCs0);
        setProperty(pcieKey, adoptSummary);
        LOG("STAGE 4 PCIE TUNNEL (ADOPTED): %s", adoptSummary);
        return true;
    }
    if (!hasLivePci && ((preHostCs0 & USB4_ADP_PCIE_CS_0_PE) || (preDsCs0 & USB4_ADP_PCIE_CS_0_PE))) {
        uint32_t zero = 0;
        (void)cfgWrite(0, kUSB4SpacePort, slot->hostPciePort,
                       slot->hostPcieCapOff + USB4_ADP_PCIE_CS_0, 1, &zero, 150);
        (void)cfgWrite(dsRoute, kUSB4SpacePort, dsPcieUpPort,
                       dsPcieCapOff + USB4_ADP_PCIE_CS_0, 1, &zero, 150);
        (void)deactivateHop(0, slot->hostPciePort, USB4_PCI_HOPID);
        (void)deactivateHop(0, slot->lane0Port, USB4_PCI_HOPID);
        LOG("bringUpDownstreamPCIe: bounced dead pre-boot PCIe link on P%02u (hostCs0=0x%08x dsCs0=0x%08x)",
            slot->lane0Port, preHostCs0, preDsCs0);
        setProperty("Stage4_ColdBoot_Reset", "bounced_dead_preboot");
        IOSleep(800);
    }

    // 4 Hop entries (HopID 8, priority 3, weight 1, matching Linux tb_tunnel_alloc_pci + tb_path_activate):
    // Down Hop 0: Host PCIE_DOWN (source) -> Host LANE 0
    bool ok = programHop(0, slot->hostPciePort, USB4_PCI_HOPID,
                         USB4_PCI_HOPID, slot->lane0Port, true,
                         false, 0, true, true);
    // Down Hop 1: Device LANE 0 (internal->dest) -> Device PCIE_UP
    if (ok) {
        ok = programHop(dsRoute, dsUpPort, USB4_PCI_HOPID,
                        USB4_PCI_HOPID, dsPcieUpPort, true,
                        true, dsLaneCred, true, false);
    }
    // Up Hop 0: Device PCIE_UP (source) -> Device LANE 0
    if (ok) {
        ok = programHop(dsRoute, dsPcieUpPort, USB4_PCI_HOPID,
                        USB4_PCI_HOPID, dsUpPort, true,
                        false, 0, true, true);
    }
    // Up Hop 1: Host LANE 0 (internal->dest) -> Host PCIE_DOWN
    if (ok) {
        ok = programHop(0, slot->lane0Port, USB4_PCI_HOPID,
                        USB4_PCI_HOPID, slot->hostPciePort, true,
                        true, hostLaneCred, true, false);
    }
    if (!ok) {
        setProperty(pcieKey, "fail_hop_program");
        return false;
    }

    // Before activating PCIe tunnel, shrink any empty sibling TRP's stale hardware Subordinate Bus
    // so IOPCIFamily's newly assigned bus range for this TRP will never collide with an unplugged sibling!
    shrinkEmptyTRPSubordinate(slot);

    // Activate PCIe Adapters in exact Linux tb_pci_activate() order: dst (PCIE_UP) first, then src (PCIE_DOWN)!
    uint32_t peWord = USB4_ADP_PCIE_CS_0_PE;
    if (!cfgWrite(dsRoute, kUSB4SpacePort, dsPcieUpPort,
                  dsPcieCapOff + USB4_ADP_PCIE_CS_0, 1, &peWord, 200)) {
        setProperty(pcieKey, "fail_enable_ds_pcie_up");
        return false;
    }
    if (!cfgWrite(0, kUSB4SpacePort, slot->hostPciePort,
                  slot->hostPcieCapOff + USB4_ADP_PCIE_CS_0, 1, &peWord, 200)) {
        setProperty(pcieKey, "fail_enable_host_pcie_down");
        return false;
    }

    usb4PortSetConfigured(slot, true);
    slot->tunnelActive = true;
    slot->ltrDirty = true;
    publishDownstreamTbNode(slot, dsRoute, vid, did, rev, dsVer,
                            dsUpPort, dsLane0Cap, dsLane1Port, dsLane1Cap);
    IOSleep(100);

    // Read back ADP_PCIE_CS_0 on both ends (bit 31 = PE, bits [28:25] = LTSSM)
    uint32_t hostPcieCs0 = 0;
    uint32_t dsPcieCs0   = 0;
    (void)cfgRead(0, kUSB4SpacePort, slot->hostPciePort,
                  slot->hostPcieCapOff + USB4_ADP_PCIE_CS_0, 1, &hostPcieCs0, 150);
    (void)cfgRead(dsRoute, kUSB4SpacePort, dsPcieUpPort,
                  dsPcieCapOff + USB4_ADP_PCIE_CS_0, 1, &dsPcieCs0, 150);

    char pcieSummary[200];
    snprintf(pcieSummary, sizeof(pcieSummary),
             "ACTIVE hostP%u<->laneP%u<->dsLaneP%u<->dsPcieP%u bonded=%u cred=%u/%u hostCs0=0x%08x dsCs0=0x%08x",
             slot->hostPciePort, slot->lane0Port, dsUpPort, dsPcieUpPort,
             bonded ? 1 : 0, hostLaneCred, dsLaneCred, hostPcieCs0, dsPcieCs0);
    setProperty(pcieKey, pcieSummary);
    LOG("STAGE 4 PCIE TUNNEL: %s", pcieSummary);
    return true;
}

bool OpenUSB4::configureHostRouter(uint32_t sw[7], uint8_t upstreamPort) {
    // Matches Linux tb_switch_alloc() + tb_switch_configure():
    // ROUTER_CS_4[31:24] = USB4 Version (0x10 = v1.0, 0x20 = v2.0).
    uint8_t hrVer = static_cast<uint8_t>((sw[4] >> 24) & 0xffU);
    uint8_t cmuv  = (hrVer >= 0x20U) ? USB4_VERSION_2_0 : USB4_VERSION_1_0;
    fHostVer = hrVer;

    uint32_t newSw[4];
    newSw[0] = (sw[1] & ~((0x3fU << 8) | (0x7U << 20)))
             | ((static_cast<uint32_t>(upstreamPort) & 0x3fU) << 8); // ROUTER_CS_1: upstream_port, depth=0
    newSw[1] = 0;                                                    // ROUTER_CS_2: route_lo = 0
    newSw[2] = USB4_ROUTER_CS_3_V;                                   // ROUTER_CS_3: route_hi = 0, enabled = 1
    newSw[3] = (sw[4] & 0xffff0000U) | (static_cast<uint32_t>(cmuv) << 8) | 0xffU; // ROUTER_CS_4

    bool wrote = cfgWrite(0, kUSB4SpaceSwitch, 0, USB4_ROUTER_CS_1, 4, newSw, 300);
    if (!wrote) {
        LOG("configureHostRouter: cfgWrite(ROUTER_CS_1..4) FAILED");
        setProperty("Stage3_HR_Config", "write_failed");
        return false;
    }
    // NOTE: Linux tb_switch_configure() then calls usb4_switch_setup(sw)
    // (usb4.c). That file is not available in linux_src yet, so it is not
    // ported here.

    if (cfgRead(0, kUSB4SpaceSwitch, 0, 0, 5, sw, 300)) {
        (void)cfgRead(0, kUSB4SpaceSwitch, 0, 5, 2, &sw[5], 200);
        char afterBuf[192];
        snprintf(afterBuf, sizeof(afterBuf),
                 "up=%u cs1=0x%08x cs3=0x%08x cs4=0x%08x cs5=0x%08x cs6=0x%08x",
                 upstreamPort, sw[1], sw[3], sw[4], sw[5], sw[6]);
        setProperty("Stage3_HR_After", afterBuf);
        setProperty("Stage3_HR_Config", "configured_ok");
        LOG("configureHostRouter: SUCCESS! %s", afterBuf);
        return true;
    }
    setProperty("Stage3_HR_Config", "reread_failed");
    return false;
}

// Read-only link-layer/training diagnostics for PHY power, lane adapter state,
// target/current speed+width, lane bonding and USB4 port CS_18/CS_19. Safe in
// ICM mode (no router writes) and used to trace link negotiation/training.
void OpenUSB4::publishLinkDiagnostics(const char *tag) {
    if (!fRingsStarted || !fBar0Base || !tag) {
        return;
    }
    char buf[256];
    int pos = 0;

    uint32_t sw[5] = {0};
    if (cfgRead(0, kUSB4SpaceSwitch, 0, 0, 5, sw, 120)) {
        pos = snprintf(buf, sizeof(buf), "sw_en=%u up=%u cmuv=0x%02x",
                       (sw[3] & USB4_ROUTER_CS_3_V) ? 1 : 0,
                       (sw[1] >> 8) & 0x3fU, (sw[4] >> 8) & 0xffU);
    } else {
        pos = snprintf(buf, sizeof(buf), "sw=err");
    }
    if (pos < 0) pos = 0;

    auto appendLane = [&](const char *name, uint8_t port, uint8_t capOff,
                          uint32_t *outCs0, uint32_t *outCs1) {
        if (pos >= static_cast<int>(sizeof(buf)) - 1 || !port || !capOff) {
            return;
        }
        size_t rem = sizeof(buf) - static_cast<size_t>(pos);
        uint32_t lc[2] = {0, 0};
        if (!cfgRead(0, kUSB4SpacePort, port, capOff, 2, lc, 120)) {
            int n = snprintf(buf + pos, rem, " %s=err", name);
            if (n > 0 && static_cast<size_t>(n) < rem) pos += n;
            return;
        }
        if (outCs0) *outCs0 = lc[0];
        if (outCs1) *outCs1 = lc[1];
        uint32_t st   = (lc[1] >> 26) & 0xfU;
        uint32_t cSpd = (lc[1] >> 16) & 0xfU;
        uint32_t cWid = (lc[1] >> 20) & 0x3fU;
        uint32_t sSpd = (lc[0] >> 16) & 0xfU;
        uint32_t sWid = (lc[0] >> 20) & 0x3fU;
        uint32_t tSpd = lc[1] & 0xfU;
        uint32_t tWid = (lc[1] >> 4) & 0x3U;
        uint32_t ld = (lc[1] & USB4_LANE_CS_1_LD) ? 1 : 0;
        uint32_t lb = (lc[1] & USB4_LANE_CS_1_LB) ? 1 : 0;
        int n = snprintf(buf + pos, rem,
                         " %s:p%u st=%u(%s) spd=0x%x w=%u sup=0x%x/0x%x tgt=0x%x/%u ld=%u lb=%u",
                         name, port, st, usb4LaneStateName(st), cSpd, cWid,
                         sSpd, sWid, tSpd, tWid, ld, lb);
        if (n > 0 && static_cast<size_t>(n) < rem) pos += n;
    };

    for (uint8_t i = 0; i < fPortCount && i < MAX_USB4_PORTS; i++) {
        USB4PortSlot *s = &fPorts[i];
        if (!s->lane0Port || !s->lane0CapOff) {
            continue;
        }
        char n0[12], n1[12];
        snprintf(n0, sizeof(n0), "s%uL0", i);
        appendLane(n0, s->lane0Port, s->lane0CapOff, &s->lane0CS0, &s->lane0CS1);
        if (s->lane0CS0) {
            s->lane0SupSpeed = (s->lane0CS0 >> 16) & 0xfU;
            s->lane0SupWidth = (s->lane0CS0 >> 20) & 0x3fU;
        }
        if (s->lane0CS1) {
            s->lastLaneState = static_cast<uint8_t>((s->lane0CS1 >> 26) & 0xfU);
        }
        if (s->lane1Port && s->lane1CapOff) {
            snprintf(n1, sizeof(n1), "s%uL1", i);
            appendLane(n1, s->lane1Port, s->lane1CapOff, &s->lane1CS0, &s->lane1CS1);
            if (s->lane1CS0) {
                s->lane1SupSpeed = (s->lane1CS0 >> 16) & 0xfU;
                s->lane1SupWidth = (s->lane1CS0 >> 20) & 0x3fU;
            }
        }
        if (s->usb4CapOff && pos < static_cast<int>(sizeof(buf)) - 1) {
            size_t rem = sizeof(buf) - static_cast<size_t>(pos);
            uint32_t cs18 = 0, cs19 = 0;
            (void)cfgRead(0, kUSB4SpacePort, s->lane0Port, s->usb4CapOff + USB4_PORT_CS_18, 1, &cs18, 100);
            (void)cfgRead(0, kUSB4SpacePort, s->lane0Port, s->usb4CapOff + USB4_PORT_CS_19, 1, &cs19, 100);
            int n = snprintf(buf + pos, rem,
                             " u4[cs18=0x%08x BE=%u TCM=%u cs19=0x%08x PC=%u DPR=%u]",
                             cs18, (cs18 & USB4_PORT_CS_18_BE) ? 1 : 0,
                             (cs18 & USB4_PORT_CS_18_TCM) ? 1 : 0,
                             cs19, (cs19 & USB4_PORT_CS_19_PC) ? 1 : 0,
                             (cs19 & USB4_PORT_CS_19_DPR) ? 1 : 0);
            if (n > 0 && static_cast<size_t>(n) < rem) pos += n;
        }
    }

    setProperty("Stage8_Link", buf);
    if (!fLinkDiagValid || strcmp(buf, fLinkDiagLast) != 0) {
        snprintf(fLinkDiagLast, sizeof(fLinkDiagLast), "%s", buf);
        fLinkDiagValid = true;
        char key[64];
        snprintf(key, sizeof(key), "Stage8_Link_%s", tag);
        setProperty(key, buf);
        LOG("LINK[%s]: %s", tag, buf);
    }
}

// Firmware ICM path: the ICM firmware owns link/tunnel management, so only
// read the host router configuration space (like Linux tb_switch_alloc() in
// ICM mode) and publish reporting nodes. Never write ROUTER_CS_*/lane state.
bool OpenUSB4::enumerateHostRouterICM() {
    uint32_t sw[7] = {0};
    uint32_t firstDw = 0;
    uint8_t upstreamPort = 0;
    bool ok = false;

    for (int attempt = 0; attempt < 5; attempt++) {
        if (cfgRead(0, kUSB4SpaceSwitch, 0, 0, 1, &firstDw, 250, &upstreamPort)) {
            ok = true;
            break;
        }
        IOSleep(100);
    }
    if (!ok) {
        setProperty("Stage2_HostRouter_Status", "timeout");
        publishStage2Diag("HR_Fail");
        return false;
    }

    (void)cfgRead(0, kUSB4SpaceSwitch, 0, 0, 5, sw, 400);
    (void)cfgRead(0, kUSB4SpaceSwitch, 0, 5, 2, &sw[5], 200);

    uint16_t vid     = static_cast<uint16_t>(sw[0] & 0xffffU);
    uint16_t did     = static_cast<uint16_t>((sw[0] >> 16) & 0xffffU);
    uint8_t upPort   = static_cast<uint8_t>((sw[1] >> 8) & 0x3fU);
    uint8_t rev      = static_cast<uint8_t>((sw[1] >> 24) & 0xffU);
    uint8_t tbVer    = static_cast<uint8_t>((sw[4] >> 24) & 0xffU);
    fHostUpPort = upPort;
    // Populate deterministic local XDomain UUID from Host Router VS_CAP_10/11
    // (matches Linux icm_icl_set_uuid) so SW CM can reply to XDP UUID_REQUEST immediately.
    if (fPCIDevice) {
        uint32_t c10 = fPCIDevice->configRead32(NHI_CFG_VS_CAP_10);
        uint32_t c11 = fPCIDevice->configRead32(NHI_CFG_VS_CAP_11);
        memcpy(fSwCmLocalUuid, &c10, 4);
        memcpy(fSwCmLocalUuid + 4, &c11, 4);
        memset(fSwCmLocalUuid + 8, 0xff, 8);
        if (!fXdUp) {
            memcpy(fXdLocalUuid, fSwCmLocalUuid, 16);
            memcpy(fXdRootUuid, fSwCmLocalUuid, 16);
        }
    }
    bool enabled     = (sw[3] & USB4_ROUTER_CS_3_V) != 0;

    setProperty("Stage2_HostRouter_Status", "ok");
    char hrSummary[192];
    snprintf(hrSummary, sizeof(hrSummary),
             "ICM VID=0x%04x DID=0x%04x up=%u rev=0x%02x en=%u ver=0x%02x",
             vid, did, upPort, rev, enabled ? 1 : 0, tbVer);
    setProperty("Stage2_HostRouter", hrSummary);
    LOG("ICM HOST ROUTER: %s", hrSummary);

    fHostVer = tbVer;

    // Read-only port scan for System Information reporting (no writes: the
    // firmware ICM owns all link/tunnel state).
    bzero(fPorts, sizeof(fPorts));
    fPortCount = 0;
    uint8_t maxPort = static_cast<uint8_t>((sw[1] >> 14) & 0x3fU);
    uint8_t limit = (maxPort > 32) ? 32 : maxPort;
    uint8_t pcieDownPorts[MAX_USB4_PORTS] = {0};
    uint8_t pcieDownCaps[MAX_USB4_PORTS]  = {0};
    uint8_t pcieDownCount = 0;
    for (uint8_t p = 1; p <= limit; p++) {
        uint32_t ph[8] = {0};
        if (!cfgRead(0, kUSB4SpacePort, p, 0, 8, ph, 150)) {
            continue;
        }
        uint8_t pCap   = static_cast<uint8_t>(ph[1] & 0xffU);
        uint32_t pType = ph[2] & 0xffffffU;
        if (pType == kUSB4PortInactive) {
            continue;
        }
        char pCaps[96];
        uint8_t laneCapOff = 0, adapCapOff = 0, usb4CapOff = 0;
        dumpCapList(0, kUSB4SpacePort, p, pCap, pCaps, sizeof(pCaps),
                    &laneCapOff, &adapCapOff, &usb4CapOff);
        if (pType == kUSB4PortLane && laneCapOff != 0) {
            uint32_t lc[2] = {0};
            uint8_t laneState = 0xff;
            uint32_t maxInHop = ph[5] & 0x7ffU;
            if ((p % 2 == 1) && maxInHop >= 1 && maxInHop <= 0x3ffU) {
                fLocalMaxHop = maxInHop;
            }
            if (cfgRead(0, kUSB4SpacePort, p, laneCapOff, 2, lc, 150)) {
                laneState = static_cast<uint8_t>((lc[1] >> 26) & 0xfU);
            }
            if ((p % 2 == 1) && fPortCount < MAX_USB4_PORTS) {
                fPorts[fPortCount].lane0Port = p;
                fPorts[fPortCount].lane0CapOff = laneCapOff;
                fPorts[fPortCount].usb4CapOff = usb4CapOff;
                fPorts[fPortCount].lastLaneState = laneState;
                fPortCount++;
            } else if ((p % 2 == 0) && fPortCount > 0 &&
                       fPorts[fPortCount - 1].lane0Port == p - 1) {
                fPorts[fPortCount - 1].lane1Port = p;
                fPorts[fPortCount - 1].lane1CapOff = laneCapOff;
            }
        } else if (pType == kUSB4PortPCIeDown && pcieDownCount < MAX_USB4_PORTS) {
            pcieDownPorts[pcieDownCount] = p;
            pcieDownCaps[pcieDownCount]  = adapCapOff;
            pcieDownCount++;
        }
        char key[32];
        char val[240];
        snprintf(key, sizeof(key), "Stage2_Port_%02u", p);
        snprintf(val, sizeof(val), "%s(0x%06x) caps=[%s]",
                 usb4PortTypeName(pType), pType, pCaps);
        setProperty(key, val);
    }
    for (uint8_t i = 0; i < fPortCount && i < pcieDownCount; i++) {
        fPorts[i].hostPciePort   = pcieDownPorts[i];
        fPorts[i].hostPcieCapOff = pcieDownCaps[i];
    }
    publishHostTbTopology(vid, did, rev, upPort, tbVer);
    publishLinkDiagnostics("ICM_Init");
    return true;
}

bool OpenUSB4::enumerateHostRouter() {
    uint32_t sw[7] = {0};
    uint32_t firstDw = 0;
    uint8_t upstreamPort = 0;

    // After _PS0 + _SB._OSC USB4 Grant + ForcePower/LTR, retry up to 5 times while firmware hands off
    // NOTE: do NOT override fUseZeroSof here; caller controls SOF=0 vs SOF=PDF retries.
    bool ok = false;
    for (int attempt = 0; attempt < 5; attempt++) {
        if (cfgRead(0, kUSB4SpaceSwitch, 0, 0, 1, &firstDw, 250, &upstreamPort)) {
            ok = true;
            break;
        }
        IOSleep(100);
    }

    if (ok) {
        ok = cfgRead(0, kUSB4SpaceSwitch, 0, 0, 5, sw, 400);
    }

    if (!ok) {
        LOG("enumerateHostRouter: FAILED (TX_CP=0x%08x RX_CP=0x%08x diag=%s)",
            readMMIO32(NHI_REG_TX_RING_BASE + 8),
            readMMIO32(NHI_REG_RX_RING_BASE + 8),
            fLastCfgDiag);
        setProperty("Stage2_HostRouter_Status", "timeout");
        setProperty("Stage2_Fail_LastCfgDiag", fLastCfgDiag);
        publishHexProp("Stage2_Fail_TX_CP", readMMIO32(NHI_REG_TX_RING_BASE + 8), 32);
        publishHexProp("Stage2_Fail_RX_CP", readMMIO32(NHI_REG_RX_RING_BASE + 8), 32);
        publishStage2Diag("HR_Fail");
        return false;
    }

    (void)cfgRead(0, kUSB4SpaceSwitch, 0, 5, 2, &sw[5], 200);

    setProperty("Stage2_HR_UpstreamPort", (uint64_t)upstreamPort, 32);
    publishHexProp("Stage2_TX_CP_After", readMMIO32(NHI_REG_TX_RING_BASE + 8), 32);
    publishHexProp("Stage2_RX_CP_After", readMMIO32(NHI_REG_RX_RING_BASE + 8), 32);

    char beforeBuf[192];
    snprintf(beforeBuf, sizeof(beforeBuf),
             "cs1=0x%08x cs3=0x%08x cs4=0x%08x cs5=0x%08x cs6=0x%08x",
             sw[1], sw[3], sw[4], sw[5], sw[6]);
    setProperty("Stage3_HR_Before", beforeBuf);

    // Stage 3A: Configure Host Router (upstream_port, enabled=1, cmuv=0x20/0x10, plug_events_delay=0xff)
    configureHostRouter(sw, upstreamPort);

    uint16_t vid     = static_cast<uint16_t>(sw[0] & 0xffffU);
    uint16_t did     = static_cast<uint16_t>((sw[0] >> 16) & 0xffffU);
    uint8_t firstCap = static_cast<uint8_t>(sw[1] & 0xffU);
    uint8_t upPort   = static_cast<uint8_t>((sw[1] >> 8) & 0x3fU);
    uint8_t maxPort  = static_cast<uint8_t>((sw[1] >> 14) & 0x3fU);
    uint8_t rev      = static_cast<uint8_t>((sw[1] >> 24) & 0xffU);
    bool enabled     = (sw[3] & USB4_ROUTER_CS_3_V) != 0;
    uint8_t cmuv     = static_cast<uint8_t>((sw[4] >> 8) & 0xffU);
    uint8_t tbVer    = static_cast<uint8_t>((sw[4] >> 24) & 0xffU);
    fHostUpPort = upPort;
    // Populate deterministic local XDomain UUID from Host Router VS_CAP_10/11
    // (matches Linux icm_icl_set_uuid) so SW CM can reply to XDP UUID_REQUEST immediately.
    if (fPCIDevice) {
        uint32_t c10 = fPCIDevice->configRead32(NHI_CFG_VS_CAP_10);
        uint32_t c11 = fPCIDevice->configRead32(NHI_CFG_VS_CAP_11);
        memcpy(fSwCmLocalUuid, &c10, 4);
        memcpy(fSwCmLocalUuid + 4, &c11, 4);
        memset(fSwCmLocalUuid + 8, 0xff, 8);
        if (!fXdUp) {
            memcpy(fXdLocalUuid, fSwCmLocalUuid, 16);
            memcpy(fXdRootUuid, fSwCmLocalUuid, 16);
        }
    }

    LOG("HOST ROUTER SUCCESS! VID=0x%04x DID=0x%04x maxPort=%u up=%u cap=0x%02x rev=0x%02x en=%u cmuv=0x%02x ver=0x%02x",
        vid, did, maxPort, upPort, firstCap, rev, enabled ? 1 : 0, cmuv, tbVer);

    setProperty("Stage2_HostRouter_Status", "ok");
    char hrSummary[192];
    snprintf(hrSummary, sizeof(hrSummary),
             "VID=0x%04x DID=0x%04x maxPort=%u up=%u cap=0x%02x rev=0x%02x en=%u cmuv=0x%02x ver=0x%02x",
             vid, did, maxPort, upPort, firstCap, rev, enabled ? 1 : 0, cmuv, tbVer);
    setProperty("Stage2_HostRouter", hrSummary);

    char hrCaps[128];
    dumpCapList(0, kUSB4SpaceSwitch, 0, firstCap, hrCaps, sizeof(hrCaps));
    if (hrCaps[0] != '\0') {
        setProperty("Stage3_HR_Caps", hrCaps);
    }

    teardownHostTbTopology();
    for (uint8_t i = 0; i < MAX_USB4_PORTS; i++) {
        OSSafeReleaseNULL(fPorts[i].trpBridge);
    }
    bzero(fPorts, sizeof(fPorts));
    fPortCount = 0;
    uint8_t pcieDownPorts[MAX_USB4_PORTS] = {0};
    uint8_t pcieDownCaps[MAX_USB4_PORTS]  = {0};
    uint8_t pcieDownCount = 0;

    uint8_t limit = (maxPort > 32) ? 32 : maxPort;
    for (uint8_t p = 1; p <= limit; p++) {
        uint32_t ph[8] = {0};
        if (!cfgRead(0, kUSB4SpacePort, p, 0, 8, ph, 150)) {
            continue;
        }
        uint16_t pVid  = static_cast<uint16_t>(ph[0] & 0xffffU);
        uint16_t pDid  = static_cast<uint16_t>((ph[0] >> 16) & 0xffffU);
        uint8_t pCap   = static_cast<uint8_t>(ph[1] & 0xffU);
        uint32_t pType = ph[2] & 0xffffffU;
        uint8_t pNum   = static_cast<uint8_t>((ph[3] >> 20) & 0x3fU);
        uint16_t inHop = static_cast<uint16_t>(ph[5] & 0x7ffU);
        uint16_t outHop= static_cast<uint16_t>((ph[5] >> 11) & 0x7ffU);

        if (pType == kUSB4PortInactive) {
            continue;
        }

        char pCaps[96];
        uint8_t laneCapOff = 0;
        uint8_t adapCapOff = 0;
        uint8_t usb4CapOff = 0;
        dumpCapList(0, kUSB4SpacePort, p, pCap, pCaps, sizeof(pCaps), &laneCapOff, &adapCapOff, &usb4CapOff);

        char extra[96] = "";
        uint8_t laneState = 0xff;

        if (pType == kUSB4PortLane && laneCapOff != 0) {
            uint32_t lc[2] = {0};
            if (cfgRead(0, kUSB4SpacePort, p, laneCapOff, 2, lc, 150)) {
                if (lc[1] & USB4_LANE_CS_1_LD) {
                    lc[1] &= ~USB4_LANE_CS_1_LD;
                    (void)cfgWrite(0, kUSB4SpacePort, p, laneCapOff + USB4_LANE_ADP_CS_1, 1, &lc[1], 120);
                    (void)cfgRead(0, kUSB4SpacePort, p, laneCapOff, 2, lc, 150);
                }
                uint32_t state = (lc[1] >> 26) & 0xfU;
                uint32_t speed = (lc[1] >> 16) & 0xfU;
                uint32_t width = (lc[1] >> 20) & 0x3fU;
                laneState = static_cast<uint8_t>(state);
                snprintf(extra, sizeof(extra), " st=%u(%s) spd=%u w=%u",
                         state, usb4LaneStateName(state), speed, width);
            }
            if ((p % 2 == 1) && fPortCount < MAX_USB4_PORTS) {
                if (inHop >= 1 && inHop <= 0x3ffU) {
                    fLocalMaxHop = inHop;
                }
                fPorts[fPortCount].lane0Port = p;
                fPorts[fPortCount].lane0CapOff = laneCapOff;
                fPorts[fPortCount].usb4CapOff = usb4CapOff;
                fPorts[fPortCount].lastLaneState = laneState;
                if (usb4CapOff != 0) {
                    uint32_t cs18 = 0, cs19 = 0;
                    (void)cfgRead(0, kUSB4SpacePort, p, usb4CapOff + USB4_PORT_CS_18, 1, &cs18, 120);
                    (void)cfgRead(0, kUSB4SpacePort, p, usb4CapOff + USB4_PORT_CS_19, 1, &cs19, 120);
                    char uKey[40], uVal[96];
                    snprintf(uKey, sizeof(uKey), "Stage2_Port_%02u_USB4", p);
                    snprintf(uVal, sizeof(uVal), "cap=0x%02x cs18=0x%08x cs19=0x%08x lc1=0x%08x",
                             usb4CapOff, cs18, cs19, lc[1]);
                    setProperty(uKey, uVal);
                }
                fPortCount++;
            } else if ((p % 2 == 0) && fPortCount > 0 &&
                       fPorts[fPortCount - 1].lane0Port == p - 1) {
                fPorts[fPortCount - 1].lane1Port = p;
                fPorts[fPortCount - 1].lane1CapOff = laneCapOff;
            }
        } else if (pType == kUSB4PortPCIeDown && pcieDownCount < MAX_USB4_PORTS) {
            pcieDownPorts[pcieDownCount] = p;
            pcieDownCaps[pcieDownCount]  = adapCapOff;
            pcieDownCount++;
        }

        char key[32];
        char val[240];
        snprintf(key, sizeof(key), "Stage2_Port_%02u", p);
        snprintf(val, sizeof(val), "%s(0x%06x) vid=0x%04x did=0x%04x pnum=%u hops=%u/%u caps=[%s]%s",
                 usb4PortTypeName(pType), pType, pVid, pDid, pNum, inHop, outHop, pCaps, extra);
        setProperty(key, val);
        LOG("  Port %02u: %s", p, val);
    }

    // Pair discovered USB4 Lane slots with Host PCIE_DOWN ports (Port 1/2 <-> Port 8, Port 3/4 <-> Port 9)
    for (uint8_t i = 0; i < fPortCount && i < pcieDownCount; i++) {
        fPorts[i].hostPciePort   = pcieDownPorts[i];
        fPorts[i].hostPcieCapOff = pcieDownCaps[i];
    }
    discoverTRPBridges();
    publishHostTbTopology(vid, did, rev, upPort, tbVer);

    // Defer cold-boot / post-wake downstream PCIe bring-up to pollTimerFired (1.5s)
    // so TRP0/TRP1 hot-plug interrupts and any BIOS pre-boot PCIe children are settled first.
    return true;
}

bool OpenUSB4::installInterruptSources() {
    if (fInterruptSource) {
        return true; // Already installed
    }
    fWorkLoop = IOWorkLoop::workLoop();
    if (!fWorkLoop) {
        return false;
    }

    int msiIndex = -1;
    for (int i = 0; i < 8; i++) {
        int intType = 0;
        if (fPCIDevice->getInterruptType(i, &intType) != kIOReturnSuccess) {
            break;
        }
        if (intType & kIOInterruptTypePCIMessaged) {
            msiIndex = i;
            break;
        }
    }

    if (msiIndex < 0) {
        LOG("installInterruptSources: no MSI interrupt found, falling back to index 0");
        msiIndex = 0;
    }
    // IOKit interrupt index 0 is INTx, index >= 1 is MSI/MSI-X vector (index - 1).
    // Re-program the NHI INT_VEC_ALLOC registers with the vector actually granted.
    fIcmMsiVector = (msiIndex >= 1 && msiIndex <= 16) ? static_cast<uint8_t>(msiIndex - 1) : 0U;
    (void)programRing0InterruptVector();

    fInterruptSource = IOInterruptEventSource::interruptEventSource(
        this,
        &OpenUSB4::interruptOccurred,
        fPCIDevice,
        msiIndex);
    if (!fInterruptSource) {
        LOG("installInterruptSources: interruptEventSource failed");
        return false;
    }

    if (fWorkLoop->addEventSource(fInterruptSource) != kIOReturnSuccess) {
        LOG("installInterruptSources: addEventSource failed");
        OSSafeReleaseNULL(fInterruptSource);
        return false;
    }

    fHotPlugTimer = IOTimerEventSource::timerEventSource(this, &OpenUSB4::hotPlugTimerFired);
    if (fHotPlugTimer) {
        if (fWorkLoop->addEventSource(fHotPlugTimer) != kIOReturnSuccess) {
            OSSafeReleaseNULL(fHotPlugTimer);
        }
    }

    fPollTimer = IOTimerEventSource::timerEventSource(this, &OpenUSB4::pollTimerFired);
    if (fPollTimer) {
        if (fWorkLoop->addEventSource(fPollTimer) == kIOReturnSuccess) {
            fBootSettling = true;
            fBootSettleTicks = 0;
            setProperty("Stage5_PowerMode", "boot_settle");
            // Do not arm the poll timer yet: Linux starts tb_domain_add()
            // (control rings + ICM_DRIVER_READY) before running any workqueue
            // reconciliation. setupInterrupts() arms it once rings are live.
        } else {
            OSSafeReleaseNULL(fPollTimer);
        }
    }

    // Keep the IOKit event source disabled during synchronous Stage 2 polling
    // to avoid racing with cfgRead()/icmDriverReady() on fRxNext.
    fInterruptSource->disable();

    fXdTimer = IOTimerEventSource::timerEventSource(this, &OpenUSB4::xdTimerThunk);
    if (fXdTimer) {
        if (fWorkLoop->addEventSource(fXdTimer) != kIOReturnSuccess) {
            OSSafeReleaseNULL(fXdTimer);
        }
    }

    fNetPollTimer = IOTimerEventSource::timerEventSource(this, &OpenUSB4::netPollThunk);
    if (fNetPollTimer) {
        if (fWorkLoop->addEventSource(fNetPollTimer) != kIOReturnSuccess) {
            OSSafeReleaseNULL(fNetPollTimer);
        }
    }

    setProperty("Stage2_MSI_Index", (uint64_t)msiIndex, 32);
    setProperty("Stage2_MSI_Vector", (uint64_t)fIcmMsiVector, 32);
    LOG("installInterruptSources: MSI index=%d vector=%u installed (disabled)", msiIndex, fIcmMsiVector);
    return true;
}

// Linux nhi_probe(): interrupt sources are allocated/registered once before
// ForcePower and tb_ctl_start(). This final step only unmasks the control ring
// interrupt, drains completions that arrived while masked, enables the MSI
// event source, and starts the one-shot ICM rescan timer (Linux
// icm_rescan_work, 500 ms) after the control rings are live.
bool OpenUSB4::setupInterrupts() {
    if (!fInterruptSource) {
        LOG("setupInterrupts: interrupt source missing");
        return false;
    }

    enableInterruptsHardware();
    // Drain anything that completed before interrupts are unmasked (avoids lost events)
    (void)drainRxRing();
    fInterruptSource->enable();
    if (fPollTimer) {
        fPollTimer->setTimeoutMS(500);
    }
    LOG("setupInterrupts: MSI enabled");
    return true;
}

void OpenUSB4::enableInterruptsHardware() {
    if (!fBar0Base || fHopCount == 0 || fHopCount > 64) {
        return;
    }
    // Clear all pending notify registers before unmasking
    uint32_t notifyRegs = (31U + 3U * fHopCount) / 32U;
    for (uint32_t r = 0; r < notifyRegs; r++) {
        (void)readMMIO32(NHI_REG_RING_NOTIFY_BASE + r * 4);
    }

    // Unmask RX Ring 0 interrupt: bit index = fHopCount (TX is [0..hop-1], RX is [hop..2*hop-1])
    uint32_t rxBit = fHopCount;
    uint32_t regOff = NHI_REG_RING_INTERRUPT_BASE + (rxBit / 32U) * 4U;
    uint32_t mask = readMMIO32(regOff);
    mask |= (1U << (rxBit % 32U));
    writeMMIO32(regOff, mask);
    publishHexProp("Stage2_RX0_IRQ_Mask", mask, 32);
}

void OpenUSB4::setRx0InterruptMask(bool enable) {
    if (!fBar0Base || fHopCount == 0 || fHopCount > 64) {
        return;
    }
    uint32_t rxBit = fHopCount;
    uint32_t regOff = NHI_REG_RING_INTERRUPT_BASE + (rxBit / 32U) * 4U;
    uint32_t bitMask = (1U << (rxBit % 32U));

    if (!enable) {
        // Mask RX0 in hardware FIRST so synchronous cfgRead/cfgWrite never triggers spurious MSIs
        uint32_t mask = readMMIO32(regOff);
        mask &= ~bitMask;
        writeMMIO32(regOff, mask);
        (void)readMMIO32(regOff); // flush posted MMIO write
        if (fInterruptSource) {
            fInterruptSource->disable();
        }
        return;
    }

    // Drain any async event that arrived while masked, clear sync notify bits, then re-enable RX0 IRQ
    (void)drainRxRing();
    uint32_t notifyRegs = (31U + 3U * fHopCount) / 32U;
    for (uint32_t r = 0; r < notifyRegs; r++) {
        (void)readMMIO32(NHI_REG_RING_NOTIFY_BASE + r * 4);
    }
    uint32_t mask = readMMIO32(regOff);
    mask |= bitMask;
    writeMMIO32(regOff, mask);
    if (fInterruptSource) {
        fInterruptSource->enable();
    }
    // Race-free second drain in case a packet arrived between initial drain and hardware unmask.
    // Also drain Ring 1 (TBIP) because reading NHI_REG_RING_NOTIFY_BASE above auto-clears all rings.
    (void)drainRxRing();
    if (fNetRingStarted) {
        tbipReclaimTx();
        (void)tbipPoll(64);
    }
}

void OpenUSB4::scheduleWatchdog() {
    if (!fPollTimer || fBootSettling) {
        return;
    }
    bool anyActive = false;
    for (uint8_t i = 0; i < fPortCount; i++) {
        if (fPorts[i].tunnelActive || fPorts[i].xdomainActive) {
            anyActive = true;
            break;
        }
    }
    if (anyActive) {
        setProperty("Stage5_PowerMode", "event_driven_active");
        fPollTimer->setTimeoutMS(30000); // 30s active safety watchdog (zero spurious MSI)
    } else {
        setProperty("Stage5_PowerMode", "event_driven_idle");
        fPollTimer->setTimeoutMS(60000); // 60s pure-RAM safety check (zero DMA / zero MMIO)
    }
}

void OpenUSB4::teardownInterrupts() {
    if (fBar0Base && fHopCount > 0 && fHopCount <= 64) {
        uint32_t intRegs = (31U + 2U * fHopCount) / 32U;
        for (uint32_t r = 0; r < intRegs; r++) {
            writeMMIO32(NHI_REG_RING_INTERRUPT_BASE + r * 4, 0);
        }
    }
    if (fXdTimer) {
        fXdTimer->cancelTimeout();
        if (fWorkLoop) {
            fWorkLoop->removeEventSource(fXdTimer);
        }
        OSSafeReleaseNULL(fXdTimer);
    }
    if (fNetPollTimer) {
        fNetPollTimer->cancelTimeout();
        if (fWorkLoop) {
            fWorkLoop->removeEventSource(fNetPollTimer);
        }
        OSSafeReleaseNULL(fNetPollTimer);
    }
    if (fPollTimer) {
        fPollTimer->cancelTimeout();
        if (fWorkLoop) {
            fWorkLoop->removeEventSource(fPollTimer);
        }
        OSSafeReleaseNULL(fPollTimer);
    }
    if (fHotPlugTimer) {
        fHotPlugTimer->cancelTimeout();
        if (fWorkLoop) {
            fWorkLoop->removeEventSource(fHotPlugTimer);
        }
        OSSafeReleaseNULL(fHotPlugTimer);
    }
    if (fInterruptSource) {
        fInterruptSource->disable();
        if (fWorkLoop) {
            fWorkLoop->removeEventSource(fInterruptSource);
        }
        OSSafeReleaseNULL(fInterruptSource);
    }
    OSSafeReleaseNULL(fWorkLoop);
}

uint32_t OpenUSB4::drainRxRing() {
    if (!fRingsStarted) {
        return 0;
    }
    dispatchDeferredIcmEvent();
    uint32_t drained = 0;
    for (uint32_t n = 0; n < CTRL_RX_RING_SIZE; n++) {
        memoryBarrier();
        uint32_t meta = fRxRing[fRxNext].meta;
        if (!(nhiDescFlags(meta) & NHI_DESC_FLAG_COMPLETED)) {
            break;
        }
        uint16_t idx = fRxNext;
        fRxNext = (fRxNext + 1) % CTRL_RX_RING_SIZE;
        drained++;

        uint32_t len = nhiDescLength(meta);
        uint8_t pdf = nhiDescEOF(meta);
        const uint8_t *rxBuf = fRxBufVirt + static_cast<size_t>(idx) * CTRL_FRAME_SIZE;

        if (len >= 12 && (len % 4) == 0 && len <= CTRL_FRAME_SIZE) {
            const uint32_t *beWords = reinterpret_cast<const uint32_t *>(rxBuf);
            uint32_t wordsNoCrc = (len / 4) - 1;
            handleAsyncPacket(pdf, beWords, wordsNoCrc);
        }
        repostRxSlot(idx);
    }
    return drained;
}

void OpenUSB4::interruptOccurred(OSObject *owner, IOInterruptEventSource * /*src*/, int /*count*/) {
    OpenUSB4 *self = OSDynamicCast(OpenUSB4, owner);
    if (!self || !self->fBar0Base) {
        return;
    }

    self->fIrqCount++;
    // Linux nhi_interrupt_work(): REG_RING_NOTIFY_BASE holds three bitfields
    // of hop_count bits each: TX, RX, RX overflow. Read all registers to
    // clear/ack the status (Intel QUIRK_AUTO_CLEAR_INT).
    uint32_t notifyRegs = (31U + 3U * self->fHopCount) / 32U;
    uint32_t notify[4] = {0, 0, 0, 0};
    if (notifyRegs > 4) notifyRegs = 4;
    for (uint32_t r = 0; r < notifyRegs; r++) {
        notify[r] = self->readMMIO32(NHI_REG_RING_NOTIFY_BASE + r * 4U);
    }
    self->fTbipLastNotify0 = notify[0];
    self->fTbipLastNotify1 = notify[1];

    auto notifyBit = [&](uint32_t index) -> bool {
        // TX bits: [0 .. hop_count-1], RX bits: [hop_count .. 2*hop_count-1],
        // RX overflow: [2*hop_count .. 3*hop_count-1]
        if (index >= 3U * self->fHopCount) return false;
        uint32_t reg = index / 32U;
        if (reg >= notifyRegs) return false;
        return (notify[reg] & (1U << (index % 32U))) != 0;
    };

    uint32_t hopCount = self->fHopCount;
    uint32_t txBitTbip = 1;                 // NET_TX_RING_HOP
    uint32_t rxBitTbip = hopCount + 1;      // NET_RX_RING_HOP
    bool txNotify = notifyBit(txBitTbip);
    bool rxNotify = notifyBit(rxBitTbip);
    bool rxOverflow = false;
    if (3U * hopCount > 2U * hopCount + 1) {
        rxOverflow = notifyBit(2U * hopCount + 1);
    }

    if (rxNotify) {
        self->fTbipRxIrqCount++;
        self->setProperty("Stage7_TbipRxIrqCount", (uint64_t)self->fTbipRxIrqCount, 32);
    }
    if (txNotify) {
        self->fTbipTxIrqCount++;
        self->setProperty("Stage7_TbipTxIrqCount", (uint64_t)self->fTbipTxIrqCount, 32);
    }
    if (rxOverflow) {
        self->fTbipRxOverflowCount++;
        self->setProperty("Stage7_TbipRxOverflowIrq", "1");
        self->setProperty("Stage7_TbipRxOverflowCount",
                          (uint64_t)self->fTbipRxOverflowCount, 32);
    }

    // Control ring (ring 0) async events (ICM events / XDomain / HPD)
    (void)self->drainRxRing();

    if (self->fNetRingStarted) {
        if (rxNotify || rxOverflow) {
            // Linux __ring_interrupt() with start_poll: mask RX ring interrupt
            // and schedule the NAPI poll (our workloop timer, 0 ms).
            if (rxBitTbip < 64) {
                uint32_t regOff = NHI_REG_RING_INTERRUPT_BASE + (rxBitTbip / 32U) * 4U;
                uint32_t bm = 1U << (rxBitTbip % 32U);
                uint32_t old = self->readMMIO32(regOff);
                self->writeMMIO32(regOff, old & ~bm);
            }
            if (self->fNetPollTimer) {
                self->fNetPollTimer->setTimeoutMS(0);
            } else {
                (void)self->tbipPoll(rxOverflow ? 256 : 64);
            }
        }
        if (txNotify) {
            // Linux nhi_interrupt_work() processes TX and RX notify bits
            // independently; TX completion must be reclaimed even when the
            // same MSI also carries an RX notification.
            self->tbipReclaimTx();
        }
    }
    self->setProperty("Stage2_IRQ_Count", (uint64_t)self->fIrqCount, 32);
}

void OpenUSB4::hotPlugTimerFired(OSObject *owner, IOTimerEventSource *sender) {
    OpenUSB4 *self = OSDynamicCast(OpenUSB4, owner);
    if (!self || !self->fRingsStarted) {
        return;
    }
    if (self->fLinkDiagDirty) {
        self->fLinkDiagDirty = false;
        self->publishLinkDiagnostics("Event");
    }
    if (self->fPendingProbeMask == 0) {
        return;
    }
    if (self->fIcmMode) {
        // Firmware ICM owns link/tunnel bring-up; skip the SW CM probe/tunnel state machine.
        self->fPendingProbeMask = 0;
        return;
    }
    uint32_t probeMask = self->fPendingProbeMask;
    self->fPendingProbeMask = 0;

    self->setRx0InterruptMask(false);

    bool needTrainingRetry = false;
    for (uint8_t i = 0; i < self->fPortCount; i++) {
        if (!(probeMask & (1U << i))) {
            continue;
        }
        USB4PortSlot *slot = &self->fPorts[i];
        if (slot->lane0CapOff == 0) {
            continue;
        }
        uint32_t lc[2] = {0};
        if (self->cfgRead(0, kUSB4SpacePort, slot->lane0Port, slot->lane0CapOff, 2, lc, 150)) {
            uint8_t state = static_cast<uint8_t>((lc[1] >> 26) & 0xfU);
            slot->lastLaneState = state;
            char stKey[32];
            char stVal[64];
            snprintf(stKey, sizeof(stKey), "Stage3_Lane_P%02u_State", slot->lane0Port);
            snprintf(stVal, sizeof(stVal), "%u(%s) spd=%u w=%u",
                     state, usb4LaneStateName(state),
                     (lc[1] >> 16) & 0xfU, (lc[1] >> 20) & 0x3fU);
            self->setProperty(stKey, stVal);

            if (state == 2U && !slot->tunnelActive && !slot->xdomainActive) {
                slot->bootResetDone = true;
                slot->hotPlugRetries = 0;
                (void)self->bringUpDownstreamPCIe(slot);
            } else if (state != 2U && (slot->tunnelActive || slot->xdomainActive || slot->xdomainProbed)) {
                slot->hotPlugRetries = 0;
                if (slot->tunnelActive) {
                    self->tearDownDownstreamPCIe(slot);
                }
                if (slot->xdomainActive || slot->xdomainProbed) {
                    slot->xdomainActive = false;
                    slot->xdomainProbed = false;
                    self->usb4PortSetXDomain(slot, false);
                    if (self->fXdUp && (self->fXdRoute & 0x3fULL) == slot->lane0Port) {
                        self->xdomainOnDisconnect();
                    }
                }
            } else if (state == 1U && !slot->tunnelActive && !slot->xdomainActive && slot->hotPlugRetries < 6) {
                // Link is still in TRAINING; retry shortly until it settles into CL0 or CLd
                slot->hotPlugRetries++;
                self->fPendingProbeMask |= (1U << i);
                needTrainingRetry = true;
            }
        }
    }

    self->setRx0InterruptMask(true);

    if (needTrainingRetry && sender) {
        sender->setTimeoutMS(300);
    }
    self->scheduleWatchdog();
}

void OpenUSB4::pollTimerFired(OSObject *owner, IOTimerEventSource *sender) {
    OpenUSB4 *self = OSDynamicCast(OpenUSB4, owner);
    if (!self || !self->fRingsStarted) {
        return;
    }

    uint32_t caught = self->drainRxRing();
    if (caught > 0) {
        self->fPollRxCount += caught;
        self->setProperty("Stage3_Poll_RxCaught", (uint64_t)self->fPollRxCount, 32);
    }

    // One-shot ICM rescan (Linux icm_complete()/icm_rescan_work()): re-send
    // ICM_DRIVER_READY so firmware re-emits the current XDomain/device events.
    // Runs before the fIcmMode branch so it can also recover a failed initial
    // handshake.
    if (self->fIcmRescanPending) {
        self->fIcmRescanPending = false;
        self->icmRescan();
    }

    // Firmware ICM mode: only drain async ICM events (device/XDomain) and never
    // run the SW CM host-router/lane/DPR state machine.
    if (self->fIcmMode) {
        if (self->fBootSettling) {
            self->fBootSettling = false;
            self->fBootSettleTicks = 0;
        }
        self->scheduleWatchdog();
        return;
    }

    // Phase 1: Boot / Post-Wake settlement (one-shot DPR recovery + initial PCIe bring-up)
    if (self->fBootSettling) {
        bool needFastFollowup = false;
        if (self->fPortCount > 0) {
            self->setRx0InterruptMask(false);
            for (uint8_t i = 0; i < self->fPortCount; i++) {
                USB4PortSlot *slot = &self->fPorts[i];
                if (slot->lane0CapOff == 0) {
                    continue;
                }
                uint32_t lc[2] = {0};
                if (self->cfgRead(0, kUSB4SpacePort, slot->lane0Port, slot->lane0CapOff, 2, lc, 100)) {
                    uint8_t state = static_cast<uint8_t>((lc[1] >> 26) & 0xfU);
                    if (state != 2U && !slot->tunnelActive && !slot->bootResetDone && slot->usb4CapOff != 0) {
                        slot->bootResetDone = true;
                        uint32_t pre18 = 0, pre19 = 0, post18 = 0, post19 = 0;
                        (void)self->cfgRead(0, kUSB4SpacePort, slot->lane0Port, slot->usb4CapOff + USB4_PORT_CS_18, 1, &pre18, 120);
                        (void)self->cfgRead(0, kUSB4SpacePort, slot->lane0Port, slot->usb4CapOff + USB4_PORT_CS_19, 1, &pre19, 120);
                        bool dprOk = self->usb4PortReset(slot);
                        (void)self->cfgRead(0, kUSB4SpacePort, slot->lane0Port, slot->usb4CapOff + USB4_PORT_CS_18, 1, &post18, 120);
                        (void)self->cfgRead(0, kUSB4SpacePort, slot->lane0Port, slot->usb4CapOff + USB4_PORT_CS_19, 1, &post19, 120);
                        char dKey[40], dVal[128];
                        snprintf(dKey, sizeof(dKey), "Stage4_BootDPR_P%02u", slot->lane0Port);
                        snprintf(dVal, sizeof(dVal), "ok=%u pre=(0x%08x,0x%08x) post=(0x%08x,0x%08x)",
                                 dprOk ? 1 : 0, pre18, pre19, post18, post19);
                        self->setProperty(dKey, dVal);
                        needFastFollowup = true;
                    }
                    if (state == 1U && !slot->tunnelActive) {
                        needFastFollowup = true;
                    }
                    if (state != slot->lastLaneState || (state == 2U && !slot->tunnelActive && !slot->xdomainActive && !slot->xdomainProbed)) {
                        slot->lastLaneState = state;
                        char stKey[32];
                        char stVal[64];
                        snprintf(stKey, sizeof(stKey), "Stage3_Lane_P%02u_State", slot->lane0Port);
                        snprintf(stVal, sizeof(stVal), "%u(%s) spd=%u w=%u",
                                 state, usb4LaneStateName(state),
                                 (lc[1] >> 16) & 0xfU, (lc[1] >> 20) & 0x3fU);
                        self->setProperty(stKey, stVal);
                        if (state == 2U && !slot->tunnelActive && !slot->xdomainActive) {
                            slot->bootResetDone = true;
                            (void)self->bringUpDownstreamPCIe(slot);
                        } else if (state != 2U && (slot->tunnelActive || slot->xdomainActive || slot->xdomainProbed)) {
                            if (slot->tunnelActive) {
                                self->tearDownDownstreamPCIe(slot);
                            }
                            if (slot->xdomainActive || slot->xdomainProbed) {
                                slot->xdomainActive = false;
                                slot->xdomainProbed = false;
                                self->usb4PortSetXDomain(slot, false);
                                if (self->fXdUp && (self->fXdRoute & 0x3fULL) == slot->lane0Port) {
                                    self->xdomainOnDisconnect();
                                }
                            }
                        }
                    }
                }
            }
            self->setRx0InterruptMask(true);
        }

        self->fBootSettleTicks++;
        if (needFastFollowup && self->fBootSettleTicks < 3 && sender) {
            sender->setTimeoutMS(600);
            return;
        }
        self->fBootSettling = false;
        self->scheduleWatchdog();
        return;
    }

    // Phase 2: Steady-State Event-Driven Safety Watchdog
    // - Idle (no active tunnels): pure-RAM drainRxRing() above only -> ZERO DMA, ZERO MMIO, ZERO MSI!
    // - Active (tunnel up): lightweight 30s lane-alive check under hardware RX0 mask (zero spurious MSI)
    self->fWatchdogTicks++;
    self->setProperty("Stage5_WatchdogTicks", (uint64_t)self->fWatchdogTicks, 32);

    bool anyActive = false;
    for (uint8_t i = 0; i < self->fPortCount; i++) {
        if (self->fPorts[i].tunnelActive || self->fPorts[i].xdomainActive) {
            anyActive = true;
            break;
        }
    }

    if (anyActive) {
        self->setRx0InterruptMask(false);
        for (uint8_t i = 0; i < self->fPortCount; i++) {
            USB4PortSlot *slot = &self->fPorts[i];
            if ((!slot->tunnelActive && !slot->xdomainActive) || slot->lane0CapOff == 0) {
                continue;
            }
            uint32_t lc[2] = {0};
            if (self->cfgRead(0, kUSB4SpacePort, slot->lane0Port, slot->lane0CapOff, 2, lc, 100)) {
                uint8_t state = static_cast<uint8_t>((lc[1] >> 26) & 0xfU);
                if (state != 2U) {
                    slot->lastLaneState = state;
                    char stKey[32], stVal[64];
                    snprintf(stKey, sizeof(stKey), "Stage3_Lane_P%02u_State", slot->lane0Port);
                    snprintf(stVal, sizeof(stVal), "%u(%s) spd=%u w=%u",
                             state, usb4LaneStateName(state),
                             (lc[1] >> 16) & 0xfU, (lc[1] >> 20) & 0x3fU);
                    self->setProperty(stKey, stVal);
                    if (slot->tunnelActive) {
                        self->tearDownDownstreamPCIe(slot);
                    }
                    if (slot->xdomainActive || slot->xdomainProbed) {
                        slot->xdomainActive = false;
                        slot->xdomainProbed = false;
                        self->usb4PortSetXDomain(slot, false);
                        if (self->fXdUp && (self->fXdRoute & 0x3fULL) == slot->lane0Port) {
                            self->xdomainOnDisconnect();
                        }
                    }
                }
            }
        }
        self->setRx0InterruptMask(true);
    }

    self->scheduleWatchdog();
}

bool OpenUSB4::start(IOService *provider) {
    LOG("start: OpenUSB4 v0.9.65 (always unmask RX IRQ in netPollThunk; fixes RX stall after iperf3 stress)");

    if (!super::start(provider)) {
        return false;
    }

    fPCIDevice = OSDynamicCast(IOPCIDevice, provider);
    if (!fPCIDevice) {
        return false;
    }

    if (!fPCIDevice->open(this)) {
        LOG("start: failed to open IOPCIDevice");
        return false;
    }
    fPCIOpened = true;

    probePCIConfig();
    if (const USB4PlatformEntry *plat = usb4FindPlatformByNhi(
            fPCIDevice->configRead16(kIOPCIConfigVendorID),
            fPCIDevice->configRead16(kIOPCIConfigDeviceID))) {
        setProperty("Stage1_Platform", plat->modelName);
    }
    probeMMIO();
    probeACPI();

    // Linux nhi_probe(): mask all ring interrupts and drain notify registers
    // before touching firmware or MSI vectors, then nhi_init_msi()
    // (nhi_enable_int_throttling) BEFORE icl_nhi_resume()/tb_ctl_start().
    nhiDisableInterruptsHardware();
    (void)installInterruptSources();

    // Linux only reads the confirmed Native USB4 Support bit (tb_acpi_is_native)
    // and never actively evaluates the USB4 _OSC UUID on firmware-ICM platforms.
    evalTDM0PS0();
    if (fPlatOscSupport & (1U << 18)) {
        negotiateUSB4OSC(); // SW CM platforms with native USB4 _OSC grant
    } else {
        setProperty("Stage3_OSC_State", "native_usb4_not_granted_icm");
    }
    IOSleep(100); // Allow PMC/IOM firmware handoff

    // Linux icl_nhi_resume(): ForcePower + LTR
    assertForcePower(true);
    configureLTR();

    // 3. Start Control Ring 0, configure Host Router, bring up connected/hotplug PCIe tunnels
    bool hrOk = false;
    if (initControlRings()) {
        if (fNativeUsb4Granted) {
            // Pure SW CM path (Lunar Lake / Arrow Lake / Alder Lake with native USB4 _OSC grant).
            // Never probe ICM first here: Lunar Lake sets REG_FW_STS bit 0 (0x800001a1) even in SW CM!
            fIcmMode = false;
            setProperty("Stage2_ICM_Mode", "sw_cm");
            fUseZeroSof = true;
            hrOk = enumerateHostRouter();
            if (!hrOk) {
                LOG("start: SW CM SOF=0 failed, retrying Control Ring 0 with SOF=PDF");
                fUseZeroSof = false;
                hrOk = enumerateHostRouter();
            }
            if (!hrOk && icmDriverReady()) {
                LOG("start: fallback ICM handshake ok, enumerating host router (ICM read-only)");
                fIcmMode = true;
                fUseZeroSof = false;
                hrOk = enumerateHostRouterICM();
            }
        } else {
            // Firmware ICM path (e.g. Tiger Lake when ACPI _OSC does not grant native USB4).
            uint32_t opMode = (readMMIO32(NHI_REG_OUTMAIL_CMD) >> 8) & 0xfU;
            setProperty("Stage2_OPMODE", (uint64_t)opMode, 32);
            if (opMode == NHI_FW_CM_MODE) {
                bool mbOk = nhiMailboxCmd(NHI_MAILBOX_ALLOW_ALL_DEVS, 0);
                setProperty("Stage2_Mailbox_AllowAll", mbOk ? "ok" : "timeout");
            }
            if (icmInit()) {
                LOG("start: ICM firmware ready, enumerating host router (ICM read-only)");
                hrOk = enumerateHostRouterICM();
            } else {
                // Fallback to SW CM if firmware reports ICM disabled
                fUseZeroSof = true;
                hrOk = enumerateHostRouter();
                if (!hrOk) {
                    fUseZeroSof = false;
                    hrOk = enumerateHostRouter();
                }
            }
        }
        if (!hrOk) {
            setProperty("Stage2_Init_Failure", "host_router_timeout");
            LOG("start: host router enumeration failed (ICM + SW CM SOF=0/SOF=PDF)");
        }
    }

    // 4. Enable PCI D3hot power management & register power driver for S0ix / Sleep / Wake recovery
    int noNetArg = 0;
    if (PE_parse_boot_argn("-openusb4_nonet", &noNetArg, sizeof(noNetArg))) {
        fNetEnabled = false;
    }
    int noE2eArg = 0;
    if (PE_parse_boot_argn("-openusb4_noe2e", &noE2eArg, sizeof(noE2eArg))) {
        fTbipE2eEnabled = false;
    }
    IOReturn pciPmRet = fPCIDevice->enablePCIPowerManagement(kPCIPMCSPowerStateD3);
    setProperty("Stage5_PCI_PM_D3", (pciPmRet == kIOReturnSuccess) ? "enabled" : "err");
    PMinit();
    provider->joinPMtree(this);
    if (fNetEnabled) {
        // Keep NHI in D0 while running when TBNetController child joins the power tree
        changePowerStateTo(0);
    }
    registerPowerDriver(this, gPowerStates, 2);
    if (fNetEnabled) {
        changePowerStateToPriv(1);
    }

    registerService();
    if (fNetEnabled) {
        tbipComputeStableMac();
        (void)createNetController();
    } else {
        setProperty("Stage7_NetController", "disabled_boot_arg");
    }

    // Linux tb_domain_add(): release tb->lock only after icm_start() has
    // created the root switch and enumerated ports, then dispatch queued
    // ICM notifications (DEVICE_CONNECTED / XDOMAIN_CONNECTED).
    // v0.9.54 cold-boot panic fix: keep fIcmEventsBlocked set and MSI disabled
    // until TBNetController::start()/attachInterface() has completed. With a
    // cable already attached at power-on, the firmware's pre-trained XDomain
    // handshake can complete within ~2s of boot; releasing the event gate or
    // enabling MSI before the virtual Ethernet interface is ready lets
    // tbipPoll() -> deliverRx() -> allocatePacket() run against a partially
    // initialized IOEthernetController and fault in m_mclfree()/_IOLockLock.
    fIcmEventsBlocked = false;
    if (hrOk) {
        dispatchDeferredIcmEvent();
        (void)drainRxRing();
        setupInterrupts();
    }
    publishStage2Diag("Start_End");
    LOG("start: Stage 5 init complete");
    return true;
}

IOReturn OpenUSB4::setPowerState(unsigned long powerStateOrdinal, IOService * /*whatDevice*/) {
    if (powerStateOrdinal == 0) {
        if (!fSleeping) {
            fSleeping = true;
            LOG("setPowerState: entering sleep");
            if (fPollTimer) {
                fPollTimer->cancelTimeout();
            }
            if (fHotPlugTimer) {
                fHotPlugTimer->cancelTimeout();
            }
            if (fInterruptSource) {
                fInterruptSource->disable();
            }
            for (uint8_t i = 0; i < fPortCount; i++) {
                if (fPorts[i].tunnelActive) {
                    tearDownDownstreamPCIe(&fPorts[i]);
                    (void)usb4PortReset(&fPorts[i]);
                } else if (fPorts[i].ltrDirty) {
                    (void)resetEmptyTRPLtr(&fPorts[i], "sleep", true);
                }
                if (fPorts[i].xdomainActive || fPorts[i].xdomainProbed) {
                    usb4PortSetXDomain(&fPorts[i], false);
                    fPorts[i].xdomainActive = false;
                    fPorts[i].xdomainProbed = false;
                }
            }
            tbipStop();
            // Linux tb_xdomain_remove()/tbnet_suspend(): drop the pre-sleep
            // XDomain identity so wake can accept a fresh XDOMAIN_CONNECTED or
            // peer LOGIN. Leaving fXdUp == true with stale UUID/route + the
            // "wait forever" login delay makes the connection unrecoverable.
            fXdUp = false;
            fTbipPathsActive = false;
            fTbipLoginWorkArmed = false;
            fTbipAcceptLogin = false;
            fTbipLoginSent = false;
            fTbipLoginReceived = false;
            fTbipLoginPending = false;
            fTbipStartLoginPending = false;
            fTbipTxStallTicks = 0;
            fTbipLoginDelayTicks = 0;
            if (fXdTimer) {
                fXdTimer->cancelTimeout();
            }
            if (fTbRootSwitch) {
                tbSetPowerStateProperty(fTbRootSwitch, 0);
            }
            if (fBar0Base && fRingsStarted) {
                if (fHopCount > 0 && fHopCount <= 64) {
                    uint32_t intRegs = (31U + 2U * fHopCount) / 32U;
                    for (uint32_t r = 0; r < intRegs; r++) {
                        writeMMIO32(NHI_REG_RING_INTERRUPT_BASE + r * 4, 0);
                    }
                }
                writeMMIO32(NHI_REG_TX_OPTIONS_BASE, 0);
                writeMMIO32(NHI_REG_RX_OPTIONS_BASE, 0);
                (void)readMMIO32(NHI_REG_TX_OPTIONS_BASE);
                fRingsStarted = false;
            }
            if (fIcmMode) {
                // Linux pci.c:icl_nhi_suspend_noirq(): on firmware-managed ICM,
                // send ICL_LC_GO2SX through VS_CAP_19/18 so firmware preserves state.
                bool lcOk = iclNhiLcMailboxCmd(ICL_LC_GO2SX);
                setProperty("Stage5_LC_Mailbox", lcOk ? "go2sx_ok" : "go2sx_timeout");
                if (!lcOk) {
                    bool anyTunnel = fXdUp;
                    for (uint8_t i = 0; i < fPortCount; i++) {
                        if (fPorts[i].tunnelActive) {
                            anyTunnel = true;
                            break;
                        }
                    }
                    if (!anyTunnel && fForcePowerAsserted && fPCIDevice) {
                        assertForcePower(false);
                        IOSleep(10);
                    }
                }
            } else {
                // Pure SW CM (Lunar Lake / Arrow Lake / Alder Lake): always drop
                // ForcePower before D3hot + TDM0._PS3 so PMC reaches deep S0ix.
                if (fForcePowerAsserted && fPCIDevice) {
                    assertForcePower(false);
                    IOSleep(10);
                }
            }
            // Enter PCI D3hot (PMCSR[1:0] = 0b11) and notify IOM via TDM0._PS3 so Lunar Lake PMC reaches S0ix!
            uint16_t sleepPmcsr = setPCIPowerStateD3(true);
            publishHexProp("Stage5_Sleep_PMCSR", sleepPmcsr, 16);
            evalTDM0PS3();
            LOG("setPowerState: sleep ready (PMCSR=0x%04x)", sleepPmcsr);
        }
        return kIOPMAckImplied;
    }

    // Wake to powerStateOrdinal == 1
    if (fSleeping) {
        fSleeping = false;
        fWakeCount++;
        LOG("setPowerState: waking up (#%u)", fWakeCount);
        setProperty("Stage5_WakeCount", (uint64_t)fWakeCount, 32);

        // Restore PCI D0 (PMCSR[1:0] = 0b00) before enabling Memory/BusMaster & running _PS0
        uint16_t wakePmcsr = setPCIPowerStateD3(false);
        if (fPCIDevice) {
            fPCIDevice->setMemoryEnable(true);
            fPCIDevice->setBusMasterEnable(true);
        }
        evalTDM0PS0();
        if (wakePmcsr == 0xffffU || (wakePmcsr & kPCIPMCSPowerStateMask) != kPCIPMCSPowerStateD0) {
            // Re-ensure D0 + Memory/BusMaster if device was gated in D3cold before _PS0
            wakePmcsr = setPCIPowerStateD3(false);
            if (fPCIDevice) {
                fPCIDevice->setMemoryEnable(true);
                fPCIDevice->setBusMasterEnable(true);
            }
        }
        publishHexProp("Stage5_Wake_PMCSR", wakePmcsr, 16);

        if (!fIcmMode && (fPlatOscSupport & (1U << 18))) {
            negotiateUSB4OSC();
        }
        IOSleep(100);
        // Linux icl_nhi_resume(): ForcePower + LTR
        assertForcePower(true);
        configureLTR();

        // Ensure IOKit interrupt source stays disabled while reprogramming rings
        // and synchronously polling Host Router config space on wake.
        if (fInterruptSource) {
            fInterruptSource->disable();
        }
        reprogramControlRings();
        bool hrOk = false;
        if (fIcmMode) {
            // Linux icm_complete(): re-send ICM_DRIVER_READY so firmware
            // re-enumerates switches and re-emits XDOMAIN_CONNECTED events.
            hrOk = icmInit();
        } else {
            fUseZeroSof = true;
            hrOk = enumerateHostRouter();
            if (!hrOk) {
                fUseZeroSof = false;
                hrOk = enumerateHostRouter();
            }
        }
        // icmInit() blocked event dispatch while we were re-enumerating the
        // host router; release that gate (Linux icm_complete() unlock point).
        fIcmEventsBlocked = false;
        if (hrOk) {
            if (fIcmMode) {
                dispatchDeferredIcmEvent();
            }
            (void)drainRxRing();
            // Linux tbnet_resume() + tb_xdomain_resume(): restart the XDomain
            // handshake and TBIP login with the pre-sleep identity in case the
            // firmware did not re-emit XDOMAIN_CONNECTED.
            if (fIcmMode && !fXdUp && fXdRoute != 0) {
                xdomainOnConnect(fXdLocalUuid, fXdRemoteUuid, fXdRoute);
                fXdBondingPossible = false; // ICM firmware owns path bonding
                fXdState = 0;
                fXdTargetLinkWidth = 0;
                setProperty("Stage5_WakeXDomain", "rearmed");
            }
        }
        if (fRingsStarted) {
            enableInterruptsHardware();
            if (fInterruptSource) {
                fInterruptSource->enable();
            }
            if (fPollTimer) {
                fPendingProbeMask = 0;
                fBootSettling = !fIcmMode;
                fBootSettleTicks = 0;
                fIcmRescanPending = fIcmMode;
                setProperty("Stage5_PowerMode", fIcmRescanPending ? "icm_rescan" : "boot_settle");
                fPollTimer->setTimeoutMS(fIcmRescanPending ? 500 : 1500);
            }
        }
    }
    return kIOPMAckImplied;
}

void OpenUSB4::stop(IOService *provider) {
    LOG("stop: tearing down Stage 6");

    PMstop();

    tbipStop();
    OSSafeReleaseNULL(fNetController);

    for (uint8_t i = 0; i < fPortCount; i++) {
        if (fPorts[i].tunnelActive) {
            tearDownDownstreamPCIe(&fPorts[i]);
            (void)usb4PortReset(&fPorts[i]);
        }
    }
    teardownHostTbTopology();
    for (uint8_t i = 0; i < MAX_USB4_PORTS; i++) {
        OSSafeReleaseNULL(fPorts[i].trpBridge);
    }

    teardownInterrupts();
    stopControlRings();
    // v0.9.60: release the retained TBIP DMA buffers only on driver stop,
    // not on every XDomain disconnect/reconnect.
    tbipReleaseDmaBuffers();

    if (fForcePowerAsserted && fPCIDevice) {
        assertForcePower(false);
    }

    fBar0Base = nullptr;
    fBar0Len = 0;
    OSSafeReleaseNULL(fBar0Map);

    if (fPCIDevice && fPCIOpened) {
        fPCIDevice->close(this);
        fPCIOpened = false;
    }
    fPCIDevice = nullptr;

    super::stop(provider);
}

void OpenUSB4::free() {
    LOG("free");
    if (fNetLock) {
        IOLockFree(fNetLock);
        fNetLock = nullptr;
    }
    super::free();
}
