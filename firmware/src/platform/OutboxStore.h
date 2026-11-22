#pragma once
// Persistent outbox on the SD card: /kanikey/state/outbox.bin, with .tmp and
// .bak copies (see platform/StateFs.h).
#include <vector>

#include "wk/Outbox.h"

namespace kk {

bool outboxLoad(std::vector<OutboxItem>& items);
bool outboxSave(const std::vector<OutboxItem>& items);

}  // namespace kk
