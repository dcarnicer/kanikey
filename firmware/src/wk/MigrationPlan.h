#pragma once
// The one-time migration to the card (STO-04): which action each store gets,
// and which internal copy is the source. Pure: the caller checks the files and
// acts on the answer. No Arduino headers.
#include <cstdint>

namespace kk {

// The five binary state stores (move semantics) and the two files copied from NVS.
enum class MigrationStore : uint8_t { Outbox, Cache, Journal, Critical, Practice };

// One of a store's three LittleFS copies. None means no copy passed.
enum class MigrationCandidate : uint8_t { None, Tmp, Main, Bak };

enum class MigrationAction : uint8_t {
    None,        // nothing to do: no internal copy, or nothing to copy from
    Skip,        // the card already has the file: the card wins, the internal copy is left alone
    Move,        // copy to the card, verify, install, then delete the internal copies
    KeepAndWarn, // an internal copy exists but none passes its check: kept, logged
    Copy,        // settings and credentials: write the card file from NVS (NVS is left alone)
};

// Order in which a store's internal copies are tried. Outbox, cache, critical
// and practice use their own recovery order (a complete .tmp, then main, then
// .bak). The journal uses main first, as STO-01 decided (journalRecoverChoice).
void migrationCandidateOrder(MigrationStore store, MigrationCandidate out[3]);

// The first candidate, in the store's order, whose check passed; None when none did.
MigrationCandidate migrationPickSource(MigrationStore store, bool tmpValid, bool mainValid,
                                       bool bakValid);

// The decision table for a state store.
//   cardHasMain:    the card has the store's main file (only then the card wins)
//   internalExists: at least one of the LittleFS copies (main, .tmp, .bak) exists
//   internalValid:  the copy migrationPickSource chose passed its check
//
//   card  internal  valid  -> action
//   yes   no        -      -> None
//   yes   yes       yes    -> Skip
//   yes   yes       no     -> Skip
//   no    no        -      -> None
//   no    yes       yes    -> Move
//   no    yes       no     -> KeepAndWarn
MigrationAction migrationStateAction(bool cardHasMain, bool internalExists, bool internalValid);

// Settings and credentials (copy semantics): the card file is written from NVS
// only when it is missing and NVS holds at least one value.
//
//   card  nvs    -> action
//   yes   -      -> Skip
//   no    yes    -> Copy
//   no    no     -> None
MigrationAction migrationCopyAction(bool cardHasFile, bool nvsHasValues);

// NVS is read for the settings and credentials copy only until the first
// migration has settled both (owner decision 2026-11-23). A marker in NVS then
// records it, and from that mount on a missing card file means the defaults and
// a new setup, never old NVS values. True when the marker should be written:
// NVS holds values (an erased NVS has nothing to bring back, so nothing is
// written to it) and neither step failed to copy. A step that skipped because the
// card already had its file counts as settled.
bool migrationMarkNvsDone(bool nvsHasValues, bool settingsSettled, bool credentialsSettled);

}  // namespace kk
