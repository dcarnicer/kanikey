// MEM-21: streaming parsers for study_materials and review_statistics. Each
// streamed body must give what the DOM parser gives on a complete page, and a
// body cut mid-record keeps only its complete records.
#include <unity.h>

#include <string>
#include <vector>

#include "wk/Json.h"
#include "wk/ReviewStatistics.h"
#include "wk/StudyMaterial.h"
#include "wk/Types.h"

using namespace kk;

namespace {

std::string reviewRecord(uint32_t id, const std::string& dataFields) {
    return "{\"id\":" + std::to_string(id) +
           ",\"object\":\"review_statistic\",\"url\":\"https://example.invalid/r\","
           "\"data_updated_at\":null,\"data\":{" +
           dataFields + "}}";
}

std::string statFields(uint32_t subject, bool hidden = false) {
    return "\"created_at\":\"2026-01-01T00:00:00.000000Z\",\"subject_id\":" +
           std::to_string(subject) +
           ",\"subject_type\":\"kanji\",\"meaning_correct\":3,\"meaning_incorrect\":1,"
           "\"meaning_max_streak\":2,\"meaning_current_streak\":1,\"reading_correct\":4,"
           "\"reading_incorrect\":0,\"reading_max_streak\":4,\"reading_current_streak\":4,"
           "\"percentage_correct\":75,\"hidden\":" +
           std::string(hidden ? "true" : "false");
}

// A review_statistics body with the given records and pages object.
std::string reviewBody(const std::string& records, const std::string& pages) {
    return "{\"data\":[" + records + "],\"pages\":" + pages + "}";
}

std::string joined(const std::vector<std::string>& items) {
    std::string out;
    for (const std::string& item : items) {
        if (!out.empty()) out += ",";
        out += item;
    }
    return out;
}

// Records 301..305 as used by the parity and truncation tests.
std::string sampleRecords() {
    std::vector<std::string> items;
    items.push_back(reviewRecord(301, statFields(10)));
    items.push_back(reviewRecord(302, statFields(11, true)));
    items.push_back(reviewRecord(303, statFields(0)));
    items.push_back(
        "{\"id\":304,\"object\":\"review_statistic\",\"data\":7}");  // data is not an object
    items.push_back(reviewRecord(
        305,
        "\"subject_id\":12,\"meaning_correct\":-4,\"reading_correct\":\"7\","
        "\"meaning_max_streak\":70000,\"percentage_correct\":150,\"hidden\":\"no\""));
    return joined(items);
}

const char* kSamplePages =
    "{\"next_url\":\"https://api.wanikani.com/v2/review_statistics?page_after_id=305\","
    "\"previous_url\":null,\"per_page\":500}";

void expectSameStatistics(const std::vector<ReviewStatistic>& a,
                          const std::vector<ReviewStatistic>& b) {
    TEST_ASSERT_EQUAL(a.size(), b.size());
    for (size_t i = 0; i < a.size() && i < b.size(); ++i) {
        TEST_ASSERT_EQUAL_UINT32(a[i].id, b[i].id);
        TEST_ASSERT_EQUAL_UINT32(a[i].subjectId, b[i].subjectId);
        TEST_ASSERT_EQUAL_UINT32(a[i].meaningCorrect, b[i].meaningCorrect);
        TEST_ASSERT_EQUAL_UINT32(a[i].meaningIncorrect, b[i].meaningIncorrect);
        TEST_ASSERT_EQUAL_UINT32(a[i].readingCorrect, b[i].readingCorrect);
        TEST_ASSERT_EQUAL_UINT32(a[i].readingIncorrect, b[i].readingIncorrect);
        TEST_ASSERT_EQUAL_UINT16(a[i].meaningMaxStreak, b[i].meaningMaxStreak);
        TEST_ASSERT_EQUAL_UINT16(a[i].meaningCurrentStreak, b[i].meaningCurrentStreak);
        TEST_ASSERT_EQUAL_UINT16(a[i].readingMaxStreak, b[i].readingMaxStreak);
        TEST_ASSERT_EQUAL_UINT16(a[i].readingCurrentStreak, b[i].readingCurrentStreak);
        TEST_ASSERT_EQUAL_UINT8(a[i].percentageCorrect, b[i].percentageCorrect);
        TEST_ASSERT_EQUAL(a[i].hidden ? 1 : 0, b[i].hidden ? 1 : 0);
    }
}

void expectSameMaterials(const std::vector<StudyMaterial>& a,
                         const std::vector<StudyMaterial>& b) {
    TEST_ASSERT_EQUAL(a.size(), b.size());
    for (size_t i = 0; i < a.size() && i < b.size(); ++i) {
        TEST_ASSERT_EQUAL_UINT32(a[i].subjectId, b[i].subjectId);
        TEST_ASSERT_EQUAL_STRING(a[i].meaningNote.c_str(), b[i].meaningNote.c_str());
        TEST_ASSERT_EQUAL_STRING(a[i].readingNote.c_str(), b[i].readingNote.c_str());
        TEST_ASSERT_EQUAL(a[i].meaningSynonyms.size(), b[i].meaningSynonyms.size());
        for (size_t j = 0; j < a[i].meaningSynonyms.size() && j < b[i].meaningSynonyms.size();
             ++j)
            TEST_ASSERT_EQUAL_STRING(a[i].meaningSynonyms[j].c_str(),
                                     b[i].meaningSynonyms[j].c_str());
        TEST_ASSERT_EQUAL(a[i].hidden ? 1 : 0, b[i].hidden ? 1 : 0);
    }
}

}  // namespace

static void test_mem21_study_stream_matches_dom_on_complete_page() {
    const std::string body =
        "{\"data\":["
        "{\"id\":900,\"object\":\"study_material\",\"data\":{\"subject_id\":10,"
        "\"meaning_note\":\"  Use this\\nfor eating.  \",\"reading_note\":null,"
        "\"meaning_synonyms\":[\"consume\",\"ingest\",\"\"],\"hidden\":false}},"
        "{\"id\":901,\"object\":\"study_material\",\"data\":{\"subject_id\":11,"
        "\"meaning_note\":\"Hidden note\",\"meaning_synonyms\":[\"x\"],\"hidden\":true}},"
        "{\"id\":902,\"object\":\"study_material\",\"data\":{\"subject_id\":0,"
        "\"meaning_note\":\"no subject\"}},"
        "{\"id\":903,\"object\":\"study_material\",\"data\":\"not an object\"},"
        "{\"id\":904,\"object\":\"study_material\",\"data\":{\"subject_id\":12,"
        "\"reading_note\":\"  \\u3088   \\u307f \",\"meaning_synonyms\":\"not array\","
        "\"hidden\":\"yes\"}}],"
        "\"pages\":{\"per_page\":500,\"next_url\":null,\"previous_url\":null}}";
    JsonParser p;
    JsonValue v;
    TEST_ASSERT_TRUE(p.parse(body, &v));
    const std::vector<StudyMaterial> dom = parseStudyMaterials(v);

    std::vector<StudyMaterial> streamed;
    TEST_ASSERT_TRUE(parseStudyMaterialsStream(body, &streamed));
    TEST_ASSERT_EQUAL(3, streamed.size());
    expectSameMaterials(dom, streamed);
    TEST_ASSERT_EQUAL_STRING("Use this for eating.", streamed[0].meaningNote.c_str());
    TEST_ASSERT_EQUAL(2, streamed[0].meaningSynonyms.size());
    TEST_ASSERT_TRUE(streamed[1].hidden);
    TEST_ASSERT_EQUAL_STRING("よ み", streamed[2].readingNote.c_str());
    TEST_ASSERT_TRUE(streamed[2].meaningSynonyms.empty());
    TEST_ASSERT_FALSE(streamed[2].hidden);
}

static void test_mem21_study_stream_decodes_escapes() {
    const std::string body =
        "{\"data\":[{\"id\":1,\"data\":{\"subject_id\":5,"
        "\"meaning_note\":\"  a\\tb \\u00e9 \\\"q\\\"  \\n\","
        "\"reading_note\":\"\\u3088\\/\\u307f\","
        "\"meaning_synonyms\":[\"\\u65e5\",\"a\\/b\",\"\\\\x\"]}}]}";
    JsonParser p;
    JsonValue v;
    TEST_ASSERT_TRUE(p.parse(body, &v));
    const std::vector<StudyMaterial> dom = parseStudyMaterials(v);

    std::vector<StudyMaterial> streamed;
    TEST_ASSERT_TRUE(parseStudyMaterialsStream(body, &streamed));
    expectSameMaterials(dom, streamed);
    TEST_ASSERT_EQUAL(1, streamed.size());
    TEST_ASSERT_EQUAL_STRING("a b \xC3\xA9 \"q\"", streamed[0].meaningNote.c_str());
    TEST_ASSERT_EQUAL_STRING("よ/み", streamed[0].readingNote.c_str());
    TEST_ASSERT_EQUAL(3, streamed[0].meaningSynonyms.size());
    TEST_ASSERT_EQUAL_STRING("日", streamed[0].meaningSynonyms[0].c_str());
    TEST_ASSERT_EQUAL_STRING("a/b", streamed[0].meaningSynonyms[1].c_str());
    TEST_ASSERT_EQUAL_STRING("\\x", streamed[0].meaningSynonyms[2].c_str());
}

static void test_mem21_study_empty_data_and_malformed() {
    std::vector<StudyMaterial> out = {StudyMaterial{}};
    TEST_ASSERT_TRUE(parseStudyMaterialsStream("{\"data\":[]}", &out));
    TEST_ASSERT_TRUE(out.empty());

    out.push_back(StudyMaterial{});
    TEST_ASSERT_FALSE(parseStudyMaterialsStream("{\"data\":[{\"id\":1,\"data\":{", &out));
    TEST_ASSERT_TRUE(out.empty());
    TEST_ASSERT_FALSE(parseStudyMaterialsStream("{\"data\":[]} trailing", &out));
}

static void test_mem21_review_stream_matches_dom_on_complete_page() {
    const std::string body =
        reviewBody(sampleRecords(), kSamplePages);
    JsonParser p;
    JsonValue v;
    TEST_ASSERT_TRUE(p.parse(body, &v));
    const std::vector<ReviewStatistic> dom = parseReviewStatistics(v);

    std::vector<ReviewStatistic> streamed;
    ReviewStatisticsPage page;
    TEST_ASSERT_TRUE(parseReviewStatisticsStream(body, &streamed, &page));
    expectSameStatistics(dom, streamed);

    // 303 (subject 0) and 304 (data is not an object) are skipped; 302 is hidden
    // and kept with its flag, as the DOM keeps it.
    TEST_ASSERT_EQUAL(3, streamed.size());
    TEST_ASSERT_EQUAL_UINT32(301, streamed[0].id);
    TEST_ASSERT_EQUAL_UINT32(10, streamed[0].subjectId);
    TEST_ASSERT_EQUAL_UINT8(75, streamed[0].percentageCorrect);
    TEST_ASSERT_EQUAL_UINT32(4, streamed[0].readingCorrect);
    TEST_ASSERT_TRUE(streamed[1].hidden);
    // Clamps and type rules: percentage capped at 100, streak at 65535, negative
    // and string counts read as 0, a string "hidden" is not a flag.
    TEST_ASSERT_EQUAL_UINT32(305, streamed[2].id);
    TEST_ASSERT_EQUAL_UINT8(100, streamed[2].percentageCorrect);
    TEST_ASSERT_EQUAL_UINT16(65535, streamed[2].meaningMaxStreak);
    TEST_ASSERT_EQUAL_UINT32(0, streamed[2].meaningCorrect);
    TEST_ASSERT_EQUAL_UINT32(0, streamed[2].readingCorrect);
    TEST_ASSERT_FALSE(streamed[2].hidden);

    // Cursor and page facts: the last complete record is 305, even though it is
    // kept, and all five complete records count toward the page size.
    TEST_ASSERT_TRUE(page.complete);
    TEST_ASSERT_EQUAL(5, page.records);
    TEST_ASSERT_EQUAL_UINT32(305, page.lastId);
    TEST_ASSERT_TRUE(page.nextUrlSeen);
    TEST_ASSERT_TRUE(page.hasNextUrl);
}

static void test_mem21_review_hidden_record_is_kept_and_not_applied() {
    const std::string body =
        reviewBody(reviewRecord(401, statFields(20, true)), "{\"next_url\":null}");
    std::vector<ReviewStatistic> stats;
    ReviewStatisticsPage page;
    TEST_ASSERT_TRUE(parseReviewStatisticsStream(body, &stats, &page));
    TEST_ASSERT_EQUAL(1, stats.size());
    TEST_ASSERT_TRUE(stats[0].hidden);

    std::vector<Subject> subjects(1);
    subjects[0].id = 20;
    TEST_ASSERT_EQUAL(0, applyReviewStatistics(stats, &subjects));
    TEST_ASSERT_FALSE(subjects[0].hasReviewStats);
}

static void test_mem21_review_truncated_mid_record_keeps_complete_records() {
    const std::string full = reviewBody(sampleRecords(), kSamplePages);
    // Cut in the middle of record 303 (skipped, but a complete record would count).
    const size_t cut = full.find("\"id\":303") + 40;
    const std::string body = full.substr(0, cut);

    std::vector<ReviewStatistic> stats;
    ReviewStatisticsPage page;
    TEST_ASSERT_FALSE(parseReviewStatisticsStream(body, &stats, &page));
    TEST_ASSERT_FALSE(page.complete);
    TEST_ASSERT_EQUAL(2, stats.size());
    TEST_ASSERT_EQUAL_UINT32(301, stats[0].id);
    TEST_ASSERT_EQUAL_UINT32(302, stats[1].id);
    TEST_ASSERT_EQUAL(2, page.records);
    TEST_ASSERT_EQUAL_UINT32(302, page.lastId);
    TEST_ASSERT_FALSE(page.nextUrlSeen);
    TEST_ASSERT_TRUE(reviewStatisticsContinues(page));
}

static void test_mem21_review_truncated_at_record_boundary() {
    const std::string full = reviewBody(sampleRecords(), kSamplePages);
    // Cut right after record 302 closes: the body ends at the comma before 303.
    const size_t cut = full.find(",{\"id\":303");
    const std::string body = full.substr(0, cut);

    std::vector<ReviewStatistic> stats;
    ReviewStatisticsPage page;
    TEST_ASSERT_FALSE(parseReviewStatisticsStream(body, &stats, &page));
    TEST_ASSERT_EQUAL(2, stats.size());
    TEST_ASSERT_EQUAL(2, page.records);
    TEST_ASSERT_EQUAL_UINT32(302, page.lastId);
}

static void test_mem21_review_truncated_with_no_complete_record_is_error() {
    const std::string full = reviewBody(sampleRecords(), kSamplePages);
    // Cut inside the first record: nothing complete, so no cursor either.
    const std::string body = full.substr(0, full.find("\"id\":301") + 5);

    std::vector<ReviewStatistic> stats = {ReviewStatistic{}};
    ReviewStatisticsPage page;
    TEST_ASSERT_FALSE(parseReviewStatisticsStream(body, &stats, &page));
    TEST_ASSERT_TRUE(stats.empty());
    TEST_ASSERT_EQUAL(0, page.records);
    TEST_ASSERT_EQUAL_UINT32(0, page.lastId);
    TEST_ASSERT_FALSE(page.complete);
    TEST_ASSERT_FALSE(reviewStatisticsContinues(page));

    // Garbage with no records is an error too, not an empty page.
    TEST_ASSERT_FALSE(parseReviewStatisticsStream("{\"data\":[{\"id", &stats, &page));
    TEST_ASSERT_FALSE(reviewStatisticsContinues(page));
}

static void test_mem21_review_next_url_null_present_and_absent() {
    const std::string one = reviewRecord(501, statFields(30));

    ReviewStatisticsPage page;
    std::vector<ReviewStatistic> stats;

    // next_url null: the page is the last one, whatever its size.
    TEST_ASSERT_TRUE(parseReviewStatisticsStream(reviewBody(one, "{\"next_url\":null}"), &stats,
                                                 &page));
    TEST_ASSERT_TRUE(page.nextUrlSeen);
    TEST_ASSERT_FALSE(page.hasNextUrl);
    TEST_ASSERT_FALSE(reviewStatisticsContinues(page));

    // next_url present, placed before data: the next page is requested even
    // when this one is short.
    const std::string before =
        "{\"pages\":{\"next_url\":\"https://x.invalid/next\"},\"data\":[" + one + "]}";
    TEST_ASSERT_TRUE(parseReviewStatisticsStream(before, &stats, &page));
    TEST_ASSERT_TRUE(page.nextUrlSeen);
    TEST_ASSERT_TRUE(page.hasNextUrl);
    TEST_ASSERT_TRUE(reviewStatisticsContinues(page));

    // No pages object: a short page ends the walk, a full page continues.
    TEST_ASSERT_TRUE(parseReviewStatisticsStream("{\"data\":[" + one + "]}", &stats, &page));
    TEST_ASSERT_FALSE(page.nextUrlSeen);
    TEST_ASSERT_FALSE(reviewStatisticsContinues(page));

    std::vector<std::string> full;
    for (uint32_t id = 1; id <= kReviewStatisticsPageSize; ++id)
        full.push_back(reviewRecord(id, statFields(id)));
    TEST_ASSERT_TRUE(parseReviewStatisticsStream("{\"data\":[" + joined(full) + "]}", &stats,
                                                 &page));
    TEST_ASSERT_EQUAL(kReviewStatisticsPageSize, page.records);
    TEST_ASSERT_EQUAL(kReviewStatisticsPageSize, stats.size());
    TEST_ASSERT_TRUE(reviewStatisticsContinues(page));
    TEST_ASSERT_EQUAL_UINT32(500, page.lastId);
}

static void test_mem21_review_continuation_rules() {
    ReviewStatisticsPage truncated;
    truncated.lastId = 77;
    truncated.records = 3;
    truncated.complete = false;
    TEST_ASSERT_TRUE(reviewStatisticsContinues(truncated));

    // A truncated page with an unknown cursor cannot be continued.
    truncated.lastId = 0;
    TEST_ASSERT_FALSE(reviewStatisticsContinues(truncated));

    ReviewStatisticsPage complete;
    complete.complete = true;
    complete.lastId = 9;
    complete.records = kReviewStatisticsPageSize;
    TEST_ASSERT_TRUE(reviewStatisticsContinues(complete));

    complete.records = kReviewStatisticsPageSize - 1;
    TEST_ASSERT_FALSE(reviewStatisticsContinues(complete));

    complete.nextUrlSeen = true;
    complete.hasNextUrl = true;
    TEST_ASSERT_TRUE(reviewStatisticsContinues(complete));
    complete.hasNextUrl = false;
    complete.records = kReviewStatisticsPageSize;
    TEST_ASSERT_FALSE(reviewStatisticsContinues(complete));
}

static void test_mem21_review_empty_data_array() {
    const std::string body = reviewBody("", "{\"next_url\":null,\"previous_url\":null}");
    JsonParser p;
    JsonValue v;
    TEST_ASSERT_TRUE(p.parse(body, &v));
    TEST_ASSERT_TRUE(parseReviewStatistics(v).empty());

    std::vector<ReviewStatistic> stats = {ReviewStatistic{}};
    ReviewStatisticsPage page;
    TEST_ASSERT_TRUE(parseReviewStatisticsStream(body, &stats, &page));
    TEST_ASSERT_TRUE(stats.empty());
    TEST_ASSERT_TRUE(page.complete);
    TEST_ASSERT_EQUAL(0, page.records);
    TEST_ASSERT_FALSE(reviewStatisticsContinues(page));

    // A body without a data array is valid and empty, as in the DOM parser.
    TEST_ASSERT_TRUE(parseReviewStatisticsStream("{}", &stats, &page));
    TEST_ASSERT_TRUE(stats.empty());
    TEST_ASSERT_TRUE(page.complete);
}

void run_mem21_tests() {
    RUN_TEST(test_mem21_study_stream_matches_dom_on_complete_page);
    RUN_TEST(test_mem21_study_stream_decodes_escapes);
    RUN_TEST(test_mem21_study_empty_data_and_malformed);
    RUN_TEST(test_mem21_review_stream_matches_dom_on_complete_page);
    RUN_TEST(test_mem21_review_hidden_record_is_kept_and_not_applied);
    RUN_TEST(test_mem21_review_truncated_mid_record_keeps_complete_records);
    RUN_TEST(test_mem21_review_truncated_at_record_boundary);
    RUN_TEST(test_mem21_review_truncated_with_no_complete_record_is_error);
    RUN_TEST(test_mem21_review_next_url_null_present_and_absent);
    RUN_TEST(test_mem21_review_continuation_rules);
    RUN_TEST(test_mem21_review_empty_data_array);
}
