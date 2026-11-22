#include "platform/CriticalStore.h"

#include <Arduino.h>
#include <FS.h>

#include <ctime>

#include "platform/StateFs.h"

namespace kk {

namespace {
constexpr size_t kMinBytes = 20;
constexpr size_t kMaxBytes = 20 + 2000 * 8;

uint32_t nowSeconds() {
    const uint32_t now = static_cast<uint32_t>(time(nullptr));
    return now >= 1700000000u ? now : 0;
}
}  // namespace

bool criticalLoad(uint32_t accountKey, std::vector<CriticalItem>* out) {
    if (!out || accountKey == 0) return false;
    // Recovery order: a complete .tmp (a save cut before its install), then the
    // main file, then .bak.
    const char* const paths[] = {kCriticalTmp, kCriticalPath, kCriticalBak};
    std::vector<uint8_t> bytes;
    for (const char* path : paths) {
        if (!stateReadFile(path, kMinBytes, kMaxBytes, &bytes)) continue;
        if (!decodeCriticalList(bytes.data(), bytes.size(), accountKey, out)) continue;
        if (path != kCriticalPath) Serial.printf("[critical] recovered from %s\n", path);
        Serial.printf("[critical] loaded %u items\n", static_cast<unsigned>(out->size()));
        return true;
    }
    return false;
}

bool criticalCheckBytes(const uint8_t* data, size_t size, size_t* items) {
    // The account is read from the header; decodeCriticalList checks it against
    // the same value, so this only runs the store's own CRC and layout checks.
    if (!data || size < 12) return false;
    const uint32_t account = static_cast<uint32_t>(data[8]) | (static_cast<uint32_t>(data[9]) << 8) |
                             (static_cast<uint32_t>(data[10]) << 16) |
                             (static_cast<uint32_t>(data[11]) << 24);
    if (account == 0) return false;
    std::vector<CriticalItem> decoded;
    if (!decodeCriticalList(data, size, account, &decoded)) return false;
    if (items) *items = decoded.size();
    return true;
}

bool criticalSave(uint32_t accountKey, const std::vector<CriticalItem>& items) {
    std::vector<uint8_t> bytes;
    if (!encodeCriticalList(items, accountKey, nowSeconds(), &bytes)) return false;
    stateEnsureDirs();
    File file = stateFs().open(kCriticalTmp, "w");
    if (!file) {
        stateNoteWriteFailure();
        return false;
    }
    const bool ok = file.write(bytes.data(), bytes.size()) == bytes.size();
    file.close();
    if (!ok) {
        stateFs().remove(kCriticalTmp);
        stateNoteWriteFailure();
        return false;
    }
    if (!stateReplace(kCriticalTmp, kCriticalPath, kCriticalBak)) {
        stateNoteWriteFailure();
        return false;
    }
    Serial.printf("[critical] saved %u items\n", static_cast<unsigned>(items.size()));
    return true;
}

void criticalClear() {
    fs::FS& fs = stateFs();
    if (fs.exists(kCriticalPath)) fs.remove(kCriticalPath);
    if (fs.exists(kCriticalTmp)) fs.remove(kCriticalTmp);
    if (fs.exists(kCriticalBak)) fs.remove(kCriticalBak);
}

}  // namespace kk
