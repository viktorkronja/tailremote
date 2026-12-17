#include <winsock2.h>
#include <ws2tcpip.h>
#include "LanDiscovery.h"
#include "DirectNetwork.h"
#include "Json.h"
#include "SettingsStore.h"
#include "WakeOnLAN.h"
#include <windows.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <mutex>
#include <optional>

namespace tv::lan {
namespace {
using Clock = std::chrono::steady_clock;

constexpr size_t kMaxEntries = 16;
constexpr uint8_t kMinPrefix = 20;
constexpr size_t kBatch = 256;
constexpr int kConnectTimeoutMs = 700;
constexpr DWORD kReadTimeoutMs = 1200;
constexpr auto kCacheFor = std::chrono::seconds(30);

struct Target {
    uint32_t ip = 0;
    uint16_t port = 0;
};

bool parsePort(std::string_view text, uint16_t& out) {
    if (text.empty() || text.size() > 5) return false;
    uint32_t v = 0;
    for (char c : text) {
        if (c < '0' || c > '9') return false;
        v = v * 10 + uint32_t(c - '0');
    }
    if (v < 1 || v > 65535) return false;
    out = uint16_t(v);
    return true;
}

uint32_t maskFor(uint8_t prefix) {
    return prefix == 0 ? 0 : 0xFFFFFFFFu << (32 - prefix);
}

// Sends GET /api/device over an already-connected socket and returns the parsed body.
JsonDoc fetchDevice(SOCKET s, const std::string& hostHeader) {
    u_long blocking = 0;
    ioctlsocket(s, FIONBIO, &blocking);
    DWORD timeout = kReadTimeoutMs;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeout), sizeof(timeout));
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&timeout), sizeof(timeout));
    const std::string req = "GET /api/device HTTP/1.1\r\nHost: " + hostHeader +
                            "\r\nAccept: application/json\r\nConnection: close\r\n\r\n";
    if (send(s, req.data(), int(req.size()), 0) != int(req.size())) return {};
    std::string resp;
    char buf[4096];
    for (;;) {
        int n = recv(s, buf, sizeof(buf), 0);
        if (n <= 0) break;
        resp.append(buf, size_t(n));
        if (resp.size() > 32768) return {};
        auto headerEnd = resp.find("\r\n\r\n");
        if (headerEnd == std::string::npos) continue;
        auto lenPos = resp.find("Content-Length:");
        if (lenPos == std::string::npos || lenPos > headerEnd) lenPos = resp.find("content-length:");
        if (lenPos != std::string::npos && lenPos < headerEnd) {
            size_t len = size_t(std::strtoul(resp.c_str() + lenPos + 15, nullptr, 10));
            if (resp.size() >= headerEnd + 4 + len) break;
        }
    }
    if (resp.size() < 12 || resp.compare(0, 7, "HTTP/1.") != 0 || resp.compare(9, 3, "200") != 0) return {};
    auto headerEnd = resp.find("\r\n\r\n");
    if (headerEnd == std::string::npos) return {};
    return JsonDoc::parse(std::string_view(resp).substr(headerEnd + 4));
}

std::vector<TailnetPeer> probe(const std::vector<Target>& targets) {
    std::vector<TailnetPeer> found;
    for (size_t start = 0; start < targets.size(); start += kBatch) {
        const size_t end = std::min(targets.size(), start + kBatch);
        std::vector<SOCKET> socks;
        std::vector<WSAPOLLFD> fds;
        std::vector<size_t> owner;
        const auto began = Clock::now();
        for (size_t i = start; i < end; ++i) {
            SOCKET s = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
            if (s == INVALID_SOCKET) continue;
            u_long nonBlocking = 1;
            ioctlsocket(s, FIONBIO, &nonBlocking);
            sockaddr_in addr{};
            addr.sin_family = AF_INET;
            addr.sin_port = htons(targets[i].port);
            addr.sin_addr.s_addr = htonl(targets[i].ip);
            if (::connect(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == SOCKET_ERROR &&
                WSAGetLastError() != WSAEWOULDBLOCK) {
                closesocket(s);
                continue;
            }
            socks.push_back(s);
            owner.push_back(i);
        }
        std::vector<int> connectMs(socks.size(), -1);
        std::vector<size_t> pending(socks.size());
        for (size_t k = 0; k < pending.size(); ++k) pending[k] = k;
        while (!pending.empty()) {
            const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - began).count();
            if (elapsed >= kConnectTimeoutMs) break;
            fds.clear();
            for (size_t k : pending) fds.push_back(WSAPOLLFD{socks[k], POLLWRNORM, 0});
            if (WSAPoll(fds.data(), ULONG(fds.size()), int(kConnectTimeoutMs - elapsed)) <= 0) break;
            const int now = int(std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - began).count());
            std::vector<size_t> still;
            for (size_t j = 0; j < fds.size(); ++j) {
                const size_t k = pending[j];
                if (!fds[j].revents) {
                    still.push_back(k);
                    continue;
                }
                int soErr = 0, len = sizeof(soErr);
                getsockopt(socks[k], SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&soErr), &len);
                if ((fds[j].revents & POLLWRNORM) && soErr == 0) connectMs[k] = std::max(1, now);
            }
            pending = std::move(still);
        }
        for (size_t k = 0; k < socks.size(); ++k) {
            if (connectMs[k] >= 0) {
                const auto& t = targets[owner[k]];
                const std::string ip = wol::formatIPv4(t.ip);
                const std::string authority = ip + ":" + std::to_string(t.port);
                auto doc = fetchDevice(socks[k], authority);
                if (doc.isObject() && doc.root().str("service") == "tailremote") {
                    TailnetPeer peer;
                    peer.id = "lan:" + authority;
                    peer.dns = ip;
                    peer.name = doc.root().str("name", ip);
                    peer.url = "http://" + authority + "/";
                    peer.deviceType = doc.root().str("deviceType", "laptop") == "desktop" ? "desktop" : "laptop";
                    peer.viewing = doc.root().boolean("viewing", false);
                    peer.available = true;
                    peer.online = true;
                    peer.latencyMs = connectMs[k];
                    peer.networkPath = "lan";
                    found.push_back(std::move(peer));
                }
            }
            closesocket(socks[k]);
        }
    }
    return found;
}

std::mutex gMutex;
std::vector<TailnetPeer> gCached;
std::string gCachedKey;
std::optional<Clock::time_point> gCachedAt;
} // namespace

bool parseSubnets(std::string_view text, std::vector<SubnetSpec>& out, std::string* err) {
    out.clear();
    auto fail = [&](std::string msg) {
        if (err) *err = std::move(msg);
        out.clear();
        return false;
    };
    size_t pos = 0;
    while (pos < text.size()) {
        size_t next = text.find_first_of(",; \t\r\n", pos);
        if (next == std::string_view::npos) next = text.size();
        std::string_view token = text.substr(pos, next - pos);
        pos = next + 1;
        if (token.empty()) continue;
        const std::string shown(token);
        SubnetSpec spec;
        if (auto colon = token.find(':'); colon != std::string_view::npos) {
            if (!parsePort(token.substr(colon + 1), spec.port)) return fail("Invalid port in \"" + shown + "\".");
            token = token.substr(0, colon);
        }
        spec.prefix = 32;
        if (auto slash = token.find('/'); slash != std::string_view::npos) {
            uint16_t prefix = 0;
            auto digits = token.substr(slash + 1);
            if (!parsePort(digits, prefix) || prefix > 32) return fail("Invalid prefix in \"" + shown + "\".");
            spec.prefix = uint8_t(prefix);
            token = token.substr(0, slash);
        }
        uint32_t ip = 0;
        if (!wol::parseIPv4(token, ip)) return fail("\"" + shown + "\" is not an IPv4 address or subnet.");
        if (spec.prefix < kMinPrefix) return fail("\"" + shown + "\" is too large. Use /20 or smaller (e.g. /24).");
        spec.network = ip & maskFor(spec.prefix);
        if (std::find(out.begin(), out.end(), spec) == out.end()) out.push_back(spec);
        if (out.size() > kMaxEntries) return fail("Add at most 16 subnets.");
    }
    return true;
}

std::string formatSubnet(const SubnetSpec& spec) {
    std::string s = wol::formatIPv4(spec.network);
    if (spec.prefix != 32) s += "/" + std::to_string(spec.prefix);
    if (spec.port) s += ":" + std::to_string(spec.port);
    return s;
}

std::vector<std::string> savedSubnets() {
    std::vector<std::string> out;
    auto doc = settings::read();
    doc["lanSubnets"].forEachArray([&](JsonVal v) {
        if (v.isString()) out.push_back(v.str());
    });
    return out;
}

bool saveSubnets(std::string_view text, std::string* err) {
    std::vector<SubnetSpec> specs;
    if (!parseSubnets(text, specs, err)) return false;
    const bool ok = settings::update([&](MutJsonVal root) {
        root.erase("lanSubnets");
        if (specs.empty()) return;
        auto arr = root.addArr("lanSubnets");
        for (const auto& spec : specs) arr.push(formatSubnet(spec));
    }, err);
    if (ok) {
        std::lock_guard lock(gMutex);
        gCachedAt.reset();
    }
    return ok;
}

std::vector<TailnetPeer> discover(uint16_t directPort) {
    std::vector<SubnetSpec> specs;
    {
        std::string joined;
        for (const auto& s : savedSubnets()) joined += s + ",";
        if (!parseSubnets(joined, specs) || specs.empty()) return {};
    }
    std::string key;
    for (const auto& s : specs) key += formatSubnet(s) + ",";
    key += std::to_string(directPort);
    {
        std::lock_guard lock(gMutex);
        if (gCachedAt && gCachedKey == key && Clock::now() - *gCachedAt < kCacheFor) return gCached;
    }

    // This PC's own addresses are skipped so it never lists itself.
    std::vector<uint32_t> selfIps;
    for (const auto& lan : wol::activeLanInterfaces()) {
        uint32_t ip = 0;
        if (wol::parseIPv4(lan.ip, ip)) selfIps.push_back(ip);
    }
    for (const auto& iface : listDirectInterfaces()) {
        uint32_t ip = 0;
        if (wol::parseIPv4(iface.address, ip)) selfIps.push_back(ip);
    }

    std::vector<Target> targets;
    for (const auto& spec : specs) {
        std::vector<uint16_t> ports;
        if (spec.port) ports.push_back(spec.port);
        else {
            ports.push_back(DirectConfig::kDefaultPort);
            if (directPort && directPort != DirectConfig::kDefaultPort) ports.push_back(directPort);
        }
        const uint32_t mask = maskFor(spec.prefix);
        uint32_t first = spec.network, last = spec.network | ~mask;
        if (spec.prefix <= 30) {
            ++first;  // skip network and broadcast addresses
            --last;
        }
        for (uint64_t ip = first; ip <= last && targets.size() < kMaxProbeTargets; ++ip) {
            if (std::find(selfIps.begin(), selfIps.end(), uint32_t(ip)) != selfIps.end()) continue;
            for (uint16_t port : ports) {
                if (targets.size() >= kMaxProbeTargets) break;
                targets.push_back({uint32_t(ip), port});
            }
        }
    }
    auto found = probe(targets);
    std::lock_guard lock(gMutex);
    gCached = found;
    gCachedKey = key;
    gCachedAt = Clock::now();
    return found;
}

} // namespace tv::lan
