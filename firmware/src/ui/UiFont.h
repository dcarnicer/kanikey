#pragma once
// The fonts the UI uses, with their real pixel metrics. This is a primitive:
// screens keep their own layout and replace each setTextFont()/setTextSize()
// pair with applyFont() only when they migrate.
//
// There are no built-in 10/14/20 px fonts: the Latin UI sizes that exist are
// the 6x8 GLCD font and the 16 px bitmap font below, plus the 26 px Font4
// outside this primitive. Small and Base are both the CP437-aware 6x8 GLCD font
// (ui/LatinGlcdFont.h) built from M5GFX's Font0 table, so Latin-1 accents draw
// as glyphs; Title is Font2, the 16 px proportional bitmap font.
#include <cstdint>

#include "ui/LatinGlcdFont.h"

namespace lgfx {
inline namespace v1 {
class LovyanGFX;
}
}  // namespace lgfx

namespace kk::ui {

// Values are the legacy setTextFont() ids, kept so the enum still names the
// same three sizes. uiFont() returns the object setFont() takes.
enum class UiFont : uint8_t {
    Small = 0,  // 6x8 GLCD, hints and dense labels
    Base = 1,   // 6x8 GLCD, body text and labels
    Title = 2,  // Font2: 16 px, screen titles
};

// The LovyanGFX font id that used to be passed to setTextFont(). Display code
// goes through uiFont() now; this stays as the size numbering.
constexpr int fontId(UiFont font) { return static_cast<int>(font); }

// Unscaled line height: 8 px for Small/Base, 16 px for Title.
constexpr int fontHeight(UiFont font) { return font == UiFont::Title ? 16 : 8; }

// Unscaled advance of one glyph for a monospaced font, else 0 (Title is
// proportional; measure a string with d.textWidth()). Mirrors M5GFX's own
// fontWidth(), which is 6 for the GLCD font and 0 for Font2.
constexpr int fontWidth(UiFont font) { return font == UiFont::Title ? 0 : 6; }

constexpr bool fontIsMonospace(UiFont font) { return fontWidth(font) != 0; }

// Line pitch in pixels for applyFont(d, font, scale). A scale of 0 is treated
// as 1, as in applyFont().
constexpr int fontLineHeight(UiFont font, uint8_t scale = 1) {
    return fontHeight(font) * (scale ? scale : 1);
}

// The font object setFont() takes: the CP437-aware GLCD font for Small and
// Base, M5GFX's Font2 for Title. Never null.
const lgfx::IFont* uiFont(UiFont font);

// Sets the font and resets the text size in one call, so a screen cannot
// inherit a stale size from the last draw. The caller still owns the transfer
// window, the color and the text datum.
void applyFont(lgfx::LovyanGFX& d, UiFont font, uint8_t scale = 1);

}  // namespace kk::ui
