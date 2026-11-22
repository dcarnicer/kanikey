#pragma once
// The one-time migration into the card (STO-04). Before STO-01 the five binary
// stores lived in LittleFS, and settings and credentials lived in NVS. On the
// first mount of a card this module moves the stores (move semantics: the card
// copy is verified, then the LittleFS copies are deleted) and copies settings and
// credentials from NVS (copy semantics: NVS is left as it is, S6). A card that
// already has a file keeps it; nothing is merged.
//
// Decisions are in wk/MigrationPlan. Idempotent: a card that has the files is
// skipped, and LittleFS is not mounted when every store already has its card
// file.
#include <cstdint>

namespace kk {

struct StateMigrationReport {
    // The LittleFS outbox is now on the card. Its records were not in RAM, so the
    // caller must load the card copy before it saves a RAM outbox over it.
    bool outboxMoved = false;
    // The LittleFS outbox could not be moved; it is kept for the next mount. The
    // caller shows the notice once.
    bool outboxFailed = false;
    // At least one item was moved or copied (the marker is written then).
    bool anyChange = false;
};

// Runs after mountSd() and before settingsLoadFromCard() and the store loads. A
// card that is not ready (no /kanikey/state) does nothing and returns false. The
// LittleFS partition is mounted without formatting, only when a state store lacks
// its card file, and unmounted again before this returns. A blank partition is
// never mounted (nothing was ever written to it).
bool stateMigrateOnMount(StateMigrationReport* report);

}  // namespace kk
