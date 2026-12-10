#include "platform/CacheStore.h"

#include <Arduino.h>

#include <cstring>
#include <memory>
#include <new>

#include "platform/StateFs.h"

namespace kk {

namespace {

constexpr const char* kSubjectsPath = "/kanikey/cache/subjects.bin";
constexpr const char* kSubjectsTmp = "/kanikey/cache/subjects.tmp";
constexpr const char* kSubjectsBak = "/kanikey/cache/subjects.bak";
constexpr size_t kMaxSnapshotBytes = 256 * 1024;
constexpr size_t kMaxSubjectsBytes = 1024 * 1024;

// Streams the subject cache through a File. Both directions hold a 1 KB block
// at a time, so a save or load never needs the whole payload in one allocation
// (FIX-27).
class FileSink : public ByteSink {
public:
    explicit FileSink(File& file) : file_(file) {}

    bool write(const uint8_t* data, size_t size) override {
        if (size == 0) return true;
        if (file_.write(data, size) != size) return false;
        written_ += size;
        return true;
    }
    size_t written() const { return written_; }

private:
    File& file_;
    size_t written_ = 0;
};

class FileSource : public ByteSource {
public:
    explicit FileSource(File& file) : file_(file) {}
    size_t read(uint8_t* data, size_t size) override { return file_.read(data, size); }

private:
    File& file_;
};

// Random access over an open File for readSubjectDetail().
class FileRandomSource : public ByteRandomSource {
public:
    explicit FileRandomSource(File& file) : file_(file) {}
    uint32_t size() const override { return static_cast<uint32_t>(file_.size()); }
    bool readAt(uint32_t offset, uint8_t* out, size_t n) override {
        if (!file_.seek(offset)) return false;
        size_t got = 0;
        while (got < n) {
            const int r = file_.read(out + got, n - got);
            if (r <= 0) return false;
            got += static_cast<size_t>(r);
        }
        return true;
    }

private:
    File& file_;
};

bool loadDetailFile(fs::FS& fs, const char* path, uint32_t accountKey, uint32_t subjectId,
                    SubjectDetail* out) {
    if (!fs.exists(path)) return false;
    File f = fs.open(path, "r");
    if (!f) return false;
    FileRandomSource source(f);
    const bool ok = readSubjectDetail(&source, accountKey, subjectId, out);
    f.close();
    return ok;
}

// Writes the encoded snapshot to tmp, then installs it over path with
// stateReplace. A cut before the install leaves the old snapshot readable; a
// cut between the renames leaves the new one in tmp (cacheLoadSnapshot reads it
// from there).
bool writeAtomic(const char* path, const char* tmp, const char* bak,
                 const std::vector<uint8_t>& bytes) {
    // "w" truncates a tmp file left behind by a crashed save, so no exists() +
    // remove() runs first: on this core both log an error when the file is
    // absent (FIX-26). The remove below only touches a tmp that exists.
    File f = stateFs().open(tmp, "w");
    if (!f) return false;
    const size_t wrote = f.write(bytes.data(), bytes.size());
    f.close();
    if (wrote != bytes.size()) {
        stateFs().remove(tmp);
        return false;
    }
    return stateReplace(tmp, path, bak);
}

void logSubjectCache(const char* what, size_t subjects, size_t bytes, uint32_t ms) {
    char line[96];
    snprintf(line, sizeof line, "[cache] subjects %s: %u subjects, %u bytes, %u ms", what,
             static_cast<unsigned>(subjects), static_cast<unsigned>(bytes),
             static_cast<unsigned>(ms));
    Serial.println(line);
}

// Opens and streams one subject cache file. Leaves *out untouched on failure.
bool loadSubjectsFile(fs::FS& fs, const char* path, SubjectCache* out, size_t* bytes) {
    if (!fs.exists(path)) return false;
    File f = fs.open(path, "r");
    if (!f) return false;
    const size_t size = static_cast<size_t>(f.size());
    if (size < kCacheHeaderBytes || size > kMaxSubjectsBytes) {
        f.close();
        return false;
    }
    FileSource source(f);
    const bool ok = readSubjectCache(&source, size, out);
    f.close();
    if (ok && bytes) *bytes = size;
    return ok;
}

}  // namespace

bool cacheLoadSnapshot(CacheSnapshot* out) {
    // Recovery order: a complete .tmp is newer than main (see outboxLoad), then
    // main, then .bak.
    std::vector<uint8_t> bytes;
    if (stateReadFile(kCacheTmp, kCacheHeaderBytes, kMaxSnapshotBytes, &bytes) &&
        decodeCacheSnapshot(bytes.data(), bytes.size(), out)) {
        Serial.println("[cache] recovered snapshot from .tmp");
        return true;
    }
    bytes.clear();
    if (stateReadFile(kCachePath, kCacheHeaderBytes, kMaxSnapshotBytes, &bytes)) {
        if (decodeCacheSnapshot(bytes.data(), bytes.size(), out)) return true;
        Serial.println("[cache] snapshot CRC/format error");
    }
    bytes.clear();
    if (stateReadFile(kCacheBak, kCacheHeaderBytes, kMaxSnapshotBytes, &bytes) &&
        decodeCacheSnapshot(bytes.data(), bytes.size(), out)) {
        Serial.println("[cache] recovered snapshot from .bak");
        return true;
    }
    return false;
}

bool cacheCheckSnapshotBytes(const uint8_t* data, size_t size, size_t* assignments) {
    // Heap, not stack: a snapshot holds its summary and assignment vectors.
    std::unique_ptr<CacheSnapshot> snapshot(new (std::nothrow) CacheSnapshot());
    if (!snapshot || !decodeCacheSnapshot(data, size, snapshot.get())) return false;
    if (assignments) *assignments = snapshot->assignments.size();
    return true;
}

bool cacheSaveSnapshot(const CacheSnapshot& snapshot) {
    std::vector<uint8_t> bytes;
    if (!encodeCacheSnapshot(snapshot, &bytes)) {
        Serial.println("[cache] snapshot encode failed");
        return false;
    }
    stateEnsureDirs();
    if (!writeAtomic(kCachePath, kCacheTmp, kCacheBak, bytes)) {
        stateNoteWriteFailure();
        Serial.println("[cache] snapshot write failed");
        return false;
    }
    return true;
}

void cacheClearSnapshot() {
    fs::FS& fs = stateFs();
    if (fs.exists(kCachePath)) fs.remove(kCachePath);
    if (fs.exists(kCacheTmp)) fs.remove(kCacheTmp);
    if (fs.exists(kCacheBak)) fs.remove(kCacheBak);
}

bool cacheLoadSubjects(fs::FS& sd, SubjectCache* out) {
    const uint32_t started = millis();
    size_t bytes = 0;
    if (loadSubjectsFile(sd, kSubjectsPath, out, &bytes)) {
        logSubjectCache("loaded", out->subjects.size(), bytes, millis() - started);
        return true;
    }
    Serial.println("[cache] subject CRC/format error");
    bytes = 0;
    if (loadSubjectsFile(sd, kSubjectsBak, out, &bytes)) {
        Serial.println("[cache] recovered subjects from .bak");
        logSubjectCache("loaded", out->subjects.size(), bytes, millis() - started);
        return true;
    }
    return false;
}

bool cacheLoadSubjectDetail(fs::FS& sd, uint32_t accountKey, uint32_t subjectId,
                            SubjectDetail* out) {
    return loadDetailFile(sd, kSubjectsPath, accountKey, subjectId, out) ||
           loadDetailFile(sd, kSubjectsBak, accountKey, subjectId, out);
}

bool cacheSaveSubjects(fs::FS& sd, const SubjectCache& cache) {
    return cacheSaveSubjects(sd, cache.meta, cache.subjects, cache.components);
}

bool cacheSaveSubjects(fs::FS& sd, const CacheMeta& meta, const std::vector<Subject>& subjects) {
    return cacheSaveSubjects(sd, meta, subjects, std::vector<SubjectRef>());
}

bool cacheSaveSubjects(fs::FS& sd, const CacheMeta& meta, const std::vector<Subject>& subjects,
                       const std::vector<SubjectRef>& components) {
    const uint32_t started = millis();
    sd.mkdir("/kanikey");
    sd.mkdir("/kanikey/cache");
    // "w" truncates a tmp left by a crashed save (see writeAtomic).
    File f = sd.open(kSubjectsTmp, "w");
    if (!f) {
        stateNoteWriteFailure();
        Serial.println("[cache] subjects write failed");
        return false;
    }
    FileSink sink(f);
    const bool encoded = writeSubjectCache(meta, subjects, components, &sink);
    f.close();
    if (!encoded) {
        sd.remove(kSubjectsTmp);
        Serial.println("[cache] subjects encode failed");
        return false;
    }
    if (!stateReplace(kSubjectsTmp, kSubjectsPath, kSubjectsBak)) {
        stateNoteWriteFailure();
        Serial.println("[cache] subjects write failed");
        return false;
    }
    logSubjectCache("saved", subjects.size(), sink.written(), millis() - started);
    return true;
}

void cacheClearSubjects(fs::FS& sd) {
    if (sd.exists(kSubjectsPath)) sd.remove(kSubjectsPath);
    if (sd.exists(kSubjectsTmp)) sd.remove(kSubjectsTmp);
    if (sd.exists(kSubjectsBak)) sd.remove(kSubjectsBak);
}

}  // namespace kk
