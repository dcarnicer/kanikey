#pragma once
// The card-side state store (STO-01). The five binary stores (outbox, Home
// snapshot, journal, critical list, practice pool) live under /kanikey/state on
// the microSD card, not on LittleFS, so a USB flash or a partition change does
// not wipe them. The file names, formats and CRCs are unchanged.
//
// FAT rules apply to every write here: rename does not replace an existing
// file. stateReplace() is the one installation sequence; see docs/spec/13 §4.
#include <FS.h>

#include <cstddef>
#include <cstdint>
#include <vector>

namespace kk {

constexpr const char* kKanikeyDir = "/kanikey";
constexpr const char* kStateDir = "/kanikey/state";

// Outbox (unsent reviews): whole file per change.
constexpr const char* kOutboxPath = "/kanikey/state/outbox.bin";
constexpr const char* kOutboxTmp = "/kanikey/state/outbox.tmp";
constexpr const char* kOutboxBak = "/kanikey/state/outbox.bak";
// Home/batch snapshot (KKCA).
constexpr const char* kCachePath = "/kanikey/state/cache.bin";
constexpr const char* kCacheTmp = "/kanikey/state/cache.tmp";
constexpr const char* kCacheBak = "/kanikey/state/cache.bak";
// Review journal (v2 append-only log; compaction rewrites it).
constexpr const char* kJournalPath = "/kanikey/state/journal.bin";
constexpr const char* kJournalTmp = "/kanikey/state/journal.tmp";
constexpr const char* kJournalBak = "/kanikey/state/journal.bak";
// Critical-item list.
constexpr const char* kCriticalPath = "/kanikey/state/critical.bin";
constexpr const char* kCriticalTmp = "/kanikey/state/critical.tmp";
constexpr const char* kCriticalBak = "/kanikey/state/critical.bak";
// Practice stats (apprentice pool).
constexpr const char* kPracticePath = "/kanikey/state/practice.bin";
constexpr const char* kPracticeTmp = "/kanikey/state/practice.tmp";
constexpr const char* kPracticeBak = "/kanikey/state/practice.bak";
// Settings (STO-02), beside /kanikey/state: the file, its tmp and bak, and a malformed copy.
constexpr const char* kSettingsPath = "/kanikey/settings.json";
constexpr const char* kSettingsTmp = "/kanikey/settings.tmp";
constexpr const char* kSettingsBak = "/kanikey/settings.bak";
constexpr const char* kSettingsBad = "/kanikey/settings.bad";
// Credentials (STO-03): the WaniKani token and the saved Wi-Fi network, obfuscated.
constexpr const char* kCredentialsPath = "/kanikey/credentials.json";
constexpr const char* kCredentialsTmp = "/kanikey/credentials.tmp";
constexpr const char* kCredentialsBak = "/kanikey/credentials.bak";

// The filesystem of every state store: the microSD card.
fs::FS& stateFs();

// True when the card is mounted and /kanikey/state exists. This is what
// storage.gFsOk means: without it the stores do nothing and the rest of the
// app shows the storage-not-OK state.
bool stateFsReady();

// Creates /kanikey and /kanikey/state when they are missing. Called after a
// successful card mount and before each state write (a cheap stat when they
// exist). False when the card refuses the directory.
bool stateEnsureDirs();

// Installs a closed tmp file over `path`, keeping the previous file as `bak`:
// remove bak, path -> bak, tmp -> path. On failure the previous file is put
// back and tmp is removed. A power cut between the two renames leaves the
// complete new file in tmp (loaders read it from there) or the previous one in
// bak. Never formats anything.
bool stateReplace(const char* tmp, const char* path, const char* bak);

// Reads a whole state file into *out when it exists and its size is within
// [minBytes, maxBytes]. False when missing, the wrong size or a short read.
bool stateReadFile(const char* path, size_t minBytes, size_t maxBytes, std::vector<uint8_t>* out);

// STO-05: every state save path calls this when a write fails, and a glyph
// pack calls it when it cannot reopen its file (a pull seen by a read). It sets a flag
// the app reads once per loop (stateTakeWriteFailure) to re-check the card, so
// no store acts on the card from inside its own save. It also calls the hook
// below at once.
void stateNoteWriteFailure();
// STO-05: called by stateNoteWriteFailure() inside the save that failed. A
// pulled card makes every access wait about 0.5 s per retry, so the app uses it
// to skip the writes that follow in the same call chain until the loop has
// re-checked the card. The hook must not touch the card.
using StateWriteFailureHook = void (*)();
void stateSetWriteFailureHook(StateWriteFailureHook hook);
// True once after one or more failures; clears the flag.
bool stateTakeWriteFailure();
// Unmounts the card after it was found gone. SD.begin() returns at once while
// the driver still holds the card, so a later mount would not probe the slot.
void stateReleaseCard();

}  // namespace kk
