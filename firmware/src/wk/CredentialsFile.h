#pragma once
// The credentials file on the card (STO-03): /kanikey/credentials.json.
//
//   {"version":1,"token_obf":"…","wifi":[{"ssid":"…","password_obf":"…"}]}
//
// Pure parse and serialize; no Arduino headers, so it is tested natively. The
// secrets are obfuscated with wk/Obfuscation (the caller supplies the key); the
// ssid is plain text. The platform layer (platform/DevToken) does the card I/O.
//
// A plaintext "token" or "password" field (never written by KaniKey) is read and
// flagged, so the platform saves the file again in the obfuscated form.
#include <cstddef>
#include <cstdint>

#include "wk/Obfuscation.h"

namespace kk {

constexpr size_t kCredentialsSsidMax = 32;
constexpr size_t kCredentialsPasswordMax = 63;
// The file is read whole; anything larger is malformed.
constexpr size_t kCredentialsFileMax = 2048;
// Worst case is about 390 bytes: a 172-character token, a 32-byte ssid of quotes
// or backslashes (each escapes to two bytes; control characters are refused), and
// an 88-character password. Output that does not fit is refused by
// credentialsFileWrite().
constexpr size_t kCredentialsFileBufferSize = 512;

enum class CredentialsFileState : uint8_t {
    Missing,    // no file (set by the caller; the parser never returns it)
    Ok,         // parsed; the content holds what the file decodes to
    Malformed,  // not JSON, not an object, version other than 1, or a bad field
    WrongKey,   // a secret does not decode with this key: saved on another device
};

// What a parsed file holds. Every field is empty unless its flag is set.
struct CredentialsContent {
    bool hasToken = false;
    char token[kObfPlainMax + 1] = {};
    bool hasWifi = false;
    char ssid[kCredentialsSsidMax + 1] = {};
    char password[kCredentialsPasswordMax + 1] = {};
    // A plaintext "token" or "password" was read: save the file again.
    bool legacyPlaintext = false;
};

// Parses `text` (`length` bytes) with the device key. The content is cleared
// first, and cleared again on Malformed or WrongKey, so a caller never sees a
// partial result. A wrong key on any secret makes the whole file WrongKey: the
// token and the network then count as absent. Only the first wifi entry is used.
CredentialsFileState credentialsFileParse(const char* text, size_t length, const uint8_t* key,
                                          size_t keyLength, CredentialsContent* out);

// The values to write. Null pointers are absent. The obfuscated texts come from
// obfuscate() and must be base64 text (no quotes or backslashes).
struct CredentialsWrite {
    const char* tokenObf = nullptr;     // "token_obf"; omitted when null
    const char* ssid = nullptr;         // plain text, escaped; omitted when null
    const char* passwordObf = nullptr;  // required when ssid is set
};

// Writes the whole document into `out` (`outSize` bytes, NUL-terminated) and
// returns its length, or 0 when the arguments are invalid or the output does not
// fit. The ssid must be 1 to kCredentialsSsidMax bytes.
size_t credentialsFileWrite(const CredentialsWrite& in, char* out, size_t outSize);

}  // namespace kk
