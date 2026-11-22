#pragma once
// Per-subject review statistics from GET /review_statistics: correct/incorrect
// counts, streaks and WaniKani's overall percentage. They are merged into the
// cached Subject for the review header and the session summary. Pure C++.
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

#include "wk/Json.h"
#include "wk/Types.h"

namespace kk {

struct ReviewStatistic {
    uint32_t id = 0;  // review_statistics resource id, for page_after_id
    uint32_t subjectId = 0;
    uint32_t meaningCorrect = 0;
    uint32_t meaningIncorrect = 0;
    uint32_t readingCorrect = 0;
    uint32_t readingIncorrect = 0;
    uint16_t meaningMaxStreak = 0;
    uint16_t meaningCurrentStreak = 0;
    uint16_t readingMaxStreak = 0;
    uint16_t readingCurrentStreak = 0;
    uint8_t percentageCorrect = 0;
    bool hidden = false;

    uint32_t totalAnswers() const {
        const uint64_t total = static_cast<uint64_t>(meaningCorrect) + meaningIncorrect +
                               readingCorrect + readingIncorrect;
        return total > 0xFFFFFFFFu ? 0xFFFFFFFFu : static_cast<uint32_t>(total);
    }
};

std::vector<ReviewStatistic> parseReviewStatistics(const JsonValue& root);

// What a streamed review_statistics page reported (MEM-21).
struct ReviewStatisticsPage {
    size_t records = 0;        // complete record objects in data, skipped ones included
    uint32_t lastId = 0;       // id of the last complete record; 0 when none or no id
    bool complete = false;     // the whole body parsed
    bool nextUrlSeen = false;  // pages.next_url appeared anywhere in the body
    bool hasNextUrl = false;   // ... and was a string (null means no further page)
};

// WaniKani returns up to this many records per page.
constexpr size_t kReviewStatisticsPageSize = 500;

// Streaming counterpart of parseReviewStatistics: the same records from a body
// without a JSON DOM. A record counts once its object closes, so a body cut
// mid-record keeps only its complete records. Returns true when the whole body
// parsed. On false, `out` still holds the complete records and `page` the last
// complete id, so the caller can continue after page->lastId. Clears both
// before parsing.
bool parseReviewStatisticsStream(std::string_view body, std::vector<ReviewStatistic>* out,
                                 ReviewStatisticsPage* page);

// Whether the page after `page` should be requested. Never without a cursor. A
// truncated page continues after its last complete id. A complete page follows
// next_url when it was seen; otherwise only a full page (500 records) continues.
bool reviewStatisticsContinues(const ReviewStatisticsPage& page);

// Copies the statistics into matching subjects. Hidden statistics are skipped.
// Returns the number of subjects changed.
size_t applyReviewStatistics(const std::vector<ReviewStatistic>& statistics,
                             std::vector<Subject>* subjects);

}  // namespace kk
