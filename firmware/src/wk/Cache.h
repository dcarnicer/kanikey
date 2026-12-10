#pragma once
// Binary serialization for the offline cache. Pure C++: the platform layer
// supplies the bytes, so the format can be tested natively without LittleFS or
// an SD card.
//
// Snapshot file (LittleFS): Home data, user and the cached review batch.
// Subject file (microSD): the subjects referenced by the cached assignments.
//
// Both files carry a magic, a format version, the save time, an account key
// (FNV-1a of the API token), the payload length and a CRC32. A cache written
// for another token is discarded instead of shown.
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

#include "wk/LevelProgress.h"
#include "wk/SrsCounts.h"
#include "wk/Summary.h"
#include "wk/SubjectRef.h"
#include "wk/Types.h"
#include "wk/User.h"

namespace kk {

constexpr uint16_t kCacheVersion = 12;
// v11 files stay readable: their payload has no last-sync times and decodes
// them as meta.savedAt.
constexpr uint16_t kCacheVersionMin = 11;
// The subject file (KKCS) has its own version. v13 added the two audio URLs
// (Subject::audioUrl) to every subject. v14 appends the review batch's component
// records (SubjectRef, MEM-20) after the subject list. v15 (MEM-22) moves the
// detail-only fields (related ids, mnemonics, parts of speech, context
// sentences) out of the subject records into a detail section with an offset
// table at the end of the payload; readSubjectDetail() reads one subject's
// record from it. A file of any other version is not read (v14 included: its
// subject records still hold the detail fields), and the batch is fetched again
// (the same path as a bad cache).
constexpr uint16_t kSubjectsVersion = 15;
constexpr size_t kCacheHeaderBytes = 24;

struct CacheMeta {
    uint32_t savedAt = 0;     // Unix seconds; 0 when the clock was not trusted
    uint32_t accountKey = 0;  // FNV-1a of the API token
};

struct CacheSnapshot {
    CacheMeta meta;
    Summary summary;
    User user;
    LevelProgress levelProgress;
    SrsCounts srs;
    // Last successful API contact of each kind (SPEED-02). A v11 file has no
    // payload fields for these; they then default to meta.savedAt.
    uint32_t lastFullAt = 0;
    uint32_t lastQuickAt = 0;
    uint32_t lastUserAt = 0;
    std::vector<Assignment> assignments;
};

struct SubjectCache {
    CacheMeta meta;
    std::vector<Subject> subjects;
    std::vector<SubjectRef> components;  // the batch's component records (KKCS v14)
};

// Byte interfaces for the streaming subject cache. The platform layer wraps the
// SD file; the encoder and decoder only ever hold a fixed 1 KB block, so a save
// or load never needs the whole payload in one contiguous allocation (FIX-27).
struct ByteSink {
    virtual bool write(const uint8_t* data, size_t size) = 0;
    virtual ~ByteSink() = default;
};

struct ByteSource {
    virtual size_t read(uint8_t* data, size_t size) = 0;
    virtual ~ByteSource() = default;
};

uint32_t cacheAccountKey(std::string_view token);

// `version` exists for the migration test: production always writes
// kCacheVersion. A version below 12 omits the last-sync times.
bool encodeCacheSnapshot(const CacheSnapshot& snapshot, std::vector<uint8_t>* out,
                         uint16_t version = kCacheVersion);
bool decodeCacheSnapshot(const uint8_t* data, size_t size, CacheSnapshot* out);
bool encodeSubjectCache(const SubjectCache& cache, std::vector<uint8_t>* out);
// Same payload without copying the subjects into a SubjectCache. The overload
// without `components` writes an empty component list.
bool encodeSubjectCache(const CacheMeta& meta, const std::vector<Subject>& subjects,
                        std::vector<uint8_t>* out);
bool encodeSubjectCache(const CacheMeta& meta, const std::vector<Subject>& subjects,
                        const std::vector<SubjectRef>& components, std::vector<uint8_t>* out);
bool decodeSubjectCache(const uint8_t* data, size_t size, SubjectCache* out);

// Streams the subject cache to `sink` with exactly the bytes that
// encodeSubjectCache() produces. Two passes over the subjects count the payload
// length and CRC first, so the 24-byte header can be written before the payload.
// Returns false on a sink failure, an over-long string or too many subjects or
// components.
bool writeSubjectCache(const CacheMeta& meta, const std::vector<Subject>& subjects,
                       ByteSink* sink);
bool writeSubjectCache(const CacheMeta& meta, const std::vector<Subject>& subjects,
                       const std::vector<SubjectRef>& components, ByteSink* sink);
// Reads a subject cache of `fileSize` bytes from `source`. On any error *out is
// left untouched.
bool readSubjectCache(ByteSource* source, size_t fileSize, SubjectCache* out);

// Random access to a KKCS file, for readSubjectDetail(). The platform layer
// wraps the SD file; a native test wraps a byte vector.
struct ByteRandomSource {
    virtual uint32_t size() const = 0;
    virtual bool readAt(uint32_t offset, uint8_t* out, size_t n) = 0;
    virtual ~ByteRandomSource() = default;
};

// Reads the detail record of `subjectId` from a KKCS file (MEM-22) with the
// header, the table entry and the record, never the rest of the file. False for
// a bad magic, any version but kSubjectsVersion, another account (when
// `accountKey` is not 0), a file whose size disagrees with the header, a table
// that does not hold the id or points outside the payload, or a record whose CRC
// or content is wrong. *out is left untouched on failure. The whole-file CRC is
// not checked (the batch load does that); the record's own CRC guards the bytes
// returned.
bool readSubjectDetail(ByteRandomSource* source, uint32_t accountKey, uint32_t subjectId,
                       SubjectDetail* out);

}  // namespace kk
