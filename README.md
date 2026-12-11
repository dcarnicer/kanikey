# KaniKey

**A pocket-sized review terminal for WaniKani, built for the M5Stack Cardputer ADV.**

> **Status: firmware preview — v0.3.0 released 2026-12-11 (state on the
> microSD card, Arduino-ESP32 3; notes in `docs/releases/v0.3.0.md`).**
> The Cardputer ADV shows a live Home from `/user` + `/summary`, fetches a
> 20-item due batch, runs a typed meaning/reading session and submits completed
> items with `POST /v2/reviews` (201). Review order follows the account's
> `reviews_presentation_order` (`shuffled` or `lower_levels_first`). Feedback
> lists every accepted meaning/reading with user synonyms and shows a hint after
> a wrong answer. Auto-advance, back-to-back parts and a minimal review header
> are available behind settings (hardware pending). A persistent outbox makes
> reviews survive a reboot and offline sessions. Home, the user and the review
> batch are now cached too: the snapshot restores them at boot, shows `Offline`
> and can run a cached session; the deliberate offline-boot hardware run is
> verified (2026-11-19). Lessons show a list/picker
> sorted by level and `lesson_position` across up to 60 summary candidates, a
> card with meaning/reading and mnemonic pages, a batch quiz (`Required` by
> default) and one confirmed start that sends `PUT /assignments/{id}/start` for
> the batch; browsing never starts a lesson. Study materials
> add the user's meaning synonyms and meaning/reading notes: synonyms are
> accepted answers and the notes appear on the lesson card and review feedback.
> `Q` on a lesson card opens an optional local single-item quiz with feedback,
> retries and a completion screen; neither quiz starts the lesson.
> Vacation mode from `/user` is shown as a non-blocking Home notice. The review
> header shows the current SRS stage and lifetime accuracy; the session summary
> shows the stage returned by `POST /reviews` and the last item's review
> history. `/level_progressions` is cached and Home shows when the current
> level unlocked, the percentage of the level's kanji passed and a level-up
> notice after a sync. The Home SRS bar splits the cached assignment counts into
> Apprentice/Guru/Master/Enlightened/Burned buckets, filled by five small
> `/assignments` count requests. `T` on Home opens a cached Stats screen with
> the 24-hour forecast, the SRS distribution, level progress and a seven-day
> local history/streak; Home's `Next review` line includes the next bucket
> count. Completed reviews also append to `/state/journal.bin` (16 B records,
> CRC blocks, account-scoped), because `/reviews` is deprecated. A full sync
> detects account-wide critical/leech items below 75% and stores them for
> offline use; Settings › `Critical first` moves due critical items to the front
> of a review session. `P` opens Extra study (recent mistakes, recent lessons,
> critical items, current level); practice never writes WaniKani, shows a
> `PRACTICE` summary and uses a persisted apprentice pool offline. Vocabulary
> pronunciation metadata is parsed, the ES8311 is enabled (serial `n` plays a
> test tone) and serial `a` caches clips on the SD card with a 50 MB LRU index;
> playback waits for the audio spike measurements. Automatic boot/wake syncs
> run in the background while Home shows `sync n/m`, with a quick/full plan and
> a prefetched review batch; manual Sync now uses a seven-row screen (Wi-Fi,
> Outbox, Account, Summary, Level, SRS, Critical) with a progress bar and `Esc`
> cancel. Failures stay on screen with retry or setup. `Tab` on review feedback
> opens the item
> detail card with meanings, readings, mnemonics, notes, components, related
> subjects and, for vocabulary, parts of speech and context sentences.
> Japanese prompts and readings come entirely from microSD visual packs at
> 64/32/20 px: a font pack (`glyphs.kgp`, no WaniKani content, buildable
> without a token) and a personal radical pack (`radicals.kgp`, 498 bitmaps,
> generated locally with the user's token). A v1 combined pack from an older
> build still works. No WaniKani content is in the repository.
> `efontJA_16` has been removed; missing glyphs show an explicit state. First
> boot brings up a WPA2 setup portal (`KaniKey-XXXX`, key on screen): the phone
> saves the Wi-Fi, the device joins it, and the station page validates the
> WaniKani token with `GET /user`, sets the clock/time zone from the browser and
> checks the visual pack. Setup makes no lesson-start calls; validation only
> reads `/user`. `Esc` opens Pause in a review and Settings from Home; the
> eight-section menu (50-row registry) covers review, lesson, study, sync,
> display, reminder and account options plus Sync now, the setup portal,
> Firmware, About, Clear cache, Reset settings and Sign out. `S` on Home starts
> the same manual sync. Normal boots show setup/sync states; the M0 debug screen is
> only in the development build. Rejected and stuck reviews are kept in the
> Outbox (`O` on Home) with their HTTP code or `gave up`, attempts and age, and
> can be dismissed after a confirmation. A shared 429 gate shows a countdown
> and a shared 401 gate stops API calls until the token changes; a 403 stays
> endpoint-specific. Lesson ordering now sorts up to 60 summary candidates by
> level and `lesson_position` before trimming to the batch. The remaining v1
> gaps are the last lesson hardware checks (radical-only lessons,
> notes/`lower_levels_first`), API-02 429 and API-03 403, the OTA
> bad-first-boot/two-strike rollback and the slow-server/forced-body-cap
> checks. The deliberate offline boot, the OUTBOX screen, the 401 gate and the
> parse-retry path are verified on hardware (2026-11-19). Firmware
> updates arrive over HTTPS from GitHub releases with a size/SHA-256 manifest,
> install into the spare 3 MiB slot (8 MB table, 2026-11-20) and roll back on a failed first boot.
> Round-2 settings, accepted-answer feedback, the lesson batch flow, background
> sync and the Home clock are in review; the remaining checks are tracked in
> [docs/hardware.md](docs/hardware.md). The source is MIT-licensed.
>
> KaniKey is an **unofficial** third-party app for WaniKani. It is not
> affiliated with, endorsed by or sponsored by WaniKani or Tofugu LLC. WaniKani
> is a registered trademark of Tofugu LLC.

![KaniKey screens](docs/screens/overview.png)

*Overview renders at 2×; individual screens are at 4×.*

## The idea

WaniKani is reviewed by typing: meaning in English and reading in kana. The
Cardputer ADV has a 240×135 screen, Wi-Fi, a microSD card, a battery and, above
all, a real 56-key keyboard. That makes it a much more natural device for
WaniKani than a watch or a two-button console: you open it, the pending review
appears, you type the answer and close it. No phone, no notifications, no
distractions.

KaniKey doesn't replace WaniKani: it is a **review and lesson terminal** that
syncs with the user's account. The SRS still lives in WaniKani.

## What it will do (MVP)

- Sync the summary and fetch the assignments and subjects that are due.
- Review with **typed answers**: meaning and reading, with romaji-to-kana
  conversion as you type.
- Show the correct answer, the accepted meanings/readings and a short hint when
  you get it wrong; the item comes back later in the same session.
- Send each review to WaniKani as you complete it, with the failure counters the
  API expects.
- **Offline mode**: sessions from the local cache and a queue of pending reviews
  that syncs when the network comes back. Rejected/stuck reviews are kept for
  inspection and dismissal instead of disappearing.
- Lessons: list/picker, meaning/reading card, mnemonic and components, a batch
  quiz (optional with L3 `Skip`), then one confirmed batch
  `PUT /assignments/{id}/start`.
- Home screen with pending reviews/lessons, next review time, the breakdown by
  SRS stage and the sync/outbox status.
- Reminders (off by default): on battery, the device can wake from deep sleep
  at a daily time or when reviews are due, without Wi-Fi, and show
  `N reviews ready` for 30 s. Device-local only; no push.
- Sounds (off by default): short tones for correct and wrong answers, the end
  of a session and the reminder, with a volume setting. Vocabulary audio
  playback is not in yet.
- Experimental PaperDIY target (`paperdiy`, build-only, untested on hardware):
  the two-button board compiles but has not run yet.
- Settings, Wi-Fi, time, a sync screen with cancel/retry, and clear
  auth/rate-limit/offline states. Firmware updates check the latest GitHub
  release, verify size and SHA-256, install into the other OTA slot and roll
  back if the new image does not start.
- UI in English (WaniKani meanings are in English).

## What it won't do (for now)

- It isn't a copy of the WaniKani website or its interface.
- It doesn't ship WaniKani content in the repository: meanings, readings,
  mnemonics, radical images and audio are requested with the user's personal
  token and stored only on their card.
- It doesn't implement a local SRS for reviews: scheduling is WaniKani's. (An
  extra practice mode with FSRS could come later.)
- It doesn't include a community, forum, app-store reviews, push notifications or
  a mobile app.
- It doesn't support other boards in v1. Tangocho's HAL allows adding them, but
  the design is optimized for the Cardputer ADV.

## Target hardware

| | Cardputer ADV |
|---|---|
| MCU | ESP32-S3FN8, 8 MB flash, **no PSRAM** |
| Display | 1.14" ST7789V2, 240×135, landscape only |
| Keyboard | 56 keys (4×14) behind a TCA8418; G0 separate |
| Storage | microSD FAT32 + LittleFS |
| Network | 2.4 GHz Wi-Fi |
| Battery | yes; deep sleep with wake on keypress |
| Audio | ES8311 codec + speaker: tones now; clip playback later |

The hardest part —keyboard, display, microSD, Wi-Fi/TLS, sleep and OTA— is
already solved and tested on hardware in
[Tangocho](https://github.com/dcarnicer/tamagotcho). KaniKey reuses that layer.

## Documents

| Document | What it contains |
|---|---|
| [ROADMAP.md](ROADMAP.md) | Current status and prioritized remaining work |
| [docs/design.md](docs/design.md) | Product, scope, architecture, memory, risks and roadmap |
| [docs/ux.md](docs/ux.md) | Visual language, keyboard, flows and screen by screen |
| [docs/api-sync.md](docs/api-sync.md) | WaniKani API, cache, offline queue and data model |
| [docs/ota.md](docs/ota.md) | OTA manifest, slots, install and rollback |
| [docs/reuse-tangocho.md](docs/reuse-tangocho.md) | What is reused from Tangocho and how it is ported |
| [docs/setup.md](docs/setup.md) | Setup (Wi-Fi, token, packs), first boot, reminders and sounds, offline and troubleshooting |
| [docs/dev-tools.md](docs/dev-tools.md) | Build environments, dev serial commands (`rem`, `cap`, `devhost`) and the local test servers |
| [docs/decisions.md](docs/decisions.md) | Short log of accepted decisions |
| [docs/hardware.md](docs/hardware.md) | Measured Cardputer ADV results (heap, SD, Wi-Fi, TLS) |
| [docs/screens/](docs/screens/) | 240×135 renders (M5GFX fonts and RGB332; individual at 4×, contact sheet at 2×) |
| `tools/shot.py` | Live canvas capture over USB (not committed; `tools/screenshots/out/`) |
| [firmware/README.md](firmware/README.md) | Current build, flash and serial commands |

The documents, code comments and UI strings are in English, as in Tangocho, so
the project can be published.

The images in `docs/screens` are renders, not device captures. They use the
M5GFX bitmap fonts the firmware draws with and the RGB332 palette from
`Theme.h`; Japanese glyphs are a Noto Sans JP stand-in for the microSD pack.
Regenerate them with:

```sh
uv run --with pillow python3 tools/mockups/render.py
uv run --with pillow python3 tools/mockups/render.py --check
```

If Pillow is already installed, `python3 tools/mockups/render.py` works too.
The script finds Noto Sans JP in `tools/pack-builder/cache/noto/` or Tangocho's
cache; set `KANIKEY_FONT` to use another `.otf`:

```sh
KANIKEY_FONT=/path/NotoSansJP-Regular.otf \
  uv run --with pillow python3 tools/mockups/render.py
```

## CI and secret scanning

GitHub Actions runs [gitleaks](https://github.com/gitleaks/gitleaks),
the native tests (`pio test -e native`), the release-manifest tests and both
Cardputer firmware builds (`cardputer-adv` and `cardputer-adv-dev`) on every
push to `main` and on pull requests. A `vX.Y.Z` tag runs the release workflow,
which builds the image, writes `kanikey-firmware.txt` and publishes both on
GitHub. Gitleaks scans the full history. Locally:

```sh
brew install gitleaks
gitleaks detect --source . --verbose --redact
```

## Name

**KaniKey** is a working name: *kani* (crab, as in WaniKani) + *key*. It doesn't
include "WaniKani" in the product name, as the API's branding rules require. If
the name doesn't stick, it can be changed before release; what matters in the
design doesn't depend on it.

## License

KaniKey's own source is released under the **MIT License**; see
[LICENSE](LICENSE). The code adapted from Tangocho (MIT) and the other
third-party components are credited in
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md). No WaniKani content is
distributed in the repository.
