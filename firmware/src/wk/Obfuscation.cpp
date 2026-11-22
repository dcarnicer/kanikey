#include "wk/Obfuscation.h"

#include <cstring>

namespace kk {

namespace {

constexpr char kAlphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

// 0..63 for an alphabet character, -1 for anything else (including '=').
int sextet(char c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

bool validKey(const uint8_t* key, size_t keyLength) {
    return key && keyLength > 0 && keyLength <= kObfKeyLimit;
}

}  // namespace

size_t base64EncodedLength(size_t byteCount) { return 4 * ((byteCount + 2) / 3); }

bool base64Encode(const uint8_t* in, size_t inLength, char* out, size_t outSize, size_t* written) {
    if (!out || (!in && inLength > 0)) return false;
    if (outSize < base64EncodedLength(inLength) + 1) return false;
    size_t o = 0;
    for (size_t i = 0; i < inLength; i += 3) {
        const bool has1 = i + 1 < inLength;
        const bool has2 = i + 2 < inLength;
        const uint32_t v = (static_cast<uint32_t>(in[i]) << 16) |
                           (has1 ? static_cast<uint32_t>(in[i + 1]) << 8 : 0u) |
                           (has2 ? static_cast<uint32_t>(in[i + 2]) : 0u);
        out[o++] = kAlphabet[(v >> 18) & 63];
        out[o++] = kAlphabet[(v >> 12) & 63];
        out[o++] = has1 ? kAlphabet[(v >> 6) & 63] : '=';
        out[o++] = has2 ? kAlphabet[v & 63] : '=';
    }
    out[o] = '\0';
    if (written) *written = o;
    return true;
}

bool base64Decode(const char* in, size_t inLength, uint8_t* out, size_t outSize, size_t* written) {
    if (!in || !out || inLength == 0 || inLength % 4 != 0) return false;
    const size_t pad = (in[inLength - 1] == '=' ? 1u : 0u) + (in[inLength - 2] == '=' ? 1u : 0u);
    const size_t total = inLength / 4 * 3 - pad;
    if (total > outSize) return false;
    size_t o = 0;
    for (size_t i = 0; i < inLength; i += 4) {
        const bool last = i + 4 == inLength;
        uint32_t v = 0;
        for (size_t j = 0; j < 4; ++j) {
            const char c = in[i + j];
            if (c == '=') {
                // Only the last one or two characters of the last group may be '='.
                if (!last || j < 2 || (j == 2 && in[i + 3] != '=')) return false;
                v <<= 6;
                continue;
            }
            const int s = sextet(c);
            if (s < 0) return false;
            v = (v << 6) | static_cast<uint32_t>(s);
        }
        const size_t emit = last ? 3 - pad : 3;
        const uint8_t bytes[3] = {static_cast<uint8_t>(v >> 16), static_cast<uint8_t>(v >> 8),
                                  static_cast<uint8_t>(v)};
        for (size_t k = 0; k < emit; ++k) out[o++] = bytes[k];
    }
    if (written) *written = o;
    return true;
}

uint8_t obfCheckByte(const uint8_t* data, size_t length) {
    uint8_t crc = 0;
    for (size_t i = 0; i < length; ++i) {
        crc = static_cast<uint8_t>(crc ^ data[i]);
        for (int bit = 0; bit < 8; ++bit)
            crc = static_cast<uint8_t>((crc & 0x80) ? ((crc << 1) ^ 0x07) : (crc << 1));
    }
    return crc;
}

size_t obfuscate(const char* plain, size_t plainLength, const uint8_t* key, size_t keyLength,
                 char* out, size_t outSize) {
    if (!out || outSize == 0 || !validKey(key, keyLength)) return 0;
    if (!plain && plainLength > 0) return 0;
    if (plainLength > kObfPlainMax) return 0;
    for (size_t i = 0; i < plainLength; ++i)
        if (plain[i] == '\0') return 0;

    const uint8_t* bytes = reinterpret_cast<const uint8_t*>(plain);
    uint8_t block[kObfPlainMax + 1];
    const size_t n = plainLength + 1;
    block[0] = obfCheckByte(bytes, plainLength);
    if (plainLength) std::memcpy(block + 1, bytes, plainLength);
    for (size_t i = 0; i < n; ++i) block[i] ^= key[i % keyLength];

    size_t written = 0;
    if (!base64Encode(block, n, out, outSize, &written)) return 0;
    return written;
}

ObfResult deobfuscate(const char* obf, size_t obfLength, const uint8_t* key, size_t keyLength,
                      char* plain, size_t plainSize, size_t* plainLength) {
    if (!obf || !plain || plainSize == 0 || obfLength == 0 || obfLength > kObfEncodedMax)
        return ObfResult::Malformed;
    if (!validKey(key, keyLength)) return ObfResult::Malformed;

    uint8_t block[kObfPlainMax + 1];
    size_t n = 0;
    if (!base64Decode(obf, obfLength, block, sizeof block, &n) || n == 0)
        return ObfResult::Malformed;
    for (size_t i = 0; i < n; ++i) block[i] ^= key[i % keyLength];

    // The check byte comes before the size test: a wrong key gives a garbage
    // length, and that must read as WrongKey, not as a malformed value.
    const size_t length = n - 1;
    if (obfCheckByte(block + 1, length) != block[0]) return ObfResult::WrongKey;
    if (length + 1 > plainSize) return ObfResult::Malformed;
    for (size_t i = 0; i < length; ++i)
        if (block[1 + i] == '\0') return ObfResult::Malformed;

    if (length) std::memcpy(plain, block + 1, length);
    plain[length] = '\0';
    if (plainLength) *plainLength = length;
    return ObfResult::Ok;
}

}  // namespace kk
