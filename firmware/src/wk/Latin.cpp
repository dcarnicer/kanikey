// Latin-1 accent folding and the CP437 glyph map. See Latin.h.
#include "wk/Latin.h"

namespace kk {
namespace {

size_t one(char c, char out[2]) {
    out[0] = c;
    return 1;
}

size_t two(char a, char b, char out[2]) {
    out[0] = a;
    out[1] = b;
    return 2;
}

// The base GLCD font adds 1 to codes >= 176 unless cp437 is on (it is off), so
// pass a CP437 index from 176 up one lower. 176 is 0xB0.
constexpr uint16_t cp437(uint16_t code) {
    return code >= 176 ? static_cast<uint16_t>(code - 1) : code;
}

}  // namespace

size_t latinFoldLower(uint32_t cp, char out[2]) {
    switch (cp) {
        // Latin-1 letters, a/à/á/â/ã/ä/å.
        case 0x00C0:  // À
        case 0x00C1:  // Á
        case 0x00C2:  // Â
        case 0x00C3:  // Ã
        case 0x00C4:  // Ä
        case 0x00C5:  // Å
        case 0x00E0:  // à
        case 0x00E1:  // á
        case 0x00E2:  // â
        case 0x00E3:  // ã
        case 0x00E4:  // ä
        case 0x00E5:  // å
            return one('a', out);
        case 0x00C6:  // Æ
        case 0x00E6:  // æ
            return two('a', 'e', out);
        case 0x00C7:  // Ç
        case 0x00E7:  // ç
            return one('c', out);
        case 0x00C8:  // È
        case 0x00C9:  // É
        case 0x00CA:  // Ê
        case 0x00CB:  // Ë
        case 0x00E8:  // è
        case 0x00E9:  // é
        case 0x00EA:  // ê
        case 0x00EB:  // ë
            return one('e', out);
        case 0x00CC:  // Ì
        case 0x00CD:  // Í
        case 0x00CE:  // Î
        case 0x00CF:  // Ï
        case 0x00EC:  // ì
        case 0x00ED:  // í
        case 0x00EE:  // î
        case 0x00EF:  // ï
            return one('i', out);
        case 0x00D0:  // Ð
        case 0x00F0:  // ð
            return one('d', out);
        case 0x00D1:  // Ñ
        case 0x00F1:  // ñ
            return one('n', out);
        case 0x00D2:  // Ò
        case 0x00D3:  // Ó
        case 0x00D4:  // Ô
        case 0x00D5:  // Õ
        case 0x00D6:  // Ö
        case 0x00D8:  // Ø
        case 0x00F2:  // ò
        case 0x00F3:  // ó
        case 0x00F4:  // ô
        case 0x00F5:  // õ
        case 0x00F6:  // ö
        case 0x00F8:  // ø
            return one('o', out);
        case 0x0152:  // Œ
        case 0x0153:  // œ
            return two('o', 'e', out);
        case 0x00DF:  // ß
            return two('s', 's', out);
        case 0x00DE:  // Þ
        case 0x00FE:  // þ
            return two('t', 'h', out);
        case 0x00D9:  // Ù
        case 0x00DA:  // Ú
        case 0x00DB:  // Û
        case 0x00DC:  // Ü
        case 0x00F9:  // ù
        case 0x00FA:  // ú
        case 0x00FB:  // û
        case 0x00FC:  // ü
            return one('u', out);
        case 0x00DD:  // Ý
        case 0x00FD:  // ý
        case 0x00FF:  // ÿ
            return one('y', out);
        default:
            return 0;
    }
}

uint16_t glcdGlyphFor(uint32_t cp) {
    switch (cp) {
        // Letters and signs CP437 has, at their CP437 index.
        case 0x00C7: return cp437(0x80);  // Ç
        case 0x00FC: return cp437(0x81);  // ü
        case 0x00E9: return cp437(0x82);  // é
        case 0x00E2: return cp437(0x83);  // â
        case 0x00E4: return cp437(0x84);  // ä
        case 0x00E0: return cp437(0x85);  // à
        case 0x00E5: return cp437(0x86);  // å
        case 0x00E7: return cp437(0x87);  // ç
        case 0x00EA: return cp437(0x88);  // ê
        case 0x00EB: return cp437(0x89);  // ë
        case 0x00E8: return cp437(0x8A);  // è
        case 0x00EF: return cp437(0x8B);  // ï
        case 0x00EE: return cp437(0x8C);  // î
        case 0x00EC: return cp437(0x8D);  // ì
        case 0x00C4: return cp437(0x8E);  // Ä
        case 0x00C5: return cp437(0x8F);  // Å
        case 0x00C9: return cp437(0x90);  // É
        case 0x00E6: return cp437(0x91);  // æ
        case 0x00C6: return cp437(0x92);  // Æ
        case 0x00F4: return cp437(0x93);  // ô
        case 0x00F6: return cp437(0x94);  // ö
        case 0x00F2: return cp437(0x95);  // ò
        case 0x00FB: return cp437(0x96);  // û
        case 0x00F9: return cp437(0x97);  // ù
        case 0x00FF: return cp437(0x98);  // ÿ
        case 0x00D6: return cp437(0x99);  // Ö
        case 0x00DC: return cp437(0x9A);  // Ü
        case 0x00A2: return cp437(0x9B);  // ¢
        case 0x00A3: return cp437(0x9C);  // £
        case 0x00A5: return cp437(0x9D);  // ¥
        case 0x00E1: return cp437(0xA0);  // á
        case 0x00ED: return cp437(0xA1);  // í
        case 0x00F3: return cp437(0xA2);  // ó
        case 0x00FA: return cp437(0xA3);  // ú
        case 0x00F1: return cp437(0xA4);  // ñ
        case 0x00D1: return cp437(0xA5);  // Ñ
        case 0x00AA: return cp437(0xA6);  // ª
        case 0x00BA: return cp437(0xA7);  // º
        case 0x00BF: return cp437(0xA8);  // ¿
        case 0x00AC: return cp437(0xAA);  // ¬
        case 0x00BD: return cp437(0xAB);  // ½
        case 0x00BC: return cp437(0xAC);  // ¼
        case 0x00A1: return cp437(0xAD);  // ¡
        case 0x00AB: return cp437(0xAE);  // «
        case 0x00BB: return cp437(0xAF);  // »
        case 0x00DF: return cp437(0xE1);  // ß
        case 0x00B5: return cp437(0xE6);  // µ
        case 0x00B1: return cp437(0xF1);  // ±
        case 0x00F7: return cp437(0xF6);  // ÷
        case 0x00B0: return cp437(0xF8);  // °
        case 0x00B7: return cp437(0xFA);  // ·
        case 0x00B2: return cp437(0xFD);  // ²

        // Latin-1 letters CP437 has no glyph for: the plain ASCII letter, same
        // case. Thorn collapses to the first letter of its fold.
        case 0x00C0: return 'A';  // À
        case 0x00C1: return 'A';  // Á
        case 0x00C2: return 'A';  // Â
        case 0x00C3: return 'A';  // Ã
        case 0x00C8: return 'E';  // È
        case 0x00CA: return 'E';  // Ê
        case 0x00CB: return 'E';  // Ë
        case 0x00CC: return 'I';  // Ì
        case 0x00CD: return 'I';  // Í
        case 0x00CE: return 'I';  // Î
        case 0x00CF: return 'I';  // Ï
        case 0x00D0: return 'D';  // Ð
        case 0x00D2: return 'O';  // Ò
        case 0x00D3: return 'O';  // Ó
        case 0x00D4: return 'O';  // Ô
        case 0x00D5: return 'O';  // Õ
        case 0x00D7: return 'x';  // ×
        case 0x00D8: return 'O';  // Ø
        case 0x00D9: return 'U';  // Ù
        case 0x00DA: return 'U';  // Ú
        case 0x00DB: return 'U';  // Û
        case 0x00DD: return 'Y';  // Ý
        case 0x00DE: return 'T';  // Þ
        case 0x00E3: return 'a';  // ã
        case 0x00F0: return 'd';  // ð
        case 0x00F5: return 'o';  // õ
        case 0x00F8: return 'o';  // ø
        case 0x00FD: return 'y';  // ý
        case 0x00FE: return 't';  // þ

        // Typographic punctuation fits one cell as its ASCII form.
        case 0x2018:  // ‘
        case 0x2019:  // ’
            return '\'';
        case 0x201C:  // “
        case 0x201D:  // ”
            return '"';
        case 0x2013:  // –
        case 0x2014:  // —
            return '-';
        case 0x2026:  // …
            return '.';

        default:
            // ASCII and everything else is unchanged; the base draws its blank
            // box for a code the table does not cover. The return type narrows a
            // code point above 0xFFFF, as the base's uint16_t parameter does.
            return static_cast<uint16_t>(cp);
    }
}

}  // namespace kk
