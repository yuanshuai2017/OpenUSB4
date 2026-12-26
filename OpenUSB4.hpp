#ifndef OPENUSB4_HPP
#define OPENUSB4_HPP

#include <IOKit/IOService.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IOWorkLoop.h>
#include <IOKit/IOInterruptEventSource.h>
#include <IOKit/IOTimerEventSource.h>
#include <IOKit/pci/IOPCIDevice.h>
#include <IOKit/acpi/IOACPIPlatformDevice.h>
#include <sys/kpi_mbuf.h>

#include "USB4Regs.hpp"
#include "TBReportNodes.hpp"

class TBNetController;

// Linux tb_ctl_alloc(): TX/RX control rings are both 10 descriptors,
// TB_CTL_RX_PKG_COUNT = 10 (9 posted initially, 1 kept in queue).
#define CTRL_TX_RING_SIZE   10
#define CTRL_RX_RING_SIZE   10
#define CTRL_FRAME_SIZE     256
#define MAX_USB4_PORTS      4

struct USB4PortSlot {
    uint8_t      lane0Port;      // Host Router Lane 0 port (e.g., 1 or 3)
    uint8_t      lane1Port;      // Host Router Lane 1 port (e.g., 2 or 4)
    uint8_t      lane0CapOff;    // Lane Adapter Cap (0x01) offset
    uint8_t      lane1CapOff;    // Lane Adapter Cap (0x01) offset
    uint8_t      usb4CapOff;     // USB4 Port Cap (0x06) offset on Lane 0
    uint8_t      hostPciePort;   // Paired Host PCIE_DOWN port (e.g., 8 or 9)
    uint8_t      hostPcieCapOff; // Protocol Adapter Cap (0x04) offset
    uint8_t      receptacleId;   // 1-based USB-C / TB4 receptacle ID (1 or 2)
    uint8_t      lastLaneState;  // Last observed Lane 0 state
    bool         tunnelActive;   // True if PCIe tunnel currently established
    bool         xdomainProbed;  // True if SW CM probed an inter-domain peer on this slot
    bool         xdomainActive;  // True if an active SW CM XDomain link is bound to this slot
    bool         ltrDirty;       // True if a downstream PCIe device sent LTR since last TRP reset
    bool         bootResetDone;  // One-shot cold-boot/reboot DPR recovery attempted
    uint8_t      hotPlugRetries; // Training-state retry counter for MSI hotplug events
    uint32_t     lane0SupSpeed;  // Cached LANE_ADP_CS_0[19:16]
    uint32_t     lane0SupWidth;  // Cached LANE_ADP_CS_0[25:20]
    uint32_t     lane1SupSpeed;  // Cached LANE_ADP_CS_0[19:16]
    uint32_t     lane1SupWidth;  // Cached LANE_ADP_CS_0[25:20]
    uint32_t     lane0CS0;       // Raw cached LANE_ADP_CS_0 (lane 0)
    uint32_t     lane0CS1;       // Raw cached LANE_ADP_CS_1 (lane 0)
    uint32_t     lane1CS0;       // Raw cached LANE_ADP_CS_0 (lane 1)
    uint32_t     lane1CS1;       // Raw cached LANE_ADP_CS_1 (lane 1)
    IOPCIDevice *trpBridge;      // Paired PCIe Root Port (TRP0..TRP3)

    // System Information (SPThunderboltReporter) IORegistry nodes
    IOThunderboltPort       *hostLane0Node;
    IOThunderboltPort       *hostLane1Node;
    IOThunderboltPort       *dsLinkPortNode;
    IOThunderboltSwitchUSB4 *dsSwitchNode;
    IOThunderboltPort       *dsSwPort0Node;
    IOThunderboltPort       *dsSwPort1Node;
};

class OpenUSB4 : public IOService {
    OSDeclareDefaultStructors(OpenUSB4)

private:
    IOPCIDevice *fPCIDevice;
    IOMemoryMap *fBar0Map;
    volatile uint8_t *fBar0Base;
    uint32_t fBar0Len;
    bool fPCIOpened;
    uint32_t fHopCount;
    bool fForcePowerAsserted;
    UInt8 fPmCapOffset;

    // Control Ring 0 DMA buffers
    IOBufferMemoryDescriptor *fTxRingDescMem;
    IOBufferMemoryDescriptor *fRxRingDescMem;
    IOBufferMemoryDescriptor *fTxBufMem;
    IOBufferMemoryDescriptor *fRxBufMem;

    volatile NHIRingDesc *fTxRing;
    volatile NHIRingDesc *fRxRing;
    uint64_t fTxRingPhys;
    uint64_t fRxRingPhys;

    uint8_t *fTxBufVirt;
    uint8_t *fRxBufVirt;
    uint64_t fTxBufPhys;
    uint64_t fRxBufPhys;

    uint16_t fTxHead; // TX ring head: index of first non-posted TX descriptor (ring_iowrite_prod: head << 16)
    uint16_t fTxTail; // TX ring tail: index of first completed descriptor
    uint16_t fRxCons; // RX ring head: index of first NOT posted descriptor (ring_iowrite_cons: head)
    uint16_t fRxNext; // RX ring tail: index of first descriptor not yet consumed by host
    uint8_t  fCfgSeq;
    bool     fRingsStarted;
    bool     fUseZeroSof;
    bool     fIcmMode;
    bool     fNativeUsb4Granted;
    bool     fNetEnabled;
    bool     fTbipE2eEnabled;
    uint8_t  fIcmMsiVector;
    uint32_t fPlatOscSupport;
    uint8_t  fIcmProtoVersion;
    uint16_t fIcmSecurityLevel;

    // Discovered Host Router USB4 port slots (Lane 0/1 paired with Host PCIE_DOWN)
    USB4PortSlot fPorts[MAX_USB4_PORTS];
    uint8_t      fPortCount;
    uint8_t      fHostVer;
    uint8_t      fHostUpPort;    // Host Router NHI upstream port number (e.g. 7 on Lunar Lake)
    uint8_t      fSwCmLocalUuid[16]; // Host Router UUID (VS_CAP_10/11 + 0xffffffff x2) for SW CM XDomain
    bool         fSleeping;
    uint32_t     fWakeCount;

    // Native macOS System Information (SPThunderboltReporter) IORegistry hierarchy
    IOThunderboltController *fTbController;
    IOThunderboltLocalNode  *fTbLocalNode;
    IOThunderboltSwitchUSB4 *fTbRootSwitch;
    uint32_t                 fTbGeneration;
    char                     fDomainUuid[40];

    // Interrupt & workloop for async Hot-Plug events
    IOWorkLoop *fWorkLoop;
    IOInterruptEventSource *fInterruptSource;
    IOTimerEventSource *fHotPlugTimer;
    IOTimerEventSource *fPollTimer;
    IOTimerEventSource *fNetPollTimer;
    bool     fTbipAcceptLogin;
    bool     fTbipLoginWorkArmed;
    bool     fTbipTearDownPending;
    bool     fTbipTearDownRearm;
    bool     fTbipTearDownSendLogout;
    uint16_t fNetFrameId;
    bool     fTbipReasmActive;
    uint32_t fTbipReasmFrameCount;
    uint16_t fTbipReasmFrameId;
    uint16_t fTbipReasmNextIndex;
    uint32_t fTbipRxCrcErr;
    uint32_t fTbipRxOverErr;
    uint32_t fTbipRxLenErr;
    uint32_t fTbipRxMissedErr;
    uint32_t fTbipRxIrqCount;
    uint32_t fTbipTxIrqCount;
    uint32_t fTbipRxOverflowCount;
    uint32_t fTbipServiceCalls;
    uint32_t fTbipLastNotify0;
    uint32_t fTbipLastNotify1;
    uint64_t fLastOutUptime;
    uint64_t fLastOutToRxUs;
    uint64_t fTbipLastStatsNs;
    uint32_t fIrqCount;
    uint32_t fEventCount;
    uint32_t fPollRxCount;
    uint32_t fXDomainReqCount;
    uint32_t fXDomainRespCount;
    // Linux ctl.c queues async ICM events while a synchronous ICM_CMD owns the
    // control ring. A single-slot buffer can overwrite XDOMAIN_CONNECTED when
    // several events arrive during cold boot, so use a small FIFO instead.
    static constexpr uint8_t kDeferredIcmQueueSize = 8;
    uint8_t  fDeferredIcmQueue[kDeferredIcmQueueSize][CTRL_FRAME_SIZE];
    uint32_t fDeferredIcmQueueLen[kDeferredIcmQueueSize];
    uint8_t  fDeferredIcmHead;
    uint8_t  fDeferredIcmTail;
    bool     fIcmRescanPending; // one-shot ICM_DRIVER_READY rescan (Linux icm_rescan_work)
    // Linux tb_domain_add() holds tb->lock from tb_ctl_start() until
    // icm_start() (root switch + ports enumerated) finishes; ICM event work is
    // queued but not dispatched during that window. Mirror that lock here so
    // cold-boot XDOMAIN_CONNECTED is never handled before the host router is ready.
    bool     fIcmEventsBlocked;
    // Linux icm_firmware_init() resets the physical ports once when the driver
    // becomes ready (not on resume / icm_complete()).
    bool     fIcmPhyPortResetDone;
    uint32_t fPendingProbeMask;
    bool     fBootSettling;
    uint8_t  fBootSettleTicks;
    uint32_t fWatchdogTicks;
    char     fLastCfgDiag[96];
    // Link negotiation/training diagnostics (Stage8_Link_*)
    bool     fLinkDiagDirty;
    bool     fLinkDiagValid;
    uint32_t fLinkDiagTicks;
    char     fLinkDiagLast[256];

    // Stage 7: USB4 XDomain / Apple ThunderboltIP networking
    bool     fXdUp;
    uint64_t fXdRoute;
    uint8_t  fXdLocalUuid[16];
    uint8_t  fXdRemoteUuid[16];
    uint8_t  fXdRootUuid[16];
    uint32_t fLocalMaxHop;
    uint8_t  fXdLocalMac[6];
    uint8_t  fXdPropBlock[1024];
    uint32_t fXdPropBlockLen;
    uint32_t fXdPropGen;
    bool     fTbipLoginSent;
    bool     fTbipLoginReceived;
    // Cold boot with the cable already attached: BIOS/ICM firmware pre-built
    // the XDomain before our driver loaded. The remote host (macOS AppleTBIP)
    // keeps its old login_sent state and only answers our LOGIN with a
    // LOGIN_RESPONSE instead of sending its own TBIP_LOGIN. Linux avoids this
    // because both ends run tbnet_open()/start_login(); here we mirror Linux
    // tbnet_shutdown(): send one TBIP_LOGOUT to reset the peer's login state,
    // then let the peer's TBIP_LOGIN handler re-arm its login_work.
    bool     fColdBootPretrainedLink;
    uint8_t  fColdBootLoginKicks;
    uint8_t  fColdBootKickTicks;
    // Defer TBIP login/rings/link-active until IONetworkInterface::enable()
    // has opened the interface (Linux tbnet_open -> start_login ordering).
    bool     fTbipStartLoginPending;
    // Sleep/wake path rebuild state: if ICM DISCONNECT_XDOMAIN fails while the
    // peer is asleep, remember to clear the stale path before the next
    // APPROVE_XDOMAIN; watchdog detects stuck TX completions and rebuilds.
    bool     fTbipPathTeardownFailed;
    uint8_t  fTbipTxStallTicks;
    uint32_t fTbipTxStallRebuilds;
    uint16_t fTbipTxWatchCons;
    uint32_t fTbipLocalTxPath;
    uint32_t fTbipRemoteTxPath;
    uint32_t fTbipCmdId;
    uint32_t fTbipLoginRetries;
    uint32_t fTbipLoginTicks;
    uint8_t  fTbipPeerMac[6];
    uint32_t fTbipPeerMacLen;
    IOTimerEventSource *fXdTimer;
    TBNetController *fNetController;
    IOLock  *fNetLock;
    bool     fNetRingStarted;
    IOBufferMemoryDescriptor *fNetTxRingDescMem;
    IOBufferMemoryDescriptor *fNetRxRingDescMem;
    IOBufferMemoryDescriptor *fNetTxBufMem;
    IOBufferMemoryDescriptor *fNetRxBufMem;
    volatile NHIRingDesc *fNetTxRing;
    volatile NHIRingDesc *fNetRxRing;
    uint8_t *fNetTxBufVirt;
    uint8_t *fNetRxBufVirt;
    uint64_t fNetTxRingPhys;
    uint64_t fNetRxRingPhys;
    uint64_t fNetTxBufPhys;
    uint64_t fNetRxBufPhys;
    uint16_t fNetTxProd;
    uint16_t fNetTxCons;
    uint16_t fNetRxHead;
    uint16_t fNetRxNext;
    uint32_t fTbipTxCount;
    uint32_t fTbipRxCount;
    uint32_t fTbipRxDrop;
    uint32_t fXdUuidRespSent;
    uint32_t fXdPropsRespSent;
    uint32_t fXdErrRespSent;
    uint32_t fXdLastReqType;
    uint16_t fXdLastReqOffset;
    uint8_t  fXdLastRespType;
    uint32_t fXdLastRespErr;
    uint32_t fXdLastRespLen;
    uint32_t fTbipLastRespType;
    uint32_t fTbipLastRespStatus;
    uint32_t fTbipConnectCooldown;
    uint32_t fXdTxCount;
    uint32_t fXdTxDropCount;
    uint32_t fTbipLoginReqSent;
    uint32_t fTbipLoginRespSent;
    uint8_t  fTbipReasm[65536];
    uint32_t fTbipReasmLen;
    // Linux xdomain.c state machine subset (link-state negotiation)
    uint8_t  fXdState;             // 0 = XDOMAIN_STATE_INIT, 1 = XDOMAIN_STATE_BONDING_UUID_HIGH
    bool     fXdBondingPossible;
    uint8_t  fXdTargetLinkWidth;
    uint8_t  fXdPendLinkReq;       // 0 none, 15 LINK_STATE_STATUS_REQUEST, 17 LINK_STATE_CHANGE_REQUEST
    uint8_t  fXdPendLinkSeq;
    uint8_t  fXdPendLinkTlw;
    uint8_t  fXdPendLinkTls;
    uint64_t fXdPendLinkRoute;
    uint32_t fXdPendLinkLen;
    bool     fTbipPathsActive;
    int32_t  fTbipLoginDelayTicks;
    bool     fTbipLoginPending;
    bool     fTbipDisconnectPending;
    bool     fInAsyncPacket;

    // MMIO helpers (USB4HI / Intel NHI requires 32-bit aligned MMIO accesses)
    uint32_t readMMIO32(uint32_t offset) const;
    void writeMMIO32(uint32_t offset, uint32_t val) const;

    // IORegistry helpers
    void publishHexProp(const char *key, uint64_t val, unsigned int bits = 32);

    // Stage 1 probes
    void probePCIConfig();
    void probeMMIO();
    void probeACPI();

    // Stage 2 & 3: Force power, LTR, ACPI _PS0/_OSC, Control Ring 0, Config Read/Write
    bool assertForcePower(bool enable);
    void configureLTR();
    void evalTDM0PS0();
    void evalTDM0PS3();
    uint16_t setPCIPowerStateD3(bool toD3);
    void negotiateUSB4OSC();
    IOBufferMemoryDescriptor *allocDMABuffer(size_t bytes, uint64_t *outPhys, void **outVirt);
    bool initControlRings();
    void reprogramControlRings();
    void nhiDisableInterruptsHardware();
    bool programRing0InterruptVector();
    void programRingInterruptVector(uint32_t interruptIndex);
    void stopControlRings();

    bool nhiMailboxCmd(uint8_t cmd, uint32_t data);
    bool iclNhiLcMailboxCmd(uint8_t cmd);
    void icmRescan();
    void publishStage2Diag(const char *tag);
    bool txControlPacket(uint8_t pdf, const uint32_t *beWords, uint32_t wordCount);
    bool ensureControlTxSlot();
    bool icmRequest(const uint8_t *reqBytes, uint32_t reqLen,
                    uint8_t *respBuf, uint32_t respBufCap,
                    uint32_t *outRespLen, uint8_t expectedCode,
                    uint32_t timeoutMs);
    bool icmDriverReady();
    bool icmResetPhyPort(uint8_t phyPort);
    void icmResetConnectedPhyPorts();
    void enqueueIcmEvent(const uint8_t *hostPkt, uint32_t payloadLen);
    bool icmInit();
    bool icmApproveDevice(const uint8_t *hostUuid, uint32_t routeHi,
                          uint32_t routeLo, uint8_t connectionId);
    void icmHandleEvent(const uint32_t *hostWords, uint32_t wordCount);
    void dispatchDeferredIcmEvent();
    void sendNotifyAck(uint64_t route);
    void sendPlugEventAck(uint64_t route, uint8_t port, bool unplug);
    void repostRxSlot(uint16_t idx);
    void handleAsyncPacket(uint8_t pdf, const uint32_t *beWords, uint32_t wordCount);
    bool cfgRead(uint64_t route, uint8_t space, uint8_t port, uint16_t offset,
                 uint8_t dwordCount, uint32_t *outHostDwords, uint32_t timeoutMs = 300,
                 uint8_t *outRespPort = nullptr);
    bool cfgWrite(uint64_t route, uint8_t space, uint8_t port, uint16_t offset,
                  uint8_t dwordCount, const uint32_t *hostDwords, uint32_t timeoutMs = 300);

    void dumpCapList(uint64_t route, uint8_t space, uint8_t port, uint8_t firstCap,
                     char *outBuf, size_t outBufLen,
                     uint8_t *outLaneCapOff = nullptr,
                     uint8_t *outAdapCapOff = nullptr,
                     uint8_t *outUsb4CapOff = nullptr);
    bool configureHostRouter(uint32_t sw[7], uint8_t upstreamPort);
    bool enumerateHostRouterICM();
    bool enumerateHostRouter();

    // Stage 3 & 4: Downstream Unlock, Router Setup, Lane Bonding, and PCIe Tunnel
    USB4PortSlot *findSlotByLanePort(uint8_t port);
    bool unlockHostPort(uint8_t port);
    bool usb4PortReset(USB4PortSlot *slot);
    void usb4PortSetConfigured(USB4PortSlot *slot, bool configured);
    void usb4PortSetXDomain(USB4PortSlot *slot, bool configured);
    bool waitForRouterBit(uint64_t route, uint16_t regOff, uint32_t mask, uint32_t expected, uint32_t timeoutMs);
    uint8_t calcLaneCredits(uint64_t route, uint8_t lanePort, bool bonded);
    bool enableLaneBonding(USB4PortSlot *slot, uint64_t dsRoute,
                           uint8_t dsLane0, uint8_t dsLane0Cap,
                           uint8_t dsLane1, uint8_t dsLane1Cap);
    bool programHop(uint64_t route, uint8_t inPort, uint16_t inHop,
                    uint16_t nextHop, uint8_t outPort, bool enable,
                    bool isLaneIngress, uint8_t initialCredits,
                    bool ingressFc, bool egressFc);
    bool programDmaHop(uint64_t route, uint8_t inPort, uint16_t inHop,
                       uint16_t nextHop, uint8_t outPort, bool enable,
                       bool isLaneIngress, uint8_t initialCredits,
                       bool ingressFc, bool egressFc);
    bool deactivateHop(uint64_t route, uint8_t inPort, uint16_t inHop);
    void discoverTRPBridges();
    bool trpHasPciChildren(USB4PortSlot *slot);
    void ensureTRPLtrEnabled();
    bool resetEmptyTRPLtr(USB4PortSlot *slot, const char *reason, bool allowD3Bounce);
    bool findLiveTRPChildPciId(USB4PortSlot *slot, uint16_t *outVid, uint16_t *outDid, uint8_t *outRev);
    void shrinkEmptyTRPSubordinate(USB4PortSlot *excludeSlot);
    bool bringUpDownstreamPCIe(USB4PortSlot *slot);
    void tearDownDownstreamPCIe(USB4PortSlot *slot);

    // Stage 6: Native macOS System Information (SPThunderboltReporter) topology reporting
    uint64_t readRouterUID(uint64_t route, uint16_t vid, uint16_t did, bool allowCfgRead = true);
    void readLaneLinkCaps(uint64_t route, uint8_t port, uint8_t capOff,
                          uint32_t *supSpeed, uint32_t *supWidth,
                          uint32_t *curSpeed, uint32_t *curWidth);
    void bumpTbGeneration();
    void publishLinkDiagnostics(const char *tag);
    void xdomainProcessPendingLinkReq();
    void publishHostTbTopology(uint16_t vid, uint16_t did, uint8_t rev, uint8_t upPort, uint8_t hrVer);
    void publishDownstreamTbNode(USB4PortSlot *slot, uint64_t dsRoute,
                                 uint16_t dsVid, uint16_t dsDid, uint8_t dsRev,
                                 uint8_t dsVer, uint8_t dsUpPort, uint8_t dsLane0Cap,
                                 uint8_t dsLane1Port, uint8_t dsLane1Cap);
    void removeDownstreamTbNode(USB4PortSlot *slot);
    void teardownHostTbTopology();

    // MSI interrupt handling & event-driven watchdog
    bool installInterruptSources();
    bool setupInterrupts();
    void enableInterruptsHardware();
    void setRx0InterruptMask(bool enable);
    void scheduleWatchdog();
    void teardownInterrupts();
    uint32_t drainRxRing();
    static void interruptOccurred(OSObject *owner, IOInterruptEventSource *src, int count);
    static void hotPlugTimerFired(OSObject *owner, IOTimerEventSource *sender);
    static void pollTimerFired(OSObject *owner, IOTimerEventSource *sender);

    // Stage 7: USB4 XDomain + ThunderboltIP
    void xdomainHandlePacket(uint8_t pdf, const uint32_t *beWords, uint32_t wordCount);
    void xdomainOnConnect(const uint8_t *localUuid, const uint8_t *remoteUuid, uint64_t route);
    void xdomainOnDisconnect();
    void xdomainBuildPropertyBlock();
    void xdomainSendPacket(uint8_t pdf, const void *hostPkt, uint32_t len);
    void xdomainSendUuidRequest(uint64_t route);
    void xdomainSendUuidResponse(uint64_t route, uint8_t seq);
    void xdomainSendPropsResponse(uint64_t route, uint8_t seq, const uint8_t *reqHost, uint32_t reqLen);
    void xdomainSendPropsChangedResponse(uint64_t route, uint8_t seq);
    void xdomainSendLinkStatusResponse(uint64_t route, uint8_t seq);
    void xdomainSendLinkChangeResponse(uint64_t route, uint8_t seq);
    void xdomainSendErrorResponse(uint64_t route, uint8_t seq, uint32_t error);
    static void xdTimerThunk(OSObject *owner, IOTimerEventSource *sender);
    void xdomainTimerFired();
    void tbipHandlePacket(uint8_t pdf, const uint8_t *hostPkt, uint32_t len);
    void tbipSendLogin();
    bool tbipSendLoginResponse(uint64_t route, uint8_t seq, uint32_t cmdId);
    bool tbipSendLogoutResponse(uint64_t route, uint8_t seq, uint32_t cmdId);
    bool tbipEnablePaths();
    bool tbipStartRings();
    void tbipStopRings();
    void tbipReleaseDmaBuffers();
    void tbipServiceUnused();
    void tbipReclaimTxLocked();
    void tbipMaybeConnect();
    void tbipStop();
    void tbipStartLogin();
    void tbipBeginLoginWhenReady();
    void tbipComputeStableMac();
    bool createNetController();
    void tbipTearDown(bool sendLogout);
    int  tbipPoll(int budget);
    void tbipReclaimTx();
    bool tbipSendLogoutRequest();
    static void netPollThunk(OSObject *owner, IOTimerEventSource *sender);
    bool icmApproveXDomain(uint16_t transmitPath, uint16_t transmitRing,
                           uint16_t receivePath, uint16_t receiveRing);
    bool icmDisconnectXDomain();
    bool swCmApproveXDomain(uint16_t transmitPath, uint16_t transmitRing,
                            uint16_t receivePath, uint16_t receiveRing);
    bool swCmDisconnectXDomain();

public:
    bool init(OSDictionary *dict = nullptr) override;
    IOService *probe(IOService *provider, SInt32 *score) override;
    bool start(IOService *provider) override;
    void stop(IOService *provider) override;
    void free() override;
    IOReturn setPowerState(unsigned long powerStateOrdinal, IOService *whatDevice) override;
    int  tbipTransmitMbuf(mbuf_t m, uint32_t len,
                          mbuf_tso_request_flags_t tsoReq,
                          mbuf_csum_request_flags_t csumReq,
                          bool *tsoFinalized);
    void tbipNetControllerStopping();
    void tbipNetControllerEnabled();
    void tbipNetControllerDisabled();
};

#endif // OPENUSB4_HPP
