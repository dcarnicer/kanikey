// MEM-30 audio keep-alive: the reuse decision, the response-header classification
// (HTTP/1.0 or 1.1, Connection, chunked, Content-Length, mixed case), and the heap
// rule for a new connection versus a reused one.
#include <unity.h>

#include <initializer_list>

#include "wk/AudioKeepAlive.h"
#include "wk/AudioQueue.h"

using namespace kk;

namespace {

AudioReuseState reusable() {
    AudioReuseState s;
    s.burstActive = true;
    s.sameHost = true;
    s.connected = true;
    s.keepAlive = true;
    return s;
}

// Parses a status line and the given header lines, as the client does.
AudioClipHeaders response(const char* status, std::initializer_list<const char*> headers) {
    AudioClipHeaders h;
    TEST_ASSERT_TRUE(audioParseStatusLine(status, &h));
    for (const char* line : headers) audioAddClipHeader(line, &h);
    return h;
}

}  // namespace

void test_mem30_reuse_when_every_condition_holds() {
    TEST_ASSERT_TRUE(audioCanReuseConnection(reusable()));
}

void test_mem30_reuse_refused_by_each_negative_case() {
    AudioReuseState s = reusable();
    s.burstActive = false;  // outside an inline drain: always a new connection
    TEST_ASSERT_FALSE(audioCanReuseConnection(s));

    s = reusable();
    s.sameHost = false;  // another host: the connection cannot serve it
    TEST_ASSERT_FALSE(audioCanReuseConnection(s));

    s = reusable();
    s.connected = false;  // the server closed it
    TEST_ASSERT_FALSE(audioCanReuseConnection(s));

    s = reusable();
    s.keepAlive = false;  // the last response said close, or was HTTP/1.0
    TEST_ASSERT_FALSE(audioCanReuseConnection(s));

    TEST_ASSERT_FALSE(audioCanReuseConnection(AudioReuseState{}));
}

void test_mem30_status_line_mixed_case_and_versions() {
    AudioClipHeaders h;
    TEST_ASSERT_TRUE(audioParseStatusLine("HTTP/1.1 200 OK", &h));
    TEST_ASSERT_TRUE(h.http11);
    TEST_ASSERT_EQUAL(200, h.code);

    AudioClipHeaders v10;
    TEST_ASSERT_TRUE(audioParseStatusLine("HTTP/1.0 206 Partial", &v10));
    TEST_ASSERT_FALSE(v10.http11);
    TEST_ASSERT_EQUAL(206, v10.code);

    AudioClipHeaders bad;
    TEST_ASSERT_FALSE(audioParseStatusLine("<html>", &bad));
    TEST_ASSERT_FALSE(audioParseStatusLine("", &bad));
}

void test_mem30_header_names_and_values_are_case_insensitive() {
    AudioClipHeaders h = response("HTTP/1.1 200 OK", {"CONTENT-LENGTH: 12345",
                                                       "Transfer-Encoding: Chunked",
                                                       "CONNECTION: CLOSE"});
    TEST_ASSERT_EQUAL(12345, h.contentLength);
    TEST_ASSERT_TRUE(h.chunked);
    TEST_ASSERT_TRUE(h.connectionClose);
    TEST_ASSERT_FALSE(audioClipKeepAlive(h));

    AudioClipHeaders ka = response("HTTP/1.1 200 OK", {"content-length:   777\r",
                                                         "connection: Keep-Alive\r"});
    TEST_ASSERT_EQUAL(777, ka.contentLength);
    TEST_ASSERT_TRUE(ka.connectionKeepAlive);
    TEST_ASSERT_FALSE(ka.connectionClose);
    TEST_ASSERT_FALSE(ka.chunked);
    TEST_ASSERT_TRUE(audioClipKeepAlive(ka));
}

void test_mem30_keep_alive_needs_http11_and_no_close() {
    // HTTP/1.1 without a Connection header keeps the connection.
    AudioClipHeaders plain = response("HTTP/1.1 200 OK", {"Content-Length: 10"});
    TEST_ASSERT_TRUE(audioClipKeepAlive(plain));

    // HTTP/1.0 never does, even with Connection: keep-alive.
    AudioClipHeaders v10 = response("HTTP/1.0 200 OK", {"Connection: keep-alive",
                                                          "Content-Length: 10"});
    TEST_ASSERT_FALSE(audioClipKeepAlive(v10));

    // A "close" token anywhere in the value wins.
    AudioClipHeaders both = response("HTTP/1.1 200 OK", {"Connection: keep-alive, Close",
                                                            "Content-Length: 10"});
    TEST_ASSERT_FALSE(audioClipKeepAlive(both));
}

void test_mem30_framing_accepts_only_exact_length_200() {
    const size_t max = 5u * 1024u * 1024u;
    AudioClipHeaders ok = response("HTTP/1.1 200 OK", {"Content-Length: 27648"});
    TEST_ASSERT_TRUE(audioClipFraming(ok, max) == AudioClipFraming::Ok);

    AudioClipHeaders notFound = response("HTTP/1.1 404 Not Found", {"Content-Length: 9"});
    TEST_ASSERT_TRUE(audioClipFraming(notFound, max) == AudioClipFraming::Status);

    AudioClipHeaders redirect = response("HTTP/1.1 302 Found", {"Location: /x"});
    TEST_ASSERT_TRUE(audioClipFraming(redirect, max) == AudioClipFraming::Status);
}

void test_mem30_chunked_and_missing_length_fail() {
    const size_t max = 5u * 1024u * 1024u;
    // Chunked is refused even with a Content-Length present.
    AudioClipHeaders chunked = response("HTTP/1.1 200 OK", {"Transfer-Encoding: chunked",
                                                             "Content-Length: 99"});
    TEST_ASSERT_TRUE(audioClipFraming(chunked, max) == AudioClipFraming::Chunked);

    AudioClipHeaders none = response("HTTP/1.1 200 OK", {"Content-Type: audio/mpeg"});
    TEST_ASSERT_TRUE(audioClipFraming(none, max) == AudioClipFraming::NoLength);

    AudioClipHeaders zero = response("HTTP/1.1 200 OK", {"Content-Length: 0"});
    TEST_ASSERT_TRUE(audioClipFraming(zero, max) == AudioClipFraming::NoLength);

    AudioClipHeaders huge = response("HTTP/1.1 200 OK", {"Content-Length: 6000000"});
    TEST_ASSERT_TRUE(audioClipFraming(huge, max) == AudioClipFraming::TooLarge);
}

void test_mem30_heap_rule_new_connection_unchanged() {
    // A new connection keeps the AUD-02 rule: 28 KB largest and 60 KB total.
    TEST_ASSERT_TRUE(audioDrainHeapOk(kAudioDrainMinLargest, kAudioDrainMinFree));
    TEST_ASSERT_FALSE(audioDrainHeapOk(kAudioDrainMinLargest - 1, 200 * 1024));
    TEST_ASSERT_FALSE(audioDrainHeapOk(200 * 1024, kAudioDrainMinFree - 1));
}

void test_mem30_heap_rule_reused_connection_is_smaller() {
    // 8704 B = 4 KB chunk + 512 B sector window + 4 KB margin.
    TEST_ASSERT_EQUAL(8704, kAudioReuseMinBytes);
    TEST_ASSERT_TRUE(audioReuseHeapOk(kAudioReuseMinBytes, kAudioReuseMinBytes));
    TEST_ASSERT_FALSE(audioReuseHeapOk(kAudioReuseMinBytes - 1, 60 * 1024));
    TEST_ASSERT_FALSE(audioReuseHeapOk(60 * 1024, kAudioReuseMinBytes - 1));

    // A live connection holds its TLS buffers: 12 KB largest and 40 KB total
    // refuse a new connection but still let the reused clip run.
    TEST_ASSERT_FALSE(audioDrainHeapOk(12 * 1024, 40 * 1024));
    TEST_ASSERT_TRUE(audioReuseHeapOk(12 * 1024, 40 * 1024));
}

void run_mem30_tests() {
    RUN_TEST(test_mem30_reuse_when_every_condition_holds);
    RUN_TEST(test_mem30_reuse_refused_by_each_negative_case);
    RUN_TEST(test_mem30_status_line_mixed_case_and_versions);
    RUN_TEST(test_mem30_header_names_and_values_are_case_insensitive);
    RUN_TEST(test_mem30_keep_alive_needs_http11_and_no_close);
    RUN_TEST(test_mem30_framing_accepts_only_exact_length_200);
    RUN_TEST(test_mem30_chunked_and_missing_length_fail);
    RUN_TEST(test_mem30_heap_rule_new_connection_unchanged);
    RUN_TEST(test_mem30_heap_rule_reused_connection_is_smaller);
}
