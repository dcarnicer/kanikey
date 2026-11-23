#pragma once
// Session cache and SD mount: the snapshot, the lazy review batch and the
// cached summary the Home screen reads.
#include <cstddef>
#include <cstdint>

namespace kk {
struct SessionItem;
}

namespace kk::app {

void clearLevelUpNotice();
uint32_t currentAccountKey();
uint32_t effectiveNow();
void applySummary(uint32_t now);
void pruneBatchToSummary(uint32_t now);
void saveCacheSnapshot();
// True when the subjects reached the card too.
bool saveCacheAll();
// After a fresh batch fetch: its subjects were allocated while the TLS buffers
// were live, scattered between them (a review then had 46 KB free with a 10 KB
// largest block, too little for R, 2026-11-20). Drops the batch and reloads it
// from the card, which lays it out contiguously. Call only after a good save.
void compactCachedBatch();
bool loadCache();
bool loadCachedBatch();
void evictCachedBatch(bool save);
// Drops the completed assignment from the summary and batch. save=false leaves
// the snapshot write to the caller (the review feedback defers it).
void markCacheCompleted(uint32_t subjectId, uint32_t assignmentId, bool save = true);
// REV-13: the inverse of markCacheCompleted(): puts the assignment back in the
// batch and its subject back in the summary so an undone completion is due
// again. save=false leaves the snapshot write to the caller.
void markCachePending(const kk::SessionItem& item, bool save = false);
bool mountSd();
// STO-05: mounts the card again and brings the state stores back. The RAM outbox
// is saved first when it holds unsaved reviews, and it is never replaced by the
// card's copy unless it is empty. Returns the card state (gSdOk).
bool remountCard();
// STO-05: the kk::stateNoteWriteFailure() hook. Turns gSdOk and gFsOk off at
// once, so the writes after a failed one skip the card instead of waiting on
// it. It does not touch the card; the loop re-check below decides.
void storageWriteFailed();
// STO-05: a state write failed (stateTakeWriteFailure). If the card answers, the
// flags come back; if it is gone the state stores go off and the removal notice
// shows; the reviews stay in RAM.
void storageRecheckAfterWriteFailure();
// STO-05: the card check before a session (reviews, lessons) and on Enter at
// Home. A card the app lost is mounted again; a card it still holds is probed,
// because a pulled card is seen only by a failed access. True when the state
// store is ready.
bool storageCheckCard();
// STO-05: during a review or lesson, probes the card every kCardProbeMs and
// shows the card panel when it is gone. Called once per loop.
void storageProbeTick(uint32_t now);
bool cacheIsStale();
void cacheStatusLine(char* out, size_t n);

}  // namespace kk::app
