#include "platform/WkJson.h"

#include "wk/HttpRetry.h"

namespace kk {

namespace {
void logAttempt(const char* result, const String& path, const WkResponse& http, bool parsed) {
    Serial.printf("[http] %s %s (%d, %u bytes%s%s%s)\n", result, path.c_str(), http.httpCode,
                  static_cast<unsigned>(http.bytes), http.truncated ? ", truncated" : "",
                  http.capOverflow ? ", cap overflow" : "",
                  http.httpCode == 200 && !parsed ? ", parse failed" : "");
}

// `reset` releases the previous parse result before the next request. The JSON
// parser deep-copies everything it keeps; clearing here frees that memory for
// the retry and keeps the shared body buffer safe to overwrite. The streaming
// callback is responsible for resetting its own output. `acceptPartial` stops
// the retry of a 200 that was truncated but parsed (see wkGetReviewStatisticsRetry).
template <typename Reset, typename Parse>
bool getParsed(const String& path, const String& token, size_t maxBodyBytes,
               uint32_t timeoutMs, uint8_t attempts, WkResponse* http, Reset reset,
               Parse parse, bool acceptPartial = false) {
    if (attempts == 0) attempts = 1;
    bool parsed = false;
    for (uint8_t i = 0; i < attempts; ++i) {
        reset();
        *http = wkGet(path, token, maxBodyBytes, timeoutMs);
        parsed = http->httpCode == 200 && parse(http->body);
        const bool partialKept = acceptPartial && parsed && http->httpCode == 200;
        const bool retry =
            httpRetryable(http->httpCode, http->truncated, parsed, http->capOverflow);
        if (partialKept || !retry) {
            // A cap overflow lands here on the first attempt: the caller's page
            // fallback is the recovery, not a second identical request.
            if (http->capOverflow && http->httpCode == 200)
                logAttempt("cap overflow, not retried", path, *http, parsed);
            break;
        }
        if (i + 1 < attempts) {
            logAttempt("retry", path, *http, parsed);
            delay(300);
        } else {
            logAttempt("failed", path, *http, parsed);
        }
    }
    return parsed;
}
}  // namespace

WkJsonResult wkGetJsonRetry(const String& path, const String& token, size_t maxBodyBytes,
                            uint32_t timeoutMs, uint8_t attempts) {
    WkJsonResult result;
    result.parsed =
        getParsed(path, token, maxBodyBytes, timeoutMs, attempts, &result.http,
                  [&result]() { result.json = JsonValue{}; },
                  [&result](std::string_view body) {
                      JsonParser p;
                      return p.parse(body, &result.json);
                  });
    return result;
}

WkBodyResult wkGetBodyRetry(const String& path, const String& token, size_t maxBodyBytes,
                            WkBodyParser parse, void* out, uint32_t timeoutMs,
                            uint8_t attempts) {
    WkBodyResult result;
    result.parsed = getParsed(
        path, token, maxBodyBytes, timeoutMs, attempts, &result.http, []() {},
        [parse, out](std::string_view body) { return parse && parse(body, out); });
    return result;
}

WkAssignmentsResult wkGetAssignmentsRetry(const String& path, const String& token,
                                          size_t maxBodyBytes, size_t reserve,
                                          uint32_t timeoutMs, uint8_t attempts) {
    WkAssignmentsResult result;
    result.parsed = getParsed(
        path, token, maxBodyBytes, timeoutMs, attempts, &result.http,
        [&result]() { result.assignments.clear(); },
        [&result, reserve](std::string_view body) {
            if (reserve && result.assignments.capacity() < reserve)
                result.assignments.reserve(reserve);
            return parseAssignmentsStream(body, &result.assignments);
        });
    if (!result.parsed) result.assignments.clear();
    return result;
}

WkSubjectsResult wkGetSubjectsRetry(const String& path, const String& token, size_t maxBodyBytes,
                                    bool details, uint32_t timeoutMs, uint8_t attempts,
                                    size_t reserveHint) {
    WkSubjectsResult result;
    result.parsed = getParsed(
        path, token, maxBodyBytes, timeoutMs, attempts, &result.http,
        [&result]() { result.subjects.clear(); },
        [&result, details, reserveHint](std::string_view body) {
            return parseSubjectsStream(body, &result.subjects, details, reserveHint);
        });
    if (!result.parsed) result.subjects.clear();
    return result;
}

WkStudyMaterialsResult wkGetStudyMaterialsRetry(const String& path, const String& token,
                                                size_t maxBodyBytes, uint32_t timeoutMs,
                                                uint8_t attempts) {
    WkStudyMaterialsResult result;
    result.parsed = getParsed(
        path, token, maxBodyBytes, timeoutMs, attempts, &result.http,
        [&result]() { result.materials.clear(); },
        [&result](std::string_view body) {
            return parseStudyMaterialsStream(body, &result.materials);
        });
    if (!result.parsed) result.materials.clear();
    return result;
}

WkReviewStatisticsResult wkGetReviewStatisticsRetry(const String& path, const String& token,
                                                    size_t maxBodyBytes, bool acceptPartial,
                                                    uint32_t timeoutMs, uint8_t attempts) {
    WkReviewStatisticsResult result;
    result.parsed = getParsed(
        path, token, maxBodyBytes, timeoutMs, attempts, &result.http,
        [&result]() {
            result.statistics.clear();
            result.page = ReviewStatisticsPage{};
        },
        [&result, acceptPartial](std::string_view body) {
            const bool complete =
                parseReviewStatisticsStream(body, &result.statistics, &result.page);
            return complete || (acceptPartial && result.page.records > 0);
        },
        acceptPartial);
    if (!result.parsed) result.statistics.clear();
    return result;
}

}  // namespace kk
