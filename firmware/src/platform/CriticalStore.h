#pragma once
// Persistent account-scoped critical-item list on the SD card:
// /kanikey/state/critical.bin, with .tmp and .bak copies (platform/StateFs.h).
#include <cstdint>
#include <vector>

#include "wk/CriticalItems.h"

namespace kk {

bool criticalLoad(uint32_t accountKey, std::vector<CriticalItem>* out);
// STO-04: the critical-list format check on a whole file image. The account is
// the one the file holds (its header), so no account needs to be known. `items`
// receives the item count when it is not null.
bool criticalCheckBytes(const uint8_t* data, size_t size, size_t* items);
bool criticalSave(uint32_t accountKey, const std::vector<CriticalItem>& items);
void criticalClear();

}  // namespace kk
