// Applies one of the UI fonts. Only this part needs a display; the id
// mapping and metrics in UiFont.h are pure and native-tested.
#include "ui/UiFont.h"

#include "board/Board.h"

namespace kk::ui {

const lgfx::IFont* uiFont(UiFont font) {
    return font == UiFont::Title ? &lgfx::fonts::Font2 : latinGlcdFont();
}

void applyFont(lgfx::LovyanGFX& d, UiFont font, uint8_t scale) {
    d.setFont(uiFont(font));
    d.setTextSize(scale ? scale : 1);
}

}  // namespace kk::ui
