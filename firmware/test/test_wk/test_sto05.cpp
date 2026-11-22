// STO-05: the no-card and card-removal rules (wk/StorageGate). Truth tables for
// the session gate, the sleep gate, the notices, the one-time low-battery
// warning and the remount decision.
#include <unity.h>

#include "wk/StorageGate.h"

using namespace kk;

namespace {

void test_sto05_session_needs_card() {
    TEST_ASSERT_FALSE(canStartSession(false));
    TEST_ASSERT_TRUE(canStartSession(true));
}

void test_sto05_stay_awake_truth_table() {
    // Only "no card and unsaved changes in the RAM outbox" keeps the device
    // awake. The caller passes the raw unsaved flag, so an empty outbox that
    // was sent but never saved counts too.
    TEST_ASSERT_TRUE(mustStayAwake(false, true));
    TEST_ASSERT_FALSE(mustStayAwake(false, false));
    TEST_ASSERT_FALSE(mustStayAwake(true, true));
    TEST_ASSERT_FALSE(mustStayAwake(true, false));
}

void test_sto05_session_start_notice() {
    TEST_ASSERT_EQUAL(static_cast<int>(StorageNotice::NoCard),
                      static_cast<int>(sessionStartNotice(false)));
    TEST_ASSERT_EQUAL(static_cast<int>(StorageNotice::None),
                      static_cast<int>(sessionStartNotice(true)));
}

void test_sto05_card_removed_notice_only_on_loss() {
    // Ready -> not ready is the removal; every other change is silent.
    TEST_ASSERT_EQUAL(static_cast<int>(StorageNotice::CardRemoved),
                      static_cast<int>(cardChangeNotice(true, false)));
    TEST_ASSERT_EQUAL(static_cast<int>(StorageNotice::None),
                      static_cast<int>(cardChangeNotice(false, true)));
    TEST_ASSERT_EQUAL(static_cast<int>(StorageNotice::None),
                      static_cast<int>(cardChangeNotice(true, true)));
    TEST_ASSERT_EQUAL(static_cast<int>(StorageNotice::None),
                      static_cast<int>(cardChangeNotice(false, false)));
}

void test_sto05_low_battery_warning_once() {
    // Warn only when low, only while reviews are held in RAM, and only once.
    TEST_ASSERT_TRUE(lowBatteryWarningDue(true, true, false));
    TEST_ASSERT_FALSE(lowBatteryWarningDue(true, true, true));
    TEST_ASSERT_FALSE(lowBatteryWarningDue(false, true, false));
    TEST_ASSERT_FALSE(lowBatteryWarningDue(true, false, false));
    TEST_ASSERT_FALSE(lowBatteryWarningDue(false, false, false));
}

void test_sto05_remount_no_card_does_nothing() {
    TEST_ASSERT_EQUAL(static_cast<int>(RemountAction::None),
                      static_cast<int>(remountAction(false, true, true)));
    TEST_ASSERT_EQUAL(static_cast<int>(RemountAction::None),
                      static_cast<int>(remountAction(false, true, false)));
    TEST_ASSERT_EQUAL(static_cast<int>(RemountAction::None),
                      static_cast<int>(remountAction(false, false, true)));
    TEST_ASSERT_EQUAL(static_cast<int>(RemountAction::None),
                      static_cast<int>(remountAction(false, false, false)));
}

void test_sto05_remount_saves_unsaved_ram_first() {
    // Unsaved RAM reviews are written to the card before anything else, even
    // when the card holds an outbox of its own.
    TEST_ASSERT_EQUAL(static_cast<int>(RemountAction::SaveRam),
                      static_cast<int>(remountAction(true, false, true)));
    TEST_ASSERT_EQUAL(static_cast<int>(RemountAction::SaveRam),
                      static_cast<int>(remountAction(true, true, true)));
}

void test_sto05_remount_never_replaces_saved_ram() {
    // A saved, non-empty RAM outbox keeps its contents.
    TEST_ASSERT_EQUAL(static_cast<int>(RemountAction::None),
                      static_cast<int>(remountAction(true, false, false)));
}

void test_sto05_remount_empty_unsaved_ram_saves_first() {
    // A review sent with the card gone empties the RAM outbox; the card still
    // lists it. The empty RAM outbox must be saved, not loaded from the card.
    TEST_ASSERT_EQUAL(static_cast<int>(RemountAction::SaveRam),
                      static_cast<int>(remountAction(true, true, true)));
    TEST_ASSERT_EQUAL(static_cast<int>(RemountAction::None),
                      static_cast<int>(remountAction(false, true, true)));
}

void test_sto05_remount_loads_card_when_ram_empty() {
    TEST_ASSERT_EQUAL(static_cast<int>(RemountAction::LoadCard),
                      static_cast<int>(remountAction(true, true, false)));
}

}  // namespace

void run_sto05_tests() {
    RUN_TEST(test_sto05_session_needs_card);
    RUN_TEST(test_sto05_stay_awake_truth_table);
    RUN_TEST(test_sto05_session_start_notice);
    RUN_TEST(test_sto05_card_removed_notice_only_on_loss);
    RUN_TEST(test_sto05_low_battery_warning_once);
    RUN_TEST(test_sto05_remount_no_card_does_nothing);
    RUN_TEST(test_sto05_remount_saves_unsaved_ram_first);
    RUN_TEST(test_sto05_remount_never_replaces_saved_ram);
    RUN_TEST(test_sto05_remount_empty_unsaved_ram_saves_first);
    RUN_TEST(test_sto05_remount_loads_card_when_ram_empty);
}
