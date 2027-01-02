// BridgePrep.hpp - Pre-IOPCIConfigurator DeviceTree preparation for discrete
// Intel Maple Ridge (JHL8540 8086:1136 / JHL8340 8086:1133) and Titan Ridge
// 4C (JHL7540 8086:15ea) / 2C (8086:15e7) controllers.
//
// Runs in IOACPIPlatformDevice (PNP0A08/PNP0A03) probe() with IOProbeScore
// 10000 (before AppleACPIPCI at 5000) and always returns nullptr so
// AppleACPIPCI owns the host bridge normally. When a discrete Thunderbolt
// Upstream Switch Port is detected on a slot that does not already carry
// "PCI-Thunderbolt" or an OEM BIOS ACPI switch subtree in IODeviceTree
// (gIODTPlane), injects "PCI-Thunderbolt" on UPSB and "PCIHotplugCapable" = 0
// on the internal xHCI DSB so macOS IOPCIConfigurator enables native PCIe
// hot-plug and Bus/MMIO reservation without requiring a board-specific ACPI SSDT.

#ifndef OPENUSB4_BRIDGE_PREP_HPP
#define OPENUSB4_BRIDGE_PREP_HPP

#include <IOKit/IOService.h>

class OpenUSB4BridgePrep : public IOService {
    OSDeclareDefaultStructors(OpenUSB4BridgePrep)

public:
    IOService *probe(IOService *provider, SInt32 *score) override;
};

#endif // OPENUSB4_BRIDGE_PREP_HPP
