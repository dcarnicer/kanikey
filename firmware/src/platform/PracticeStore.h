#pragma once
// Persistent apprentice-assignment pool for offline practice modes, on the SD
// card: /kanikey/state/practice.bin, with .tmp and .bak copies (platform/StateFs.h).
#include <cstdint>
#include <vector>

#include "wk/Practice.h"

namespace kk {

bool practicePoolLoad(uint32_t accountKey, std::vector<Assignment>* out);
// STO-04: the practice-pool format check on a whole file image. The account is the
// one the file holds (its header). `assignments` receives the count when not null.
bool practicePoolCheckBytes(const uint8_t* data, size_t size, size_t* assignments);
bool practicePoolSave(uint32_t accountKey, const std::vector<Assignment>& assignments);
void practicePoolClear();

}  // namespace kk
