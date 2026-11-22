#include "platform/DeviceSettings.h"
#include "platform/NvsQuiet.h"

#include <Preferences.h>
#include <esp_heap_caps.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <vector>

#include "platform/StateFs.h"
#include "wk/SettingsFile.h"
#include "wk/SettingsModel.h"

namespace kk {

namespace {
// The pre-STO-02 NVS namespace. Only settingsReadNvsForMigration() reads it.
constexpr const char* kNs = "kanikey";
constexpr const char* kKeyRule = "tzrule";
constexpr const char* kKeyName = "tzname";
constexpr const char* kKeyBrightness = "bright";
constexpr const char* kKeyDim = "dim";
constexpr const char* kKeyBlank = "blank";
constexpr const char* kKeySleep = "sleep";
constexpr const char* kKeyReviewSize = "revsize";
constexpr const char* kKeyLessonSize = "lessonsz";
constexpr const char* kKeyLessonQuiz = "ls.quiz";
constexpr const char* kKeyFirstPart = "rv.first";
constexpr const char* kKeyCriticalFirst = "rv.critical";
constexpr const char* kKeyCriticalPercent = "st.critpct";
constexpr const char* kKeyCriticalMin = "st.critmin";
constexpr const char* kKeyPracticeMistakes = "st.mistakes";
constexpr const char* kKeyPracticeLessons = "st.recent";
constexpr const char* kKeyPracticeSize = "st.practice";
constexpr const char* kKeyAutoSync = "sy.wake";
constexpr const char* kKeySyncFull = "sy.full";
constexpr const char* kKeyPrefetch = "sy.prefetch";

// The time zone text in RAM. It lives on the heap (allocated on first use) so
// that only a pointer sits in static RAM.
struct TimeZoneText {
    char rule[kTimeZoneRuleMax + 1];
    char name[kTimeZoneNameMax + 1];
};

// Null when the heap refused the block: the time zone then reads as the default
// and cannot be saved.
TimeZoneText* zoneText() {
    static TimeZoneText* text = nullptr;
    if (!text)
        text = static_cast<TimeZoneText*>(heap_caps_calloc(
            1, sizeof(TimeZoneText), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
    return text;
}

// The RAM state. Defaults (and the default time zone) until settingsLoadFromCard().
struct SettingsState {
    SettingsCache cache;
    // The card file was read, or is absent, with the card mounted. Writes are
    // allowed only then, so a save never replaces settings that were not read.
    bool cardLoaded = false;
    // A malformed file could not be moved aside: it stays as it is, nothing is saved.
    bool writeBlocked = false;
};

SettingsState& settingsState() {
    static SettingsState state;
    return state;
}

SettingsCache& settingsCache() {
    SettingsCache& cache = settingsState().cache;
    if (!cache.loaded()) cache.load();
    return cache;
}

int cachedSetting(const char* key, int fallback) {
    int value = fallback;
    settingsCache().get(key, &value);
    return value;
}

// Legacy NVS read for the migration: `rv.first` replaces the old `order` key.
// Until the user changes the value, `order` (0 Reading, 1 Meaning) supplies it.
int readPreference(void* context, const char* key, int fallback) {
    Preferences& p = *static_cast<Preferences*>(context);
    if (std::strcmp(key, kKeyFirstPart) == 0) {
        const bool hasFirst = p.isKey(kKeyFirstPart);
        const int first = p.getInt(kKeyFirstPart, fallback);
        return settingFirstQuestionValue(hasFirst, first, p.isKey("order"), p.getInt("order", 1));
    }
    return p.getInt(key, fallback);
}

bool cardWritable(const SettingsState& s) {
    return s.cardLoaded && !s.writeBlocked && stateFsReady();
}

// Writes the whole document for the RAM state. stateReplace installs it, so a
// cut leaves either the old file or the complete new one.
// The serialize buffer is taken from the heap for each save and freed on return,
// so it costs no static RAM (saves are rare).
bool writeDocument(const SettingsCache& cache, const char* rule, const char* name) {
    std::unique_ptr<char, void (*)(void*)> buf(
        static_cast<char*>(heap_caps_malloc(kSettingsFileBufferSize,
                                            MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)),
        heap_caps_free);
    if (!buf) {
        Serial.println("[settings] no heap for the settings file: nothing saved");
        return false;
    }
    const size_t n = settingsFileWrite(cache, rule, name, buf.get(), kSettingsFileBufferSize);
    if (n == 0) return false;
    // "w" truncates a tmp left by a cut save; the file is closed before the install.
    File f = stateFs().open(kSettingsTmp, "w");
    if (!f) return false;
    const size_t wrote = f.write(reinterpret_cast<const uint8_t*>(buf.get()), n);
    f.close();
    if (wrote != n) {
        stateFs().remove(kSettingsTmp);
        return false;
    }
    return stateReplace(kSettingsTmp, kSettingsPath, kSettingsBak);
}

bool writeCardFile(const SettingsState& s) {
    const TimeZoneText* text = zoneText();
    return writeDocument(s.cache, text ? text->rule : "", text ? text->name : "");
}

// Reads one candidate. Missing: no file. Malformed: unreadable, too large or
// not a valid settings document.
SettingsFileState readCandidate(const char* path, SettingsCache* cache, SettingsFileZone* zone) {
    if (!stateFs().exists(path)) return SettingsFileState::Missing;
    std::vector<uint8_t> bytes;
    if (!stateReadFile(path, 0, kSettingsFileMax, &bytes)) return SettingsFileState::Malformed;
    return settingsFileParse(reinterpret_cast<const char*>(bytes.data()), bytes.size(), cache,
                             zone);
}

// The malformed file is kept as settings.bad, never overwritten. If that name
// is taken or the rename fails, the file stays in place and saves are blocked.
void setAsideMalformed(SettingsState* s) {
    fs::FS& fs = stateFs();
    if (!fs.exists(kSettingsBad) && fs.rename(kSettingsPath, kSettingsBad)) {
        Serial.printf("[settings] %s is malformed: moved to %s, defaults in use\n", kSettingsPath,
                      kSettingsBad);
        return;
    }
    s->writeBlocked = true;
    Serial.printf("[settings] %s is malformed and stays in place: defaults in use, nothing saved\n",
                  kSettingsPath);
}

// Reads the card's settings into `s`. A missing file means defaults.
void readCardFile(SettingsState* s) {
    SettingsCache cache;
    cache.load();
    SettingsFileZone zone;
    const SettingsFileState state = readCandidate(kSettingsPath, &cache, &zone);
    if (state == SettingsFileState::Malformed) {
        setAsideMalformed(s);
        cache.load();
        zone = SettingsFileZone();
    } else if (state == SettingsFileState::Missing) {
        // A save cut between its two renames leaves the new file in tmp and the
        // old one in bak. Either may be used when the main file is absent.
        const char* const recover[] = {kSettingsTmp, kSettingsBak};
        for (const char* path : recover) {
            SettingsCache tryCache;
            SettingsFileZone tryZone;
            if (readCandidate(path, &tryCache, &tryZone) != SettingsFileState::Ok) continue;
            cache = tryCache;
            zone = tryZone;
            Serial.printf("[settings] recovered from %s\n", path);
            break;
        }
        if (!s->writeBlocked) Serial.println("[settings] no settings file: defaults in use");
    } else {
        Serial.printf("[settings] loaded from %s\n", kSettingsPath);
    }
    s->cache = cache;
    if (TimeZoneText* text = zoneText()) {
        std::memcpy(text->rule, zone.rule, sizeof text->rule);
        std::memcpy(text->name, zone.name, sizeof text->name);
    }
    s->cardLoaded = true;
}

// Installs a change in RAM and on the card. With no writable card the RAM value
// stays and false is returned; a failed write is rolled back and returns false.
bool saveSettingRaw(const char* key, int value) {
    SettingsState& s = settingsState();
    SettingsCache& cache = settingsCache();
    int previous = value;
    const bool hadPrevious = cache.get(key, &previous);
    if (hadPrevious && previous == value) return true;
    if (!cache.set(key, value)) return false;
    if (!cardWritable(s)) return false;
    if (writeCardFile(s)) return true;
    if (hadPrevious) cache.set(key, previous);
    return false;
}

bool sameSettings(const SettingsCache& a, const SettingsCache& b) {
    size_t count = 0;
    const SettingDef* all = settingsAll(&count);
    for (size_t i = 0; i < count; ++i) {
        if (!all[i].nvsKey || !all[i].nvsKey[0]) continue;
        int x = 0;
        int y = 0;
        const bool hasX = a.get(all[i].nvsKey, &x);
        const bool hasY = b.get(all[i].nvsKey, &y);
        if (hasX != hasY || (hasX && x != y)) return false;
    }
    return true;
}
}  // namespace

bool settingsLoadFromCard() {
    SettingsState& s = settingsState();
    s.writeBlocked = false;
    if (!stateFsReady()) {
        s.cache.load();
        if (TimeZoneText* text = zoneText()) std::memset(text, 0, sizeof *text);
        s.cardLoaded = false;
        Serial.println("[settings] no card: defaults in use, changes are not saved");
        return false;
    }
    readCardFile(&s);
    return true;
}

void settingsApplyTimeZone() {
    const String rule = settingsTimeZoneRule();
    setenv("TZ", rule.c_str(), 1);
    tzset();
}

String settingsTimeZoneRule() {
    const TimeZoneText* text = zoneText();
    return text && text->rule[0] ? String(text->rule) : String(kDefaultTimeZoneRule);
}

String settingsTimeZoneName() {
    const TimeZoneText* text = zoneText();
    return text ? String(text->name) : String();
}

bool settingsSaveTimeZone(const String& rule, const String& name) {
    if (!settingsFileValidRule(rule.c_str(), rule.length())) return false;
    TimeZoneText* text = zoneText();
    if (!text) return false;
    SettingsState& s = settingsState();
    TimeZoneText old;
    std::memcpy(&old, text, sizeof old);

    const String clean = name.length() > kTimeZoneNameMax ? name.substring(0, kTimeZoneNameMax) : name;
    std::snprintf(text->rule, sizeof text->rule, "%s", rule.c_str());
    std::snprintf(text->name, sizeof text->name, "%s", clean.c_str());
    const bool writable = cardWritable(s);
    if (writable && !writeCardFile(s)) {
        std::memcpy(text, &old, sizeof old);
        return false;
    }
    setenv("TZ", rule.c_str(), 1);
    tzset();
    Serial.printf("[setup] time zone %s (%s)%s\n", clean.length() ? clean.c_str() : "-",
                  rule.c_str(), writable ? "" : ", not saved (no card)");
    return writable;
}

bool settingsGetInt(const char* nvsKey, int* out) {
    if (!nvsKey || !out) return false;
    return settingsCache().get(nvsKey, out);
}

bool settingsSetInt(const char* nvsKey, int value) {
    const SettingDef* def = settingByNvsKey(nvsKey);
    if (!def || !def->nvsKey) return false;
    if (settingValidate(*def, value) != value) return false;
    return saveSettingRaw(nvsKey, value);
}

bool settingsResetAll() {
    SettingsState& s = settingsState();
    SettingsCache& cache = settingsCache();
    const SettingsCache before = cache;
    cache.load();
    if (sameSettings(before, cache)) return true;
    if (!cardWritable(s)) return false;
    if (writeCardFile(s)) return true;
    s.cache = before;
    return false;
}

bool settingsNvsHasValues() {
    Preferences p;
    if (!nvsNamespaceExists(kNs) || !p.begin(kNs, true)) return false;
    bool any = p.isKey(kKeyRule) || p.isKey(kKeyName) || p.isKey("order");
    size_t count = 0;
    const SettingDef* all = settingsAll(&count);
    for (size_t i = 0; !any && i < count; ++i)
        if (all[i].nvsKey && all[i].nvsKey[0] && p.isKey(all[i].nvsKey)) any = true;
    p.end();
    return any;
}

bool settingsWriteCardFileFrom(const SettingsCache& cache, const String& rule, const String& name) {
    if (!stateFsReady() || !stateEnsureDirs()) return false;
    // An NVS rule that is not a valid POSIX rule is dropped: the default applies.
    const char* ruleText = settingsFileValidRule(rule.c_str(), rule.length()) ? rule.c_str() : "";
    const String clean = name.length() > kTimeZoneNameMax ? name.substring(0, kTimeZoneNameMax) : name;
    if (!writeDocument(cache, ruleText, clean.c_str())) return false;
    // Read the new file back: a copy that does not parse is removed, so the next
    // boot retries it from NVS instead of setting the file aside.
    SettingsCache check;
    SettingsFileZone zone;
    if (readCandidate(kSettingsPath, &check, &zone) != SettingsFileState::Ok) {
        stateFs().remove(kSettingsPath);
        return false;
    }
    return true;
}

bool settingsReadNvsForMigration(SettingsCache* out, String* tzRule, String* tzName) {
    if (!out) return false;
    Preferences p;
    if (!nvsNamespaceExists(kNs) || !p.begin(kNs, true)) return false;
    out->load(readPreference, &p);
    if (tzRule) *tzRule = p.isKey(kKeyRule) ? p.getString(kKeyRule, "") : String();
    if (tzName) *tzName = p.isKey(kKeyName) ? p.getString(kKeyName, "") : String();
    p.end();
    return true;
}

int settingsBrightness() { return cachedSetting(kKeyBrightness, 128); }
bool settingsSetBrightness(int level) {
    if (level < 8) level = 8;
    if (level > 255) level = 255;
    return settingsSetInt(kKeyBrightness, level);
}

int settingsDimSeconds() { return cachedSetting(kKeyDim, 30); }
bool settingsSetDimSeconds(int seconds) {
    if (seconds < 0) seconds = 0;
    if (seconds > 3600) seconds = 3600;
    return settingsSetInt(kKeyDim, seconds);
}

int settingsBlankSeconds() { return cachedSetting(kKeyBlank, 60); }
bool settingsSetBlankSeconds(int seconds) {
    if (seconds < 0) seconds = 0;
    if (seconds > 3600) seconds = 3600;
    return settingsSetInt(kKeyBlank, seconds);
}

int settingsSleepSeconds() { return cachedSetting(kKeySleep, 120); }
bool settingsSetSleepSeconds(int seconds) {
    if (seconds < 0) seconds = 0;
    if (seconds > 3600) seconds = 3600;
    return settingsSetInt(kKeySleep, seconds);
}

#ifdef KANIKEY_DEV
bool settingsSetSleepSecondsDev(int seconds) {
    if (seconds < 0) seconds = 0;
    if (seconds > 3600) seconds = 3600;
    return saveSettingRaw(kKeySleep, seconds);
}
#endif

int settingsReviewBatchSize() { return cachedSetting(kKeyReviewSize, 20); }
bool settingsSetReviewBatchSize(int count) {
    if (count < 5) count = 5;
    if (count > 50) count = 50;
    return settingsSetInt(kKeyReviewSize, count);
}

int settingsLessonBatchSize() { return cachedSetting(kKeyLessonSize, 5); }
bool settingsSetLessonBatchSize(int count) {
    if (count < 1) count = 1;
    if (count > 10) count = 10;
    return settingsSetInt(kKeyLessonSize, count);
}

bool settingsLessonQuizRequired() { return cachedSetting(kKeyLessonQuiz, 1) != 0; }
bool settingsSetLessonQuizRequired(bool required) {
    return settingsSetInt(kKeyLessonQuiz, required ? 1 : 0);
}

// R4: 1 Meaning, 0 Reading, 2 Random (the default).
FirstPart settingsFirstPart() { return firstPartFromValue(cachedSetting(kKeyFirstPart, 2)); }

bool settingsCriticalFirst() { return cachedSetting(kKeyCriticalFirst, 0) != 0; }
bool settingsSetCriticalFirst(bool criticalFirst) {
    return settingsSetInt(kKeyCriticalFirst, criticalFirst ? 1 : 0);
}

int settingsCriticalPercent() { return cachedSetting(kKeyCriticalPercent, 75); }
bool settingsSetCriticalPercent(int percent) {
    if (percent != 60 && percent != 70 && percent != 75 && percent != 80 && percent != 90)
        percent = 75;
    return settingsSetInt(kKeyCriticalPercent, percent);
}

int settingsCriticalMinAnswers() { return cachedSetting(kKeyCriticalMin, 5); }
bool settingsSetCriticalMinAnswers(int answers) {
    if (answers != 3 && answers != 5 && answers != 10) answers = 5;
    return settingsSetInt(kKeyCriticalMin, answers);
}

int settingsPracticeMistakesWindow() { return cachedSetting(kKeyPracticeMistakes, 86400); }
bool settingsSetPracticeMistakesWindow(int seconds) {
    if (seconds != 86400 && seconds != 3 * 86400 && seconds != 7 * 86400) seconds = 86400;
    return settingsSetInt(kKeyPracticeMistakes, seconds);
}

int settingsPracticeLessonsMode() { return cachedSetting(kKeyPracticeLessons, 0); }
bool settingsSetPracticeLessonsMode(int mode) {
    if (mode < 0) mode = 0;
    if (mode > 3) mode = 3;
    return settingsSetInt(kKeyPracticeLessons, mode);
}

int settingsPracticeSize() { return cachedSetting(kKeyPracticeSize, 10); }
bool settingsSetPracticeSize(int size) {
    if (size != 10 && size != 20) size = 10;
    return settingsSetInt(kKeyPracticeSize, size);
}

int settingsAutoSyncMode() { return cachedSetting(kKeyAutoSync, 1); }
bool settingsSetAutoSyncMode(int mode) {
    if (mode < 0 || mode > 2) mode = 1;
    return settingsSetInt(kKeyAutoSync, mode);
}

int settingsSyncFullEverySeconds() { return cachedSetting(kKeySyncFull, 21600); }
bool settingsSetSyncFullEverySeconds(int seconds) {
    if (seconds != 3600 && seconds != 21600 && seconds != 86400) seconds = 21600;
    return settingsSetInt(kKeySyncFull, seconds);
}

bool settingsPrefetchReviews() { return cachedSetting(kKeyPrefetch, 1) != 0; }
bool settingsSetPrefetchReviews(bool prefetch) {
    return settingsSetInt(kKeyPrefetch, prefetch ? 1 : 0);
}

String formatFixedTimeZone(int offsetMinutes) {
    const int a = offsetMinutes < 0 ? -offsetMinutes : offsetMinutes;
    const char sign = offsetMinutes < 0 ? '-' : '+';
    const char* posixSign = offsetMinutes > 0 ? "-" : "";
    char out[20];
    if (a % 60)
        snprintf(out, sizeof out, "<%c%02d%02d>%s%d:%02d", sign, a / 60, a % 60, posixSign,
                 a / 60, a % 60);
    else
        snprintf(out, sizeof out, "<%c%02d>%s%d", sign, a / 60, posixSign, a / 60);
    return String(out);
}

}  // namespace kk
