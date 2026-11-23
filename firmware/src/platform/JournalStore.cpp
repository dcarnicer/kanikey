#include "platform/JournalStore.h"

#include <Arduino.h>
#include <FS.h>

#include <algorithm>
#include <cstring>

#include "platform/StateFs.h"
#include "wk/Crc32.h"
#include "wk/StateRecover.h"

namespace kk {

namespace {
// Records move in 16-record chunks (256 B) for reads, rewrites and migration.
constexpr uint32_t kChunkRecords = 16;
constexpr size_t kChunkBytes = kChunkRecords * kJournalRecordBytes;

struct JournalState {
    bool open = false;
    // An append failed or the file ends in a torn record: rewrite it before the
    // next append so new records never follow a partial one.
    bool needsRewrite = false;
    uint32_t accountKey = 0;
    uint32_t base = 0;   // ordinal of record 0; a handle is ordinal + 1
    uint32_t count = 0;  // complete records in the file
};

JournalState gJournal;

bool readExact(File& file, uint8_t* data, size_t n) {
    size_t done = 0;
    while (done < n) {
        const int r = file.read(data + done, n - done);
        if (r <= 0) return false;
        done += static_cast<size_t>(r);
    }
    return true;
}

// Record i lives right after the header and the i records before it.
uint32_t recordOffset(uint32_t index) {
    return static_cast<uint32_t>(kJournalHeaderBytes) + index * static_cast<uint32_t>(kJournalRecordBytes);
}

bool writeHeader(File& file, uint32_t accountKey, uint32_t base) {
    uint8_t header[kJournalHeaderBytes];
    journalEncodeHeader(accountKey, base, header);
    return file.write(header, sizeof header) == sizeof header;
}

// After a cut between the two renames of stateReplace the journal may exist only
// as .tmp (or, on a repeated failure, only as .bak). Put it back as the main
// file and drop a tmp that is stale next to a main file. See journalRecoverChoice.
void recoverFiles() {
    fs::FS& fs = stateFs();
    const StateCopy copy =
        journalRecoverChoice(fs.exists(kJournalPath), fs.exists(kJournalTmp), fs.exists(kJournalBak));
    if (copy == StateCopy::Tmp && fs.rename(kJournalTmp, kJournalPath)) {
        Serial.println("[journal] recovered from .tmp");
    } else if (copy == StateCopy::Bak && fs.rename(kJournalBak, kJournalPath)) {
        Serial.println("[journal] recovered from .bak");
    }
    if (fs.exists(kJournalPath) && fs.exists(kJournalTmp)) fs.remove(kJournalTmp);
}

// Writes the header and records [drop, count) to kJournalTmp, then installs it
// over the journal with stateReplace. A power cut leaves the old file, or the
// new one in tmp, never a half-written journal (recoverFiles).
bool rewriteFile(uint32_t drop) {
    if (drop > gJournal.count) return false;
    stateEnsureDirs();
    File src = stateFs().open(kJournalPath, "r");
    if (!src) {
        stateNoteWriteFailure();
        return false;
    }
    File dst = stateFs().open(kJournalTmp, "w");
    bool ok = dst && writeHeader(dst, gJournal.accountKey, gJournal.base + drop);
    uint8_t chunk[kChunkBytes];
    uint32_t index = drop;
    uint32_t left = gJournal.count - drop;
    while (ok && left > 0) {
        const uint32_t n = std::min<uint32_t>(left, kChunkRecords);
        const size_t bytes = static_cast<size_t>(n) * kJournalRecordBytes;
        ok = src.seek(recordOffset(index)) && readExact(src, chunk, bytes) &&
             dst.write(chunk, bytes) == bytes;
        index += n;
        left -= n;
    }
    // Both files are closed before the install: FAT cannot rename an open file.
    src.close();
    if (dst) dst.close();
    if (!ok) {
        stateFs().remove(kJournalTmp);
        stateNoteWriteFailure();
        return false;
    }
    if (!stateReplace(kJournalTmp, kJournalPath, kJournalBak)) {
        stateNoteWriteFailure();
        return false;
    }
    gJournal.base += drop;
    gJournal.count -= drop;
    gJournal.needsRewrite = false;
    return true;
}

bool createJournal(uint32_t accountKey) {
    stateEnsureDirs();
    File file = stateFs().open(kJournalTmp, "w");
    const bool ok = file && writeHeader(file, accountKey, 0);
    if (file) file.close();
    if (!ok) {
        stateFs().remove(kJournalTmp);
        stateNoteWriteFailure();
        return false;
    }
    if (!stateReplace(kJournalTmp, kJournalPath, kJournalBak)) {
        stateNoteWriteFailure();
        return false;
    }
    gJournal = JournalState{};
    gJournal.open = true;
    gJournal.accountKey = accountKey;
    Serial.printf("[journal] created for account %08x\n", static_cast<unsigned>(accountKey));
    return true;
}

// Copies a v1 ring into a v2 file in review order (oldest first). Blocks whose
// CRC fails are skipped, as the v1 reader stopped at them. Runs once per file.
bool migrateV1(const JournalHeader& h, uint32_t accountKey) {
    if (h.perBlock != kJournalRecordsPerBlock || h.blocks != kJournalBlocks) return false;
    const uint32_t next = h.field16;
    const uint32_t count = h.field20;
    if (next >= kJournalMaxRecords || count > kJournalMaxRecords) return false;
    Serial.printf("[journal] migrating v1 file: %u records\n", static_cast<unsigned>(count));
    File src = stateFs().open(kJournalPath, "r");
    File dst = stateFs().open(kJournalTmp, "w");
    bool ok = src && dst && writeHeader(dst, accountKey, 0);
    uint8_t block[kJournalBlockBytes];
    uint8_t chunk[kChunkBytes];
    size_t fill = 0;
    uint32_t loaded = 0xFFFFFFFFu;
    bool blockOk = false;
    uint32_t written = 0;
    uint32_t skipped = 0;
    for (uint32_t i = 0; ok && i < count; ++i) {
        const uint32_t slot = journalV1OldestSlot(next, count, i);
        const uint32_t blockIndex = slot / static_cast<uint32_t>(kJournalRecordsPerBlock);
        if (blockIndex != loaded) {
            loaded = blockIndex;
            blockOk = src.seek(static_cast<uint32_t>(kJournalHeaderBytes) +
                               blockIndex * static_cast<uint32_t>(kJournalBlockBytes)) &&
                      readExact(src, block, sizeof block) && journalBlockValid(block);
            if (!blockOk) Serial.printf("[journal] v1 block %u unreadable; dropped\n",
                                        static_cast<unsigned>(blockIndex));
        }
        if (!blockOk) {
            ++skipped;
            continue;
        }
        const size_t inBlock = (slot % kJournalRecordsPerBlock) * kJournalRecordBytes;
        std::memcpy(chunk + fill, block + inBlock, kJournalRecordBytes);
        fill += kJournalRecordBytes;
        ++written;
        if (fill == kChunkBytes) {
            ok = dst.write(chunk, fill) == fill;
            fill = 0;
        }
    }
    if (ok && fill > 0) ok = dst.write(chunk, fill) == fill;
    if (src) src.close();
    if (dst) dst.close();
    if (!ok) {
        stateFs().remove(kJournalTmp);
        stateNoteWriteFailure();
        Serial.println("[journal] v1 migration failed");
        return false;
    }
    if (!stateReplace(kJournalTmp, kJournalPath, kJournalBak)) {
        stateNoteWriteFailure();
        Serial.println("[journal] v1 migration failed");
        return false;
    }
    gJournal = JournalState{};
    gJournal.open = true;
    gJournal.accountKey = accountKey;
    gJournal.count = written;
    Serial.printf("[journal] migrated to v2: %u records, %u skipped\n",
                  static_cast<unsigned>(written), static_cast<unsigned>(skipped));
    return true;
}
}  // namespace

bool journalOpen(uint32_t accountKey, bool create) {
    if (accountKey == 0) return false;
    if (gJournal.open && gJournal.accountKey == accountKey) return true;
    gJournal = JournalState{};
    recoverFiles();
    File file = stateFs().open(kJournalPath, "r");
    if (file) {
        uint8_t raw[kJournalHeaderBytes];
        JournalHeader header;
        const bool gotHeader =
            readExact(file, raw, sizeof raw) && journalDecodeHeader(raw, &header);
        const uint64_t bytes = file.size();
        file.close();
        if (gotHeader && header.accountKey == accountKey) {
            if (header.version == kJournalFormatV2) {
                gJournal.open = true;
                gJournal.accountKey = accountKey;
                gJournal.base = header.field16;
                gJournal.count = journalRecordsInFile(bytes);
                gJournal.needsRewrite = journalTornTail(bytes);
                Serial.printf("[journal] %u records\n", static_cast<unsigned>(gJournal.count));
                return true;
            }
            if (header.version == kJournalFormatV1 && migrateV1(header, accountKey)) return true;
        }
    }
    if (!create) return false;
    return createJournal(accountKey);
}

bool journalReady() { return gJournal.open; }
uint32_t journalCount() { return gJournal.open ? gJournal.count : 0; }

uint32_t journalAppend(const JournalRecord& record) {
    if (!gJournal.open) return 0;
    // A full file drops its oldest batch first (rare: once per kJournalMaxRecords -
    // kJournalKeepRecords reviews). A failed append or torn tail also rewrites.
    const uint32_t drop = journalCompactDrop(gJournal.count);
    if (drop > 0 || gJournal.needsRewrite) {
        const uint32_t started = millis();
        if (!rewriteFile(drop)) {
            Serial.println("[journal] rewrite failed");
            return 0;
        }
        Serial.printf("[journal] rewrote %u records, dropped %u, %u ms\n",
                      static_cast<unsigned>(gJournal.count), static_cast<unsigned>(drop),
                      static_cast<unsigned>(millis() - started));
    }
    uint8_t encoded[kJournalRecordBytes];
    journalEncodeRecord(record, encoded);
    // "a" writes at the end of the file, which is where record `count` belongs.
    // The size check refuses to append after anything unexpected (a torn tail
    // that was not detected): needsRewrite then repairs the file first.
    File file = stateFs().open(kJournalPath, "a");
    const bool sizeOk =
        file && file.size() == static_cast<size_t>(recordOffset(gJournal.count));
    const bool ok = sizeOk && file.write(encoded, sizeof encoded) == sizeof encoded;
    if (file) file.close();
    if (!ok) {
        gJournal.needsRewrite = true;
        stateNoteWriteFailure();
        Serial.println("[journal] append failed");
        return 0;
    }
    const uint32_t ordinal = gJournal.base + gJournal.count;
    ++gJournal.count;
    return ordinal + 1;
}

bool journalPatchSrsAfter(uint32_t handle, uint8_t stage) {
    if (!gJournal.open || handle == 0) return false;
    const uint32_t ordinal = handle - 1;
    // Handles of records a compaction dropped no longer exist.
    if (ordinal < gJournal.base || ordinal - gJournal.base >= gJournal.count) return false;
    const uint32_t index = ordinal - gJournal.base;
    // "r+" opens an existing file for in-place update (fopen semantics on the
    // VFS); a seek between the read and the write keeps the stdio stream valid.
    File file = stateFs().open(kJournalPath, "r+");
    if (!file) return false;
    uint8_t encoded[kJournalRecordBytes];
    JournalRecord record;
    bool ok = file.seek(recordOffset(index)) && readExact(file, encoded, sizeof encoded) &&
              journalDecodeRecord(encoded, &record);
    if (ok) {
        journalPatchSrsAfter(&record, stage);
        journalEncodeRecord(record, encoded);
        // Only bytes 12-13 (the SRS nibbles and flags) change.
        ok = file.seek(recordOffset(index) + 12) && file.write(encoded + 12, 2) == 2;
    }
    file.close();
    if (!ok) {
        stateNoteWriteFailure();
        Serial.println("[journal] SRS patch failed");
    }
    return ok;
}

// REV-13: mark one appended record withdrawn without touching its size or the
// rest of the flags byte. The override lives in byte 13 (bits 2, 5 and 6).
bool journalPatchOverride(uint32_t handle, char overrideValue) {
    if (!gJournal.open || handle == 0) return false;
    const uint32_t ordinal = handle - 1;
    if (ordinal < gJournal.base || ordinal - gJournal.base >= gJournal.count) return false;
    const uint32_t index = ordinal - gJournal.base;
    File file = stateFs().open(kJournalPath, "r+");
    if (!file) return false;
    uint8_t encoded[kJournalRecordBytes];
    JournalRecord record;
    bool ok = file.seek(recordOffset(index)) && readExact(file, encoded, sizeof encoded) &&
              journalDecodeRecord(encoded, &record);
    if (ok) {
        journalPatchOverride(&record, overrideValue);
        journalEncodeRecord(record, encoded);
        ok = file.seek(recordOffset(index) + 13) && file.write(encoded + 13, 1) == 1;
    }
    file.close();
    if (!ok) {
        stateNoteWriteFailure();
        Serial.println("[journal] override patch failed");
    }
    return ok;
}

bool journalReadAt(uint32_t index, JournalRecord* out) {
    if (!gJournal.open || index >= gJournal.count || !out) return false;
    File file = stateFs().open(kJournalPath, "r");
    if (!file) return false;
    uint8_t encoded[kJournalRecordBytes];
    const bool ok = file.seek(recordOffset(index)) && readExact(file, encoded, sizeof encoded) &&
                    journalDecodeRecord(encoded, out);
    file.close();
    return ok;
}

bool journalForEach(JournalVisitor visitor, void* user) {
    if (!gJournal.open || !visitor || gJournal.count == 0) return true;
    File file = stateFs().open(kJournalPath, "r");
    if (!file) return false;
    uint8_t chunk[kChunkBytes];
    bool ok = true;
    uint32_t index = 0;
    while (ok && index < gJournal.count) {
        const uint32_t n = std::min<uint32_t>(gJournal.count - index, kChunkRecords);
        ok = file.seek(recordOffset(index)) &&
             readExact(file, chunk, static_cast<size_t>(n) * kJournalRecordBytes);
        for (uint32_t i = 0; ok && i < n; ++i) {
            JournalRecord record;
            journalDecodeRecord(chunk + i * kJournalRecordBytes, &record);
            if (!visitor(record, user)) {
                file.close();
                return true;
            }
        }
        index += n;
    }
    file.close();
    return ok;
}

bool journalCheckFile(const uint8_t* header, size_t headerBytes, uint64_t fileBytes,
                      uint32_t* records) {
    if (!header || headerBytes != kJournalHeaderBytes || fileBytes < kJournalHeaderBytes) return false;
    JournalHeader h;
    if (!journalDecodeHeader(header, &h) || h.accountKey == 0) return false;
    uint32_t count = 0;
    if (h.version == kJournalFormatV1) {
        // The same layout checks as migrateV1.
        if (h.perBlock != kJournalRecordsPerBlock || h.blocks != kJournalBlocks) return false;
        if (h.field16 >= kJournalMaxRecords || h.field20 > kJournalMaxRecords) return false;
        count = h.field20;
    } else if (h.version == kJournalFormatV2) {
        count = journalRecordsInFile(fileBytes);
    } else {
        return false;
    }
    if (records) *records = count;
    return true;
}

void journalClear() {
    fs::FS& fs = stateFs();
    if (fs.exists(kJournalPath)) fs.remove(kJournalPath);
    if (fs.exists(kJournalTmp)) fs.remove(kJournalTmp);
    if (fs.exists(kJournalBak)) fs.remove(kJournalBak);
    gJournal = JournalState{};
    Serial.println("[journal] cleared");
}

}  // namespace kk
