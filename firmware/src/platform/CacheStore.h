#pragma once
// Persistent cache files on the microSD card: the Home/batch snapshot under
// /kanikey/state (STO-01) and the subject payload under /kanikey/cache. Both
// use temp + stateReplace with a .bak copy (see platform/StateFs.h).
#include <FS.h>

#include <cstddef>
#include <cstdint>

#include "wk/Cache.h"

namespace kk {

bool cacheLoadSnapshot(CacheSnapshot* out);
bool cacheSaveSnapshot(const CacheSnapshot& snapshot);
// STO-04: the snapshot format check on a whole file image (decodeCacheSnapshot).
// `assignments` receives the assignment count when it is not null.
bool cacheCheckSnapshotBytes(const uint8_t* data, size_t size, size_t* assignments);
void cacheClearSnapshot();

bool cacheLoadSubjects(fs::FS& sd, SubjectCache* out);
// MEM-22: one subject's detail-only fields from the batch file (KKCS v15 offset
// table), without loading the rest. `accountKey` 0 skips the account check.
bool cacheLoadSubjectDetail(fs::FS& sd, uint32_t accountKey, uint32_t subjectId,
                            SubjectDetail* out);
bool cacheSaveSubjects(fs::FS& sd, const SubjectCache& cache);
// Encodes the vector directly; avoids copying all Subject strings. The batch's
// component records go in the same file (KKCS v14+).
bool cacheSaveSubjects(fs::FS& sd, const CacheMeta& meta, const std::vector<Subject>& subjects,
                       const std::vector<SubjectRef>& components);
bool cacheSaveSubjects(fs::FS& sd, const CacheMeta& meta, const std::vector<Subject>& subjects);
void cacheClearSubjects(fs::FS& sd);

}  // namespace kk
