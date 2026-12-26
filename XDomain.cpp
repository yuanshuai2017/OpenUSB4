#include "OpenUSB4.hpp"
#include "TBNetwork.hpp"
#include <IOKit/IOLib.h>
#include <libkern/OSByteOrder.h>
#include <pexpert/pexpert.h>
#include <kern/clock.h>

#define LOG(fmt, ...) IOLog("OpenUSB4: " fmt "\n", ##__VA_ARGS__)

// ============================================================================
// Stage 7: USB4 XDomain discovery protocol + Apple ThunderboltIP networking
// Implemented from Linux drivers/thunderbolt/xdomain.c + drivers/net/thunderbolt.c
// ============================================================================

// Linux linux_src/nhi.c: RING_FIRST_USABLE_HOPID = 1, TX and RX rings are
// allocated from independent ring arrays (nhi->tx_rings[] / nhi->rx_rings[]),
// so both tbnet rings get hop index 1.
#define NET_TX_RING_HOP   1
#define NET_RX_RING_HOP   1
// Linux drivers/net/thunderbolt/main.c
#define TBNET_MAX_PAYLOAD_SIZE (NET_FRAME_SIZE - NET_HDR_SIZE) // 4084
#define TBNET_MAX_MTU      65536U
// Linux tbnet_check_frame(): frame_count <= TBNET_RING_SIZE / 4 (256 / 4 = 64).
// AppleThunderboltIP on macOS TSO sends large TCP segments fragmented into
// more than MAX_SKB_FRAGS + 1 (18) TBIP frames; capping at 18 rejects the
// first fragment and cascades into missed-frame errors for the rest.
#define TBIP_MAX_FRAGS     (NET_RING_SIZE / 4U)
#define TBNET_RING_SIZE_HALF (NET_RING_SIZE / 2)
// TX ring is deeper than the Linux 256-entry default: a 64 KB TSO packet uses
// 17 descriptors (65536/4084), so 256 entries only allow ~15 such packets in
// flight. 1024 entries keeps the TX pipe full while completions are pending.
#define NET_TX_RING_SIZE   1024
#define NET_TX_RING_HALF   (NET_TX_RING_SIZE / 2)
// Linux linux_src/tb.h: TB_PATH_MIN_HOPID = 8; tb_xdomain_alloc_out_hopid()
// starts allocating Service HopIDs at TB_PATH_MIN_HOPID.
#define NET_PATH_MIN_HOPID 8
#define NET_RING_SIZE     256
#define NET_FRAME_SIZE    4096
#define NET_HDR_SIZE      12
#define NET_MAX_DWORDS    32 // conservative chunk size (Linux max is 45)

#define TBIP_PDF_FRAME_START 1
#define TBIP_PDF_FRAME_END   2
#define TBIP_LOGIN           0
#define TBIP_LOGIN_RESPONSE  1
#define TBIP_LOGOUT          2
#define TBIP_STATUS          3
#define TBIP_LOGIN_PROTO_VERSION 1
// Linux drivers/net/thunderbolt.c timeouts/retries
#define TBNET_LOGIN_TIMEOUT      500
#define TBNET_LOGIN_RETRIES      60
#define TBNET_LOGIN_DELAY_TICKS  15   // 4500 ms / 300 ms timer tick
#define TBIP_HDR_SN_MASK         0x18000000U
#define TBIP_HDR_SN_SHIFT        27
#define TBIP_HEADER_SIZE         68

#define TBXDP_UUID_REQUEST_OLD         1
#define TBXDP_UUID_RESPONSE            2
#define TBXDP_PROPERTIES_REQUEST       3
#define TBXDP_PROPERTIES_RESPONSE      4
#define TBXDP_PROPERTIES_CHANGED_REQ   5
#define TBXDP_PROPERTIES_CHANGED_RESP  6
#define TBXDP_ERROR_RESPONSE           7
#define TBXDP_UUID_REQUEST             12
#define TBXDP_LINK_STATE_STATUS_REQ    15
#define TBXDP_LINK_STATE_STATUS_RESP   16
#define TBXDP_LINK_STATE_CHANGE_REQ    17
#define TBXDP_LINK_STATE_CHANGE_RESP   18

#define TBXDP_ERROR_UNKNOWN_PACKET  1
#define TBXDP_ERROR_UNKNOWN_DOMAIN  2
#define TBXDP_ERROR_NOT_SUPPORTED   3
#define TBXDP_ERROR_NOT_READY       4

#define TB_PROP_TYPE_DIRECTORY 0x44
#define TB_PROP_TYPE_DATA      0x64
#define TB_PROP_TYPE_TEXT      0x74
#define TB_PROP_TYPE_VALUE     0x76

// XDomain discovery protocol UUID: b638d70e-42ff-40bb-97c2-90e2c0b2ff07
static const uint8_t kXdpUuid[16] = {
    0xb6,0x38,0xd7,0x0e,0x42,0xff,0x40,0xbb,
    0x97,0xc2,0x90,0xe2,0xc0,0xb2,0xff,0x07
};
// Thunderbolt networking property directory UUID: c66189ca-1cce-4195-bdb8-49592e5f5a4f
static const uint8_t kTbnetDirUuid[16] = {
    0xc6,0x61,0x89,0xca,0x1c,0xce,0x41,0x95,
    0xbd,0xb8,0x49,0x59,0x2e,0x5f,0x5a,0x4f
};
// Apple ThunderboltIP protocol UUID: 798f589e-3616-8a47-97c6-5664a920c8dd
static const uint8_t kTbnetSvcUuid[16] = {
    0x79,0x8f,0x58,0x9e,0x36,0x16,0x8a,0x47,
    0x97,0xc6,0x56,0x64,0xa9,0x20,0xc8,0xdd
};

static inline void xdBarrier() { __asm__ __volatile__("mfence" ::: "memory"); }
static inline uint16_t xdGet16(const uint8_t *p) { uint16_t v; memcpy(&v, p, 2); return v; }
static inline uint32_t xdGet32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static inline void xdPut16(uint8_t *p, uint16_t v) { memcpy(p, &v, 2); }
static inline void xdPut32(uint8_t *p, uint32_t v) { memcpy(p, &v, 4); }

// Linux include/linux/jhash.h jhash2() (used by tbnet_generate_mac())
#define TBJHASH_INITVAL 0xdeadbeefU
static inline uint32_t tbRol32(uint32_t word, unsigned int shift) {
    return (word << shift) | (word >> (32 - shift));
}
#define TBJHASH_MIX(a, b, c) do { \
    (a) -= (c); (a) ^= tbRol32((c), 4);  (c) += (b); \
    (b) -= (a); (b) ^= tbRol32((a), 6);  (a) += (c); \
    (c) -= (b); (c) ^= tbRol32((b), 8);  (b) += (a); \
    (a) -= (c); (a) ^= tbRol32((c), 16); (c) += (b); \
    (b) -= (a); (b) ^= tbRol32((a), 19); (a) += (c); \
    (c) -= (b); (c) ^= tbRol32((b), 4);  (b) += (a); \
} while (0)
#define TBJHASH_FINAL(a, b, c) do { \
    (c) ^= (b); (c) -= tbRol32((b), 14); \
    (a) ^= (c); (a) -= tbRol32((c), 11); \
    (b) ^= (a); (b) -= tbRol32((a), 25); \
    (c) ^= (b); (c) -= tbRol32((b), 16); \
    (a) ^= (c); (a) -= tbRol32((c), 4);  \
    (b) ^= (a); (b) -= tbRol32((a), 14); \
    (c) ^= (b); (c) -= tbRol32((b), 24); \
} while (0)
static uint32_t tbJhash2(const uint32_t *k, uint32_t initval) {
    uint32_t a, b, c;
    a = b = c = TBJHASH_INITVAL + (4U << 2) + initval;
    a += k[0]; b += k[1]; c += k[2];
    TBJHASH_MIX(a, b, c);
    a += k[3];
    TBJHASH_FINAL(a, b, c);
    return c;
}

static void xdUuidStr(const uint8_t *u, char *out, size_t outLen) {
    snprintf(out, outLen,
             "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x",
             u[0],u[1],u[2],u[3], u[4],u[5], u[6],u[7],
             u[8],u[9], u[10],u[11],u[12],u[13],u[14],u[15]);
}

void OpenUSB4::xdTimerThunk(OSObject *owner, IOTimerEventSource *sender) {
    (void)sender;
    OpenUSB4 *self = OSDynamicCast(OpenUSB4, owner);
    if (self) {
        self->xdomainTimerFired();
    }
}

void OpenUSB4::xdomainBuildPropertyBlock() {
    uint8_t *b = fXdPropBlock;
    bzero(b, sizeof(fXdPropBlock));

    // Root dir: 7 entries (28 dwords) + 2 dword header.
    // Data/text area starts at dword 30:
    //   vendorid text "macOS" (2 dwords) @ dword 30
    //   deviceid text "USB4"  (2 dwords) @ dword 32
    //   padding 1 dword @ 34
    //   network child dir (uuid 4 dwords + 4 entries 16 dwords) @ dword 35..54
    const uint32_t kRootEntries = 7;
    const uint32_t kRootDirLen  = 2 + kRootEntries * 4; // 30
    const uint32_t kChildOff    = kRootDirLen + 4 + 1;  // 35
    const uint32_t kChildLen    = 4 + 4 * 4;            // 20
    const uint32_t kTotal       = kChildOff + kChildLen; // 55

    xdPut32(b + 0, 0x55584401U);          // TB_PROPERTY_ROOTDIR_MAGIC (host order)
    xdPut32(b + 4, kRootEntries * 4);     // length = root entries area in dwords

    auto putEntry = [&](uint32_t entryIdx, const char *key, uint8_t type,
                        uint16_t length, uint32_t value) {
        uint8_t *e = b + (2 + entryIdx * 4) * 4;
        uint8_t k[8] = {0};
        size_t kl = strlen(key);
        if (kl > 8) kl = 8;
        memcpy(k, key, kl);
        usb4SwapDwords(k, 8); // format_dwdata: per-dword BE in block memory
        memcpy(e + 0, k, 8);
        xdPut16(e + 8, length);
        e[10] = 0;
        e[11] = type;
        xdPut32(e + 12, value);
    };

    // Local max hop id cached from the host router lane adapter port header.
    uint32_t localMaxHop = (fLocalMaxHop >= 1 && fLocalMaxHop <= 0x3ffU) ? fLocalMaxHop : 15;

    putEntry(0, "vendorid", TB_PROP_TYPE_VALUE, 1, 0x1d6b); // Linux vendor id
    putEntry(1, "vendorid", TB_PROP_TYPE_TEXT,  2, 30);
    putEntry(2, "deviceid", TB_PROP_TYPE_VALUE, 1, 0x0004);
    putEntry(3, "deviceid", TB_PROP_TYPE_TEXT,  2, 32);
    putEntry(4, "devicerv", TB_PROP_TYPE_VALUE, 1, 0x80000100U);
    putEntry(5, "maxhopid", TB_PROP_TYPE_VALUE, 1, localMaxHop);
    putEntry(6, "network",  TB_PROP_TYPE_DIRECTORY, kChildLen, kChildOff);

    // Text payloads (format_dwdata = per-dword swap in block memory)
    uint8_t tmp[8];
    bzero(tmp, sizeof(tmp));
    memcpy(tmp, "macOS", 5);
    usb4SwapDwords(tmp, 8);
    memcpy(b + 30 * 4, tmp, 8);
    bzero(tmp, sizeof(tmp));
    memcpy(tmp, "USB4", 4);
    usb4SwapDwords(tmp, 8);
    memcpy(b + 32 * 4, tmp, 8);

    // Child directory "network": uuid + 4 immediate properties
    memcpy(b + kChildOff * 4, kTbnetDirUuid, 16);
    const uint32_t prtcstns = (fTbipE2eEnabled ? 1U : 0U) | 2U | 4U; // [TBNET_E2E |] MATCH_FRAGS_ID | 64K_FRAMES
    const struct { const char *key; uint32_t val; } tbnetProps[4] = {
        { "prtcid",   1 },                 // ThunderboltIP protocol id
        { "prtcvers", 1 },                 // protocol version
        { "prtcrevs", 1 },                 // protocol revision
        { "prtcstns", prtcstns },
    };
    for (uint32_t i = 0; i < 4; i++) {
        uint8_t *e = b + (kChildOff + 4 + i * 4) * 4;
        uint8_t k[8] = {0};
        memcpy(k, tbnetProps[i].key, strlen(tbnetProps[i].key));
        usb4SwapDwords(k, 8);
        memcpy(e + 0, k, 8);
        xdPut16(e + 8, 1);
        e[10] = 0;
        e[11] = TB_PROP_TYPE_VALUE;
        xdPut32(e + 12, tbnetProps[i].val);
    }

    fXdPropBlockLen = kTotal;
    fXdPropGen++;
    if (fXdPropGen == 0) {
        fXdPropGen = 1;
    }
    setProperty("Stage7_PropBlockDwords", (uint64_t)kTotal, 32);
}

// Stable MAC for the persistent Thunderbolt Bridge interface: Linux
// tbnet_generate_mac() jhash2 formula, but fed a stable per-controller
// identifier (PCI vendor/device + port index) because the TGL ICM firmware
// generates a new XDomain UUID on every boot.
void OpenUSB4::tbipComputeStableMac() {
    uint16_t did = fPCIDevice ? fPCIDevice->configRead16(kIOPCIConfigDeviceID) : 0x9a1bU;
    uint8_t devFn = fPCIDevice
        ? static_cast<uint8_t>(((fPCIDevice->getDeviceNumber() & 0x1fU) << 3) |
                               (fPCIDevice->getFunctionNumber() & 0x7U))
        : 0U;
    uint8_t portIdx = static_cast<uint8_t>((devFn & 0x7U) + 1U);
    uint32_t uuidWords[4];
    uuidWords[0] = (0x8087U << 16) | did;
    uuidWords[1] = (static_cast<uint32_t>(did) << 16) | devFn;
    uuidWords[2] = 0x4f555334U; // 'OU40'
    uuidWords[3] = 0xffffffffU;
    uint32_t hash = tbJhash2(uuidWords, 0);
    fXdLocalMac[0] = static_cast<uint8_t>((static_cast<uint32_t>(portIdx) << 4) | 0x02U);
    memcpy(&fXdLocalMac[1], &hash, 4);
    hash = tbJhash2(uuidWords, hash);
    fXdLocalMac[5] = static_cast<uint8_t>(hash & 0xffU);
    char m[24];
    snprintf(m, sizeof(m), "%02x:%02x:%02x:%02x:%02x:%02x",
             fXdLocalMac[0], fXdLocalMac[1], fXdLocalMac[2],
             fXdLocalMac[3], fXdLocalMac[4], fXdLocalMac[5]);
    setProperty("Stage7_LocalMac", m);
}

bool OpenUSB4::createNetController() {
    if (fNetController) {
        return true;
    }
    uint32_t locNum = 1U;
    if (fPCIDevice) {
        uint8_t dev = fPCIDevice->getDeviceNumber();
        uint8_t fn  = fPCIDevice->getFunctionNumber();
        if (dev == 0x0dU && fn >= 2U) {
            // Intel integrated NHI controllers: TDM0 (00:0d.2) -> "1", TDM1 (00:0d.3) -> "2"
            locNum = static_cast<uint32_t>(fn - 1U);
        } else {
            locNum = static_cast<uint32_t>(fn) + 1U;
        }
    }
    char locStr[16];
    snprintf(locStr, sizeof(locStr), "%u", locNum);

    // IONetworkInterface::init() reads "built-in" and "location" (OSData) from
    // controller->getProvider() (this OpenUSB4 instance) when setting IOBuiltin
    // and IOLocation on the child IOEthernetInterface.
    const uint8_t builtInVal = 0x01U;
    if (OSData *bi = OSData::withBytes(&builtInVal, sizeof(builtInVal))) {
        setProperty("built-in", bi);
        bi->release();
    }
    if (OSData *ld = OSData::withBytes(locStr, static_cast<unsigned int>(strlen(locStr) + 1))) {
        setProperty("location", ld);
        ld->release();
    }

    TBNetController *c = OSTypeAlloc(TBNetController);
    if (!c || !c->init()) {
        OSSafeReleaseNULL(c);
        setProperty("Stage7_NetController", "init_failed");
        return false;
    }
    c->setMacAddress(fXdLocalMac);
    c->setLocation(locStr);
    if (!c->attach(this)) {
        OSSafeReleaseNULL(c);
        setProperty("Stage7_NetController", "attach_failed");
        return false;
    }
    c->registerService();
    fNetController = c;
    bool started = c->start(this);
    setProperty("Stage7_NetController", started ? "started" : "start_failed");
    LOG("XDomain: TBNetController create start=%d loc=%s", started ? 1 : 0, locStr);
    return started;
}

void OpenUSB4::xdomainOnConnect(const uint8_t *localUuid, const uint8_t *remoteUuid, uint64_t route) {
    // Linux icm_tr_xdomain_connected(): when the XDomain already exists with the
    // same route and UUIDs, only link attributes are refreshed; it does NOT
    // allocate a new xdomain or re-arm tbnet's login state machine.
    // Our firmware re-emits ICM_EVENT_XDOMAIN_CONNECTED on every
    // ICM_DRIVER_READY (including the one-shot icmRescan()), so a duplicate
    // event arriving mid-handshake must not call tbipStop()/tbipStartLogin():
    // that would wipe fTbipLoginReceived, the cold-boot TBIP_LOGOUT recovery
    // kicks and fTbipCmdId, leaving login_sent=1 / login_received=0 while the
    // peer (which already completed its side) considers the link up.
    if (fXdUp && fXdRoute == route &&
        memcmp(fXdLocalUuid, localUuid, 16) == 0 &&
        memcmp(fXdRemoteUuid, remoteUuid, 16) == 0) {
        setProperty("Stage7_XDomainReEvent", "ignored_duplicate");
        return;
    }
    if (fXdUp) {
        tbipStop();
    }
    memcpy(fXdLocalUuid, localUuid, 16);
    memcpy(fXdRemoteUuid, remoteUuid, 16);
    // Linux icm_icl_set_uuid(): root switch UUID = VS_CAP_10/11 + ffffffff x2
    if (fPCIDevice) {
        uint32_t c10 = fPCIDevice->configRead32(NHI_CFG_VS_CAP_10);
        uint32_t c11 = fPCIDevice->configRead32(NHI_CFG_VS_CAP_11);
        memcpy(fXdRootUuid, &c10, 4);
        memcpy(fXdRootUuid + 4, &c11, 4);
        memset(fXdRootUuid + 8, 0xff, 8);
    } else {
        memcpy(fXdRootUuid, localUuid, 16);
    }
    fXdRoute = route;
    fXdUp = true;
    fTbipLoginSent = false;
    fTbipLoginReceived = false;
    fTbipStartLoginPending = false;
    fColdBootLoginKicks = 0;
    fColdBootKickTicks = 0;
    fTbipLocalTxPath = NET_PATH_MIN_HOPID; // Linux tb_xdomain_alloc_out_hopid(xd, -1) -> 8
    fTbipRemoteTxPath = 0;
    fTbipCmdId = 0;
    fTbipLoginRetries = 0;
    fTbipLoginTicks = 0;
    fTbipLoginReqSent = 0;
    fTbipLoginRespSent = 0;
    fTbipReasmLen = 0;
    fTbipReasmActive = false;
    fTbipReasmFrameCount = 0;
    fTbipReasmFrameId = 0;
    fTbipReasmNextIndex = 0;
    fTbipRxCrcErr = 0;
    fTbipRxOverErr = 0;
    fTbipRxLenErr = 0;
    fTbipRxMissedErr = 0;
    fNetFrameId = 0;
    fTbipRxCount = 0;
    fTbipTxCount = 0;
    fTbipRxDrop = 0;
    fXdUuidRespSent = 0;
    fXdPropsRespSent = 0;
    fXdErrRespSent = 0;
    fTbipConnectCooldown = 0;
    fXdTxCount = 0;
    fXdTxDropCount = 0;
    fTbipRxIrqCount = 0;
    fTbipTxIrqCount = 0;
    fTbipServiceCalls = 0;
    setProperty("Stage7_TbipRxIrqCount", (uint64_t)0, 32);
    fTbipPathsActive = false;
    fTbipAcceptLogin = false;
    fTbipLoginWorkArmed = false;
    fTbipTearDownPending = false;
    fTbipTearDownRearm = false;
    fTbipTearDownSendLogout = false;
    fTbipDisconnectPending = false;
    fXdState = 0;
    fXdBondingPossible = true;
    fXdTargetLinkWidth = 0;
    fXdPendLinkReq = 0;
    fLinkDiagDirty = true;
    if (fHotPlugTimer) {
        fHotPlugTimer->setTimeoutMS(80);
    }

    // Stable MAC (Linux tbnet_generate_mac() jhash2 formula with a stable
    // per-controller identifier) so the macOS interface identity persists.
    tbipComputeStableMac();

    xdomainBuildPropertyBlock();

    // Linux tbnet_open(): defer the TBIP login/carrier-up sequence until
    // IONetworkInterface::enable() has opened the interface. On cold boot
    // XDomain connects while the system is still booting and enable() runs
    // later; starting login/link-active before that leaves BSD/DLIL with no
    // open-state carrier off->on transition. When the interface is already
    // enabled (hotplug), start immediately.
    fTbipStartLoginPending = true;
    if (fNetController && fNetController->isEnabled()) {
        tbipBeginLoginWhenReady();
    } else {
        setProperty("Stage7_TbipLoginGate", "wait_enable");
    }

    char ls[48], rs[48], os[48];
    xdUuidStr(fXdLocalUuid, ls, sizeof(ls));
    xdUuidStr(fXdRemoteUuid, rs, sizeof(rs));
    xdUuidStr(fXdRootUuid, os, sizeof(os));
    char msg[220];
    snprintf(msg, sizeof(msg), "connected route=0x%llx local=%s remote=%s root=%s",
             (unsigned long long)route, ls, rs, os);
    setProperty("Stage7_XDomain", msg);
    if (memcmp(fXdLocalUuid, fXdRootUuid, 16) != 0) {
        LOG("XDomain: WARNING event local_uuid != VS_CAP10/11 root uuid");
    }

    if (fNetController) {
        fNetController->setLinkUp(false);
    }

    if (fXdTimer) {
        fXdTimer->setTimeoutMS(200);
    }
}

void OpenUSB4::xdomainOnDisconnect() {
    if (!fXdUp) {
        return;
    }
    fXdUp = false;
    fTbipStartLoginPending = false;
    tbipStop();
    if (fNetController) {
        fNetController->setLinkUp(false);
    }
    setProperty("Stage7_XDomain", "disconnected");
    LOG("XDomain: disconnected");
}

void OpenUSB4::xdomainTimerFired() {
    // Linux workqueue equivalents: disconnect_work (deferred teardown)
    if (fTbipTearDownPending) {
        bool sendLogout = fTbipTearDownSendLogout;
        bool rearm = fTbipTearDownRearm;
        fTbipTearDownPending = false;
        tbipTearDown(sendLogout);
        if (rearm) {
            // Linux tbnet_disconnect_work(): enable works + accept_login = true
            fTbipAcceptLogin = true;
            fTbipLoginWorkArmed = true;
        }
    }
    if (!fXdUp) {
        return;
    }
    // Linux tb_xdp_schedule_request(): XDP requests run on a workqueue, not in
    // the control-ring RX path. Process deferred link-state request here.
    if (fXdPendLinkReq) {
        xdomainProcessPendingLinkReq();
    }
    // Periodic link-layer/training diagnostics (throttled ~6s, only logs on change)
    fLinkDiagTicks++;
    if (fLinkDiagTicks >= 20) {
        fLinkDiagTicks = 0;
        publishLinkDiagnostics("Periodic");
    }
    // TBNetController is created/registered at driver start() (always,
    // even without a cable); fallback here if that failed.
    if (!fNetController) {
        (void)createNetController();
    } else if (!fNetController->isReady()) {
        bool started = fNetController->start(this);
        setProperty("Stage7_NetController", started ? "started" : "start_failed");
    }
    const bool netReady = fNetController && fNetController->isReady();
    if (fTbipStartLoginPending && netReady) {
        tbipBeginLoginWhenReady();
    }
    // Linux tbnet_login_work(): send TBIP_LOGIN, wait for TBIP_LOGIN_RESPONSE,
    // retry after TBNET_LOGIN_DELAY (4500 ms) up to TBNET_LOGIN_RETRIES (60).
    if (netReady && !fTbipLoginSent && fTbipLoginWorkArmed) {
        if (fTbipLoginPending) {
            fTbipLoginPending = false;
            fTbipLoginDelayTicks = 0;
        }
        if (fTbipLoginDelayTicks > 0) {
            fTbipLoginDelayTicks--;
        } else if (fTbipLoginRetries < TBNET_LOGIN_RETRIES) {
            fTbipLoginDelayTicks = TBNET_LOGIN_DELAY_TICKS; // 15 * 300 ms = 4.5 s
            tbipSendLogin();
        } else {
            fTbipLoginWorkArmed = false;
            setProperty("Stage7_TbipLoginGiveUp", "timeout");
        }
    }
    // Cold-boot recovery guard: if the peer's TBIP_LOGIN is still missing after
    // our initial TBIP_LOGOUT + LOGIN, re-send LOGIN (Linux
    // tbnet_handle_packet() TBIP_LOGIN branch re-arms login_work when
    // !login_sent). Bounded and only active on the cold-boot pretrained path;
    // replug and sleep/wake never enter here.
    if (netReady && fColdBootLoginKicks > 0 && fTbipLoginSent && !fTbipLoginReceived &&
        !fNetRingStarted) {
        if (++fColdBootKickTicks >= 20) { // 20 * 300 ms = 6 s
            fColdBootKickTicks = 0;
            fColdBootLoginKicks--;
            tbipSendLogin();
            char kickDiag[64];
            snprintf(kickDiag, sizeof(kickDiag), "resent=%u remaining=%u",
                     (unsigned)(3 - fColdBootLoginKicks), (unsigned)fColdBootLoginKicks);
            setProperty("Stage7_ColdBootLoginKick", kickDiag);
            LOG("TBIP: %s", kickDiag);
        }
    } else {
        fColdBootKickTicks = 0;
    }
    if (!fNetRingStarted) {
        if (fTbipConnectCooldown > 0) {
            fTbipConnectCooldown--;
        } else if (netReady) {
            tbipMaybeConnect();
        }
    }
    // TX path watchdog (peer sleep/wake recovery): reclaim completed TX
    // descriptors opportunistically. Under normal/iPerf stress the ring can be
    // continuously non-empty, so "pending > 0" alone is NOT a stall:
    // only rebuild if the TX consumer index has NOT advanced for several
    // consecutive 300 ms ticks while descriptors remain pending.
    if (fNetRingStarted && fNetLock && !fSleeping) {
        IOLockLock(fNetLock);
        tbipReclaimTxLocked();
        uint32_t pendingTx = (static_cast<uint32_t>(fNetTxProd) + NET_TX_RING_SIZE - fNetTxCons) % NET_TX_RING_SIZE;
        uint16_t consSnapshot = fNetTxCons;
        IOLockUnlock(fNetLock);
        if (pendingTx == 0) {
            fTbipTxStallTicks = 0;
            fTbipTxWatchCons = consSnapshot;
        } else if (consSnapshot != fTbipTxWatchCons) {
            // Completions are advancing; this is normal in-flight traffic.
            fTbipTxWatchCons = consSnapshot;
            fTbipTxStallTicks = 0;
        } else if (++fTbipTxStallTicks >= 10) { // ~3 s with zero TX progress
            fTbipTxStallTicks = 0;
            fTbipTxStallRebuilds++;
            char td[96];
            snprintf(td, sizeof(td), "stall pending=%u cons=%u rebuild=%u",
                     pendingTx, (unsigned)consSnapshot, fTbipTxStallRebuilds);
            setProperty("Stage7_TxPathRebuild", td);
            LOG("TBIP: TX watchdog rebuilding connection (%s)", td);
            fTbipStartLoginPending = true;
            tbipTearDown(true);
            if (fNetController && fNetController->isEnabled()) {
                tbipBeginLoginWhenReady();
            }
        }
    } else {
        fTbipTxStallTicks = 0;
    }
    // Linux tbnet data path is interrupt/NAPI driven only - no timer polling.
    if (fXdUp && fXdTimer) {
        fXdTimer->setTimeoutMS(300);
    }
}

// --- XDomain packet transmission (host-order packet -> wire BE dwords + CRC) ---
void OpenUSB4::xdomainSendPacket(uint8_t pdf, const void *hostPkt, uint32_t len) {
    if (!fRingsStarted || !fTxRing || !fTxBufVirt || !hostPkt ||
        len == 0 || (len % 4) != 0 || (len + 4) > CTRL_FRAME_SIZE) {
        fXdTxDropCount++;
        char d[64];
        snprintf(d, sizeof(d), "badargs pdf=%u len=%u rings=%u", pdf, len, fRingsStarted ? 1 : 0);
        setProperty("Stage7_XdTxDrop", d);
        return;
    }
    if (!ensureControlTxSlot()) {
        fXdTxDropCount++;
        char d[48];
        snprintf(d, sizeof(d), "txfull pdf=%u len=%u", pdf, len);
        setProperty("Stage7_XdTxDrop", d);
        LOG("XDomain: TX ring full, dropping pdf=%u len=%u", pdf, len);
        return;
    }
    uint16_t slot = fTxHead;
    uint8_t *buf = fTxBufVirt + static_cast<size_t>(slot) * CTRL_FRAME_SIZE;
    memcpy(buf, hostPkt, len);
    usb4SwapDwords(buf, len);
    uint32_t crcBe = OSSwapHostToBigInt32(usb4Crc32c(buf, len));
    memcpy(buf + len, &crcBe, 4);
    uint8_t sofVal = fUseZeroSof ? 0 : pdf;
    fTxRing[slot].phys = fTxBufPhys + static_cast<uint64_t>(slot) * CTRL_FRAME_SIZE;
    fTxRing[slot].time = 0;
    fTxRing[slot].meta = nhiMakeDescMeta(len + 4, pdf, sofVal,
                                         NHI_DESC_FLAG_POSTED);
    xdBarrier();
    fTxHead = (fTxHead + 1) % CTRL_TX_RING_SIZE;
    writeMMIO32(NHI_REG_TX_RING_BASE + 8, static_cast<uint32_t>(fTxHead) << 16);
    fXdTxCount++;
    setProperty("Stage7_XdTxCount", (uint64_t)fXdTxCount, 32);
    setProperty("Stage7_XdTxDropCount", (uint64_t)fXdTxDropCount, 32);
}

static void xdpFillHeader(uint8_t *pkt, uint64_t route, uint8_t seq, uint32_t type, uint32_t size) {
    uint32_t length_sn = (size - 12) / 4;
    length_sn |= (static_cast<uint32_t>(seq & 3U) << 27);
    xdPut32(pkt + 0, static_cast<uint32_t>(route >> 32));
    xdPut32(pkt + 4, static_cast<uint32_t>(route & 0xffffffffULL));
    xdPut32(pkt + 8, length_sn);
    memcpy(pkt + 12, kXdpUuid, 16);
    xdPut32(pkt + 28, type);
}

void OpenUSB4::xdomainSendErrorResponse(uint64_t route, uint8_t seq, uint32_t error) {
    uint8_t pkt[36];
    bzero(pkt, sizeof(pkt));
    xdpFillHeader(pkt, route, seq, TBXDP_ERROR_RESPONSE, sizeof(pkt));
    xdPut32(pkt + 32, error);
    xdomainSendPacket(kUSB4PkgXDomainResp, pkt, sizeof(pkt));
    fXdErrRespSent++;
    setProperty("Stage7_ErrRespSent", (uint64_t)fXdErrRespSent, 32);
}

void OpenUSB4::xdomainSendUuidRequest(uint64_t route) {
    uint8_t pkt[32];
    bzero(pkt, sizeof(pkt));
    xdpFillHeader(pkt, route, static_cast<uint8_t>((fCfgSeq++) & 3U), TBXDP_UUID_REQUEST, sizeof(pkt));
    xdomainSendPacket(kUSB4PkgXDomainReq, pkt, sizeof(pkt));
}

void OpenUSB4::xdomainSendUuidResponse(uint64_t route, uint8_t seq) {
    uint8_t pkt[56];
    bzero(pkt, sizeof(pkt));
    xdpFillHeader(pkt, route, seq, TBXDP_UUID_RESPONSE, sizeof(pkt));
    // Use the same UUID representation Mac uses for us (ICM event local_uuid)
    memcpy(pkt + 32, fXdLocalUuid, 16);
    xdPut32(pkt + 48, static_cast<uint32_t>(route >> 32));
    xdPut32(pkt + 52, static_cast<uint32_t>(route & 0xffffffffULL));
    xdomainSendPacket(kUSB4PkgXDomainResp, pkt, sizeof(pkt));
    fXdUuidRespSent++;
    setProperty("Stage7_UuidRespSent", (uint64_t)fXdUuidRespSent, 32);
}

void OpenUSB4::xdomainSendPropsChangedResponse(uint64_t route, uint8_t seq) {
    uint8_t pkt[32];
    bzero(pkt, sizeof(pkt));
    xdpFillHeader(pkt, route, seq, TBXDP_PROPERTIES_CHANGED_RESP, sizeof(pkt));
    xdomainSendPacket(kUSB4PkgXDomainResp, pkt, sizeof(pkt));
}

void OpenUSB4::xdomainSendPropsResponse(uint64_t route, uint8_t seq,
                                        const uint8_t *reqHost, uint32_t reqLen) {
    if (!reqHost || reqLen < 68) {
        return;
    }
    const uint8_t *reqSrcUuid = reqHost + 32;
    const uint8_t *reqDstUuid = reqHost + 48;
    uint16_t offset = xdGet16(reqHost + 64);
    if (memcmp(reqDstUuid, fXdLocalUuid, 16) != 0 &&
        memcmp(reqDstUuid, fXdRootUuid, 16) != 0) {
        char dst[48];
        xdUuidStr(reqDstUuid, dst, sizeof(dst));
        char diag[96];
        snprintf(diag, sizeof(diag), "props dst mismatch: %s", dst);
        setProperty("Stage7_XdError", diag);
        xdomainSendErrorResponse(route, seq, TBXDP_ERROR_UNKNOWN_DOMAIN);
        return;
    }
    if (offset >= fXdPropBlockLen || fXdPropBlockLen == 0) {
        return;
    }
    uint32_t len = fXdPropBlockLen - offset;
    if (len > NET_MAX_DWORDS) {
        len = NET_MAX_DWORDS;
    }
    uint32_t total = 72 + len * 4;
    uint8_t pkt[72 + NET_MAX_DWORDS * 4];
    bzero(pkt, total);
    xdpFillHeader(pkt, route, seq, TBXDP_PROPERTIES_RESPONSE, total);
    memcpy(pkt + 32, fXdLocalUuid, 16);
    memcpy(pkt + 48, reqSrcUuid, 16);
    xdPut16(pkt + 64, offset);
    xdPut16(pkt + 66, static_cast<uint16_t>(fXdPropBlockLen));
    xdPut32(pkt + 68, fXdPropGen);
    memcpy(pkt + 72, fXdPropBlock + static_cast<size_t>(offset) * 4, len * 4);
    xdomainSendPacket(kUSB4PkgXDomainResp, pkt, total);
    fXdPropsRespSent++;
    char pd[96];
    snprintf(pd, sizeof(pd), "sent=%u offset=%u len=%u total=%u",
             fXdPropsRespSent, offset, len, total);
    setProperty("Stage7_PropsRespSent", pd);
    LOG("XDomain: props resp %s", pd);
}

// Linux xdomain.c LINK_STATE_STATUS_REQUEST handler (lines 844-894).
// Runs on the workloop timer (Linux runs XDP request handling in a workqueue
// via tb_xdp_schedule_request()), so live cfgRead is safe here.
void OpenUSB4::xdomainSendLinkStatusResponse(uint64_t route, uint8_t seq) {
    USB4PortSlot *port = findSlotByLanePort(static_cast<uint8_t>(route & 0x3fULL));
    if (!port || !port->lane0CapOff) {
        port = nullptr;
        for (uint8_t i = 0; i < fPortCount && i < MAX_USB4_PORTS; i++) {
            if (fPorts[i].lane0Port && fPorts[i].lane0CapOff) {
                port = &fPorts[i];
                break;
            }
        }
    }
    if (!port) {
        xdomainSendErrorResponse(route, seq, TBXDP_ERROR_NOT_READY);
        return;
    }
    uint32_t val[2] = {0, 0};
    if (!fIcmMode) {
        setRx0InterruptMask(false);
    }
    bool readOk = cfgRead(0, kUSB4SpacePort, port->lane0Port, port->lane0CapOff, 2, val, 120);
    if (!fIcmMode) {
        setRx0InterruptMask(true);
    }
    if (!readOk) {
        // Linux: ret && break -> no response sent
        setProperty("Stage7_LinkStatusResp", "read_fail");
        return;
    }
    port->lane0CS0 = val[0];
    port->lane0CS1 = val[1];
    uint8_t slw = static_cast<uint8_t>((val[0] >> 20) & 0x3fU);
    uint8_t sls = static_cast<uint8_t>((val[0] >> 16) & 0x0fU);
    uint8_t tls = static_cast<uint8_t>(val[1] & 0x0fU);
    uint8_t tlw = static_cast<uint8_t>((val[1] >> 4) & 0x03U);

    char diag[160];
    snprintf(diag, sizeof(diag),
             "port=%u cs0=0x%08x cs1=0x%08x slw=0x%x tlw=0x%x sls=0x%x tls=0x%x state=%u",
             port->lane0Port, val[0], val[1], slw, tlw, sls, tls, fXdState);
    setProperty("Stage7_LinkStatusResp", diag);
    LOG("XDomain: LINK_STATE_STATUS_REQ %s", diag);

    // Linux: in XDOMAIN_STATE_BONDING_UUID_HIGH, if target_link_width is set
    // and differs from current target width, reply ERROR_NOT_READY.
    if (fXdState == 1 /*XDOMAIN_STATE_BONDING_UUID_HIGH*/ &&
        fXdTargetLinkWidth && fXdTargetLinkWidth != tlw) {
        xdomainSendErrorResponse(route, seq, TBXDP_ERROR_NOT_READY);
        return;
    }

    uint8_t pkt[44];
    bzero(pkt, sizeof(pkt));
    xdpFillHeader(pkt, route, seq, TBXDP_LINK_STATE_STATUS_RESP, sizeof(pkt));
    xdPut32(pkt + 32, 0); // status = success (tb_xdp_link_state_status_response)
    pkt[36] = slw;
    pkt[37] = tlw;
    pkt[38] = sls;
    pkt[39] = tls;
    xdomainSendPacket(kUSB4PkgXDomainResp, pkt, sizeof(pkt));
}

void OpenUSB4::xdomainSendLinkChangeResponse(uint64_t route, uint8_t seq) {
    uint8_t pkt[36];
    bzero(pkt, sizeof(pkt));
    xdpFillHeader(pkt, route, seq, TBXDP_LINK_STATE_CHANGE_RESP, sizeof(pkt));
    xdPut32(pkt + 32, 0); // status = 0
    xdomainSendPacket(kUSB4PkgXDomainResp, pkt, sizeof(pkt));
}

// Deferred handling of XDP link-state requests (Linux tb_xdp_schedule_request
// + tb_xdp_handle_request cases LINK_STATE_STATUS_REQUEST / CHANGE_REQUEST).
void OpenUSB4::xdomainProcessPendingLinkReq() {
    uint8_t req = fXdPendLinkReq;
    uint8_t seq = fXdPendLinkSeq;
    uint8_t tlw = fXdPendLinkTlw;
    uint8_t tls = fXdPendLinkTls;
    uint64_t route = fXdPendLinkRoute;
    uint32_t len = fXdPendLinkLen;
    fXdPendLinkReq = 0;

    if (req == TBXDP_LINK_STATE_STATUS_REQ) {
        xdomainSendLinkStatusResponse(route, seq);
        return;
    }
    if (req == TBXDP_LINK_STATE_CHANGE_REQ) {
        char lcDiag[128];
        snprintf(lcDiag, sizeof(lcDiag),
                 "seq=%u tlw=0x%x tls=0x%x len=%u state=%u bonding=%u target=0x%x",
                 seq, tlw, tls, len, fXdState, fXdBondingPossible ? 1 : 0,
                 fXdTargetLinkWidth);
        setProperty("Stage7_LinkChangeReq", lcDiag);
        LOG("XDomain: LINK_STATE_CHANGE_REQ %s", lcDiag);
        // Linux: accepted only in XDOMAIN_STATE_BONDING_UUID_HIGH with
        // pkg_len >= sizeof(struct tb_xdp_link_state_change) (= 36).
        if (fXdState == 1 /*BONDING_UUID_HIGH*/ && fXdBondingPossible && len >= 36) {
            fXdTargetLinkWidth = tlw;
            xdomainSendLinkChangeResponse(route, seq);
        } else {
            xdomainSendErrorResponse(route, seq, TBXDP_ERROR_NOT_READY);
        }
        return;
    }
}

// Calls tbipSendLoginResponse/LogoutResponse declared in header as methods returning bool
static void tbipFillHeader(uint8_t *pkt, uint64_t route, uint8_t seq,
                           const uint8_t *initiatorUuid, const uint8_t *targetUuid,
                           uint32_t type, uint32_t size, uint32_t cmdId) {
    uint32_t length_sn = (size - 12) / 4;
    length_sn |= (static_cast<uint32_t>(seq & 3U) << 27);
    xdPut32(pkt + 0, static_cast<uint32_t>(route >> 32));
    xdPut32(pkt + 4, static_cast<uint32_t>(route & 0xffffffffULL));
    xdPut32(pkt + 8, length_sn);
    memcpy(pkt + 12, kTbnetSvcUuid, 16);
    memcpy(pkt + 28, initiatorUuid, 16);
    memcpy(pkt + 44, targetUuid, 16);
    xdPut32(pkt + 60, type);
    xdPut32(pkt + 64, cmdId);
}

bool OpenUSB4::tbipSendLoginResponse(uint64_t route, uint8_t seq, uint32_t cmdId) {
    // Linux tbnet_login_response(): struct thunderbolt_ip_login_response
    uint8_t pkt[100];
    bzero(pkt, sizeof(pkt));
    tbipFillHeader(pkt, route, seq, fXdLocalUuid, fXdRemoteUuid,
                   TBIP_LOGIN_RESPONSE, sizeof(pkt), cmdId);
    xdPut32(pkt + 68, 0);                // status = 0 (success)
    memcpy(pkt + 72, fXdLocalMac, 6);    // receiver_mac[2] (ETH_ALEN bytes)
    xdPut32(pkt + 80, 6);                // receiver_mac_len = ETH_ALEN
    fTbipLoginRespSent++;
    char di[128];
    snprintf(di, sizeof(di),
             "sent=%u type=1 route=0x%llx seq=%u cmd=%u len=%zu mac=%02x%02x%02x%02x%02x%02x",
             fTbipLoginRespSent, (unsigned long long)route, seq, cmdId, sizeof(pkt),
             fXdLocalMac[0], fXdLocalMac[1], fXdLocalMac[2],
             fXdLocalMac[3], fXdLocalMac[4], fXdLocalMac[5]);
    setProperty("Stage7_LoginRespInfo", di);
    LOG("TBIP: %s", di);
    xdomainSendPacket(kUSB4PkgXDomainResp, pkt, sizeof(pkt));
    return true;
}

bool OpenUSB4::tbipSendLogoutResponse(uint64_t route, uint8_t seq, uint32_t cmdId) {
    // Linux tbnet_logout_response(): TBIP_STATUS with a NEW command_id from our
    // counter (it ignores the request's command_id), sent as PDF 7.
    (void)cmdId;
    uint8_t pkt[72];
    bzero(pkt, sizeof(pkt));
    uint32_t newId = ++fTbipCmdId;
    tbipFillHeader(pkt, route, seq, fXdLocalUuid, fXdRemoteUuid,
                   TBIP_STATUS, sizeof(pkt), newId);
    xdPut32(pkt + 68, 0);
    char di[96];
    snprintf(di, sizeof(di), "sent LOGOUT_RESP route=0x%llx seq=%u cmd=%u len=%zu",
             (unsigned long long)route, seq, newId, sizeof(pkt));
    setProperty("Stage7_LogoutRespInfo", di);
    LOG("TBIP: %s", di);
    xdomainSendPacket(kUSB4PkgXDomainResp, pkt, sizeof(pkt));
    return true;
}

void OpenUSB4::tbipSendLogin() {
    if (!fXdUp) {
        return;
    }
    // Linux tbnet_login_request(): struct thunderbolt_ip_login
    uint8_t pkt[92];
    bzero(pkt, sizeof(pkt));
    uint8_t seq = static_cast<uint8_t>(fTbipLoginRetries & 3U);
    uint32_t cmdId = ++fTbipCmdId;
    tbipFillHeader(pkt, fXdRoute, seq,
                   fXdLocalUuid, fXdRemoteUuid, TBIP_LOGIN, sizeof(pkt), cmdId);
    xdPut32(pkt + 68, TBIP_LOGIN_PROTO_VERSION);
    xdPut32(pkt + 72, fTbipLocalTxPath); // transmit_path
    fTbipLoginReqSent++;
    fTbipLoginRetries++;
    char hex[48];
    snprintf(hex, sizeof(hex), "%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x",
             pkt[0], pkt[1], pkt[2], pkt[3], pkt[4], pkt[5], pkt[6], pkt[7],
             pkt[8], pkt[9], pkt[10], pkt[11], pkt[12], pkt[13], pkt[14], pkt[15]);
    char di[200];
    snprintf(di, sizeof(di),
             "sent=%u route=0x%llx seq=%u cmd=%u len=%zu proto=%u path=%u hdr=%s",
             fTbipLoginReqSent, (unsigned long long)fXdRoute, seq, cmdId,
             sizeof(pkt), TBIP_LOGIN_PROTO_VERSION, fTbipLocalTxPath, hex);
    setProperty("Stage7_LoginReqInfo", di);
    xdomainSendPacket(kUSB4PkgXDomainResp, pkt, sizeof(pkt));
    setProperty("Stage7_TbipLoginAttempts", (uint64_t)fTbipLoginRetries, 32);
    LOG("TBIP: %s", di);
}

void OpenUSB4::tbipHandlePacket(uint8_t pdf, const uint8_t *hostPkt, uint32_t len) {
    // Linux tbnet_handle_packet(): fixed struct thunderbolt_ip_header layout
    if (!hostPkt || len < TBIP_HEADER_SIZE) {
        setProperty("Stage7_TbipReject", "short");
        return;
    }
    uint32_t rawRouteHi = xdGet32(hostPkt + 0);
    uint32_t routeLo = xdGet32(hostPkt + 4);
    uint64_t route = ((static_cast<uint64_t>(rawRouteHi) << 32) | routeLo) & ~(1ULL << 63);
    uint32_t length_sn = xdGet32(hostPkt + 8);
    uint32_t seq = (length_sn & TBIP_HDR_SN_MASK) >> TBIP_HDR_SN_SHIFT;
    uint32_t type = xdGet32(hostPkt + 60);
    uint32_t cmdId = xdGet32(hostPkt + 64);

    if (!fXdUp) {
        xdomainOnConnect(hostPkt + 44, hostPkt + 28, route);
    }

    // Linux tbnet_handle_packet() "Make sure the packet is for us"
    if (memcmp(hostPkt + 28, fXdRemoteUuid, 16) != 0 ||
        memcmp(hostPkt + 44, fXdLocalUuid, 16) != 0) {
        setProperty("Stage7_TbipReject", "uuid_mismatch");
        return;
    }
    if (route != fXdRoute) {
        char rj[96];
        snprintf(rj, sizeof(rj), "route_mismatch got=0x%llx exp=0x%llx",
                 (unsigned long long)route, (unsigned long long)fXdRoute);
        setProperty("Stage7_TbipReject", rj);
        return;
    }

    char diag[220];
    snprintf(diag, sizeof(diag),
             "pdf=%u type=%u len_sn=0x%08x seq=%u cmd=%u raw_hi=%08x route=0x%llx len=%u "
             "init=%02x%02x%02x%02x tgt=%02x%02x%02x%02x",
             pdf, type, length_sn, seq, cmdId, rawRouteHi, (unsigned long long)route, len,
             hostPkt[28], hostPkt[29], hostPkt[30], hostPkt[31],
             hostPkt[44], hostPkt[45], hostPkt[46], hostPkt[47]);
    setProperty("Stage7_TbipLastPkt", diag);

    if (type == TBIP_LOGIN) {
        // Linux case TBIP_LOGIN:
        //   if (!netif_running(net->dev) || !READ_ONCE(net->accept_login)) break;
        if (!fXdUp || !fNetController || !fNetController->isReady() ||
            !fTbipAcceptLogin) {
            setProperty("Stage7_TbipReject", "login_netif_down");
            return;
        }
        if (len < 92) {
            setProperty("Stage7_TbipReject", "login_short");
            return;
        }
        uint32_t proto = xdGet32(hostPkt + 68);
        uint32_t txPath = xdGet32(hostPkt + 72);
        snprintf(diag, sizeof(diag), "LOGIN proto=%u path=%u len=%u pdf=%u",
                 proto, txPath, len, pdf);
        setProperty("Stage7_TbipLastResp", diag);
        LOG("TBIP: received %s", diag);
        char rxHex[48];
        snprintf(rxHex, sizeof(rxHex), "%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x",
                 hostPkt[0], hostPkt[1], hostPkt[2], hostPkt[3],
                 hostPkt[4], hostPkt[5], hostPkt[6], hostPkt[7],
                 hostPkt[8], hostPkt[9], hostPkt[10], hostPkt[11],
                 hostPkt[12], hostPkt[13], hostPkt[14], hostPkt[15]);
        setProperty("Stage7_TbipRxLoginHdr", rxHex);
        (void)tbipSendLoginResponse(route, static_cast<uint8_t>(seq), cmdId);
        fTbipLoginReceived = true;
        // Peer is now doing the two-way TBIP login handshake; stop cold-boot kicks.
        fColdBootLoginKicks = 0;
        fColdBootKickTicks = 0;
        fTbipRemoteTxPath = txPath;
        setProperty("Stage7_TbipLoginRecv", "1");
        setProperty("Stage7_TbipRemoteTxPath", (uint64_t)fTbipRemoteTxPath, 32);
        // Linux: if (login_retries >= TBNET_LOGIN_RETRIES || !login_sent) {
        //             login_retries = 0; queue_delayed_work(login_work, 0); }
        if (fTbipLoginRetries >= TBNET_LOGIN_RETRIES || !fTbipLoginSent) {
            fTbipLoginRetries = 0;
            fTbipLoginWorkArmed = true;
            fTbipLoginPending = true;
        }
        return;
    }

    if (type == TBIP_LOGOUT) {
        LOG("TBIP: received LOGOUT");
        (void)tbipSendLogoutResponse(route, static_cast<uint8_t>(seq), cmdId);
        // Linux master main.c: answer Logout, then if accept_login:
        //   accept_login = false; queue_work(disconnect_work)   (tear_down(false))
        if (fTbipAcceptLogin) {
            fTbipAcceptLogin = false;
            fTbipLoginWorkArmed = false;
            fTbipTearDownPending = true;
            fTbipTearDownRearm = true;
            fTbipTearDownSendLogout = false;
            if (fXdTimer) {
                fXdTimer->setTimeoutMS(100);
            }
        }
        return;
    }

    if (type == TBIP_STATUS) {
        uint32_t status = len >= 72 ? xdGet32(hostPkt + 68) : 0;
        snprintf(diag, sizeof(diag), "STATUS=0x%08x len=%u pdf=%u seq=%u cmd=%u",
                 status, len, pdf, seq, cmdId);
        setProperty("Stage7_TbipLastResp", diag);
        LOG("TBIP: received %s", diag);
        return;
    }

    // Linux tb_xdomain_match() completes the pending LOGIN request when a
    // TB_CFG_PKG_XDOMAIN_RESP (PDF 7) arrives with matching route + protocol
    // UUID. It does not look at the TBIP type/status field at all.
    if (pdf == kUSB4PkgXDomainResp && type == TBIP_LOGIN_RESPONSE) {
        uint32_t status = len >= 72 ? xdGet32(hostPkt + 68) : 0;
        uint32_t macLen = len >= 84 ? xdGet32(hostPkt + 80) : 0;
        char lrDiag[176];
        snprintf(lrDiag, sizeof(lrDiag),
                 "LOGIN_RESPONSE status=0x%08x len=%u pdf=%u seq=%u cmd=%u raw_hi=%08x mac_len=%u",
                 status, len, pdf, seq, cmdId, rawRouteHi, macLen);
        setProperty("Stage7_TbipLastResp", lrDiag);
        setProperty("Stage7_TbipLoginRespRecv", lrDiag);
        LOG("TBIP: received %s", lrDiag);
        if (macLen >= 6 && len >= 78) {
            memcpy(fTbipPeerMac, hostPkt + 72, 6);
            fTbipPeerMacLen = 6;
            char macStr[24];
            snprintf(macStr, sizeof(macStr), "%02x%02x%02x%02x%02x%02x",
                     fTbipPeerMac[0], fTbipPeerMac[1], fTbipPeerMac[2],
                     fTbipPeerMac[3], fTbipPeerMac[4], fTbipPeerMac[5]);
            setProperty("Stage7_TbipPeerMac", macStr);
        }
        if (status != 0) {
            char sd[80];
            snprintf(sd, sizeof(sd), "status=0x%08x (Linux treats matching response as success)",
                     status);
            setProperty("Stage7_TbipLoginRespStatus", sd);
        }
        // Linux tb_xdomain_request() returns 0 as soon as the response matches
        // route+protocol UUID; tbnet_login_work() then sets login_sent=true.
        fTbipLoginSent = true;
        fTbipLoginRetries = 0;
        setProperty("Stage7_TbipLoginSent", "1");
        return;
    }

    snprintf(diag, sizeof(diag), "unknown type=%u len=%u pdf=%u", type, len, pdf);
    setProperty("Stage7_TbipReject", diag);
}

void OpenUSB4::xdomainHandlePacket(uint8_t pdf, const uint32_t *beWords, uint32_t wordCount) {
    if (!beWords || wordCount < 8) {
        return;
    }
    uint32_t len = wordCount * 4;
    if (len > CTRL_FRAME_SIZE - 4) {
        return;
    }
    uint8_t host[CTRL_FRAME_SIZE];
    memcpy(host, beWords, len);
    usb4SwapDwords(host, len);

    uint32_t routeHi = xdGet32(host + 0);
    uint32_t routeLo = xdGet32(host + 4);
    uint64_t route = (static_cast<uint64_t>(routeHi & 0x7fffffffU) << 32) | routeLo;
    uint32_t length_sn = xdGet32(host + 8);
    uint8_t seq = static_cast<uint8_t>((length_sn >> 27) & 3U);
    uint32_t payloadWords = length_sn & 0x3fU;
    uint32_t type = xdGet32(host + 28);

    if (payloadWords + 3 != wordCount) {
        char lm[64];
        snprintf(lm, sizeof(lm), "words=%u len_field=%u pdf=%u", wordCount, payloadWords, pdf);
        setProperty("Stage7_XdLenMismatch", lm);
        LOG("XDomain: length mismatch %s", lm);
        return;
    }
    // Linux tb_xdomain_handle_request(): length must be at least the XDP header
    // (32 bytes = 5 dwords after the 12-byte XDomain header).
    if (payloadWords < 5) {
        setProperty("Stage7_XdLenMismatch", "short_xdp");
        return;
    }

    const uint8_t *protoUuid = host + 12;
    if (memcmp(protoUuid, kTbnetSvcUuid, 16) == 0) {
        tbipHandlePacket(pdf, host, len);
        return;
    }
    if (memcmp(protoUuid, kXdpUuid, 16) == 0) {
        if (pdf != kUSB4PkgXDomainReq) {
            // XDP RESPONSE received
            uint32_t er = len >= 36 ? xdGet32(host + 32) : 0;
            fXdLastRespType = static_cast<uint8_t>(type);
            fXdLastRespErr = er;
            fXdLastRespLen = len;
            char rd[160];
            snprintf(rd, sizeof(rd),
                     "xdp_resp type=%u err/status=0x%08x seq=%u raw_hi=%08x route=0x%llx len=%u",
                     type, er, seq, routeHi, (unsigned long long)route, len);
            setProperty("Stage7_LastXdResp", rd);
            LOG("XDomain: %s", rd);

            // SW CM active XDomain discovery (Linux tb_xdp_uuid_request -> UUID_RESPONSE)
            if (!fIcmMode && fNetEnabled && type == TBXDP_UUID_RESPONSE && len >= 56 && route != 0) {
                const uint8_t *remoteUuid = host + 32;
                if (memcmp(remoteUuid, fSwCmLocalUuid, 16) == 0) {
                    setProperty("Stage7_XDomain", "loopback_ignored");
                    LOG("XDomain: ignoring intra-domain loopback UUID on route=0x%llx",
                        (unsigned long long)route);
                    return;
                }
                USB4PortSlot *slot = findSlotByLanePort(static_cast<uint8_t>(route & 0x3fULL));
                if (slot) {
                    slot->xdomainActive = true;
                }
                xdomainOnConnect(fSwCmLocalUuid, remoteUuid, route);
                fXdBondingPossible = false; // Keep initial SW CM bring-up deterministic on single/bonded link
            }
            return;
        }
        char dst[48] = "";
        char src[48] = "";
        uint16_t offset = 0;
        if (len >= 68) {
            xdUuidStr(host + 32, src, sizeof(src));
            xdUuidStr(host + 48, dst, sizeof(dst));
            offset = xdGet16(host + 64);
        }
        if (!fXdUp && len >= 68 && fNetEnabled) {
            USB4PortSlot *slot = findSlotByLanePort(static_cast<uint8_t>(route & 0x3fULL));
            if (!fIcmMode && slot) {
                slot->xdomainActive = true;
            }
            xdomainOnConnect(fIcmMode ? (host + 48) : fSwCmLocalUuid, host + 32, route);
            if (!fIcmMode) {
                fXdBondingPossible = false;
            }
        }
        fXdLastReqType = type;
        fXdLastReqOffset = offset;
        char diag[220];
        snprintf(diag, sizeof(diag),
                 "req#%u type=%u seq=%u raw_hi=%08x route=0x%llx offset=%u len=%u src=%s dst=%s",
                 fXDomainReqCount, type, seq, routeHi, (unsigned long long)route,
                 offset, len, src, dst);
        setProperty("Stage7_LastXdReq", diag);
        LOG("XDomain: %s", diag);

        switch (type) {
        case TBXDP_UUID_REQUEST:
        case TBXDP_UUID_REQUEST_OLD:
            xdomainSendUuidResponse(route, seq);
            // In SW CM mode, if a peer host initiated UUID_REQUEST before our
            // probe completed, immediately request its UUID to bring up XDomain.
            if (!fIcmMode && fNetEnabled && !fXdUp && route != 0) {
                xdomainSendUuidRequest(route);
            }
            break;
        case TBXDP_PROPERTIES_REQUEST:
            xdomainSendPropsResponse(route, seq, host, len);
            break;
        case TBXDP_PROPERTIES_CHANGED_REQ:
            xdomainSendPropsChangedResponse(route, seq);
            break;
        case TBXDP_LINK_STATE_STATUS_REQ:
            // Linux tb_xdp_schedule_request(): defer to workqueue; our
            // xdomainTimerFired() is the workqueue equivalent.
            fXdPendLinkReq = static_cast<uint8_t>(type);
            fXdPendLinkSeq = seq;
            fXdPendLinkRoute = route;
            fXdPendLinkLen = len;
            if (fXdTimer) {
                fXdTimer->setTimeoutMS(50);
            }
            break;
        case TBXDP_LINK_STATE_CHANGE_REQ:
            fXdPendLinkReq = static_cast<uint8_t>(type);
            fXdPendLinkSeq = seq;
            fXdPendLinkTlw = len > 32 ? host[32] : 0;
            fXdPendLinkTls = len > 33 ? host[33] : 0;
            fXdPendLinkRoute = route;
            fXdPendLinkLen = len;
            if (fXdTimer) {
                fXdTimer->setTimeoutMS(50);
            }
            break;
        default:
            xdomainSendErrorResponse(route, seq, TBXDP_ERROR_NOT_SUPPORTED);
            break;
        }
        return;
    }
    LOG("XDomain: unknown protocol uuid type=%u pdf=%u", type, pdf);
}

// --- ICM XDomain path approval ---
bool OpenUSB4::icmApproveXDomain(uint16_t transmitPath, uint16_t transmitRing,
                                 uint16_t receivePath, uint16_t receiveRing) {
    if (!fXdUp) {
        return false;
    }
    uint8_t req[36];
    bzero(req, sizeof(req));
    req[0] = USB4_ICM_APPROVE_XDOMAIN;
    xdPut32(req + 4, static_cast<uint32_t>(fXdRoute >> 32));
    xdPut32(req + 8, static_cast<uint32_t>(fXdRoute & 0xffffffffULL));
    memcpy(req + 12, fXdRemoteUuid, 16);
    xdPut16(req + 28, transmitPath);
    xdPut16(req + 30, transmitRing);
    xdPut16(req + 32, receivePath);
    xdPut16(req + 34, receiveRing);

    uint8_t resp[36];
    bzero(resp, sizeof(resp));
    uint32_t respLen = 0;
    if (!icmRequest(req, sizeof(req), resp, sizeof(resp), &respLen,
                    USB4_ICM_APPROVE_XDOMAIN, 5000)) {
        setProperty("Stage7_ApproveXDomain", "timeout");
        return false;
    }
    if (resp[1] & USB4_ICM_FLAGS_ERROR) {
        setProperty("Stage7_ApproveXDomain", "fw_error");
        return false;
    }
    char val[64];
    snprintf(val, sizeof(val), "ok tp=%u tr=%u rp=%u rr=%u",
             transmitPath, transmitRing, receivePath, receiveRing);
    setProperty("Stage7_ApproveXDomain", val);
    LOG("ICM: APPROVE_XDOMAIN %s", val);
    publishLinkDiagnostics("ApproveXd");
    return true;
}

// --- SW CM XDomain DMA Hop Tunneling (Linux drivers/thunderbolt/tunnel.c) ---
// Programs the Host Router's 2 bidirectional DMA Hops directly (no ICM firmware):
//   RX Hop: Lane 0 (inHop=receivePath) -> NHI (nextHop=receiveRing), ingFc=1 egrFc=0
//   TX Hop: NHI (inHop=transmitRing)   -> Lane 0 (nextHop=transmitPath), egrFc=1
bool OpenUSB4::swCmApproveXDomain(uint16_t transmitPath, uint16_t transmitRing,
                                  uint16_t receivePath, uint16_t receiveRing) {
    uint8_t lanePort = static_cast<uint8_t>(fXdRoute & 0x3fULL);
    uint8_t nhiPort = fHostUpPort;
    if (!fXdUp || lanePort == 0 || nhiPort == 0 || transmitRing == 0 || receiveRing == 0) {
        setProperty("Stage7_ApproveXDomain", "swcm_invalid_args");
        return false;
    }

    setRx0InterruptMask(false);

    USB4PortSlot *slot = findSlotByLanePort(lanePort);
    if (slot) {
        usb4PortSetXDomain(slot, true);
    }

    // Clamp DMA RX lane credits to usable buffers (Linux tb_dma_init_rx_path)
    uint32_t rxCred = USB4_DMA_CREDITS;
    uint32_t cs4 = 0;
    if (cfgRead(0, kUSB4SpacePort, lanePort, USB4_ADP_CS_4, 1, &cs4, 150)) {
        uint32_t total = (cs4 & USB4_ADP_CS_4_TOTAL_MASK) >> USB4_ADP_CS_4_TOTAL_SHIFT;
        uint32_t nfc   = cs4 & USB4_ADP_CS_4_NFC_MASK;
        if (total > nfc) {
            uint32_t usable = total - nfc;
            if (rxCred > usable) {
                rxCred = usable;
            }
        }
    }
    if (rxCred < USB4_MIN_DMA_CREDITS) rxCred = USB4_MIN_DMA_CREDITS;
    if (rxCred > 64U) rxCred = 64U;

    // 1. DMA RX Hop: Peer Lane 0 (null port) -> Host NHI Ring 1
    //    Linux tb_dma_init_rx_path() + path.c:548-570 (single hop):
    //    ingress_fc=1, egress_fc=0, isLaneIngress=true
    bool rxOk = programDmaHop(0, lanePort, receivePath,
                              receiveRing, nhiPort, true,
                              true, static_cast<uint8_t>(rxCred),
                              true, false);
    // 2. DMA TX Hop: Host NHI Ring 1 (protocol adapter) -> Peer Lane 0
    //    Linux tb_dma_init_tx_path() + path.c:548-570 (single hop):
    //    isLaneIngress=false (preserve NHI adapter credits/IFC/ISE), egress_fc=1
    bool txOk = false;
    if (rxOk) {
        txOk = programDmaHop(0, nhiPort, transmitRing,
                             transmitPath, lanePort, true,
                             false, 0,
                             false, true);
        if (!txOk) {
            (void)deactivateHop(0, lanePort, receivePath);
        }
    }

    setRx0InterruptMask(true);

    if (!rxOk || !txOk) {
        char err[64];
        snprintf(err, sizeof(err), "swcm_fail rx=%u tx=%u", rxOk ? 1 : 0, txOk ? 1 : 0);
        setProperty("Stage7_ApproveXDomain", err);
        LOG("SW CM: XDomain DMA hop setup failed (%s)", err);
        return false;
    }

    char val[96];
    snprintf(val, sizeof(val), "swcm_ok lane=P%u nhi=P%u tp=%u tr=%u rp=%u rr=%u cred=%u",
             lanePort, nhiPort, transmitPath, transmitRing, receivePath, receiveRing, rxCred);
    setProperty("Stage7_ApproveXDomain", val);
    LOG("SW CM: XDomain DMA tunnel active (%s)", val);
    return true;
}

bool OpenUSB4::swCmDisconnectXDomain() {
    uint8_t lanePort = static_cast<uint8_t>(fXdRoute & 0x3fULL);
    uint8_t nhiPort = fHostUpPort;
    if (!fRingsStarted || lanePort == 0 || nhiPort == 0) {
        fTbipPathTeardownFailed = false;
        setProperty("Stage7_PathTeardown", "swcm_skipped");
        return true;
    }

    bool unmask = !fSleeping;
    if (unmask) {
        setRx0InterruptMask(false);
    }

    bool txOk = deactivateHop(0, nhiPort, NET_TX_RING_HOP);
    bool rxOk = true;
    if (fTbipRemoteTxPath != 0) {
        rxOk = deactivateHop(0, lanePort, static_cast<uint16_t>(fTbipRemoteTxPath));
    }

    if (unmask) {
        setRx0InterruptMask(true);
    }

    bool allOk = txOk && rxOk;
    fTbipPathTeardownFailed = !allOk;
    setProperty("Stage7_DisconnectXDomain", allOk ? "swcm_ok" : "swcm_fail");
    setProperty("Stage7_PathTeardown", allOk ? "ok" : "failed");
    LOG("SW CM: XDomain DMA tunnel torn down (lane=P%u tx=%u rx=%u)",
        lanePort, txOk ? 1 : 0, rxOk ? 1 : 0);
    return allOk;
}

// --- ThunderboltIP data path rings ---
bool OpenUSB4::tbipEnablePaths() {
    if (!fTbipRemoteTxPath) {
        return false;
    }
    setProperty("Stage7_Paths", "requested");
    if (fIcmMode) {
        return icmApproveXDomain(static_cast<uint16_t>(fTbipLocalTxPath),
                                 NET_TX_RING_HOP,
                                 static_cast<uint16_t>(fTbipRemoteTxPath),
                                 NET_RX_RING_HOP);
    }
    return swCmApproveXDomain(static_cast<uint16_t>(fTbipLocalTxPath),
                              NET_TX_RING_HOP,
                              static_cast<uint16_t>(fTbipRemoteTxPath),
                              NET_RX_RING_HOP);
}

bool OpenUSB4::tbipStartRings() {
    if (!fBar0Base || !fHopCount || fHopCount > 64) {
        char d[128];
        snprintf(d, sizeof(d), "invalid bar=%u hop=%u", fBar0Base ? 1 : 0, fHopCount);
        setProperty("Stage7_RingsFail", d);
        return false;
    }
    void *txRv = nullptr, *rxRv = nullptr, *txBv = nullptr, *rxBv = nullptr;
    const uint32_t txRingOff = NHI_REG_TX_RING_BASE + NET_TX_RING_HOP * 16U;
    const uint32_t txOptOff  = NHI_REG_TX_OPTIONS_BASE + NET_TX_RING_HOP * 32U;
    const uint32_t rxRingOff = NHI_REG_RX_RING_BASE + NET_RX_RING_HOP * 16U;
    const uint32_t rxOptOff  = NHI_REG_RX_OPTIONS_BASE + NET_RX_RING_HOP * 32U;
    uint32_t txBit = NET_TX_RING_HOP;
    uint32_t rxBit = fHopCount + NET_RX_RING_HOP;
    uint32_t mask = 0;

    // v0.9.60: TBIP DMA buffers are retained across reconnects (freed only in
    // OpenUSB4::stop()). Linux tbnet allocates one 4KB page per frame via
    // dma_map_page(), so it never needs a 4MB contiguous block on reconnect.
    // Our previous tbipStopRings() freed all 4 buffers (~5.2MB physically
    // contiguous) and tbipStartRings() re-allocated them on every reconnect;
    // after hours of uptime the 4MB contiguous TX buffer cannot be re-acquired
    // and reconnection gets stuck in an infinite LOGIN loop (Stage7_Rings=failed).
    // Reuse the already-allocated buffers here; only allocate on first start.
    if (fNetTxRingDescMem && fNetRxRingDescMem && fNetTxBufMem && fNetRxBufMem) {
        txRv = fNetTxRingDescMem->getBytesNoCopy();
        rxRv = fNetRxRingDescMem->getBytesNoCopy();
        txBv = fNetTxBufMem->getBytesNoCopy();
        rxBv = fNetRxBufMem->getBytesNoCopy();
        setProperty("Stage7_TbipDma", "reused");
    } else {
        tbipReleaseDmaBuffers();
        fNetTxRingDescMem = allocDMABuffer(NET_TX_RING_SIZE * sizeof(NHIRingDesc), &fNetTxRingPhys, &txRv);
        fNetRxRingDescMem = allocDMABuffer(NET_RING_SIZE * sizeof(NHIRingDesc), &fNetRxRingPhys, &rxRv);
        fNetTxBufMem = allocDMABuffer(NET_TX_RING_SIZE * NET_FRAME_SIZE, &fNetTxBufPhys, &txBv);
        fNetRxBufMem = allocDMABuffer(NET_RING_SIZE * NET_FRAME_SIZE, &fNetRxBufPhys, &rxBv);
        if (!fNetTxRingDescMem || !fNetRxRingDescMem || !fNetTxBufMem || !fNetRxBufMem) {
            char d[160];
            snprintf(d, sizeof(d), "dma bar=1 hop=%u txrd=%u rxrd=%u txb=%u rxb=%u",
                     fHopCount, fNetTxRingDescMem ? 1 : 0, fNetRxRingDescMem ? 1 : 0,
                     fNetTxBufMem ? 1 : 0, fNetRxBufMem ? 1 : 0);
            setProperty("Stage7_RingsFail", d);
            LOG("TBIP: DMA buffer allocation failed (%s)", d);
            goto fail;
        }
        setProperty("Stage7_TbipDma", "allocated");
    }

    fNetTxRing = reinterpret_cast<volatile NHIRingDesc *>(txRv);
    fNetRxRing = reinterpret_cast<volatile NHIRingDesc *>(rxRv);
    fNetTxBufVirt = reinterpret_cast<uint8_t *>(txBv);
    fNetRxBufVirt = reinterpret_cast<uint8_t *>(rxBv);
    bzero(txRv, NET_TX_RING_SIZE * sizeof(NHIRingDesc));
    bzero(rxRv, NET_RING_SIZE * sizeof(NHIRingDesc));
    fNetTxProd = 0;
    fNetTxCons = 0;
    fNetRxHead = 0;
    fNetRxNext = 0;
    fNetFrameId = 0;
    fTbipTxWatchCons = 0;
    fTbipTxStallTicks = 0;

    // Cleanly disable and zero Ring 1 before reprogramming it, matching
    // tbipStopRings() and reprogramControlRings().
    writeMMIO32(txOptOff + 0, 0);
    writeMMIO32(rxOptOff + 0, 0);
    (void)readMMIO32(rxOptOff + 0);
    writeMMIO32(txRingOff + 0, 0);
    writeMMIO32(txRingOff + 4, 0);
    writeMMIO32(txRingOff + 8, 0);
    writeMMIO32(txRingOff + 12, 0);
    writeMMIO32(rxRingOff + 0, 0);
    writeMMIO32(rxRingOff + 4, 0);
    writeMMIO32(rxRingOff + 8, 0);
    writeMMIO32(rxRingOff + 12, 0);
    (void)readMMIO32(rxRingOff + 8);

    // Linux tbnet_open(): tb_ring_throttling(tx/rx, TBNET_THROTTLING=128000ns)
    // -> REG_INT_THROTTLING_RATE + vector*4 = 128000/256 = 500 (0x1f4).
    // programRingInterruptVector() below writes this per ring, matching Linux
    // ring_interrupt_active() (which indexes throttling by ring->vector).
    writeMMIO32(NHI_REG_INT_THROTTLING_RATE, 500U);

    // Linux tb_ring_start() TX ring (frame mode, no RAW)
    writeMMIO32(txRingOff + 0, static_cast<uint32_t>(fNetTxRingPhys & 0xffffffffULL));
    writeMMIO32(txRingOff + 4, static_cast<uint32_t>(fNetTxRingPhys >> 32));
    writeMMIO32(txRingOff + 8, 0);
    writeMMIO32(txRingOff + 12, NET_TX_RING_SIZE);
    writeMMIO32(txOptOff + 4, 0);
    writeMMIO32(txOptOff + 0, NHI_RING_FLAG_ENABLE);

    // Linux tb_ring_start() RX ring (frame mode, sof_mask=BIT(1), eof_mask=BIT(2)):
    // enable the ring FIRST (cons=0, prod=0), optionally enable E2E flow control
    // bound to NET_TX_RING_HOP (matching Linux tbnet_open() + nhi.c:776),
    // THEN post descriptors 0..size-2 and ring the consumer doorbell.
    writeMMIO32(rxRingOff + 0, static_cast<uint32_t>(fNetRxRingPhys & 0xffffffffULL));
    writeMMIO32(rxRingOff + 4, static_cast<uint32_t>(fNetRxRingPhys >> 32));
    writeMMIO32(rxRingOff + 8, 0);
    writeMMIO32(rxRingOff + 12, (0U << 16) | NET_RING_SIZE);
    writeMMIO32(rxOptOff + 4, ((1U << TBIP_PDF_FRAME_START) << 16) | (1U << TBIP_PDF_FRAME_END));
    writeMMIO32(rxOptOff + 0, NHI_RING_FLAG_ENABLE);
    (void)readMMIO32(rxOptOff + 0);
    if (fTbipE2eEnabled) {
        writeMMIO32(rxOptOff + 0,
                    NHI_RING_FLAG_ENABLE | NHI_RING_FLAG_E2E_FC |
                    ((static_cast<uint32_t>(NET_TX_RING_HOP) << 12) & 0x007ff000U));
        (void)readMMIO32(rxOptOff + 0);
    }
    setProperty("Stage7_TbipE2E", fTbipE2eEnabled ? "on" : "off");

    // Post RX descriptors 0..size-2, then notify head (ring_iowrite_cons)
    for (uint16_t i = 0; i < NET_RING_SIZE - 1; i++) {
        fNetRxRing[fNetRxHead].phys = fNetRxBufPhys + static_cast<uint64_t>(fNetRxHead) * NET_FRAME_SIZE;
        fNetRxRing[fNetRxHead].meta = nhiMakeDescMeta(0, 0, 0,
                                                      NHI_DESC_FLAG_POSTED | NHI_DESC_FLAG_INTERRUPT);
        fNetRxRing[fNetRxHead].time = 0;
        fNetRxHead = (fNetRxHead + 1) % NET_RING_SIZE;
    }
    xdBarrier();
    writeMMIO32(rxRingOff + 8, fNetRxHead);

    // Mark rings live BEFORE unmasking their interrupts: interruptOccurred()
    // gates NAPI poll on fNetRingStarted, so an MSI arriving during unmask
    // would otherwise be dropped (lost wakeup -> ~1s ping latency on the first
    // link establishment until a later interrupt drains the RX ring).
    fNetRingStarted = true;

    // Linux ring_interrupt_active(ring, true) for both TBIP rings:
    // DMA_MISC auto-clear + INT_VEC_ALLOC[interrupt_index] = vector +
    // THROTTLING_RATE[vector] = 500, then unmask the ring interrupt bit.
    // TX interrupt_index = hop (NET_TX_RING_HOP),
    // RX interrupt_index = hop + hop_count (fHopCount + NET_RX_RING_HOP).
    if (txBit < 64) {
        programRingInterruptVector(txBit);
        uint32_t off = NHI_REG_RING_INTERRUPT_BASE + (txBit / 32U) * 4U;
        uint32_t m = readMMIO32(off);
        m |= (1U << (txBit % 32U));
        writeMMIO32(off, m);
    }
    if (rxBit < 64) {
        programRingInterruptVector(rxBit);
        uint32_t off = NHI_REG_RING_INTERRUPT_BASE + (rxBit / 32U) * 4U;
        uint32_t m = readMMIO32(off);
        m |= (1U << (rxBit % 32U));
        writeMMIO32(off, m);
    }
    publishHexProp("Stage7_TBIP_IRQ_Mask", readMMIO32(NHI_REG_RING_INTERRUPT_BASE), 32);
    publishHexProp("Stage7_TBIP_IRQ_Mask1", readMMIO32(NHI_REG_RING_INTERRUPT_BASE + 4), 32);
    (void)mask;

    // Linux nhi_clear_interrupt(): clear any stale notify status left over
    // from before the rings were started, then do one safe poll after unmask
    // to cover the lost-wakeup window (paths are not enabled yet, so no real
    // traffic can be present; this only picks up already-completed descriptors).
    {
        uint32_t notifyRegs = NHI_RING_NOTIFY_REG_COUNT(fHopCount);
        if (notifyRegs > 4U) {
            notifyRegs = 4U;
        }
        for (uint32_t r = 0; r < notifyRegs; r++) {
            (void)readMMIO32(NHI_REG_RING_NOTIFY_BASE + r * 4U);
        }
        (void)tbipPoll(64);
    }

    setProperty("Stage7_RingsFail", "none");
    LOG("TBIP: rings started (txHop=%u rxHop=%u)", NET_TX_RING_HOP, NET_RX_RING_HOP);
    return true;

fail:
    // v0.9.60: keep any buffers that did succeed so a later retry only needs
    // to allocate the missing ones (no repeated 4MB contiguous churn).
    return false;
}

void OpenUSB4::tbipReleaseDmaBuffers() {
    if (fNetTxRingDescMem) { fNetTxRingDescMem->complete(kIODirectionInOut); OSSafeReleaseNULL(fNetTxRingDescMem); }
    if (fNetRxRingDescMem) { fNetRxRingDescMem->complete(kIODirectionInOut); OSSafeReleaseNULL(fNetRxRingDescMem); }
    if (fNetTxBufMem)      { fNetTxBufMem->complete(kIODirectionInOut);      OSSafeReleaseNULL(fNetTxBufMem); }
    if (fNetRxBufMem)      { fNetRxBufMem->complete(kIODirectionInOut);      OSSafeReleaseNULL(fNetRxBufMem); }
    fNetTxRing = nullptr;
    fNetRxRing = nullptr;
    fNetTxBufVirt = nullptr;
    fNetRxBufVirt = nullptr;
    fNetTxRingPhys = 0;
    fNetRxRingPhys = 0;
    fNetTxBufPhys = 0;
    fNetRxBufPhys = 0;
    setProperty("Stage7_TbipDma", "released");
}

void OpenUSB4::tbipStopRings() {
    if (fNetPollTimer) {
        fNetPollTimer->cancelTimeout();
    }
    if (fNetRingStarted && fBar0Base) {
        const uint32_t txRingOff = NHI_REG_TX_RING_BASE + NET_TX_RING_HOP * 16U;
        const uint32_t rxRingOff = NHI_REG_RX_RING_BASE + NET_RX_RING_HOP * 16U;
        writeMMIO32(NHI_REG_TX_OPTIONS_BASE + NET_TX_RING_HOP * 32U, 0);
        writeMMIO32(NHI_REG_RX_OPTIONS_BASE + NET_RX_RING_HOP * 32U, 0);
        // Linux tb_ring_stop(): disable options, then drop the DMA ring
        // base/size/head registers so a reused ring is cleanly reinitialized
        // after sleep/wake or peer reconnect.
        writeMMIO32(txRingOff + 0, 0);
        writeMMIO32(txRingOff + 4, 0);
        writeMMIO32(txRingOff + 8, 0);
        writeMMIO32(txRingOff + 12, 0);
        writeMMIO32(rxRingOff + 0, 0);
        writeMMIO32(rxRingOff + 4, 0);
        writeMMIO32(rxRingOff + 8, 0);
        writeMMIO32(rxRingOff + 12, 0);
        (void)readMMIO32(txRingOff + 0);
        (void)readMMIO32(rxRingOff + 0);
        auto clrIrqBit = [this](uint32_t bit) {
            if (bit >= 64) return;
            uint32_t off = NHI_REG_RING_INTERRUPT_BASE + (bit / 32U) * 4U;
            uint32_t m = readMMIO32(off);
            m &= ~(1U << (bit % 32U));
            writeMMIO32(off, m);
        };
        clrIrqBit(NET_TX_RING_HOP);
        clrIrqBit(fHopCount + NET_RX_RING_HOP);
    }
    fNetRingStarted = false;
    fNetTxProd = 0;
    fNetTxCons = 0;
    fNetRxHead = 0;
    fNetRxNext = 0;
    fTbipTxStallTicks = 0;
    fTbipTxWatchCons = 0;
    // v0.9.60: retain the 4 DMA buffers for the next reconnect (see
    // tbipStartRings()); only drop software ring pointers here.
    fNetTxRing = nullptr;
    fNetRxRing = nullptr;
    fNetTxBufVirt = nullptr;
    fNetRxBufVirt = nullptr;
    setProperty("Stage7_TbipDma", "retained");
}

void OpenUSB4::tbipReclaimTxLocked() {
    if (!fNetTxRing) {
        return;
    }
    while (fNetTxCons != fNetTxProd) {
        uint32_t meta = fNetTxRing[fNetTxCons].meta;
        if (!(nhiDescFlags(meta) & NHI_DESC_FLAG_COMPLETED)) {
            break;
        }
        fNetTxCons = (fNetTxCons + 1) % NET_TX_RING_SIZE;
    }
}

bool OpenUSB4::icmDisconnectXDomain() {
    // Linux icm_tr_disconnect_xdomain_paths(): stage 1, sleep 10-50us, stage 2
    bool allOk = true;
    for (int stage = 1; stage <= 2; stage++) {
        uint8_t req[32];
        bzero(req, sizeof(req));
        req[0] = USB4_ICM_DISCONNECT_XDOMAIN;
        req[4] = static_cast<uint8_t>(stage);
        xdPut32(req + 8, static_cast<uint32_t>(fXdRoute >> 32));
        xdPut32(req + 12, static_cast<uint32_t>(fXdRoute & 0xffffffffULL));
        memcpy(req + 16, fXdRemoteUuid, 16);
        uint8_t resp[32];
        bzero(resp, sizeof(resp));
        uint32_t respLen = 0;
        bool ok = icmRequest(req, sizeof(req), resp, sizeof(resp), &respLen,
                             USB4_ICM_DISCONNECT_XDOMAIN, 1000);
        if (!ok || (resp[1] & USB4_ICM_FLAGS_ERROR)) {
            allOk = false;
        }
        char val[64];
        snprintf(val, sizeof(val), "stage%d=%s", stage,
                 (ok && !(resp[1] & USB4_ICM_FLAGS_ERROR)) ? "ok" : "fail");
        setProperty("Stage7_DisconnectXDomain", val);
        LOG("ICM: DISCONNECT_XDOMAIN %s", val);
        if (stage == 1) {
            IODelay(50);
        }
    }
    // If this failed (typically the peer went to sleep and stopped answering
    // ICM), keep a flag so the next tbipMaybeConnect() retries the path
    // teardown once the peer is awake before approving new paths.
    fTbipPathTeardownFailed = !allOk;
    setProperty("Stage7_PathTeardown", allOk ? "ok" : "failed");
    return allOk;
}

// Linux start_login()
void OpenUSB4::tbipStartLogin() {
    fTbipLoginSent = false;
    fTbipLoginReceived = false;
    fTbipLoginRetries = 0;
    fTbipLoginTicks = 0;
    fTbipLoginPending = false;
    fTbipLoginDelayTicks = 3; // start_login(): queue login_work after 1000 ms
    fTbipLoginWorkArmed = true;
    fTbipAcceptLogin = true;
    setProperty("Stage7_TbipLoginSent", "0");
    setProperty("Stage7_TbipLoginRecv", "0");
}

// Linux tbnet_disconnect_work(): send a TBIP_LOGOUT request (TBIP_LOGOUT type,
// route, seq=0, new command_id) - best effort (Linux retries while timeout).
bool OpenUSB4::tbipSendLogoutRequest() {
    uint8_t pkt[68];
    bzero(pkt, sizeof(pkt));
    uint32_t cmdId = ++fTbipCmdId;
    tbipFillHeader(pkt, fXdRoute, 0, fXdLocalUuid, fXdRemoteUuid,
                   TBIP_LOGOUT, sizeof(pkt), cmdId);
    char di[128];
    snprintf(di, sizeof(di), "sent LOGOUT route=0x%llx seq=0 cmd=%u len=%zu",
             (unsigned long long)fXdRoute, cmdId, sizeof(pkt));
    setProperty("Stage7_LogoutReqInfo", di);
    LOG("TBIP: %s", di);
    xdomainSendPacket(kUSB4PkgXDomainResp, pkt, sizeof(pkt));
    return true;
}

// Linux tbnet_open(): TBIP login (and therefore rings + carrier-on) only
// starts once the interface is up/enabled. On macOS, XDomain can connect and
// finish login during cold boot before IONetworkInterface::enable() has run;
// publishing link-active before that leaves BSD/DLIL's output queue with no
// carrier-off->on transition after open, so the first TX packets sit in the
// ifnet queue for ~1s. Defer login until enable()/isEnabled(), and let
// enable() replay the link state.
void OpenUSB4::tbipBeginLoginWhenReady() {
    if (!fXdUp || !fNetController || !fNetController->isEnabled()) {
        if (fXdUp) {
            setProperty("Stage7_TbipLoginGate", "wait_enable");
        }
        return;
    }
    if (fNetRingStarted) {
        fTbipStartLoginPending = false;
        return;
    }
    if (!fTbipStartLoginPending && (fTbipLoginSent || fTbipLoginWorkArmed)) {
        return;
    }
    fTbipStartLoginPending = false;

    if (fColdBootPretrainedLink) {
        fColdBootPretrainedLink = false;
        fColdBootLoginKicks = 3;
        (void)tbipSendLogoutRequest(); // Linux tbnet_logout_request()
        setProperty("Stage7_ColdBootLogout", "sent");
        LOG("TBIP: cold-boot pretrained link, sent TBIP_LOGOUT to reset peer login");
    }

    tbipStartLogin();
    setProperty("Stage7_TbipLoginGate", "started_after_enable");
    if (fXdTimer) {
        fXdTimer->setTimeoutMS(200);
    }
}

// Linux tbnet_connected_work()
void OpenUSB4::tbipMaybeConnect() {
    if (!fXdUp || !fTbipLoginSent || !fTbipLoginReceived || fNetRingStarted) {
        return;
    }
    if (!fNetController || !fNetController->isReady()) {
        setProperty("Stage7_Paths", "wait_enable");
        return;
    }
    // Linux: tb_xdomain_alloc_in_hopid(xd, remote_transmit_path)
    uint32_t maxHop = fLocalMaxHop ? fLocalMaxHop : 15;
    if (fTbipRemoteTxPath < NET_PATH_MIN_HOPID || fTbipRemoteTxPath > maxHop) {
        char b[80];
        snprintf(b, sizeof(b), "remote_tx_path=%u out of range %u..%u",
                 fTbipRemoteTxPath, NET_PATH_MIN_HOPID, maxHop);
        setProperty("Stage7_Paths", b);
        fTbipLoginSent = false; // tbnet_connect_failed()
        return;
    }
    // Linux: tb_ring_start(tx), tb_ring_start(rx), alloc rx buffers, alloc tx
    // buffers, enable paths LAST so RX ring is primed before any packet.
    if (!tbipStartRings()) {
        setProperty("Stage7_Rings", "failed");
        fTbipLoginSent = false; // tbnet_connect_failed()
        return;
    }
    // Sleep/wake recovery: if the previous DISCONNECT_XDOMAIN failed (peer
    // asleep), clear the stale path now that it is awake before approving the
    // rebuilt path. Otherwise the peer/ICM can keep a half-dead one-way path.
    if (fTbipPathTeardownFailed) {
        setProperty("Stage7_PathRebuild", "retry_disconnect");
        LOG("TBIP: retrying stale XDomain path disconnect before approve");
        if (fIcmMode) {
            (void)icmDisconnectXDomain();
        } else {
            (void)swCmDisconnectXDomain();
        }
    }
    if (!tbipEnablePaths()) {
        tbipStopRings();
        LOG("TBIP: enable paths failed");
        setProperty("Stage7_Paths", "failed");
        setProperty("Stage7_Rings", "stopped");
        fTbipLoginSent = false; // tbnet_connect_failed()
        return;
    }
    fTbipPathTeardownFailed = false;
    fTbipTxStallTicks = 0;
    fTbipPathsActive = true;
    setProperty("Stage7_Paths", "active");
    setProperty("Stage7_Rings", "started");
    if (fNetController && fNetController->isReady()) {
        fNetController->setLinkUp(true);
    }
    LOG("TBIP: connection up (localPath=%u remotePath=%u)",
        fTbipLocalTxPath, fTbipRemoteTxPath);
}

// Linux tbnet_tear_down(): disable paths BEFORE stopping rings/freeing buffers
void OpenUSB4::tbipTearDown(bool sendLogout) {
    fTbipAcceptLogin = false;
    fTbipLoginWorkArmed = false;
    fTbipLoginPending = false;
    fTbipTxStallTicks = 0;
    fColdBootLoginKicks = 0;
    fColdBootKickTicks = 0;
    bool connected = fNetRingStarted; // netif_carrier_ok() equivalent
    if (fNetController) {
        fNetController->setLinkUp(false);
    }
    if (fTbipLoginSent && fTbipLoginReceived && sendLogout) {
        // Linux sends up to TBNET_LOGOUT_RETRIES (10) requests waiting
        // 1000 ms each; our async model sends one request (best effort).
        (void)tbipSendLogoutRequest();
    }
    if (connected) {
        if (fTbipPathsActive) {
            if (fIcmMode) {
                (void)icmDisconnectXDomain(); // tb_xdomain_disable_paths() FIRST
            } else {
                (void)swCmDisconnectXDomain();
            }
        }
        tbipStopRings();
        fTbipRemoteTxPath = 0; // tb_xdomain_release_in_hopid()
    }
    fTbipPathsActive = false;
    fTbipReasmActive = false;
    fTbipReasmLen = 0;
    fTbipReasmFrameCount = 0;
    fTbipReasmFrameId = 0;
    fTbipReasmNextIndex = 0;
    fTbipLoginRetries = 0;
    fTbipLoginSent = false;
    fTbipLoginReceived = false;
    fTbipLoginTicks = 0;
    fTbipLoginDelayTicks = 0x7fffffff; // wait for peer LOGIN (queues work_0)
    setProperty("Stage7_Paths", "down");
    setProperty("Stage7_TbipLoginSent", "0");
    setProperty("Stage7_TbipLoginRecv", "0");
    LOG("TBIP: teardown done (send_logout=%d)", sendLogout ? 1 : 0);
}

void OpenUSB4::tbipStop() {
    // Linux tbnet_stop()/xdomain remove -> tbnet_tear_down(true) on workqueue.
    // If called from control-ring RX dispatch (async context), defer the whole
    // teardown to the workloop timer like Linux disconnect_work.
    if (fInAsyncPacket) {
        fTbipAcceptLogin = false;
        fTbipLoginWorkArmed = false;
        fTbipTearDownPending = true;
        fTbipTearDownRearm = false;
        fTbipTearDownSendLogout = true;
        if (fXdTimer) {
            fXdTimer->setTimeoutMS(100);
        }
        return;
    }
    tbipTearDown(true);
}

static uint16_t tbipTxCsumFold(uint32_t sum) {
    while (sum >> 16) {
        sum = (sum & 0xffffU) + (sum >> 16);
    }
    return static_cast<uint16_t>(sum);
}

// Linux tbnet_start_xmit(): split Ethernet frame into TBNET_MAX_PAYLOAD_SIZE
// fragments, fill thunderbolt_ip_frame_header (frame_size/index/id/count),
// post all descriptors then a single ring notify. Returns 0 ok, -1 stall
// (caller returns kIOReturnOutputStall like NETDEV_TX_BUSY), -2 drop.
//
// Copies directly from the mbuf chain into the TBIP TX ring slots (no staging
// buffer, no per-frame IOMalloc, no serializing staging lock). For IPv4 TSO
// the IPv4 header length/checksum and the whole TCP checksum are finalized in
// place in the TX ring slots before the producer doorbell is rung.
int OpenUSB4::tbipTransmitMbuf(mbuf_t m, uint32_t len,
                               mbuf_tso_request_flags_t tsoReq,
                               mbuf_csum_request_flags_t csumReq,
                               bool *tsoFinalized) {
    if (tsoFinalized) {
        *tsoFinalized = false;
    }
    if (!fNetRingStarted || !fNetTxRing || !m || len == 0 ||
        len > (TBNET_MAX_MTU - 14U)) {
        return -2;
    }
    if (!fNetLock) {
        return -2;
    }
    uint32_t nframes = (len + TBNET_MAX_PAYLOAD_SIZE - 1U) / TBNET_MAX_PAYLOAD_SIZE;
    if (nframes > TBIP_MAX_FRAGS) {
        return -2;
    }

    IOLockLock(fNetLock);
    tbipReclaimTxLocked();
    uint32_t used = (static_cast<uint32_t>(fNetTxProd) + NET_TX_RING_SIZE - fNetTxCons) % NET_TX_RING_SIZE;
    uint32_t avail = (NET_TX_RING_SIZE - 1U) - used;
    if (avail < nframes) {
        IOLockUnlock(fNetLock);
        return -1; // netif_stop_queue() + NETDEV_TX_BUSY equivalent
    }

    const uint16_t firstSlot = fNetTxProd;
    const uint16_t frameId = fNetFrameId;
    uint32_t offset = 0;
    mbuf_t cur = m;
    size_t curOff = 0;
    auto copyChunk = [&](uint8_t *dst, uint32_t n) -> bool {
        uint32_t done = 0;
        while (done < n) {
            while (cur && curOff >= mbuf_len(cur)) {
                cur = mbuf_next(cur);
                curOff = 0;
            }
            if (!cur) {
                return false;
            }
            const uint8_t *d = static_cast<const uint8_t *>(mbuf_data(cur));
            if (!d) {
                return false;
            }
            size_t availBytes = mbuf_len(cur) - curOff;
            size_t take = availBytes;
            if (take > n - done) {
                take = n - done;
            }
            if (take) {
                memcpy(dst + done, d + curOff, take);
                curOff += take;
                done += static_cast<uint32_t>(take);
            } else {
                cur = mbuf_next(cur);
                curOff = 0;
            }
        }
        return true;
    };

    for (uint32_t i = 0; i < nframes; i++) {
        const uint16_t slot = static_cast<uint16_t>((firstSlot + i) % NET_TX_RING_SIZE);
        uint8_t *buf = fNetTxBufVirt + static_cast<size_t>(slot) * NET_FRAME_SIZE;
        uint32_t chunk = len - offset;
        if (chunk > TBNET_MAX_PAYLOAD_SIZE) {
            chunk = TBNET_MAX_PAYLOAD_SIZE;
        }
        xdPut32(buf + 0, chunk);                  // frame_size
        xdPut16(buf + 4, static_cast<uint16_t>(i)); // frame_index
        xdPut16(buf + 6, frameId);                // frame_id
        xdPut32(buf + 8, nframes);                // frame_count
        if (!copyChunk(buf + NET_HDR_SIZE, chunk)) {
            IOLockUnlock(fNetLock);
            return -2;
        }
        fNetTxRing[slot].phys = fNetTxBufPhys + static_cast<uint64_t>(slot) * NET_FRAME_SIZE;
        fNetTxRing[slot].time = 0;
        fNetTxRing[slot].meta = nhiMakeDescMeta(NET_HDR_SIZE + chunk,
                                                TBIP_PDF_FRAME_END, TBIP_PDF_FRAME_START,
                                                NHI_DESC_FLAG_POSTED | NHI_DESC_FLAG_INTERRUPT);
        offset += chunk;
    }

    const bool isTsoV4   = (tsoReq & MBUF_TSO_IPV4) != 0;
    const bool needIpCs  = isTsoV4 || ((csumReq & MBUF_CSUM_REQ_IP) != 0);
    const bool needTcpCs = isTsoV4 || ((csumReq & MBUF_CSUM_REQ_TCP) != 0);
    if (needIpCs || needTcpCs) {
        bool ok = false;
        uint8_t *frag0 = fNetTxBufVirt +
            static_cast<size_t>(firstSlot) * NET_FRAME_SIZE + NET_HDR_SIZE;
        const uint32_t chunk0 = (len > TBNET_MAX_PAYLOAD_SIZE)
            ? TBNET_MAX_PAYLOAD_SIZE : len;
        if (len >= 14U + 20U && chunk0 >= 14U + 20U &&
            frag0[12] == 0x08 && frag0[13] == 0x00) {
            uint8_t *ip = frag0 + 14;
            uint32_t ihl = static_cast<uint32_t>(ip[0] & 0x0f) * 4U;
            uint32_t ipLen = len - 14U;
            uint16_t fragOff = static_cast<uint16_t>(((ip[6] & 0x1f) << 8) | ip[7]);
            if ((ip[0] >> 4) == 4 && ihl >= 20U && ihl <= ipLen &&
                14U + ihl <= chunk0 && ipLen <= 0xffffU) {
                if (isTsoV4) {
                    ip[2] = static_cast<uint8_t>(ipLen >> 8);
                    ip[3] = static_cast<uint8_t>(ipLen & 0xff);
                }
                if (needIpCs) {
                    ip[10] = 0;
                    ip[11] = 0;
                    uint32_t sum = 0;
                    for (uint32_t j = 0; j < ihl; j += 2U) {
                        sum += (static_cast<uint32_t>(ip[j]) << 8) | ip[j + 1U];
                    }
                    uint16_t ipCsum = static_cast<uint16_t>(~tbipTxCsumFold(sum));
                    ip[10] = static_cast<uint8_t>(ipCsum >> 8);
                    ip[11] = static_cast<uint8_t>(ipCsum & 0xff);
                }
                if (needTcpCs && ip[9] == 6 && fragOff == 0 &&
                    ihl + 20U <= ipLen && 14U + ihl + 20U <= chunk0) {
                    const uint32_t tcpOff = 14U + ihl;
                    const uint32_t tcpLen = ipLen - ihl;
                    uint8_t *tcp = frag0 + tcpOff;
                    tcp[16] = 0;
                    tcp[17] = 0;
                    uint32_t sum = 0;
                    for (uint32_t j = 0; j < 8U; j += 2U) {
                        sum += (static_cast<uint32_t>(ip[12U + j]) << 8) | ip[13U + j];
                    }
                    sum += 6U;       // IPPROTO_TCP
                    sum += tcpLen;
                    // Sum TCP header+payload across ring fragments. Fragment
                    // payload starts are 4084-byte aligned (even) and tcpOff
                    // is even (14 + multiple-of-4 IHL), so 16-bit word
                    // alignment is preserved across fragment boundaries.
                    for (uint32_t i = 0; i < nframes; i++) {
                        uint32_t fragStart = i * TBNET_MAX_PAYLOAD_SIZE;
                        uint32_t chunk = len - fragStart;
                        if (chunk > TBNET_MAX_PAYLOAD_SIZE) {
                            chunk = TBNET_MAX_PAYLOAD_SIZE;
                        }
                        uint32_t s = 0;
                        if (tcpOff > fragStart) {
                            s = tcpOff - fragStart;
                        }
                        if (s >= chunk) {
                            continue;
                        }
                        const uint8_t *b = fNetTxBufVirt +
                            static_cast<size_t>((firstSlot + i) % NET_TX_RING_SIZE) * NET_FRAME_SIZE +
                            NET_HDR_SIZE;
                        uint32_t j = s;
                        for (; j + 1U < chunk; j += 2U) {
                            sum += (static_cast<uint32_t>(b[j]) << 8) | b[j + 1U];
                        }
                        if (j < chunk) {
                            sum += static_cast<uint32_t>(b[j]) << 8;
                        }
                    }
                    uint16_t tcpCsum = static_cast<uint16_t>(~tbipTxCsumFold(sum));
                    tcp[16] = static_cast<uint8_t>(tcpCsum >> 8);
                    tcp[17] = static_cast<uint8_t>(tcpCsum & 0xff);
                    ok = true;
                }
            }
        }
        if (tsoFinalized) {
            *tsoFinalized = ok;
        }
    }

    const uint16_t newProd = static_cast<uint16_t>((firstSlot + nframes) % NET_TX_RING_SIZE);
    fNetTxProd = newProd;
    xdBarrier();
    writeMMIO32(NHI_REG_TX_RING_BASE + NET_TX_RING_HOP * 16U + 8,
                static_cast<uint32_t>(fNetTxProd) << 16);
    clock_get_uptime(&fLastOutUptime);
    // Linux: if (svc->prtcstns & TBNET_MATCH_FRAGS_ID) frame_id++
    fNetFrameId++;
    IOLockUnlock(fNetLock);
    fTbipTxCount += nframes;
    // Do not call IOService::setProperty() on the TX hot path; tbipPoll() /
    // publishStats() publish Stage7_TxCount periodically instead.
    return 0;
}

// Linux tbnet_tx_callback(): return buffers and wake the queue when at least
// half of the TX ring is available again.
void OpenUSB4::tbipReclaimTx() {
    if (!fNetLock || !fNetRingStarted) {
        return;
    }
    IOLockLock(fNetLock);
    uint32_t usedBefore = (static_cast<uint32_t>(fNetTxProd) + NET_TX_RING_SIZE - fNetTxCons) % NET_TX_RING_SIZE;
    uint32_t availBefore = (NET_TX_RING_SIZE - 1U) - usedBefore;
    tbipReclaimTxLocked();
    uint32_t usedAfter = (static_cast<uint32_t>(fNetTxProd) + NET_TX_RING_SIZE - fNetTxCons) % NET_TX_RING_SIZE;
    uint32_t availAfter = (NET_TX_RING_SIZE - 1U) - usedAfter;
    IOLockUnlock(fNetLock);
    if (availBefore < NET_TX_RING_HALF && availAfter >= NET_TX_RING_HALF &&
        fNetController) {
        fNetController->wakeQueue();
    }
}

// Linux tbnet_poll() NAPI poll (one call per service; budget = NAPI budget).
// Returns number of complete Ethernet packets delivered.
int OpenUSB4::tbipPoll(int budget) {
    if (!fNetRingStarted || !fNetRxRing) {
        return 0;
    }
    fTbipServiceCalls++;
    int delivered = 0;
    int frames = 0;
    bool haveOutTs = false;
    auto noteDeliver = [&]() {
        uint64_t now = 0;
        clock_get_uptime(&now);
        if (fLastOutUptime && now >= fLastOutUptime) {
            fLastOutToRxUs = (now - fLastOutUptime) / 1000ULL;
            if (!haveOutTs) {
                haveOutTs = true;
                setProperty("Stage7_OutToRxUs", fLastOutToRxUs, 64);
            }
        }
    };
    auto deliver = [&](const uint8_t *pkt, uint32_t pktLen) {
        fTbipRxCount++;
        noteDeliver();
        // Cold-boot guard (v0.9.54): only deliver RX frames once
        // TBNetController::start() has attached its IONetworkInterface.
        // Otherwise allocatePacket() can run before the Ethernet controller
        // is ready and fault inside mbuf_allocpacket()/m_mclfree() at boot.
        if (fNetController && fNetController->isReady()) {
            fNetController->deliverRx(pkt, pktLen);
        }
    };

    // Linux tbnet_poll(): loop while rx_packets < budget, where rx_packets
    // counts TBIP frames (fragments), not completed Ethernet packets. A
    // multi-frame jumbo packet can consume up to TBIP_MAX_FRAGS budget.
    while (frames < budget && frames < NET_RING_SIZE) {
        xdBarrier();
        uint32_t meta = fNetRxRing[fNetRxNext].meta;
        uint16_t flags = nhiDescFlags(meta);
        if (!(flags & NHI_DESC_FLAG_COMPLETED)) {
            break;
        }
        // Ensure the DMA-written descriptor status/payload is visible before
        // reading frame headers and data out of the RX buffer.
        xdBarrier();
        uint16_t idx = fNetRxNext;
        fNetRxNext = (fNetRxNext + 1) % NET_RING_SIZE;
        frames++;
        // Linux tbnet_frame_size(): the 12-bit RX descriptor length encodes a
        // full TBNET_FRAME_SIZE (4096) frame as 0. AppleThunderboltIP TSO
        // fills the first TBIP fragment to NET_FRAME_SIZE, so dlen == 0 is a
        // valid full frame, not a zero-length / invalid frame.
        uint32_t dlen = nhiDescLength(meta);
        if (dlen == 0) {
            dlen = NET_FRAME_SIZE;
        }
        const uint8_t *buf = fNetRxBufVirt + static_cast<size_t>(idx) * NET_FRAME_SIZE;

        // Linux tbnet_check_frame()
        bool ok = true;
        uint32_t crcBefore = fTbipRxCrcErr;
        uint32_t lenBefore = fTbipRxLenErr;
        uint32_t missBefore = fTbipRxMissedErr;
        if (flags & 0x1) {              // RING_DESC_CRC_ERROR
            fTbipRxCrcErr++;
            ok = false;
        } else if (flags & 0x4) {       // RING_DESC_BUFFER_OVERRUN
            fTbipRxOverErr++;
            ok = false;
        } else if (dlen <= NET_HDR_SIZE) {
            fTbipRxLenErr++;
            ok = false;
        } else {
            uint32_t frameSize = xdGet32(buf + 0);
            uint16_t frameIndex = xdGet16(buf + 4);
            uint16_t frameId = xdGet16(buf + 6);
            uint32_t frameCount = xdGet32(buf + 8);
            if (frameSize == 0 || frameSize > dlen - NET_HDR_SIZE) {
                fTbipRxLenErr++;
                ok = false;
            } else if (fTbipReasmActive) {
                if (frameCount != fTbipReasmFrameCount) {
                    fTbipRxLenErr++;
                    ok = false;
                } else if (frameIndex != fTbipReasmNextIndex ||
                           frameId != fTbipReasmFrameId) {
                    fTbipRxMissedErr++;
                    ok = false;
                } else if (fTbipReasmLen + frameSize > TBNET_MAX_MTU) {
                    fTbipRxLenErr++;
                    ok = false;
                } else {
                    memcpy(fTbipReasm + fTbipReasmLen, buf + NET_HDR_SIZE, frameSize);
                    fTbipReasmLen += frameSize;
                    fTbipReasmNextIndex++;
                    if (frameIndex == frameCount - 1) {
                        deliver(fTbipReasm, fTbipReasmLen);
                        delivered++;
                        fTbipReasmActive = false;
                        fTbipReasmLen = 0;
                        fTbipReasmNextIndex = 0;
                    }
                }
            } else {
                if (frameCount == 0 || frameCount > TBIP_MAX_FRAGS) {
                    fTbipRxLenErr++;
                    ok = false;
                } else if (frameIndex != 0) {
                    fTbipRxMissedErr++;
                    ok = false;
                } else if (frameCount == 1) {
                    deliver(buf + NET_HDR_SIZE, frameSize);
                    delivered++;
                } else {
                    if (frameSize > sizeof(fTbipReasm)) {
                        fTbipRxLenErr++;
                        ok = false;
                    } else {
                        memcpy(fTbipReasm, buf + NET_HDR_SIZE, frameSize);
                        fTbipReasmLen = frameSize;
                        fTbipReasmFrameCount = frameCount;
                        fTbipReasmFrameId = frameId;
                        fTbipReasmNextIndex = 1;
                        fTbipReasmActive = true;
                    }
                }
            }
        }
        if (!ok) {
            uint32_t fs = xdGet32(buf + 0);
            uint16_t fi = xdGet16(buf + 4);
            uint16_t fid = xdGet16(buf + 6);
            uint32_t fc = xdGet32(buf + 8);
            char err[160];
            snprintf(err, sizeof(err),
                     "flg=0x%x dlen=%u fs=%u fi=%u fid=%u fc=%u rlen=%u active=%d",
                     flags, dlen, fs, fi, fid, fc, fTbipReasmLen, fTbipReasmActive);
            setProperty("Stage7_TbipLastRxErr", err);
            if (fTbipRxLenErr != lenBefore) {
                setProperty("Stage7_TbipLastLenErr", err);
            } else if (fTbipRxMissedErr != missBefore) {
                setProperty("Stage7_TbipLastMissErr", err);
            } else if (fTbipRxCrcErr != crcBefore) {
                setProperty("Stage7_TbipLastCrcErr", err);
            }
            fTbipRxDrop++;
            fTbipReasmActive = false;
            fTbipReasmLen = 0;
            fTbipReasmNextIndex = 0;
        }

        // Linux tbnet_alloc_rx_buffers() + tb_ring_rx(): every returned RX
        // buffer is reposted and the consumer doorbell (absolute head index)
        // is written immediately, not deferred until the end of the poll.
        uint16_t slot = fNetRxHead;
        fNetRxRing[slot].phys = fNetRxBufPhys + static_cast<uint64_t>(slot) * NET_FRAME_SIZE;
        fNetRxRing[slot].time = 0;
        fNetRxRing[slot].meta = nhiMakeDescMeta(0, 0, 0,
                                                NHI_DESC_FLAG_POSTED | NHI_DESC_FLAG_INTERRUPT);
        fNetRxHead = (fNetRxHead + 1) % NET_RING_SIZE;
        xdBarrier();
        writeMMIO32(NHI_REG_RX_RING_BASE + NET_RX_RING_HOP * 16U + 8,
                    static_cast<uint32_t>(fNetRxHead));
    }

    if (fNetController) {
        fNetController->publishStats();
    }

    char stats[128];
    snprintf(stats, sizeof(stats), "crc=%u over=%u len=%u missed=%u drop=%u",
             fTbipRxCrcErr, fTbipRxOverErr, fTbipRxLenErr, fTbipRxMissedErr,
             fTbipRxDrop);
    setProperty("Stage7_RxStats", stats);
    setProperty("Stage7_TxCount", (uint64_t)fTbipTxCount, 32);
    setProperty("Stage7_RxCount", (uint64_t)fTbipRxCount, 32);
    setProperty("Stage7_RxDrop", (uint64_t)fTbipRxDrop, 32);
    setProperty("Stage7_TbipServiceCalls", (uint64_t)fTbipServiceCalls, 32);
    publishHexProp("Stage7_TbipLastNotify0", fTbipLastNotify0, 32);
    publishHexProp("Stage7_TbipLastNotify1", fTbipLastNotify1, 32);
    (void)haveOutTs;
    (void)delivered;
    return frames;
}

// IOKit equivalent of Linux NAPI softirq poll + tb_ring_poll_complete()
void OpenUSB4::netPollThunk(OSObject *owner, IOTimerEventSource *sender) {
    OpenUSB4 *self = OSDynamicCast(OpenUSB4, owner);
    if (!self || !self->fNetRingStarted) {
        return;
    }
    int frames = self->tbipPoll(64);
    bool more = (frames >= 64);
    // Linux NAPI keeps the interrupt masked while budget is exhausted and
    // relies on the NAPI core to reschedule. Here the workloop timer is also
    // the NAPI scheduler: returning early with RX still masked and relying on
    // setTimeoutMS(0) from inside the timer callback can leave RX masked after
    // a heavy burst (iPerf3 stress), so later single replies only get polled
    // when a TX-completion interrupt happens to arrive (~1s ping interval).
    // Always unmask RX before returning/scheduling; if budget was exhausted,
    // re-poll once and re-arm the timer with RX already unmasked.
    if (self->fBar0Base) {
        uint32_t rxBit = self->fHopCount + NET_RX_RING_HOP;
        if (rxBit < 64) {
            uint32_t off = NHI_REG_RING_INTERRUPT_BASE + (rxBit / 32U) * 4U;
            uint32_t m = self->readMMIO32(off);
            self->writeMMIO32(off, m | (1U << (rxBit % 32U)));
        }
        int frames2 = self->tbipPoll(64);
        if (frames2 >= 64) {
            more = true;
        }
    }
    if (more && self->fNetPollTimer) {
        self->fNetPollTimer->setTimeoutMS(0);
    }
    (void)sender;
}

void OpenUSB4::tbipNetControllerStopping() {
    tbipStop();
}

// IONetworkInterface::enable() -> TBNetController::enable(): the macOS
// equivalent of Linux netdev open. Cold-boot XDomain connect/login is now
// deferred to this point; also called on re-enable to resume a pending login.
void OpenUSB4::tbipNetControllerEnabled() {
    // enable() may run on the IONetworkInterface/controller workloop rather
    // than the OpenUSB4 workloop; only record the event here. xdomainTimerFired
    // (already periodic while fXdUp) starts the deferred login on the OpenUSB4
    // workloop within the next 300 ms tick.
    setProperty("Stage7_NetEnableGate", "enabled");
    if (fXdUp && !fNetRingStarted) {
        fTbipStartLoginPending = true;
    }
}

void OpenUSB4::tbipNetControllerDisabled() {
    setProperty("Stage7_NetEnableGate", "disabled");
    if (fXdUp && (fNetRingStarted || fTbipLoginSent || fTbipLoginWorkArmed)) {
        fTbipAcceptLogin = false;
        fTbipLoginWorkArmed = false;
        fTbipStartLoginPending = false;
        fTbipTearDownPending = true;
        fTbipTearDownRearm = false;
        fTbipTearDownSendLogout = true;
    }
}
