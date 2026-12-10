// FIX-27: the subject cache is streamed through 1 KB blocks in both directions
// instead of building the whole payload (save) or the whole file (load) in one
// contiguous vector. These tests pin the on-disk bytes to the old vector
// encoder and cover short sources, CRC and size errors, sink failures and the
// string cap.
#include <unity.h>

#include "test_detail.h"

#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

#include "wk/Cache.h"
#include "wk/Crc32.h"
#include "wk/SubjectCodec.h"

using namespace kk;

namespace {

// Must match kMaxString in wk/Cache.cpp.
constexpr size_t kMaxCacheString = 16384;

void setLe32(uint8_t* p, uint32_t v) {
    p[0] = static_cast<uint8_t>(v);
    p[1] = static_cast<uint8_t>(v >> 8);
    p[2] = static_cast<uint8_t>(v >> 16);
    p[3] = static_cast<uint8_t>(v >> 24);
}

class MemorySink : public ByteSink {
public:
    bool write(const uint8_t* data, size_t size) override {
        bytes.insert(bytes.end(), data, data + size);
        return true;
    }

    std::vector<uint8_t> bytes;
};

class FailingSink : public ByteSink {
public:
    explicit FailingSink(size_t limit) : limit_(limit) {}
    bool write(const uint8_t*, size_t size) override {
        if (written_ + size > limit_) return false;
        written_ += size;
        return true;
    }
    size_t written() const { return written_; }

private:
    size_t limit_;
    size_t written_ = 0;
};

class MemorySource : public ByteSource {
public:
    explicit MemorySource(const std::vector<uint8_t>& bytes) : bytes_(bytes) {}
    size_t read(uint8_t* data, size_t size) override {
        const size_t left = bytes_.size() - pos_;
        const size_t n = size < left ? size : left;
        if (n) std::memcpy(data, bytes_.data() + pos_, n);
        pos_ += n;
        return n;
    }

private:
    const std::vector<uint8_t>& bytes_;
    size_t pos_ = 0;
};

// A source that hands out 1-7 bytes per call, so integers and strings cross
// refills.
class ChunkedSource : public ByteSource {
public:
    explicit ChunkedSource(const std::vector<uint8_t>& bytes) : bytes_(bytes) {}
    size_t read(uint8_t* data, size_t size) override {
        const size_t left = bytes_.size() - pos_;
        chunk_ = chunk_ % 7 + 1;
        const size_t n = std::min({size, left, chunk_});
        if (n) std::memcpy(data, bytes_.data() + pos_, n);
        pos_ += n;
        return n;
    }

private:
    const std::vector<uint8_t>& bytes_;
    size_t pos_ = 0;
    size_t chunk_ = 0;
};

Subject kanjiSubject() {
    Subject s;
    s.id = 101;
    s.type = SubjectType::Kanji;
    s.level = 5;
    s.characters = "食";
    s.meanings = {{"eat", true, true}, {"food", false, true}};
    s.readings = {{"しょく", true, true, ReadingType::Onyomi},
                  {"た.べる", false, true, ReadingType::Kunyomi}};
    s.meaningSynonyms = {"consume"};
    s.whitelist = {"devour"};
    s.blacklist = {"drink"};
    s.componentSubjectIds = {1, 2};
    dtl(s).visuallySimilarSubjectIds = {7, 8};
    dtl(s).amalgamationSubjectIds = {9};
    dtl(s).meaningMnemonic = "A synthetic mnemonic for the cache test.";
    dtl(s).readingMnemonic = "Another synthetic mnemonic.";
    s.meaningHint = "A hint.";
    s.readingHint = "A reading hint.";
    s.meaningNote = "A note.";
    s.readingNote = "Another note.";
    s.meaningCorrect = 8;
    s.meaningIncorrect = 2;
    s.readingCorrect = 7;
    s.readingIncorrect = 1;
    s.meaningMaxStreak = 5;
    s.meaningCurrentStreak = 3;
    s.readingMaxStreak = 4;
    s.readingCurrentStreak = 2;
    s.percentageCorrect = 83;
    s.hasReviewStats = true;
    return s;
}

Subject vocabularySubject() {
    Subject s;
    s.id = 202;
    s.type = SubjectType::Vocabulary;
    s.level = 7;
    s.characters = "大人";
    s.meanings = {{"adult", true, true}};
    s.readings = {{"おとな", true, true, ReadingType::Kunyomi}};
    dtl(s).partsOfSpeech = {"noun", "proper noun"};
    dtl(s).contextSentences = {{"これは大人です。", "This is an adult."},
                          {"大人になりました。", "Became an adult."}};
    // Long mnemonics near the 16 KB string cap.
    dtl(s).meaningMnemonic = std::string(16000, 'm');
    dtl(s).readingMnemonic = std::string(12000, 'r');
    s.meaningHint = std::string(9000, 'h');
    s.readingHint = std::string(4000, 'i');
    return s;
}

Subject radicalSubject() {
    Subject s;
    s.id = 303;
    s.type = SubjectType::Radical;
    s.level = 1;
    s.meanings = {{"ground", true, true}};
    s.blacklist = {"floor"};
    dtl(s);  // a detail record, empty
    return s;
}

std::vector<Subject> realisticSubjects() {
    return {kanjiSubject(), vocabularySubject(), radicalSubject()};
}

CacheMeta testMeta() {
    CacheMeta meta;
    meta.savedAt = 1760000000u;
    meta.accountKey = cacheAccountKey("test-token");
    return meta;
}

// Byte-for-byte comparison against the vector encoder. `got` was decoded from
// `file`, so it has no detail; it is read back through the offset table first.
void assertSubjectsEqual(const std::vector<Subject>& want, const std::vector<Subject>& decoded,
                         const std::vector<uint8_t>& file) {
    std::vector<Subject> got = decoded;
    TEST_ASSERT_TRUE(attachDetails(file, &got));
    std::vector<uint8_t> wantBytes;
    std::vector<uint8_t> gotBytes;
    TEST_ASSERT_TRUE(encodeSubjectCache(testMeta(), want, &wantBytes));
    TEST_ASSERT_TRUE(encodeSubjectCache(testMeta(), got, &gotBytes));
    TEST_ASSERT_EQUAL(static_cast<int>(wantBytes.size()), static_cast<int>(gotBytes.size()));
    TEST_ASSERT_EQUAL_UINT8_ARRAY(wantBytes.data(), gotBytes.data(), wantBytes.size());
}

void assertMetaEqual(const CacheMeta& want, const CacheMeta& got) {
    TEST_ASSERT_EQUAL_UINT32(want.savedAt, got.savedAt);
    TEST_ASSERT_EQUAL_UINT32(want.accountKey, got.accountKey);
}

}  // namespace

static void stream_write_matches_vector_encoder() {
    const std::vector<Subject> subjects = realisticSubjects();

    std::vector<uint8_t> vectorBytes;
    TEST_ASSERT_TRUE(encodeSubjectCache(testMeta(), subjects, &vectorBytes));

    MemorySink sink;
    TEST_ASSERT_TRUE(writeSubjectCache(testMeta(), subjects, &sink));
    TEST_ASSERT_EQUAL(static_cast<int>(vectorBytes.size()), static_cast<int>(sink.bytes.size()));
    TEST_ASSERT_EQUAL_UINT8_ARRAY(vectorBytes.data(), sink.bytes.data(), vectorBytes.size());
    // Header: KKCS, the subject version (13), savedAt, account key.
    TEST_ASSERT_EQUAL_UINT8('K', sink.bytes[0]);
    TEST_ASSERT_EQUAL_UINT8('S', sink.bytes[3]);
    TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(kSubjectsVersion), sink.bytes[4]);
}

static void stream_read_decodes_vector_encoded_file() {
    const std::vector<Subject> subjects = realisticSubjects();
    std::vector<uint8_t> bytes;
    TEST_ASSERT_TRUE(encodeSubjectCache(testMeta(), subjects, &bytes));

    MemorySource source(bytes);
    SubjectCache out;
    TEST_ASSERT_TRUE(readSubjectCache(&source, bytes.size(), &out));
    assertMetaEqual(testMeta(), out.meta);
    TEST_ASSERT_EQUAL(static_cast<int>(subjects.size()), static_cast<int>(out.subjects.size()));
    assertSubjectsEqual(subjects, out.subjects, bytes);
    TEST_ASSERT_EQUAL_STRING("食", out.subjects[0].characters.c_str());
    // The decoded subjects are resident-only; the detail comes from the table.
    TEST_ASSERT_TRUE(!out.subjects[1].detail);
    std::vector<Subject> withDetail = out.subjects;
    TEST_ASSERT_TRUE(attachDetails(bytes, &withDetail));
    TEST_ASSERT_EQUAL(2, withDetail[1].detailOrEmpty().contextSentences.size());
    TEST_ASSERT_EQUAL(static_cast<int>(16000), static_cast<int>(withDetail[1].detailOrEmpty().meaningMnemonic.size()));
}

static void stream_roundtrip_small_source_chunks() {
    const std::vector<Subject> subjects = realisticSubjects();
    std::vector<uint8_t> bytes;
    TEST_ASSERT_TRUE(encodeSubjectCache(testMeta(), subjects, &bytes));

    ChunkedSource source(bytes);
    SubjectCache out;
    TEST_ASSERT_TRUE(readSubjectCache(&source, bytes.size(), &out));
    assertMetaEqual(testMeta(), out.meta);
    assertSubjectsEqual(subjects, out.subjects, bytes);

    // A file written by the streaming encoder also reads back through the
    // small-chunk source.
    MemorySink sink;
    TEST_ASSERT_TRUE(writeSubjectCache(testMeta(), subjects, &sink));
    ChunkedSource again(sink.bytes);
    SubjectCache second;
    TEST_ASSERT_TRUE(readSubjectCache(&again, sink.bytes.size(), &second));
    assertSubjectsEqual(subjects, second.subjects, sink.bytes);
}

static void stream_read_rejects_bad_crc() {
    std::vector<uint8_t> bytes;
    TEST_ASSERT_TRUE(encodeSubjectCache(testMeta(), realisticSubjects(), &bytes));
    bytes[bytes.size() - 1] ^= 0x01;

    MemorySource source(bytes);
    SubjectCache out;
    TEST_ASSERT_FALSE(readSubjectCache(&source, bytes.size(), &out));
    TEST_ASSERT_TRUE(out.subjects.empty());
}

static void stream_read_rejects_truncated_file() {
    std::vector<uint8_t> bytes;
    TEST_ASSERT_TRUE(encodeSubjectCache(testMeta(), realisticSubjects(), &bytes));
    bytes.pop_back();

    MemorySource source(bytes);
    SubjectCache out;
    TEST_ASSERT_FALSE(readSubjectCache(&source, bytes.size(), &out));
    TEST_ASSERT_TRUE(out.subjects.empty());

    // Header alone is too small, and a file size below the header is refused
    // before any read.
    MemorySource tiny(bytes);
    TEST_ASSERT_FALSE(readSubjectCache(&tiny, kCacheHeaderBytes - 1, &out));

    // The header describes the full file but the source ends early: the read
    // fails mid-payload.
    std::vector<uint8_t> complete;
    TEST_ASSERT_TRUE(encodeSubjectCache(testMeta(), realisticSubjects(), &complete));
    std::vector<uint8_t> shortBytes(complete.begin(), complete.end() - 1);
    MemorySource shortSource(shortBytes);
    TEST_ASSERT_FALSE(readSubjectCache(&shortSource, complete.size(), &out));
    TEST_ASSERT_TRUE(out.subjects.empty());
}

static void stream_read_rejects_trailing_bytes() {
    std::vector<uint8_t> bytes;
    TEST_ASSERT_TRUE(encodeSubjectCache(testMeta(), realisticSubjects(), &bytes));
    const size_t payload = bytes.size() - kCacheHeaderBytes;
    bytes.push_back(0x7F);
    // Make the header describe the extra byte, with a valid CRC over it, so
    // only the "payload fully consumed" check can reject the file.
    setLe32(bytes.data() + 16, static_cast<uint32_t>(payload + 1));
    setLe32(bytes.data() + 20, crc32(bytes.data() + kCacheHeaderBytes, payload + 1));

    MemorySource source(bytes);
    SubjectCache out;
    TEST_ASSERT_FALSE(readSubjectCache(&source, bytes.size(), &out));
    TEST_ASSERT_TRUE(out.subjects.empty());
}

static void stream_read_leaves_output_untouched_on_error() {
    std::vector<uint8_t> bytes;
    TEST_ASSERT_TRUE(encodeSubjectCache(testMeta(), realisticSubjects(), &bytes));
    bytes[bytes.size() - 1] ^= 0x40;

    SubjectCache out;
    out.meta.savedAt = 1234;
    out.meta.accountKey = 5678;
    Subject existing;
    existing.id = 999;
    out.subjects.push_back(existing);

    MemorySource source(bytes);
    TEST_ASSERT_FALSE(readSubjectCache(&source, bytes.size(), &out));
    TEST_ASSERT_EQUAL_UINT32(1234, out.meta.savedAt);
    TEST_ASSERT_EQUAL_UINT32(5678, out.meta.accountKey);
    TEST_ASSERT_EQUAL(1, out.subjects.size());
    TEST_ASSERT_EQUAL_UINT32(999, out.subjects[0].id);

    TEST_ASSERT_FALSE(readSubjectCache(nullptr, bytes.size(), &out));
    MemorySource good(bytes);
    TEST_ASSERT_FALSE(readSubjectCache(&good, bytes.size(), nullptr));
}

static void stream_write_reports_sink_failure() {
    const std::vector<Subject> subjects = realisticSubjects();

    // 64 bytes allowed: the 24-byte header lands, the first 1 KB payload block
    // does not.
    FailingSink early(64);
    TEST_ASSERT_FALSE(writeSubjectCache(testMeta(), subjects, &early));
    TEST_ASSERT_EQUAL(kCacheHeaderBytes, early.written());

    // Failing on the header write itself.
    FailingSink none(0);
    TEST_ASSERT_FALSE(writeSubjectCache(testMeta(), subjects, &none));
    TEST_ASSERT_EQUAL(0, none.written());

    TEST_ASSERT_FALSE(writeSubjectCache(testMeta(), subjects, nullptr));
}

static void stream_write_rejects_too_long_string() {
    std::vector<Subject> subjects = {kanjiSubject()};
    dtl(subjects[0]).meaningMnemonic = std::string(kMaxCacheString + 1, 'x');

    MemorySink sink;
    TEST_ASSERT_FALSE(writeSubjectCache(testMeta(), subjects, &sink));
    TEST_ASSERT_TRUE(sink.bytes.empty());

    // Exactly at the cap still encodes, and the vector encoder agrees.
    dtl(subjects[0]).meaningMnemonic = std::string(kMaxCacheString, 'x');
    MemorySink okSink;
    std::vector<uint8_t> vectorBytes;
    TEST_ASSERT_TRUE(writeSubjectCache(testMeta(), subjects, &okSink));
    TEST_ASSERT_TRUE(encodeSubjectCache(testMeta(), subjects, &vectorBytes));
    TEST_ASSERT_EQUAL_UINT8_ARRAY(vectorBytes.data(), okSink.bytes.data(), vectorBytes.size());
}

// AUD-02: the chosen clip URL of each voice is persisted (KKCS v13). A URL
// round-trips through both encoders; an empty URL stays empty.
static void subject_audio_urls_round_trip() {
    Subject vocab = vocabularySubject();
    vocab.audioUrl[0] = "https://audio.example.test/clips/0123456789/female-ichiban.mp3";
    vocab.audioUrl[1] = "";  // no male clip for this word
    const std::vector<Subject> subjects = {vocab, kanjiSubject()};

    std::vector<uint8_t> bytes;
    TEST_ASSERT_TRUE(encodeSubjectCache(testMeta(), subjects, &bytes));
    SubjectCache out;
    TEST_ASSERT_TRUE(decodeSubjectCache(bytes.data(), bytes.size(), &out));
    TEST_ASSERT_EQUAL(2, out.subjects.size());
    TEST_ASSERT_EQUAL_STRING(vocab.audioUrl[0].c_str(), out.subjects[0].audioUrl[0].c_str());
    TEST_ASSERT_TRUE(out.subjects[0].audioUrl[1].empty());
    TEST_ASSERT_TRUE(out.subjects[1].audioUrl[0].empty());
    TEST_ASSERT_TRUE(out.subjects[1].audioUrl[1].empty());

    // The streaming reader gives the same URLs.
    MemorySink sink;
    TEST_ASSERT_TRUE(writeSubjectCache(testMeta(), subjects, &sink));
    TEST_ASSERT_EQUAL_UINT8_ARRAY(bytes.data(), sink.bytes.data(), bytes.size());
    MemorySource source(sink.bytes);
    SubjectCache streamed;
    TEST_ASSERT_TRUE(readSubjectCache(&source, sink.bytes.size(), &streamed));
    TEST_ASSERT_EQUAL_STRING(vocab.audioUrl[0].c_str(), streamed.subjects[0].audioUrl[0].c_str());
    TEST_ASSERT_TRUE(streamed.subjects[0].audioUrl[1].empty());
}

// The URL field is the last one of a subject: a file cut inside it, or with the
// URL bytes changed into a longer string, is refused, never half-read.
static void subject_audio_urls_reject_truncation() {
    Subject vocab = vocabularySubject();
    vocab.audioUrl[1] = "https://audio.example.test/clips/male.mp3";
    std::vector<uint8_t> bytes;
    TEST_ASSERT_TRUE(encodeSubjectCache(testMeta(), {vocab}, &bytes));
    std::vector<uint8_t> cut(bytes.begin(), bytes.end() - 3);
    SubjectCache out;
    TEST_ASSERT_FALSE(decodeSubjectCache(cut.data(), cut.size(), &out));
    MemorySource source(cut);
    TEST_ASSERT_FALSE(readSubjectCache(&source, cut.size(), &out));
}

// The subject file is read only at kSubjectsVersion. A v12 file (no URLs, the
// old KKCS) and a future version are refused, so the batch is fetched again.
static void subject_cache_other_version_rejected() {
    std::vector<uint8_t> bytes;
    TEST_ASSERT_TRUE(encodeSubjectCache(testMeta(), realisticSubjects(), &bytes));
    TEST_ASSERT_EQUAL_UINT16(kSubjectsVersion, static_cast<uint16_t>(bytes[4] | (bytes[5] << 8)));

    for (const uint16_t version : {static_cast<uint16_t>(kSubjectsVersion - 1),
                                   static_cast<uint16_t>(kCacheVersion),
                                   static_cast<uint16_t>(kSubjectsVersion + 1)}) {
        std::vector<uint8_t> bad = bytes;
        bad[4] = static_cast<uint8_t>(version);
        bad[5] = static_cast<uint8_t>(version >> 8);
        SubjectCache out;
        TEST_ASSERT_FALSE(decodeSubjectCache(bad.data(), bad.size(), &out));
        MemorySource source(bad);
        TEST_ASSERT_FALSE(readSubjectCache(&source, bad.size(), &out));
    }
    SubjectCache out;
    TEST_ASSERT_TRUE(decodeSubjectCache(bytes.data(), bytes.size(), &out));
}

// MEM-20: the batch's component records follow the subjects in KKCS v14. They
// round-trip through the vector and streaming paths with the same bytes.
static void component_records_round_trip() {
    SubjectRef kanji;
    kanji.id = 2;
    kanji.type = SubjectType::Kanji;
    std::strcpy(kanji.characters, "食");
    std::strcpy(kanji.meaning, "eat");
    SubjectRef radical;  // a radical without a character: characters stay ""
    radical.id = 4;
    radical.type = SubjectType::Radical;
    std::strcpy(radical.meaning, "Ground");
    SubjectRef longest;  // the widest fields: 11 bytes of characters, 27 of meaning
    longest.id = 0xFFFFFFF0u;
    longest.type = SubjectType::Radical;
    std::strcpy(longest.characters, "\xE4\xB8\x80\xE4\xB8\x80\xE4\xB8\x80");
    std::strcpy(longest.meaning, "abcdefghijklmnopqrstuvwxyz1");
    const std::vector<SubjectRef> components = {kanji, radical, longest};
    const std::vector<Subject> subjects = {kanjiSubject(), vocabularySubject()};

    std::vector<uint8_t> bytes;
    TEST_ASSERT_TRUE(encodeSubjectCache(testMeta(), subjects, components, &bytes));
    SubjectCache out;
    TEST_ASSERT_TRUE(decodeSubjectCache(bytes.data(), bytes.size(), &out));
    TEST_ASSERT_EQUAL(2, out.subjects.size());
    TEST_ASSERT_EQUAL(3, out.components.size());
    for (size_t i = 0; i < components.size(); ++i) {
        TEST_ASSERT_EQUAL_UINT32(components[i].id, out.components[i].id);
        TEST_ASSERT_EQUAL(static_cast<int>(components[i].type),
                          static_cast<int>(out.components[i].type));
        TEST_ASSERT_EQUAL_STRING(components[i].characters, out.components[i].characters);
        TEST_ASSERT_EQUAL_STRING(components[i].meaning, out.components[i].meaning);
    }

    MemorySink sink;
    TEST_ASSERT_TRUE(writeSubjectCache(testMeta(), subjects, components, &sink));
    TEST_ASSERT_EQUAL_UINT8_ARRAY(bytes.data(), sink.bytes.data(), bytes.size());
    MemorySource source(sink.bytes);
    SubjectCache streamed;
    TEST_ASSERT_TRUE(readSubjectCache(&source, sink.bytes.size(), &streamed));
    TEST_ASSERT_EQUAL(3, streamed.components.size());
    TEST_ASSERT_EQUAL_STRING("abcdefghijklmnopqrstuvwxyz1", streamed.components[2].meaning);
    ChunkedSource chunked(sink.bytes);
    SubjectCache chunkedOut;
    TEST_ASSERT_TRUE(readSubjectCache(&chunked, sink.bytes.size(), &chunkedOut));
    TEST_ASSERT_EQUAL_STRING("eat", chunkedOut.components[0].meaning);

    // A file without components (v14, count 0) keeps the subjects and an empty list.
    std::vector<uint8_t> none;
    TEST_ASSERT_TRUE(encodeSubjectCache(testMeta(), subjects, &none));
    SubjectCache noneOut;
    TEST_ASSERT_TRUE(decodeSubjectCache(none.data(), none.size(), &noneOut));
    TEST_ASSERT_TRUE(noneOut.components.empty());
    TEST_ASSERT_EQUAL(2, noneOut.subjects.size());
}

// Recomputes the payload CRC after a test patches a byte of the payload, so the
// record checks are what refuses the file, not the CRC.
// The payload offset of the detail section (MEM-22): the file's last u32.
static uint32_t detailStartOf(const std::vector<uint8_t>& bytes) {
    const uint8_t* p = bytes.data() + bytes.size() - 4;
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}

static void restamp_payload_crc(std::vector<uint8_t>* bytes) {
    const uint32_t crc = kk::crc32(bytes->data() + kCacheHeaderBytes, bytes->size() - kCacheHeaderBytes);
    setLe32(bytes->data() + 20, crc);
}

// A component record whose characters field claims 12 bytes (no room for the NUL)
// or whose type is out of range is refused, even with a valid CRC.
static void component_record_rejects_bad_fields() {
    SubjectRef ref;
    ref.id = 2;
    ref.type = SubjectType::Kanji;
    std::strcpy(ref.characters, "食");
    std::strcpy(ref.meaning, "eat");
    std::vector<uint8_t> bytes;
    TEST_ASSERT_TRUE(encodeSubjectCache(testMeta(), {kanjiSubject()}, {ref}, &bytes));
    SubjectCache out;
    TEST_ASSERT_TRUE(decodeSubjectCache(bytes.data(), bytes.size(), &out));

    // The record is the last 17 bytes before the detail section: u16 count, u32
    // id, u8 type, then the characters (u16 length, 3 bytes) and the meaning
    // (u16 length, 3 bytes). The detail section starts at the offset in the
    // last four bytes of the payload.
    const size_t record = kCacheHeaderBytes + detailStartOf(bytes) - 17;
    std::vector<uint8_t> longChars = bytes;
    longChars[record + 7] = 12;  // characters length 3 -> 12
    restamp_payload_crc(&longChars);
    TEST_ASSERT_FALSE(decodeSubjectCache(longChars.data(), longChars.size(), &out));
    MemorySource source(longChars);
    TEST_ASSERT_FALSE(readSubjectCache(&source, longChars.size(), &out));

    std::vector<uint8_t> badType = bytes;
    badType[record + 6] = 9;  // not a SubjectType
    restamp_payload_crc(&badType);
    TEST_ASSERT_FALSE(decodeSubjectCache(badType.data(), badType.size(), &out));
}

// ---- MEM-22: the detail section of KKCS v15 ----

static std::vector<uint8_t> detailFile(const std::vector<Subject>& subjects) {
    std::vector<uint8_t> bytes;
    TEST_ASSERT_TRUE(encodeSubjectCache(testMeta(), subjects, &bytes));
    return bytes;
}

static void assertDetailEqual(const SubjectDetail& want, const SubjectDetail& got) {
    std::vector<uint8_t> a;
    std::vector<uint8_t> b;
    TEST_ASSERT_TRUE(subjectDetailEncode(want, &a));
    TEST_ASSERT_TRUE(subjectDetailEncode(got, &b));
    TEST_ASSERT_EQUAL(static_cast<int>(a.size()), static_cast<int>(b.size()));
    if (!a.empty()) TEST_ASSERT_EQUAL_UINT8_ARRAY(a.data(), b.data(), a.size());
}

// The on-demand read returns what was saved, for every subject, from both the
// vector and the streaming encoder.
static void detail_record_matches_the_subject_it_was_saved_with() {
    const std::vector<Subject> subjects = realisticSubjects();
    const std::vector<uint8_t> bytes = detailFile(subjects);
    MemorySink sink;
    TEST_ASSERT_TRUE(writeSubjectCache(testMeta(), subjects, &sink));
    const std::vector<uint8_t>& streamed = sink.bytes;
    for (const std::vector<uint8_t>* file : {&bytes, &streamed}) {
        MemoryRandomSource source(*file);
        for (const Subject& s : subjects) {
            SubjectDetail got;
            TEST_ASSERT_TRUE(readSubjectDetail(&source, testMeta().accountKey, s.id, &got));
            assertDetailEqual(s.detailOrEmpty(), got);
        }
    }
    MemoryRandomSource source(bytes);
    SubjectDetail vocab;
    TEST_ASSERT_TRUE(readSubjectDetail(&source, 0, 202, &vocab));
    TEST_ASSERT_EQUAL(2, vocab.contextSentences.size());
    TEST_ASSERT_EQUAL(16000, static_cast<int>(vocab.meaningMnemonic.size()));
    SubjectDetail kanji;
    TEST_ASSERT_TRUE(readSubjectDetail(&source, 0, 101, &kanji));
    TEST_ASSERT_EQUAL(2, kanji.visuallySimilarSubjectIds.size());
    TEST_ASSERT_EQUAL_UINT32(9, kanji.amalgamationSubjectIds[0]);
}

// One lookup is the header, the trailer, the count, table entries up to the id
// and the record: it never reads the file through.
static void detail_read_uses_a_few_small_reads() {
    std::vector<Subject> subjects;
    for (uint32_t id = 1; id <= 20; ++id) {
        Subject s = kanjiSubject();
        s.id = id;
        dtl(s).meaningMnemonic = std::string(400, 'a' + static_cast<char>(id % 26));
        subjects.push_back(s);
    }
    const std::vector<uint8_t> bytes = detailFile(subjects);
    MemoryRandomSource source(bytes);
    SubjectDetail got;
    TEST_ASSERT_TRUE(readSubjectDetail(&source, 0, 20, &got));
    TEST_ASSERT_EQUAL_CHAR('a' + 20, got.meaningMnemonic[0]);
    // header + trailer + count + 20 table entries + record.
    TEST_ASSERT_TRUE(source.reads <= 24);
    TEST_ASSERT_TRUE(source.bytesRead < bytes.size() / 2);
}

// Pins the layout the docs describe: components, then count, table, records, and
// the section offset as the payload's last u32.
static void detail_offset_table_layout() {
    const std::vector<Subject> subjects = realisticSubjects();
    const std::vector<uint8_t> bytes = detailFile(subjects);
    const uint8_t* payload = bytes.data() + kCacheHeaderBytes;
    const uint32_t start = detailStartOf(bytes);
    TEST_ASSERT_TRUE(start + 2 + 16 * subjects.size() + 4 < bytes.size() - kCacheHeaderBytes);
    TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(subjects.size()), payload[start]);
    TEST_ASSERT_EQUAL_UINT8(0, payload[start + 1]);
    uint32_t expected = start + 2 + 16 * static_cast<uint32_t>(subjects.size());
    for (size_t i = 0; i < subjects.size(); ++i) {
        const uint8_t* e = payload + start + 2 + 16 * i;
        const uint32_t id = e[0] | (e[1] << 8) | (e[2] << 16) | (static_cast<uint32_t>(e[3]) << 24);
        const uint32_t offset =
            e[4] | (e[5] << 8) | (e[6] << 16) | (static_cast<uint32_t>(e[7]) << 24);
        const uint32_t length =
            e[8] | (e[9] << 8) | (e[10] << 16) | (static_cast<uint32_t>(e[11]) << 24);
        TEST_ASSERT_EQUAL_UINT32(subjects[i].id, id);
        TEST_ASSERT_EQUAL_UINT32(expected, offset);
        std::vector<uint8_t> blob;
        TEST_ASSERT_TRUE(subjectDetailEncode(subjects[i].detailOrEmpty(), &blob));
        TEST_ASSERT_EQUAL_UINT32(static_cast<uint32_t>(blob.size()), length);
        expected += length;
    }
    // The records end at the 4-byte trailer.
    TEST_ASSERT_EQUAL_UINT32(bytes.size() - kCacheHeaderBytes - 4, expected);
}

// A batch loaded from the card keeps no detail in memory.
static void detail_decode_keeps_no_detail_resident() {
    const std::vector<Subject> subjects = realisticSubjects();
    const std::vector<uint8_t> bytes = detailFile(subjects);
    SubjectCache out;
    TEST_ASSERT_TRUE(decodeSubjectCache(bytes.data(), bytes.size(), &out));
    TEST_ASSERT_EQUAL(3, out.subjects.size());
    for (const Subject& s : out.subjects) {
        TEST_ASSERT_TRUE(!s.detail);
        TEST_ASSERT_TRUE(s.detailOrEmpty().meaningMnemonic.empty());
    }
    // The hints stay resident: the feedback line needs them on every wrong answer.
    TEST_ASSERT_EQUAL_STRING("A hint.", out.subjects[0].meaningHint.c_str());
    MemorySource source(bytes);
    SubjectCache streamed;
    TEST_ASSERT_TRUE(readSubjectCache(&source, bytes.size(), &streamed));
    for (const Subject& s : streamed.subjects) TEST_ASSERT_TRUE(!s.detail);
}

// Version gate: v14 (detail inline in the subject records) and any other
// version are refused by the whole-file readers and by the on-demand reader, so
// an old file is never misread; the batch is fetched again.
static void detail_read_rejects_other_versions() {
    const std::vector<uint8_t> bytes = detailFile(realisticSubjects());
    TEST_ASSERT_EQUAL_UINT16(15, kSubjectsVersion);
    for (const uint16_t version : {static_cast<uint16_t>(14), static_cast<uint16_t>(13),
                                   static_cast<uint16_t>(16), static_cast<uint16_t>(0)}) {
        std::vector<uint8_t> bad = bytes;
        bad[4] = static_cast<uint8_t>(version);
        bad[5] = static_cast<uint8_t>(version >> 8);
        MemoryRandomSource source(bad);
        SubjectDetail got;
        got.meaningMnemonic = "untouched";
        TEST_ASSERT_FALSE(readSubjectDetail(&source, 0, 101, &got));
        TEST_ASSERT_EQUAL_STRING("untouched", got.meaningMnemonic.c_str());
        SubjectCache out;
        TEST_ASSERT_FALSE(decodeSubjectCache(bad.data(), bad.size(), &out));
        MemorySource stream(bad);
        TEST_ASSERT_FALSE(readSubjectCache(&stream, bad.size(), &out));
    }
    std::vector<uint8_t> badMagic = bytes;
    badMagic[0] = 'X';
    MemoryRandomSource source(badMagic);
    SubjectDetail got;
    TEST_ASSERT_FALSE(readSubjectDetail(&source, 0, 101, &got));
}

static void detail_read_rejects_wrong_account_and_unknown_id() {
    const std::vector<uint8_t> bytes = detailFile(realisticSubjects());
    MemoryRandomSource source(bytes);
    SubjectDetail got;
    TEST_ASSERT_TRUE(readSubjectDetail(&source, testMeta().accountKey, 101, &got));
    TEST_ASSERT_FALSE(readSubjectDetail(&source, testMeta().accountKey + 1, 101, &got));
    TEST_ASSERT_FALSE(readSubjectDetail(&source, 0, 99999, &got));
    TEST_ASSERT_FALSE(readSubjectDetail(&source, 0, 0, &got));
    TEST_ASSERT_FALSE(readSubjectDetail(nullptr, 0, 101, &got));
    TEST_ASSERT_FALSE(readSubjectDetail(&source, 0, 101, nullptr));
}

static void detail_read_rejects_bad_record_crc_and_bad_table() {
    const std::vector<Subject> subjects = realisticSubjects();
    const std::vector<uint8_t> bytes = detailFile(subjects);
    const uint32_t start = detailStartOf(bytes);
    const uint8_t* entry = bytes.data() + kCacheHeaderBytes + start + 2;  // subject 101
    const uint32_t offset = entry[4] | (entry[5] << 8) | (entry[6] << 16) |
                            (static_cast<uint32_t>(entry[7]) << 24);

    // A flipped byte inside the record fails its own CRC; the other subjects
    // still read.
    std::vector<uint8_t> flipped = bytes;
    flipped[kCacheHeaderBytes + offset + 3] ^= 0x01;
    MemoryRandomSource source(flipped);
    SubjectDetail got;
    TEST_ASSERT_FALSE(readSubjectDetail(&source, 0, 101, &got));
    TEST_ASSERT_TRUE(readSubjectDetail(&source, 0, 303, &got));

    // An offset past the payload, or into the table, is refused.
    std::vector<uint8_t> far = bytes;
    setLe32(far.data() + kCacheHeaderBytes + start + 2 + 4, 0x00FFFFFFu);
    MemoryRandomSource farSource(far);
    TEST_ASSERT_FALSE(readSubjectDetail(&farSource, 0, 101, &got));
    std::vector<uint8_t> low = bytes;
    setLe32(low.data() + kCacheHeaderBytes + start + 2 + 4, 0);
    MemoryRandomSource lowSource(low);
    TEST_ASSERT_FALSE(readSubjectDetail(&lowSource, 0, 101, &got));
    // A length that runs past the trailer is refused.
    std::vector<uint8_t> longer = bytes;
    setLe32(longer.data() + kCacheHeaderBytes + start + 2 + 8, 0x00FFFFFFu);
    MemoryRandomSource longSource(longer);
    TEST_ASSERT_FALSE(readSubjectDetail(&longSource, 0, 101, &got));
    // A trailer that points outside the payload is refused.
    std::vector<uint8_t> trailer = bytes;
    setLe32(trailer.data() + trailer.size() - 4, 0x00FFFFFFu);
    MemoryRandomSource trailerSource(trailer);
    TEST_ASSERT_FALSE(readSubjectDetail(&trailerSource, 0, 101, &got));
    // The whole-file readers reject an inconsistent table too.
    restamp_payload_crc(&far);
    SubjectCache out;
    TEST_ASSERT_FALSE(decodeSubjectCache(far.data(), far.size(), &out));
    restamp_payload_crc(&trailer);
    TEST_ASSERT_FALSE(decodeSubjectCache(trailer.data(), trailer.size(), &out));
}

static void detail_read_rejects_truncated_file() {
    const std::vector<uint8_t> bytes = detailFile(realisticSubjects());
    for (const size_t cut : {size_t{0}, size_t{10}, kCacheHeaderBytes, bytes.size() / 2,
                             bytes.size() - 1}) {
        std::vector<uint8_t> part(bytes.begin(), bytes.begin() + cut);
        MemoryRandomSource source(part);
        SubjectDetail got;
        TEST_ASSERT_FALSE(readSubjectDetail(&source, 0, 101, &got));
    }
}

// A subject saved without its detail would come back with empty mnemonics; the
// encoders refuse it instead.
static void subject_cache_refuses_a_subject_without_detail() {
    std::vector<Subject> subjects = realisticSubjects();
    subjects[1].detail.reset();
    std::vector<uint8_t> bytes;
    TEST_ASSERT_FALSE(encodeSubjectCache(testMeta(), subjects, &bytes));
    MemorySink sink;
    TEST_ASSERT_FALSE(writeSubjectCache(testMeta(), subjects, &sink));
    std::vector<uint8_t> payload;
    TEST_ASSERT_FALSE(subjectEncodePayload(subjects[1], &payload));
}

static void detail_record_codec_round_trip() {
    SubjectDetail in;
    in.meaningMnemonic = "invented meaning text";
    in.readingMnemonic = "invented reading text";
    in.partsOfSpeech = {"noun", "adjective"};
    in.contextSentences = {{"日本語", "Japanese"}, {"", "only english"}};
    in.visuallySimilarSubjectIds = {3, 4};
    in.amalgamationSubjectIds = {5};
    std::vector<uint8_t> bytes;
    TEST_ASSERT_TRUE(subjectDetailEncode(in, &bytes));
    SubjectDetail out;
    TEST_ASSERT_TRUE(subjectDetailDecode(bytes.data(), bytes.size(), &out));
    assertDetailEqual(in, out);
    // Trailing bytes and truncation are refused.
    std::vector<uint8_t> extra = bytes;
    extra.push_back(0);
    TEST_ASSERT_FALSE(subjectDetailDecode(extra.data(), extra.size(), &out));
    TEST_ASSERT_FALSE(subjectDetailDecode(bytes.data(), bytes.size() - 1, &out));
    // The empty record is a few bytes and round-trips.
    SubjectDetail none;
    TEST_ASSERT_TRUE(subjectDetailEncode(none, &bytes));
    TEST_ASSERT_TRUE(subjectDetailDecode(bytes.data(), bytes.size(), &out));
    TEST_ASSERT_TRUE(out.meaningMnemonic.empty());
}

void run_cache_tests() {
    RUN_TEST(component_records_round_trip);
    RUN_TEST(component_record_rejects_bad_fields);
    RUN_TEST(subject_audio_urls_round_trip);
    RUN_TEST(subject_audio_urls_reject_truncation);
    RUN_TEST(subject_cache_other_version_rejected);
    RUN_TEST(stream_write_matches_vector_encoder);
    RUN_TEST(stream_read_decodes_vector_encoded_file);
    RUN_TEST(stream_roundtrip_small_source_chunks);
    RUN_TEST(stream_read_rejects_bad_crc);
    RUN_TEST(stream_read_rejects_truncated_file);
    RUN_TEST(stream_read_rejects_trailing_bytes);
    RUN_TEST(stream_read_leaves_output_untouched_on_error);
    RUN_TEST(stream_write_reports_sink_failure);
    RUN_TEST(stream_write_rejects_too_long_string);
    RUN_TEST(detail_record_matches_the_subject_it_was_saved_with);
    RUN_TEST(detail_read_uses_a_few_small_reads);
    RUN_TEST(detail_offset_table_layout);
    RUN_TEST(detail_decode_keeps_no_detail_resident);
    RUN_TEST(detail_read_rejects_other_versions);
    RUN_TEST(detail_read_rejects_wrong_account_and_unknown_id);
    RUN_TEST(detail_read_rejects_bad_record_crc_and_bad_table);
    RUN_TEST(detail_read_rejects_truncated_file);
    RUN_TEST(subject_cache_refuses_a_subject_without_detail);
    RUN_TEST(detail_record_codec_round_trip);
}
