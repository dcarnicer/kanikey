#include "platform/PracticeStore.h"

#include <Arduino.h>
#include <FS.h>

#include <ctime>

#include "platform/StateFs.h"

namespace kk {

namespace {
constexpr size_t kMinBytes = 20;
constexpr size_t kMaxBytes = 16 + kPracticePoolMax * 24 + 4;

uint32_t nowSeconds() {
    const uint32_t now = static_cast<uint32_t>(time(nullptr));
    return now >= 1700000000u ? now : 0;
}
}  // namespace

bool practicePoolLoad(uint32_t accountKey, std::vector<Assignment>* out) {
    if (!out || accountKey == 0) return false;
    // Recovery order: a complete .tmp (a save cut before its install), then the
    // main file, then .bak.
    const char* const paths[] = {kPracticeTmp, kPracticePath, kPracticeBak};
    std::vector<uint8_t> bytes;
    for (const char* path : paths) {
        if (!stateReadFile(path, kMinBytes, kMaxBytes, &bytes)) continue;
        if (!decodePracticePool(bytes.data(), bytes.size(), accountKey, out)) continue;
        if (path != kPracticePath) Serial.printf("[practice] recovered from %s\n", path);
        Serial.printf("[practice] pool loaded: %u assignments\n",
                      static_cast<unsigned>(out->size()));
        return true;
    }
    return false;
}

bool practicePoolSave(uint32_t accountKey, const std::vector<Assignment>& assignments) {
    std::vector<uint8_t> bytes;
    if (!encodePracticePool(assignments, accountKey, nowSeconds(), &bytes)) return false;
    stateEnsureDirs();
    File file = stateFs().open(kPracticeTmp, "w");
    if (!file) {
        stateNoteWriteFailure();
        return false;
    }
    const bool ok = file.write(bytes.data(), bytes.size()) == bytes.size();
    file.close();
    if (!ok) {
        stateFs().remove(kPracticeTmp);
        stateNoteWriteFailure();
        return false;
    }
    if (!stateReplace(kPracticeTmp, kPracticePath, kPracticeBak)) {
        stateNoteWriteFailure();
        return false;
    }
    Serial.printf("[practice] pool saved: %u assignments\n",
                  static_cast<unsigned>(assignments.size()));
    return true;
}

void practicePoolClear() {
    fs::FS& fs = stateFs();
    if (fs.exists(kPracticePath)) fs.remove(kPracticePath);
    if (fs.exists(kPracticeTmp)) fs.remove(kPracticeTmp);
    if (fs.exists(kPracticeBak)) fs.remove(kPracticeBak);
}

}  // namespace kk
