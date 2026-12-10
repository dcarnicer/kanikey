// FIX-30: the setup portal rows must fit the 135 px panel and not overlap.
#include <unity.h>

#include <cstddef>

#include "ui/SetupLayout.h"

using namespace kk::ui::setuplayout;

namespace {

template <size_t N>
void checkRows(const Row (&rows)[N]) {
    int prevEnd = kHeaderEnd;
    for (size_t i = 0; i < N; ++i) {
        TEST_ASSERT_TRUE_MESSAGE(rows[i].y >= prevEnd, "row overlaps the previous one");
        prevEnd = rows[i].y + rows[i].h;
        TEST_ASSERT_TRUE_MESSAGE(prevEnd <= kPanelH, "row runs past the panel");
    }
}

void test_setup_layout_ap_rows_fit() { checkRows(kApRows); }
void test_setup_layout_station_rows_fit() { checkRows(kStRows); }
void test_setup_layout_station_hint_on_hint_bar() {
    TEST_ASSERT_EQUAL(125, kStHint.y);
    TEST_ASSERT_TRUE(kStRad.y + kStRad.h <= kStHint.y);
}

}  // namespace

void run_setup_layout_tests() {
    RUN_TEST(test_setup_layout_ap_rows_fit);
    RUN_TEST(test_setup_layout_station_rows_fit);
    RUN_TEST(test_setup_layout_station_hint_on_hint_bar);
}
