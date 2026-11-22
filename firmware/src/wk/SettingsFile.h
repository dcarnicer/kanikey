#pragma once
// The settings file on the card (STO-02): /kanikey/settings.json. Pure parse
// and serialize; no Arduino headers, so it is tested natively. The platform
// layer (platform/DeviceSettings) does the card I/O.
//
//   {"version":1,"settings":{"bright":160,...},"tzrule":"...","tzname":"..."}
//
// The keys of "settings" are the registry's NVS keys (at most 15 characters).
#include <cstddef>
#include <cstdint>

#include "wk/SettingsModel.h"

namespace kk {

constexpr size_t kTimeZoneRuleMax = 63;
constexpr size_t kTimeZoneNameMax = 47;

// The file is read whole; anything larger is malformed.
constexpr size_t kSettingsFileMax = 2048;
// Room for the 39 keyed rows, the rule and an escaped name (about 1.1 KB worst
// case). settingsFileWrite() refuses output that does not fit.
constexpr size_t kSettingsFileBufferSize = 1536;

enum class SettingsFileState : uint8_t {
    Missing,    // no file (set by the caller; the parser never returns it)
    Ok,         // parsed; the cache and the zone hold the file's values
    Malformed,  // not JSON, not an object, or version other than 1
};

// Time-zone fields of the file. A field is present only when it is valid: an
// over-long or invalid rule is dropped, and the name is cut to its maximum.
struct SettingsFileZone {
    bool hasRule = false;
    char rule[kTimeZoneRuleMax + 1] = {};
    bool hasName = false;
    char name[kTimeZoneNameMax + 1] = {};
};

// A POSIX TZ rule of 1..63 characters from [A-Za-z0-9<>+-,./:]. The length is
// the byte count; a NUL byte is never accepted.
bool settingsFileValidRule(const char* rule, size_t length);

// Parses `text` (`length` bytes). The cache is reset to the registry defaults
// first, so a malformed document leaves the defaults in place. Each registry
// key present with an integer value is validated with settingValidate(): a
// value outside its choices, a string, a fraction or a missing key keeps the
// default. Unknown keys are ignored.
SettingsFileState settingsFileParse(const char* text, size_t length, SettingsCache* cache,
                                    SettingsFileZone* zone);

// Writes the whole document into `out` (`outSize` bytes, NUL-terminated) and
// returns its length, or 0 when it does not fit or the arguments are invalid.
// `rule` and `name` may be empty; both are escaped.
size_t settingsFileWrite(const SettingsCache& cache, const char* rule, const char* name, char* out,
                         size_t outSize);

// Writes the body of a JSON string (without the quotes) for `in`: `"` and `\`
// are escaped, the control characters below 0x20 become \n, \r, \t or \u00XX.
// Other bytes, UTF-8 included, pass through. Returns false when the escaped
// text plus its NUL does not fit; `out` is then unusable. Shared by the
// credentials file (STO-03).
bool jsonEscapeString(const char* in, size_t inLength, char* out, size_t outSize,
                      size_t* written);

}  // namespace kk
