#pragma once
#include <string>
#include <string_view>
#include <vector>

// Optional per-device access password. When set, every remote viewer (Tailscale or
// Direct Network) must enter it before it can use the host API; requests from this PC's
// own panel (localhost) are never gated. Only a salted PBKDF2-SHA256 hash is stored.
//
// Normally a correct password is remembered by the browser for 30 days. With "always
// require password" on, each login only lasts for one control session: the cookie is a
// server-side nonce that is revoked as soon as the session it started has ended.
namespace tv::access {

inline constexpr std::string_view kCookieName = "tr_pw";
inline constexpr size_t kMinPasswordLength = 4;
inline constexpr size_t kMaxPasswordLength = 256;

// True when a password is configured (cached; re-read from settings every few seconds).
bool enabled();

// True when "always require password" is on (only meaningful while enabled()).
bool alwaysRequired();

// Sets a new password, or clears it when `password` is empty. Changing or clearing the
// password invalidates every previously issued cookie; clearing also turns off "always".
bool setPassword(std::string_view password, std::string* err = nullptr);
// Turns "always require password" on or off. Requires a password to be set.
bool setAlwaysRequired(bool always, std::string* err = nullptr);

enum class VerifyResult { Ok, Wrong, RateLimited, Disabled };
// Checks a candidate password for `peer`, applying a 5-attempts-per-minute limit.
VerifyResult verify(std::string_view peer, std::string_view candidate, int& retryAfterSec);

// Value of the remembered-login cookie for the current password (empty when disabled).
std::string cookieValue();
// True when the request's Cookie header carries a valid tr_pw cookie.
bool cookieHeaderValid(std::string_view cookieHeader);
// Full Set-Cookie header value for a successful login (issues a nonce in "always" mode).
std::string makeSetCookie(bool secure);

// "Always" mode bookkeeping. sessionToken() returns the tr_pw value that started a control
// session (empty outside "always" mode); bindSession() marks it in use; revoke() ends it;
// sweep() revokes tokens whose session has ended and tokens never used within 10 minutes.
std::string sessionToken(std::string_view cookieHeader);
void bindSession(std::string_view token);
void revoke(std::string_view token);
void sweep(const std::vector<std::string>& liveTokens);

} // namespace tv::access
