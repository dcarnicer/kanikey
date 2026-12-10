// Latin accent folding for meaning answers and the CP437 glyph map for the
// 6x8 GLCD font (spec/UI-latin-accents).
#include <unity.h>

#include <cstdint>
#include <string>

#include "wk/AnswerChecker.h"
#include "wk/Latin.h"
#include "wk/Text.h"

using namespace kk;

namespace {

std::string fold(uint32_t cp) {
    char out[2] = {0, 0};
    const size_t count = latinFoldLower(cp, out);
    return std::string(out, count);
}

// A synonym the owner keeps on WaniKani: "razón" (Spanish for reason).
Subject accentedSynonymSubject() {
    Subject s;
    s.id = 7;
    s.type = SubjectType::Vocabulary;
    s.level = 3;
    s.characters = "食";
    s.meanings = {{"reason", true, true}};
    s.meaningSynonyms = {"razón"};
    s.readings = {{"しょく", true, true, ReadingType::Onyomi}};
    return s;
}

Subject accentedMeaningSubject() {
    Subject s;
    s.id = 8;
    s.type = SubjectType::Vocabulary;
    s.level = 2;
    s.characters = "食";
    s.meanings = {{"Café", true, true}};
    s.readings = {{"しょく", true, true, ReadingType::Onyomi}};
    return s;
}

}  // namespace

// ---------------------------------------------------------------- folding
static void test_latin_fold_letters() {
    struct Case {
        uint32_t cp;
        const char* ascii;
    };
    static const Case kCases[] = {
        {0x00E1, "a"},  // á
        {0x00E0, "a"},  // à
        {0x00C4, "a"},  // Ä
        {0x00E7, "c"},  // ç
        {0x00C9, "e"},  // É
        {0x00F1, "n"},  // ñ
        {0x00D1, "n"},  // Ñ
        {0x00F3, "o"},  // ó
        {0x00D8, "o"},  // Ø
        {0x00FC, "u"},  // ü
        {0x00F0, "d"},  // ð
        {0x00FD, "y"},  // ý
        {0x00FF, "y"},  // ÿ
    };
    for (const Case& c : kCases) TEST_ASSERT_EQUAL_STRING(c.ascii, fold(c.cp).c_str());
}

static void test_latin_fold_two_letter_expansions() {
    TEST_ASSERT_EQUAL_STRING("ss", fold(0x00DF).c_str());  // ß
    TEST_ASSERT_EQUAL_STRING("ae", fold(0x00E6).c_str());  // æ
    TEST_ASSERT_EQUAL_STRING("ae", fold(0x00C6).c_str());  // Æ
    TEST_ASSERT_EQUAL_STRING("oe", fold(0x0153).c_str());  // œ
    TEST_ASSERT_EQUAL_STRING("oe", fold(0x0152).c_str());  // Œ
    TEST_ASSERT_EQUAL_STRING("th", fold(0x00FE).c_str());  // þ
    TEST_ASSERT_EQUAL_STRING("th", fold(0x00DE).c_str());  // Þ
}

// Every Latin-1 Supplement letter folds to one or two lowercase ASCII letters;
// only the two signs in the block do not.
static void test_latin_fold_covers_every_latin1_letter() {
    for (uint32_t cp = 0x00C0; cp <= 0x00FF; ++cp) {
        if (cp == 0x00D7 || cp == 0x00F7) continue;
        char out[2] = {0, 0};
        const size_t count = latinFoldLower(cp, out);
        TEST_ASSERT_GREATER_THAN_UINT32(0, static_cast<uint32_t>(count));
        TEST_ASSERT_LESS_OR_EQUAL_UINT32(2, static_cast<uint32_t>(count));
        for (size_t i = 0; i < count; ++i)
            TEST_ASSERT_TRUE(out[i] >= 'a' && out[i] <= 'z');
    }
}

static void test_latin_fold_leaves_non_latin() {
    char out[2] = {'?', '?'};
    TEST_ASSERT_EQUAL_UINT32(0, static_cast<uint32_t>(latinFoldLower('A', out)));
    TEST_ASSERT_EQUAL_UINT32(0, static_cast<uint32_t>(latinFoldLower('z', out)));
    TEST_ASSERT_EQUAL_UINT32(0, static_cast<uint32_t>(latinFoldLower('0', out)));
    TEST_ASSERT_EQUAL_UINT32(0, static_cast<uint32_t>(latinFoldLower(0x00D7, out)));  // ×
    TEST_ASSERT_EQUAL_UINT32(0, static_cast<uint32_t>(latinFoldLower(0x00F7, out)));  // ÷
    TEST_ASSERT_EQUAL_UINT32(0, static_cast<uint32_t>(latinFoldLower(0x0131, out)));  // ı
    TEST_ASSERT_EQUAL_UINT32(0, static_cast<uint32_t>(latinFoldLower(0x3042, out)));  // あ
}

// ---------------------------------------------------------------- normalise
static void test_normalize_meaning_folds_accents() {
    TEST_ASSERT_EQUAL_STRING("razon", normalizeMeaning("Razón").c_str());
    TEST_ASSERT_EQUAL_STRING("razon", normalizeMeaning("RAZÓN").c_str());
    TEST_ASSERT_EQUAL_STRING("cafe", normalizeMeaning("Café").c_str());
    TEST_ASSERT_EQUAL_STRING("creme brulee", normalizeMeaning("Crème brûlée").c_str());
    TEST_ASSERT_EQUAL_STRING("strasse", normalizeMeaning("Straße").c_str());
    TEST_ASSERT_EQUAL_STRING("oeuvre", normalizeMeaning("Œuvre").c_str());
    TEST_ASSERT_EQUAL_STRING("smorgasbord", normalizeMeaning("Smörgåsbord").c_str());
    TEST_ASSERT_EQUAL_STRING("angstrom", normalizeMeaning("Ångström").c_str());
    // Spanish and typographic punctuation is dropped like its ASCII forms.
    TEST_ASSERT_EQUAL_STRING("por que", normalizeMeaning("¿Por qué?").c_str());
    TEST_ASSERT_EQUAL_STRING("hola", normalizeMeaning("¡Hola!").c_str());
    TEST_ASSERT_EQUAL_STRING("ones own", normalizeMeaning("One\u2019s Own").c_str());
    TEST_ASSERT_EQUAL_STRING("cita", normalizeMeaning("\u00ABcita\u00BB").c_str());
}

static void test_normalize_meaning_keeps_ascii_rules() {
    TEST_ASSERT_EQUAL_STRING("well known really",
                             normalizeMeaning("  Well-known, (really)! ").c_str());
    TEST_ASSERT_EQUAL_STRING("a b", normalizeMeaning("a--b").c_str());
    TEST_ASSERT_EQUAL_STRING("eatfood", normalizeMeaning("eat/food").c_str());
    TEST_ASSERT_EQUAL_STRING("", normalizeMeaning(" ( ) ").c_str());
    // Non-Latin code points are copied unchanged.
    TEST_ASSERT_EQUAL_STRING("食", normalizeMeaning("食").c_str());
    TEST_ASSERT_EQUAL_STRING("しょく", normalizeMeaning("しょく").c_str());
}

// ---------------------------------------------------------------- GLCD map
static void test_glcd_ascii_is_unchanged() {
    for (uint32_t cp = 0x20; cp <= 0x7E; ++cp)
        TEST_ASSERT_EQUAL_HEX16(static_cast<uint16_t>(cp), glcdGlyphFor(cp));
    TEST_ASSERT_EQUAL_HEX16(0x0A, glcdGlyphFor('\n'));
}

// The second column is the code the base font must receive: a CP437 index below
// 176 as is, one from 176 up minus one (the base's classic +1 shift).
static void test_glcd_cp437_glyphs() {
    struct Case {
        uint32_t cp;
        uint16_t glyph;
    };
    static const Case kCases[] = {
        {0x00C7, 0x80},  // Ç
        {0x00FC, 0x81},  // ü
        {0x00E9, 0x82},  // é
        {0x00E2, 0x83},  // â
        {0x00E4, 0x84},  // ä
        {0x00E0, 0x85},  // à
        {0x00E5, 0x86},  // å
        {0x00E7, 0x87},  // ç
        {0x00EA, 0x88},  // ê
        {0x00EB, 0x89},  // ë
        {0x00E8, 0x8A},  // è
        {0x00EF, 0x8B},  // ï
        {0x00EE, 0x8C},  // î
        {0x00EC, 0x8D},  // ì
        {0x00C4, 0x8E},  // Ä
        {0x00C5, 0x8F},  // Å
        {0x00C9, 0x90},  // É
        {0x00E6, 0x91},  // æ
        {0x00C6, 0x92},  // Æ
        {0x00F4, 0x93},  // ô
        {0x00F6, 0x94},  // ö
        {0x00F2, 0x95},  // ò
        {0x00FB, 0x96},  // û
        {0x00F9, 0x97},  // ù
        {0x00FF, 0x98},  // ÿ
        {0x00D6, 0x99},  // Ö
        {0x00DC, 0x9A},  // Ü
        {0x00A2, 0x9B},  // ¢
        {0x00A3, 0x9C},  // £
        {0x00A5, 0x9D},  // ¥
        {0x00E1, 0xA0},  // á
        {0x00ED, 0xA1},  // í
        {0x00F3, 0xA2},  // ó
        {0x00FA, 0xA3},  // ú
        {0x00F1, 0xA4},  // ñ
        {0x00D1, 0xA5},  // Ñ
        {0x00AA, 0xA6},  // ª
        {0x00BA, 0xA7},  // º
        {0x00BF, 0xA8},  // ¿
        {0x00AC, 0xAA},  // ¬
        {0x00BD, 0xAB},  // ½
        {0x00BC, 0xAC},  // ¼
        {0x00A1, 0xAD},  // ¡
        {0x00AB, 0xAE},  // «
        {0x00BB, 0xAF},  // »
        {0x00DF, 0xE0},  // ß -> 0xE1 - 1
        {0x00B5, 0xE5},  // µ -> 0xE6 - 1
        {0x00B1, 0xF0},  // ± -> 0xF1 - 1
        {0x00F7, 0xF5},  // ÷ -> 0xF6 - 1
        {0x00B0, 0xF7},  // ° -> 0xF8 - 1
        {0x00B7, 0xF9},  // · -> 0xFA - 1
        {0x00B2, 0xFC},  // ² -> 0xFD - 1
    };
    for (const Case& c : kCases) TEST_ASSERT_EQUAL_HEX16(c.glyph, glcdGlyphFor(c.cp));
}

static void test_glcd_fallback_letters() {
    struct Case {
        uint32_t cp;
        uint16_t glyph;
    };
    static const Case kCases[] = {
        {0x00C0, 'A'}, {0x00C1, 'A'}, {0x00C2, 'A'}, {0x00C3, 'A'},  // À Á Â Ã
        {0x00C8, 'E'}, {0x00CA, 'E'}, {0x00CB, 'E'},                 // È Ê Ë
        {0x00CC, 'I'}, {0x00CD, 'I'}, {0x00CE, 'I'}, {0x00CF, 'I'},  // Ì Í Î Ï
        {0x00D0, 'D'},                                               // Ð
        {0x00D2, 'O'}, {0x00D3, 'O'}, {0x00D4, 'O'}, {0x00D5, 'O'},  // Ò Ó Ô Õ
        {0x00D7, 'x'},                                               // ×
        {0x00D8, 'O'},                                               // Ø
        {0x00D9, 'U'}, {0x00DA, 'U'}, {0x00DB, 'U'},                 // Ù Ú Û
        {0x00DD, 'Y'},                                               // Ý
        {0x00DE, 'T'},                                               // Þ
        {0x00E3, 'a'}, {0x00F0, 'd'}, {0x00F5, 'o'}, {0x00F8, 'o'},  // ã ð õ ø
        {0x00FD, 'y'}, {0x00FE, 't'},                                // ý þ
    };
    for (const Case& c : kCases) TEST_ASSERT_EQUAL_HEX16(c.glyph, glcdGlyphFor(c.cp));
}

static void test_glcd_typographic_punctuation() {
    TEST_ASSERT_EQUAL_HEX16('\'', glcdGlyphFor(0x2018));  // ‘
    TEST_ASSERT_EQUAL_HEX16('\'', glcdGlyphFor(0x2019));  // ’
    TEST_ASSERT_EQUAL_HEX16('"', glcdGlyphFor(0x201C));   // “
    TEST_ASSERT_EQUAL_HEX16('"', glcdGlyphFor(0x201D));   // ”
    TEST_ASSERT_EQUAL_HEX16('-', glcdGlyphFor(0x2013));   // –
    TEST_ASSERT_EQUAL_HEX16('-', glcdGlyphFor(0x2014));   // —
    TEST_ASSERT_EQUAL_HEX16('.', glcdGlyphFor(0x2026));   // …
}

static void test_glcd_passes_through_other_code_points() {
    TEST_ASSERT_EQUAL_HEX16(0x0100, glcdGlyphFor(0x0100));  // Ā
    TEST_ASSERT_EQUAL_HEX16(0x20AC, glcdGlyphFor(0x20AC));  // €
    TEST_ASSERT_EQUAL_HEX16(0x3042, glcdGlyphFor(0x3042));  // あ
}

// ---------------------------------------------------------------- answers
static void test_answer_synonym_accepts_folded_latin() {
    const Subject s = accentedSynonymSubject();
    TEST_ASSERT_EQUAL(AnswerStatus::Correct,
                      checkAnswer(s, AnswerKind::Meaning, "razón").status);
    TEST_ASSERT_EQUAL(AnswerStatus::Correct,
                      checkAnswer(s, AnswerKind::Meaning, "razon").status);
    TEST_ASSERT_EQUAL(AnswerStatus::Correct,
                      checkAnswer(s, AnswerKind::Meaning, "Razon").status);
    TEST_ASSERT_EQUAL(AnswerStatus::Correct,
                      checkAnswer(s, AnswerKind::Meaning, "RAZÓN").status);
    // The ASCII meaning still works, and an unrelated answer still fails.
    TEST_ASSERT_EQUAL(AnswerStatus::Correct,
                      checkAnswer(s, AnswerKind::Meaning, "reason").status);
    TEST_ASSERT_EQUAL(AnswerStatus::Incorrect,
                      checkAnswer(s, AnswerKind::Meaning, "razonar").status);
}

static void test_answer_meaning_with_accent_accepts_plain_ascii() {
    const Subject s = accentedMeaningSubject();
    TEST_ASSERT_EQUAL(AnswerStatus::Correct, checkAnswer(s, AnswerKind::Meaning, "cafe").status);
    TEST_ASSERT_EQUAL(AnswerStatus::Correct, checkAnswer(s, AnswerKind::Meaning, "CAFE").status);
    TEST_ASSERT_EQUAL(AnswerStatus::Correct, checkAnswer(s, AnswerKind::Meaning, "Café").status);
}

static void test_close_match_uses_folded_strings() {
    const Subject s = accentedSynonymSubject();
    const AnswerCheck strict = checkAnswer(s, AnswerKind::Meaning, "razo");
    TEST_ASSERT_EQUAL(AnswerStatus::Warning, strict.status);
    TEST_ASSERT_TRUE(strict.close);
    const AnswerCheck lenient = checkAnswer(s, AnswerKind::Meaning, "razo", false);
    TEST_ASSERT_EQUAL(AnswerStatus::Correct, lenient.status);
    // The suggestion is the answer as WaniKani wrote it, not the folded form.
    TEST_ASSERT_TRUE(lenient.message.find("razón") != std::string::npos);
}

static void test_blacklist_matches_folded_text() {
    Subject s = accentedMeaningSubject();
    s.blacklist = {"café"};
    TEST_ASSERT_EQUAL(AnswerStatus::Incorrect,
                      checkAnswer(s, AnswerKind::Meaning, "cafe").status);
}

void run_latin_tests() {
    RUN_TEST(test_latin_fold_letters);
    RUN_TEST(test_latin_fold_two_letter_expansions);
    RUN_TEST(test_latin_fold_covers_every_latin1_letter);
    RUN_TEST(test_latin_fold_leaves_non_latin);
    RUN_TEST(test_normalize_meaning_folds_accents);
    RUN_TEST(test_normalize_meaning_keeps_ascii_rules);
    RUN_TEST(test_glcd_ascii_is_unchanged);
    RUN_TEST(test_glcd_cp437_glyphs);
    RUN_TEST(test_glcd_fallback_letters);
    RUN_TEST(test_glcd_typographic_punctuation);
    RUN_TEST(test_glcd_passes_through_other_code_points);
    RUN_TEST(test_answer_synonym_accepts_folded_latin);
    RUN_TEST(test_answer_meaning_with_accent_accepts_plain_ascii);
    RUN_TEST(test_close_match_uses_folded_strings);
    RUN_TEST(test_blacklist_matches_folded_text);
}
