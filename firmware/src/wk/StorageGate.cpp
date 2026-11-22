#include "wk/StorageGate.h"

namespace kk {

bool canStartSession(bool cardReady) { return cardReady; }

bool mustStayAwake(bool cardReady, bool unsavedOutbox) { return !cardReady && unsavedOutbox; }

StorageNotice sessionStartNotice(bool cardReady) {
    return cardReady ? StorageNotice::None : StorageNotice::NoCard;
}

StorageNotice cardChangeNotice(bool wasReady, bool nowReady) {
    return wasReady && !nowReady ? StorageNotice::CardRemoved : StorageNotice::None;
}

bool lowBatteryWarningDue(bool lowBattery, bool mustStay, bool alreadyWarned) {
    return lowBattery && mustStay && !alreadyWarned;
}

RemountAction remountAction(bool cardReady, bool ramEmpty, bool ramUnsaved) {
    if (!cardReady) return RemountAction::None;
    if (ramUnsaved) return RemountAction::SaveRam;
    if (ramEmpty) return RemountAction::LoadCard;
    return RemountAction::None;
}

}  // namespace kk
