#include "wk/PauseRows.h"

namespace kk {

size_t pauseRows(bool wrapUpShown, PauseRow* out) {
    size_t count = 0;
    out[count++] = PauseRow::Continue;
    if (wrapUpShown) out[count++] = PauseRow::WrapUp;
    out[count++] = PauseRow::EndSession;
    out[count++] = PauseRow::Settings;
    return count;
}

size_t pauseNextIndex(size_t index, size_t count, bool down) {
    if (count == 0) return 0;
    if (index >= count) index = 0;
    if (down) return (index + 1) % count;
    return (index + count - 1) % count;
}

}  // namespace kk
