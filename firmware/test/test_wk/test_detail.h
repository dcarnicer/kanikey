#pragma once
// MEM-22 test helpers. Subject::detail is a shared_ptr to const, so a test that
// builds a subject field by field asks for a writable copy with dtl(). A
// subject decoded from a KKCS v15 file has no detail; attachDetails() reads it
// back through the file's offset table, the same way the device does.
#include <cstring>
#include <memory>
#include <vector>

#include "wk/Cache.h"
#include "wk/Types.h"

namespace kk {

inline SubjectDetail& dtl(Subject& s) {
    auto d = std::make_shared<SubjectDetail>();
    if (s.detail) *d = *s.detail;
    SubjectDetail* raw = d.get();
    s.detail = std::move(d);
    return *raw;
}

class MemoryRandomSource : public ByteRandomSource {
public:
    explicit MemoryRandomSource(const std::vector<uint8_t>& bytes) : bytes_(bytes) {}
    uint32_t size() const override { return static_cast<uint32_t>(bytes_.size()); }
    bool readAt(uint32_t offset, uint8_t* out, size_t n) override {
        if (static_cast<uint64_t>(offset) + n > bytes_.size()) return false;
        if (n) std::memcpy(out, bytes_.data() + offset, n);
        ++reads;
        bytesRead += n;
        return true;
    }
    size_t reads = 0;
    size_t bytesRead = 0;

private:
    const std::vector<uint8_t>& bytes_;
};

// Gives every subject its detail record from `file`. False when one is missing.
inline bool attachDetails(const std::vector<uint8_t>& file, std::vector<Subject>* subjects) {
    MemoryRandomSource source(file);
    for (Subject& s : *subjects) {
        SubjectDetail detail;
        if (!readSubjectDetail(&source, 0, s.id, &detail)) return false;
        s.detail = std::make_shared<const SubjectDetail>(std::move(detail));
    }
    return true;
}

}  // namespace kk
