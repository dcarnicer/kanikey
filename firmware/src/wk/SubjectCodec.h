#pragma once
// Standalone subject payload used by the microSD subject catalog. It carries the
// detail-only fields inline (from Subject::detail; a subject without one is not
// encoded). The KKCS subject cache stores them in a separate detail section.
#include <cstddef>
#include <cstdint>
#include <vector>

#include "wk/Types.h"

namespace kk {

bool subjectEncodePayload(const Subject& subject, std::vector<uint8_t>* out);
bool subjectDecodePayload(const uint8_t* data, size_t size, Subject* out);

// MEM-22: the detail-only fields as a standalone record (the per-subject record
// of the KKCS v15 detail section). A subject without detail cannot be encoded.
bool subjectDetailEncode(const SubjectDetail& detail, std::vector<uint8_t>* out);
bool subjectDetailDecode(const uint8_t* data, size_t size, SubjectDetail* out);

}  // namespace kk
