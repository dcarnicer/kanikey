#pragma once
// The 6x8 GLCD font the UI draws Latin text with. It is M5GFX's Font0 table
// (CP437 order) with one change: a code point is mapped through
// wk::glcdGlyphFor() before the base font draws it, so "ó" (U+00F3) draws the
// CP437 glyph at 0xA2 instead of the table index 0xF3. ASCII is unaffected.
//
// Use this instead of setTextFont(0)/setTextFont(1), or through
// kk::ui::applyFont(). Display-only: not part of the native build.
namespace lgfx {
inline namespace v1 {
struct IFont;
}
}  // namespace lgfx

namespace kk::ui {

// The shared instance (never null). The caller owns the transfer window, the
// text size and the colours, as with any setFont() call.
const lgfx::IFont* latinGlcdFont();

}  // namespace kk::ui
