#include "wk/StateRecover.h"

namespace kk {

StateCopy journalRecoverChoice(bool mainPresent, bool tmpPresent, bool bakPresent) {
    if (mainPresent) return StateCopy::Main;
    if (tmpPresent) return StateCopy::Tmp;
    if (bakPresent) return StateCopy::Bak;
    return StateCopy::None;
}

}  // namespace kk
