#pragma once
// What the app does while the SD card is missing or changes (STO-05). Pure: the
// caller reads the card and the outbox flags and acts on the answer. No Arduino
// headers.
namespace kk {

// STO-05: how often a review or lesson probes the card (storageProbeTick).
constexpr unsigned long kCardProbeMs = 3000;

// The card is needed for the state stores (STO-01, S4): reviews and lessons do
// not start without it.
bool canStartSession(bool cardReady);

// Idle deep sleep is suppressed while the RAM outbox has changes the card does
// not have and no card is mounted. "Empty" does not matter: a review sent with
// the card gone empties the RAM outbox, but the card's copy still lists it, so
// sleeping would lose the fact that it was sent. Light sleep keeps RAM, so it
// may still run.
bool mustStayAwake(bool cardReady, bool unsavedOutbox);

enum class StorageNotice : unsigned char { None, NoCard, CardRemoved };

// The notice for a refused session start (Reviews or Lessons).
StorageNotice sessionStartNotice(bool cardReady);

// The notice when the card state changes between two checks. A card that was
// ready and is not any more is removed; the session goes on and the reviews stay
// in RAM.
StorageNotice cardChangeNotice(bool wasReady, bool nowReady);

// One-time low-battery warning while reviews are held in RAM only. Shown once
// per power session, the first time the battery is low under that condition.
bool lowBatteryWarningDue(bool lowBattery, bool mustStay, bool alreadyWarned);

// What a card mount does with the RAM outbox (the remount rule). Unsaved RAM
// changes are saved first, even when the RAM outbox is empty: writing it clears
// the stale copy on the card. A saved RAM outbox is never replaced by the card's
// copy. Only a saved, empty RAM outbox loads the card's copy, as at boot.
// Without a card nothing happens.
enum class RemountAction : unsigned char { None, SaveRam, LoadCard };
RemountAction remountAction(bool cardReady, bool ramEmpty, bool ramUnsaved);

}  // namespace kk
