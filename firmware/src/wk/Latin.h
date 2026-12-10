#pragma once
// Latin-1 accent folding for answer matching and the CP437 glyph mapping for
// the 6x8 GLCD font. Pure: no Arduino, no display headers, native-tested
// (test_latin.cpp).
#include <cstddef>
#include <cstdint>

namespace kk {

// Folds one code point to lowercase ASCII. Handles the Latin-1 Supplement
// letters U+00C0..U+00FF (the signs × and ÷ are not letters and return 0) and
// U+0152/U+0153. Writes 1 or 2 bytes to `out` and returns that count; returns 0
// for every other code point (ASCII included) and leaves `out` untouched.
//
//   á ñ ü ç -> a n u c     ß -> ss     æ œ -> ae oe     ø -> o
//   ý ÿ -> y   ð -> d      þ -> th     × ÷ -> nothing
//
// WaniKani sends precomposed letters; a combining accent (a + U+0301) is not
// combined here.
size_t latinFoldLower(uint32_t cp, char out[2]);

// The code to pass to lgfx::GLCDfont's drawChar so that CP437 glyphs come out
// for Latin text. ASCII is unchanged. Latin-1 letters and signs that CP437 has
// map to their CP437 index (é -> 0x82, ó -> 0xA2, ß -> 0xE1, ° -> 0xF8, ...);
// Latin-1 letters with no CP437 glyph fall back to the plain ASCII letter in
// the same case (Á -> A, ø -> o, Þ -> T). The typographic quotes and dashes
// U+2018/2019 -> ', U+201C/201D -> ", U+2013/2014 -> - and U+2026 -> '.'.
//
// LovyanGFX's GLCDfont::drawChar adds 1 to a code >= 176 unless style->cp437
// is set (the "classic" Adafruit shift; LGFX leaves cp437 false by default), so
// this returns one less for a CP437 index in that range: ß (0xE1) is passed as
// 0xE0 and the base draws glyph 0xE1. The accented letters (0x80-0xA5) are below
// 176 and pass unchanged: ó is 0xA2. Other code points are returned unchanged
// (the base draws its blank box).
uint16_t glcdGlyphFor(uint32_t cp);

}  // namespace kk
