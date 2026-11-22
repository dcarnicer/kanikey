#pragma once
// True when NVS namespace `ns` exists. Preferences::begin(ns, true) logs an
// error for a namespace that was never written (an erased device, or one whose
// NVS values were never created); nvs_open in read-only mode reports the same
// thing quietly. Read-only callers check this first.
#include <nvs.h>

namespace kk {

inline bool nvsNamespaceExists(const char* ns) {
    nvs_handle_t handle;
    if (nvs_open(ns, NVS_READONLY, &handle) != ESP_OK) return false;
    nvs_close(handle);
    return true;
}

}  // namespace kk
