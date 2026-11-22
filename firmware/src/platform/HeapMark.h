#pragma once
// Dev-only heap marks (MEM-33). `devHeapMark("tls wk")` prints the internal
// 8-bit heap free, largest block and minimum free, the same figures the `h`
// serial command prints. Without KANIKEY_DEV the call compiles to nothing, so
// the release image is unchanged.
#include <Arduino.h>
#include <esp_heap_caps.h>

namespace kk {

#ifdef KANIKEY_DEV
inline void devHeapMark(const char* tag) {
    Serial.printf("[heap] %s free %u largest %u min %u\n", tag,
                  static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
                  static_cast<unsigned>(heap_caps_get_largest_free_block(
                      MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)),
                  static_cast<unsigned>(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL)));
}
#else
inline void devHeapMark(const char*) {}
#endif

}  // namespace kk
