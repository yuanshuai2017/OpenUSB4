#ifndef TBNETWORK_HPP
#define TBNETWORK_HPP

#include <IOKit/network/IOEthernetController.h>
#include <IOKit/network/IOEthernetInterface.h>
#include <IOKit/network/IONetworkMedium.h>
#include <IOKit/IOLib.h>
#include <sys/kpi_mbuf.h>

class OpenUSB4;

// Lightweight abstract shim matching macOS configd's
// IOObjectConformsTo(controller, "AppleThunderboltIPPort") check so the
// virtual ThunderboltIP interface is classified as a native Thunderbolt port
// ("Thunderbolt 1" / "雷雳 1") and automatically grouped into the native
// macOS Thunderbolt Bridge (bridge0).
class AppleThunderboltIPPort : public IOEthernetController {
    OSDeclareAbstractStructors(AppleThunderboltIPPort)
};

// Minimal virtual Ethernet controller presenting the ThunderboltIP (Apple
// Thunderbolt networking) link as a native macOS Thunderbolt network port.
class TBNetController : public AppleThunderboltIPPort {
    OSDeclareDefaultStructors(TBNetController)

public:
    bool init(OSDictionary *dictionary = nullptr) override;
    void free() override;
    bool start(IOService *provider) override;
    void stop(IOService *provider) override;
    bool configureInterface(IONetworkInterface *interface) override;

    IOReturn enable(IONetworkInterface *interface) override;
    IOReturn disable(IONetworkInterface *interface) override;

    UInt32 outputPacket(mbuf_t m, void *param) override;

    IOReturn getHardwareAddress(IOEthernetAddress *addrP) override;
    IOReturn getMaxPacketSize(UInt32 *maxSize) const override;
    IOReturn setMulticastMode(bool active) override;
    IOReturn setPromiscuousMode(bool active) override;
    IOReturn setMulticastList(IOEthernetAddress *addrs, UInt32 count) override;
    UInt32 getFeatures() const override;
    IOReturn getChecksumSupport(UInt32 *checksumMask,
                                UInt32 checksumFamily,
                                bool isOutput) override;

    void setMacAddress(const uint8_t mac[6]);
    void setLocation(const char *loc);
    void deliverRx(const uint8_t *data, uint32_t len);
    void publishStats();
    void setLinkUp(bool up);
    // v0.9.59: one-time sustained link-down window after the FIRST link-up.
    // See TBNetwork.cpp::kickFirstLinkDownUp().
    void kickFirstLinkDownUp();
    void wakeQueue();
    bool isLinkUp() const { return fLinkUp; }
    // fEnabled is set by IONetworkInterface::enable() -> TBNetController::enable().
    // Only after enable() has run is the kernel's mbuf/cluster cache and the
    // interface input queue fully initialized; allocating mbufs earlier on a
    // cold boot faults inside mbuf_allocpacket()/_m_mclfree().
    bool isReady() const { return fStarted && fInterface != nullptr && fEnabled; }
    bool isEnabled() const { return fEnabled; }

private:
    bool publishMedia();
    void applyTsoMtuAndNotify(IONetworkInterface *interface, bool forceBridgeRefresh);

    OpenUSB4 *fOwner;
    IONetworkInterface *fInterface;
    const IONetworkMedium *fActiveMedium;
    IOEthernetAddress fMac;
    char fLocation[16];
    bool fLinkUp;
    bool fStarted;
    bool fEnabled;
    bool fTsoBridgeSynced;
    // v0.9.59 first link-up sustained link-down kick state machine:
    // 0 = idle/done, 1 = armed (waiting before link-down), 2 = link-down
    // (waiting before link-active). fFirstLinkKickDone makes it run once per
    // driver instance; replugs already have a real link-down transition.
    bool fFirstLinkKickDone;
    uint8_t fFirstLinkKickStage;
    uint8_t fFirstLinkKickTicks;
    uint64_t fEnabledUptime;
    uint32_t fTxPackets;
    uint32_t fRxPackets;
    uint32_t fTxStalls;
    uint32_t fTxDrops;
    uint32_t fRxMaxLen;
    uint32_t fInSubmitRet;
    uint32_t fInFlushTotal;
    uint32_t fTsoPackets;
    uint32_t fTsoMaxLen;
    uint32_t fTsoDrops;
    uint32_t fLastRxLen;
    uint32_t fLastRxEtherType;
    uint32_t fLastRxMbufLen;
    uint32_t fLastRxPkthdrLen;
    uint64_t fLastStatsPublishNs;
    uint32_t fLastStatsRxPackets;
    uint32_t fLastStatsTxPackets;
};

#endif // TBNETWORK_HPP
