#include "platform/WkReviewStatistics.h"

#include <algorithm>
#include <utility>

#include "platform/WkClient.h"
#include "platform/WkJson.h"
#include "wk/Json.h"

namespace kk {

namespace {
String idList(const std::vector<uint32_t>& ids, size_t begin, size_t end) {
    String s;
    for (size_t i = begin; i < end; ++i) {
        if (i > begin) s += ',';
        s += String(static_cast<unsigned long>(ids[i]));
    }
    return s;
}

}  // namespace

std::vector<ReviewStatistic> fetchReviewStatistics(const String& token,
                                                   const std::vector<uint32_t>& subjectIds,
                                                   size_t batch) {
    std::vector<ReviewStatistic> out;
    if (subjectIds.empty() || batch == 0) return out;
    for (size_t begin = 0; begin < subjectIds.size(); begin += batch) {
        const size_t end = std::min(subjectIds.size(), begin + batch);
        const String path = "/v2/review_statistics?subject_ids=" + idList(subjectIds, begin, end);
        WkReviewStatisticsResult r =
            wkGetReviewStatisticsRetry(path, token, 32768, /*acceptPartial=*/false, 12000);
        if (r.http.httpCode != 200) {
            Serial.printf("[stats] HTTP %d for %u ids\n", r.http.httpCode,
                          static_cast<unsigned>(end - begin));
            if (r.http.httpCode == 401 || r.http.httpCode == 403) {
                Serial.println("[stats] continuing without review statistics");
                break;
            }
            if (r.http.httpCode == 429) {
                Serial.println("[stats] rate limited; stopping batches");
                break;
            }
            continue;
        }
        if (!r.parsed) {
            Serial.printf("[stats] JSON failed: len=%u trunc=%d\n",
                          static_cast<unsigned>(r.http.body.size()), r.http.truncated ? 1 : 0);
            continue;
        }
        Serial.printf("[stats] %u statistics for %u ids\n",
                      static_cast<unsigned>(r.statistics.size()),
                      static_cast<unsigned>(end - begin));
        for (ReviewStatistic& stat : r.statistics) out.push_back(std::move(stat));
    }
    return out;
}

CriticalStatistics fetchCriticalStatistics(const String& token, uint8_t maxPercent) {
    // Ten requests at most. A full page is 500 records, but a body is capped at
    // 32 KB, so a page usually arrives truncated; its complete records are kept
    // and the next request starts after the last one (MEM-21).
    constexpr int kMaxPages = 10;
    CriticalStatistics result;
    uint32_t cursor = 0;
    bool more = false;
    for (int page = 1; page <= kMaxPages; ++page) {
        String path = "/v2/review_statistics?percentages_less_than=";
        path += String(static_cast<unsigned>(maxPercent));
        path += "&hidden=false";
        if (cursor) {
            path += "&page_after_id=";
            path += String(static_cast<unsigned long>(cursor));
        }
        WkReviewStatisticsResult r =
            wkGetReviewStatisticsRetry(path, token, 32768, /*acceptPartial=*/true, 12000);
        if (r.http.httpCode != 200) {
            result.httpCode = r.http.httpCode;
            result.error = "review_statistics HTTP " + String(r.http.httpCode);
            return result;
        }
        if (!r.parsed) {
            result.error = "review_statistics JSON";
            return result;
        }
        const size_t kept = r.statistics.size();
        Serial.printf("[critical] page %d: %u statistics (%s), cursor %lu\n", page,
                      static_cast<unsigned>(kept), r.page.complete ? "complete" : "truncated",
                      static_cast<unsigned long>(r.page.lastId));
        more = reviewStatisticsContinues(r.page);
        for (ReviewStatistic& stat : r.statistics) result.statistics.push_back(std::move(stat));
        if (!more) break;
        cursor = r.page.lastId;
    }
    if (more)
        Serial.printf("[critical] stopped at the %d-request cap with %u statistics\n", kMaxPages,
                      static_cast<unsigned>(result.statistics.size()));
    result.ok = true;
    return result;
}

size_t attachReviewStatistics(const String& token, std::vector<Subject>* subjects) {
    if (!subjects || subjects->empty()) return 0;
    std::vector<uint32_t> ids;
    ids.reserve(subjects->size());
    for (const Subject& s : *subjects)
        if (std::find(ids.begin(), ids.end(), s.id) == ids.end()) ids.push_back(s.id);
    const std::vector<ReviewStatistic> statistics = fetchReviewStatistics(token, ids);
    const size_t applied = applyReviewStatistics(statistics, subjects);
    Serial.printf("[stats] %u applied to subjects\n", static_cast<unsigned>(applied));
    return applied;
}

}  // namespace kk
