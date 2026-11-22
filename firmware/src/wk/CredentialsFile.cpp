#include "wk/CredentialsFile.h"

#include <cstring>
#include <string_view>

#include "wk/Json.h"
#include "wk/SettingsFile.h"

namespace kk {

namespace {

// Clears the output on every failure path.
CredentialsFileState fail(CredentialsFileState state, CredentialsContent* out) {
    *out = CredentialsContent();
    return state;
}

// A text that is in base64 form: the alphabet and '=', 1 to kObfEncodedMax bytes.
bool base64Text(const char* text) {
    if (!text) return false;
    const size_t n = std::strlen(text);
    if (n == 0 || n > kObfEncodedMax) return false;
    for (size_t i = 0; i < n; ++i) {
        const char c = text[i];
        const bool alnum = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
        if (alnum || c == '+' || c == '/' || c == '=') continue;
        return false;
    }
    return true;
}

// A plain-text ssid: 1 to kCredentialsSsidMax bytes, no control characters.
bool plainSsid(const std::string& s) {
    if (s.empty() || s.size() > kCredentialsSsidMax) return false;
    for (char c : s)
        if (static_cast<unsigned char>(c) < 0x20) return false;
    return true;
}

// Writes `text` at out[pos] when it fits with its NUL.
bool putText(char* out, size_t outSize, size_t* pos, const char* text) {
    const size_t n = std::strlen(text);
    if (*pos + n + 1 > outSize) return false;
    std::memcpy(out + *pos, text, n + 1);
    *pos += n;
    return true;
}

// Decodes one obfuscated field into `dest` (size destSize, at least
// kObfPlainMax + 1). Ok when it decoded; `length` receives the text length.
CredentialsFileState decodeField(const std::string& obf, const uint8_t* key, size_t keyLength,
                                 char* dest, size_t destSize, size_t* length) {
    const ObfResult r = deobfuscate(obf.data(), obf.size(), key, keyLength, dest, destSize, length);
    if (r == ObfResult::WrongKey) return CredentialsFileState::WrongKey;
    if (r == ObfResult::Malformed) return CredentialsFileState::Malformed;
    return CredentialsFileState::Ok;
}

}  // namespace

CredentialsFileState credentialsFileParse(const char* text, size_t length, const uint8_t* key,
                                          size_t keyLength, CredentialsContent* out) {
    if (!out) return CredentialsFileState::Malformed;
    *out = CredentialsContent();
    if (!text) return fail(CredentialsFileState::Malformed, out);

    JsonValue root;
    JsonParser parser;
    if (!parser.parse(std::string_view(text, length), &root) || !root.isObject())
        return fail(CredentialsFileState::Malformed, out);
    const JsonValue* version = root.find("version");
    if (!version || !version->isNumber() || version->number != 1.0)
        return fail(CredentialsFileState::Malformed, out);

    CredentialsContent content;
    bool wrongKey = false;

    // Token: the obfuscated field, or a legacy plaintext one.
    if (const JsonValue* tokenObf = root.find("token_obf")) {
        if (!tokenObf->isString()) return fail(CredentialsFileState::Malformed, out);
        size_t n = 0;
        const CredentialsFileState st = decodeField(tokenObf->string, key, keyLength,
                                                    content.token, sizeof content.token, &n);
        if (st == CredentialsFileState::Malformed) return fail(st, out);
        if (st == CredentialsFileState::WrongKey) wrongKey = true;
        content.hasToken = !wrongKey && n > 0;
    } else if (const JsonValue* token = root.find("token")) {
        if (!token->isString()) return fail(CredentialsFileState::Malformed, out);
        // A plaintext token longer than the maximum is dropped, as an absent one.
        if (!token->string.empty() && token->string.size() <= kObfPlainMax) {
            std::memcpy(content.token, token->string.data(), token->string.size());
            content.token[token->string.size()] = '\0';
            content.hasToken = true;
            content.legacyPlaintext = true;
        }
    }

    // Wi-Fi: the array may be absent or empty. Only the first entry is used.
    if (const JsonValue* wifi = root.find("wifi")) {
        if (!wifi->isArray()) return fail(CredentialsFileState::Malformed, out);
        if (wifi->size() > 0) {
            const JsonValue* entry = wifi->at(0);
            if (!entry || !entry->isObject()) return fail(CredentialsFileState::Malformed, out);
            const JsonValue* ssid = entry->find("ssid");
            if (!ssid || !ssid->isString() || !plainSsid(ssid->string))
                return fail(CredentialsFileState::Malformed, out);
            std::memcpy(content.ssid, ssid->string.data(), ssid->string.size());
            content.ssid[ssid->string.size()] = '\0';
            content.hasWifi = true;

            if (const JsonValue* passObf = entry->find("password_obf")) {
                if (!passObf->isString()) return fail(CredentialsFileState::Malformed, out);
                char decoded[kObfPlainMax + 1];
                size_t n = 0;
                const CredentialsFileState st =
                    decodeField(passObf->string, key, keyLength, decoded, sizeof decoded, &n);
                if (st == CredentialsFileState::Malformed) return fail(st, out);
                if (st == CredentialsFileState::WrongKey) {
                    wrongKey = true;
                } else {
                    if (n > kCredentialsPasswordMax) return fail(CredentialsFileState::Malformed, out);
                    std::memcpy(content.password, decoded, n + 1);
                }
            } else if (const JsonValue* pass = entry->find("password")) {
                if (!pass->isString() || pass->string.size() > kCredentialsPasswordMax)
                    return fail(CredentialsFileState::Malformed, out);
                std::memcpy(content.password, pass->string.data(), pass->string.size());
                content.password[pass->string.size()] = '\0';
                content.legacyPlaintext = true;
            }
        }
    }

    if (wrongKey) return fail(CredentialsFileState::WrongKey, out);
    *out = content;
    return CredentialsFileState::Ok;
}

size_t credentialsFileWrite(const CredentialsWrite& in, char* out, size_t outSize) {
    if (!out || outSize == 0) return 0;
    if (in.tokenObf && !base64Text(in.tokenObf)) return 0;
    if (in.ssid) {
        if (!in.passwordObf || !base64Text(in.passwordObf)) return 0;
        if (!plainSsid(std::string(in.ssid))) return 0;
    }

    size_t pos = 0;
    if (!putText(out, outSize, &pos, "{\"version\":1")) return 0;
    if (in.tokenObf) {
        if (!putText(out, outSize, &pos, ",\"token_obf\":\"") ||
            !putText(out, outSize, &pos, in.tokenObf) || !putText(out, outSize, &pos, "\""))
            return 0;
    }
    if (in.ssid) {
        if (!putText(out, outSize, &pos, ",\"wifi\":[{\"ssid\":\"")) return 0;
        size_t written = 0;
        if (!jsonEscapeString(in.ssid, std::strlen(in.ssid), out + pos, outSize - pos, &written))
            return 0;
        pos += written;
        if (!putText(out, outSize, &pos, "\",\"password_obf\":\"") ||
            !putText(out, outSize, &pos, in.passwordObf) || !putText(out, outSize, &pos, "\"}]"))
            return 0;
    }
    if (!putText(out, outSize, &pos, "}")) return 0;
    return pos;
}

}  // namespace kk
