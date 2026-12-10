#pragma once
// Modal screens: Pause, low battery and sign-out confirmation, drawn from
// explicit view data. The app adapter fills the views from its state and keeps
// startWrite()/present().
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "board/Board.h"
#include "ui/Theme.h"
#include "wk/HelpTable.h"

namespace kk::app {

struct PauseView {
    int selectedIndex = 0;
    unsigned completed = 0;
    unsigned total = 0;
    // REV-14: R14 `rv.nowrap`; false drops the Wrap up row.
    bool wrapUpShown = true;
};

struct LowBatteryView {
    int batteryPercent = 0;
    bool lessonAction = false;
};

// Draws the Pause frame into d. The caller owns startWrite()/endWrite() and
// present(); this function only draws.
void drawPauseScreen(lgfx::LovyanGFX& d, const PauseView& view);

// Draws the low battery prompt into d.
void drawLowBatteryScreen(lgfx::LovyanGFX& d, const LowBatteryView& view);

// The LES-05 workload guard. `reasons` are the already formatted lines from
// kk::formatWorkloadReason(), at most three.
struct WorkloadView {
    std::vector<std::string> reasons;
};

// Draws the workload guard into d.
void drawWorkloadScreen(lgfx::LovyanGFX& d, const WorkloadView& view);

// The one confirmed start of a lesson batch. `failed` lists the subjects that
// returned an error and offers a retry of the unstarted part of the batch.
struct LessonStartView {
    unsigned total = 0;
    unsigned started = 0;
    bool failed = false;
    bool offline = false;
    std::vector<std::string> failedItems;
};

// Draws the lesson start confirmation, offline message or failed-items frame.
void drawLessonStartScreen(lgfx::LovyanGFX& d, const LessonStartView& view);

// Draws the sign-out confirmation into d.
void drawSignOutScreen(lgfx::LovyanGFX& d);

// CFG-04: the key help overlay. `title` is the screen name and `rows` the
// static chord table of that screen; at most kHelpMaxRows rows are drawn.
struct HelpView {
    const char* title = "";
    const HelpEntry* rows = nullptr;
    size_t count = 0;
};

// Draws the help overlay into d, above the screen's own frame.
void drawHelpScreen(lgfx::LovyanGFX& d, const HelpView& view);

}  // namespace kk::app
