#include "TBNetwork.hpp"
#include "OpenUSB4.hpp"
#include <IOKit/IOLib.h>
#include <IOKit/network/IOOutputQueue.h>
#include <kern/clock.h>

#define super IOEthernetController
OSDefineMetaClassAndStructors(TBNetController, IOEthernetController)

bool TBNetController::init(OSDictionary *dictionary) {
    if (!super::init(dictionary)) {
        return false;
    }
    fOwner = nullptr;
    fInterface = nullptr;
    fActiveMedium = nullptr;
    bzero(&fMac, sizeof(fMac));
    fLinkUp = false;
    fStarted = false;
    fEnabled = false;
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
    fLastRxDeliverNs = 0;
    fLastRxSubmitDoneNs = 0;
    fLastRxFlushDoneNs = 0;
    fLastTxCallNs = 0;
    fLastTxOkNs = 0;
    fLastTxEarlyDropNs = 0;
    fLastPubTxCallNs = 0;
    fLastPubTxOkNs = 0;
    fLastPubRxDeliverNs = 0;
    fLastPubRxSubmitDoneNs = 0;
    fLastPubRxFlushDoneNs = 0;
    fLastPubTxEarlyDropNs = 0;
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
    // Present only as a built-in system Ethernet interface.
    //
    // configd's Thunderbolt classification uses
    // IOObjectConformsTo(controller, "AppleThunderboltIPPort"), which checks
    // the kernel OSMetaClass hierarchy and ignores IORegistry properties.
    // Forging IOModel/IOVendor/IORevision/IOLocation therefore cannot make
    // configd auto-create bridge0, and is avoided.
    //
    // Never hand-build IOMediumDictionary / IOSelectedMedium / IOActiveMedium
    // properties: IONetworkController owns them and every dictionary value must
    // be an IONetworkMedium object. A plain OSDictionary makes
    // IONetworkInterface::syncSIOCGIFMEDIA() -> OSDictionary::free() jump
    // through a NULL function pointer (RIP=0) on SIOCGIFMEDIA.
    // Conversely, leaving the medium dictionary unpublished leaves
    // IOActiveMedium="" and ifconfig "media: <unknown type>", which makes the
    // bridge report "media inactive" and never starts DHCP even when
    // IOLinkStatus == 3. Publish the media through the official API below.
    setProperty("IOBuiltin", kOSBooleanTrue);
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

IOReturn TBNetController::enable(IONetworkInterface *interface) {
    (void)interface;
    // IONetworkInterface::enable() is the authoritative "network stack ready"
    // signal: it runs after the interface is registered and the kernel's
    // mbuf/cluster caches are initialized. Do not allocate RX mbufs before
    // this point (cold-boot panic in mbuf_allocpacket -> _m_mclfree).
    fEnabled = true;
    clock_get_uptime(&fEnabledUptime);
    setProperty("Stage7_NetEnabled", "yes");
    setProperty("Stage7_NetEnabledUptime", fEnabledUptime, 64);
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
    // Driven by xdomainTimerFired() every 300ms. Wait 2 ticks (~600ms) after
    // the first link-up so bridge/IP/ARP setup has settled, then hold the
    // link-down for 2 ticks (~600ms) before restoring link-active.
    if (++fFirstLinkKickTicks < 2) {
        return;
    }
    fFirstLinkKickTicks = 0;
    if (fFirstLinkKickStage == 1) {
        setLinkStatus(kIONetworkLinkValid, fActiveMedium, 0);
        setProperty("Stage7_FirstLinkKick", "down");
        fFirstLinkKickStage = 2;
        IOLog("TBNetController: first link-down kick (down)\n");
    } else if (fFirstLinkKickStage == 2) {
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
    clock_get_uptime(&fLastRxDeliverNs);
    // Third argument (options) MUST be 0: kInputOptionQueuePacket (1) parks
    // every RX packet in IONetworkInterface's input queue. Keep the explicit
    // flushInputQueue() that the verified <1ms v0.9.28 build used; with
    // options = 0 it returns 0 when the queue is empty, but ensures any
    // queued packet is handed off immediately on every poll.
    fInSubmitRet = fInterface->inputPacket(m, len, 0);
    // v0.9.57 timing probes: bracket inputPacket() and flushInputQueue()
    // separately so capture can tell whether the ~1s delay happens before
    // outputPacket(), inside the DMA/RX path, or after RX submission.
    clock_get_uptime(&fLastRxSubmitDoneNs);
    fInFlushTotal += fInterface->flushInputQueue();
    clock_get_uptime(&fLastRxFlushDoneNs);
}

void TBNetController::publishStats() {
    if (!fOwner) {
        return;
    }
    // v0.9.57 timing probes must not be delayed by the 20 ms stats throttle:
    // publish each monotonic timestamp on its first change after the last
    // published value, so userspace mach_absolute_time() can align to the
    // exact driver TX/RX points on every single ping.
    if (fLastTxCallNs && fLastTxCallNs != fLastPubTxCallNs) {
        fOwner->setProperty("Stage7_OutCallNs", fLastTxCallNs, 64);
        fLastPubTxCallNs = fLastTxCallNs;
    }
    if (fLastTxOkNs && fLastTxOkNs != fLastPubTxOkNs) {
        fOwner->setProperty("Stage7_OutOkNs", fLastTxOkNs, 64);
        fLastPubTxOkNs = fLastTxOkNs;
    }
    if (fLastRxDeliverNs && fLastRxDeliverNs != fLastPubRxDeliverNs) {
        fOwner->setProperty("Stage7_InDeliverNs", fLastRxDeliverNs, 64);
        fLastPubRxDeliverNs = fLastRxDeliverNs;
    }
    if (fLastRxSubmitDoneNs && fLastRxSubmitDoneNs != fLastPubRxSubmitDoneNs) {
        fOwner->setProperty("Stage7_InSubmitDoneNs", fLastRxSubmitDoneNs, 64);
        fLastPubRxSubmitDoneNs = fLastRxSubmitDoneNs;
    }
    if (fLastRxFlushDoneNs && fLastRxFlushDoneNs != fLastPubRxFlushDoneNs) {
        fOwner->setProperty("Stage7_InFlushDoneNs", fLastRxFlushDoneNs, 64);
        fLastPubRxFlushDoneNs = fLastRxFlushDoneNs;
    }
    if (fLastTxEarlyDropNs && fLastTxEarlyDropNs != fLastPubTxEarlyDropNs) {
        fOwner->setProperty("Stage7_OutEarlyDropNs", fLastTxEarlyDropNs, 64);
        fLastPubTxEarlyDropNs = fLastTxEarlyDropNs;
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
    clock_get_uptime(&fLastTxCallNs);
    mbuf_tso_request_flags_t tsoReq = 0;
    uint32_t tsoMss = 0;
    if (mbuf_get_tso_requested(m, &tsoReq, &tsoMss) != 0) {
        tsoReq = 0;
    }
    uint32_t totalLen = 0;
    for (mbuf_t cur = m; cur != nullptr; cur = mbuf_next(cur)) {
        size_t l = mbuf_len(cur);
        if (l) totalLen += static_cast<uint32_t>(l);
    }
    if (!fOwner || !fLinkUp || totalLen < 14 || totalLen > 65522) {
        // v0.9.57 diagnostic: record early drops (e.g. link down) so timing
        // capture can distinguish "never queued" from "stuck in output queue".
        clock_get_uptime(&fLastTxEarlyDropNs);
        freePacket(m);
        return kIOReturnOutputSuccess;
    }
    bool tsoOk = false;
    int ret = fOwner->tbipTransmitMbuf(m, totalLen, tsoReq, &tsoOk);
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
            // v0.9.57: no RX poll will follow if this packet is stalled;
            // publish the TX entry timestamp so capture can see the stall.
            publishStats();
            return kIOReturnOutputStall;
        }
        freePacket(m);
        return kIOReturnOutputSuccess;
    }
    if (ret == 0) {
        fTxPackets++;
        clock_get_uptime(&fLastTxOkNs);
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
    // Advertise IPv4 TSO so the stack hands us jumbo TCP segments; we update
    // the IPv4 length/checksum and finalize the TCP checksum over the whole
    // segment, then encapsulate it unsegmented in a TBIP frame group (Linux
    // tbnet TSO behavior). v0.9.39 fixed the RX/NAPI Linux-parity bugs that
    // accompanied the original TSO patch; re-test TSO here.
    return kIONetworkFeatureNoBSDWait | kIONetworkFeatureTSOIPv4;
}
