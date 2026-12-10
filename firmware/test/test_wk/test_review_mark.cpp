// REV-13: mark a correct answer wrong (R13 `rv.markwr`). Pure queue behaviour,
// the local journal's withdrawn record ('W') and the R13 registry row.
#include <unity.h>

#include <cstring>

#include "wk/Journal.h"
#include "wk/ReviewQueue.h"
#include "wk/SettingsModel.h"
#include "wk/Types.h"

using namespace kk;

namespace {

Subject markKanji(uint32_t id) {
    Subject s;
    s.id = id;
    s.type = SubjectType::Kanji;
    s.level = 4;
    s.meanings = {{"eat", true, true}};
    s.readings = {{"たべ", true, true, ReadingType::Kunyomi}};
    return s;
}

Assignment markAssignment(uint32_t id, const Subject& subject) {
    Assignment a;
    a.id = id;
    a.subjectId = subject.id;
    a.type = subject.type;
    a.srsStage = 3;
    a.availableAt = 100;
    return a;
}

// A queue with `count` kanji, meaning first and both parts back to back so the
// first correct answer leaves the item open and the second completes it.
void buildMarkQueue(ReviewQueue* q, std::vector<Subject>* subjects,
                    std::vector<Assignment>* assignments, uint32_t count) {
    for (uint32_t i = 1; i <= count; ++i) {
        subjects->push_back(markKanji(i));
        assignments->push_back(markAssignment(100 + i, subjects->back()));
    }
    q->setFirstPart(FirstPart::Meaning);
    q->setBackToBack(true);
    q->build(*assignments, *subjects, 1000, 0);
}

int subjectIndex(const ReviewQueue& q, uint32_t subjectId) {
    const std::vector<SessionItem>& queue = q.queue();
    for (size_t i = 0; i < queue.size(); ++i)
        if (queue[i].subjectId == subjectId) return static_cast<int>(i);
    return -1;
}

// ------------------------------------------------------------- REV-13 queue

static void test_mark_wrong_reopens_completed_item() {
    const Subject s = markKanji(1);
    ReviewQueue q;
    q.setFirstPart(FirstPart::Meaning);
    q.setBackToBack(true);
    q.build({markAssignment(10, s)}, {s}, 1000);

    TEST_ASSERT_FALSE(q.answer(AnswerStatus::Correct).completed);  // meaning
    TEST_ASSERT_TRUE(q.answer(AnswerStatus::Correct).completed);   // reading
    TEST_ASSERT_TRUE(q.empty());
    TEST_ASSERT_EQUAL(1, q.completedCount());

    TEST_ASSERT_TRUE(q.markLastCorrectWrong());
    TEST_ASSERT_EQUAL(0, q.completedCount());
    TEST_ASSERT_EQUAL(1, q.remaining());
    const SessionItem* item = q.current();
    TEST_ASSERT_NOT_NULL(item);
    // The last correct answer was the reading: the item comes back at the
    // front with only that part pending again.
    TEST_ASSERT_EQUAL_UINT32(10, item->assignmentId);
    TEST_ASSERT_TRUE(item->meaningDone);
    TEST_ASSERT_FALSE(item->readingDone);
    TEST_ASSERT_EQUAL(0, item->incorrectMeaning);
    TEST_ASSERT_EQUAL(1, item->incorrectReading);
    TEST_ASSERT_EQUAL(ReviewPart::Reading, q.part());
}

static void test_mark_wrong_open_item_requeues_part() {
    std::vector<Subject> subjects;
    std::vector<Assignment> assignments;
    ReviewQueue q;
    buildMarkQueue(&q, &subjects, &assignments, 6);
    const uint32_t failed = q.current()->subjectId;

    TEST_ASSERT_FALSE(q.answer(AnswerStatus::Correct).completed);  // meaning
    TEST_ASSERT_EQUAL(failed, q.current()->subjectId);
    TEST_ASSERT_EQUAL(ReviewPart::Reading, q.part());

    TEST_ASSERT_TRUE(q.markLastCorrectWrong());
    // Still six items, the marked one moved kRequeueGap places back with its
    // meaning pending and a counted mistake.
    TEST_ASSERT_EQUAL(6, q.remaining());
    TEST_ASSERT_NOT_EQUAL(failed, q.current()->subjectId);
    const int index = subjectIndex(q, failed);
    TEST_ASSERT_EQUAL(static_cast<int>(ReviewQueue::kRequeueGap), index);
    const SessionItem& later = q.queue()[static_cast<size_t>(index)];
    TEST_ASSERT_FALSE(later.meaningDone);
    TEST_ASSERT_FALSE(later.readingDone);
    TEST_ASSERT_EQUAL(1, later.incorrectMeaning);
    TEST_ASSERT_EQUAL(0, later.incorrectReading);
    TEST_ASSERT_FALSE(later.meaningAttempted);
}

static void test_mark_wrong_completed_item_returns_after_gap() {
    // Reviewer fix: a completed item that is marked wrong is requeued like a
    // wrong answer (kRequeueGap later), not asked again at once, and the
    // queue's part follows the item that is now first.
    std::vector<Subject> subjects;
    std::vector<Assignment> assignments;
    ReviewQueue q;
    buildMarkQueue(&q, &subjects, &assignments, 6);
    const uint32_t done = q.current()->subjectId;
    TEST_ASSERT_FALSE(q.answer(AnswerStatus::Correct).completed);  // meaning
    TEST_ASSERT_TRUE(q.answer(AnswerStatus::Correct).completed);   // reading
    TEST_ASSERT_EQUAL(5, q.remaining());

    TEST_ASSERT_TRUE(q.markLastCorrectWrong());
    TEST_ASSERT_EQUAL(6, q.remaining());
    TEST_ASSERT_EQUAL(0, q.completedCount());
    TEST_ASSERT_NOT_EQUAL(done, q.current()->subjectId);
    const int index = subjectIndex(q, done);
    TEST_ASSERT_EQUAL(static_cast<int>(ReviewQueue::kRequeueGap), index);
    const SessionItem& later = q.queue()[static_cast<size_t>(index)];
    TEST_ASSERT_TRUE(later.meaningDone);
    TEST_ASSERT_FALSE(later.readingDone);
    TEST_ASSERT_EQUAL(1, later.incorrectReading);
    // The current part belongs to the new front item, which has nothing done.
    TEST_ASSERT_FALSE(q.current()->meaningDone);
    TEST_ASSERT_FALSE(q.current()->readingDone);
}

static void test_mark_wrong_counts_mistake() {
    const Subject s = markKanji(1);
    ReviewQueue q;
    q.setFirstPart(FirstPart::Meaning);
    q.setBackToBack(true);
    q.build({markAssignment(10, s)}, {s}, 1000);

    q.answer(AnswerStatus::Correct);  // meaning, the item stays open
    TEST_ASSERT_TRUE(q.markLastCorrectWrong());
    TEST_ASSERT_EQUAL(1, q.current()->incorrectMeaning);
    TEST_ASSERT_EQUAL(0, q.current()->incorrectReading);
    TEST_ASSERT_EQUAL(1, q.remaining());
    TEST_ASSERT_EQUAL(0, q.completedCount());
}

static void test_mark_wrong_noop_without_correct() {
    const Subject s = markKanji(1);
    ReviewQueue q;
    q.setFirstPart(FirstPart::Meaning);
    q.setBackToBack(true);
    q.build({markAssignment(10, s)}, {s}, 1000);

    // No answer yet.
    TEST_ASSERT_FALSE(q.markLastCorrectWrong());
    // A wrong answer is not a correct one to take back.
    q.answer(AnswerStatus::Incorrect);
    TEST_ASSERT_FALSE(q.markLastCorrectWrong());
    TEST_ASSERT_EQUAL(1, q.remaining());
    TEST_ASSERT_EQUAL(0, q.completedCount());
}

static void test_mark_wrong_twice_is_noop() {
    const Subject s = markKanji(1);
    ReviewQueue q;
    q.setFirstPart(FirstPart::Meaning);
    q.setBackToBack(true);
    q.build({markAssignment(10, s)}, {s}, 1000);

    q.answer(AnswerStatus::Correct);
    TEST_ASSERT_TRUE(q.markLastCorrectWrong());
    const size_t remaining = q.remaining();
    const uint16_t mistakes = q.current()->incorrectMeaning;

    TEST_ASSERT_FALSE(q.markLastCorrectWrong());  // the first press consumed it
    TEST_ASSERT_EQUAL(remaining, q.remaining());
    TEST_ASSERT_EQUAL(mistakes, q.current()->incorrectMeaning);
    TEST_ASSERT_EQUAL(0, q.completedCount());
}

static void test_mark_wrong_then_accept_completes() {
    const Subject s = markKanji(1);
    ReviewQueue q;
    q.setFirstPart(FirstPart::Meaning);
    q.setBackToBack(true);
    q.build({markAssignment(10, s)}, {s}, 1000);

    q.answer(AnswerStatus::Correct);  // meaning
    q.answer(AnswerStatus::Correct);  // reading completes the item
    TEST_ASSERT_TRUE(q.markLastCorrectWrong());
    TEST_ASSERT_EQUAL(1, q.current()->incorrectReading);

    // REV-04 C runs on the NOT QUITE frame: undo the counted mistake, then
    // accept the reading again. The item completes with no mistake left.
    TEST_ASSERT_TRUE(q.undoLastIncorrect());
    q.setWrongAnswerOverride('C');
    const AnswerOutcome o = q.answer(AnswerStatus::Correct);
    TEST_ASSERT_TRUE(o.completed);
    TEST_ASSERT_EQUAL(1, q.completedCount());
    TEST_ASSERT_EQUAL(0, q.completed().front().incorrectReading);
    TEST_ASSERT_EQUAL_CHAR('C', q.completed().front().wrongAnswerOverride);
}

// ------------------------------------------------------------- REV-13 journal

static void test_mark_wrong_journal_record_withdrawn() {
    JournalRecord record;
    record.completedAt = 1760000000;
    record.subjectId = 42;
    record.assignmentId = 4242;
    record.srsBefore = 3;
    record.offline = true;
    record.practice = true;
    journalPatchOverride(&record, 'W');
    TEST_ASSERT_EQUAL_CHAR('W', record.wrongAnswerOverride);
    TEST_ASSERT_TRUE(journalRecordWithdrawn(record));

    uint8_t encoded[kJournalRecordBytes];
    journalEncodeRecord(record, encoded);
    JournalRecord decoded;
    TEST_ASSERT_TRUE(journalDecodeRecord(encoded, &decoded));
    TEST_ASSERT_EQUAL_CHAR('W', decoded.wrongAnswerOverride);
    TEST_ASSERT_TRUE(journalRecordWithdrawn(decoded));
    // The existing flags keep their meaning with the new override.
    TEST_ASSERT_TRUE(decoded.offline);
    TEST_ASSERT_TRUE(decoded.practice);
    TEST_ASSERT_EQUAL(3, decoded.srsBefore);

    // C and A stay distinct and are not withdrawn.
    journalPatchOverride(&record, 'A');
    journalEncodeRecord(record, encoded);
    TEST_ASSERT_TRUE(journalDecodeRecord(encoded, &decoded));
    TEST_ASSERT_EQUAL_CHAR('A', decoded.wrongAnswerOverride);
    TEST_ASSERT_FALSE(journalRecordWithdrawn(decoded));

    journalPatchOverride(&record, 'C');
    journalEncodeRecord(record, encoded);
    TEST_ASSERT_TRUE(journalDecodeRecord(encoded, &decoded));
    TEST_ASSERT_EQUAL_CHAR('C', decoded.wrongAnswerOverride);
    TEST_ASSERT_FALSE(journalRecordWithdrawn(decoded));

    // An invalid patch value leaves the record untouched.
    journalPatchOverride(&record, 'Z');
    TEST_ASSERT_EQUAL_CHAR('C', record.wrongAnswerOverride);
}

// ------------------------------------------------------------- REV-13 setting

static void test_mark_wrong_off_has_no_key() {
    const SettingDef* def = settingById("R13");
    TEST_ASSERT_NOT_NULL(def);
    TEST_ASSERT_EQUAL_STRING("rv.markwr", def->nvsKey);
    TEST_ASSERT_EQUAL_STRING("Mark correct as wrong", def->label);
    TEST_ASSERT_EQUAL_STRING("Backspace marks the answer wrong", def->help);
    TEST_ASSERT_EQUAL(0, def->defaultValue);  // Off, WaniKani has no such action
    TEST_ASSERT_TRUE(std::strlen(def->help) <= 38);
    char value[24];
    settingValueLabel(*def, def->defaultValue, value, sizeof value);
    TEST_ASSERT_EQUAL_STRING("Off", value);
    settingValueLabel(*def, 1, value, sizeof value);
    TEST_ASSERT_EQUAL_STRING("On", value);
}

}  // namespace

void run_review_mark_tests() {
    RUN_TEST(test_mark_wrong_reopens_completed_item);
    RUN_TEST(test_mark_wrong_open_item_requeues_part);
    RUN_TEST(test_mark_wrong_completed_item_returns_after_gap);
    RUN_TEST(test_mark_wrong_counts_mistake);
    RUN_TEST(test_mark_wrong_noop_without_correct);
    RUN_TEST(test_mark_wrong_twice_is_noop);
    RUN_TEST(test_mark_wrong_then_accept_completes);
    RUN_TEST(test_mark_wrong_journal_record_withdrawn);
    RUN_TEST(test_mark_wrong_off_has_no_key);
}
