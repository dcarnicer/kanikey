#include "wk/Cache.h"

#include <cstring>
#include <utility>

#include "wk/Crc32.h"
#include "wk/SubjectCodec.h"

namespace kk {

namespace {

constexpr const char kSnapshotMagic[4] = {'K', 'K', 'C', 'A'};
constexpr const char kSubjectsMagic[4] = {'K', 'K', 'C', 'S'};

constexpr uint16_t kMaxBuckets = 64;
constexpr uint16_t kMaxBucketIds = 1000;
constexpr uint16_t kMaxAssignments = 128;
constexpr uint16_t kMaxSubjects = 128;
// Component records per batch (MEM-20). A batch of 20 reviews has about 30.
constexpr uint16_t kMaxComponents = 256;
constexpr uint16_t kMaxMeanings = 32;
constexpr uint16_t kMaxReadings = 32;
constexpr uint16_t kMaxList = 64;
constexpr uint16_t kMaxString = 16384;
constexpr size_t kStreamBufferBytes = 1024;

void put16(uint8_t* p, uint16_t v) {
    p[0] = static_cast<uint8_t>(v);
    p[1] = static_cast<uint8_t>(v >> 8);
}
void put32(uint8_t* p, uint32_t v) {
    p[0] = static_cast<uint8_t>(v);
    p[1] = static_cast<uint8_t>(v >> 8);
    p[2] = static_cast<uint8_t>(v >> 16);
    p[3] = static_cast<uint8_t>(v >> 24);
}
uint16_t get16(const uint8_t* p) {
    return static_cast<uint16_t>(p[0] | (p[1] << 8));
}
uint32_t get32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}

class NullSink : public ByteSink {
public:
    bool write(const uint8_t*, size_t) override { return true; }
};

// The encoder runs twice for the streaming path: pass 1 has a sink that counts
// bytes and CRC, pass 2 writes them. Without a sink it appends to `bytes_` as
// before, so the snapshot encoder and encodeSubjectCache() share one code path.
class Writer {
public:
    Writer() = default;
    explicit Writer(ByteSink* sink) : sink_(sink) {}

    void u8(uint8_t v) { put(&v, 1); }
    void u16(uint16_t v) {
        uint8_t b[2];
        put16(b, v);
        put(b, sizeof b);
    }
    void u32(uint32_t v) {
        uint8_t b[4];
        put32(b, v);
        put(b, sizeof b);
    }
    void str(std::string_view s) {
        if (!ok_) return;
        if (s.size() > kMaxString) {
            ok_ = false;
            return;
        }
        u16(static_cast<uint16_t>(s.size()));
        put(reinterpret_cast<const uint8_t*>(s.data()), s.size());
    }
    void raw(const std::vector<uint8_t>& data) { put(data.data(), data.size()); }
    bool ok() const { return ok_; }
    void fail() { ok_ = false; }
    std::vector<uint8_t>& bytes() { return bytes_; }
    // Payload bytes written so far and their CRC-32. Valid after a flush and
    // even when the sink discarded the bytes.
    uint32_t size() const { return size_; }
    uint32_t crc() const { return crc_ ^ 0xFFFFFFFFu; }
    // Writes a partially filled block to the sink. Without a sink it is a no-op.
    bool flush() {
        if (!ok_) return false;
        if (!used_) return true;
        if (!sink_ || !sink_->write(buf_, used_)) {
            ok_ = false;
            used_ = 0;
            return false;
        }
        used_ = 0;
        return true;
    }

private:
    void put(const uint8_t* data, size_t n) {
        if (!ok_ || n == 0) return;
        crc_ = crc32Update(crc_, data, n);
        size_ += static_cast<uint32_t>(n);
        if (!sink_) {
            bytes_.insert(bytes_.end(), data, data + n);
            return;
        }
        while (n) {
            const size_t room = sizeof buf_ - used_;
            const size_t chunk = n < room ? n : room;
            std::memcpy(buf_ + used_, data, chunk);
            used_ += chunk;
            data += chunk;
            n -= chunk;
            if (used_ == sizeof buf_ && !flush()) return;
        }
    }

    ByteSink* sink_ = nullptr;
    std::vector<uint8_t> bytes_;
    uint8_t buf_[kStreamBufferBytes];
    size_t used_ = 0;
    uint32_t size_ = 0;
    uint32_t crc_ = 0xFFFFFFFFu;
    bool ok_ = true;
};

// Reads exactly `size` bytes from the source, across short reads.
bool readExact(ByteSource* source, uint8_t* data, size_t size) {
    size_t got = 0;
    while (got < size) {
        const size_t n = source->read(data + got, size - got);
        if (n == 0 || n > size - got) return false;
        got += n;
    }
    return true;
}

class Reader {
public:
    Reader() = default;
    Reader(const uint8_t* data, size_t size) : data_(data), size_(size) {}
    // Streams the payload from `source`, which is already positioned after the
    // header. `payloadSize` bounds how many bytes are read.
    Reader(ByteSource* source, size_t payloadSize)
        : source_(source), remaining_(payloadSize) {}

    bool u8(uint8_t* v) {
        if (!ok_) return false;
        if (source_) return take(v, 1);
        if (pos_ + 1 > size_) return fail();
        *v = data_[pos_++];
        ++consumed_;
        return true;
    }
    bool u16(uint16_t* v) {
        if (!ok_) return false;
        uint8_t b[2];
        if (!bytes(b, sizeof b)) return false;
        *v = get16(b);
        return true;
    }
    bool u32(uint32_t* v) {
        if (!ok_) return false;
        uint8_t b[4];
        if (!bytes(b, sizeof b)) return false;
        *v = get32(b);
        return true;
    }
    bool str(std::string* out) {
        uint16_t n = 0;
        if (!u16(&n) || n > kMaxString) return fail();
        if (!source_) {
            if (pos_ + n > size_) return fail();
            out->assign(reinterpret_cast<const char*>(data_ + pos_), n);
            pos_ += n;
            consumed_ += n;
            return true;
        }
        if (n > remaining_) return fail();
        out->resize(n);
        if (n == 0) return true;
        return take(reinterpret_cast<uint8_t*>(&(*out)[0]), n);
    }
    // Reads a length-prefixed string into a fixed `capacity`-byte field (NUL
    // terminated). Fails when the string does not leave room for the NUL, so a
    // record never overflows its field.
    bool fixedStr(char* out, size_t capacity) {
        uint16_t n = 0;
        if (!u16(&n) || n > kMaxString || static_cast<size_t>(n) + 1 > capacity) return fail();
        if (n > 0 && !bytes(reinterpret_cast<uint8_t*>(out), n)) return false;
        out[n] = '\0';
        return true;
    }
    // True when the payload was consumed exactly: no trailing bytes.
    bool done() const { return ok_ && (source_ ? remaining_ == 0 : pos_ == size_); }
    bool ok() const { return ok_; }
    // Payload bytes consumed so far (the next read's payload offset).
    size_t consumed() const { return consumed_; }
    // Consumes `n` bytes without keeping them; they still count for the CRC.
    bool skip(size_t n) {
        uint8_t scratch[64];
        while (n) {
            const size_t chunk = n < sizeof scratch ? n : sizeof scratch;
            if (!bytes(scratch, chunk)) return false;
            n -= chunk;
        }
        return ok_;
    }
    // CRC-32 over the consumed payload bytes (streaming mode).
    uint32_t crc() const { return crc_ ^ 0xFFFFFFFFu; }

private:
    bool fail() {
        ok_ = false;
        return false;
    }
    bool bytes(uint8_t* out, size_t n) {
        if (source_) return take(out, n);
        if (pos_ + n > size_) return fail();
        std::memcpy(out, data_ + pos_, n);
        pos_ += n;
        consumed_ += n;
        return true;
    }
    // Consumes exactly n bytes from the buffer, refilling it as needed.
    bool take(uint8_t* out, size_t n) {
        if (!ok_) return false;
        if (n > remaining_) return fail();
        while (n) {
            if (pos_ == end_ && !refill()) return false;
            const size_t chunk = n < end_ - pos_ ? n : end_ - pos_;
            std::memcpy(out, buf_ + pos_, chunk);
            crc_ = crc32Update(crc_, buf_ + pos_, chunk);
            pos_ += chunk;
            out += chunk;
            n -= chunk;
            remaining_ -= chunk;
            consumed_ += chunk;
        }
        return true;
    }
    bool refill() {
        if (!source_ || remaining_ == 0) return fail();
        const size_t want = remaining_ < sizeof buf_ ? remaining_ : sizeof buf_;
        const size_t got = source_->read(buf_, want);
        if (got == 0 || got > want) return fail();
        pos_ = 0;
        end_ = got;
        return true;
    }

    const uint8_t* data_ = nullptr;
    size_t size_ = 0;
    size_t pos_ = 0;
    ByteSource* source_ = nullptr;
    uint8_t buf_[kStreamBufferBytes];
    size_t end_ = 0;
    size_t remaining_ = 0;
    size_t consumed_ = 0;
    uint32_t crc_ = 0xFFFFFFFFu;
    bool ok_ = true;
};

bool encodeFile(const char magic[4], const CacheMeta& meta, const std::vector<uint8_t>& payload,
                std::vector<uint8_t>* out, uint16_t version = kCacheVersion) {
    std::vector<uint8_t> bytes(kCacheHeaderBytes + payload.size(), 0);
    std::memcpy(bytes.data(), magic, 4);
    put16(bytes.data() + 4, version);
    put16(bytes.data() + 6, 0);
    put32(bytes.data() + 8, meta.savedAt);
    put32(bytes.data() + 12, meta.accountKey);
    put32(bytes.data() + 16, static_cast<uint32_t>(payload.size()));
    put32(bytes.data() + 20, crc32(payload.data(), payload.size()));
    if (!payload.empty())
        std::memcpy(bytes.data() + kCacheHeaderBytes, payload.data(), payload.size());
    *out = std::move(bytes);
    return true;
}

bool decodeFile(const char magic[4], const uint8_t* data, size_t size, CacheMeta* meta,
                Reader* payload, uint16_t minVersion, uint16_t maxVersion,
                uint16_t* versionOut = nullptr) {
    if (!data || size < kCacheHeaderBytes) return false;
    if (std::memcmp(data, magic, 4) != 0) return false;
    const uint16_t version = get16(data + 4);
    if (version < minVersion || version > maxVersion) return false;
    if (get16(data + 6) != 0) return false;
    const uint32_t payloadSize = get32(data + 16);
    if (payloadSize != size - kCacheHeaderBytes) return false;
    if (get32(data + 20) != crc32(data + kCacheHeaderBytes, payloadSize)) return false;
    meta->savedAt = get32(data + 8);
    meta->accountKey = get32(data + 12);
    if (versionOut) *versionOut = version;
    *payload = Reader(data + kCacheHeaderBytes, payloadSize);
    return true;
}

void encodeBuckets(Writer& w, const std::vector<SummaryBucket>& buckets) {
    if (buckets.size() > kMaxBuckets) {
        w.fail();
        return;
    }
    w.u16(static_cast<uint16_t>(buckets.size()));
    for (const SummaryBucket& b : buckets) {
        w.u32(b.availableAt);
        w.u16(b.count);
        if (b.subjectIds.size() > kMaxBucketIds) {
            w.fail();
            return;
        }
        w.u16(static_cast<uint16_t>(b.subjectIds.size()));
        for (uint32_t id : b.subjectIds) w.u32(id);
    }
}

bool decodeBuckets(Reader& r, std::vector<SummaryBucket>* out) {
    uint16_t count = 0;
    if (!r.u16(&count) || count > kMaxBuckets) return false;
    out->clear();
    out->reserve(count);
    for (uint16_t i = 0; i < count; ++i) {
        SummaryBucket b;
        uint16_t ids = 0;
        if (!r.u32(&b.availableAt) || !r.u16(&b.count) || !r.u16(&ids) ||
            ids > kMaxBucketIds)
            return false;
        b.subjectIds.reserve(ids);
        for (uint16_t j = 0; j < ids; ++j) {
            uint32_t id = 0;
            if (!r.u32(&id)) return false;
            b.subjectIds.push_back(id);
        }
        out->push_back(std::move(b));
    }
    return true;
}

void encodeStrings(Writer& w, const std::vector<std::string>& list) {
    if (list.size() > kMaxList) {
        w.fail();
        return;
    }
    w.u16(static_cast<uint16_t>(list.size()));
    for (const std::string& s : list) w.str(s);
}

bool decodeStrings(Reader& r, std::vector<std::string>* out) {
    uint16_t count = 0;
    if (!r.u16(&count) || count > kMaxList) return false;
    out->clear();
    out->reserve(count);
    for (uint16_t i = 0; i < count; ++i) {
        std::string s;
        if (!r.str(&s)) return false;
        out->push_back(std::move(s));
    }
    return true;
}

void encodeUser(Writer& w, const User& u) {
    w.str(u.username);
    w.u16(static_cast<uint16_t>(u.level < 0 ? 0 : u.level));
    w.u8(u.subscriptionActive ? 1 : 0);
    w.u16(static_cast<uint16_t>(u.maxLevelGranted < 0 ? 0 : u.maxLevelGranted));
    w.u16(static_cast<uint16_t>(u.lessonsBatchSize < 0 ? 0 : u.lessonsBatchSize));
    w.u8(static_cast<uint8_t>(u.reviewsOrder));
    w.u32(u.vacationStartedAt);
}

bool decodeUser(Reader& r, User* u) {
    uint16_t level = 0;
    uint8_t subscription = 0;
    uint16_t maxLevel = 0;
    uint16_t batch = 0;
    uint8_t order = 0;
    uint32_t vacation = 0;
    if (!r.str(&u->username) || !r.u16(&level) || !r.u8(&subscription) ||
        !r.u16(&maxLevel) || !r.u16(&batch) || !r.u8(&order) || !r.u32(&vacation))
        return false;
    if (order > static_cast<uint8_t>(ReviewOrder::LowerLevelsFirst)) return false;
    u->level = level;
    u->subscriptionActive = subscription != 0;
    u->maxLevelGranted = maxLevel;
    u->lessonsBatchSize = batch;
    u->reviewsOrder = static_cast<ReviewOrder>(order);
    u->vacationStartedAt = vacation;
    return true;
}

void encodeLevelProgress(Writer& w, const LevelProgress& p) {
    w.u8(p.level);
    w.u32(p.unlockedAt);
    w.u32(p.startedAt);
    w.u32(p.passedAt);
    w.u32(p.completedAt);
    w.u16(p.kanjiTotal);
    w.u16(p.kanjiPassed);
    w.u8(p.valid ? 1 : 0);
}

bool decodeLevelProgress(Reader& r, LevelProgress* p) {
    uint8_t valid = 0;
    if (!r.u8(&p->level) || !r.u32(&p->unlockedAt) || !r.u32(&p->startedAt) ||
        !r.u32(&p->passedAt) || !r.u32(&p->completedAt) || !r.u16(&p->kanjiTotal) ||
        !r.u16(&p->kanjiPassed) || !r.u8(&valid))
        return false;
    p->valid = valid != 0;
    return true;
}

void encodeSrsCounts(Writer& w, const SrsCounts& s) {
    w.u32(s.apprentice);
    w.u32(s.guru);
    w.u32(s.master);
    w.u32(s.enlightened);
    w.u32(s.burned);
    w.u8(s.valid ? 1 : 0);
}

bool decodeSrsCounts(Reader& r, SrsCounts* s) {
    uint8_t valid = 0;
    if (!r.u32(&s->apprentice) || !r.u32(&s->guru) || !r.u32(&s->master) ||
        !r.u32(&s->enlightened) || !r.u32(&s->burned) || !r.u8(&valid))
        return false;
    if (valid > 1) return false;
    s->valid = valid != 0;
    return true;
}

void encodeAssignment(Writer& w, const Assignment& a) {
    w.u32(a.id);
    w.u32(a.subjectId);
    w.u8(static_cast<uint8_t>(a.type));
    w.u8(a.srsStage);
    w.u32(a.availableAt);
    w.u32(a.dataUpdatedAt);
    w.u8(static_cast<uint8_t>((a.hidden ? 1 : 0) | (a.pendingReview ? 2 : 0)));
}

bool decodeAssignment(Reader& r, Assignment* a) {
    uint8_t type = 0;
    uint8_t flags = 0;
    if (!r.u32(&a->id) || !r.u32(&a->subjectId) || !r.u8(&type) || !r.u8(&a->srsStage) ||
        !r.u32(&a->availableAt) || !r.u32(&a->dataUpdatedAt) || !r.u8(&flags))
        return false;
    if (type > static_cast<uint8_t>(SubjectType::KanaVocabulary)) return false;
    a->type = static_cast<SubjectType>(type);
    a->hidden = (flags & 1) != 0;
    a->pendingReview = (flags & 2) != 0;
    return true;
}

void encodeMeaning(Writer& w, const Meaning& m) {
    w.str(m.text);
    w.u8(static_cast<uint8_t>((m.primary ? 1 : 0) | (m.accepted ? 2 : 0)));
}

bool decodeMeaning(Reader& r, Meaning* m) {
    uint8_t flags = 0;
    if (!r.str(&m->text) || !r.u8(&flags)) return false;
    m->primary = (flags & 1) != 0;
    m->accepted = (flags & 2) != 0;
    return true;
}

void encodeReading(Writer& w, const Reading& r) {
    w.str(r.text);
    w.u8(static_cast<uint8_t>((r.primary ? 1 : 0) | (r.accepted ? 2 : 0)));
    w.u8(static_cast<uint8_t>(r.type));
}

bool decodeReading(Reader& r, Reading* reading) {
    uint8_t flags = 0;
    uint8_t type = 0;
    if (!r.str(&reading->text) || !r.u8(&flags) || !r.u8(&type)) return false;
    if (type > static_cast<uint8_t>(ReadingType::Nanori)) return false;
    reading->primary = (flags & 1) != 0;
    reading->accepted = (flags & 2) != 0;
    reading->type = static_cast<ReadingType>(type);
    return true;
}

void encodeSubject(Writer& w, const Subject& s) {
    w.u32(s.id);
    w.u8(static_cast<uint8_t>(s.type));
    w.u8(s.level);
    w.str(s.characters);

    const uint16_t meanings = static_cast<uint16_t>(s.meanings.size());
    if (s.meanings.size() > kMaxMeanings) {
        w.fail();
        return;
    }
    w.u16(meanings);
    for (uint16_t i = 0; i < meanings; ++i) encodeMeaning(w, s.meanings[i]);

    if (s.readings.size() > kMaxReadings) {
        w.fail();
        return;
    }
    const uint16_t readings = static_cast<uint16_t>(s.readings.size());
    w.u16(readings);
    for (uint16_t i = 0; i < readings; ++i) encodeReading(w, s.readings[i]);

    encodeStrings(w, s.meaningSynonyms);
    encodeStrings(w, s.whitelist);
    encodeStrings(w, s.blacklist);

    if (s.componentSubjectIds.size() > kMaxList) {
        w.fail();
        return;
    }
    const uint16_t components = static_cast<uint16_t>(s.componentSubjectIds.size());
    w.u16(components);
    for (uint16_t i = 0; i < components; ++i) w.u32(s.componentSubjectIds[i]);

    // The detail-only fields (related ids, mnemonics, parts of speech, context
    // sentences) are not part of the resident record: see the detail section.
    w.str(s.meaningHint);
    w.str(s.readingHint);
    w.str(s.meaningNote);
    w.str(s.readingNote);
    w.u32(s.meaningCorrect);
    w.u32(s.meaningIncorrect);
    w.u32(s.readingCorrect);
    w.u32(s.readingIncorrect);
    w.u16(s.meaningMaxStreak);
    w.u16(s.meaningCurrentStreak);
    w.u16(s.readingMaxStreak);
    w.u16(s.readingCurrentStreak);
    w.u8(s.percentageCorrect);
    w.u8(s.hasReviewStats ? 1 : 0);
    w.str(s.audioUrl[0]);
    w.str(s.audioUrl[1]);
}

bool decodeSubject(Reader& r, Subject* s) {
    uint8_t type = 0;
    if (!r.u32(&s->id) || !r.u8(&type) || !r.u8(&s->level)) return false;
    if (type > static_cast<uint8_t>(SubjectType::KanaVocabulary)) return false;
    s->type = static_cast<SubjectType>(type);
    if (!r.str(&s->characters)) return false;

    uint16_t meanings = 0;
    if (!r.u16(&meanings) || meanings > kMaxMeanings) return false;
    s->meanings.reserve(meanings);
    for (uint16_t i = 0; i < meanings; ++i) {
        Meaning m;
        if (!decodeMeaning(r, &m)) return false;
        s->meanings.push_back(std::move(m));
    }

    uint16_t readings = 0;
    if (!r.u16(&readings) || readings > kMaxReadings) return false;
    s->readings.reserve(readings);
    for (uint16_t i = 0; i < readings; ++i) {
        Reading reading;
        if (!decodeReading(r, &reading)) return false;
        s->readings.push_back(std::move(reading));
    }

    if (!decodeStrings(r, &s->meaningSynonyms) || !decodeStrings(r, &s->whitelist) ||
        !decodeStrings(r, &s->blacklist))
        return false;

    uint16_t components = 0;
    if (!r.u16(&components) || components > kMaxList) return false;
    s->componentSubjectIds.reserve(components);
    for (uint16_t i = 0; i < components; ++i) {
        uint32_t id = 0;
        if (!r.u32(&id)) return false;
        s->componentSubjectIds.push_back(id);
    }

    if (!r.str(&s->meaningHint) || !r.str(&s->readingHint) || !r.str(&s->meaningNote) ||
        !r.str(&s->readingNote))
        return false;
    uint8_t hasStats = 0;
    if (!r.u32(&s->meaningCorrect) || !r.u32(&s->meaningIncorrect) || !r.u32(&s->readingCorrect) ||
        !r.u32(&s->readingIncorrect) || !r.u16(&s->meaningMaxStreak) ||
        !r.u16(&s->meaningCurrentStreak) || !r.u16(&s->readingMaxStreak) ||
        !r.u16(&s->readingCurrentStreak) || !r.u8(&s->percentageCorrect) || !r.u8(&hasStats))
        return false;
    s->hasReviewStats = hasStats != 0;
    if (!r.str(&s->audioUrl[0]) || !r.str(&s->audioUrl[1])) return false;
    return true;
}

// A component record: id, type, then the characters and the meaning as strings.
// The decoder reads them into the record's fixed fields (see Reader::fixedStr).
void encodeSubjectRef(Writer& w, const SubjectRef& ref) {
    w.u32(ref.id);
    w.u8(static_cast<uint8_t>(ref.type));
    w.str(std::string_view(ref.characters));
    w.str(std::string_view(ref.meaning));
}

bool decodeSubjectRef(Reader& r, SubjectRef* ref) {
    uint8_t type = 0;
    if (!r.u32(&ref->id) || !r.u8(&type)) return false;
    if (type > static_cast<uint8_t>(SubjectType::KanaVocabulary)) return false;
    ref->type = static_cast<SubjectType>(type);
    return r.fixedStr(ref->characters, sizeof ref->characters) &&
           r.fixedStr(ref->meaning, sizeof ref->meaning);
}

// The component list follows the subjects in the payload: u16 count, records.
bool encodeComponents(Writer& w, const std::vector<SubjectRef>& components) {
    if (components.size() > kMaxComponents) {
        w.fail();
        return false;
    }
    w.u16(static_cast<uint16_t>(components.size()));
    for (const SubjectRef& ref : components) encodeSubjectRef(w, ref);
    return w.ok();
}

// KKCS v15 detail section (MEM-22), after the components:
//   u16 count | count x { u32 id, u32 offset, u32 length, u32 crc } | records
//   then, as the last four payload bytes, u32 = payload offset of `count`.
// `offset` is relative to the payload start and every record is a
// subjectDetailEncode() blob guarded by its own CRC, so one subject's detail can
// be read with three small reads and no pass over the file.
constexpr size_t kDetailEntryBytes = 16;

// Writes the whole subject-file payload. The vector and streaming encoders both
// use it, so their bytes match. A subject without detail makes the encoding
// fail: it would otherwise be saved with empty mnemonics.
bool encodeSubjectPayload(Writer& w, const std::vector<Subject>& subjects,
                          const std::vector<SubjectRef>& components) {
    w.u16(static_cast<uint16_t>(subjects.size()));
    for (const Subject& s : subjects) encodeSubject(w, s);
    if (!encodeComponents(w, components) || !w.ok()) return false;

    const uint32_t detailStart = w.size();
    struct Blob {
        uint32_t length = 0;
        uint32_t crc = 0;
    };
    std::vector<Blob> blobs(subjects.size());
    std::vector<uint8_t> blob;
    for (size_t i = 0; i < subjects.size(); ++i) {
        if (!subjects[i].detail || !subjectDetailEncode(*subjects[i].detail, &blob)) return false;
        blobs[i].length = static_cast<uint32_t>(blob.size());
        blobs[i].crc = crc32(blob.data(), blob.size());
    }
    w.u16(static_cast<uint16_t>(subjects.size()));
    uint32_t offset = detailStart + 2 + static_cast<uint32_t>(subjects.size() * kDetailEntryBytes);
    for (size_t i = 0; i < subjects.size(); ++i) {
        w.u32(subjects[i].id);
        w.u32(offset);
        w.u32(blobs[i].length);
        w.u32(blobs[i].crc);
        offset += blobs[i].length;
    }
    for (const Subject& s : subjects) {
        if (!subjectDetailEncode(*s.detail, &blob)) return false;
        w.raw(blob);
    }
    w.u32(detailStart);
    return w.ok();
}

// Decodes the resident subject records and the component list, then walks the
// detail section without keeping it (the table must be consistent with the
// subjects), and requires the payload to be fully consumed. The caller
// validates the header CRC (vector path) or the running CRC (streaming path).
bool decodeSubjects(Reader& r, SubjectCache* cache) {
    uint16_t count = 0;
    if (!r.u16(&count) || count > kMaxSubjects) return false;
    cache->subjects.reserve(count);
    for (uint16_t i = 0; i < count; ++i) {
        Subject s;
        if (!decodeSubject(r, &s)) return false;
        cache->subjects.push_back(std::move(s));
    }
    uint16_t components = 0;
    if (!r.u16(&components) || components > kMaxComponents) return false;
    cache->components.reserve(components);
    for (uint16_t i = 0; i < components; ++i) {
        SubjectRef ref;
        if (!decodeSubjectRef(r, &ref)) return false;
        cache->components.push_back(ref);
    }

    const size_t detailStart = r.consumed();
    uint16_t entries = 0;
    if (!r.u16(&entries) || entries != count) return false;
    uint64_t expected = detailStart + 2 + static_cast<uint64_t>(count) * kDetailEntryBytes;
    uint64_t total = 0;
    for (uint16_t i = 0; i < count; ++i) {
        uint32_t id = 0, offset = 0, length = 0, crc = 0;
        if (!r.u32(&id) || !r.u32(&offset) || !r.u32(&length) || !r.u32(&crc)) return false;
        if (id != cache->subjects[i].id || offset != expected) return false;
        expected += length;
        total += length;
    }
    if (total > 0xFFFFFFu || !r.skip(static_cast<size_t>(total))) return false;
    uint32_t trailer = 0;
    if (!r.u32(&trailer) || trailer != detailStart) return false;
    return r.done();
}

}  // namespace

uint32_t cacheAccountKey(std::string_view token) {
    uint32_t h = 2166136261u;
    for (unsigned char c : token) {
        h ^= c;
        h *= 16777619u;
    }
    return h;
}

bool encodeCacheSnapshot(const CacheSnapshot& snapshot, std::vector<uint8_t>* out,
                         uint16_t version) {
    if (!out) return false;
    Writer w;
    w.str(snapshot.summary.nextReviewsAt);
    w.u32(snapshot.summary.dataUpdatedAt);
    encodeBuckets(w, snapshot.summary.lessons);
    encodeBuckets(w, snapshot.summary.reviews);
    encodeUser(w, snapshot.user);
    encodeLevelProgress(w, snapshot.levelProgress);
    encodeSrsCounts(w, snapshot.srs);
    if (version >= 12) {
        w.u32(snapshot.lastFullAt);
        w.u32(snapshot.lastQuickAt);
        w.u32(snapshot.lastUserAt);
    }
    if (snapshot.assignments.size() > kMaxAssignments) return false;
    w.u16(static_cast<uint16_t>(snapshot.assignments.size()));
    for (const Assignment& a : snapshot.assignments) encodeAssignment(w, a);
    if (!w.ok()) return false;
    return encodeFile(kSnapshotMagic, snapshot.meta, w.bytes(), out, version);
}

bool decodeCacheSnapshot(const uint8_t* data, size_t size, CacheSnapshot* out) {
    if (!out) return false;
    CacheMeta meta;
    Reader r;
    uint16_t version = kCacheVersion;
    if (!decodeFile(kSnapshotMagic, data, size, &meta, &r, kCacheVersionMin, kCacheVersion,
                    &version))
        return false;
    CacheSnapshot snapshot;
    snapshot.meta = meta;
    if (!r.str(&snapshot.summary.nextReviewsAt) ||
        !r.u32(&snapshot.summary.dataUpdatedAt) ||
        !decodeBuckets(r, &snapshot.summary.lessons) ||
        !decodeBuckets(r, &snapshot.summary.reviews) || !decodeUser(r, &snapshot.user) ||
        !decodeLevelProgress(r, &snapshot.levelProgress) ||
        !decodeSrsCounts(r, &snapshot.srs))
        return false;
    if (version >= 12) {
        if (!r.u32(&snapshot.lastFullAt) || !r.u32(&snapshot.lastQuickAt) ||
            !r.u32(&snapshot.lastUserAt))
            return false;
    } else {
        // v11 knew only the save time; treat it as the last contact of each
        // kind so the first boot after the upgrade does not run a full sync
        // just because the new fields are missing.
        snapshot.lastFullAt = meta.savedAt;
        snapshot.lastQuickAt = meta.savedAt;
        snapshot.lastUserAt = meta.savedAt;
    }
    uint16_t count = 0;
    if (!r.u16(&count) || count > kMaxAssignments) return false;
    snapshot.assignments.reserve(count);
    for (uint16_t i = 0; i < count; ++i) {
        Assignment a;
        if (!decodeAssignment(r, &a)) return false;
        snapshot.assignments.push_back(a);
    }
    if (!r.done()) return false;
    *out = std::move(snapshot);
    return true;
}

bool encodeSubjectCache(const CacheMeta& meta, const std::vector<Subject>& subjects,
                        const std::vector<SubjectRef>& components, std::vector<uint8_t>* out) {
    if (!out) return false;
    if (subjects.size() > kMaxSubjects) return false;
    Writer w;
    if (!encodeSubjectPayload(w, subjects, components)) return false;
    return encodeFile(kSubjectsMagic, meta, w.bytes(), out, kSubjectsVersion);
}

bool encodeSubjectCache(const CacheMeta& meta, const std::vector<Subject>& subjects,
                        std::vector<uint8_t>* out) {
    return encodeSubjectCache(meta, subjects, std::vector<SubjectRef>(), out);
}

bool encodeSubjectCache(const SubjectCache& cache, std::vector<uint8_t>* out) {
    return encodeSubjectCache(cache.meta, cache.subjects, cache.components, out);
}

bool decodeSubjectCache(const uint8_t* data, size_t size, SubjectCache* out) {
    if (!out) return false;
    CacheMeta meta;
    Reader r;
    if (!decodeFile(kSubjectsMagic, data, size, &meta, &r, kSubjectsVersion, kSubjectsVersion))
        return false;
    SubjectCache cache;
    cache.meta = meta;
    if (!decodeSubjects(r, &cache)) return false;
    *out = std::move(cache);
    return true;
}

bool writeSubjectCache(const CacheMeta& meta, const std::vector<Subject>& subjects,
                       const std::vector<SubjectRef>& components, ByteSink* sink) {
    if (!sink) return false;
    if (subjects.size() > kMaxSubjects) return false;

    // Pass 1: measure the payload and its CRC without keeping any bytes.
    uint32_t payloadSize = 0;
    uint32_t payloadCrc = 0;
    {
        NullSink discard;
        Writer counter(&discard);
        if (!encodeSubjectPayload(counter, subjects, components)) return false;
        payloadSize = counter.size();
        payloadCrc = counter.crc();
    }

    // The header is the same as encodeFile() would build.
    uint8_t header[kCacheHeaderBytes];
    std::memset(header, 0, sizeof header);
    std::memcpy(header, kSubjectsMagic, 4);
    put16(header + 4, kSubjectsVersion);
    put16(header + 6, 0);
    put32(header + 8, meta.savedAt);
    put32(header + 12, meta.accountKey);
    put32(header + 16, payloadSize);
    put32(header + 20, payloadCrc);
    if (!sink->write(header, sizeof header)) return false;

    // Pass 2: the same encoder again, now with a 1 KB block per sink write.
    Writer writer(sink);
    if (!encodeSubjectPayload(writer, subjects, components)) return false;
    if (!writer.flush()) return false;
    return writer.size() == payloadSize && writer.crc() == payloadCrc;
}

bool writeSubjectCache(const CacheMeta& meta, const std::vector<Subject>& subjects,
                       ByteSink* sink) {
    return writeSubjectCache(meta, subjects, std::vector<SubjectRef>(), sink);
}

bool readSubjectCache(ByteSource* source, size_t fileSize, SubjectCache* out) {
    if (!source || !out) return false;
    if (fileSize < kCacheHeaderBytes) return false;
    uint8_t header[kCacheHeaderBytes];
    if (!readExact(source, header, sizeof header)) return false;
    if (std::memcmp(header, kSubjectsMagic, 4) != 0) return false;
    const uint16_t version = get16(header + 4);
    if (version != kSubjectsVersion) return false;
    if (get16(header + 6) != 0) return false;
    const uint32_t payloadSize = get32(header + 16);
    if (payloadSize != fileSize - kCacheHeaderBytes) return false;

    CacheMeta meta;
    meta.savedAt = get32(header + 8);
    meta.accountKey = get32(header + 12);

    Reader r(source, payloadSize);
    SubjectCache cache;
    cache.meta = meta;
    // Same end checks as decodeSubjectCache(): the whole payload must be used
    // and its CRC must match the header.
    if (!decodeSubjects(r, &cache)) return false;
    if (r.crc() != get32(header + 20)) return false;
    *out = std::move(cache);
    return true;
}

bool readSubjectDetail(ByteRandomSource* source, uint32_t accountKey, uint32_t subjectId,
                       SubjectDetail* out) {
    if (!source || !out) return false;
    const uint32_t fileSize = source->size();
    if (fileSize < kCacheHeaderBytes + 2 + 4) return false;
    uint8_t header[kCacheHeaderBytes];
    if (!source->readAt(0, header, sizeof header)) return false;
    if (std::memcmp(header, kSubjectsMagic, 4) != 0) return false;
    if (get16(header + 4) != kSubjectsVersion || get16(header + 6) != 0) return false;
    if (accountKey != 0 && get32(header + 12) != accountKey) return false;
    const uint32_t payloadSize = get32(header + 16);
    if (payloadSize != fileSize - kCacheHeaderBytes) return false;

    uint8_t word[4];
    if (!source->readAt(fileSize - 4, word, sizeof word)) return false;
    const uint32_t detailStart = get32(word);
    // The section holds at least its count and the trailer.
    if (detailStart > payloadSize || payloadSize - detailStart < 2 + 4) return false;
    uint8_t countBytes[2];
    if (!source->readAt(kCacheHeaderBytes + detailStart, countBytes, sizeof countBytes))
        return false;
    const uint32_t count = get16(countBytes);
    if (count > kMaxSubjects) return false;
    const uint32_t tableEnd = detailStart + 2 + static_cast<uint32_t>(count * kDetailEntryBytes);
    if (tableEnd > payloadSize - 4) return false;

    for (uint32_t i = 0; i < count; ++i) {
        uint8_t entry[kDetailEntryBytes];
        if (!source->readAt(kCacheHeaderBytes + detailStart + 2 + i * kDetailEntryBytes, entry,
                            sizeof entry))
            return false;
        if (get32(entry) != subjectId) continue;
        const uint32_t offset = get32(entry + 4);
        const uint32_t length = get32(entry + 8);
        const uint32_t crc = get32(entry + 12);
        // The record lies between the table and the trailer.
        if (offset < tableEnd || length > payloadSize || offset > payloadSize - 4 ||
            length > payloadSize - 4 - offset)
            return false;
        std::vector<uint8_t> blob(length);
        if (length && !source->readAt(kCacheHeaderBytes + offset, blob.data(), length))
            return false;
        if (crc32(blob.data(), blob.size()) != crc) return false;
        SubjectDetail detail;
        if (!subjectDetailDecode(blob.data(), blob.size(), &detail)) return false;
        *out = std::move(detail);
        return true;
    }
    return false;
}

}  // namespace kk
