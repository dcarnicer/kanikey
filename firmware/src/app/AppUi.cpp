// Shared UI primitives: canvas, frame target, log, loading/notice frames.
#include <Arduino.h>
#include <SD.h>
#include <SPI.h>
#include <WiFi.h>
#include <esp_heap_caps.h>
#include <esp_system.h>
#include <time.h>

#include <algorithm>
#include <cstring>

#include "app/AboutScreen.h"
#include "app/App.h"
#include "app/AppState.h"
#include "app/AppUi.h"
#include "app/BootScreen.h"
#include "app/CacheController.h"
#include "app/DebugScreens.h"
#include "app/DevConsole.h"
#include "app/FirmwareScreen.h"
#include "app/HomeScreen.h"
#include "app/LessonController.h"
#include "app/LessonScreens.h"
#include "app/LoadingScreen.h"
#include "app/ModalScreens.h"
#include "app/OutboxController.h"
#include "app/OutboxScreen.h"
#include "app/PowerController.h"
#include "app/ReviewController.h"
#include "app/ReviewScreens.h"
#include "app/SettingsController.h"
#include "platform/AudioCache.h"
#include "app/SettingsScreen.h"
#include "app/SetupController.h"
#include "app/SetupScreen.h"
#include "app/StatsController.h"
#include "app/StatsScreen.h"
#include "app/StudyController.h"
#include "app/StudyScreens.h"
#include "app/SyncController.h"
#include "app/SyncScreen.h"
#include "board/Board.h"
#include "Version.h"
#include "platform/AudioCache.h"
#include "platform/CacheStore.h"
#include "platform/CriticalStore.h"
#include "platform/DeviceSettings.h"
#include "platform/DevToken.h"
#include "platform/DevWifi.h"
#include "platform/GlyphPack.h"
#include "platform/JournalStore.h"
#include "platform/OutboxStore.h"
#include "platform/Ota.h"
#include "platform/PracticeStore.h"
#include "platform/SetupPortal.h"
#include "platform/SubjectCatalog.h"
#include "platform/WkClient.h"
#include "platform/WkLessons.h"
#include "platform/WkLevelProgress.h"
#include "platform/WkProbe.h"
#include "platform/WkReview.h"
#include "platform/WkReviewStatistics.h"
#include "platform/WkSrsCounts.h"
#include "wk/AnswerChecker.h"
#include "wk/EpdRefreshPolicy.h"
#include "wk/IdSample.h"
#include "wk/LessonOrder.h"
#include "wk/LessonQuiz.h"
#include "wk/Outbox.h"
#include "wk/ReviewQueue.h"
#include "wk/ReviewResponse.h"
#include "wk/RomajiIme.h"
#include "wk/SessionStats.h"
#include "wk/Stats.h"
#include "wk/SubjectText.h"
#include "wk/Time.h"
#include "ui/Theme.h"
#include "ui/UiFont.h"

namespace kk::app {
namespace {

using tgc::Key;
using tgc::KeyEvent;
using namespace kk::ui;

// Set only when requestBefore() actually dropped the canvas. A session keeps it
// released across requests; the single requestAfter() at wkSessionEnd() then
// brings it back even if the caller cleared gFreeCanvasForRequest meanwhile.
bool gCanvasReleasedForRequest = false;

#if defined(TGC_BOARD_PAPERDIY)
// PD-02: the PaperDIY canvas is the logical 240x135 UI, in PSRAM. A 960x540
// sprite would be 518 KB of internal RAM, which the TLS heap cannot spare, so
// the panel size is never used for the canvas; present() zooms it 4x instead.
constexpr int kEpdLogicalW = 240;
constexpr int kEpdLogicalH = 135;
constexpr float kEpdZoom = 4.0f;

kk::epd::Presenter gEpd;
kk::epd::Config gEpdCfg;
// The EPD mode the panel is in now. begin() sets epd_quality for the first frame.
kk::epd::Mode gEpdPanelMode = kk::epd::Mode::Quality;

lgfx::epd_mode_t epdModeOf(kk::epd::Mode m) {
    return m == kk::epd::Mode::Quality ? lgfx::epd_quality : lgfx::epd_text;
}

const char* epdModeName(kk::epd::Mode m) {
    return m == kk::epd::Mode::Quality ? "quality" : "text";
}

// Push the canvas, 4x, to the panel. A mode change waits for the panel first.
// The push only queues the update (Panel_EPD runs the refresh in the
// background), so the first frame also waits for the refresh to log its time.
void epdPush(const kk::epd::Decision& d, uint32_t now) {
    auto* disp = state().display.gDisp;
    if (d.mode != gEpdPanelMode) {
        disp->waitDisplay();
        disp->setEpdMode(epdModeOf(d.mode));
        Serial.printf("[disp] epd mode %s\n", epdModeName(d.mode));
        gEpdPanelMode = d.mode;
    }
    const bool first = !gEpd.presentedOnce;
    const uint32_t t0 = micros();
    state().display.gCanvas->pushRotateZoom(disp, 0.0f, 0.0f, 0.0f, kEpdZoom, kEpdZoom);
    const uint32_t pushUs = micros() - t0;
    kk::epd::recordPresent(&gEpd, d, now);
    if (first) {
        // Bring-up number: boot to the first pixels, and the time the panel
        // takes to finish that refresh (the push itself only queues it).
        const uint32_t w0 = millis();
        disp->waitDisplay();
        Serial.printf("[disp] first frame: started at %lu ms, push %lu us, refresh %lu ms, mode %s\n",
                      static_cast<unsigned long>(now), static_cast<unsigned long>(pushUs),
                      static_cast<unsigned long>(millis() - w0), epdModeName(d.mode));
    } else {
        Serial.printf("[disp] present %s%s, push %lu us, partials %lu\n", epdModeName(d.mode),
                      d.full ? " (full)" : "", static_cast<unsigned long>(pushUs),
                      static_cast<unsigned long>(gEpd.partials));
    }
}
#endif

}  // namespace

lgfx::LovyanGFX& target() {
    if (state().display.gCanvas) return *state().display.gCanvas;
    return *state().display.gDisp;
}

#if defined(TGC_BOARD_PAPERDIY)
void presentNow() {
    if (!state().display.gCanvas || !state().display.gDisp) return;
    // Never push over a refresh still running; the push then starts a new one.
    if (state().display.gDisp->displayBusy()) state().display.gDisp->waitDisplay();
    const kk::epd::Decision d = kk::epd::decide(gEpd, millis(), false, gEpdCfg, /*force=*/true);
    epdPush(d, millis());
}

void presentFullNow() {
    if (!state().display.gCanvas || !state().display.gDisp) return;
    if (state().display.gDisp->displayBusy()) state().display.gDisp->waitDisplay();
    kk::epd::Decision d;
    d.action = kk::epd::Action::Present;
    d.mode = kk::epd::Mode::Quality;
    d.full = true;
    epdPush(d, millis());
}

void presentTick(uint32_t now) {
    if (!state().display.gCanvas || !state().display.gDisp) return;
    const kk::epd::Decision d =
        kk::epd::decide(gEpd, now, state().display.gDisp->displayBusy(), gEpdCfg);
    if (d.action == kk::epd::Action::Present) epdPush(d, now);
}

void present() {
    if (!state().display.gCanvas || !state().display.gDisp) return;
    // The first frame goes out at once; later changes wait for presentTick().
    if (!gEpd.presentedOnce) {
        presentNow();
        return;
    }
    kk::epd::markDirty(&gEpd, millis());
}
#else
void present() {
    if (state().display.gCanvas && state().display.gDisp) state().display.gCanvas->pushSprite(0, 0);
}
#endif

bool ensureCanvas() {
    if (state().display.gCanvas || !state().display.gDisp) return state().display.gCanvas != nullptr;
    for (int attempt = 0; attempt < 4; ++attempt) {
        state().display.gCanvas = new lgfx::LGFX_Sprite(state().display.gDisp);
#if defined(TGC_BOARD_PAPERDIY)
        // 16-level grayscale straight into PSRAM: 240x135 = 32,400 B.
        state().display.gCanvas->setColorDepth(lgfx::grayscale_8bit);
        state().display.gCanvas->setPsram(true);
        const bool made = state().display.gCanvas->createSprite(kEpdLogicalW, kEpdLogicalH);
#else
        state().display.gCanvas->setColorDepth(lgfx::rgb332_1Byte);
        const bool made = state().display.gCanvas->createSprite(state().display.gDisp->width(), state().display.gDisp->height());
#endif
        if (made) {
#if defined(TGC_BOARD_PAPERDIY)
            // pushRotateZoom() places the sprite's pivot at (dst_x, dst_y), and
            // createSprite() leaves the pivot at the centre; a top-left pivot
            // makes the 4x push at (0, 0) cover the whole 960x540 panel.
            state().display.gCanvas->setPivot(0, 0);
            Serial.printf("[disp] canvas %dx%d grayscale_8bit in PSRAM: %u B; PSRAM free %u B; "
                          "internal free %u B, largest %u B\n",
                          kEpdLogicalW, kEpdLogicalH,
                          static_cast<unsigned>(state().display.gCanvas->bufferLength()),
                          static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM)),
                          static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
                          static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL |
                                                                                 MALLOC_CAP_8BIT)));
#endif
            return true;
        }
        Serial.printf("[kk] canvas attempt %d failed, heap %u largest %u, dma largest %u\n",
                      attempt + 1,
                      static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
                      static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL |
                                                                             MALLOC_CAP_8BIT)),
                      static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_DMA)));
        delete state().display.gCanvas;
        state().display.gCanvas = nullptr;
        if (attempt < 3) delay(120);
    }
    Serial.println("[kk] drawing directly");
    return false;
}

void releaseCanvas() {
    if (!state().display.gCanvas) return;
    delete state().display.gCanvas;
    state().display.gCanvas = nullptr;
}

#if !defined(TGC_BOARD_PAPERDIY)
// Largest free block that holds both 16.7 KB TLS record buffers and the
// handshake's smaller allocations without touching the canvas.
constexpr size_t kTlsComfortLargest = 40u * 1024u;
#endif

void requestBefore() {
#if defined(TGC_BOARD_PAPERDIY)
    // The PSRAM canvas stays where it is: TLS needs internal RAM only. A frame
    // still waiting for the panel goes out now, because the request blocks the
    // loop and the screen should show what was drawn before it.
    if (gEpd.pending) presentNow();
#else
    if (!state().display.gCanvas) return;  // already drawing directly
    if (!state().ui.gFreeCanvasForRequest) {
        // The Arduino mbedTLS build has 16 KB records both ways, so a handshake
        // needs two ~16.7 KB buffers plus a few KB. A background sync on Home
        // failed with -32512 at 98 KB free / 30.7 KB largest (2026-11-20). When
        // no block is that big, the canvas's 32 KB gives one of the buffers.
        const size_t largest =
            heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
        if (largest >= kTlsComfortLargest) return;
        Serial.printf("[kk] canvas released for TLS (largest %u)\n",
                      static_cast<unsigned>(largest));
    }
    releaseCanvas();
    gCanvasReleasedForRequest = true;
#endif
}

void requestAfter() {
    if (!gCanvasReleasedForRequest) return;
    // While a keep-alive sequence is open its session restores the canvas
    // once, at wkSessionEnd(), instead of after every request.
    if (kk::wkSessionActive()) return;
    // An audio burst (an inline clip drain) restores it once, after its connection is closed.
    if (kk::audioCacheBurstActive()) return;
    // Keep the flag when allocation still fails, so the next request retries
    // exactly like the old per-request hook did.
    if (ensureCanvas()) gCanvasReleasedForRequest = false;
}

// AUD-03 heap lending: in a review the decode pieces (~31.6 KB) may not fit
// beside the batch (36 KB free / 18 KB largest measured, 2026-11-20). The
// feedback frame is already on the panel, so the 32.4 KB canvas is lent for
// the clip; draws meanwhile go straight to the panel. It comes back when the
// pieces are freed, or later through canvasRecoveryTick().
bool lendCanvasForAudio() {
#if defined(TGC_BOARD_PAPERDIY)
    return false;  // the PSRAM canvas does not free internal RAM
#else
    if (!state().display.gCanvas) return false;
    releaseCanvas();
    gCanvasReleasedForRequest = true;
    return true;
#endif
}

void canvasBackFromAudio() {
    if (!gCanvasReleasedForRequest || kk::wkSessionActive()) return;
    if (ensureCanvas()) {
        gCanvasReleasedForRequest = false;
        state().display.gDirty = true;  // the lent buffer held decode data
    }
}

// A canvas released for a request is restored once, when the request or the
// session ends. If the heap was fragmented right then (after a review's send
// loop the largest block was ~27.6 KB), it stayed in direct drawing for good
// even after the heap recovered (seen on hardware 2026-11-20). Retry every 5 s
// once a big enough block exists and no API session is open.
void canvasRecoveryTick(uint32_t now) {
    static uint32_t lastTry = 0;
    if (!gCanvasReleasedForRequest || state().display.gCanvas || kk::wkSessionActive()) return;
    if (now - lastTry < 5000) return;
    lastTry = now;
    const size_t largest = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (largest < 34u * 1024u) return;
    if (ensureCanvas()) {
        gCanvasReleasedForRequest = false;
        state().display.gDirty = true;
        Serial.printf("[kk] canvas restored (largest %u)\n", static_cast<unsigned>(largest));
    }
}

const char* keyName(Key k) {
    switch (k) {
        case Key::Up: return "Up";
        case Key::Down: return "Down";
        case Key::Left: return "Left";
        case Key::Right: return "Right";
        case Key::Enter: return "Enter";
        case Key::Esc: return "Esc";
        case Key::Backspace: return "Backspace";
        case Key::Tab: return "Tab";
        case Key::Other: return "Other";
        case Key::None: return "None";
    }
    return "?";
}

void pushLog(const char* text) {
    for (int i = 0; i < 2; ++i) state().ui.gLog[i] = state().ui.gLog[i + 1];
    snprintf(state().ui.gLog[2].text, sizeof state().ui.gLog[2].text, "%s", text);
}

void updateModifier(const KeyEvent& e) {
    if (e.source != tgc::KeySource::Matrix) {
        // A BLE/button event carries the whole held set, so replace it rather
        // than toggling one key. Fn is matrix-only (HID has no Fn) and keeps
        // whatever the matrix last set. Gui has no Cardputer key of its own;
        // it follows Opt, the extra modifier the app already tracks.
        state().ui.gShift = (e.mods & tgc::kModShift) != 0;
        state().ui.gCtrl = (e.mods & tgc::kModCtrl) != 0;
        state().ui.gOpt = (e.mods & tgc::kModGui) != 0;
        state().ui.gAlt = (e.mods & tgc::kModAlt) != 0;
        return;
    }
    switch (tgc::cardputerModifierAt(e.x, e.y)) {
        case tgc::Modifier::Shift: state().ui.gShift = e.down; break;
        case tgc::Modifier::Fn: state().ui.gFn = e.down; break;
        case tgc::Modifier::Ctrl: state().ui.gCtrl = e.down; break;
        case tgc::Modifier::Opt: state().ui.gOpt = e.down; break;
        case tgc::Modifier::Alt: state().ui.gAlt = e.down; break;
        case tgc::Modifier::None: break;
    }
}

bool shift() { return state().ui.gShift; }

void localHm(uint32_t epoch, char* out, size_t n) {
    const time_t t = static_cast<time_t>(epoch);
    struct tm tm {};
    if (!localtime_r(&t, &tm)) {
        snprintf(out, n, "--:--");
        return;
    }
    snprintf(out, n, "%02d:%02d", tm.tm_hour, tm.tm_min);
}

void localDate(uint32_t epoch, char* out, size_t n) {
    if (epoch < 1700000000u) {
        if (n) out[0] = '\0';
        return;
    }
    const time_t t = static_cast<time_t>(epoch);
    struct tm tm {};
    if (!localtime_r(&t, &tm) || !std::strftime(out, n, "%d %b", &tm)) {
        if (n) out[0] = '\0';
    }
}

void drawLoading(const char* title, const char* subtitle) {
    if (!state().display.gDisp) return;
    kk::app::LoadingView view;
    view.title = title;
    view.subtitle = subtitle;
    auto& d = target();
    d.startWrite();
    kk::app::drawLoadingScreen(d, view);
    d.endWrite();
#if defined(TGC_BOARD_PAPERDIY)
    presentNow();  // the caller blocks next; a deferred frame would never show
#else
    present();
#endif
}

// Blocking notice frame: the lessons empty state's shape with a caller-supplied
// title, line and key hint. Used for review empty/error states, a full outbox
// and the storage prompt.
void drawNotice() {
    if (!state().display.gDisp) return;
    const char* header = "REVIEWS";
    const char* title = "";
    const char* hint = pickHint("Enter: retry  Esc: home", "hold A: retry  B: home");
    switch (state().ui.gNoticeAction) {
        case NoticeAction::ReviewEmpty:
            title = "No reviews now";
            hint = pickHint("Enter: sync  Esc: home", "hold A: sync  B: home");
            break;
        case NoticeAction::ReviewError:
            title = "Could not load reviews";
            break;
        case NoticeAction::LessonError:
            header = "LESSONS";
            title = "No lessons available";
            break;
        case NoticeAction::LessonStart:
            header = "LESSONS";
            title = "Could not start lesson";
            hint = pickHint("Enter: retry  Esc: home", "hold A: retry  B: home");
            break;
        case NoticeAction::OutboxFull:
            title = "Outbox full";
            hint = pickHint("Enter: sync  Esc: home", "hold A: sync  B: home");
            break;
        case NoticeAction::NoCard:
            header = "SD CARD";
            title = "No SD card";
            hint = pickHint("Enter: retry  Esc: back", "hold A: retry  B: back");
            break;
        case NoticeAction::CardRemoved:
            header = "SD CARD";
            title = "SD card removed.";
            hint = pickHint("Enter: retry  Esc: continue", "hold A: retry  B: continue");
            break;
        case NoticeAction::CardLostSession:
            header = "SD CARD";
            title = "SD card removed";
            hint = pickHint("Enter: retry  Esc: end session", "hold A: retry  B: end");
            break;
        case NoticeAction::CardLowBattery:
            header = "BATTERY";
            title = "Battery low";
            hint = pickHint("Any key: continue", "any button: continue");
            break;
        case NoticeAction::OutboxMigrate:
            header = "SD CARD";
            title = "Move failed";
            hint = pickHint("Any key: continue", "any button: continue");
            break;
        case NoticeAction::NeedsKeyboard:
            // Only a two-button board raises it; the Cardputer image drops it.
            if (!tgc::board::buttonsOnly()) return;
            header = "READ-ONLY";
            title = "Needs a keyboard";
            hint = pickHint("Enter or Esc: back", "A or B: back");
            break;
        default:
            return;
    }

    auto& d = target();
    d.startWrite();
    d.fillScreen(ui::kBg);
    d.setTextDatum(lgfx::top_left);
    d.setTextWrap(false);
    ui::applyFont(d, ui::UiFont::Base);
    d.setTextColor(ui::kDim, ui::kBg);
    d.drawString(header, 6, 3);
    d.setTextFont(4);
    d.setTextSize(1);
    d.setTextColor(ui::kText, ui::kBg);
    // "Could not start lesson" is wider than the screen in Font4.
    if (d.textWidth(title) > 228) d.setTextFont(2);
    d.drawString(title, 8, 38);
    ui::applyFont(d, ui::UiFont::Base);
    d.setTextColor(ui::kDim, ui::kBg);
    d.drawString(state().ui.gNoticeLine, 8, 82);
    if (state().ui.gNoticeLine2[0]) d.drawString(state().ui.gNoticeLine2, 8, 102);
    ui::applyFont(d, ui::UiFont::Small);
    d.setTextColor(ui::kFaint, ui::kBg);
    d.drawString(hint, 8, 125);
    d.endWrite();
#if defined(TGC_BOARD_PAPERDIY)
    presentNow();  // the next step is often a blocking request
#else
    present();
#endif
}

// PD-03: a keyboard-only action refused on a two-button board. The notice is
// only a message: any key closes it and the screen underneath stays as it was.
void needsKeyboardNotice(const char* line) {
    if (!tgc::board::buttonsOnly()) return;  // never raised on a keyboard board
    snprintf(state().ui.gNoticeLine, sizeof state().ui.gNoticeLine, "%s", line);
    state().ui.gNoticeLine2[0] = 0;
    state().ui.gNoticeAction = NoticeAction::NeedsKeyboard;
    state().ui.gNoticeActive = true;
    state().display.gDirty = true;
}

// STO-05: a notice whose line1/line2 are set here and that any key closes.
void dismissOnlyNotice(NoticeAction action, const char* line1, const char* line2) {
    snprintf(state().ui.gNoticeLine, sizeof state().ui.gNoticeLine, "%s", line1);
    snprintf(state().ui.gNoticeLine2, sizeof state().ui.gNoticeLine2, "%s", line2);
    state().ui.gNoticeAction = action;
    state().ui.gNoticeActive = true;
    state().display.gDirty = true;
}

void noCardNotice(const char* line) {
    dismissOnlyNotice(NoticeAction::NoCard, line, "");
}

void cardRemovedNotice() {
    if (kk::screenDef(kk::screenBase(state().screen)).sessionActive) {
        // STO-05: in a review or a lesson the panel replaces the question until
        // the card is back or the session ends. Without the card the glyph
        // packs are gone, so the question cannot be read, and a blind answer
        // would still count. Typing does not close it.
        char kept[48] = "";
        const size_t n = state().outbox.gOutbox.size();
        if (n) snprintf(kept, sizeof kept, "%u reviews kept in RAM.", static_cast<unsigned>(n));
        dismissOnlyNotice(NoticeAction::CardLostSession, "Put the card back to go on.", kept);
        return;
    }
    dismissOnlyNotice(NoticeAction::CardRemoved, "Reviews are kept until the card is back.", "");
}

void cardLowBatteryNotice() {
    dismissOnlyNotice(NoticeAction::CardLowBattery, "Reviews are kept in RAM only.",
                      "Insert the card to save them.");
}

void outboxMigrateNotice() {
    dismissOnlyNotice(NoticeAction::OutboxMigrate, "Could not move pending reviews",
                      "to the card.");
}

bool dismissOnlyNoticeShown() {
    switch (state().ui.gNoticeAction) {
        case NoticeAction::NeedsKeyboard:
        case NoticeAction::NoCard:
        case NoticeAction::CardRemoved:
        case NoticeAction::CardLowBattery:
        case NoticeAction::OutboxMigrate:
            return true;
        default:
            return false;
    }
}

namespace {

// STO-05: Esc on the card panel ends the session as the pause menu's End does.
// Completed reviews stay in the RAM outbox (sent when online, saved when the
// card is back); a half-answered item is dropped, as on any early end.
void endSessionWithoutCard() {
    const kk::Screen base = kk::screenBase(state().screen);
    if (base == kk::Screen::Review || base == kk::Screen::ReviewSummary) {
        endReview();
        return;
    }
    kk::screenReset(&state().screen);
    state().screen.screen = kk::Screen::Home;
    releaseLessonData();
}

}  // namespace

void noticeKey(const KeyEvent& e) {
    if (!e.down) return;
    const NoticeAction shown = state().ui.gNoticeAction;
    if (shown == NoticeAction::CardLostSession) {
        // Only Enter and Esc act; a key typed for the answer must not close it.
        if (e.key != Key::Enter && e.key != Key::Esc) return;
        state().ui.gNoticeActive = false;
        state().ui.gNoticeAction = NoticeAction::None;
        state().display.gDirty = true;
        if (e.key == Key::Esc) {
            endSessionWithoutCard();
        } else if (!storageCheckCard()) {
            cardRemovedNotice();  // still missing: the panel stays
        }
        return;
    }
    if ((shown == NoticeAction::NoCard || shown == NoticeAction::CardRemoved) &&
        e.key == Key::Enter) {
        // STO-05: Enter checks the card again. A card put back while the notice
        // was up is mounted now: Home stops saying it is missing, and a review
        // goes on with its glyph packs open again and the RAM reviews saved.
        // The boot path (no summary yet) also loads the cache. Still missing:
        // the notice comes back. Other keys only close it.
        state().ui.gNoticeActive = false;
        state().ui.gNoticeAction = NoticeAction::None;
        state().display.gDirty = true;
        if (shown == NoticeAction::NoCard && !state().session.gHaveSummary) {
            retryBoot();  // shows the notice again without the card
        } else if (!storageCheckCard()) {
            if (shown == NoticeAction::NoCard)
                noCardNotice("Insert the card, then press Enter.");
            else
                cardRemovedNotice();
        }
        return;
    }
    if (dismissOnlyNoticeShown()) {
        state().ui.gNoticeActive = false;
        state().ui.gNoticeAction = NoticeAction::None;
        state().display.gDirty = true;
        return;
    }
    if (e.key == Key::Esc) {
        state().ui.gNoticeActive = false;
        if (state().ui.gNoticeAction == NoticeAction::LessonStart) {
            // Leave the lesson like the 401 path does; the card is still the
            // current item until the summary is refreshed by a sync.
            state().ui.gNoticeAction = NoticeAction::None;
            state().screen.screen = kk::Screen::Home;
            releaseLessonData();
        } else if (kk::screenBase(state().screen) == kk::Screen::ReviewSummary) {
            // A failed retry from the summary leaves the summary underneath,
            // exactly as the old summary flag did.
        } else {
            state().screen.screen =
                state().session.gHaveSummary ? kk::Screen::Home : kk::Screen::Boot;
        }
        state().display.gDirty = true;
        return;
    }
    if (e.key != Key::Enter) return;
    const NoticeAction action = state().ui.gNoticeAction;
    state().ui.gNoticeActive = false;
    if (action == NoticeAction::ReviewError) {
        startReview();
    } else if (action == NoticeAction::LessonError) {
        startLessons();
    } else if (action == NoticeAction::LessonStart) {
        // The batch is still in RAM, so the retry opens the start confirmation
        // again; it never sends a start without Enter on that screen.
        state().ui.gNoticeAction = NoticeAction::None;
        startCurrentLesson();
    } else if (action == NoticeAction::OutboxFull || action == NoticeAction::ReviewEmpty) {
        startSync();
    }
    state().display.gDirty = true;
}

}  // namespace kk::app
