#pragma once
// MEM-32 Wi-Fi policy, pure rules. The link costs ~51 KB of free heap while it
// is up and ~3.5 s (join + TLS handshake) to bring back, so it stays up only
// while something uses it and goes off after an idle timeout; a rejoin first
// tries the remembered channel and BSSID. No Arduino headers, so the native
// tests cover the decisions. docs/decisions.md 2026-12-11 has the reasoning.
#include <cstddef>
#include <cstdint>

namespace kk {

// Idle time after the last network use before the link goes off. Home waits
// longer: the sync, the clip drain and a follow-up action (Enter on a batch,
// a lesson) usually come within a minute. Inside a review the heap matters
// more (86-92 KB free with the link off, ~51 KB less with it on) and the next
// send is a summary or a rule-driven POST, so the link goes after half that.
inline constexpr uint32_t kWifiIdleOffHomeMs = 60000;
inline constexpr uint32_t kWifiIdleOffReviewMs = 30000;
// Budget for the fixed channel/BSSID attempt of a fast rejoin: this, or a third
// of the caller's join budget when that is smaller. The scan join gets the rest.
inline constexpr uint32_t kWifiFastRejoinMs = 6000;

uint32_t wifiIdleTimeoutMs(bool review);

// What currently needs the link. Any true field keeps it up.
struct WifiIdleInput {
    bool linkUp = false;
    bool review = false;         // a review/lesson/quiz screen is open
    uint32_t nowMs = 0;
    uint32_t lastUseMs = 0;      // last network use (join, request, clip, send)
    bool syncActive = false;     // a sync job (modal or background)
    bool httpSession = false;    // a WkClient keep-alive session is open
    bool audioBurst = false;     // an inline clip drain holds a burst
    bool sending = false;        // the review send loop is running
    bool firmwareBusy = false;   // OTA check/download
    bool portalOrSetup = false;  // setup portal, Wi-Fi setup screens
    bool assetServer = false;    // the card asset server
};

enum class WifiIdleAction : uint8_t { Keep, Off };

bool wifiLinkBusy(const WifiIdleInput& in);
// Off only when the link is up, nothing uses it, and the idle timeout has passed.
WifiIdleAction wifiIdleDecision(const WifiIdleInput& in);

// The last successful join: channel and BSSID of the AP, and a key of the SSID
// so a hint for another network is never used.
struct WifiHint {
    bool valid = false;
    uint8_t channel = 0;
    uint8_t bssid[6] = {0, 0, 0, 0, 0, 0};
    uint32_t ssidKey = 0;
};

uint32_t wifiSsidKey(const char* ssid);
// A hint is usable for `ssid` when valid, the channel is 1..14 (2.4 GHz), the
// BSSID is not all zero or all 0xFF, and the SSID key matches.
bool wifiHintUsable(const WifiHint& hint, const char* ssid);
WifiHint wifiHintFromJoin(const char* ssid, uint8_t channel, const uint8_t bssid[6]);

enum class WifiJoinMode : uint8_t { FastRejoin, Scan };
// The first attempt: the hint when usable, otherwise a normal scan join.
WifiJoinMode wifiFirstJoinMode(const WifiHint& hint, const char* ssid);
// Time for the fast attempt: kWifiFastRejoinMs, at most a third of the budget.
uint32_t wifiFastTimeoutMs(uint32_t budgetMs);
// After a fast attempt failed the hint is dropped (the AP moved or is gone) and
// the join falls back to the scan path; a scan success stores a new hint.
inline bool wifiForgetHintAfterFastFail() { return true; }

}  // namespace kk
