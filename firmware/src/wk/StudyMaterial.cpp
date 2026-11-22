#include "wk/StudyMaterial.h"

#include <algorithm>
#include <utility>

#include "wk/JsonStream.h"
#include "wk/Text.h"

namespace kk {

namespace {
std::string noteField(const JsonValue& data, const char* key) {
    const JsonValue* value = data.find(key);
    if (!value || !value->isString()) return std::string();
    return collapseSpaces(trim(value->string));
}
}  // namespace

std::vector<StudyMaterial> parseStudyMaterials(const JsonValue& root) {
    std::vector<StudyMaterial> out;
    const JsonValue* data = root.find("data");
    if (!data || !data->isArray()) return out;
    out.reserve(data->size());
    for (const JsonValue& item : data->array) {
        const JsonValue* d = item.find("data");
        if (!d || !d->isObject()) continue;
        StudyMaterial m;
        if (const JsonValue* sid = d->find("subject_id"); sid && sid->isNumber())
            m.subjectId = static_cast<uint32_t>(sid->number);
        if (const JsonValue* hidden = d->find("hidden"); hidden && hidden->type == JsonType::Bool)
            m.hidden = hidden->boolean;
        m.meaningNote = noteField(*d, "meaning_note");
        m.readingNote = noteField(*d, "reading_note");
        if (const JsonValue* synonyms = d->find("meaning_synonyms");
            synonyms && synonyms->isArray()) {
            for (const JsonValue& synonym : synonyms->array)
                if (synonym.isString() && !synonym.string.empty())
                    m.meaningSynonyms.push_back(synonym.string);
        }
        if (m.subjectId) out.push_back(std::move(m));
    }
    return out;
}

namespace {
// Container kinds the sink tracks by depth. Anything else is Other, and so is
// everything below it, so unknown fields never reach the record.
enum class Ctx : uint8_t { Other, Root, DataArr, Record, RecordData, Synonyms };
enum class Key : uint8_t {
    None,
    Data,
    SubjectId,
    Hidden,
    MeaningNote,
    ReadingNote,
    MeaningSynonyms,
};

class StudySink : public JsonSink {
public:
    explicit StudySink(std::vector<StudyMaterial>* out) : out_(out) {}

    bool onObjectStart() override {
        Ctx kind = Ctx::Other;
        if (depth_ == 0) {
            kind = Ctx::Root;
        } else if (top() == Ctx::DataArr) {
            kind = Ctx::Record;
            current_ = StudyMaterial{};
            hasData_ = false;
        } else if (top() == Ctx::Record && pending_ == Key::Data) {
            kind = Ctx::RecordData;
            hasData_ = true;
        }
        pending_ = Key::None;
        push(kind);
        return true;
    }

    bool onObjectEnd() override {
        if (top() == Ctx::Record && hasData_ && current_.subjectId)
            out_->push_back(std::move(current_));
        pop();
        return true;
    }

    bool onArrayStart() override {
        Ctx kind = Ctx::Other;
        if (top() == Ctx::Root && pending_ == Key::Data) {
            kind = Ctx::DataArr;
        } else if (top() == Ctx::RecordData && pending_ == Key::MeaningSynonyms) {
            kind = Ctx::Synonyms;
        }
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
        if (top() == Ctx::Root || top() == Ctx::Record) {
            if (key == "data") pending_ = Key::Data;
        } else if (top() == Ctx::RecordData) {
            if (key == "subject_id")
                pending_ = Key::SubjectId;
            else if (key == "hidden")
                pending_ = Key::Hidden;
            else if (key == "meaning_note")
                pending_ = Key::MeaningNote;
            else if (key == "reading_note")
                pending_ = Key::ReadingNote;
            else if (key == "meaning_synonyms")
                pending_ = Key::MeaningSynonyms;
        }
        return true;
    }

    bool onString(std::string_view value) override {
        if (top() == Ctx::RecordData) {
            if (pending_ == Key::MeaningNote)
                current_.meaningNote = collapseSpaces(trim(value));
            else if (pending_ == Key::ReadingNote)
                current_.readingNote = collapseSpaces(trim(value));
        } else if (top() == Ctx::Synonyms && !value.empty()) {
            current_.meaningSynonyms.emplace_back(value);
        }
        pending_ = Key::None;
        return true;
    }

    bool onNumber(double value) override {
        if (top() == Ctx::RecordData && pending_ == Key::SubjectId)
            current_.subjectId = value < 0 ? 0 : static_cast<uint32_t>(value);
        pending_ = Key::None;
        return true;
    }

    bool onBool(bool value) override {
        if (top() == Ctx::RecordData && pending_ == Key::Hidden) current_.hidden = value;
        pending_ = Key::None;
        return true;
    }

    bool onNull() override {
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

    std::vector<StudyMaterial>* out_;
    StudyMaterial current_;
    bool hasData_ = false;
    Key pending_ = Key::None;
    int depth_ = 0;
    Ctx ctx_[kTracked + 1] = {};
};
}  // namespace

bool parseStudyMaterialsStream(std::string_view body, std::vector<StudyMaterial>* out) {
    if (!out) return false;
    out->clear();
    StudySink sink(out);
    JsonStreamParser parser(&sink);
    if (!parser.parse(body)) {
        out->clear();
        return false;
    }
    return true;
}

size_t applyStudyMaterials(std::vector<StudyMaterial>& materials,
                           std::vector<Subject>* subjects) {
    if (!subjects) return 0;
    size_t applied = 0;
    for (StudyMaterial& material : materials) {
        if (material.hidden) continue;
        for (Subject& subject : *subjects) {
            if (subject.id != material.subjectId) continue;
            // MEM-17: moved, not copied. The material is used once (the break).
            if (!material.meaningNote.empty())
                subject.meaningNote = std::move(material.meaningNote);
            if (!material.readingNote.empty())
                subject.readingNote = std::move(material.readingNote);
            for (std::string& synonym : material.meaningSynonyms) {
                if (std::find(subject.meaningSynonyms.begin(), subject.meaningSynonyms.end(),
                              synonym) == subject.meaningSynonyms.end())
                    subject.meaningSynonyms.push_back(std::move(synonym));
            }
            material.meaningSynonyms.clear();
            ++applied;
            break;
        }
    }
    return applied;
}

}  // namespace kk
