#pragma once
// The Pause menu rows in draw order. REV-14: Wrap up is hidden by R14
// (`rv.nowrap`). The drawn rows and the key handling both use kk::pauseRows(),
// so they cannot drift. Pure C++, no Arduino.
#include <cstddef>

namespace kk {

enum class PauseRow : unsigned char { Continue, WrapUp, EndSession, Settings };

// Writes the ordered row ids into `out` (at least 4 entries) and returns how
// many. Shown gives Continue / Wrap up / End session / Settings; Hidden drops
// Wrap up.
size_t pauseRows(bool wrapUpShown, PauseRow* out);

// Up (down = false) or Down over `count` drawn rows, wrapping at both ends.
// `count` 0 returns 0.
size_t pauseNextIndex(size_t index, size_t count, bool down);

}  // namespace kk
