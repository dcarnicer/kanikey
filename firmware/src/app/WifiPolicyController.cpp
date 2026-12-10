#include "app/WifiPolicyController.h"

#include <Arduino.h>

#include "app/AppState.h"
#include "platform/AudioCache.h"
#include "platform/DevWifi.h"
#include "platform/WkClient.h"
#include "wk/ScreenModel.h"
#include "wk/WifiPolicy.h"

namespace kk::app {

namespace {
// True once the link was seen up and no join has failed since: a link that is
// down now went away by the policy, light sleep or an AP drop, so the device
// counts as online and the next request rejoins. A failed join clears it.
bool gWasUp = false;

bool reviewLikeScreen() {
    const Screen base = kk::screenBase(state().screen);
    return base == Screen::Review || base == Screen::ReviewSummary ||
           base == Screen::LessonCard || base == Screen::LessonQuiz;
}

kk::WifiIdleInput idleInputNow(uint32_t now) {
    kk::WifiIdleInput in;
    in.linkUp = kk::DevWifi::connected();
    in.review = reviewLikeScreen();
    in.nowMs = now;
    in.lastUseMs = kk::DevWifi::lastUseMs();
    in.syncActive = state().sync.gSyncing || state().sync.gSyncJob.active;
    in.httpSession = kk::wkSessionActive();
    in.audioBurst = kk::audioCacheBurstActive();
    in.sending = state().review.gSending;
    in.firmwareBusy = state().ota.gFirmwareStep != FirmwareStep::Idle || state().ota.gOtaPending;
    in.portalOrSetup = kk::screenBase(state().screen) == Screen::Setup ||
                       state().wifi.gWifiActive || state().setup.gSetupPortal.active();
    in.assetServer = state().storage.gAssetServerActive;
    return in;
}

bool linkHook() { return wifiEnsure(); }
}  // namespace

void wifiPolicyInit() { kk::wkSetLinkHook(linkHook); }

bool wifiPolicyTurnOff(const char* why) {
    if (!kk::DevWifi::connected()) return true;
    if (kk::wkSessionActive() || kk::audioCacheBurstActive() || state().sync.gSyncJob.active)
        return false;
    // No TLS context may hold heap across the off: end the shared clients first.
    if (!kk::wkResetClients()) return false;
    kk::DevWifi::disconnect();
    Serial.printf("[wifi] %s\n", why);
    return true;
}

void wifiPolicyTick(uint32_t now) {
    if (kk::DevWifi::connected()) gWasUp = true;
    const kk::WifiIdleInput in = idleInputNow(now);
    if (kk::wifiIdleDecision(in) != kk::WifiIdleAction::Off) return;
    char why[40];
    snprintf(why, sizeof why, "idle off after %u s",
             static_cast<unsigned>(kk::wifiIdleTimeoutMs(in.review) / 1000u));
    wifiPolicyTurnOff(why);
}

bool wifiReachable() { return kk::DevWifi::connected() || gWasUp; }

bool wifiEnsure() {
    if (kk::DevWifi::connected()) return true;
    if (!gWasUp || !kk::DevWifi::hasSaved()) return false;
    Serial.println("[wifi] rejoin after idle off");
    const bool ok = kk::DevWifi::connect(30000);
    if (!ok) gWasUp = false;  // genuinely offline now
    return ok;
}

}  // namespace kk::app
