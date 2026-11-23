#include "wk/MigrationPlan.h"

namespace kk {

void migrationCandidateOrder(MigrationStore store, MigrationCandidate out[3]) {
    if (store == MigrationStore::Journal) {
        out[0] = MigrationCandidate::Main;
        out[1] = MigrationCandidate::Tmp;
        out[2] = MigrationCandidate::Bak;
        return;
    }
    out[0] = MigrationCandidate::Tmp;
    out[1] = MigrationCandidate::Main;
    out[2] = MigrationCandidate::Bak;
}

MigrationCandidate migrationPickSource(MigrationStore store, bool tmpValid, bool mainValid,
                                       bool bakValid) {
    MigrationCandidate order[3];
    migrationCandidateOrder(store, order);
    for (const MigrationCandidate c : order) {
        if (c == MigrationCandidate::Tmp && tmpValid) return c;
        if (c == MigrationCandidate::Main && mainValid) return c;
        if (c == MigrationCandidate::Bak && bakValid) return c;
    }
    return MigrationCandidate::None;
}

MigrationAction migrationStateAction(bool cardHasMain, bool internalExists, bool internalValid) {
    if (!internalExists) return MigrationAction::None;
    if (cardHasMain) return MigrationAction::Skip;
    return internalValid ? MigrationAction::Move : MigrationAction::KeepAndWarn;
}

MigrationAction migrationCopyAction(bool cardHasFile, bool nvsHasValues) {
    if (cardHasFile) return MigrationAction::Skip;
    return nvsHasValues ? MigrationAction::Copy : MigrationAction::None;
}

bool migrationMarkNvsDone(bool nvsHasValues, bool settingsSettled, bool credentialsSettled) {
    return nvsHasValues && settingsSettled && credentialsSettled;
}

}  // namespace kk
