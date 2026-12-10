#include "wk/WifiPolicy.h"

#include <cstring>

#include "wk/Crc32.h"

namespace kk {

uint32_t wifiIdleTimeoutMs(bool review) {
    return review ? kWifiIdleOffReviewMs : kWifiIdleOffHomeMs;
}

bool wifiLinkBusy(const WifiIdleInput& in) {
    return in.syncActive || in.httpSession || in.audioBurst || in.sending ||
           in.firmwareBusy || in.portalOrSetup || in.assetServer;
}

WifiIdleAction wifiIdleDecision(const WifiIdleInput& in) {
    if (!in.linkUp || wifiLinkBusy(in)) return WifiIdleAction::Keep;
    const int32_t age = static_cast<int32_t>(in.nowMs - in.lastUseMs);
    const uint32_t idle = age > 0 ? static_cast<uint32_t>(age) : 0;
    return idle >= wifiIdleTimeoutMs(in.review) ? WifiIdleAction::Off : WifiIdleAction::Keep;
}

uint32_t wifiSsidKey(const char* ssid) {
    if (!ssid) return 0;
    return crc32(reinterpret_cast<const uint8_t*>(ssid), std::strlen(ssid));
}

bool wifiHintUsable(const WifiHint& hint, const char* ssid) {
    if (!hint.valid || !ssid || !*ssid) return false;
    if (hint.channel < 1 || hint.channel > 14) return false;
    bool allZero = true;
    bool allFf = true;
    for (uint8_t b : hint.bssid) {
        if (b != 0x00) allZero = false;
        if (b != 0xFF) allFf = false;
    }
    if (allZero || allFf) return false;
    return hint.ssidKey == wifiSsidKey(ssid);
}

WifiHint wifiHintFromJoin(const char* ssid, uint8_t channel, const uint8_t bssid[6]) {
    WifiHint h;
    if (!ssid || !bssid) return h;
    h.channel = channel;
    std::memcpy(h.bssid, bssid, 6);
    h.ssidKey = wifiSsidKey(ssid);
    h.valid = true;
    return wifiHintUsable(h, ssid) ? h : WifiHint{};
}

WifiJoinMode wifiFirstJoinMode(const WifiHint& hint, const char* ssid) {
    return wifiHintUsable(hint, ssid) ? WifiJoinMode::FastRejoin : WifiJoinMode::Scan;
}

uint32_t wifiFastTimeoutMs(uint32_t budgetMs) {
    const uint32_t third = budgetMs / 3;
    return third < kWifiFastRejoinMs ? third : kWifiFastRejoinMs;
}

}  // namespace kk
