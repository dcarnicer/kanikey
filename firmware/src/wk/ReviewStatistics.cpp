#include "wk/ReviewStatistics.h"

#include <utility>

#include "wk/JsonStream.h"

namespace kk {

namespace {
uint32_t u32Field(const JsonValue& data, const char* key) {
    const JsonValue* value = data.find(key);
    if (!value || !value->isNumber() || value->number < 0) return 0;
    return static_cast<uint32_t>(value->number);
}

uint16_t u16Field(const JsonValue& data, const char* key) {
    const uint32_t value = u32Field(data, key);
    return value > 0xFFFFu ? 0xFFFFu : static_cast<uint16_t>(value);
}
}  // namespace

std::vector<ReviewStatistic> parseReviewStatistics(const JsonValue& root) {
    std::vector<ReviewStatistic> out;
    const JsonValue* data = root.find("data");
    if (!data || !data->isArray()) return out;
    out.reserve(data->size());
    for (const JsonValue& item : data->array) {
        const JsonValue* d = item.find("data");
        if (!d || !d->isObject()) continue;
        ReviewStatistic stat;
        if (const JsonValue* id = item.find("id"); id && id->isNumber() && id->number >= 0)
            stat.id = static_cast<uint32_t>(id->number);
        stat.subjectId = u32Field(*d, "subject_id");
        stat.meaningCorrect = u32Field(*d, "meaning_correct");
        stat.meaningIncorrect = u32Field(*d, "meaning_incorrect");
        stat.readingCorrect = u32Field(*d, "reading_correct");
        stat.readingIncorrect = u32Field(*d, "reading_incorrect");
        stat.meaningMaxStreak = u16Field(*d, "meaning_max_streak");
        stat.meaningCurrentStreak = u16Field(*d, "meaning_current_streak");
        stat.readingMaxStreak = u16Field(*d, "reading_max_streak");
        stat.readingCurrentStreak = u16Field(*d, "reading_current_streak");
        const uint32_t percentage = u32Field(*d, "percentage_correct");
        stat.percentageCorrect = percentage > 100 ? 100 : static_cast<uint8_t>(percentage);
        if (const JsonValue* hidden = d->find("hidden"); hidden && hidden->type == JsonType::Bool)
            stat.hidden = hidden->boolean;
        if (stat.subjectId) out.push_back(stat);
    }
    return out;
}

namespace {
uint32_t streamU32(double value) {
    if (!(value >= 0)) return 0;
    if (value >= 4294967295.0) return 0xFFFFFFFFu;
    return static_cast<uint32_t>(value);
}

uint16_t streamU16(double value) {
    const uint32_t n = streamU32(value);
    return n > 0xFFFFu ? 0xFFFFu : static_cast<uint16_t>(n);
}

uint8_t streamPercent(double value) {
    const uint32_t n = streamU32(value);
    return n > 100 ? 100 : static_cast<uint8_t>(n);
}

// Container kinds the sink tracks by depth. Anything else is Other, and so is
// everything below it, so unknown fields never reach a record.
enum class Ctx : uint8_t { Other, Root, DataArr, Record, RecordData, Pages };
enum class Key : uint8_t {
    None,
    Data,
    Pages,
    NextUrl,
    Id,
    SubjectId,
    MeaningCorrect,
    MeaningIncorrect,
    ReadingCorrect,
    ReadingIncorrect,
    MeaningMaxStreak,
    MeaningCurrentStreak,
    ReadingMaxStreak,
    ReadingCurrentStreak,
    PercentageCorrect,
    Hidden,
};

class ReviewSink : public JsonSink {
public:
    ReviewSink(std::vector<ReviewStatistic>* out, ReviewStatisticsPage* page)
        : out_(out), page_(page) {}

    bool onObjectStart() override {
        Ctx kind = Ctx::Other;
        if (depth_ == 0) {
            kind = Ctx::Root;
        } else if (top() == Ctx::DataArr) {
            kind = Ctx::Record;
            current_ = ReviewStatistic{};
            hasData_ = false;
        } else if (top() == Ctx::Record && pending_ == Key::Data) {
            kind = Ctx::RecordData;
            hasData_ = true;
        } else if (top() == Ctx::Root && pending_ == Key::Pages) {
            kind = Ctx::Pages;
        }
        pending_ = Key::None;
        push(kind);
        return true;
    }

    bool onObjectEnd() override {
        if (top() == Ctx::Record) {
            // Counted and cursored whether or not the record is kept, like the
            // page size and the next page's id.
            ++page_->records;
            page_->lastId = current_.id;
            if (hasData_ && current_.subjectId) out_->push_back(current_);
        }
        pop();
        return true;
    }

    bool onArrayStart() override {
        Ctx kind = Ctx::Other;
        if (top() == Ctx::Root && pending_ == Key::Data) kind = Ctx::DataArr;
        pending_ = Key::None;
        push(kind);
        return true;
    }

    bool onArrayEnd() override {
        pop();
        return true;
    }

    bool onKey(std::string_view key) override {
        pending_ = Key::None;
        if (top() == Ctx::Root) {
            if (key == "data")
                pending_ = Key::Data;
            else if (key == "pages")
                pending_ = Key::Pages;
        } else if (top() == Ctx::Record) {
            if (key == "id")
                pending_ = Key::Id;
            else if (key == "data")
                pending_ = Key::Data;
        } else if (top() == Ctx::Pages) {
            if (key == "next_url") pending_ = Key::NextUrl;
        } else if (top() == Ctx::RecordData) {
            pending_ = dataKey(key);
        }
        return true;
    }

    bool onString(std::string_view) override {
        if (top() == Ctx::Pages && pending_ == Key::NextUrl) {
            page_->nextUrlSeen = true;
            page_->hasNextUrl = true;
        }
        pending_ = Key::None;
        return true;
    }

    bool onNumber(double value) override {
        if (top() == Ctx::Record && pending_ == Key::Id) {
            current_.id = streamU32(value);
        } else if (top() == Ctx::RecordData) {
            switch (pending_) {
                case Key::SubjectId: current_.subjectId = streamU32(value); break;
                case Key::MeaningCorrect: current_.meaningCorrect = streamU32(value); break;
                case Key::MeaningIncorrect: current_.meaningIncorrect = streamU32(value); break;
                case Key::ReadingCorrect: current_.readingCorrect = streamU32(value); break;
                case Key::ReadingIncorrect: current_.readingIncorrect = streamU32(value); break;
                case Key::MeaningMaxStreak: current_.meaningMaxStreak = streamU16(value); break;
                case Key::MeaningCurrentStreak:
                    current_.meaningCurrentStreak = streamU16(value);
                    break;
                case Key::ReadingMaxStreak: current_.readingMaxStreak = streamU16(value); break;
                case Key::ReadingCurrentStreak:
                    current_.readingCurrentStreak = streamU16(value);
                    break;
                case Key::PercentageCorrect:
                    current_.percentageCorrect = streamPercent(value);
                    break;
                default: break;
            }
        }
        pending_ = Key::None;
        return true;
    }

    bool onBool(bool value) override {
        if (top() == Ctx::RecordData && pending_ == Key::Hidden) current_.hidden = value;
        pending_ = Key::None;
        return true;
    }

    bool onNull() override {
        if (top() == Ctx::Pages && pending_ == Key::NextUrl) {
            page_->nextUrlSeen = true;
            page_->hasNextUrl = false;
        }
        pending_ = Key::None;
        return true;
    }

private:
    // Depth 1 is the root. Deeper containers are not tracked: they are Other.
    static constexpr int kTracked = 8;

    Ctx top() const { return depth_ >= 1 && depth_ <= kTracked ? ctx_[depth_] : Ctx::Other; }
    void push(Ctx kind) {
        ++depth_;
        if (depth_ <= kTracked) ctx_[depth_] = kind;
    }
    void pop() {
        if (depth_ > 0) --depth_;
    }

    static Key dataKey(std::string_view key) {
        if (key == "subject_id") return Key::SubjectId;
        if (key == "meaning_correct") return Key::MeaningCorrect;
        if (key == "meaning_incorrect") return Key::MeaningIncorrect;
        if (key == "reading_correct") return Key::ReadingCorrect;
        if (key == "reading_incorrect") return Key::ReadingIncorrect;
        if (key == "meaning_max_streak") return Key::MeaningMaxStreak;
        if (key == "meaning_current_streak") return Key::MeaningCurrentStreak;
        if (key == "reading_max_streak") return Key::ReadingMaxStreak;
        if (key == "reading_current_streak") return Key::ReadingCurrentStreak;
        if (key == "percentage_correct") return Key::PercentageCorrect;
        if (key == "hidden") return Key::Hidden;
        return Key::None;
    }

    std::vector<ReviewStatistic>* out_;
    ReviewStatisticsPage* page_;
    ReviewStatistic current_;
    bool hasData_ = false;
    Key pending_ = Key::None;
    int depth_ = 0;
    Ctx ctx_[kTracked + 1] = {};
};
}  // namespace

bool parseReviewStatisticsStream(std::string_view body, std::vector<ReviewStatistic>* out,
                                 ReviewStatisticsPage* page) {
    if (!out || !page) return false;
    out->clear();
    *page = ReviewStatisticsPage{};
    ReviewSink sink(out, page);
    JsonStreamParser parser(&sink);
    page->complete = parser.parse(body);
    return page->complete;
}

bool reviewStatisticsContinues(const ReviewStatisticsPage& page) {
    if (page.lastId == 0) return false;
    if (!page.complete) return true;
    if (page.nextUrlSeen) return page.hasNextUrl;
    return page.records >= kReviewStatisticsPageSize;
}

size_t applyReviewStatistics(const std::vector<ReviewStatistic>& statistics,
                             std::vector<Subject>* subjects) {
    if (!subjects) return 0;
    size_t applied = 0;
    for (const ReviewStatistic& stat : statistics) {
        if (stat.hidden) continue;
        for (Subject& subject : *subjects) {
            if (subject.id != stat.subjectId) continue;
            subject.meaningCorrect = stat.meaningCorrect;
            subject.meaningIncorrect = stat.meaningIncorrect;
            subject.readingCorrect = stat.readingCorrect;
            subject.readingIncorrect = stat.readingIncorrect;
            subject.meaningMaxStreak = stat.meaningMaxStreak;
            subject.meaningCurrentStreak = stat.meaningCurrentStreak;
            subject.readingMaxStreak = stat.readingMaxStreak;
            subject.readingCurrentStreak = stat.readingCurrentStreak;
            subject.percentageCorrect = stat.percentageCorrect;
            subject.hasReviewStats = true;
            ++applied;
            break;
        }
    }
    return applied;
}

}  // namespace kk
