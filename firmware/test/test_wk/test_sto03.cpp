// STO-03: the credentials file (wk/Obfuscation, wk/CredentialsFile). Obfuscation
// round trip, wrong-key detection, base64 padding and strictness, the 128-character
// token, the wifi array, legacy plaintext, malformed input, escaping and the buffer
// bound. Obfuscation is not encryption; these tests check the format only.
#include <unity.h>

#include <cstring>
#include <string>

#include "wk/CredentialsFile.h"
#include "wk/Obfuscation.h"

using namespace kk;

namespace {

// Stand-ins for the device key (the eFuse MAC): six bytes.
const uint8_t kKey[kObfKeyBytes] = {0x3a, 0x91, 0x5c, 0x07, 0xe2, 0x4d};
const uint8_t kOtherKey[kObfKeyBytes] = {0x3a, 0x91, 0x5c, 0x07, 0xe2, 0x4c};

// The obfuscated text of `plain`; asserts that the codec accepts it.
std::string obf(const std::string& plain, const uint8_t* key = kKey) {
    char out[kObfEncodedMax + 1];
    const size_t n = obfuscate(plain.data(), plain.size(), key, kObfKeyBytes, out, sizeof out);
    TEST_ASSERT_TRUE(n > 0);
    return std::string(out, n);
}

// Deobfuscates `text`; returns the state and the plaintext in `plain`.
ObfResult unobf(const std::string& text, std::string* plain, const uint8_t* key = kKey) {
    char out[kObfPlainMax + 1];
    size_t n = 0;
    const ObfResult r = deobfuscate(text.data(), text.size(), key, kObfKeyBytes, out, sizeof out, &n);
    if (r == ObfResult::Ok) *plain = std::string(out, n);
    return r;
}

CredentialsFileState parseWith(const std::string& text, CredentialsContent* content,
                               const uint8_t* key = kKey) {
    return credentialsFileParse(text.data(), text.size(), key, kObfKeyBytes, content);
}

// A serialized file for the given values; asserts that it fits.
std::string fileOf(const std::string& tokenObf, const std::string& ssid,
                   const std::string& passwordObf) {
    CredentialsWrite in;
    if (!tokenObf.empty()) in.tokenObf = tokenObf.c_str();
    if (!ssid.empty()) {
        in.ssid = ssid.c_str();
        in.passwordObf = passwordObf.c_str();
    }
    char out[kCredentialsFileBufferSize];
    const size_t n = credentialsFileWrite(in, out, sizeof out);
    TEST_ASSERT_TRUE(n > 0);
    return std::string(out, n);
}

}  // namespace

// ---------------------------------------------------------------- obfuscation

void test_sto03_obfuscate_round_trip() {
    const std::string plain = "abc123-token";
    const std::string text = obf(plain);
    TEST_ASSERT_TRUE(text.find("abc") == std::string::npos);  // not stored as plain text
    std::string back;
    TEST_ASSERT_EQUAL_INT(static_cast<int>(ObfResult::Ok), static_cast<int>(unobf(text, &back)));
    TEST_ASSERT_EQUAL_STRING(plain.c_str(), back.c_str());
}

void test_sto03_check_byte_is_crc8() {
    // CRC-8 (polynomial 0x07, initial 0) of "123456789" is 0xF4.
    const uint8_t digits[] = {'1', '2', '3', '4', '5', '6', '7', '8', '9'};
    TEST_ASSERT_EQUAL_HEX8(0xF4, obfCheckByte(digits, sizeof digits));
    TEST_ASSERT_EQUAL_HEX8(0x00, obfCheckByte(nullptr, 0));
}

void test_sto03_wrong_key_detected() {
    const std::string text = obf("secret-token");
    std::string back;
    TEST_ASSERT_EQUAL_INT(static_cast<int>(ObfResult::WrongKey),
                          static_cast<int>(unobf(text, &back, kOtherKey)));
    TEST_ASSERT_TRUE(back.empty());
    // Single-byte changes of the key are each detected.
    for (int i = 0; i < 64; ++i) {
        uint8_t key[kObfKeyBytes];
        std::memcpy(key, kKey, sizeof key);
        key[i % kObfKeyBytes] ^= static_cast<uint8_t>(i + 1);
        TEST_ASSERT_EQUAL_INT(static_cast<int>(ObfResult::WrongKey),
                              static_cast<int>(unobf(text, &back, key)));
    }
}

void test_sto03_empty_password_round_trip() {
    const std::string text = obf("");
    TEST_ASSERT_TRUE(text.size() >= 4);
    std::string back = "not cleared";
    TEST_ASSERT_EQUAL_INT(static_cast<int>(ObfResult::Ok), static_cast<int>(unobf(text, &back)));
    TEST_ASSERT_TRUE(back.empty());
}

void test_sto03_base64_padding_cases() {
    // Plaintext of 0, 1 and 2 bytes gives a 1, 2 and 3 byte block: two, one and no '='.
    const std::string none = obf("");
    const std::string one = obf("x");
    const std::string two = obf("xy");
    TEST_ASSERT_EQUAL_STRING("==", none.substr(none.size() - 2).c_str());
    TEST_ASSERT_EQUAL_CHAR('=', one.back());
    TEST_ASSERT_NOT_EQUAL('=', one[one.size() - 2]);
    TEST_ASSERT_EQUAL_UINT(4u, static_cast<unsigned>(none.size()));
    TEST_ASSERT_EQUAL_UINT(4u, static_cast<unsigned>(one.size()));
    TEST_ASSERT_EQUAL_UINT(4u, static_cast<unsigned>(two.size()));
    TEST_ASSERT_NOT_EQUAL('=', two.back());
    std::string back;
    TEST_ASSERT_EQUAL_INT(static_cast<int>(ObfResult::Ok), static_cast<int>(unobf(one, &back)));
    TEST_ASSERT_EQUAL_STRING("x", back.c_str());
    TEST_ASSERT_EQUAL_INT(static_cast<int>(ObfResult::Ok), static_cast<int>(unobf(two, &back)));
    TEST_ASSERT_EQUAL_STRING("xy", back.c_str());
}

void test_sto03_base64_rfc_vectors() {
    struct Vector {
        const char* plain;
        const char* text;
    };
    const Vector vectors[] = {
        {"", ""}, {"f", "Zg=="}, {"fo", "Zm8="}, {"foo", "Zm9v"},
        {"foob", "Zm9vYg=="}, {"fooba", "Zm9vYmE="}, {"foobar", "Zm9vYmFy"},
    };
    for (const Vector& v : vectors) {
        char out[16];
        size_t n = 0;
        const auto* in = reinterpret_cast<const uint8_t*>(v.plain);
        TEST_ASSERT_TRUE(base64Encode(in, std::strlen(v.plain), out, sizeof out, &n));
        TEST_ASSERT_EQUAL_STRING(v.text, out);
        TEST_ASSERT_EQUAL_UINT(std::strlen(v.text), n);
        if (*v.plain) {
            uint8_t back[16];
            size_t m = 0;
            TEST_ASSERT_TRUE(base64Decode(v.text, std::strlen(v.text), back, sizeof back, &m));
            TEST_ASSERT_EQUAL_UINT(std::strlen(v.plain), m);
            TEST_ASSERT_EQUAL_MEMORY(v.plain, back, m);
        }
    }
    // Every byte value survives a round trip.
    uint8_t all[256];
    for (int i = 0; i < 256; ++i) all[i] = static_cast<uint8_t>(i);
    char text[base64EncodedLength(256) + 1];
    size_t n = 0;
    TEST_ASSERT_TRUE(base64Encode(all, sizeof all, text, sizeof text, &n));
    uint8_t back[256];
    size_t m = 0;
    TEST_ASSERT_TRUE(base64Decode(text, n, back, sizeof back, &m));
    TEST_ASSERT_EQUAL_UINT(256u, m);
    TEST_ASSERT_EQUAL_MEMORY(all, back, sizeof all);
}

void test_sto03_base64_strict_decode_rejects() {
    uint8_t out[8];
    size_t n = 0;
    // Length not a multiple of four, empty, padding in the middle, '=' before the
    // last group, characters outside the alphabet, and output that does not fit.
    TEST_ASSERT_FALSE(base64Decode("Zg=", 3, out, sizeof out, &n));
    TEST_ASSERT_FALSE(base64Decode("", 0, out, sizeof out, &n));
    TEST_ASSERT_FALSE(base64Decode("Z=g=", 4, out, sizeof out, &n));
    TEST_ASSERT_FALSE(base64Decode("Zg==Zm8=", 8, out, sizeof out, &n));
    TEST_ASSERT_FALSE(base64Decode("Zg=A", 4, out, sizeof out, &n));
    TEST_ASSERT_FALSE(base64Decode("Z*9v", 4, out, sizeof out, &n));
    TEST_ASSERT_FALSE(base64Decode("Zm9v", 4, out, 2, &n));
    // Obfuscated text is refused too.
    std::string plain;
    TEST_ASSERT_EQUAL_INT(static_cast<int>(ObfResult::Malformed),
                          static_cast<int>(unobf("Zm9", &plain)));
    TEST_ASSERT_EQUAL_INT(static_cast<int>(ObfResult::Malformed),
                          static_cast<int>(unobf("", &plain)));
}

void test_sto03_token_128_chars_round_trip() {
    const std::string token(128, 'T');
    std::string mixed;
    for (int i = 0; i < 128; ++i) mixed.push_back(static_cast<char>('!' + (i * 7) % 90));
    for (const std::string& t : {token, mixed}) {
        const std::string text = obf(t);
        TEST_ASSERT_EQUAL_UINT(kObfEncodedMax, static_cast<unsigned>(text.size()));
        std::string back;
        TEST_ASSERT_EQUAL_INT(static_cast<int>(ObfResult::Ok), static_cast<int>(unobf(text, &back)));
        TEST_ASSERT_EQUAL_STRING(t.c_str(), back.c_str());
    }
    // 129 characters is refused.
    char out[kObfEncodedMax + 1];
    const std::string tooLong(129, 'T');
    TEST_ASSERT_EQUAL_UINT(0u, obfuscate(tooLong.data(), tooLong.size(), kKey, kObfKeyBytes, out,
                                         sizeof out));
}

void test_sto03_obfuscate_argument_bounds() {
    char out[kObfEncodedMax + 1];
    const std::string nul = std::string("a\0b", 3);
    TEST_ASSERT_EQUAL_UINT(0u, obfuscate(nul.data(), nul.size(), kKey, kObfKeyBytes, out, sizeof out));
    TEST_ASSERT_EQUAL_UINT(0u, obfuscate("x", 1, nullptr, kObfKeyBytes, out, sizeof out));
    TEST_ASSERT_EQUAL_UINT(0u, obfuscate("x", 1, kKey, 0, out, sizeof out));
    TEST_ASSERT_EQUAL_UINT(0u, obfuscate("x", 1, kKey, kObfKeyLimit + 1, out, sizeof out));
    TEST_ASSERT_EQUAL_UINT(0u, obfuscate("xyz", 3, kKey, kObfKeyBytes, out, 4));  // needs 9
    std::string plain;
    char back[kObfPlainMax + 1];
    size_t n = 0;
    // A correct value that does not fit the caller's buffer is Malformed.
    const std::string small = obf("xyz");
    TEST_ASSERT_EQUAL_INT(static_cast<int>(ObfResult::Malformed),
                          static_cast<int>(deobfuscate(small.data(), small.size(), kKey,
                                                       kObfKeyBytes, back, 2, &n)));
    TEST_ASSERT_EQUAL_INT(static_cast<int>(ObfResult::Malformed),
                          static_cast<int>(deobfuscate("Zm9v", 4, nullptr, kObfKeyBytes, back,
                                                       sizeof back, &n)));
}

// ---------------------------------------------------------------- credentials file

void test_sto03_file_round_trip() {
    const std::string token = "wk-token-0123456789";
    const std::string text = fileOf(obf(token), "Home \"5G\" \\ net", obf("a-long-password!"));
    CredentialsContent c;
    TEST_ASSERT_EQUAL_INT(static_cast<int>(CredentialsFileState::Ok),
                          static_cast<int>(parseWith(text, &c)));
    TEST_ASSERT_TRUE(c.hasToken);
    TEST_ASSERT_EQUAL_STRING(token.c_str(), c.token);
    TEST_ASSERT_TRUE(c.hasWifi);
    TEST_ASSERT_EQUAL_STRING("Home \"5G\" \\ net", c.ssid);
    TEST_ASSERT_EQUAL_STRING("a-long-password!", c.password);
    TEST_ASSERT_FALSE(c.legacyPlaintext);
}

void test_sto03_file_without_wifi_array() {
    const std::string text =
        "{\"version\":1,\"token_obf\":\"" + obf("only-token") + "\"}";
    CredentialsContent c;
    TEST_ASSERT_EQUAL_INT(static_cast<int>(CredentialsFileState::Ok),
                          static_cast<int>(parseWith(text, &c)));
    TEST_ASSERT_TRUE(c.hasToken);
    TEST_ASSERT_EQUAL_STRING("only-token", c.token);
    TEST_ASSERT_FALSE(c.hasWifi);
    TEST_ASSERT_EQUAL_UINT(0u, std::strlen(c.ssid));

    // An empty wifi array is the same as none.
    const std::string empty = "{\"version\":1,\"wifi\":[]}";
    CredentialsContent d;
    TEST_ASSERT_EQUAL_INT(static_cast<int>(CredentialsFileState::Ok),
                          static_cast<int>(parseWith(empty, &d)));
    TEST_ASSERT_FALSE(d.hasWifi);
    TEST_ASSERT_FALSE(d.hasToken);
}

void test_sto03_legacy_plaintext_flagged() {
    const std::string text =
        "{\"version\":1,\"token\":\"plain-token\","
        "\"wifi\":[{\"ssid\":\"home\",\"password\":\"plain-pass\"}]}";
    CredentialsContent c;
    TEST_ASSERT_EQUAL_INT(static_cast<int>(CredentialsFileState::Ok),
                          static_cast<int>(parseWith(text, &c)));
    TEST_ASSERT_TRUE(c.hasToken);
    TEST_ASSERT_EQUAL_STRING("plain-token", c.token);
    TEST_ASSERT_TRUE(c.hasWifi);
    TEST_ASSERT_EQUAL_STRING("home", c.ssid);
    TEST_ASSERT_EQUAL_STRING("plain-pass", c.password);
    TEST_ASSERT_TRUE(c.legacyPlaintext);

    // A plaintext token over the maximum is dropped, not read.
    const std::string longToken = "{\"version\":1,\"token\":\"" + std::string(129, 'k') + "\"}";
    CredentialsContent d;
    TEST_ASSERT_EQUAL_INT(static_cast<int>(CredentialsFileState::Ok),
                          static_cast<int>(parseWith(longToken, &d)));
    TEST_ASSERT_FALSE(d.hasToken);
    TEST_ASSERT_FALSE(d.legacyPlaintext);
}

void test_sto03_malformed_file() {
    const std::string bad[] = {
        "",
        "{",
        "[]",
        "{\"version\":2}",
        "{\"token_obf\":\"AA==\"}",                              // no version
        "{\"version\":1,\"token_obf\":7}",                       // wrong type
        "{\"version\":1,\"token_obf\":\"A*==\"}",                // not base64
        "{\"version\":1,\"wifi\":{}}",                           // not an array
        "{\"version\":1,\"wifi\":[1]}",                          // entry not an object
        "{\"version\":1,\"wifi\":[{\"password_obf\":\"AA==\"}]}",  // no ssid
        "{\"version\":1,\"wifi\":[{\"ssid\":\"\"}]}",            // empty ssid
        "{\"version\":1,\"wifi\":[{\"ssid\":\"a\\u0001b\"}]}",   // control character
        "{\"version\":1,\"wifi\":[{\"ssid\":\"x\",\"password_obf\":5}]}",
    };
    for (const std::string& text : bad) {
        CredentialsContent c;
        c.hasToken = true;  // must be cleared by the parser
        TEST_ASSERT_EQUAL_INT_MESSAGE(static_cast<int>(CredentialsFileState::Malformed),
                                      static_cast<int>(parseWith(text, &c)), text.c_str());
        TEST_ASSERT_FALSE(c.hasToken);
        TEST_ASSERT_FALSE(c.hasWifi);
    }
}

void test_sto03_wrong_key_file_is_wrong_key() {
    const std::string text = fileOf(obf("token-a"), "net", obf("pass-word-1"));
    CredentialsContent c;
    TEST_ASSERT_EQUAL_INT(static_cast<int>(CredentialsFileState::WrongKey),
                          static_cast<int>(parseWith(text, &c, kOtherKey)));
    // The values do not leak out: the token and the network count as absent.
    TEST_ASSERT_FALSE(c.hasToken);
    TEST_ASSERT_FALSE(c.hasWifi);
    TEST_ASSERT_EQUAL_UINT(0u, std::strlen(c.token));
    TEST_ASSERT_EQUAL_UINT(0u, std::strlen(c.password));
    // The same file with the right key still parses.
    TEST_ASSERT_EQUAL_INT(static_cast<int>(CredentialsFileState::Ok),
                          static_cast<int>(parseWith(text, &c, kKey)));
}

void test_sto03_escaped_ssid_quote_backslash() {
    const std::string ssid = "a\"b\\c\"";
    const std::string text = fileOf(obf("t"), ssid, obf("password1"));
    TEST_ASSERT_NOT_EQUAL(std::string::npos, text.find("a\\\"b\\\\c\\\""));
    CredentialsContent c;
    TEST_ASSERT_EQUAL_INT(static_cast<int>(CredentialsFileState::Ok),
                          static_cast<int>(parseWith(text, &c)));
    TEST_ASSERT_EQUAL_STRING(ssid.c_str(), c.ssid);
    TEST_ASSERT_EQUAL_STRING("password1", c.password);
}

void test_sto03_serialize_buffer_bound() {
    // The worst case the device can write: a 128-character token, a 32-byte ssid of
    // quotes (each escapes to two bytes) and a 63-character password.
    const std::string token(128, 'T');
    const std::string ssid(32, '"');
    const std::string password(63, 'p');
    CredentialsWrite in;
    const std::string tokenObf = obf(token);
    const std::string passObf = obf(password);
    in.tokenObf = tokenObf.c_str();
    in.ssid = ssid.c_str();
    in.passwordObf = passObf.c_str();

    char out[kCredentialsFileBufferSize];
    const size_t n = credentialsFileWrite(in, out, sizeof out);
    TEST_ASSERT_TRUE(n > 0);
    TEST_ASSERT_TRUE(n < kCredentialsFileBufferSize);
    TEST_ASSERT_TRUE(n < kCredentialsFileMax);
    // The output is exactly as long as its text: one byte less does not fit.
    char exact[kCredentialsFileBufferSize];
    TEST_ASSERT_EQUAL_UINT(n, credentialsFileWrite(in, exact, n + 1));
    TEST_ASSERT_EQUAL_UINT(0u, credentialsFileWrite(in, exact, n));
    // The result parses back to the same values.
    CredentialsContent c;
    TEST_ASSERT_EQUAL_INT(static_cast<int>(CredentialsFileState::Ok),
                          static_cast<int>(parseWith(std::string(out, n), &c)));
    TEST_ASSERT_EQUAL_STRING(token.c_str(), c.token);
    TEST_ASSERT_EQUAL_STRING(ssid.c_str(), c.ssid);
    TEST_ASSERT_EQUAL_STRING(password.c_str(), c.password);
}

void test_sto03_serialize_rejects_bad_input() {
    char out[kCredentialsFileBufferSize];
    const std::string obfText = obf("x");

    CredentialsWrite noPassword;
    const std::string ssid = "net";
    noPassword.ssid = ssid.c_str();  // a network needs its password text
    TEST_ASSERT_EQUAL_UINT(0u, credentialsFileWrite(noPassword, out, sizeof out));

    CredentialsWrite emptySsid;
    const std::string empty = "";
    emptySsid.ssid = empty.c_str();
    emptySsid.passwordObf = obfText.c_str();
    TEST_ASSERT_EQUAL_UINT(0u, credentialsFileWrite(emptySsid, out, sizeof out));

    const std::string longSsid(kCredentialsSsidMax + 1, 'n');
    CredentialsWrite longWrite;
    longWrite.ssid = longSsid.c_str();
    longWrite.passwordObf = obfText.c_str();
    TEST_ASSERT_EQUAL_UINT(0u, credentialsFileWrite(longWrite, out, sizeof out));

    CredentialsWrite badToken;
    const std::string notBase64 = "tok en";
    badToken.tokenObf = notBase64.c_str();
    TEST_ASSERT_EQUAL_UINT(0u, credentialsFileWrite(badToken, out, sizeof out));

    CredentialsWrite ok;
    ok.tokenObf = obfText.c_str();
    TEST_ASSERT_EQUAL_UINT(0u, credentialsFileWrite(ok, nullptr, sizeof out));
    TEST_ASSERT_EQUAL_UINT(0u, credentialsFileWrite(ok, out, 0));
    // An empty document (both values absent) is valid JSON with the version only.
    CredentialsWrite none;
    const size_t n = credentialsFileWrite(none, out, sizeof out);
    TEST_ASSERT_EQUAL_STRING("{\"version\":1}", out);
    TEST_ASSERT_EQUAL_UINT(13u, n);
}

void run_sto03_tests() {
    RUN_TEST(test_sto03_obfuscate_round_trip);
    RUN_TEST(test_sto03_check_byte_is_crc8);
    RUN_TEST(test_sto03_wrong_key_detected);
    RUN_TEST(test_sto03_empty_password_round_trip);
    RUN_TEST(test_sto03_base64_padding_cases);
    RUN_TEST(test_sto03_base64_rfc_vectors);
    RUN_TEST(test_sto03_base64_strict_decode_rejects);
    RUN_TEST(test_sto03_token_128_chars_round_trip);
    RUN_TEST(test_sto03_obfuscate_argument_bounds);
    RUN_TEST(test_sto03_file_round_trip);
    RUN_TEST(test_sto03_file_without_wifi_array);
    RUN_TEST(test_sto03_legacy_plaintext_flagged);
    RUN_TEST(test_sto03_malformed_file);
    RUN_TEST(test_sto03_wrong_key_file_is_wrong_key);
    RUN_TEST(test_sto03_escaped_ssid_quote_backslash);
    RUN_TEST(test_sto03_serialize_buffer_bound);
    RUN_TEST(test_sto03_serialize_rejects_bad_input);
}
