#pragma once
// Pure WaniKani domain types shared by the answer checker, the review queue
// and the native tests. No Arduino headers.
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace kk {

enum class SubjectType : uint8_t { Radical, Kanji, Vocabulary, KanaVocabulary };

enum class ReadingType : uint8_t { Unknown, Onyomi, Kunyomi, Nanori };

struct Meaning {
    std::string text;
    bool primary = false;
    bool accepted = true;
};

struct Reading {
    std::string text;  // as returned by WaniKani; may contain '.' okurigana
    bool primary = false;
    bool accepted = true;
    ReadingType type = ReadingType::Unknown;
};

struct ContextSentence {
    std::string ja;
    std::string en;
};

struct AudioClip {
    std::string url;
    std::string contentType;  // audio/mpeg or audio/ogg
    uint8_t voice = 0;        // 0 female, 1 male
    // metadata.pronunciation: the reading this clip speaks. A vocabulary word
    // with several readings has clips for each (近々: ちかぢか and きんきん).
    std::string pronunciation;
};

// Only MP3 clips are decoded on the device; the parsers keep just those.
inline bool audioClipIsMp3(const std::string& contentType) {
    return contentType.find("mpeg") != std::string::npos ||
           contentType.find("mp3") != std::string::npos;
}

// Clips kept per subject: every MP3 of a two-reading word in both voices, plus
// room for a third reading.
inline constexpr size_t kMaxSubjectAudioClips = 6;

// MEM-22: the fields only the detail card and the lesson card read. A review
// batch does not keep them resident: the subject cache on the card has them
// (KKCS v15 offset table) and the app loads them when a card opens. The hints
// stay in Subject because the feedback line shows them after a wrong answer.
struct SubjectDetail {
    std::string meaningMnemonic;  // stripped markup
    std::string readingMnemonic;
    std::vector<std::string> partsOfSpeech;         // vocabulary details
    std::vector<ContextSentence> contextSentences;  // vocabulary details
    std::vector<uint32_t> visuallySimilarSubjectIds;
    std::vector<uint32_t> amalgamationSubjectIds;

    static const SubjectDetail& empty() {
        static const SubjectDetail none;
        return none;
    }
};

struct Subject {
    uint32_t id = 0;
    SubjectType type = SubjectType::Kanji;
    uint8_t level = 0;
    uint16_t lessonPosition = 0;  // WaniKani subject lesson order within a level
    std::string characters;       // empty for a radical with no Unicode character
    std::vector<Meaning> meanings;
    std::vector<Reading> readings;
    std::vector<std::string> meaningSynonyms;  // study material synonyms
    std::vector<std::string> whitelist;        // auxiliary whitelist
    std::vector<std::string> blacklist;        // auxiliary blacklist
    std::vector<uint32_t> componentSubjectIds;  // lesson components
    std::string meaningHint;  // lessons and the feedback line (stripped markup)
    std::string readingHint;
    std::string meaningNote;  // study material note (whitespace collapsed)
    std::string readingNote;
    std::vector<AudioClip> audios;                  // pronunciation_audios; empty once audioUrl is chosen (MEM-13)
    // The MP3 URL chosen per voice (index = voice), primary reading first; ""
    // when the voice has no clip. Set when the subject is parsed and persisted
    // in the subject cache (KKCS v13), so a batch loaded from the card can queue
    // its clips again. Only the URL is kept: the voice is the index.
    std::string audioUrl[2];
    // MEM-22: the detail-only fields; null when they are not resident (a review
    // batch loaded from the card, or one stripped after its cache was saved).
    // Fetched, practice and lesson subjects carry it. Read with detailOrEmpty();
    // the app's subjectDetailFor() loads a missing one.
    std::shared_ptr<const SubjectDetail> detail;

    // Review statistics (GET /review_statistics); hasReviewStats is false for
    // lessons and for subjects without a statistics resource.
    uint32_t meaningCorrect = 0;
    uint32_t meaningIncorrect = 0;
    uint32_t readingCorrect = 0;
    uint32_t readingIncorrect = 0;
    uint16_t meaningMaxStreak = 0;
    uint16_t meaningCurrentStreak = 0;
    uint16_t readingMaxStreak = 0;
    uint16_t readingCurrentStreak = 0;
    uint8_t percentageCorrect = 0;
    bool hasReviewStats = false;

    const SubjectDetail& detailOrEmpty() const {
        return detail ? *detail : SubjectDetail::empty();
    }

    bool needsReading() const {
        return type == SubjectType::Kanji || type == SubjectType::Vocabulary;
    }

    uint32_t reviewCount() const {
        return meaningCorrect + meaningIncorrect + readingCorrect + readingIncorrect;
    }
};

enum class AssignmentState : uint8_t { Lesson, Review, Burned };

struct Assignment {
    uint32_t id = 0;
    uint32_t subjectId = 0;
    SubjectType type = SubjectType::Kanji;
    uint8_t level = 0;  // practice-pool copy only; not part of the cache format
    uint8_t srsStage = 0;
    uint16_t lessonPosition = 0;  // WaniKani lesson ordering
    uint32_t availableAt = 0;     // Unix seconds; 0 = null
    uint32_t startedAt = 0;       // Unix seconds; 0 = not started
    uint32_t dataUpdatedAt = 0;   // Unix seconds; the server's last change
    bool hidden = false;
    bool pendingReview = false;  // completed locally, waiting for the outbox
};

}  // namespace kk
