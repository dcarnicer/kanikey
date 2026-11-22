// STO-01: which journal copy to use after a restart. The installation sequence
// (remove .bak, main -> .bak, .tmp -> main) can be cut at any point, and the
// loader must pick the file that holds the journal.
#include <unity.h>

#include "wk/StateRecover.h"

using namespace kk;

namespace {

void test_sto_journal_main_present_wins() {
    // Main exists in every cut point before main -> .bak, and after the install.
    TEST_ASSERT_EQUAL(static_cast<int>(StateCopy::Main),
                      static_cast<int>(journalRecoverChoice(true, false, false)));
    TEST_ASSERT_EQUAL(static_cast<int>(StateCopy::Main),
                      static_cast<int>(journalRecoverChoice(true, true, false)));
    TEST_ASSERT_EQUAL(static_cast<int>(StateCopy::Main),
                      static_cast<int>(journalRecoverChoice(true, false, true)));
    TEST_ASSERT_EQUAL(static_cast<int>(StateCopy::Main),
                      static_cast<int>(journalRecoverChoice(true, true, true)));
}

void test_sto_journal_cut_between_renames_uses_tmp() {
    // main -> .bak done, .tmp -> main not yet: main is gone, tmp is the journal.
    TEST_ASSERT_EQUAL(static_cast<int>(StateCopy::Tmp),
                      static_cast<int>(journalRecoverChoice(false, true, false)));
    TEST_ASSERT_EQUAL(static_cast<int>(StateCopy::Tmp),
                      static_cast<int>(journalRecoverChoice(false, true, true)));
}

void test_sto_journal_bak_only_and_nothing() {
    TEST_ASSERT_EQUAL(static_cast<int>(StateCopy::Bak),
                      static_cast<int>(journalRecoverChoice(false, false, true)));
    TEST_ASSERT_EQUAL(static_cast<int>(StateCopy::None),
                      static_cast<int>(journalRecoverChoice(false, false, false)));
}

}  // namespace

void run_sto_tests() {
    RUN_TEST(test_sto_journal_main_present_wins);
    RUN_TEST(test_sto_journal_cut_between_renames_uses_tmp);
    RUN_TEST(test_sto_journal_bak_only_and_nothing);
}
