#include "platform/StateMigration.h"

#include <Arduino.h>
#include <FS.h>
#include <LittleFS.h>
#include <esp_partition.h>
#include <nvs.h>
#include <time.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "Version.h"
#include "platform/CacheStore.h"
#include "platform/CriticalStore.h"
#include "platform/DevToken.h"
#include "platform/DevWifi.h"
#include "platform/DeviceSettings.h"
#include "platform/JournalStore.h"
#include "platform/NvsQuiet.h"
#include "platform/OutboxStore.h"
#include "platform/PracticeStore.h"
#include "platform/StateFs.h"
#include "wk/Journal.h"
#include "wk/MigrationPlan.h"

namespace kk {
namespace {

// Paths of the pre-STO-01 files, relative to the LittleFS root (the old stores
// wrote under /state).
constexpr const char* kMarkerPath = "/kanikey/state/migrated.txt";
// Copy buffer: 512 B on the stack keeps the setup stack small.
constexpr size_t kChunkBytes = 512;
// Upper bound for a whole-file read. A larger file fails its check; the stores
// read their own files with the same kind of bound.
constexpr size_t kMaxWholeBytes = 256 * 1024;
// Earlier than this the clock was never set (no SNTP sync), so no date is shown.
constexpr time_t kClockSetAfter = 1700000000;

// Candidate slots, in the order of the MigrationCandidate values they hold.
constexpr size_t kTmpSlot = 0;
constexpr size_t kMainSlot = 1;
constexpr size_t kBakSlot = 2;

using ByteCheck = bool (*)(const uint8_t*, size_t, size_t*);

struct StateSpec {
    MigrationStore store;
    const char* name;  // log and marker name
    const char* unit;  // log unit for the record count
    // Card files (StateFs.h).
    const char* cardMain;
    const char* cardTmp;
    const char* cardBak;
    // LittleFS files (before STO-01).
    const char* oldMain;
    const char* oldTmp;
    const char* oldBak;
    // The store's own format check on a whole file image. The journal has none:
    // it is checked from its header and size (journalCheckFile).
    ByteCheck check;
};

const StateSpec kStores[] = {
    {MigrationStore::Outbox, "outbox", "records", kOutboxPath, kOutboxTmp, kOutboxBak,
     "/state/outbox.bin", "/state/outbox.tmp", "/state/outbox.bak", outboxCheckBytes},
    {MigrationStore::Cache, "cache", "assignments", kCachePath, kCacheTmp, kCacheBak,
     "/state/cache.bin", "/state/cache.tmp", "/state/cache.bak", cacheCheckSnapshotBytes},
    {MigrationStore::Journal, "journal", "records", kJournalPath, kJournalTmp, kJournalBak,
     "/state/journal.bin", "/state/journal.tmp", "/state/journal.bak", nullptr},
    {MigrationStore::Critical, "critical", "items", kCriticalPath, kCriticalTmp, kCriticalBak,
     "/state/critical.bin", "/state/critical.tmp", "/state/critical.bak", criticalCheckBytes},
    {MigrationStore::Practice, "practice", "assignments", kPracticePath, kPracticeTmp,
     kPracticeBak, "/state/practice.bin", "/state/practice.tmp", "/state/practice.bak",
     practicePoolCheckBytes},
};

// True when the LittleFS (`spiffs`) partition's first two 4 KB blocks (where
// LittleFS keeps its superblock pair) are fully erased: it was never written, so
// there is nothing to migrate. Read in small chunks to keep the stack low.
bool littleFsPartitionBlank() {
    const esp_partition_t* part = esp_partition_find_first(
        ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_SPIFFS, "spiffs");
    if (!part || part->size < 8192) return true;
    uint8_t buf[256];
    for (uint32_t off = 0; off < 8192; off += sizeof buf) {
        if (esp_partition_read(part, off, buf, sizeof buf) != ESP_OK) return false;
        for (uint8_t b : buf)
            if (b != 0xFF) return false;
    }
    return true;
}

// Reads a whole file. False when it is missing, empty, too large or short.
bool readWhole(fs::FS& fs, const char* path, std::vector<uint8_t>* out) {
    if (!fs.exists(path)) return false;
    File f = fs.open(path, "r");
    if (!f) return false;
    const size_t size = f.size();
    if (size == 0 || size > kMaxWholeBytes) {
        f.close();
        return false;
    }
    out->resize(size);
    size_t got = 0;
    while (got < size) {
        const int n = f.read(out->data() + got, size - got);
        if (n <= 0) break;
        got += static_cast<size_t>(n);
    }
    f.close();
    if (got != size) {
        out->clear();
        return false;
    }
    return true;
}

// Reads exactly n bytes into buf. False on a short read.
bool readExactly(File& f, uint8_t* buf, size_t n) {
    size_t got = 0;
    while (got < n) {
        const int r = f.read(buf + got, n - got);
        if (r <= 0) return false;
        got += static_cast<size_t>(r);
    }
    return true;
}

// Streams src to dst in small blocks. Both files are closed before returning.
bool copyFile(fs::FS& src, const char* srcPath, fs::FS& dst, const char* dstPath) {
    File in = src.open(srcPath, "r");
    if (!in) return false;
    File out = dst.open(dstPath, "w");
    if (!out) {
        in.close();
        return false;
    }
    uint8_t buf[kChunkBytes];
    bool ok = true;
    for (;;) {
        const size_t left = in.size() > in.position() ? in.size() - in.position() : 0;
        if (left == 0) break;
        const size_t n = std::min(left, sizeof buf);
        if (!readExactly(in, buf, n) || out.write(buf, n) != n) {
            ok = false;
            break;
        }
    }
    in.close();
    out.close();
    return ok;
}

// Byte-compares two files of equal size, streaming. Both are closed on return.
bool sameBytes(fs::FS& a, const char* pathA, fs::FS& b, const char* pathB) {
    File fa = a.open(pathA, "r");
    File fb = b.open(pathB, "r");
    bool same = fa && fb && fa.size() == fb.size();
    uint8_t ba[kChunkBytes];
    uint8_t bb[kChunkBytes];
    size_t left = same ? fa.size() : 0;
    while (same && left > 0) {
        const size_t n = std::min(left, sizeof ba);
        same = readExactly(fa, ba, n) && readExactly(fb, bb, n) && std::memcmp(ba, bb, n) == 0;
        left -= n;
    }
    if (fa) fa.close();
    if (fb) fb.close();
    return same;
}

// The store's own check on one file: the whole image for most stores, the header
// and size for the journal. `count` receives the record count when not null.
bool checkFile(fs::FS& fs, const StateSpec& spec, const char* path, size_t* count) {
    if (spec.store == MigrationStore::Journal) {
        File f = fs.open(path, "r");
        if (!f) return false;
        uint8_t header[kJournalHeaderBytes];
        const uint64_t size = f.size();
        const bool got = readExactly(f, header, sizeof header);
        f.close();
        uint32_t records = 0;
        if (!got || !journalCheckFile(header, sizeof header, size, &records)) return false;
        if (count) *count = records;
        return true;
    }
    std::vector<uint8_t> bytes;
    if (!readWhole(fs, path, &bytes)) return false;
    return spec.check(bytes.data(), bytes.size(), count);
}

// The LittleFS path of a candidate slot (tmp, main, bak).
const char* oldPath(const StateSpec& spec, size_t slot) {
    if (slot == kTmpSlot) return spec.oldTmp;
    if (slot == kMainSlot) return spec.oldMain;
    return spec.oldBak;
}

size_t slotOf(MigrationCandidate c) {
    if (c == MigrationCandidate::Tmp) return kTmpSlot;
    if (c == MigrationCandidate::Main) return kMainSlot;
    return kBakSlot;
}

// Deletes the LittleFS copies of a store once the card has its file. A failed
// delete is logged; the card copy is used from then on, so nothing else follows.
void removeOld(const StateSpec& spec) {
    fs::FS& lfs = LittleFS;
    const char* const paths[] = {spec.oldMain, spec.oldTmp, spec.oldBak};
    for (const char* path : paths) {
        if (lfs.exists(path) && !lfs.remove(path))
            Serial.printf("[sto] could not delete %s (the card copy is in use)\n", path);
    }
}

// Copies one LittleFS file to the card through its .tmp, verifies it, and installs
// it. The LittleFS source is kept on any failure; it is deleted only after the
// install.
bool moveStore(const StateSpec& spec, const char* source, size_t* count) {
    fs::FS& card = stateFs();
    fs::FS& lfs = LittleFS;
    const char* tmp = spec.cardTmp;
    auto fail = [&](const char* why) {
        if (card.exists(tmp)) card.remove(tmp);
        stateNoteWriteFailure();
        Serial.printf("[sto] %s not moved: %s; internal copy kept\n", spec.name, why);
        return false;
    };
    if (card.exists(tmp)) card.remove(tmp);
    if (!copyFile(lfs, source, card, tmp)) return fail("copy to the card failed");
    if (!sameBytes(lfs, source, card, tmp)) return fail("the card copy differs from the source");
    size_t records = 0;
    if (!checkFile(card, spec, tmp, &records)) return fail("the card copy fails its check");
    if (!stateReplace(tmp, spec.cardMain, spec.cardBak)) return fail("the card install failed");
    removeOld(spec);
    *count = records;
    return true;
}

// Migrates one state store (move semantics). See migrationStateAction.
void migrateStore(const StateSpec& spec, bool lfsReadable, StateMigrationReport* report,
                  std::vector<const char*>* moved) {
    fs::FS& lfs = LittleFS;
    const bool cardHasMain = stateFs().exists(spec.cardMain);
    if (!lfsReadable) {
        if (!cardHasMain) Serial.printf("[sto] %s: no internal copy read; nothing moved\n", spec.name);
        return;
    }

    // Slots: tmp, main, bak. Existence for all; validity only when the card lacks
    // the file (then the card wins and nothing is read).
    bool exists[3] = {false, false, false};
    bool valid[3] = {false, false, false};
    size_t records[3] = {0, 0, 0};
    bool anyExists = false;
    for (size_t slot = 0; slot < 3; ++slot) {
        exists[slot] = lfs.exists(oldPath(spec, slot));
        anyExists = anyExists || exists[slot];
    }
    if (!cardHasMain) {
        for (size_t slot = 0; slot < 3; ++slot)
            if (exists[slot]) valid[slot] = checkFile(lfs, spec, oldPath(spec, slot), &records[slot]);
    }
    const MigrationCandidate pick =
        migrationPickSource(spec.store, valid[kTmpSlot], valid[kMainSlot], valid[kBakSlot]);
    const MigrationAction action = migrationStateAction(cardHasMain, anyExists, pick != MigrationCandidate::None);

    if (action == MigrationAction::Skip) {
        if (anyExists) Serial.printf("[sto] %s: card file kept; internal copy left alone\n", spec.name);
        return;
    }
    if (action == MigrationAction::KeepAndWarn) {
        Serial.printf("[sto] %s: internal copy fails its check; kept, not moved\n", spec.name);
        return;
    }
    if (action != MigrationAction::Move) return;

    size_t count = records[slotOf(pick)];
    if (!moveStore(spec, oldPath(spec, slotOf(pick)), &count)) {
        if (spec.store == MigrationStore::Outbox) report->outboxFailed = true;
        return;
    }
    Serial.printf("[sto] migrated %s: %u %s\n", spec.name, static_cast<unsigned>(count), spec.unit);
    moved->push_back(spec.name);
    report->anyChange = true;
    if (spec.store == MigrationStore::Outbox) report->outboxMoved = true;
}

// The NVS marker (migrationMarkNvsDone): once set, the settings and credentials
// steps do not read NVS again. The old values themselves stay in NVS, for a
// rollback to a firmware that still reads them.
constexpr const char* kNvsMarkerNs = "kk_sto";
constexpr const char* kNvsMarkerKey = "nvs_done";

bool nvsMigrationDone() {
    if (!nvsNamespaceExists(kNvsMarkerNs)) return false;
    nvs_handle_t handle;
    if (nvs_open(kNvsMarkerNs, NVS_READONLY, &handle) != ESP_OK) return false;
    uint8_t value = 0;
    const bool done = nvs_get_u8(handle, kNvsMarkerKey, &value) == ESP_OK && value == 1;
    nvs_close(handle);
    return done;
}

void markNvsMigrationDone() {
    nvs_handle_t handle;
    if (nvs_open(kNvsMarkerNs, NVS_READWRITE, &handle) != ESP_OK) {
        Serial.println("[sto] NVS marker not written; NVS is read again next mount");
        return;
    }
    const bool ok = nvs_set_u8(handle, kNvsMarkerKey, 1) == ESP_OK && nvs_commit(handle) == ESP_OK;
    nvs_close(handle);
    Serial.println(ok ? "[sto] NVS marked migrated: not read again"
                      : "[sto] NVS marker not written; NVS is read again next mount");
}

// Settings (copy semantics): NVS values are written to the card only when the card
// has no settings file. Returns false only when a copy was due and failed;
// *nvsHas reports whether NVS holds settings.
bool migrateSettings(StateMigrationReport* report, std::vector<const char*>* copied,
                     bool* nvsHasOut) {
    const bool cardHasFile = stateFs().exists(kSettingsPath);
    const bool nvsHas = settingsNvsHasValues();
    *nvsHasOut = nvsHas;
    const MigrationAction action = migrationCopyAction(cardHasFile, nvsHas);
    if (action == MigrationAction::Skip) {
        if (nvsHas) Serial.println("[sto] settings: card file kept; NVS values left alone");
        return true;
    }
    if (action != MigrationAction::Copy) return true;
    SettingsCache cache;
    String rule;
    String name;
    if (!settingsReadNvsForMigration(&cache, &rule, &name) ||
        !settingsWriteCardFileFrom(cache, rule, name)) {
        Serial.println("[sto] settings not copied; NVS kept");
        return false;
    }
    Serial.println("[sto] migrated settings: copied from NVS");
    copied->push_back("settings");
    report->anyChange = true;
    return true;
}

// Credentials (copy semantics): the token and the saved network are written
// obfuscated when the card has no credentials file. Values are never logged.
// Returns false only when a copy was due and failed; *nvsHas as above.
bool migrateCredentials(StateMigrationReport* report, std::vector<const char*>* copied,
                        bool* nvsHasOut) {
    const bool cardHasFile = stateFs().exists(kCredentialsPath);
    String token;
    String ssid;
    String pass;
    const bool hasToken = devTokenReadNvsForMigration(&token);
    const bool hasWifi = devWifiReadNvsForMigration(&ssid, &pass);
    if (!hasWifi) {
        ssid = String();
        pass = String();
    }
    const bool nvsHas = hasToken || hasWifi;
    *nvsHasOut = nvsHas;
    const MigrationAction action = migrationCopyAction(cardHasFile, nvsHas);
    if (action == MigrationAction::Skip) {
        if (nvsHas) Serial.println("[sto] credentials: card file kept; NVS values left alone");
        return true;
    }
    if (action != MigrationAction::Copy) return true;
    // ssid and pass were cleared above when no Wi-Fi value exists.
    if (!credentialsWriteFromNvs(token, ssid, pass)) {
        Serial.println("[sto] credentials not copied; NVS kept");
        return false;
    }
    Serial.printf("[sto] migrated credentials: %s%s%s copied from NVS\n", hasToken ? "token" : "",
                  hasToken && hasWifi ? " and " : "", hasWifi ? "Wi-Fi network" : "");
    copied->push_back("credentials");
    report->anyChange = true;
    return true;
}

// Informational marker (nothing reads it): when, which firmware and what moved.
void writeMarker(const std::vector<const char*>& items) {
    char when[40] = "clock not set";
    const time_t now = time(nullptr);
    if (now >= kClockSetAfter) {
        struct tm utc;
        gmtime_r(&now, &utc);
        strftime(when, sizeof when, "%Y-%m-%dT%H:%M:%SZ", &utc);
    }
    std::string body = std::string("date ") + when + "\nfirmware " + kFirmwareVersion + "\nmoved";
    for (const char* item : items) {
        body += ' ';
        body += item;
    }
    body += '\n';
    File f = stateFs().open(kMarkerPath, "w");
    if (!f) return;
    f.write(reinterpret_cast<const uint8_t*>(body.data()), body.size());
    f.close();
}

}  // namespace

bool stateMigrateOnMount(StateMigrationReport* report) {
    if (!report) return false;
    *report = StateMigrationReport{};
    if (!stateFsReady()) {
        Serial.println("[sto] no card state store: migration waits for the card");
        return false;
    }

    // LittleFS is needed only while a state store has no card file.
    bool needLfs = false;
    for (const StateSpec& spec : kStores)
        if (!stateFs().exists(spec.cardMain)) needLfs = true;
    bool lfsReadable = false;
    bool lfsMountedHere = false;
    if (needLfs) {
        if (littleFsPartitionBlank()) {
            Serial.println("[sto] LittleFS blank: no internal state to move");
        } else {
            lfsReadable = LittleFS.begin(false);
            lfsMountedHere = lfsReadable;
            if (!lfsReadable) Serial.println("[sto] LittleFS not mounted: internal state not moved");
        }
    }

    std::vector<const char*> moved;
    for (const StateSpec& spec : kStores) migrateStore(spec, lfsReadable, report, &moved);
    if (lfsMountedHere) LittleFS.end();

    if (nvsMigrationDone()) {
        Serial.println("[sto] NVS already migrated: not read");
    } else {
        bool settingsNvs = false;
        bool credentialsNvs = false;
        const bool settingsOk = migrateSettings(report, &moved, &settingsNvs);
        const bool credentialsOk = migrateCredentials(report, &moved, &credentialsNvs);
        if (migrationMarkNvsDone(settingsNvs || credentialsNvs, settingsOk, credentialsOk))
            markNvsMigrationDone();
    }
    if (!moved.empty()) writeMarker(moved);
    return true;
}

}  // namespace kk
