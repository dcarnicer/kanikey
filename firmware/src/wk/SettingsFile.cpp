#include "wk/SettingsFile.h"

#include <cstdio>
#include <cstring>
#include <string_view>

#include "wk/Json.h"

namespace kk {

namespace {

// Writes `text` (already escaped, or a literal) at out[pos] when it fits with
// its NUL. Returns false and leaves `pos` unchanged otherwise.
bool putText(char* out, size_t outSize, size_t* pos, const char* text) {
    const size_t n = std::strlen(text);
    if (*pos + n + 1 > outSize) return false;
    std::memcpy(out + *pos, text, n + 1);
    *pos += n;
    return true;
}

// True for an integer that fits in int; `value` receives it.
bool integerValue(const JsonValue& v, int* value) {
    if (!v.isNumber()) return false;
    if (!(v.number >= -2147483648.0 && v.number <= 2147483647.0)) return false;
    const int whole = static_cast<int>(v.number);
    if (static_cast<double>(whole) != v.number) return false;
    *value = whole;
    return true;
}

}  // namespace

bool settingsFileValidRule(const char* rule, size_t length) {
    if (!rule || length == 0 || length > kTimeZoneRuleMax) return false;
    for (size_t i = 0; i < length; ++i) {
        const char c = rule[i];
        if (c == '\0') return false;
        const bool alnum = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
        if (alnum || std::strchr("<>+-,./:", c)) continue;
        return false;
    }
    return true;
}

SettingsFileState settingsFileParse(const char* text, size_t length, SettingsCache* cache,
                                    SettingsFileZone* zone) {
    if (!cache || !zone) return SettingsFileState::Malformed;
    cache->load();
    *zone = SettingsFileZone();
    if (!text) return SettingsFileState::Malformed;

    JsonValue root;
    JsonParser parser;
    if (!parser.parse(std::string_view(text, length), &root) || !root.isObject())
        return SettingsFileState::Malformed;
    const JsonValue* version = root.find("version");
    if (!version || !version->isNumber() || version->number != 1.0)
        return SettingsFileState::Malformed;

    // "settings" is optional; when present it must be an object.
    const JsonValue* settings = root.find("settings");
    if (settings && !settings->isObject()) return SettingsFileState::Malformed;
    if (settings) {
        size_t count = 0;
        const SettingDef* all = settingsAll(&count);
        for (size_t i = 0; i < count; ++i) {
            if (!all[i].nvsKey || !all[i].nvsKey[0]) continue;
            const JsonValue* v = settings->find(all[i].nvsKey);
            int value = 0;
            if (!v || !integerValue(*v, &value)) continue;
            cache->set(all[i].nvsKey, settingValidate(all[i], value));
        }
    }

    const JsonValue* rule = root.find("tzrule");
    if (rule && rule->isString() &&
        settingsFileValidRule(rule->string.data(), rule->string.size())) {
        std::memcpy(zone->rule, rule->string.data(), rule->string.size());
        zone->rule[rule->string.size()] = '\0';
        zone->hasRule = true;
    }
    const JsonValue* name = root.find("tzname");
    if (name && name->isString()) {
        const size_t n = name->string.size() < kTimeZoneNameMax ? name->string.size()
                                                                 : kTimeZoneNameMax;
        std::memcpy(zone->name, name->string.data(), n);
        zone->name[n] = '\0';
        zone->hasName = true;
    }
    return SettingsFileState::Ok;
}

bool jsonEscapeString(const char* in, size_t inLength, char* out, size_t outSize,
                      size_t* written) {
    if (!out || outSize == 0 || (!in && inLength > 0)) return false;
    size_t pos = 0;
    for (size_t i = 0; i < inLength; ++i) {
        const unsigned char c = static_cast<unsigned char>(in[i]);
        char piece[8];
        size_t n = 1;
        if (c == '"' || c == '\\') {
            piece[0] = '\\';
            piece[1] = static_cast<char>(c);
            n = 2;
        } else if (c == '\n' || c == '\r' || c == '\t') {
            piece[0] = '\\';
            piece[1] = c == '\n' ? 'n' : (c == '\r' ? 'r' : 't');
            n = 2;
        } else if (c < 0x20) {
            n = static_cast<size_t>(std::snprintf(piece, sizeof piece, "\\u%04x", c));
        } else {
            piece[0] = static_cast<char>(c);
        }
        if (pos + n + 1 > outSize) return false;
        std::memcpy(out + pos, piece, n);
        pos += n;
    }
    out[pos] = '\0';
    if (written) *written = pos;
    return true;
}

size_t settingsFileWrite(const SettingsCache& cache, const char* rule, const char* name, char* out,
                         size_t outSize) {
    if (!out || outSize == 0) return 0;
    size_t pos = 0;
    if (!putText(out, outSize, &pos, "{\"version\":1,\"settings\":{")) return 0;

    size_t count = 0;
    const SettingDef* all = settingsAll(&count);
    bool first = true;
    for (size_t i = 0; i < count; ++i) {
        if (!all[i].nvsKey || !all[i].nvsKey[0]) continue;
        int value = 0;
        if (!cache.get(all[i].nvsKey, &value)) continue;
        char entry[40];
        const int n = std::snprintf(entry, sizeof entry, "%s\"%s\":%d", first ? "" : ",",
                                    all[i].nvsKey, value);
        if (n < 0 || static_cast<size_t>(n) >= sizeof entry) return 0;
        if (!putText(out, outSize, &pos, entry)) return 0;
        first = false;
    }

    if (!putText(out, outSize, &pos, "},\"tzrule\":\"")) return 0;
    const char* ruleText = rule ? rule : "";
    size_t written = 0;
    if (!jsonEscapeString(ruleText, std::strlen(ruleText), out + pos, outSize - pos, &written))
        return 0;
    pos += written;
    if (!putText(out, outSize, &pos, "\",\"tzname\":\"")) return 0;
    const char* nameText = name ? name : "";
    if (!jsonEscapeString(nameText, std::strlen(nameText), out + pos, outSize - pos, &written))
        return 0;
    pos += written;
    if (!putText(out, outSize, &pos, "\"}")) return 0;
    return pos;
}

}  // namespace kk
