#pragma once
// Per-host CA set for a TLS connect (MEM-31). A host gets its family's subset
// from platform/RootCerts.h (the family comes from wk/CaPolicy). If that subset
// fails certificate verification, the same connection is tried once more with
// the full set, and `[tls] ca fallback host=<host>` is logged. Other connect
// errors never retry here. The PEM pointers are static, so the pointer that
// WiFiClientSecure keeps stays valid for any later reconnect.
#include <Arduino.h>
#include <WiFiClientSecure.h>

#include "platform/RootCerts.h"
#include "wk/CaPolicy.h"

namespace tgc {

inline const char* caPemFor(kk::CaFamily family) {
    switch (family) {
        case kk::CaFamily::WaniKani: return kWaniKaniCaPem;
        case kk::CaFamily::GitHub: return kGitHubCaPem;
        case kk::CaFamily::All: break;
    }
    return kRootCaPem;
}

// Sets the CA set for `host` and connects, like connect(host, port). Returns
// connect()'s result (1 on success). After a failure, lastError() is the error
// of the last attempt. The handshake and connection timeouts are left to the
// caller.
inline int connectTls(WiFiClientSecure& client, const char* host, uint16_t port) {
    const kk::CaFamily family = kk::caFamilyForHost(host);
    client.setCACert(caPemFor(family));
    const int ok = client.connect(host, port);
    if (ok || family == kk::CaFamily::All) return ok;
    char err[80] = "";
    if (!kk::isCertVerifyError(client.lastError(err, sizeof err))) return ok;
    Serial.printf("[tls] ca fallback host=%s\n", host);
    client.setCACert(kRootCaPem);
    return client.connect(host, port);
}

}  // namespace tgc
