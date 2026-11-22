#include "platform/DevToken.h"
#include "platform/NvsQuiet.h"

#include <Preferences.h>
#include <esp_heap_caps.h>
#include <esp_mac.h>

#include <cstdio>
#include <cstring>
#include <memory>
#include <vector>

#include "platform/StateFs.h"
#include "wk/CredentialsFile.h"
#include "wk/Obfuscation.h"

namespace kk {

namespace {

// The pre-STO-03 NVS namespace and key. Only devTokenReadNvsForMigration reads them.
constexpr const char* kNs = "kanikey";
constexpr const char* kKeyToken = "token";

// The decoded credentials in RAM. Allocated on first use, so static RAM holds only
// a pointer to it. The device key is read from the eFuse MAC once.
struct CredCache {
    bool loaded = false;      // a card read succeeded (or the card had no file)
    bool wrongDevice = false;
    bool keyReady = false;
    uint8_t key[kObfKeyBytes] = {};
    char token[kObfPlainMax + 1] = {};
    char ssid[kCredentialsSsidMax + 1] = {};
    char password[kCredentialsPasswordMax + 1] = {};
};

// Null when the heap refused the block: nothing is read or saved then.
CredCache* cache() {
    static CredCache* c = nullptr;
    if (!c)
        c = static_cast<CredCache*>(
            heap_caps_calloc(1, sizeof(CredCache), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
    return c;
}

// The serialize and obfuscation buffers, taken from the heap for each save.
struct WriteBuffers {
    char out[kCredentialsFileBufferSize];
    char tokenObf[kObfEncodedMax + 1];
    char passwordObf[kObfEncodedMax + 1];
};

void wipeValues(CredCache* c) {
    std::memset(c->token, 0, sizeof c->token);
    std::memset(c->ssid, 0, sizeof c->ssid);
    std::memset(c->password, 0, sizeof c->password);
    c->wrongDevice = false;
}

// Drops the RAM copy; the next read comes from the card. The key stays.
void invalidate(CredCache* c) {
    wipeValues(c);
    c->loaded = false;
}

// Reads the first of the main file, the save's tmp and its bak that parses as Ok
// or WrongKey. A cut between the two renames of a save leaves the new file in tmp.
CredentialsFileState readCandidates(const CredCache* c, CredentialsContent* content) {
    const char* const paths[] = {kCredentialsPath, kCredentialsTmp, kCredentialsBak};
    fs::FS& fs = stateFs();
    bool any = false;
    for (const char* path : paths) {
        if (!fs.exists(path)) continue;
        any = true;
        std::vector<uint8_t> bytes;
        if (!stateReadFile(path, 0, kCredentialsFileMax, &bytes)) continue;
        const CredentialsFileState st = credentialsFileParse(
            reinterpret_cast<const char*>(bytes.data()), bytes.size(), c->key, sizeof c->key,
            content);
        if (st == CredentialsFileState::Ok || st == CredentialsFileState::WrongKey) return st;
    }
    return any ? CredentialsFileState::Malformed : CredentialsFileState::Missing;
}

// Writes the cache's values to the card: obfuscate, serialize, tmp, then install.
bool writeFile(const CredCache* c) {
    if (!stateFsReady() || !stateEnsureDirs()) return false;
    std::unique_ptr<WriteBuffers, void (*)(void*)> buf(
        static_cast<WriteBuffers*>(heap_caps_malloc(sizeof(WriteBuffers),
                                                    MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)),
        heap_caps_free);
    if (!buf) {
        Serial.println("[creds] no heap for the credentials file: nothing saved");
        return false;
    }
    CredentialsWrite in;
    const size_t tokenLength = std::strlen(c->token);
    if (tokenLength) {
        if (!obfuscate(c->token, tokenLength, c->key, sizeof c->key, buf->tokenObf,
                       sizeof buf->tokenObf))
            return false;
        in.tokenObf = buf->tokenObf;
    }
    if (c->ssid[0]) {
        if (!obfuscate(c->password, std::strlen(c->password), c->key, sizeof c->key,
                       buf->passwordObf, sizeof buf->passwordObf))
            return false;
        in.ssid = c->ssid;
        in.passwordObf = buf->passwordObf;
    }
    const size_t n = credentialsFileWrite(in, buf->out, sizeof buf->out);
    if (n == 0) return false;

    // "w" truncates a tmp left by a cut save; the file is closed before the install.
    File f = stateFs().open(kCredentialsTmp, "w");
    if (!f) return false;
    const size_t wrote = f.write(reinterpret_cast<const uint8_t*>(buf->out), n);
    f.close();
    if (wrote != n) {
        stateFs().remove(kCredentialsTmp);
        return false;
    }
    return stateReplace(kCredentialsTmp, kCredentialsPath, kCredentialsBak);
}

// Reads the device key (the eFuse MAC) once. False when the MAC is unavailable.
bool ensureKey(CredCache* c) {
    if (c->keyReady) return true;
    uint8_t mac[kObfKeyBytes] = {};
    if (esp_efuse_mac_get_default(mac) != ESP_OK) {
        Serial.println("[creds] device key unavailable: credentials not used");
        return false;
    }
    std::memcpy(c->key, mac, sizeof mac);
    std::memset(mac, 0, sizeof mac);
    c->keyReady = true;
    return true;
}

// Reads the card file into the cache once. False when there is no card or no
// device key; nothing is cached then, so a later call tries again.
bool ensureLoaded(CredCache* c) {
    if (!c) return false;
    if (c->loaded) return true;
    if (!stateFsReady()) return false;
    if (!ensureKey(c)) return false;

    CredentialsContent content;
    const CredentialsFileState st = readCandidates(c, &content);
    wipeValues(c);
    c->loaded = true;
    switch (st) {
        case CredentialsFileState::Ok:
            std::memcpy(c->token, content.token, sizeof c->token);
            std::memcpy(c->ssid, content.ssid, sizeof c->ssid);
            std::memcpy(c->password, content.password, sizeof c->password);
            Serial.println("[creds] loaded from /kanikey/credentials.json");
            if (content.legacyPlaintext) {
                // A plaintext value from an older file: save it again obfuscated.
                if (writeFile(c))
                    Serial.println("[creds] plaintext credentials saved again, obfuscated");
                else
                    Serial.println("[creds] could not save the obfuscated copy");
            }
            break;
        case CredentialsFileState::WrongKey:
            c->wrongDevice = true;
            Serial.println(
                "[creds] credentials are from another device: not used, set them up again");
            break;
        case CredentialsFileState::Malformed:
            Serial.println("[creds] credentials file is malformed: not used");
            break;
        case CredentialsFileState::Missing:
            Serial.println("[creds] no credentials file yet");
            break;
    }
    return true;
}

// Writes a file holding `token`, `ssid` and `password` (empty = absent). The new
// state is built in a copy and written first; on success the RAM copy is dropped
// so the next read comes from the card.
bool commit(CredCache* c, const char* token, const char* ssid, const char* password) {
    CredCache next = *c;
    std::snprintf(next.token, sizeof next.token, "%s", token);
    std::snprintf(next.ssid, sizeof next.ssid, "%s", ssid);
    std::snprintf(next.password, sizeof next.password, "%s", password);
    if (!writeFile(&next)) return false;
    invalidate(c);
    return true;
}

}  // namespace

String DevToken::load() {
    CredCache* c = cache();
    if (!ensureLoaded(c)) return String();
    return String(c->token);
}

bool DevToken::save(const String& token) {
    if (token.isEmpty() || token.length() > kObfPlainMax) return false;
    CredCache* c = cache();
    if (!ensureLoaded(c)) return false;
    return commit(c, token.c_str(), c->ssid, c->password);
}

void DevToken::clear() {
    CredCache* c = cache();
    if (!ensureLoaded(c) || !c->token[0]) return;
    commit(c, "", c->ssid, c->password);
}

bool DevToken::has() {
    CredCache* c = cache();
    return ensureLoaded(c) && c->token[0] != '\0';
}

bool credentialsWifi(String* ssid, String* pass) {
    CredCache* c = cache();
    if (!ensureLoaded(c) || !c->ssid[0]) return false;
    if (ssid) *ssid = String(c->ssid);
    if (pass) *pass = String(c->password);
    return true;
}

bool credentialsSaveWifi(const String& ssid, const String& pass) {
    CredCache* c = cache();
    if (!ensureLoaded(c)) return false;
    return commit(c, c->token, ssid.c_str(), pass.c_str());
}

bool credentialsWrongDevice() {
    CredCache* c = cache();
    return ensureLoaded(c) && c->wrongDevice;
}

bool credentialsWriteFromNvs(const String& token, const String& ssid, const String& pass) {
    CredCache* c = cache();
    // Values longer than the file holds are refused, never truncated: a copy is
    // only made whole. NVS keeps the original.
    if (!c || token.length() > kObfPlainMax || ssid.length() > kCredentialsSsidMax ||
        pass.length() > kCredentialsPasswordMax)
        return false;
    if (!stateFsReady() || !ensureKey(c)) return false;
    CredCache next;
    std::memcpy(next.key, c->key, sizeof next.key);
    next.keyReady = true;
    next.loaded = true;
    std::snprintf(next.token, sizeof next.token, "%s", token.c_str());
    std::snprintf(next.ssid, sizeof next.ssid, "%s", ssid.c_str());
    std::snprintf(next.password, sizeof next.password, "%s", pass.c_str());
    const bool ok = writeFile(&next);
    // Either way the RAM copy is dropped: the next read comes from the card.
    invalidate(c);
    return ok;
}

bool devTokenReadNvsForMigration(String* token) {
    if (!token) return false;
    Preferences p;
    if (!nvsNamespaceExists(kNs) || !p.begin(kNs, true)) return false;
    const bool present = p.isKey(kKeyToken);
    if (present) *token = p.getString(kKeyToken, "");
    p.end();
    return present && !token->isEmpty();
}

}  // namespace kk
