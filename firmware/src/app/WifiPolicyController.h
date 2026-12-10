#pragma once
// MEM-32: when the Wi-Fi link goes off and how it comes back. The pure rules are
// in wk/WifiPolicy; this adapter reads the app state and owns the off sequence.
#include <cstdint>

namespace kk::app {

// Registers the rejoin hook with the WkClient. Call once at boot.
void wifiPolicyInit();

// Loop tick: turns the link off after the idle timeout when nothing uses it.
void wifiPolicyTick(uint32_t now);

// Ends the HTTP clients and turns the link off (sleep, idle). False and the
// link kept while a keep-alive session, an audio burst or a sync job is open.
// `why` is logged.
bool wifiPolicyTurnOff(const char* why);

// True when the link is up, or was turned off by the policy (so the device is
// online in effect and a request will rejoin). Never joins.
bool wifiReachable();

// Link up, or rejoin it when the policy turned it off (blocking, fast rejoin
// first). False when the join fails or the link was never up.
bool wifiEnsure();

}  // namespace kk::app
