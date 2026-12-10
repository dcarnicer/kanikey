#pragma once
// Minimal HTTPS GET for the WaniKani API. One request at a time, with the
// embedded root CAs and a body cap so a bad response cannot exhaust the heap.
#include <Arduino.h>

#include <string_view>

namespace kk {

struct WkResponse {
    bool connected = false;
    int httpCode = 0;
    int tlsError = 0;
    uint32_t ms = 0;
    size_t bytes = 0;  // body bytes
    bool truncated = false;
    // The body hit the cap (or buffer) with more data still pending. Such a
    // body is deterministic: a retry returns the same oversized response, so
    // the caller falls back to a smaller page instead of retrying. A short
    // read or header failure below the cap leaves this false.
    bool capOverflow = false;
    String statusLine;
    // 429 details parsed from RateLimit-Reset / RateLimit-Remaining.
    uint32_t retryAfter = 0;         // seconds to wait
    uint32_t rateLimitReset = 0;     // UTC epoch, 0 when absent
    int32_t rateLimitRemaining = -1; // requests left, -1 when absent
    // Points into a static 32 KB buffer owned by WkClient. It stays valid until
    // the next request, which is enough because callers parse it immediately.
    std::string_view body;
};

// Optional callbacks around each TLS request. The UI uses them to free its
// frame buffer before a request and restore it before parsing the response.
using WkMemHook = void (*)();
void wkSetRequestHooks(WkMemHook before, WkMemHook after);

// MEM-32: called before a request when the Wi-Fi link is down (the idle policy
// turned it off). It should rejoin and return whether the link is up.
using WkLinkHook = bool (*)();
void wkSetLinkHook(WkLinkHook hook);

// A sequence of requests on one TLS connection. While a session is active,
// request() reuses one WiFiClientSecure with HTTP/1.1 and Connection:
// keep-alive; wkSessionEnd() stops it. Nested begin/end pairs are allowed and
// only the outermost end closes the socket. The `before` hook (canvas release)
// runs before each request in the session; `after` runs once at the outer end.
bool wkSessionBegin();
void wkSessionEnd();
bool wkSessionActive();
// MEM-32: closes the shared clients so no TLS context is left holding heap
// before the Wi-Fi link goes off. False (and nothing closed) while a session is
// open: the caller must not turn the link off then.
bool wkResetClients();

// RAII form of the pair above, for a function that issues several requests.
// Destructors do not throw, so this is safe on every return path.
class WkSessionGuard {
public:
    WkSessionGuard() { wkSessionBegin(); }
    ~WkSessionGuard() { wkSessionEnd(); }
    WkSessionGuard(const WkSessionGuard&) = delete;
    WkSessionGuard& operator=(const WkSessionGuard&) = delete;
};

// `path` starts with /v2/. `maxBodyBytes` bounds the String body.
WkResponse wkGet(const String& path, const String& token, size_t maxBodyBytes,
                 uint32_t timeoutMs = 20000);
// Same as wkGet(), but writes the body into `body` (capacity `capacity` bytes).
// The caller keeps the buffer alive until it has parsed `r.body`. A truncated
// response still reports `WkResponse::truncated`; the shared buffer is not used.
WkResponse wkGetToBuffer(const String& path, const String& token, char* body,
                         size_t capacity, size_t maxBodyBytes,
                         uint32_t timeoutMs = 20000);
WkResponse wkPost(const String& path, const String& token, const String& body,
                  size_t maxBodyBytes, uint32_t timeoutMs = 20000);
WkResponse wkPut(const String& path, const String& token, const String& body,
                 size_t maxBodyBytes, uint32_t timeoutMs = 20000);

// True once any request has returned a 2xx status since boot. The OTA
// verification window uses it to mark a new image valid before 10 minutes.
bool wkHadApiSuccess();

#ifdef KANIKEY_DEV
// Dev-only overrides, RAM only: a reboot clears both. `cap 0` turns the body
// cap off. `devhost` sends every WkClient request to host:port with certificate
// checks off; wkDevSetHost() refuses names that mention WaniKani.
void wkDevSetBodyCap(uint32_t bytes);
uint32_t wkDevBodyCap();
bool wkDevSetHost(std::string_view host, uint32_t port);  // false when refused
void wkDevClearHost();
bool wkDevHostActive();
const char* wkDevHostName();
uint16_t wkDevHostPort();
#endif

// Whole seconds left in the shared 429 gate; 0 when requests may go out.
// Safe across the millis() wrap. While the gate is active every request returns
// a synthetic 429 without opening TLS, so callers can show a countdown.
uint32_t wkRateLimitWaitSeconds();

// Shared 401 gate. A real 401 arms it; every request then returns a synthetic
// 401 without opening TLS until setup starts, a new token is saved/validated,
// the dev token is cleared, or the user signs out. A 403 is endpoint-specific
// and does not arm the gate.
bool wkAuthBlocked();
void wkClearAuthBlock();

}  // namespace kk
