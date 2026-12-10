#pragma once
// The review session queue: freeze a batch of due assignments, ask each item's
// meaning and reading in the R4 order (random per item by default), requeue
// mistakes a few items later, and complete an item only when every required
// part is correct. Pure C++, no Arduino.
#include <cstdint>
#include <vector>

#include "wk/AnswerChecker.h"
#include "wk/Types.h"
#include "wk/Xorshift.h"

namespace kk {

enum class ReviewPart : uint8_t { None, Meaning, Reading };

// R4 `rv.first` (03-settings.md): which part an item asks first. Random draws
// the choice once per item when the queue is built, so a seed reproduces it.
enum class FirstPart : uint8_t { Meaning, Reading, Random };

// NVS value -> strategy: 1 Meaning, 0 Reading, 2 Random. Anything else is
// Random, the R4 default.
FirstPart firstPartFromValue(int value);

// R2 `rv.order` (03-settings.md). The values match the NVS choice values:
// Account keeps the `/user` presentation order and makes no extra request;
// every other strategy orders the frozen due set before the batch limit.
enum class ReviewOrderStrategy : uint8_t {
    Account = 0,
    Random = 1,
    LowestLevelFirst = 2,
    CurrentLevelFirst = 3,
    SrsAscending = 4,
    SrsDescending = 5,
    OldestAvailableFirst = 6,
};

// Clamps an NVS value to a known strategy; anything else is Account.
ReviewOrderStrategy reviewOrderStrategyFromValue(int value);
const char* reviewOrderStrategyName(ReviewOrderStrategy strategy);

// subject_id -> level for the level strategies. Subjects missing from the
// list (or with level 0) are unknown and sort last.
struct ReviewLevel {
    uint32_t subjectId = 0;
    uint8_t level = 0;
};

// Pure selection over the frozen due set: filters due(), orders the items,
// applies R3 type grouping and returns at most `limit` subject ids (0 = all).
// `levels` is only read by the level strategies. Random uses `seed`; the other
// strategies are deterministic and do not depend on `seed`.
std::vector<uint32_t> selectDueSubjectIds(const std::vector<Assignment>& assignments,
                                          const std::vector<ReviewLevel>& levels,
                                          ReviewOrderStrategy strategy, uint8_t currentLevel,
                                          bool typeOrder, uint32_t now, size_t limit,
                                          uint32_t seed);

// REV-06: true when an auto-advance delay is set and the feedback frame has
// been visible for at least that long. A zero delay never advances.
bool autoAdvanceDue(uint32_t delayMs, uint32_t elapsedMs);

struct SessionItem {
    uint32_t assignmentId = 0;
    uint32_t subjectId = 0;
    SubjectType type = SubjectType::Kanji;
    uint8_t level = 0;
    uint8_t srsStage = 0;
    // WaniKani `available_at` (Unix seconds); 0 = null. REV-08 orders by it.
    uint32_t availableAt = 0;
    bool needsMeaning = true;
    bool needsReading = false;
    // R4: true when the reading is this item's first part. Fixed by build()
    // (or by the R4 setting); requeues keep it, so the order is not redrawn.
    bool readingFirst = false;
    bool meaningDone = false;
    bool readingDone = false;
    bool meaningAttempted = false;
    bool readingAttempted = false;
    uint16_t incorrectMeaning = 0;
    uint16_t incorrectReading = 0;
    // REV-04: 'C' when the user marked a wrong part correct, 'A' when they
    // asked it again; 0 otherwise. Local-only journal metadata.
    char wrongAnswerOverride = 0;
};

struct AnswerOutcome {
    bool counted = false;     // an incorrect answer was recorded
    bool advanced = false;    // the current part changed or the item moved
    bool completed = false;   // all required parts are correct
    bool requeued = false;    // the item went back into the queue
};

class ReviewQueue {
public:
    // `assignments` need srsStage 1..8 and availableAt <= now. Subjects are
    // matched by id; an assignment without a subject is skipped. `limit` 0
    // means every due item; otherwise at most that many are frozen.
    void build(const std::vector<Assignment>& assignments, const std::vector<Subject>& subjects,
               uint32_t now, size_t limit = 20, uint32_t seed = 0x9E3779B9u);

    // Local practice over lesson subjects: no due filter and assignmentId 0.
    // This is the lesson batch quiz: the first part is random per item and
    // back-to-back stays on, whatever setFirstPart()/setBackToBack() say.
    // Wrong parts requeue exactly like a review. `limit` 0 means every subject.
    void buildPractice(const std::vector<Subject>& subjects, size_t limit = 0,
                       uint32_t seed = 0x9E3779B9u);
    // Same without copying the lesson batch's subjects.
    void buildPractice(const std::vector<const Subject*>& subjects, size_t limit = 0,
                       uint32_t seed = 0x9E3779B9u);

    bool empty() const { return queue_.empty(); }
    size_t remaining() const { return queue_.size(); }
    size_t completedCount() const { return completed_.size(); }
    const std::vector<SessionItem>& queue() const { return queue_; }
    const std::vector<SessionItem>& completed() const { return completed_; }

    const SessionItem* current() const { return queue_.empty() ? nullptr : &queue_.front(); }
    ReviewPart part() const { return part_; }

    // R4: which part each item asks first. Call before build(); defaults to
    // Random, WaniKani's behaviour. Random is drawn per item, not per session.
    void setFirstPart(FirstPart firstPart) { firstPart_ = firstPart; }
    FirstPart firstPart() const { return firstPart_; }

    // REV-09 / R5: on keeps both parts of one item together; off interleaves
    // the next item after each answered part. Call before build(); defaults to
    // off, WaniKani's behaviour.
    void setBackToBack(bool backToBack) { backToBack_ = backToBack; }
    bool backToBack() const { return backToBack_; }

    // WaniKani `reviews_presentation_order`. Call before build(); shuffled is
    // the default. lower_levels_first keeps the shuffle inside each level.
    // Only the Account strategy reads it.
    void setLowerLevelsFirst(bool lowerLevelsFirst) { lowerLevelsFirst_ = lowerLevelsFirst; }
    bool lowerLevelsFirst() const { return lowerLevelsFirst_; }

    // REV-08: R2 selects the due-set order. Call before build(); Account is the
    // default and reproduces the shuffle/lower-levels behaviour above.
    void setOrderStrategy(ReviewOrderStrategy strategy) { orderStrategy_ = strategy; }
    ReviewOrderStrategy orderStrategy() const { return orderStrategy_; }
    // R2 "Current level first": the account's current level.
    void setCurrentLevel(uint8_t level) { currentLevel_ = level; }
    uint8_t currentLevel() const { return currentLevel_; }
    // R3: radicals, then kanji, then vocabulary/kanji-vocabulary inside the
    // chosen order.
    void setTypeOrder(bool typeOrder) { typeOrder_ = typeOrder; }
    bool typeOrder() const { return typeOrder_; }

    // Critical subjects move before the rest, preserving the normal order
    // inside both groups. Call before build(); the list is cleared by build.
    void setCriticalSubjectIds(const std::vector<uint32_t>& ids) {
        criticalSubjectIds_ = ids;
    }

    // Applies one answer to the current part. Warning leaves the item and the
    // part untouched (the UI retries the same answer). Incorrect increments the
    // counter and either switches to the other part or requeues the item. A
    // correct part also requeues the item when the other part was answered
    // wrong already, so the failed part is not asked immediately.
    AnswerOutcome answer(AnswerStatus status);

    // REV-04: undo the last incorrect answer (when its item is still queued).
    // The matching counter is decremented, that part's attempted flag cleared
    // and the item moved back to the front with the failed part selected.
    // Returns false when no incorrect answer is recorded or the item is gone.
    bool undoLastIncorrect();

    // REV-04: ask the front item again later, with no mistake and both parts
    // unanswered again. Use after undoLastIncorrect().
    void askAgain();

    // REV-13: undo the last correct answer and count it as a mistake. A part
    // that completed its item takes the item back from completed(); a part of a
    // still-open item takes it from the queue. Either way that part is pending
    // again and the item is requeued with requeueFront(), kRequeueGap items
    // later, as a wrong answer is. The
    // matching wrong counter goes up by one and REV-04's undoLastIncorrect()
    // then refers to it, so C/A still work on the NOT QUITE frame. False when
    // no correct answer is recorded (or its item is gone).
    bool markLastCorrectWrong();

    // REV-04: tag the front item for the local journal ('C' or 'A').
    void setWrongAnswerOverride(char overrideValue) {
        if (!queue_.empty()) queue_.front().wrongAnswerOverride = overrideValue;
    }

    // Drop the current item (the user skipped it). It is not submitted.
    void skip();

    // REV-05: keep the current item plus queued items with one part done and
    // drop untouched items. The current part is unchanged. Returns remaining().
    size_t wrapUp();

    // Requeue gap: mistakes return this many items later.
    static constexpr size_t kRequeueGap = 4;

private:
    void setPart(SessionItem& item);
    // R4: sets item.readingFirst from `mode`; Random draws from rng_.
    void assignFirstPart(SessionItem& item, FirstPart mode);
    void prepareItem(SessionItem& item);
    void requeueFront();
    // REV-09: move the front item to a random position after at least one
    // other item, without resetting its attempted flags.
    void interleaveFront();

    // A vector, not a deque: a libstdc++ deque allocates its map and a 512 B
    // node even when empty, so every `ReviewQueue{}` left heap blocks behind in
    // the middle of the heap after a session (2026-11-20, TLS then failed for
    // lack of two 16.7 KB blocks). Front erases are cheap at session sizes.
    std::vector<SessionItem> queue_;
    std::vector<SessionItem> completed_;
    ReviewPart part_ = ReviewPart::None;
    // REV-04: the last Incorrect answer, kept until it is undone or replaced.
    uint32_t lastIncorrectAssignmentId_ = 0;
    uint32_t lastIncorrectSubjectId_ = 0;
    ReviewPart lastIncorrectPart_ = ReviewPart::None;
    // REV-13: the last correct answer, kept until it is marked wrong, replaced
    // by another answer, or its item leaves the queue.
    uint32_t lastCorrectAssignmentId_ = 0;
    uint32_t lastCorrectSubjectId_ = 0;
    ReviewPart lastCorrectPart_ = ReviewPart::None;
    bool lastCorrectCompleted_ = false;
    FirstPart firstPart_ = FirstPart::Random;
    bool lowerLevelsFirst_ = false;
    ReviewOrderStrategy orderStrategy_ = ReviewOrderStrategy::Account;
    uint8_t currentLevel_ = 0;
    bool typeOrder_ = false;
    bool backToBack_ = false;
    // xorshift32 (MEM-11): 4 bytes, not std::mt19937's ~2.5 KB. Seeded by build().
    Xorshift32 rng_{0x9E3779B9u};
    std::vector<uint32_t> criticalSubjectIds_;
};

}  // namespace kk
