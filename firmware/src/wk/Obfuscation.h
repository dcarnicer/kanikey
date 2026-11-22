#pragma once
// Obfuscation for the credentials file (STO-03). This is NOT encryption: a
// fixed key XORed over the data is recovered by anyone who has the card and the
// key (the device's eFuse MAC is visible over the air). Its purposes are to keep
// the token and the Wi-Fi password out of a casual read of the card and to make a
// copy from another device fail to decode. Pure C++; the platform supplies the key.
//
// Layout of one obfuscated value: base64 of (check byte, plaintext bytes), where
// every byte of that block is XORed with key[i % keyLength] first. The check byte
// is CRC-8 of the plaintext, so a wrong key is reported (ObfResult::WrongKey)
// instead of returning garbage. A wrong key passes the check by chance once in
// 256 values.
#include <cstddef>
#include <cstdint>

namespace kk {

// Longest plaintext the codec takes (a WaniKani token is at most 128 bytes).
constexpr size_t kObfPlainMax = 128;
// Longest base64 text obfuscate() writes: base64 of kObfPlainMax + 1 bytes.
constexpr size_t kObfEncodedMax = 172;
// Key length on the device: the 6-byte eFuse MAC.
constexpr size_t kObfKeyBytes = 6;
// Longest key the functions accept.
constexpr size_t kObfKeyLimit = 16;

// Base64 text length (with padding, without the NUL) for `byteCount` bytes.
size_t base64EncodedLength(size_t byteCount);

// Standard base64 with '=' padding and a NUL. False when `out` is too small.
bool base64Encode(const uint8_t* in, size_t inLength, char* out, size_t outSize, size_t* written);

// Strict decode: the text must be a whole number of 4-character groups, '='
// only as the last one or two characters, and only the standard alphabet.
// False on anything else, on empty input, or when the output does not fit.
bool base64Decode(const char* in, size_t inLength, uint8_t* out, size_t outSize, size_t* written);

// CRC-8 (polynomial 0x07, initial value 0) of `length` bytes.
uint8_t obfCheckByte(const uint8_t* data, size_t length);

// Obfuscates `plain` (no NUL bytes, at most kObfPlainMax) with `key`. Writes the
// base64 text and a NUL into `out` and returns its length, or 0 when an argument
// is invalid or `out` is too small (outSize must be > the base64 length).
size_t obfuscate(const char* plain, size_t plainLength, const uint8_t* key, size_t keyLength,
                 char* out, size_t outSize);

enum class ObfResult : uint8_t {
    Ok,         // decoded; plain holds the text and a NUL
    Malformed,  // not base64, too long, empty, a NUL inside, or the output does not fit
    WrongKey,   // the check byte does not match: the value was made with another key
};

// Reverses obfuscate(). `plain` must hold at least plainSize bytes; `*plainLength`
// receives the text length (may be null).
ObfResult deobfuscate(const char* obf, size_t obfLength, const uint8_t* key, size_t keyLength,
                      char* plain, size_t plainSize, size_t* plainLength);

}  // namespace kk
