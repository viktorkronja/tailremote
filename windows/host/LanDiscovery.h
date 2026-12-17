#pragma once
#include "Tailnet.h"
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

// Finds TailRemote PCs on extra subnets (for example LANs reached through a Tailscale subnet
// router or a site-to-site VPN). Broadcasts don't cross those routes, so instead of announcing,
// each PC probes the subnets listed in its LAN / VPN settings for hosts whose Direct Network
// is on, and lists them under My Devices.
namespace tv::lan {

struct SubnetSpec {
    uint32_t network = 0;  // host byte order
    uint8_t prefix = 32;
    uint16_t port = 0;     // 0 = probe the default and this PC's Direct Network ports
    bool operator==(const SubnetSpec&) const = default;
};

inline constexpr size_t kMaxProbeTargets = 4096;

// Parses "192.168.0.0/24, 10.0.5.20, 192.168.2.0/24:7450" (comma, semicolon, space or
// newline separated). Each subnet must be /20 or narrower. Returns false with `err` set.
bool parseSubnets(std::string_view text, std::vector<SubnetSpec>& out, std::string* err = nullptr);
std::string formatSubnet(const SubnetSpec& spec);

// Saved list (settings.json "lanSubnets").
std::vector<std::string> savedSubnets();
bool saveSubnets(std::string_view text, std::string* err = nullptr);

// Probes the saved subnets for TailRemote hosts (results cached for 30 seconds).
std::vector<TailnetPeer> discover(uint16_t directPort);

} // namespace tv::lan
