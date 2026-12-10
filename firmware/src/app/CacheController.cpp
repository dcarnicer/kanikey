// Session cache, the lazy review batch and the SD mount.
#include <Arduino.h>
#include <SD.h>
#include <SPI.h>
#include <WiFi.h>
#include <esp_heap_caps.h>
#include <esp_system.h>
#include <time.h>

#include <algorithm>
#include <cstring>
#include <new>

#include "app/AboutScreen.h"
#include "app/App.h"
#include "app/AppState.h"
#include "app/AppUi.h"
#include "app/AudioController.h"
#include "app/BootScreen.h"
#include "app/CacheController.h"
#include "app/DebugScreens.h"
#include "app/DevConsole.h"
#include "app/FirmwareScreen.h"
#include "app/HomeScreen.h"
#include "app/LessonController.h"
#include "app/LessonScreens.h"
#include "app/LoadingScreen.h"
#include "app/ModalScreens.h"
#include "app/OutboxController.h"
#include "app/OutboxScreen.h"
#include "app/PowerController.h"
#include "app/ReviewController.h"
#include "app/ReviewScreens.h"
#include "app/SettingsController.h"
#include "app/SettingsScreen.h"
#include "app/SetupController.h"
#include "app/SetupScreen.h"
#include "app/StatsController.h"
#include "app/StatsScreen.h"
#include "app/StudyController.h"
#include "app/StudyScreens.h"
#include "app/SyncController.h"
#include "app/SyncScreen.h"
#include "board/Board.h"
#include "Version.h"
#include "platform/AudioCache.h"
#include "platform/CacheStore.h"
#include "platform/CriticalStore.h"
#include "platform/DeviceSettings.h"
#include "platform/DevToken.h"
#include "platform/DevWifi.h"
#include "platform/GlyphPack.h"
#include "platform/JournalStore.h"
#include "platform/OutboxStore.h"
#include "platform/Ota.h"
#include "platform/PracticeStore.h"
#include "platform/SetupPortal.h"
#include "platform/StateFs.h"
#include "platform/StateMigration.h"
#include "platform/SubjectCatalog.h"
#include "platform/WkClient.h"
#include "platform/WkLessons.h"
#include "platform/WkLevelProgress.h"
#include "platform/WkProbe.h"
#include "platform/WkReview.h"
#include "platform/WkReviewStatistics.h"
#include "platform/WkSrsCounts.h"
#include "wk/AnswerChecker.h"
#include "wk/IdSample.h"
#include "wk/LessonOrder.h"
#include "wk/LessonQuiz.h"
#include "wk/Outbox.h"
#include "wk/ReviewQueue.h"
#include "wk/ReviewResponse.h"
#include "wk/RomajiIme.h"
#include "wk/SessionStats.h"
#include "wk/Stats.h"
#include "wk/StorageGate.h"
#include "wk/SubjectText.h"
#include "wk/Time.h"
#include "ui/Theme.h"

namespace kk::app {
namespace {

using tgc::Key;
using tgc::KeyEvent;
using namespace kk::ui;

void removeSubjectFromReviews(kk::Summary& summary, uint32_t subjectId);
// Completed-but-unsent reviews are still in the outbox; they must not come
// back as due after a reboot.
void pruneCacheOutbox();
// A fresh summary is authoritative: drop cached assignments that are no
// longer due or that were reviewed in the meantime.
bool saveSubjectCache();
uint32_t cacheAgeSeconds();

void removeSubjectFromReviews(kk::Summary& summary, uint32_t subjectId) {
    for (kk::SummaryBucket& b : summary.reviews) {
        auto it = std::find(b.subjectIds.begin(), b.subjectIds.end(), subjectId);
        if (it == b.subjectIds.end()) continue;
        b.subjectIds.erase(it);
        if (b.count > 0) --b.count;
    }
}

// Completed-but-unsent reviews are still in the outbox; they must not come
// back as due after a reboot.
void pruneCacheOutbox() {
    if (state().outbox.gOutbox.empty()) return;
    for (size_t i = 0; i < state().cache.gBatch.assignments.size();) {
        if (outboxHasAssignment(state().cache.gBatch.assignments[i].id)) {
            removeSubjectFromReviews(state().session.gSummary, state().cache.gBatch.assignments[i].subjectId);
            state().cache.gBatch.assignments.erase(state().cache.gBatch.assignments.begin() + i);
        } else {
            ++i;
        }
    }
    for (const kk::OutboxItem& it : state().outbox.gOutbox)
        if (it.subjectId) removeSubjectFromReviews(state().session.gSummary, it.subjectId);
    state().cache.gBatch.ok = !state().cache.gBatch.assignments.empty() && !state().cache.gBatch.subjects.empty();
}

// A fresh summary is authoritative: drop cached assignments that are no
// longer due or that were reviewed in the meantime.
bool saveSubjectCache() {
    if (!state().storage.gFsOk) return false;  // no storage: keep everything in memory only
    if (!state().storage.gSdOk || !state().cache.gBatch.ok || state().cache.gBatch.subjects.empty() || !kk::DevToken::has()) return false;
    std::vector<kk::Subject>& subjects = state().cache.gBatch.subjects;
    // MEM-22: the file keeps each subject's detail record. A batch that came
    // from the card has none resident and the file already holds them, so there
    // is nothing to write. A mix (loaded subjects plus fetched ones) takes the
    // missing records from the old file first; if one is absent the save fails
    // rather than writing an empty record.
    size_t missing = 0;
    for (const kk::Subject& s : subjects)
        if (!s.detail) ++missing;
    if (missing == subjects.size()) {
        Serial.println("[cache] subjects kept: batch loaded from the card");
        return true;
    }
    if (missing) {
        for (kk::Subject& s : subjects) {
            if (s.detail) continue;
            kk::SubjectDetail loaded;
            if (!kk::cacheLoadSubjectDetail(SD, currentAccountKey(), s.id, &loaded)) {
                Serial.printf("[cache] subjects save skipped: no detail for %u\n",
                              static_cast<unsigned>(s.id));
                return false;
            }
            s.detail = std::make_shared<const kk::SubjectDetail>(std::move(loaded));
        }
    }
    kk::CacheMeta meta;
    meta.savedAt = state().cache.gBatch.fetchedAt ? state().cache.gBatch.fetchedAt : state().session.gSyncedAt;
    meta.accountKey = currentAccountKey();
    // cacheSaveSubjects() logs the count, size and time of a good save. The
    // component records go in the same file (KKCS v14+).
    if (!kk::cacheSaveSubjects(SD, meta, subjects, state().cache.gBatch.components)) {
        Serial.println("[cache] subjects save failed");
        return false;
    }
    // The card has the detail now: drop it from the resident batch. The detail
    // card reads it back on demand (subjectDetailFor).
    const uint32_t before = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    for (kk::Subject& s : subjects) s.detail.reset();
    Serial.printf("[cache] detail released for %u subjects, heap %u -> %u free\n",
                  static_cast<unsigned>(subjects.size()), static_cast<unsigned>(before),
                  static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)));
    return true;
}

uint32_t cacheAgeSeconds() {
    const uint32_t now = static_cast<uint32_t>(time(nullptr));
    if (state().cache.gCacheSavedAt == 0 || now < 1700000000u || now < state().cache.gCacheSavedAt) return 0;
    return now - state().cache.gCacheSavedAt;
}

}  // namespace

void pruneBatchToSummary(uint32_t now) {
    if (state().cache.gBatch.assignments.empty()) return;
    const std::vector<uint32_t> due = state().session.gSummary.dueSubjectIds(now, 1000);
    for (size_t i = 0; i < state().cache.gBatch.assignments.size();) {
        const kk::Assignment& a = state().cache.gBatch.assignments[i];
        const bool stillDue = std::find(due.begin(), due.end(), a.subjectId) != due.end();
        if (!stillDue || outboxHasAssignment(a.id) || (a.availableAt && a.availableAt > now))
            state().cache.gBatch.assignments.erase(state().cache.gBatch.assignments.begin() + i);
        else
            ++i;
    }
    state().cache.gBatch.ok = !state().cache.gBatch.assignments.empty() && !state().cache.gBatch.subjects.empty();
}

void clearLevelUpNotice() {
    state().session.gLevelUpNotice = false;
    state().session.gLevelUpFrom = 0;
    state().session.gLevelUpTo = 0;
    state().session.gLevelUpAt = 0;
}

uint32_t currentAccountKey() {
    const String token = kk::DevToken::load();
    return kk::cacheAccountKey(std::string_view(token.c_str(), token.length()));
}

// Without SNTP there is no battery-backed clock. Use the last cache save as
// the reference and advance it with uptime so a trusted-clock cache can cross
// a due time while Home stays open (SPEED-07). gBootMs is anchored when the
// cache is loaded during setup(); a later sync that writes a newer savedAt
// re-anchors it so the elapsed interval is not counted twice.
uint32_t gBootMs = 0;
uint32_t gOfflineBaseSec = 0;
bool gOfflineClockReady = false;

uint32_t offlineBase() {
    return state().cache.gCacheSavedAt ? state().cache.gCacheSavedAt
                                       : state().cache.gBatch.fetchedAt;
}

void anchorOfflineClock() {
    const uint32_t base = offlineBase();
    if (gOfflineClockReady && base == gOfflineBaseSec) return;
    gOfflineBaseSec = base;
    gBootMs = millis();
    gOfflineClockReady = base != 0;
    if (gOfflineClockReady)
        Serial.printf("[time] offline clock %u + uptime\n",
                      static_cast<unsigned>(gOfflineBaseSec));
}

uint32_t effectiveNow() {
    const uint32_t now = static_cast<uint32_t>(time(nullptr));
    if (now >= 1700000000u) return now;
    const uint32_t base = offlineBase();
    if (!base) {
        gOfflineClockReady = false;
        return now;
    }
    anchorOfflineClock();
    return gOfflineBaseSec + (millis() - gBootMs) / 1000u;
}

void applySummary(uint32_t now) {
    state().session.gDueReviews = state().session.gSummary.dueReviews(now);
    state().session.gLessons = state().session.gSummary.totalLessons();
    char hhmm[8] = "--:--";
    const uint32_t nextAt = state().session.gSummary.nextReviewAt(now);
    if (nextAt) localHm(nextAt, hhmm, sizeof hhmm);
    kk::formatNextReview(state().session.gSummary, now, hhmm, state().session.gNextReview, sizeof state().session.gNextReview);
}

void saveCacheSnapshot() {
    if (!state().storage.gFsOk) return;  // no storage: keep everything in memory only
    if (!state().session.gHaveSummary || !kk::DevToken::has()) return;
    kk::CacheSnapshot snapshot;
    snapshot.meta.savedAt = state().session.gSyncedAt;
    snapshot.meta.accountKey = currentAccountKey();
    snapshot.summary = state().session.gSummary;
    if (state().session.gHaveUser) snapshot.user = state().session.gUser;
    snapshot.levelProgress = state().session.gLevelProgress;
    snapshot.srs = state().session.gSrs;
    snapshot.lastFullAt = state().cache.gLastFullAt;
    snapshot.lastQuickAt = state().cache.gLastQuickAt;
    snapshot.lastUserAt = state().cache.gLastUserAt;
    if (state().cache.gBatch.ok) {
        snapshot.assignments = state().cache.gBatch.assignments;
    } else if (state().cache.gBatchEvicted) {
        // The batch is on disk only: keep its assignments instead of writing an
        // empty list. The summary and the other fields still come from memory.
        kk::CacheSnapshot previous;
        if (kk::cacheLoadSnapshot(&previous) &&
            previous.meta.accountKey == snapshot.meta.accountKey)
            snapshot.assignments = std::move(previous.assignments);
    }
    if (!kk::cacheSaveSnapshot(snapshot)) {
        Serial.println("[cache] snapshot save failed");
        return;
    }
    state().cache.gCacheSavedAt = snapshot.meta.savedAt;
    state().cache.gCachedBatchCount = snapshot.assignments.size();
    Serial.printf("[cache] snapshot saved: %u assignments, %u due\n",
                  static_cast<unsigned>(snapshot.assignments.size()),
                  static_cast<unsigned>(state().session.gDueReviews));
}

bool saveCacheAll() {
    saveCacheSnapshot();
    return saveSubjectCache();
}

void compactCachedBatch() {
    const size_t before = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    evictCachedBatch(false);  // the caller saved the snapshot and the subjects
    if (!loadCachedBatch()) {
        Serial.println("[cache] batch reload after fetch failed");
        return;
    }
    Serial.printf("[cache] batch reloaded compact: largest %u -> %u\n", static_cast<unsigned>(before),
                  static_cast<unsigned>(
                      heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)));
}

bool loadCache() {
    if (!state().storage.gFsOk || !state().storage.gSdOk || !kk::DevToken::has()) return false;
    kk::CacheSnapshot snapshot;
    if (!kk::cacheLoadSnapshot(&snapshot)) return false;
    const uint32_t key = currentAccountKey();
    if (snapshot.meta.accountKey != key) {
        Serial.println("[cache] token/account changed; discarding cache");
        kk::cacheClearSnapshot();
        kk::cacheClearSubjects(SD);
        return false;
    }
    state().session.gSummary = std::move(snapshot.summary);
    state().session.gHaveSummary = true;
    state().session.gHaveUser = !snapshot.user.username.empty() && snapshot.user.level > 0;
    if (state().session.gHaveUser) state().session.gUser = std::move(snapshot.user);
    state().session.gLevelProgress = snapshot.levelProgress;
    state().session.gSrs = snapshot.srs;
    state().cache.gLastFullAt = snapshot.lastFullAt;
    state().cache.gLastQuickAt = snapshot.lastQuickAt;
    state().cache.gLastUserAt = snapshot.lastUserAt;

    // The assignment list is cheap and only a few hundred bytes; the subjects
    // are not. Keep the count for About and let startReview() load the batch
    // from disk when it is actually needed.
    state().cache.gBatch = kk::ReviewBatch{};
    state().cache.gCachedBatchCount = snapshot.assignments.size();
    state().cache.gBatchEvicted = state().cache.gCachedBatchCount > 0;

    state().cache.gCacheSavedAt = snapshot.meta.savedAt;
    state().session.gSyncedAt = snapshot.meta.savedAt;
    if (state().session.gSyncedAt) localHm(state().session.gSyncedAt, state().session.gSyncClock, sizeof state().session.gSyncClock);
    anchorOfflineClock();
    pruneCacheOutbox();
    applySummary(effectiveNow());
    state().cache.gOffline = true;
    // Boot and retry start at Boot; the dev seed command may call this from an
    // active screen, which must stay where it is (the old Home flag only
    // affected the fallback behind other screens).
    if (kk::screenBase(state().screen) == kk::Screen::Boot)
        state().screen.screen = kk::Screen::Home;
    Serial.printf("[cache] loaded: %u cached assignments (batch lazy), %u due, saved %u\n",
                  static_cast<unsigned>(state().cache.gCachedBatchCount),
                  static_cast<unsigned>(state().session.gDueReviews), static_cast<unsigned>(state().cache.gCacheSavedAt));
    Serial.printf("[cache] last quick %u, full %u, user %u\n",
                  static_cast<unsigned>(state().cache.gLastQuickAt),
                  static_cast<unsigned>(state().cache.gLastFullAt),
                  static_cast<unsigned>(state().cache.gLastUserAt));
    if (state().session.gSrs.valid)
        Serial.printf("[cache] srs A %u, G %u, M %u, E %u, B %u\n",
                      static_cast<unsigned>(state().session.gSrs.apprentice), static_cast<unsigned>(state().session.gSrs.guru),
                      static_cast<unsigned>(state().session.gSrs.master),
                      static_cast<unsigned>(state().session.gSrs.enlightened),
                      static_cast<unsigned>(state().session.gSrs.burned));
    return true;
}

// Loads the cached review batch (assignments + subjects) on demand. The
// snapshot is authoritative for the assignment list; the subject cache on SD
// supplies the data used by the review screens.
bool loadCachedBatch() {
    if (!state().storage.gFsOk || !state().storage.gSdOk || !kk::DevToken::has()) return false;
    try {
        kk::CacheSnapshot snapshot;
        if (!kk::cacheLoadSnapshot(&snapshot) || snapshot.assignments.empty()) return false;
        const uint32_t key = currentAccountKey();
        if (snapshot.meta.accountKey != key) return false;

        kk::SubjectCache subjects;
        if (!kk::cacheLoadSubjects(SD, &subjects) || subjects.meta.accountKey != key) return false;

        // Move the subjects instead of copying them: a 52-subject cache has many
        // small strings, and the copy doubled the heap peak enough to abort
        // after joining Wi-Fi. The component records come over whole (no heap
        // per record) for the offline detail card.
        kk::ReviewBatch batch;
        batch.components = std::move(subjects.components);
        batch.assignments.reserve(snapshot.assignments.size());
        batch.subjects.reserve(subjects.subjects.size());
        std::vector<bool> used(subjects.subjects.size(), false);
        for (const kk::Assignment& a : snapshot.assignments) {
            size_t match = subjects.subjects.size();
            for (size_t i = 0; i < subjects.subjects.size(); ++i)
                if (subjects.subjects[i].id == a.subjectId) {
                    match = i;
                    break;
                }
            if (match == subjects.subjects.size()) continue;
            batch.assignments.push_back(a);
            if (used[match]) {
                // Duplicate subject ids are not expected, but keep a valid row
                // rather than moving the same object twice.
                batch.subjects.push_back(subjects.subjects[match]);
            } else {
                batch.subjects.push_back(std::move(subjects.subjects[match]));
                used[match] = true;
            }
        }
        for (size_t i = 0; i < subjects.subjects.size(); ++i) {
            if (used[i]) continue;
            batch.subjects.push_back(std::move(subjects.subjects[i]));
        }
        if (batch.assignments.empty()) return false;
        batch.fetchedAt = snapshot.meta.savedAt;
        batch.ok = true;
        state().cache.gBatch = std::move(batch);
        state().cache.gBatchEvicted = false;
        state().cache.gCachedBatchCount = state().cache.gBatch.assignments.size();
        pruneCacheOutbox();
        pruneBatchToSummary(effectiveNow());
        state().cache.gCachedBatchCount = state().cache.gBatch.assignments.size();
        state().cache.gBatch.ok = !state().cache.gBatch.assignments.empty() && !state().cache.gBatch.subjects.empty();
        Serial.printf("[cache] batch loaded: %u assignments, %u subjects\n",
                      static_cast<unsigned>(state().cache.gBatch.assignments.size()),
                      static_cast<unsigned>(state().cache.gBatch.subjects.size()));
        // AUD-02: the queue does not survive a restart; its clips come back from
        // these subjects' persisted URLs on the next audio tick.
        if (state().cache.gBatch.ok) audioRequestRefill();
        return state().cache.gBatch.ok;
    } catch (const std::bad_alloc&) {
        Serial.println("[cache] batch load out of memory");
        state().cache.gBatch = kk::ReviewBatch{};
        state().cache.gBatchEvicted = false;
        return false;
    }
}

// Drops the batch's subject strings when the app leaves review mode or starts
// a lesson fetch. The assignment list and subjects stay on disk, so the next
// session reloads them without a network round trip.
void evictCachedBatch(bool save) {
    if (state().cache.gBatch.assignments.empty() && state().cache.gBatch.subjects.empty() && !state().cache.gBatchEvicted) return;
    if (save) saveCacheSnapshot();
    if (!state().cache.gBatch.assignments.empty()) state().cache.gCachedBatchCount = state().cache.gBatch.assignments.size();
    state().cache.gBatch = kk::ReviewBatch{};
    state().cache.gBatchEvicted = state().cache.gCachedBatchCount > 0;
    Serial.printf("[cache] batch evicted, %u assignments remain on disk\n",
                  static_cast<unsigned>(state().cache.gCachedBatchCount));
}

void markCacheCompleted(uint32_t subjectId, uint32_t assignmentId, bool save) {
    if (!state().session.gHaveSummary) return;
    removeSubjectFromReviews(state().session.gSummary, subjectId);
    for (size_t i = 0; i < state().cache.gBatch.assignments.size();) {
        if (state().cache.gBatch.assignments[i].id == assignmentId)
            state().cache.gBatch.assignments.erase(state().cache.gBatch.assignments.begin() + i);
        else
            ++i;
    }
    state().cache.gBatch.ok = !state().cache.gBatch.assignments.empty() && !state().cache.gBatch.subjects.empty();
    state().cache.gCachedBatchCount = state().cache.gBatch.assignments.size();
    if (save) saveCacheSnapshot();
}

// REV-13: Backspace took back the completion, so the item is due again. The
// summary bucket keeps the review due (matching available_at when it is still
// there), and the batch gets its assignment back for a later session.
void markCachePending(const kk::SessionItem& item, bool save) {
    if (!state().session.gHaveSummary) return;
    if (item.subjectId) {
        kk::Summary& summary = state().session.gSummary;
        kk::SummaryBucket* bucket = nullptr;
        for (kk::SummaryBucket& b : summary.reviews)
            if (b.availableAt == item.availableAt) {
                bucket = &b;
                break;
            }
        if (!bucket) {
            const uint32_t now = effectiveNow();
            for (kk::SummaryBucket& b : summary.reviews)
                if (b.availableAt && b.availableAt <= now) {
                    bucket = &b;
                    break;
                }
        }
        if (!bucket && !summary.reviews.empty()) bucket = &summary.reviews.front();
        if (!bucket) {
            summary.reviews.push_back(kk::SummaryBucket{});
            bucket = &summary.reviews.back();
            bucket->availableAt = item.availableAt;
        }
        if (std::find(bucket->subjectIds.begin(), bucket->subjectIds.end(), item.subjectId) ==
            bucket->subjectIds.end()) {
            bucket->subjectIds.push_back(item.subjectId);
            if (bucket->count < 0xFFFF) ++bucket->count;
        }
    }
    if (item.assignmentId) {
        bool found = false;
        for (const kk::Assignment& a : state().cache.gBatch.assignments)
            if (a.id == item.assignmentId) {
                found = true;
                break;
            }
        if (!found) {
            kk::Assignment a;
            a.id = item.assignmentId;
            a.subjectId = item.subjectId;
            a.type = item.type;
            a.srsStage = item.srsStage;
            a.availableAt = item.availableAt;
            state().cache.gBatch.assignments.push_back(a);
        }
    }
    state().cache.gBatch.ok =
        !state().cache.gBatch.assignments.empty() && !state().cache.gBatch.subjects.empty();
    state().cache.gCachedBatchCount = state().cache.gBatch.assignments.size();
    if (save) saveCacheSnapshot();
}

bool mountSd() {
    tgc::board::SdPins pins;
    if (!tgc::board::sdPins(&pins)) {
        snprintf(state().storage.gSdLine, sizeof state().storage.gSdLine, "SD: no slot");
        return false;
    }
    if (pins.otherCs >= 0) {
        pinMode(pins.otherCs, OUTPUT);
        digitalWrite(pins.otherCs, HIGH);
    }
    // FSPI (SPI2): M5GFX drives the Cardputer panels through Arduino's HSPI
    // bus (SPI3), and sharing that bus's mutex deadlocked a card read made
    // inside a display transaction (the canvas-less "drawing directly" path).
    static SPIClass spi(FSPI);
    spi.begin(pins.sck, pins.miso, pins.mosi, pins.cs);
    const size_t heapBefore = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    const uint32_t t0 = millis();
    // Five handles: the font pack, the radical pack, a playing clip, and the two
    // files of a journal rewrite (src + tmp) at the same time. The catalog scan
    // and a state save also need one or two. Four left no room for the rewrite
    // while both packs and a clip are open (STO-01).
    if (!SD.begin(pins.cs, spi, 20000000, "/sd", 5)) {
        snprintf(state().storage.gSdLine, sizeof state().storage.gSdLine, "SD: no card / not FAT32");
        Serial.printf("[sd] mount failed in %u ms, heap %u -> %u\n",
                      static_cast<unsigned>(millis() - t0),
                      static_cast<unsigned>(heapBefore),
                      static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)));
        return false;
    }
    // The state stores live in /kanikey/state (STO-01). A failed mkdir leaves
    // stateFsReady() false, and the app shows the storage-not-OK state.
    if (!kk::stateEnsureDirs()) Serial.println("[state] cannot create /kanikey/state");
    const uint64_t mb = SD.cardSize() / (1024ull * 1024ull);
    snprintf(state().storage.gSdLine, sizeof state().storage.gSdLine, "SD: %llu MB", static_cast<unsigned long long>(mb));
    Serial.printf("[sd] mounted in %u ms, %llu MB, heap %u -> %u, largest %u\n",
                  static_cast<unsigned>(millis() - t0), static_cast<unsigned long long>(mb),
                  static_cast<unsigned>(heapBefore),
                  static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
                  static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL |
                                                                         MALLOC_CAP_8BIT)));
    return true;
}

bool remountCard() {
    // A write failed in this loop and the flags are off, but the driver still
    // holds the card, so SD.begin() below would return at once without probing
    // the slot. Settle that first: it either brings the flags back or releases
    // the card.
    if (state().storage.gCardSuspect) storageRecheckAfterWriteFailure();
    kk::StateMigrationReport migration;
    if (!state().storage.gSdOk) {
        state().storage.gSdOk = mountSd();
        if (state().storage.gSdOk) {
            // The packs were closed when the card was lost (storageRecheckAfterWriteFailure).
            // Open them as boot does, without the CRC pass; an explicit check still runs.
            openGlyphPacks(false);
            // STO-04: the migration runs on the transition to mounted, before the
            // settings reload and the outbox decision below, as at boot.
            kk::stateMigrateOnMount(&migration);
            if (migration.outboxFailed) outboxMigrateNotice();
            // A failed migration write turned the flags off (storageWriteFailed).
            // Settle it now, outside that write, so the rest of the remount and
            // its return value see the real card state.
            if (state().storage.gCardSuspect) storageRecheckAfterWriteFailure();
            // STO-02: without the card the settings ran on defaults. Read them from
            // /kanikey/settings.json and apply the brightness and time zone, as boot does.
            kk::settingsLoadFromCard();
            tgc::board::setBrightness(kk::settingsBrightness());
            kk::settingsApplyTimeZone();
        }
    }
    state().storage.gFsOk = kk::stateFsReady();
    if (state().storage.gFsOk) {
        if (migration.outboxMoved && !state().outbox.gOutbox.empty()) {
            // The LittleFS outbox is on the card now, and these RAM reviews were
            // made without it. Keep both: the moved records first, then the RAM
            // ones. Saving the RAM outbox alone would delete the moved records.
            std::vector<kk::OutboxItem> merged;
            kk::outboxLoad(merged);  // empty on failure; the RAM items are kept below
            merged.insert(merged.end(), state().outbox.gOutbox.begin(), state().outbox.gOutbox.end());
            state().outbox.gOutbox = std::move(merged);
            state().storage.gOutboxUnsaved = true;
        }
        const kk::RemountAction action = kk::remountAction(
            true, state().outbox.gOutbox.empty(), state().storage.gOutboxUnsaved);
        if (action == kk::RemountAction::SaveRam) {
            // Before anything else: unsaved reviews go to the card first.
            saveOutbox();
            Serial.printf("[sd] remount: saving %u RAM reviews\n",
                          static_cast<unsigned>(state().outbox.gOutbox.size()));
        } else if (action == kk::RemountAction::LoadCard) {
            kk::outboxLoad(state().outbox.gOutbox);
            state().storage.gOutboxUnsaved = false;
        }
    }
    return state().storage.gSdOk;
}

namespace {

// The card is gone: the state stores go off and the driver lets the card go.
// `notice` shows the removal notice when the store was ready before; a session
// start shows its own "needs the SD card" notice instead.
void storageCardLost(bool wasReady, bool notice) {
    StorageState& s = state().storage;
    s.gFsOk = false;
    s.gSdOk = false;
    s.gCardSuspect = false;
    // The pack handles are files on the card: close them before the driver is
    // released, so no read touches a dead handle. A closed pack draws its
    // "no pack" fallback (GlyphPack::ready() is false).
    s.gFontPack.close();
    s.gRadicalPack.close();
    kk::stateReleaseCard();
    Serial.println("[sd] card gone; reviews stay in RAM until it is back");
    if (notice && kk::cardChangeNotice(wasReady, false) == kk::StorageNotice::CardRemoved)
        cardRemovedNotice();
    state().display.gDirty = true;
}

}  // namespace

void storageWriteFailed() {
    StorageState& s = state().storage;
    // No card was in use: nothing to suspend, and a second failure in the same
    // chain keeps the first one's gSuspectFsOk.
    if (!s.gSdOk && !s.gFsOk) return;
    s.gSuspectFsOk = s.gFsOk;
    s.gCardSuspect = true;
    s.gSdOk = false;
    s.gFsOk = false;
}

void storageRecheckAfterWriteFailure() {
    StorageState& s = state().storage;
    // The flags were already off when the write failed: the card was not in use.
    if (!s.gCardSuspect) return;
    s.gCardSuspect = false;
    // SD.end() has not run, so cardType() still reads the mounted card and
    // stateFsReady() asks the card itself (about 0.5 s when it is gone).
    if (kk::stateFsReady()) {
        // The card answers, so the write failed for another reason (a full
        // card, a bad sector). The flags come back; the outbox stays unsaved and
        // the next save or remount retries it. The packs were never closed.
        s.gSdOk = true;
        s.gFsOk = true;
        Serial.println("[sd] write failed; card still present");
        return;
    }
    storageCardLost(s.gSuspectFsOk, /*notice=*/true);
}

void storageProbeTick(uint32_t now) {
    // STO-05: a review or lesson asks the card every few seconds, so a pull
    // shows the panel before the next answer is typed. With the card in, this
    // is one status exchange (milliseconds); a pulled card costs about 2.5 s
    // once, then the flags are off and the probe stops.
    static uint32_t lastProbe = 0;
    StorageState& s = state().storage;
    if (!s.gFsOk || s.gCardSuspect) return;
    if (!kk::screenDef(kk::screenBase(state().screen)).sessionActive) return;
    if (now - lastProbe < kk::kCardProbeMs) return;
    lastProbe = now;
    [[maybe_unused]] const uint32_t t0 = millis();
    const bool ready = kk::stateFsReady();
#ifdef KANIKEY_DEV
    // Hardware check: the probe must stay cheap while the card is in.
    if (!ready || millis() - t0 > 20)
        Serial.printf("[sd] probe %s in %u ms\n", ready ? "ok" : "failed",
                      static_cast<unsigned>(millis() - t0));
#endif
    if (ready) return;
    storageCardLost(true, /*notice=*/true);
}

bool storageCheckCard() {
    StorageState& s = state().storage;
    // Lost (or never there): mount it again; remountCard() saves the RAM outbox
    // first when it holds unsaved reviews.
    if (!s.gSdOk || !s.gFsOk) {
        remountCard();
        return s.gFsOk;
    }
    // Held: a few milliseconds when the card is in, about 0.5 s when it was
    // pulled. Without this a session started on a pulled card waited on every
    // read and write for a minute (2026-11-23 device run).
    if (kk::stateFsReady()) return true;
    storageCardLost(true, /*notice=*/false);
    return false;
}

bool cacheIsStale() { return cacheAgeSeconds() >= 24u * 3600u; }

void cacheStatusLine(char* out, size_t n) {
    const uint32_t age = cacheAgeSeconds();
    if (age == 0) {
        snprintf(out, n, "Offline - cached data");
        return;
    }
    if (age >= 24u * 3600u)
        snprintf(out, n, "Stale cache - %ud old", static_cast<unsigned>(age / 86400));
    else if (age < 60)
        snprintf(out, n, "Offline - just synced");
    else if (age < 3600)
        snprintf(out, n, "Offline - %um old", static_cast<unsigned>(age / 60));
    else
        snprintf(out, n, "Offline - %uh old", static_cast<unsigned>(age / 3600));
}

}  // namespace kk::app
