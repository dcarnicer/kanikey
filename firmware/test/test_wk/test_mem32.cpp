// MEM-32 Wi-Fi policy: the idle-off decision and the fast-rejoin hint rules.
#include <unity.h>

#include "wk/WifiPolicy.h"

using namespace kk;

static WifiIdleInput idleInput(uint32_t idleMs, bool review = false) {
    WifiIdleInput in;
    in.linkUp = true;
    in.review = review;
    in.lastUseMs = 1000;
    in.nowMs = 1000 + idleMs;
    return in;
}

static void test_idle_timeouts_are_home_60_review_30() {
    TEST_ASSERT_EQUAL_UINT32(60000u, wifiIdleTimeoutMs(false));
    TEST_ASSERT_EQUAL_UINT32(30000u, wifiIdleTimeoutMs(true));
}

static void test_link_stays_until_timeout() {
    TEST_ASSERT_EQUAL((int)WifiIdleAction::Keep, (int)wifiIdleDecision(idleInput(59999)));
    TEST_ASSERT_EQUAL((int)WifiIdleAction::Off, (int)wifiIdleDecision(idleInput(60000)));
    TEST_ASSERT_EQUAL((int)WifiIdleAction::Keep, (int)wifiIdleDecision(idleInput(29999, true)));
    TEST_ASSERT_EQUAL((int)WifiIdleAction::Off, (int)wifiIdleDecision(idleInput(30000, true)));
}

static void test_link_already_down_is_kept_as_is() {
    WifiIdleInput in = idleInput(600000);
    in.linkUp = false;
    TEST_ASSERT_EQUAL((int)WifiIdleAction::Keep, (int)wifiIdleDecision(in));
}

static void test_every_user_blocks_the_off() {
    for (int i = 0; i < 7; ++i) {
        WifiIdleInput in = idleInput(600000);
        switch (i) {
            case 0: in.syncActive = true; break;
            case 1: in.httpSession = true; break;
            case 2: in.audioBurst = true; break;
            case 3: in.sending = true; break;
            case 4: in.firmwareBusy = true; break;
            case 5: in.portalOrSetup = true; break;
            default: in.assetServer = true; break;
        }
        TEST_ASSERT_TRUE(wifiLinkBusy(in));
        TEST_ASSERT_EQUAL((int)WifiIdleAction::Keep, (int)wifiIdleDecision(in));
    }
}

static void test_clock_wrap_and_future_use_are_safe() {
    WifiIdleInput in;
    in.linkUp = true;
    in.lastUseMs = 0xFFFFFF00u;
    in.nowMs = 0xFFFFFF00u + 61000u;  // wraps past zero
    TEST_ASSERT_EQUAL((int)WifiIdleAction::Off, (int)wifiIdleDecision(in));
    in.lastUseMs = 5000;  // use stamped after the loop captured `now`
    in.nowMs = 4990;
    TEST_ASSERT_EQUAL((int)WifiIdleAction::Keep, (int)wifiIdleDecision(in));
}

static const uint8_t kBssid[6] = {0x10, 0x20, 0x30, 0x40, 0x50, 0x60};

static void test_hint_roundtrip_and_ssid_match() {
    const WifiHint h = wifiHintFromJoin("home", 6, kBssid);
    TEST_ASSERT_TRUE(h.valid);
    TEST_ASSERT_TRUE(wifiHintUsable(h, "home"));
    TEST_ASSERT_FALSE(wifiHintUsable(h, "Home"));
    TEST_ASSERT_FALSE(wifiHintUsable(h, "other"));
    TEST_ASSERT_FALSE(wifiHintUsable(h, ""));
    TEST_ASSERT_FALSE(wifiHintUsable(h, nullptr));
}

static void test_hint_rejects_bad_channel_and_bssid() {
    TEST_ASSERT_FALSE(wifiHintFromJoin("home", 0, kBssid).valid);
    TEST_ASSERT_FALSE(wifiHintFromJoin("home", 15, kBssid).valid);
    TEST_ASSERT_TRUE(wifiHintFromJoin("home", 14, kBssid).valid);
    const uint8_t zero[6] = {0, 0, 0, 0, 0, 0};
    const uint8_t ones[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    TEST_ASSERT_FALSE(wifiHintFromJoin("home", 6, zero).valid);
    TEST_ASSERT_FALSE(wifiHintFromJoin("home", 6, ones).valid);
    TEST_ASSERT_FALSE(wifiHintFromJoin(nullptr, 6, kBssid).valid);
    TEST_ASSERT_FALSE(wifiHintFromJoin("home", 6, nullptr).valid);
}

static void test_first_join_mode_follows_the_hint() {
    WifiHint none;
    TEST_ASSERT_EQUAL((int)WifiJoinMode::Scan, (int)wifiFirstJoinMode(none, "home"));
    const WifiHint h = wifiHintFromJoin("home", 11, kBssid);
    TEST_ASSERT_EQUAL((int)WifiJoinMode::FastRejoin, (int)wifiFirstJoinMode(h, "home"));
    TEST_ASSERT_EQUAL((int)WifiJoinMode::Scan, (int)wifiFirstJoinMode(h, "elsewhere"));
    TEST_ASSERT_TRUE(wifiForgetHintAfterFastFail());
}

static void test_fast_timeout_is_capped_and_a_third_of_the_budget() {
    TEST_ASSERT_EQUAL_UINT32(6000u, wifiFastTimeoutMs(30000));
    TEST_ASSERT_EQUAL_UINT32(5000u, wifiFastTimeoutMs(15000));
    TEST_ASSERT_EQUAL_UINT32(0u, wifiFastTimeoutMs(0));
}

void run_mem32_tests() {
    RUN_TEST(test_idle_timeouts_are_home_60_review_30);
    RUN_TEST(test_link_stays_until_timeout);
    RUN_TEST(test_link_already_down_is_kept_as_is);
    RUN_TEST(test_every_user_blocks_the_off);
    RUN_TEST(test_clock_wrap_and_future_use_are_safe);
    RUN_TEST(test_hint_roundtrip_and_ssid_match);
    RUN_TEST(test_hint_rejects_bad_channel_and_bssid);
    RUN_TEST(test_first_join_mode_follows_the_hint);
    RUN_TEST(test_fast_timeout_is_capped_and_a_third_of_the_budget);
}
