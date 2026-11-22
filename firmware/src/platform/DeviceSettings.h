#pragma once
// Device settings, kept on the card in /kanikey/settings.json (STO-02): every
// registry row and the POSIX time zone rule with its display name. They are
// read once after the card mounts and held in RAM; a change rewrites the file.
// The setup portal writes the time zone from the browser.
#include <Arduino.h>

#include "wk/ReviewQueue.h"
#include "wk/SettingsFile.h"
#include "wk/SettingsModel.h"

namespace kk {

// Kept as the fallback for devices configured before the setup portal.
constexpr const char* kDefaultTimeZoneRule = "CET-1CEST,M3.5.0,M10.5.0/3";

// STO-02: reads /kanikey/settings.json into RAM. Call once after the card is
// mounted; until then the registry defaults and the default time zone are in
// effect. Without a card the defaults stay and nothing is saved. A malformed
// file is moved to /kanikey/settings.bad and the defaults are used. Returns
// true when the card is the source of the settings.
bool settingsLoadFromCard();
// Applies the time zone in RAM with setenv/tzset.
void settingsApplyTimeZone();
String settingsTimeZoneRule();
String settingsTimeZoneName();
// False for an empty/over-long rule or one with characters outside the POSIX
// TZ set. `name` may be empty; it is only for display. The value is applied in
// RAM even when it cannot be saved (no card); then the return is false.
bool settingsSaveTimeZone(const String& rule, const String& name);

// Display and power timings. Brightness is 8..255; the timings are seconds and
// 0 means "never". The defaults match the original hardcoded policy.
int settingsBrightness();
bool settingsSetBrightness(int level);
int settingsDimSeconds();
bool settingsSetDimSeconds(int seconds);
int settingsBlankSeconds();
bool settingsSetBlankSeconds(int seconds);
int settingsSleepSeconds();
bool settingsSetSleepSeconds(int seconds);
#ifdef KANIKEY_DEV
// Dev-only raw setter for the `Z <seconds>` idle-sleep simulation. The normal
// setter validates against the menu choices, which would turn 30 s into 120 s.
bool settingsSetSleepSecondsDev(int seconds);
#endif
// Study preferences: review session size, lesson batch size and which part is
// asked first.
int settingsReviewBatchSize();
bool settingsSetReviewBatchSize(int count);
int settingsLessonBatchSize();
bool settingsSetLessonBatchSize(int count);
// L3: the batch quiz is required before starting (default) or skipped.
bool settingsLessonQuizRequired();
bool settingsSetLessonQuizRequired(bool required);
// R4 `rv.first`: meaning, reading or random (default). Random is per item.
FirstPart settingsFirstPart();
bool settingsCriticalFirst();
bool settingsSetCriticalFirst(bool criticalFirst);
int settingsCriticalPercent();  // 60/70/75/80/90
bool settingsSetCriticalPercent(int percent);
int settingsCriticalMinAnswers();  // 3/5/10
bool settingsSetCriticalMinAnswers(int answers);
int settingsPracticeMistakesWindow();  // seconds
bool settingsSetPracticeMistakesWindow(int seconds);
int settingsPracticeLessonsMode();  // 0 Apprentice, 1 24h, 2 3d, 3 7d
bool settingsSetPracticeLessonsMode(int mode);
int settingsPracticeSize();
bool settingsSetPracticeSize(int size);

// Generic access for registry-driven rows. `settingsGetInt` reads the RAM
// cache. `settingsSetInt` validates against the registry; a value already
// current returns true with no card write. A changed value is written to the
// card file and returns true. With no card, or none read yet, the RAM value
// changes and the call returns false (the caller reports it). A failed write is
// rolled back and returns false.
bool settingsGetInt(const char* nvsKey, int* out);
bool settingsSetInt(const char* nvsKey, int value);

// CFG-03: restores every registry default and rewrites the card file. The time
// zone is kept. Returns false when the card cannot take the write (the RAM
// values are still reset) or the write fails (the RAM values are restored).
bool settingsResetAll();

// STO-04 only: reads the old NVS namespace "kanikey" read-only into `out`
// (legacy `order` mapping included) and its time zone. Normal operation never
// calls it. False when the namespace cannot be opened.
bool settingsReadNvsForMigration(SettingsCache* out, String* tzRule, String* tzName);
// STO-04 only: true when the old NVS namespace holds a registry key, the legacy
// `order` key or a time zone. Read-only.
bool settingsNvsHasValues();
// STO-04 only: writes /kanikey/settings.json from values read out of NVS, for a
// card that has no settings file yet. Does not touch RAM (the caller loads the
// file afterwards). False without a writable card or when the file does not
// read back.
bool settingsWriteCardFileFrom(const SettingsCache& cache, const String& rule, const String& name);

// Sync preferences (SPEED-02, SPEED-04). The auto-sync mode is stored as its
// meaning: 0 Off, 1 Quick, 2 Full. The full interval is stored in seconds and
// the prefetch flag as 0/1.
int settingsAutoSyncMode();
bool settingsSetAutoSyncMode(int mode);
int settingsSyncFullEverySeconds();
bool settingsSetSyncFullEverySeconds(int seconds);
bool settingsPrefetchReviews();
bool settingsSetPrefetchReviews(bool prefetch);

// "<+01>-1" / "<-0330>3:30": a fixed offset east of UTC, used when the browser
// cannot provide a DST-aware rule.
String formatFixedTimeZone(int offsetMinutes);

}  // namespace kk
