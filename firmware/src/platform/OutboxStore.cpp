#include "platform/OutboxStore.h"

#include <Arduino.h>
#include <FS.h>

#include <cstring>

#include "platform/StateFs.h"
#include "wk/Crc32.h"

namespace kk {

namespace {
constexpr uint16_t kVersion = 1;
constexpr size_t kHeaderBytes = 16;
constexpr size_t kRecordBytes = 24;

void put16(uint8_t* p, uint16_t v) {
    p[0] = static_cast<uint8_t>(v);
    p[1] = static_cast<uint8_t>(v >> 8);
}
void put32(uint8_t* p, uint32_t v) {
    p[0] = static_cast<uint8_t>(v);
    p[1] = static_cast<uint8_t>(v >> 8);
    p[2] = static_cast<uint8_t>(v >> 16);
    p[3] = static_cast<uint8_t>(v >> 24);
}
uint16_t get16(const uint8_t* p) {
    return static_cast<uint16_t>(p[0] | (p[1] << 8));
}
uint32_t get32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}

bool parse(const uint8_t* bytes, size_t size, std::vector<OutboxItem>* out) {
    if (size < kHeaderBytes) return false;
    if (std::memcmp(bytes, "KKOB", 4) != 0) return false;
    if (get16(bytes + 4) != kVersion) return false;
    const uint16_t count = get16(bytes + 6);
    if (count > kOutboxMax) return false;
    if (size != kHeaderBytes + static_cast<size_t>(count) * kRecordBytes) return false;
    const uint32_t want = get32(bytes + 8);
    const uint32_t got = crc32(bytes + kHeaderBytes, size - kHeaderBytes);
    if (want != got) return false;
    out->clear();
    out->reserve(count);
    for (uint16_t i = 0; i < count; ++i) {
        const uint8_t* p = bytes + kHeaderBytes + static_cast<size_t>(i) * kRecordBytes;
        OutboxItem item;
        item.seq = get32(p);
        item.assignmentId = get32(p + 4);
        item.subjectId = get32(p + 8);
        item.incorrectMeaning = get16(p + 12);
        item.incorrectReading = get16(p + 14);
        item.createdAt = get32(p + 16);
        item.state = static_cast<OutboxState>(p[20]);
        item.attempts = p[21];
        item.httpCode = get16(p + 22);
        out->push_back(item);
    }
    return true;
}

bool writeAll(File& f, const uint8_t* data, size_t n) {
    return f.write(data, n) == n;
}
}  // namespace

bool outboxLoad(std::vector<OutboxItem>& items) {
    // Recovery order: a .tmp whose CRC checks is a complete save that was cut
    // before it was installed, so it is newer than the main file. Then the main
    // file, then .bak.
    constexpr size_t kMaxBytes = kHeaderBytes + kOutboxMax * kRecordBytes;
    std::vector<uint8_t> bytes;
    if (stateReadFile(kOutboxTmp, kHeaderBytes, kMaxBytes, &bytes) &&
        parse(bytes.data(), bytes.size(), &items)) {
        Serial.println("[outbox] recovered from .tmp");
    } else {
        bytes.clear();
        if (!stateReadFile(kOutboxPath, kHeaderBytes, kMaxBytes, &bytes) ||
            !parse(bytes.data(), bytes.size(), &items)) {
            bytes.clear();
            if (!stateReadFile(kOutboxBak, kHeaderBytes, kMaxBytes, &bytes) ||
                !parse(bytes.data(), bytes.size(), &items)) {
                items.clear();
                return false;
            }
            Serial.println("[outbox] recovered from .bak");
        }
    }
    Serial.printf("[outbox] loaded %u pending\n", static_cast<unsigned>(items.size()));
    return true;
}

bool outboxCheckBytes(const uint8_t* data, size_t size, size_t* records) {
    std::vector<OutboxItem> items;
    if (!parse(data, size, &items)) return false;
    if (records) *records = items.size();
    return true;
}

bool outboxSave(const std::vector<OutboxItem>& items) {
    if (items.size() > kOutboxMax) return false;
    stateEnsureDirs();
    const size_t n = items.size();
    std::vector<uint8_t> bytes(kHeaderBytes + n * kRecordBytes);
    std::memcpy(bytes.data(), "KKOB", 4);
    put16(bytes.data() + 4, kVersion);
    put16(bytes.data() + 6, static_cast<uint16_t>(n));
    for (size_t i = 0; i < n; ++i) {
        const OutboxItem& it = items[i];
        uint8_t* p = bytes.data() + kHeaderBytes + i * kRecordBytes;
        put32(p, it.seq);
        put32(p + 4, it.assignmentId);
        put32(p + 8, it.subjectId);
        put16(p + 12, it.incorrectMeaning);
        put16(p + 14, it.incorrectReading);
        put32(p + 16, it.createdAt);
        p[20] = static_cast<uint8_t>(it.state);
        p[21] = it.attempts;
        put16(p + 22, it.httpCode);  // bytes 22-23 were reserved in v1
    }
    put32(bytes.data() + 8, crc32(bytes.data() + kHeaderBytes, n * kRecordBytes));

    // "w" truncates a tmp left by a cut save. The new file is complete and closed
    // before stateReplace, so every cut point keeps either the old outbox or the
    // new one readable (outboxLoad reads .tmp first).
    File f = stateFs().open(kOutboxTmp, "w");
    if (!f) {
        stateNoteWriteFailure();
        return false;
    }
    const bool ok = writeAll(f, bytes.data(), bytes.size());
    f.close();
    if (!ok) {
        stateFs().remove(kOutboxTmp);
        stateNoteWriteFailure();
        return false;
    }
    if (!stateReplace(kOutboxTmp, kOutboxPath, kOutboxBak)) {
        stateNoteWriteFailure();
        return false;
    }
    return true;
}

}  // namespace kk
