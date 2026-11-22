// STO-02: the settings file (wk/SettingsFile). Round trip of every registry row,
// validation to the defaults, malformed input, time-zone rules, escaping and
// buffer bounds.
#include <unity.h>

#include <cstring>
#include <string>
#include <vector>

#include "wk/Json.h"
#include "wk/SettingsFile.h"
#include "wk/SettingsModel.h"

using namespace kk;

namespace {

// The registry rows that are stored in the file, in registry order.
std::vector<const SettingDef*> keyedRows() {
    std::vector<const SettingDef*> rows;
    size_t count = 0;
    const SettingDef* all = settingsAll(&count);
    for (size_t i = 0; i < count; ++i)
        if (all[i].nvsKey && all[i].nvsKey[0]) rows.push_back(&all[i]);
    return rows;
}

// A choice of the row other than its default.
int otherChoice(const SettingDef& def) {
    for (uint8_t i = 0; i < def.choiceCount; ++i)
        if (def.choices[i].value != def.defaultValue) return def.choices[i].value;
    return def.defaultValue;
}

int valueOf(const SettingsCache& cache, const char* key) {
    int value = -999999;
    TEST_ASSERT_TRUE(cache.get(key, &value));
    return value;
}

std::string writeText(const SettingsCache& cache, const char* rule, const char* name) {
    char buf[kSettingsFileBufferSize];
    const size_t n = settingsFileWrite(cache, rule, name, buf, sizeof buf);
    TEST_ASSERT_TRUE(n > 0);
    TEST_ASSERT_EQUAL(std::strlen(buf), n);
    return std::string(buf, n);
}

SettingsFileState parseText(const std::string& text, SettingsCache* cache, SettingsFileZone* zone) {
    return settingsFileParse(text.data(), text.size(), cache, zone);
}

bool ruleOk(const char* rule) { return settingsFileValidRule(rule, std::strlen(rule)); }

bool jsonParses(const std::string& text) {
    JsonValue root;
    JsonParser parser;
    return parser.parse(text, &root) && root.isObject();
}

}  // namespace

static void test_sto02_round_trip_every_registry_row() {
    const std::vector<const SettingDef*> rows = keyedRows();
    TEST_ASSERT_EQUAL(39, static_cast<int>(rows.size()));

    SettingsCache written;
    written.load();
    for (const SettingDef* def : rows) {
        TEST_ASSERT_TRUE(def->choiceCount > 1);
        const int value = otherChoice(*def);
        TEST_ASSERT_NOT_EQUAL(def->defaultValue, value);
        TEST_ASSERT_TRUE(written.set(def->nvsKey, value));
    }
    const std::string text = writeText(written, "EST5EDT,M3.2.0,M11.1.0", "New York");
    TEST_ASSERT_TRUE(jsonParses(text));

    SettingsCache read;
    SettingsFileZone zone;
    TEST_ASSERT_EQUAL(static_cast<int>(SettingsFileState::Ok),
                      static_cast<int>(parseText(text, &read, &zone)));
    TEST_ASSERT_EQUAL(written.size(), read.size());
    for (const SettingDef* def : rows)
        TEST_ASSERT_EQUAL(valueOf(written, def->nvsKey), valueOf(read, def->nvsKey));
    TEST_ASSERT_TRUE(zone.hasRule);
    TEST_ASSERT_EQUAL_STRING("EST5EDT,M3.2.0,M11.1.0", zone.rule);
    TEST_ASSERT_TRUE(zone.hasName);
    TEST_ASSERT_EQUAL_STRING("New York", zone.name);
}

static void test_sto02_defaults_round_trip() {
    SettingsCache defaults;
    defaults.load();
    const std::string text = writeText(defaults, "CET-1CEST,M3.5.0,M10.5.0/3", "");
    SettingsCache read;
    SettingsFileZone zone;
    TEST_ASSERT_EQUAL(static_cast<int>(SettingsFileState::Ok),
                      static_cast<int>(parseText(text, &read, &zone)));
    for (const SettingDef* def : keyedRows())
        TEST_ASSERT_EQUAL(def->defaultValue, valueOf(read, def->nvsKey));
    TEST_ASSERT_EQUAL_STRING("", zone.name);
}

static void test_sto02_empty_document_gives_defaults() {
    SettingsCache cache;
    SettingsFileZone zone;
    TEST_ASSERT_EQUAL(static_cast<int>(SettingsFileState::Ok),
                      static_cast<int>(parseText("{\"version\":1}", &cache, &zone)));
    TEST_ASSERT_EQUAL(128, valueOf(cache, "bright"));
    TEST_ASSERT_EQUAL(30, valueOf(cache, "dim"));
    TEST_ASSERT_FALSE(zone.hasRule);
    TEST_ASSERT_FALSE(zone.hasName);
}

static void test_sto02_unknown_keys_ignored_and_dropped() {
    const std::string text =
        "{\"version\":1,\"extra\":[1,2],\"settings\":{\"bogus\":7,\"rv.wrong\":1},"
        "\"tzrule\":\"UTC0\"}";
    SettingsCache cache;
    SettingsFileZone zone;
    TEST_ASSERT_EQUAL(static_cast<int>(SettingsFileState::Ok),
                      static_cast<int>(parseText(text, &cache, &zone)));
    TEST_ASSERT_EQUAL(1, valueOf(cache, "rv.wrong"));
    int unknown = 0;
    TEST_ASSERT_FALSE(cache.get("bogus", &unknown));
    // The next save writes only the registry keys.
    const std::string saved = writeText(cache, zone.rule, zone.name);
    TEST_ASSERT_EQUAL(std::string::npos, saved.find("bogus"));
    TEST_ASSERT_EQUAL(std::string::npos, saved.find("extra"));
}

static void test_sto02_wrong_type_keeps_default() {
    const std::string text =
        "{\"version\":1,\"settings\":{\"bright\":\"255\",\"dim\":15.5,\"sleep\":null,"
        "\"blank\":true,\"rm.time\":[480]}}";
    SettingsCache cache;
    SettingsFileZone zone;
    TEST_ASSERT_EQUAL(static_cast<int>(SettingsFileState::Ok),
                      static_cast<int>(parseText(text, &cache, &zone)));
    TEST_ASSERT_EQUAL(128, valueOf(cache, "bright"));
    TEST_ASSERT_EQUAL(30, valueOf(cache, "dim"));
    TEST_ASSERT_EQUAL(120, valueOf(cache, "sleep"));
    TEST_ASSERT_EQUAL(60, valueOf(cache, "blank"));
    TEST_ASSERT_EQUAL(0, valueOf(cache, "rm.time"));
}

static void test_sto02_out_of_choice_value_uses_default() {
    const std::string text =
        "{\"version\":1,\"settings\":{\"bright\":160,\"dim\":45,\"rv.first\":-1,"
        "\"st.critpct\":76,\"revsize\":20}}";
    SettingsCache cache;
    SettingsFileZone zone;
    TEST_ASSERT_EQUAL(static_cast<int>(SettingsFileState::Ok),
                      static_cast<int>(parseText(text, &cache, &zone)));
    TEST_ASSERT_EQUAL(128, valueOf(cache, "bright"));
    TEST_ASSERT_EQUAL(30, valueOf(cache, "dim"));
    TEST_ASSERT_EQUAL(2, valueOf(cache, "rv.first"));
    TEST_ASSERT_EQUAL(75, valueOf(cache, "st.critpct"));
    TEST_ASSERT_EQUAL(20, valueOf(cache, "revsize"));
}

static void test_sto02_valid_choice_is_kept() {
    const std::string text = "{\"version\":1,\"settings\":{\"bright\":255,\"dim\":0}}";
    SettingsCache cache;
    SettingsFileZone zone;
    TEST_ASSERT_EQUAL(static_cast<int>(SettingsFileState::Ok),
                      static_cast<int>(parseText(text, &cache, &zone)));
    TEST_ASSERT_EQUAL(255, valueOf(cache, "bright"));
    TEST_ASSERT_EQUAL(0, valueOf(cache, "dim"));
}

static void test_sto02_malformed_documents_are_reported() {
    const char* documents[] = {
        "",
        "{",
        "[1,2]",
        "\"text\"",
        "{\"settings\":{}}",                       // no version
        "{\"version\":2,\"settings\":{}}",         // a version this firmware does not write
        "{\"version\":\"1\"}",
        "{\"version\":1,\"settings\":[]}",         // settings must be an object
        "{\"version\":1} trailing",
        "{\"version\":1,\"settings\":{\"dim\":}}",
    };
    for (const char* doc : documents) {
        SettingsCache cache;
        cache.load();
        TEST_ASSERT_TRUE(cache.set("bright", 255));
        SettingsFileZone zone;
        zone.hasRule = true;
        TEST_ASSERT_EQUAL_MESSAGE(static_cast<int>(SettingsFileState::Malformed),
                                  static_cast<int>(settingsFileParse(doc, std::strlen(doc),
                                                                     &cache, &zone)),
                                  doc);
        // Defaults are in effect after a malformed document.
        TEST_ASSERT_EQUAL(128, valueOf(cache, "bright"));
        TEST_ASSERT_FALSE(zone.hasRule);
    }
}

static void test_sto02_truncated_file_is_malformed() {
    SettingsCache cache;
    cache.load();
    cache.set("dim", 60);
    const std::string text = writeText(cache, "UTC0", "Test");
    // A prefix of one JSON object is never a complete document.
    for (size_t n = 0; n < text.size(); ++n) {
        SettingsCache read;
        SettingsFileZone zone;
        const std::string part = text.substr(0, n);
        TEST_ASSERT_EQUAL_MESSAGE(static_cast<int>(SettingsFileState::Malformed),
                                  static_cast<int>(parseText(part, &read, &zone)),
                                  part.c_str());
    }
    SettingsCache full;
    SettingsFileZone zone;
    TEST_ASSERT_EQUAL(static_cast<int>(SettingsFileState::Ok),
                      static_cast<int>(parseText(text, &full, &zone)));
    TEST_ASSERT_EQUAL(60, valueOf(full, "dim"));
}

static void test_sto02_time_zone_rule_validation() {
    TEST_ASSERT_TRUE(ruleOk("CET-1CEST,M3.5.0,M10.5.0/3"));
    TEST_ASSERT_TRUE(ruleOk("<+01>-1"));
    const std::string max(kTimeZoneRuleMax, 'a');
    TEST_ASSERT_TRUE(settingsFileValidRule(max.c_str(), max.size()));
    const std::string over(kTimeZoneRuleMax + 1, 'a');
    TEST_ASSERT_FALSE(settingsFileValidRule(over.c_str(), over.size()));
    TEST_ASSERT_FALSE(settingsFileValidRule("", 0));
    TEST_ASSERT_FALSE(ruleOk("UTC 0"));
    TEST_ASSERT_FALSE(ruleOk("A\"B"));
    TEST_ASSERT_FALSE(ruleOk("EST5\\"));
    const char withNul[] = {'U', '\0', 'C'};
    TEST_ASSERT_FALSE(settingsFileValidRule(withNul, 3));
}

static void test_sto02_over_long_or_invalid_rule_is_rejected() {
    const std::string over(kTimeZoneRuleMax + 1, 'a');
    const std::string text = "{\"version\":1,\"tzrule\":\"" + over + "\",\"tzname\":\"X\"}";
    SettingsCache cache;
    SettingsFileZone zone;
    TEST_ASSERT_EQUAL(static_cast<int>(SettingsFileState::Ok),
                      static_cast<int>(parseText(text, &cache, &zone)));
    TEST_ASSERT_FALSE(zone.hasRule);
    TEST_ASSERT_TRUE(zone.hasName);

    const std::string bad = "{\"version\":1,\"tzrule\":\"UTC 0\",\"tzname\":5}";
    SettingsFileZone badZone;
    TEST_ASSERT_EQUAL(static_cast<int>(SettingsFileState::Ok),
                      static_cast<int>(parseText(bad, &cache, &badZone)));
    TEST_ASSERT_FALSE(badZone.hasRule);
    TEST_ASSERT_FALSE(badZone.hasName);
}

static void test_sto02_name_is_cut_to_its_maximum() {
    const std::string longName(kTimeZoneNameMax + 10, 'x');
    const std::string text = "{\"version\":1,\"tzname\":\"" + longName + "\"}";
    SettingsCache cache;
    SettingsFileZone zone;
    TEST_ASSERT_EQUAL(static_cast<int>(SettingsFileState::Ok),
                      static_cast<int>(parseText(text, &cache, &zone)));
    TEST_ASSERT_EQUAL(kTimeZoneNameMax, std::strlen(zone.name));
}

static void test_sto02_escapes_quote_and_backslash_in_name() {
    const std::string name = "Al \"Quote\" \\ back";
    SettingsCache cache;
    cache.load();
    const std::string text = writeText(cache, "UTC0", name.c_str());
    TEST_ASSERT_NOT_EQUAL(std::string::npos, text.find("\"tzname\":\"Al \\\"Quote\\\" \\\\ back\""));
    TEST_ASSERT_TRUE(jsonParses(text));

    SettingsCache read;
    SettingsFileZone zone;
    TEST_ASSERT_EQUAL(static_cast<int>(SettingsFileState::Ok),
                      static_cast<int>(parseText(text, &read, &zone)));
    TEST_ASSERT_EQUAL_STRING(name.c_str(), zone.name);
}

static void test_sto02_json_escape_string_rules() {
    char out[64];
    size_t written = 0;
    TEST_ASSERT_TRUE(jsonEscapeString("a\"b\\c", 5, out, sizeof out, &written));
    TEST_ASSERT_EQUAL_STRING("a\\\"b\\\\c", out);
    TEST_ASSERT_EQUAL(7, static_cast<int>(written));

    TEST_ASSERT_TRUE(jsonEscapeString("\n\r\t\x01", 4, out, sizeof out, &written));
    TEST_ASSERT_EQUAL_STRING("\\n\\r\\t\\u0001", out);

    // UTF-8 bytes pass through unchanged.
    TEST_ASSERT_TRUE(jsonEscapeString("\xE6\x9D\xB1", 3, out, sizeof out, &written));
    TEST_ASSERT_EQUAL_STRING("\xE6\x9D\xB1", out);
}

static void test_sto02_json_escape_string_respects_size() {
    char out[8];
    size_t written = 99;
    // "abc" needs four bytes with its NUL.
    TEST_ASSERT_FALSE(jsonEscapeString("abc", 3, out, 3, &written));
    TEST_ASSERT_TRUE(jsonEscapeString("abc", 3, out, 4, &written));
    TEST_ASSERT_EQUAL(3, static_cast<int>(written));
    // Each escape needs its full width.
    TEST_ASSERT_FALSE(jsonEscapeString("\"\"", 2, out, 4, &written));
}

static void test_sto02_buffer_size_bounds_the_output() {
    SettingsCache cache;
    cache.load();
    char big[1536];
    const size_t n = settingsFileWrite(cache, "CET-1CEST,M3.5.0,M10.5.0/3", "", big, sizeof big);
    TEST_ASSERT_TRUE(n > 0 && n < kSettingsFileMax);

    // Every size below the exact length fails, and nothing past outSize is written.
    for (size_t size = 0; size <= n + 1; ++size) {
        unsigned char guard[2048];
        std::memset(guard, 0xAA, sizeof guard);
        const size_t got = settingsFileWrite(cache, "CET-1CEST,M3.5.0,M10.5.0/3", "",
                                             reinterpret_cast<char*>(guard), size);
        if (size <= n) {
            TEST_ASSERT_EQUAL(0, static_cast<int>(got));
        } else {
            TEST_ASSERT_EQUAL(n, got);
        }
        for (size_t i = size; i < sizeof guard; ++i) TEST_ASSERT_EQUAL(0xAA, guard[i]);
    }
    TEST_ASSERT_EQUAL(0, static_cast<int>(settingsFileWrite(cache, "", "", nullptr, 16)));
}

static void test_sto02_worst_case_fits_the_buffer() {
    // Every keyed row at its largest choice, a 63-byte rule and a 47-byte name
    // made of quotes (each one escapes to two bytes).
    SettingsCache cache;
    cache.load();
    for (const SettingDef* def : keyedRows()) {
        int largest = def->defaultValue;
        for (uint8_t i = 0; i < def->choiceCount; ++i)
            if (def->choices[i].value > largest) largest = def->choices[i].value;
        TEST_ASSERT_TRUE(cache.set(def->nvsKey, largest) || largest == def->defaultValue);
    }
    const std::string rule(kTimeZoneRuleMax, 'Z');
    const std::string name(kTimeZoneNameMax, '"');
    char buf[kSettingsFileBufferSize];
    const size_t n = settingsFileWrite(cache, rule.c_str(), name.c_str(), buf, sizeof buf);
    TEST_ASSERT_TRUE(n > 0);
    TEST_ASSERT_TRUE(n < kSettingsFileMax);
    TEST_ASSERT_TRUE(jsonParses(std::string(buf, n)));
}

void run_sto02_tests() {
    RUN_TEST(test_sto02_round_trip_every_registry_row);
    RUN_TEST(test_sto02_defaults_round_trip);
    RUN_TEST(test_sto02_empty_document_gives_defaults);
    RUN_TEST(test_sto02_unknown_keys_ignored_and_dropped);
    RUN_TEST(test_sto02_wrong_type_keeps_default);
    RUN_TEST(test_sto02_out_of_choice_value_uses_default);
    RUN_TEST(test_sto02_valid_choice_is_kept);
    RUN_TEST(test_sto02_malformed_documents_are_reported);
    RUN_TEST(test_sto02_truncated_file_is_malformed);
    RUN_TEST(test_sto02_time_zone_rule_validation);
    RUN_TEST(test_sto02_over_long_or_invalid_rule_is_rejected);
    RUN_TEST(test_sto02_name_is_cut_to_its_maximum);
    RUN_TEST(test_sto02_escapes_quote_and_backslash_in_name);
    RUN_TEST(test_sto02_json_escape_string_rules);
    RUN_TEST(test_sto02_json_escape_string_respects_size);
    RUN_TEST(test_sto02_buffer_size_bounds_the_output);
    RUN_TEST(test_sto02_worst_case_fits_the_buffer);
}
