// STO-04: the one-time migration decisions (wk/MigrationPlan). Every row of the
// state-store table and the copy table, the source order (journal main first,
// the other stores tmp first) and the idempotence rule (a card that has the file
// is skipped).
#include <unity.h>

#include "wk/MigrationPlan.h"

using namespace kk;

namespace {

MigrationAction stateAction(bool card, bool exists, bool valid) {
    return migrationStateAction(card, exists, valid);
}

void test_sto04_state_row_card_no_internal() {
    TEST_ASSERT_EQUAL(static_cast<int>(MigrationAction::None),
                      static_cast<int>(stateAction(true, false, false)));
}

void test_sto04_state_row_card_internal_valid_skips() {
    TEST_ASSERT_EQUAL(static_cast<int>(MigrationAction::Skip),
                      static_cast<int>(stateAction(true, true, true)));
}

void test_sto04_state_row_card_internal_invalid_skips() {
    // The card wins even when the internal copy is unreadable: it is left alone.
    TEST_ASSERT_EQUAL(static_cast<int>(MigrationAction::Skip),
                      static_cast<int>(stateAction(true, true, false)));
}

void test_sto04_state_row_no_card_no_internal() {
    TEST_ASSERT_EQUAL(static_cast<int>(MigrationAction::None),
                      static_cast<int>(stateAction(false, false, false)));
}

void test_sto04_state_row_no_card_internal_valid_moves() {
    TEST_ASSERT_EQUAL(static_cast<int>(MigrationAction::Move),
                      static_cast<int>(stateAction(false, true, true)));
}

void test_sto04_state_row_no_card_internal_invalid_keeps() {
    TEST_ASSERT_EQUAL(static_cast<int>(MigrationAction::KeepAndWarn),
                      static_cast<int>(stateAction(false, true, false)));
}

void test_sto04_state_table_is_complete() {
    // All eight combinations map to one of the four state actions (no Copy).
    for (int i = 0; i < 8; ++i) {
        const bool card = (i & 1) != 0;
        const bool exists = (i & 2) != 0;
        const bool valid = (i & 4) != 0;
        const MigrationAction a = stateAction(card, exists, valid);
        TEST_ASSERT_NOT_EQUAL(static_cast<int>(MigrationAction::Copy), static_cast<int>(a));
    }
}

void test_sto04_copy_row_card_file_skips() {
    TEST_ASSERT_EQUAL(static_cast<int>(MigrationAction::Skip),
                      static_cast<int>(migrationCopyAction(true, true)));
    TEST_ASSERT_EQUAL(static_cast<int>(MigrationAction::Skip),
                      static_cast<int>(migrationCopyAction(true, false)));
}

void test_sto04_copy_row_no_file_nvs_values_copies() {
    TEST_ASSERT_EQUAL(static_cast<int>(MigrationAction::Copy),
                      static_cast<int>(migrationCopyAction(false, true)));
}

void test_sto04_copy_row_no_file_no_nvs_none() {
    TEST_ASSERT_EQUAL(static_cast<int>(MigrationAction::None),
                      static_cast<int>(migrationCopyAction(false, false)));
}

void test_sto04_journal_prefers_main() {
    // The journal is recovered main first (STO-01): a valid main beats a valid tmp.
    TEST_ASSERT_EQUAL(static_cast<int>(MigrationCandidate::Main),
                      static_cast<int>(migrationPickSource(MigrationStore::Journal, true, true, true)));
    TEST_ASSERT_EQUAL(static_cast<int>(MigrationCandidate::Main),
                      static_cast<int>(migrationPickSource(MigrationStore::Journal, true, true, false)));
}

void test_sto04_journal_falls_back_tmp_then_bak() {
    TEST_ASSERT_EQUAL(static_cast<int>(MigrationCandidate::Tmp),
                      static_cast<int>(migrationPickSource(MigrationStore::Journal, true, false, true)));
    TEST_ASSERT_EQUAL(static_cast<int>(MigrationCandidate::Bak),
                      static_cast<int>(migrationPickSource(MigrationStore::Journal, false, false, true)));
    TEST_ASSERT_EQUAL(static_cast<int>(MigrationCandidate::None),
                      static_cast<int>(migrationPickSource(MigrationStore::Journal, false, false, false)));
}

void test_sto04_other_stores_prefer_tmp() {
    const MigrationStore stores[] = {MigrationStore::Outbox, MigrationStore::Cache,
                                     MigrationStore::Critical, MigrationStore::Practice};
    for (const MigrationStore s : stores) {
        // A complete .tmp is newer than main (their loaders read it first).
        TEST_ASSERT_EQUAL(static_cast<int>(MigrationCandidate::Tmp),
                          static_cast<int>(migrationPickSource(s, true, true, true)));
        TEST_ASSERT_EQUAL(static_cast<int>(MigrationCandidate::Main),
                          static_cast<int>(migrationPickSource(s, false, true, true)));
        TEST_ASSERT_EQUAL(static_cast<int>(MigrationCandidate::Bak),
                          static_cast<int>(migrationPickSource(s, false, false, true)));
        TEST_ASSERT_EQUAL(static_cast<int>(MigrationCandidate::None),
                          static_cast<int>(migrationPickSource(s, false, false, false)));
    }
}

void test_sto04_journal_and_outbox_orders_differ() {
    MigrationCandidate journal[3];
    MigrationCandidate outbox[3];
    migrationCandidateOrder(MigrationStore::Journal, journal);
    migrationCandidateOrder(MigrationStore::Outbox, outbox);
    TEST_ASSERT_EQUAL(static_cast<int>(MigrationCandidate::Main), static_cast<int>(journal[0]));
    TEST_ASSERT_EQUAL(static_cast<int>(MigrationCandidate::Tmp), static_cast<int>(outbox[0]));
}

void test_sto04_second_run_skips_moved_store() {
    // After a move the card has the main file, so the same internal state (if a
    // delete failed) is never moved again: a second run is a no-op.
    const MigrationAction first = stateAction(false, true, true);
    TEST_ASSERT_EQUAL(static_cast<int>(MigrationAction::Move), static_cast<int>(first));
    const MigrationAction second = stateAction(true, true, true);
    TEST_ASSERT_EQUAL(static_cast<int>(MigrationAction::Skip), static_cast<int>(second));
}

void test_sto04_second_run_copies_nothing() {
    TEST_ASSERT_EQUAL(static_cast<int>(MigrationAction::Copy),
                      static_cast<int>(migrationCopyAction(false, true)));
    // The copy wrote the card file; the next run finds it and does nothing.
    TEST_ASSERT_EQUAL(static_cast<int>(MigrationAction::Skip),
                      static_cast<int>(migrationCopyAction(true, true)));
}

}  // namespace

void run_sto04_tests() {
    RUN_TEST(test_sto04_state_row_card_no_internal);
    RUN_TEST(test_sto04_state_row_card_internal_valid_skips);
    RUN_TEST(test_sto04_state_row_card_internal_invalid_skips);
    RUN_TEST(test_sto04_state_row_no_card_no_internal);
    RUN_TEST(test_sto04_state_row_no_card_internal_valid_moves);
    RUN_TEST(test_sto04_state_row_no_card_internal_invalid_keeps);
    RUN_TEST(test_sto04_state_table_is_complete);
    RUN_TEST(test_sto04_copy_row_card_file_skips);
    RUN_TEST(test_sto04_copy_row_no_file_nvs_values_copies);
    RUN_TEST(test_sto04_copy_row_no_file_no_nvs_none);
    RUN_TEST(test_sto04_journal_prefers_main);
    RUN_TEST(test_sto04_journal_falls_back_tmp_then_bak);
    RUN_TEST(test_sto04_other_stores_prefer_tmp);
    RUN_TEST(test_sto04_journal_and_outbox_orders_differ);
    RUN_TEST(test_sto04_second_run_skips_moved_store);
    RUN_TEST(test_sto04_second_run_copies_nothing);
}
