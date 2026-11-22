// MEM-33 `wloop [n]` argument: no argument gives 3, digits are clamped to 1..10,
// and anything else falls back to 3.
#include <unity.h>

#include <string>

#include "wk/DevOverrides.h"

using namespace kk;

static void test_wloop_no_argument_is_default() {
    TEST_ASSERT_EQUAL_UINT32(3u, devWloopCount(""));
    TEST_ASSERT_EQUAL_UINT32(3u, devWloopCount("   "));
}

static void test_wloop_in_range_is_kept() {
    TEST_ASSERT_EQUAL_UINT32(1u, devWloopCount("1"));
    TEST_ASSERT_EQUAL_UINT32(5u, devWloopCount("5"));
    TEST_ASSERT_EQUAL_UINT32(10u, devWloopCount("10"));
    TEST_ASSERT_EQUAL_UINT32(7u, devWloopCount(" 7 "));
}

static void test_wloop_zero_clamps_to_one() {
    TEST_ASSERT_EQUAL_UINT32(1u, devWloopCount("0"));
    TEST_ASSERT_EQUAL_UINT32(1u, devWloopCount("00"));
}

static void test_wloop_large_clamps_to_ten() {
    TEST_ASSERT_EQUAL_UINT32(10u, devWloopCount("11"));
    TEST_ASSERT_EQUAL_UINT32(10u, devWloopCount("50"));
    TEST_ASSERT_EQUAL_UINT32(10u, devWloopCount("999999"));
}

static void test_wloop_garbage_is_default() {
    TEST_ASSERT_EQUAL_UINT32(3u, devWloopCount("abc"));
    TEST_ASSERT_EQUAL_UINT32(3u, devWloopCount("2x"));
    TEST_ASSERT_EQUAL_UINT32(3u, devWloopCount("-1"));
    TEST_ASSERT_EQUAL_UINT32(3u, devWloopCount("1.5"));
    TEST_ASSERT_EQUAL_UINT32(3u, devWloopCount("9999999"));
}

void run_mem33_tests() {
    RUN_TEST(test_wloop_no_argument_is_default);
    RUN_TEST(test_wloop_in_range_is_kept);
    RUN_TEST(test_wloop_zero_clamps_to_one);
    RUN_TEST(test_wloop_large_clamps_to_ten);
    RUN_TEST(test_wloop_garbage_is_default);
}
