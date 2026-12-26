#include "TBNetwork.hpp"
#include "OpenUSB4.hpp"
#include <IOKit/IOLib.h>
#include <IOKit/network/IOOutputQueue.h>
#include <kern/clock.h>
#include <net/if.h>
#include <net/kpi_interface.h>
#include <net/net_kev.h>
#include <sys/kern_event.h>
#include <sys/socket.h>

OSDefineMetaClassAndAbstractStructors(AppleThunderboltIPPort, IOEthernetController)

#define super AppleThunderboltIPPort
OSDefineMetaClassAndStructors(TBNetController, AppleThunderboltIPPort)

bool TBNetController::init(OSDictionary *dictionary) {
    if (!super::init(dictionary)) {
        return false;
    }
    fOwner = nullptr;
    fInterface = nullptr;
    fActiveMedium = nullptr;
    bzero(&fMac, sizeof(fMac));
    bzero(fLocation, sizeof(fLocation));
    fLinkUp = false;
    fStarted = false;
    fEnabled = false;
    fTsoBridgeSynced = false;
    fFirstLinkKickDone = false;
    fFirstLinkKickStage = 0;
    fFirstLinkKickTicks = 0;
    fEnabledUptime = 0;
    fTxPackets = 0;
    fRxPackets = 0;
    fTxStalls = 0;
    fTxDrops = 0;
    fRxMaxLen = 0;
    fInSubmitRet = 0;
    fInFlushTotal = 0;
    fTsoPackets = 0;
    fTsoMaxLen = 0;
    fTsoDrops = 0;
    fLastRxLen = 0;
    fLastRxEtherType = 0;
    fLastRxMbufLen = 0;
    fLastRxPkthdrLen = 0;
    fLastStatsPublishNs = 0;
    fLastStatsRxPackets = 0;
    fLastStatsTxPackets = 0;
    return true;
}

void TBNetController::free() {
    OSSafeReleaseNULL(fInterface);
    OSSafeReleaseNULL(fActiveMedium);
    super::free();
}

bool TBNetController::start(IOService *provider) {
    if (fStarted) {
        return true;
    }
    fOwner = OSDynamicCast(OpenUSB4, provider);
    if (!fOwner) {
        setProperty("TBIP Start", "no_owner");
        return false;
    }
    setProperty("TBIP Owner", "OpenUSB4");
    // Present as a native built-in ThunderboltIP network port.
    //
    // macOS configd (SCNetworkInterface.c / SCNetworkSet.c) classifies an
    // Ethernet controller as kSortThunderbolt when:
    //   1. IOObjectConformsTo(controller, "AppleThunderboltIPPort") is true
    //      (satisfied by inheriting AppleThunderboltIPPort), and
    //   2. IOEthernetInterface has IOBuiltin = true (set via provider's
    //      "built-in" property + configureInterface()),
    // and automatically creates and populates the native "Thunderbolt Bridge"
    // (bridge0) with members named "Thunderbolt 1" / "Thunderbolt 2" via
    // IOLocation.
    //
    // Never hand-build IOMediumDictionary / IOSelectedMedium / IOActiveMedium
    // properties: IONetworkController owns them and every dictionary value must
    // be an IONetworkMedium object. Publish the media through the official
    // publishMediumDictionary() API below.
    setProperty(kIOBuiltin, kOSBooleanTrue);
    if (fLocation[0] != '\0') {
        setProperty(kIOLocation, fLocation);
    }
    if (!super::start(provider)) {
        setProperty("TBIP Start", "super_failed");
        IOLog("TBNetController: super::start failed\n");
        return false;
    }
    if (!publishMedia()) {
        setProperty("TBIP Start", "publish_media_failed");
        IOLog("TBNetController: publishMediumDictionary failed\n");
        return false;
    }
    // Publish the initial link-down state BEFORE attachInterface() so the
    // interface is created already knowing the link is inactive. Calling
    // setLinkStatus() after attach caused macOS to defer input/socket wakeups
    // (~1s ping latency) on the active port; setting it pre-attach avoids that
    // transition while still keeping the unused second NHI port link-down
    // (no 169.254.x.x IP / no second connected Thunderbolt service).
    setLinkStatus(kIONetworkLinkValid, fActiveMedium, 0);
    setProperty("TBIP Link", "down");
    IOEthernetInterface *iface = nullptr;
    if (!attachInterface(reinterpret_cast<IONetworkInterface **>(&iface), true) || !iface) {
        setProperty("TBIP Start", "attach_interface_failed");
        IOLog("TBNetController: attachInterface failed\n");
        return false;
    }
    fInterface = iface;
    fStarted = true;
    // v0.9.57 diagnostic: expose the IOKit output queue class so timing
    // capture can tell whether TX packets are serviced synchronously
    // (IOBasicOutputQueue) or by a separate queue thread.
    IOOutputQueue *oq = getOutputQueue();
    if (oq && oq->getMetaClass()) {
        setProperty("Stage7_OutputQueueClass", oq->getMetaClass()->getClassName());
    }
    setProperty("TBIP Start", "ok");
    IOLog("TBNetController: interface attached\n");
    return true;
}

void TBNetController::stop(IOService *provider) {
    if (fOwner) {
        fOwner->tbipNetControllerStopping();
    }
    fStarted = false;
    fEnabled = false;
    OSSafeReleaseNULL(fInterface);
    super::stop(provider);
}

bool TBNetController::configureInterface(IONetworkInterface *interface) {
    if (!super::configureInterface(interface)) {
        return false;
    }
    if (interface) {
        interface->setProperty(kIOBuiltin, kOSBooleanTrue);
        if (fLocation[0] != '\0') {
            interface->setProperty(kIOLocation, fLocation);
        }
    }
    return true;
}

IOReturn TBNetController::enable(IONetworkInterface *interface) {
    // IONetworkInterface::enable() is the authoritative "network stack ready"
    // signal: it runs after the interface is registered and the kernel's
    // mbuf/cluster caches are initialized. Do not allocate RX mbufs before
    // this point (cold-boot panic in mbuf_allocpacket -> _m_mclfree).
    fEnabled = true;
    clock_get_uptime(&fEnabledUptime);
    setProperty("Stage7_NetEnabled", "yes");
    setProperty("Stage7_NetEnabledUptime", fEnabledUptime, 64);
    // Set if_tso_v4_mtu = 65500 immediately (before bridge_ioctl_add() runs);
    // avoid re-entrant ifnet_event() from inside the SIOCSIFFLAGS ioctl path.
    // setLinkUp(true) / kickFirstLinkDownUp() also trigger a bridge TSO refresh
    // on the workloop in case bridge0 attached before enable().
    applyTsoMtuAndNotify(interface ? interface : fInterface, false);
    // Replay the controller's current link state now that the interface is
    // actually open/enabled. This mirrors Linux netif_carrier_off/on after
    // dev_open: if cold-boot login completed before enable(), BSD/DLIL must
    // still see the carrier-off->on transition in the open state or its TX
    // queue never starts (first TX stalled until the next packet, ~1s ping).
    if (fLinkUp) {
        setLinkStatus(kIONetworkLinkValid | kIONetworkLinkActive,
                      fActiveMedium, 80000000000ULL);
        setProperty("Stage7_LinkOnEnable", "active");
    } else {
        setLinkStatus(kIONetworkLinkValid, fActiveMedium, 0);
        setProperty("Stage7_LinkOnEnable", "down");
    }
    if (fOwner) {
        fOwner->tbipNetControllerEnabled();
    }
    IOLog("TBNetController: enable()\n");
    return kIOReturnSuccess;
}

IOReturn TBNetController::disable(IONetworkInterface *interface) {
    (void)interface;
    fEnabled = false;
    fEnabledUptime = 0;
    if (fLinkUp) {
        setLinkStatus(kIONetworkLinkValid, fActiveMedium, 0);
    }
    setProperty("Stage7_NetEnabled", "no");
    IOLog("TBNetController: disable()\n");
    return kIOReturnSuccess;
}

void TBNetController::setMacAddress(const uint8_t mac[6]) {
    for (int i = 0; i < 6; i++) {
        fMac.bytes[i] = mac[i];
    }
}

void TBNetController::setLocation(const char *loc) {
    if (!loc || loc[0] == '\0') {
        fLocation[0] = '\0';
        return;
    }
    snprintf(fLocation, sizeof(fLocation), "%s", loc);
}

static void tbNetEmitIfCapChanged(ifnet_t ifp) {
    if (!ifp) {
        return;
    }
    struct {
        u_int32_t ifnet_family;
        u_int32_t unit;
        char if_name[IFNAMSIZ];
    } evData;
    bzero(&evData, sizeof(evData));
    evData.ifnet_family = ifnet_family(ifp);
    evData.unit = ifnet_unit(ifp);
    const char *name = ifnet_name(ifp);
    if (name) {
        strlcpy(evData.if_name, name, sizeof(evData.if_name));
    }
    alignas(struct kern_event_msg) char msgBuf[KEV_MSG_HEADER_SIZE + sizeof(evData)];
    bzero(msgBuf, sizeof(msgBuf));
    struct kern_event_msg *hdr = reinterpret_cast<struct kern_event_msg *>(msgBuf);
    hdr->total_size   = static_cast<u_int32_t>(sizeof(msgBuf));
    hdr->vendor_code  = KEV_VENDOR_APPLE;
    hdr->kev_class    = KEV_NETWORK_CLASS;
    hdr->kev_subclass = KEV_DL_SUBCLASS;
    hdr->event_code   = KEV_DL_IFCAP_CHANGED;
    memcpy(msgBuf + KEV_MSG_HEADER_SIZE, &evData, sizeof(evData));
    (void)ifnet_event(ifp, hdr);
}

// XNU if_bridge.c:bridge_set_tso() computes bridge0's if_tso_v4_mtu as the
// minimum of all members' if_tso_v4_mtu, and clamps 0 -> if_mtu (1500) —
// completely disabling TSO over bridge0 if a member never called
// ifnet_set_tso_mtu() (IONetworkInterface leaves if_tso_v4_mtu == 0!).
// Furthermore, bridge_set_tso() only updates bridge0's if_tso_v4_mtu when
// (offload != bridge->if_hwassist), so toggling IFNET_TSO_IPV4 off and back
// on with KEV_DL_IFCAP_CHANGED guarantees bridge0 re-reads 65500 regardless
// of whether bridge_ioctl_add() ran before or after enable().
void TBNetController::applyTsoMtuAndNotify(IONetworkInterface *interface,
                                           bool forceBridgeRefresh) {
    if (!interface) {
        return;
    }
    ifnet_t ifp = interface->getIfnet();
    if (!ifp) {
        return;
    }
    const u_int32_t kTbipTsoV4Mtu = 65500U;
    u_int32_t beforeMtu = 0;
    (void)ifnet_get_tso_mtu(ifp, AF_INET, &beforeMtu);
    errno_t setErr = ifnet_set_tso_mtu(ifp, AF_INET, kTbipTsoV4Mtu);
    if (forceBridgeRefresh) {
        ifnet_offload_t origOffload = ifnet_offload(ifp);
        if (origOffload & IFNET_TSO_IPV4) {
            (void)ifnet_set_offload(ifp, origOffload & ~static_cast<ifnet_offload_t>(IFNET_TSO_IPV4));
            tbNetEmitIfCapChanged(ifp);
            (void)ifnet_set_offload(ifp, origOffload);
            setErr = ifnet_set_tso_mtu(ifp, AF_INET, kTbipTsoV4Mtu);
            tbNetEmitIfCapChanged(ifp);
        }
    }
    u_int32_t afterMtu = 0;
    (void)ifnet_get_tso_mtu(ifp, AF_INET, &afterMtu);
    char diag[64];
    snprintf(diag, sizeof(diag), "before=%u after=%u err=%d",
             static_cast<unsigned>(beforeMtu), static_cast<unsigned>(afterMtu),
             static_cast<int>(setErr));
    setProperty("Stage7_TsoMtu", diag);
}

bool TBNetController::publishMedia() {
    // ThunderboltIP links up at 80 Gbps (Gen4 x4). Use the standard Ethernet
    // autoselect + full-duplex medium so ifconfig/ifmedia reports a valid
    // medium instead of "<unknown type>" and the bridge can go active.
    OSDictionary *dict = OSDictionary::withCapacity(1);
    if (!dict) {
        return false;
    }
    const IOMediumType type = kIOMediumEthernetAuto | kIOMediumOptionFullDuplex;
    IONetworkMedium *m = IONetworkMedium::medium(type, 80000000000ULL, 0, 0);
    if (!m || !IONetworkMedium::addMedium(dict, m)) {
        OSSafeReleaseNULL(m);
        dict->release();
        return false;
    }
    bool ok = publishMediumDictionary(dict);
    if (ok) {
        fActiveMedium = m;
        fActiveMedium->retain();
        // Publish the selected medium so IOSelectedMedium is also valid.
        setSelectedMedium(fActiveMedium);
    }
    m->release();
    dict->release();
    return ok;
}

void TBNetController::setLinkUp(bool up) {
    if (fLinkUp == up) {
        return;
    }
    fLinkUp = up;
    if (up) {
        IOLog("TBNetController: link up\n");
        setProperty("TBIP Link", "up");
        // Only report carrier-active after IONetworkInterface::enable() has
        // opened the interface; otherwise BSD/DLIL misses the open-state
        // carrier off->on transition. enable() replays the link state.
        if (fEnabled) {
            if (!fTsoBridgeSynced) {
                fTsoBridgeSynced = true;
                applyTsoMtuAndNotify(fInterface, true);
            }
            setLinkStatus(kIONetworkLinkValid | kIONetworkLinkActive,
                          fActiveMedium, 80000000000ULL);
        } else {
            setLinkStatus(kIONetworkLinkValid, fActiveMedium, 0);
        }
        // v0.9.59: on the driver instance's FIRST link-up, setLinkUp(false)
        // from xdomainOnConnect() was a no-op (fLinkUp was already false), so
        // BSD/ifnet never received a real link-down event before the first
        // link-active. Three-way timing captures (first_timing /
        // first_intervals / replug_intervals) proved that the entire ~1s
        // delay is BEFORE outputPacket() (tx_queue_ms == ping interval),
        // while driver + hardware + RX delivery is ~1ms; a replug (which
        // emits a real, multi-second link-down) makes it <1ms immediately.
        // v0.9.56 failed because it called setLinkStatus(down) and
        // setLinkStatus(up) back-to-back with no time window. Arm a delayed
        // state machine that emits a genuine link-down, holds it for ~600ms,
        // then restores link-active. This does NOT touch RX/TX packet copy,
        // reassembly, TSO, or the ring lifecycle.
        if (!fFirstLinkKickDone && !fFirstLinkKickStage) {
            fFirstLinkKickStage = 1;
            fFirstLinkKickTicks = 0;
            setProperty("Stage7_FirstLinkKick", "armed");
        }
    } else {
        IOLog("TBNetController: link down\n");
        setProperty("TBIP Link", "down");
        // Match AppleThunderboltIPPort: keep kIONetworkLinkValid set (status=1)
        // and retain the active medium so configd sees an explicit link-down
        // event and clears LinkQuality instead of staying "connected".
        setLinkStatus(kIONetworkLinkValid, fActiveMedium, 0);
        // A genuine link-down (disconnect/replug) supersedes the one-time
        // kick; do not emit a synthetic down/up on top of a real teardown.
        fFirstLinkKickStage = 0;
        fFirstLinkKickTicks = 0;
    }
}

void TBNetController::kickFirstLinkDownUp() {
    if (!fFirstLinkKickStage || !fStarted || !fEnabled || !fInterface ||
        !fActiveMedium || !fLinkUp) {
        return;
    }
    // Driven by xdomainTimerFired() every 300ms. When enX is a member of
    // macOS Thunderbolt Bridge (bridge0), allow 4 ticks (~1.2s) for bridge0
    // initial link/IP bring-up to settle, then hold link-down for 5 ticks
    // (~1.5s) so bridge0 + IPConfiguration unambiguously process a full
    // active -> inactive -> active cycle before restoring link-active.
    const uint8_t neededTicks = (fFirstLinkKickStage == 1) ? 4U : 5U;
    if (++fFirstLinkKickTicks < neededTicks) {
        return;
    }
    fFirstLinkKickTicks = 0;
    if (fFirstLinkKickStage == 1) {
        setLinkStatus(kIONetworkLinkValid, fActiveMedium, 0);
        setProperty("Stage7_FirstLinkKick", "down");
        fFirstLinkKickStage = 2;
        IOLog("TBNetController: first link-down kick (down)\n");
    } else if (fFirstLinkKickStage == 2) {
        applyTsoMtuAndNotify(fInterface, true);
        setLinkStatus(kIONetworkLinkValid | kIONetworkLinkActive,
                      fActiveMedium, 80000000000ULL);
        setProperty("Stage7_FirstLinkKick", "down_up_done");
        fFirstLinkKickStage = 0;
        fFirstLinkKickDone = true;
        IOLog("TBNetController: first link-down kick done\n");
    }
}

void TBNetController::deliverRx(const uint8_t *data, uint32_t len) {
    // Linux tbnet max frame: TBNET_MAX_MTU (65536).
    // Cold-boot guard: on a cold boot with the cable already attached the
    // XDomain/TBIP handshake can finish before IOEthernetController::start()
    // and attachInterface() have completed. Feeding RX frames into the network
    // stack in that window makes allocatePacket()/mbuf_allocpacket() touch
    // partly initialized interface/mbuf state (panic in _m_mclfree ->
    // _IOLockLock with CR2=0x180 at uptime ~2.1s). Require the controller to
    // be fully started, its interface attached, and the link up first.
    if (!fStarted || !fEnabled || !fOwner || !fLinkUp || !fInterface || !data ||
        len == 0 || len > 65536) {
        return;
    }
    // Cold-boot mbuf cache warmup: on a fast cold-boot XDomain handshake the
    // kernel's per-CPU mbuf/cluster cache used by mbuf_allocpacket() for small
    // (89..312 byte) packets can still be NULL shortly after enable(), causing
    // _m_mclfree() -> _lck_mtx_lock(0x180) to fault. Skip RX delivery during
    // that brief window; ARP/DHCP/TCP retransmits recover the early frames.
    uint64_t now = 0;
    clock_get_uptime(&now);
    if (now < fEnabledUptime + 2000000000ULL) {
        return;
    }
    mbuf_t m = allocatePacket(len);
    if (!m) {
        return;
    }
    // Validate the writable capacity of the allocated mbuf (or mbuf chain)
    // before touching any data. allocatePacket() returns a single MCLBYTES
    // (2048) cluster for len <= 2048 and a preset-capacity chain for larger
    // frames; if that ever differs during early boot, writing past the last
    // segment corrupts the mcache.bigcl slab freelist and later panics in
    // m_mclfree() with "slab_nextptr_panic: modified after free".
    uint32_t chainCap = 0;
    for (mbuf_t cur = m; cur; cur = mbuf_next(cur)) {
        size_t cap = mbuf_len(cur);
        if (cap > 65536U - chainCap) {
            chainCap = 65536U;
            break;
        }
        chainCap += static_cast<uint32_t>(cap);
    }
    if (chainCap < len) {
        freePacket(m);
        return;
    }
    // Fast path: for len <= MCLBYTES (2048) allocatePacket() returns a single
    // mbuf. Keep this byte-for-byte identical to the verified v0.9.28 RX path
    // so small packets (ping/ARP/ICMP) never touch the chain logic.
    if (len <= 2048U) {
        void *dst = mbuf_data(m);
        if (!dst) {
            freePacket(m);
            return;
        }
        memcpy(dst, data, len);
    } else {
        // For TSO jumbo frames (up to 65536) allocatePacket() returns an mbuf
        // chain with each segment's mbuf_len() preset to its capacity. Writing
        // len bytes through mbuf_data(m) alone overflows the first cluster,
        // corrupts the mcache.bigcl slab freelist, and later panics in
        // m_mclfree() with "slab_nextptr_panic: modified after free".
        uint32_t copied = 0;
        for (mbuf_t cur = m; cur && copied < len; cur = mbuf_next(cur)) {
            size_t cap = mbuf_len(cur);
            void *dst = mbuf_data(cur);
            if (!dst || cap == 0) {
                freePacket(m);
                return;
            }
            if (copied + cap > len) {
                cap = len - copied;
                mbuf_setlen(cur, cap);
            }
            memcpy(dst, data + copied, cap);
            copied += static_cast<uint32_t>(cap);
        }
        if (copied != len) {
            freePacket(m);
            return;
        }
    }
    fRxPackets++;
    fLastRxLen = len;
    fLastRxEtherType = (len >= 14U)
        ? ((static_cast<uint32_t>(data[12]) << 8) | data[13]) : 0;
    fLastRxMbufLen = static_cast<uint32_t>(mbuf_len(m));
    fLastRxPkthdrLen = static_cast<uint32_t>(mbuf_pkthdr_len(m));
    if (len > fRxMaxLen) {
        fRxMaxLen = len;
    }
    // Every ThunderboltIP DMA frame is hardware CRC-32C protected by NHI
    // (Linux tbnet sets CHECKSUM_UNNECESSARY). Report IPv4/TCP checksum
    // validity matching getChecksumSupport() so macOS/bridge0 skips redundant
    // software RX checksum verification.
    if (len >= 34U && data[12] == 0x08 && data[13] == 0x00 && (data[14] >> 4) == 4) {
        UInt32 validMask = kChecksumIP;
        uint16_t fragOff = static_cast<uint16_t>(((data[14 + 6] & 0x1f) << 8) | data[14 + 7]);
        if (data[14 + 9] == 6 && fragOff == 0) {
            validMask |= kChecksumTCP;
        }
        setChecksumResult(m, kChecksumFamilyTCPIP, validMask, validMask);
    }
    // Third argument (options) MUST be 0: kInputOptionQueuePacket (1) parks
    // every RX packet in IONetworkInterface's input queue.
    fInSubmitRet = fInterface->inputPacket(m, len, 0);
    fInFlushTotal += fInterface->flushInputQueue();
}

void TBNetController::publishStats() {
    if (!fOwner) {
        return;
    }
    uint64_t now = 0;
    clock_get_uptime(&now);
    // Throttle: at most once per 20 ms, or on >2000 packets since last flush.
    if (fLastStatsPublishNs && (now - fLastStatsPublishNs) < 20000000ULL &&
        (fRxPackets - fLastStatsRxPackets) < 2000U &&
        (fTxPackets - fLastStatsTxPackets) < 2000U) {
        return;
    }
    fLastStatsPublishNs = now;
    fLastStatsRxPackets = fRxPackets;
    fLastStatsTxPackets = fTxPackets;
    fOwner->setProperty("Stage7_InPktCount", (uint64_t)fRxPackets, 32);
    fOwner->setProperty("Stage7_InMaxLen", (uint64_t)fRxMaxLen, 32);
    fOwner->setProperty("Stage7_InSubmitRet", (uint64_t)fInSubmitRet, 32);
    fOwner->setProperty("Stage7_InFlushCount", (uint64_t)fInFlushTotal, 32);
    fOwner->setProperty("Stage7_OutPktCount", (uint64_t)fTxPackets, 32);
    fOwner->setProperty("Stage7_OutStallCount", (uint64_t)fTxStalls, 32);
    fOwner->setProperty("Stage7_OutDropCount", (uint64_t)fTxDrops, 32);
    fOwner->setProperty("Stage7_TsoPktCount", (uint64_t)fTsoPackets, 32);
    fOwner->setProperty("Stage7_TsoMaxLen", (uint64_t)fTsoMaxLen, 32);
    fOwner->setProperty("Stage7_TsoDropCount", (uint64_t)fTsoDrops, 32);
    fOwner->setProperty("Stage7_LastRxLen", (uint64_t)fLastRxLen, 32);
    fOwner->setProperty("Stage7_LastRxType", (uint64_t)fLastRxEtherType, 32);
    fOwner->setProperty("Stage7_LastRxMbuf", (uint64_t)fLastRxMbufLen, 32);
    fOwner->setProperty("Stage7_LastRxPkthdr", (uint64_t)fLastRxPkthdrLen, 32);
}

void TBNetController::wakeQueue() {
    IOOutputQueue *q = getOutputQueue();
    if (q) {
        q->service(0);
    }
}

UInt32 TBNetController::outputPacket(mbuf_t m, void *param) {
    (void)param;
    if (!m) {
        return kIOReturnOutputSuccess;
    }
    mbuf_tso_request_flags_t tsoReq = 0;
    uint32_t tsoMss = 0;
    if (mbuf_get_tso_requested(m, &tsoReq, &tsoMss) != 0) {
        tsoReq = 0;
    }
    mbuf_csum_request_flags_t csumReq = 0;
    uint32_t csumVal = 0;
    if (mbuf_get_csum_requested(m, &csumReq, &csumVal) != 0) {
        csumReq = 0;
    }
    uint32_t totalLen = 0;
    for (mbuf_t cur = m; cur != nullptr; cur = mbuf_next(cur)) {
        size_t l = mbuf_len(cur);
        if (l) totalLen += static_cast<uint32_t>(l);
    }
    if (!fOwner || !fLinkUp || totalLen < 14 || totalLen > 65522) {
        freePacket(m);
        return kIOReturnOutputSuccess;
    }
    bool tsoOk = false;
    int ret = fOwner->tbipTransmitMbuf(m, totalLen, tsoReq, csumReq, &tsoOk);
    if (tsoReq != 0) {
        if (tsoOk) {
            fTsoPackets++;
            if (totalLen > fTsoMaxLen) {
                fTsoMaxLen = totalLen;
            }
        } else {
            fTsoDrops++;
            char tdiag[96];
            snprintf(tdiag, sizeof(tdiag), "req=0x%x len=%u",
                     static_cast<unsigned>(tsoReq), totalLen);
            fOwner->setProperty("Stage7_TsoLastFail", tdiag);
        }
    }
    if (ret == -1) {
        // Linux netif_stop_queue() + NETDEV_TX_BUSY -> keep mbuf for retry
        fTxStalls++;
        if (getOutputQueue()) {
            return kIOReturnOutputStall;
        }
        freePacket(m);
        return kIOReturnOutputSuccess;
    }
    if (ret == 0) {
        fTxPackets++;
    } else {
        fTxDrops++;
    }
    freePacket(m);
    return kIOReturnOutputSuccess;
}

IOReturn TBNetController::getHardwareAddress(IOEthernetAddress *addrP) {
    if (!addrP) {
        return kIOReturnBadArgument;
    }
    *addrP = fMac;
    return kIOReturnSuccess;
}

IOReturn TBNetController::getMaxPacketSize(UInt32 *maxSize) const {
    if (!maxSize) {
        return kIOReturnBadArgument;
    }
    *maxSize = 65536;
    return kIOReturnSuccess;
}

IOReturn TBNetController::setMulticastMode(bool active) {
    (void)active;
    return kIOReturnSuccess;
}

IOReturn TBNetController::setPromiscuousMode(bool active) {
    (void)active;
    return kIOReturnSuccess;
}

IOReturn TBNetController::setMulticastList(IOEthernetAddress *addrs, UInt32 count) {
    (void)addrs;
    (void)count;
    return kIOReturnSuccess;
}

UInt32 TBNetController::getFeatures() const {
    // Do not wait for the IOBSD resource during start().
    // Advertise IPv4 TSO + MultiPages (matching bridge0's MULTIPAGES) so the
    // stack hands us 64 KB jumbo TCP segments directly through bridge0.
    return kIONetworkFeatureNoBSDWait | kIONetworkFeatureTSOIPv4 | kIONetworkFeatureMultiPages;
}

IOReturn TBNetController::getChecksumSupport(UInt32 *checksumMask,
                                             UInt32 checksumFamily,
                                             bool isOutput) {
    (void)isOutput;
    if (!checksumMask) {
        return kIOReturnBadArgument;
    }
    if (checksumFamily == kChecksumFamilyTCPIP) {
        // Advertise IPv4 + TCP checksum offload so if_bridge's tso_hwassist()
        // and bridge_finalize_cksum() pass TSO/TCP frames straight through
        // without double-checksumming in software inside bridge_output().
        *checksumMask = kChecksumIP | kChecksumTCP;
        return kIOReturnSuccess;
    }
    *checksumMask = 0;
    return kIOReturnUnsupported;
}
