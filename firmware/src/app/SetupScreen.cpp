// Setup portal screen drawing. Pure view code: no app globals, no present(),
// no startWrite()/endWrite() (the caller owns the transfer window).
#include "app/SetupScreen.h"

#include <cstdio>

#include "ui/Icons.h"
#include "ui/Text.h"
#include "ui/SetupLayout.h"
#include "ui/UiFont.h"

namespace kk::app {
namespace {

void drawLine(lgfx::LovyanGFX& d, std::string text, int y, uint16_t fg,
              uint8_t font = 1) {
    d.setFont(ui::uiFont(static_cast<ui::UiFont>(font)));
    d.setTextSize(1);
    d.setTextColor(fg, ui::kBg);
    ui::trimBackToWidth(d, text, 228);
    d.drawString(text.c_str(), 8, y);
}

}  // namespace

void drawSetupScreen(lgfx::LovyanGFX& d, const SetupView& view) {
    d.fillScreen(ui::kBg);
    d.setTextDatum(lgfx::top_left);
    d.setTextWrap(false);

    ui::applyFont(d, ui::UiFont::Title);
    d.setTextColor(ui::kBrand, ui::kBg);
    d.drawString("KaniKey", 6, 2);
    d.setFont(ui::latinGlcdFont());
    d.setTextColor(ui::kDim, ui::kBg);
    d.drawString(view.apMode ? "setup" : "setup · Wi-Fi", 7, 22);

    char right[16];
    if (view.batteryPercent >= 0)
        snprintf(right, sizeof right, "%d%%", view.batteryPercent);
    else
        snprintf(right, sizeof right, "USB");
    d.setFont(ui::latinGlcdFont());
    d.setTextColor(view.batteryPercent >= 0 && view.batteryPercent < 20 ? ui::kWarn
                                                                       : ui::kDim,
                   ui::kBg);
    d.setTextDatum(lgfx::top_right);
    d.drawString(right, 233, 5);
    d.setTextDatum(lgfx::top_left);

    namespace L = ui::setuplayout;
    if (view.apMode) {
        drawLine(d, "Join this Wi-Fi", L::kApJoin.y, ui::kDim);
        ui::drawIcon(d, ui::kIconWifi, 8 + d.textWidth("Join this Wi-Fi") + 5, L::kApJoin.y - 2,
                     ui::kDim);
        drawLine(d, view.ssid, L::kApSsid.y, ui::kText, 2);
        drawLine(d, "Password", L::kApPassLabel.y, ui::kDim);
        drawLine(d, view.apPassword, L::kApPass.y, ui::kText);
        drawLine(d, "Open", L::kApOpenLabel.y, ui::kDim);
        drawLine(d, view.url, L::kApUrl.y, ui::kAccentHi);
        drawLine(d, "Esc: cancel", L::kApHint.y, ui::kFaint, 0);
    } else {
        drawLine(d, "Connected", L::kStConnected.y, ui::kOk);
        ui::drawIcon(d, ui::kIconWifi, 8 + d.textWidth("Connected") + 5, L::kStConnected.y - 2,
                     ui::kOk);
        drawLine(d, view.ssid, L::kStSsid.y, ui::kText, 2);
        drawLine(d, "Open on this network", L::kStOpenLabel.y, ui::kDim);
        drawLine(d, view.url, L::kStUrl.y, ui::kAccentHi);
        // The station page asks for this code. It is shown here and nowhere
        // else: a page that carried it could be read by any LAN host.
        if (!view.sessionCode.empty())
            drawLine(d, "Page code " + view.sessionCode, L::kStCode.y, ui::kText, 2);
        if (view.tokenValidated)
            drawLine(d,
                     "Token OK: " + view.tokenUser + " L" + std::to_string(view.tokenLevel),
                     L::kStToken.y, ui::kOk);
        else if (view.tokenConfigured)
            drawLine(d, "Token stored: validate on the page", L::kStToken.y, ui::kDim);
        else
            drawLine(d, "Token needed: enter it on the page", L::kStToken.y, ui::kWarn);
        drawLine(d, view.message.size() ? view.message
                                        : "Font: " + view.fontPackStatus,
                 L::kStMessage.y, ui::kFaint, 0);
        drawLine(d, "Rad: " + view.radicalPackStatus, L::kStRad.y, ui::kFaint, 0);
        drawLine(d, "Enter code on page  Esc: cancel", L::kStHint.y, ui::kFaint, 0);
    }
}

}  // namespace kk::app
