#pragma once
// The WaniKani token and the saved Wi-Fi network (STO-03). Both live in
// /kanikey/credentials.json on the microSD card, obfuscated with the eFuse MAC
// (wk/Obfuscation; obfuscation, not encryption). The values are cached in RAM
// after the first card read; a save or clear rewrites the file and drops the
// cache. Without a mounted card nothing is read or saved, and saves return false.
//
// The token is never printed back.
#include <Arduino.h>

namespace kk {

class DevToken {
public:
    static String load();
    // False when the token is empty or longer than 128 bytes, when there is no
    // card, or when the write fails.
    static bool save(const String& token);
    // Removes the token from the card file; the saved network is kept.
    static void clear();
    static bool has();
};

// Credentials file access shared by DevToken and DevWifi (implemented in
// DevToken.cpp). Reads come from the RAM cache; they are empty or false when there
// is no card, no file, or the file was saved on another device.
bool credentialsWifi(String* ssid, String* pass);
// Writes the saved network, keeping the token. False without a card or on a
// failed write. The caller checks the lengths (DevWifi::saveCredentials).
bool credentialsSaveWifi(const String& ssid, const String& pass);
// True when the card file exists but does not decode with this device's key. The
// token and the network then count as absent until new credentials are saved.
bool credentialsWrongDevice();

// STO-04 migration only: reads the token from the pre-STO-03 NVS namespace
// "kanikey", key "token". Read-only; never called by normal operation. False when
// absent or empty.
bool devTokenReadNvsForMigration(String* token);

// STO-04 migration only: writes /kanikey/credentials.json from the token and Wi-Fi
// values read out of NVS, obfuscated with this device's key. Only for a card with
// no credentials file yet; the caller checks that. Values that do not fit are
// refused, not truncated. NVS is left as it is. False when the write fails.
bool credentialsWriteFromNvs(const String& token, const String& ssid, const String& pass);

}  // namespace kk
