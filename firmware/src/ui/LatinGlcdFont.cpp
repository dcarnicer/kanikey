// The CP437-aware GLCD font. See LatinGlcdFont.h.
#include "ui/LatinGlcdFont.h"

#include <M5GFX.h>

#include "wk/Latin.h"

namespace kk::ui {
namespace {

class LatinGlcd : public lgfx::GLCDfont {
public:
    // Font0's glyph table, metrics and baseline.
    explicit LatinGlcd(const lgfx::GLCDfont& base)
        : lgfx::GLCDfont(base.chartbl, base.widthtbl, base.width, base.height, base.baseline) {
    }

    // The base game: map the code point to its CP437 index first. The glyph is
    // still 6 px, so textWidth() counts a two-byte "ó" as one cell.
    bool updateFontMetric(lgfx::FontMetrics* metrics, uint16_t uniCode) const override {
        return lgfx::GLCDfont::updateFontMetric(metrics, kk::glcdGlyphFor(uniCode));
    }

    size_t drawChar(lgfx::LGFXBase* gfx, int32_t x, int32_t y, uint16_t c,
                    const lgfx::TextStyle* style, lgfx::FontMetrics* metrics,
                    int32_t& filled_x) const override {
        return lgfx::GLCDfont::drawChar(gfx, x, y, kk::glcdGlyphFor(c), style, metrics,
                                        filled_x);
    }
};

// Font0 is constant-initialised by the library, so reading its fields during
// our static initialisation is safe.
const LatinGlcd kLatinGlcd(lgfx::fonts::Font0);

}  // namespace

const lgfx::IFont* latinGlcdFont() { return &kLatinGlcd; }

}  // namespace kk::ui
