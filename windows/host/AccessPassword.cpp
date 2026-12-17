#include "AccessPassword.h"
#include "DirectNetwork.h"
#include "SettingsStore.h"
#include "SmallContainers.h"
#include <windows.h>
#include <bcrypt.h>
#include <algorithm>
#include <chrono>
#include <mutex>
#include <optional>
#include <vector>

namespace tv::access {
namespace {
using Clock = std::chrono::steady_clock;

constexpr int kIterations = 120000;
constexpr size_t kSaltBytes = 16;
constexpr size_t kHashBytes = 32;
constexpr ULONGLONG kReloadMs = 3000;
constexpr auto kWindow = std::chrono::seconds(60);
constexpr size_t kPeerAttempts = 5;
constexpr size_t kGlobalAttempts = 30;
constexpr char kCookieContext[] = "tailremote-access-cookie-v1";

struct Stored {
    std::vector<uint8_t> hash, salt;
    int iterations = 0;
    bool always = false;
    bool valid() const { return hash.size() == kHashBytes && !salt.empty() && iterations > 0; }
};

std::mutex gMutex;
Stored gStored;
ULONGLONG gLoadedAt = 0;
bool gLoaded = false;
tv::FlatMap<std::string, std::vector<Clock::time_point>> gFailuresByPeer;
std::vector<Clock::time_point> gFailures;

constexpr ULONGLONG kUnboundTokenMs = 10 * 60 * 1000;
constexpr ULONGLONG kBindGraceMs = 5000;
constexpr size_t kMaxTokens = 64;
struct SessionToken {
    std::string value;
    ULONGLONG issuedAt = 0, boundAt = 0;
};
std::vector<SessionToken> gTokens;

std::string toHex(const std::vector<uint8_t>& bytes) {
    static constexpr char digits[] = "0123456789abcdef";
    std::string out;
    out.reserve(bytes.size() * 2);
    for (uint8_t b : bytes) {
        out.push_back(digits[b >> 4]);
        out.push_back(digits[b & 15]);
    }
    return out;
}

std::vector<uint8_t> fromHex(std::string_view hex) {
    auto nibble = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    if (hex.size() % 2) return {};
    std::vector<uint8_t> out(hex.size() / 2);
    for (size_t i = 0; i < out.size(); ++i) {
        int hi = nibble(hex[2 * i]), lo = nibble(hex[2 * i + 1]);
        if (hi < 0 || lo < 0) return {};
        out[i] = uint8_t(hi << 4 | lo);
    }
    return out;
}

bool derive(std::string_view password, const std::vector<uint8_t>& salt, int iterations,
            std::vector<uint8_t>& out) {
    BCRYPT_ALG_HANDLE alg = nullptr;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, BCRYPT_ALG_HANDLE_HMAC_FLAG) != 0)
        return false;
    out.assign(kHashBytes, 0);
    const bool ok = BCryptDeriveKeyPBKDF2(alg, PUCHAR(password.data()), ULONG(password.size()),
                                          PUCHAR(salt.data()), ULONG(salt.size()), ULONGLONG(iterations),
                                          out.data(), ULONG(out.size()), 0) == 0;
    BCryptCloseAlgorithmProvider(alg, 0);
    return ok;
}

bool hmac(const std::vector<uint8_t>& key, std::string_view data, std::vector<uint8_t>& out) {
    BCRYPT_ALG_HANDLE alg = nullptr;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, BCRYPT_ALG_HANDLE_HMAC_FLAG) != 0)
        return false;
    BCRYPT_HASH_HANDLE h = nullptr;
    out.assign(kHashBytes, 0);
    bool ok = BCryptCreateHash(alg, &h, nullptr, 0, PUCHAR(key.data()), ULONG(key.size()), 0) == 0 &&
              BCryptHashData(h, PUCHAR(data.data()), ULONG(data.size()), 0) == 0 &&
              BCryptFinishHash(h, out.data(), ULONG(out.size()), 0) == 0;
    if (h) BCryptDestroyHash(h);
    BCryptCloseAlgorithmProvider(alg, 0);
    return ok;
}

// Caller holds gMutex.
const Stored& storedLocked() {
    const ULONGLONG now = GetTickCount64();
    if (!gLoaded || now - gLoadedAt >= kReloadMs) {
        auto doc = settings::read();
        Stored next;
        next.hash = fromHex(doc["accessPasswordHash"].str());
        next.salt = fromHex(doc["accessPasswordSalt"].str());
        next.iterations = doc["accessPasswordIterations"].i32(0);
        next.always = doc["accessPasswordAlways"].boolean(false);
        if (!next.valid()) next = Stored{};
        if (next.always != gStored.always || next.hash != gStored.hash) gTokens.clear();
        gStored = std::move(next);
        gLoaded = true;
        gLoadedAt = now;
    }
    return gStored;
}

void pruneLocked(Clock::time_point now) {
    std::erase_if(gFailures, [&](const auto& t) { return now - t >= kWindow; });
    for (auto it = gFailuresByPeer.begin(); it != gFailuresByPeer.end();) {
        std::erase_if(it->second, [&](const auto& t) { return now - t >= kWindow; });
        if (it->second.empty()) it = gFailuresByPeer.erase(it);
        else ++it;
    }
}

int retryAfterLocked(const std::string& peer, Clock::time_point now) {
    pruneLocked(now);
    std::optional<Clock::time_point> oldest;
    if (auto it = gFailuresByPeer.find(peer); it != gFailuresByPeer.end() && it->second.size() >= kPeerAttempts)
        oldest = it->second.front();
    if (gFailures.size() >= kGlobalAttempts && (!oldest || gFailures.front() > *oldest))
        oldest = gFailures.front();
    if (!oldest) return 0;
    auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(now - *oldest).count();
    return int(std::clamp<long long>((60000 - elapsedMs + 999) / 1000, 1, 60));
}

std::string cookieFromHeader(std::string_view header) {
    size_t pos = 0;
    while (pos < header.size()) {
        size_t semi = header.find(';', pos);
        auto part = header.substr(pos, semi == std::string_view::npos ? std::string_view::npos : semi - pos);
        while (!part.empty() && (part.front() == ' ' || part.front() == '\t')) part.remove_prefix(1);
        while (!part.empty() && (part.back() == ' ' || part.back() == '\t')) part.remove_suffix(1);
        if (auto eq = part.find('='); eq != std::string_view::npos && part.substr(0, eq) == kCookieName)
            return std::string(part.substr(eq + 1));
        if (semi == std::string_view::npos) break;
        pos = semi + 1;
    }
    return {};
}
} // namespace

bool enabled() {
    std::lock_guard lock(gMutex);
    return storedLocked().valid();
}

bool alwaysRequired() {
    std::lock_guard lock(gMutex);
    const auto& stored = storedLocked();
    return stored.valid() && stored.always;
}

bool setAlwaysRequired(bool always, std::string* err) {
    if (!enabled()) {
        if (err) *err = "Set a password first.";
        return false;
    }
    if (!settings::update([&](MutJsonVal root) {
            if (always) root.set("accessPasswordAlways", true);
            else root.erase("accessPasswordAlways");
        }, err))
        return false;
    std::lock_guard lock(gMutex);
    gStored.always = always;
    gLoadedAt = GetTickCount64();
    gTokens.clear();
    return true;
}

std::string sessionToken(std::string_view cookieHeader) {
    if (!alwaysRequired()) return {};
    return cookieFromHeader(cookieHeader);
}

void bindSession(std::string_view token) {
    if (token.empty()) return;
    std::lock_guard lock(gMutex);
    for (auto& t : gTokens)
        if (t.value == token && !t.boundAt) t.boundAt = GetTickCount64();
}

void revoke(std::string_view token) {
    if (token.empty()) return;
    std::lock_guard lock(gMutex);
    std::erase_if(gTokens, [&](const SessionToken& t) { return t.value == token; });
}

void sweep(const std::vector<std::string>& liveTokens) {
    const ULONGLONG now = GetTickCount64();
    std::lock_guard lock(gMutex);
    std::erase_if(gTokens, [&](const SessionToken& t) {
        if (!t.boundAt) return now - t.issuedAt >= kUnboundTokenMs;
        if (now - t.boundAt < kBindGraceMs) return false;
        return std::find(liveTokens.begin(), liveTokens.end(), t.value) == liveTokens.end();
    });
}

bool setPassword(std::string_view password, std::string* err) {
    if (!password.empty() && (password.size() < kMinPasswordLength || password.size() > kMaxPasswordLength)) {
        if (err) *err = "Password must be 4 to 256 characters.";
        return false;
    }
    Stored next;
    if (!password.empty()) {
        next.salt.assign(kSaltBytes, 0);
        if (BCryptGenRandom(nullptr, next.salt.data(), ULONG(next.salt.size()), BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0) {
            if (err) *err = "Could not generate a password salt.";
            return false;
        }
        next.iterations = kIterations;
        if (!derive(password, next.salt, next.iterations, next.hash)) {
            if (err) *err = "Could not hash the password.";
            return false;
        }
    }
    const bool ok = settings::update([&](MutJsonVal root) {
        if (next.valid()) {
            root.set("accessPasswordHash", toHex(next.hash));
            root.set("accessPasswordSalt", toHex(next.salt));
            root.set("accessPasswordIterations", next.iterations);
        } else {
            root.erase("accessPasswordHash");
            root.erase("accessPasswordSalt");
            root.erase("accessPasswordIterations");
            root.erase("accessPasswordAlways");
        }
    }, err);
    if (!ok) return false;
    std::lock_guard lock(gMutex);
    next.always = next.valid() && gStored.always;
    gStored = std::move(next);
    gTokens.clear();
    gLoaded = true;
    gLoadedAt = GetTickCount64();
    gFailures.clear();
    gFailuresByPeer.clear();
    return true;
}

VerifyResult verify(std::string_view peer, std::string_view candidate, int& retryAfterSec) {
    retryAfterSec = 0;
    Stored stored;
    const std::string peerKey(peer);
    {
        std::lock_guard lock(gMutex);
        stored = storedLocked();
        if (!stored.valid()) return VerifyResult::Disabled;
        retryAfterSec = retryAfterLocked(peerKey, Clock::now());
        if (retryAfterSec > 0) return VerifyResult::RateLimited;
    }
    std::vector<uint8_t> derived;
    const bool match = candidate.size() <= kMaxPasswordLength &&
                       derive(candidate, stored.salt, stored.iterations, derived) &&
                       constantTimeEqual(std::string_view(reinterpret_cast<const char*>(derived.data()), derived.size()),
                                         std::string_view(reinterpret_cast<const char*>(stored.hash.data()), stored.hash.size()));
    std::lock_guard lock(gMutex);
    const auto now = Clock::now();
    if (match) {
        gFailuresByPeer.erase(peerKey);
        return VerifyResult::Ok;
    }
    gFailuresByPeer[peerKey].push_back(now);
    gFailures.push_back(now);
    retryAfterSec = retryAfterLocked(peerKey, now);
    return VerifyResult::Wrong;
}

std::string cookieValue() {
    std::vector<uint8_t> key;
    {
        std::lock_guard lock(gMutex);
        const auto& stored = storedLocked();
        if (!stored.valid()) return {};
        key = stored.hash;
    }
    std::vector<uint8_t> mac;
    if (!hmac(key, kCookieContext, mac)) return {};
    return toHex(mac);
}

bool cookieHeaderValid(std::string_view cookieHeader) {
    const auto presented = cookieFromHeader(cookieHeader);
    if (presented.empty()) return false;
    if (alwaysRequired()) {
        std::lock_guard lock(gMutex);
        return std::any_of(gTokens.begin(), gTokens.end(),
                           [&](const SessionToken& t) { return constantTimeEqual(presented, t.value); });
    }
    const auto expected = cookieValue();
    return !expected.empty() && constantTimeEqual(presented, expected);
}

std::string makeSetCookie(bool secure) {
    std::string c;
    if (alwaysRequired()) {
        // One-session login: a random nonce, kept only as a browser-session cookie.
        std::vector<uint8_t> raw(32);
        if (BCryptGenRandom(nullptr, raw.data(), ULONG(raw.size()), BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0) return {};
        SessionToken token{toHex(raw), GetTickCount64(), 0};
        {
            std::lock_guard lock(gMutex);
            if (gTokens.size() >= kMaxTokens) gTokens.erase(gTokens.begin());
            gTokens.push_back(token);
        }
        c = std::string(kCookieName) + "=" + token.value + "; HttpOnly; SameSite=Lax; Path=/";
    } else {
        c = std::string(kCookieName) + "=" + cookieValue() + "; HttpOnly; SameSite=Lax; Path=/; Max-Age=2592000";
    }
    if (secure) c += "; Secure";
    return c;
}

} // namespace tv::access
