#pragma once
// Setup portal line budget (FIX-30). Pure constants so a host test can prove
// the rows of both portal modes stay inside the 135 px panel without overlap.
// Heights: GLCD font 0/1 = 8 px, font 2 = 16 px. The header (title + "setup"
// subtitle) ends at y=30.
namespace kk::ui::setuplayout {

constexpr int kPanelH = 135;
constexpr int kHeaderEnd = 30;
constexpr int kSmall = 8;
constexpr int kMedium = 16;

struct Row {
    int y;
    int h;
};

// Access point mode.
constexpr Row kApJoin{38, kSmall};
constexpr Row kApSsid{52, kMedium};
constexpr Row kApPassLabel{74, kSmall};
constexpr Row kApPass{86, kSmall};
constexpr Row kApOpenLabel{100, kSmall};
constexpr Row kApUrl{110, kSmall};
constexpr Row kApHint{125, kSmall};

// Station mode (a Wi-Fi network is already saved). The hint sits on the shared
// hint bar row (y=125), so the rows above must end at or before 125.
constexpr Row kStConnected{32, kSmall};
constexpr Row kStSsid{42, kMedium};
constexpr Row kStOpenLabel{60, kSmall};
constexpr Row kStUrl{69, kSmall};
constexpr Row kStCode{80, kMedium};
constexpr Row kStToken{99, kSmall};
constexpr Row kStMessage{108, kSmall};
constexpr Row kStRad{117, kSmall};
constexpr Row kStHint{125, kSmall};

constexpr int kApCount = 7;
constexpr int kStCount = 9;
constexpr Row kApRows[kApCount] = {kApJoin, kApSsid, kApPassLabel, kApPass,
                                   kApOpenLabel, kApUrl, kApHint};
constexpr Row kStRows[kStCount] = {kStConnected, kStSsid, kStOpenLabel, kStUrl, kStCode,
                                   kStToken, kStMessage, kStRad, kStHint};

}  // namespace kk::ui::setuplayout
