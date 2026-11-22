#pragma once
// Persistent outbox on the SD card: /kanikey/state/outbox.bin, with .tmp and
// .bak copies (see platform/StateFs.h).
#include <cstddef>
#include <cstdint>
#include <vector>

#include "wk/Outbox.h"

namespace kk {

bool outboxLoad(std::vector<OutboxItem>& items);
bool outboxSave(const std::vector<OutboxItem>& items);
// STO-04: the outbox format check on a whole file image (the same parse and CRC
// as outboxLoad). `records` receives the record count when it is not null.
bool outboxCheckBytes(const uint8_t* data, size_t size, size_t* records);

}  // namespace kk
