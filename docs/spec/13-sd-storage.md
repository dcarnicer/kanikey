# 13 — Persistent state on the SD card (STO)

Status: **specified, 2026-11-22; S3 and S4 confirmed by the owner.** Owner request: keep all the device's working data
on the microSD card, as CrossPoint does, so that a USB flash (another firmware,
a partition-table change, an erase) loses nothing while the card stays in.

| ID | Title | Priority | Size | Depends on | Wave | Status |
|---|---|---|---|---|---|---|
| STO-01 | State stores on the card | P1 | M | none | 1 | done on the device 2026-11-22 (dev image); save times and a cut between the renames not measured |
| STO-02 | Settings file on the card | P1 | M | ARCH-02 | 1 | done on the device 2026-11-22 (loaded after migration and after `erase_flash`); editing on a computer and `settings.bad` not run |
| STO-03 | Credentials file on the card | P1 | M | STO-02 | 2 | done on the device 2026-11-22 (Wi-Fi and API from the card after `erase_flash`); the wrong-device screen not run |
| STO-04 | One-time migration from LittleFS and NVS | P1 | M | STO-01, STO-02, STO-03 | 3 | done on the device 2026-11-22 (all seven items moved; no repeat; LittleFS sources deleted); a failed outbox move and pending records not run |
| STO-05 | No card and card removal | P1 | M | STO-01 | 2 | review (host build); 2026-11-23 device run failed on a card pulled on Home, fixed (fail fast, session card check); device check pending |
| STO-06 | Docs and hardware pass | P1 | S | STO-01…STO-05 | 4 | partial: device pass 2026-11-22 in docs/hardware.md; STO-05 and the setup.md and decisions.md review open |
| STO-07 | Drop the LittleFS partition (optional) | P3 | M | STO-04 shipped in one release | later | todo |

---

## 1. Where the data lives today

| Data | Where | Write pattern | Normal USB upload | Table change, erase, another firmware |
|---|---|---|---|---|
| Outbox (unsent reviews) | LittleFS `/state/outbox.bin` (+ `.tmp`, `.bak`) | whole file per change | kept | **lost** |
| Home/batch snapshot | LittleFS `/state/cache.bin` | whole file | kept | **lost** |
| Review journal (history, streak) | LittleFS `/state/journal.bin` | 16 B append; compaction rewrites | kept | **lost** |
| Critical-item list | LittleFS `/state/critical.bin` | whole file per sync | kept | **lost** |
| Practice stats | LittleFS `/state/practice.bin` | whole file | kept | **lost** |
| Settings (registry rows, time zone) | NVS `kanikey` | one key per change | kept | **lost** |
| WaniKani token | NVS `kanikey`/`token` (`DevToken`) | on setup | kept | **lost** |
| Wi-Fi network | NVS `net`/`ssid`,`pass` (`DevWifi`; Tangocho uses the same namespace) | on setup | kept | **lost** or replaced |
| Dev manifest URL | NVS `kanikey`/`fwurl` (dev builds) | dev command | kept | lost (dev only) |
| Glyph and radical packs, subject cache, catalog, audio | SD `/kanikey/…` | — | kept | kept |

Data has already been lost this way. The 2026-11-20 table change moved LittleFS
from 0x390000 to 0x610000 and wiped `/state` (`docs/setup.md` §7.3). Flashing
another image onto the same Cardputer (Tangocho, a Meshtastic backup,
M5Burner, `erase_flash`) reuses or erases both NVS and LittleFS.

## 2. CrossPoint as the reference

The owner's paperdiy-reader (a CrossPoint fork, `~/code/paperdiy-reader`)
keeps every store as a JSON file under `/.crosspoint/` on the card:
`settings.json`, `state.json`, `wifi.json`, `recent.json` and so on.

- `lib/Serialization/PersistableStore` writes the whole document and reads it
  back. A missing file means "first boot", not an error.
- Passwords are stored as `password_obf`: XOR with the 6-byte eFuse MAC, then
  base64 (`lib/Serialization/ObfuscationUtils.h`, documented as "not
  cryptographically secure"). A plaintext legacy value is read once and saved
  again obfuscated.
- NVS keeps only device-bound items: a random device secret for book keys,
  trusted time and HAL state.

KaniKey follows the same split. Only the device-bound items stay in flash;
everything the user works with goes to the card.

**Licensing.** CrossPoint's own code (including `PersistableStore` and
`ObfuscationUtils`, which uses mbedTLS base64) is MIT. Its repository also
bundles wolfSSL (GPL-2.0-or-later; it makes the CrossPoint firmware GPLv3) and
other non-MIT parts listed in its `licenses/README.md`. The STO tasks
reimplement the design on KaniKey's own JSON and store code. If a CrossPoint
file is copied, check that file's origin first, keep its MIT notice and add it
to `THIRD_PARTY_NOTICES.md`. Nothing that needs wolfSSL may be copied (see
docs/spec/README.md §2, Licensing).

## 3. Decisions

| ID | Decision |
|---|---|
| S1 | **Root.** Everything goes under `/kanikey/` on the card, which already holds the packs, the subject cache and the audio. New: `/kanikey/state/` (the binary stores), `/kanikey/settings.json` and `/kanikey/credentials.json`. |
| S2 | **Formats.** The binary stores keep their formats, versions and CRCs (outbox, `KKCA`, journal v2, critical, practice); only the filesystem changes. Settings move to JSON, keyed by the existing NVS key names (at most 15 characters), so they can be read and edited from a computer, as in CrossPoint. |
| S3 | **Secrets (confirmed by the owner, 2026-11-22).** The token and Wi-Fi password live in `credentials.json`, XOR-obfuscated with the eFuse MAC and base64-encoded, as CrossPoint does. This is obfuscation, not encryption: anyone with the card and the device's MAC (the station MAC is visible over the air) can recover them. The token can be revoked on wanikani.com. On another KaniKey the card's credentials do not decode; the device says so and the setup portal asks again. Alternative: keep the secrets in NVS, which a full erase or another firmware loses. |
| S4 | **The card is required (confirmed by the owner, 2026-11-22).** The device already needs the card for the Japanese glyph pack. Without a mounted card: settings run on defaults and are not saved, reviews and lessons do not start, and the outbox stays in RAM until a card is mounted. There is no internal fallback copy: two copies can diverge, and a stale internal outbox could send reviews that were already sent. |
| S5 | **The LittleFS partition stays in the table for now.** It is only read once, for the migration. Reclaiming its 1.94 MiB for the app slots is STO-07, after one release has migrated. |
| S6 | **NVS keeps only the device-bound items:** the dev manifest URL. After the migration the old NVS values are left in place (not erased), so that a downgrade still boots configured; once the card has a copy they are never read again. |

## 4. FAT constraints (all tasks)

- **Rename does not replace.** FAT refuses to rename onto an existing file.
  `CacheStore.cpp` already has the safe sequence for the subject cache: remove
  `.bak`, then main → `.bak`, then `.tmp` → main. Every store uses it; the
  loaders already recover from `.tmp`, then `.bak`. The outbox's current
  "two renames" relies on the LittleFS rule and must change.
- **No journal.** A power cut during a write can leave lost clusters. The
  `.tmp`/`.bak` scheme protects the data. A card error is reported; it never
  triggers a format.
- **Speed.** FIX-26 measured 22,948 B in 162 ms on the card. The per-review
  writes (outbox save, journal append) must each stay at or under 100 ms;
  STO-06 measures them.
- **Open handles.** `SD.begin(…, 4)` allows four files: the glyph pack, one
  file, a directory and a spare. The glyph pack, the radical pack, a playing
  clip and a state write can be open at once. Measure the heap cost of a
  fifth handle and raise the limit to 5 if the worst case needs it.
- **Heap.** No new large buffers: the stores already read and write in small
  blocks.
- **Sleep.** State is saved before dim, blank and deep sleep (TNG-05), now to
  the card. Every file must be closed before deep sleep.

---

### STO-01 — State stores on the card

- **Priority:** P1 · **Size:** M
- **Depends on:** none
- **Touches:** new `platform/StateFs.{h,cpp}`; `platform/OutboxStore.{h,cpp}`,
  `JournalStore.{h,cpp}`, `CriticalStore.{h,cpp}`, `PracticeStore.{h,cpp}`,
  `CacheStore.{h,cpp}` (snapshot only); `app/App.cpp` (boot order); the
  `app/*Controller.cpp` files that check `storage.gFsOk` or include
  `LittleFS.h`; `app/DevConsole.cpp` (the `fs` probe).
- **Settings:** none

**Problem / goal.** The five binary stores write to LittleFS under `/state`,
which a table change or another firmware wipes (§1).

**Behaviour.** The stores read and write `/kanikey/state/outbox.bin`,
`cache.bin`, `journal.bin`, `critical.bin` and `practice.bin` (each with
`.tmp`/`.bak`) on the card. On-screen behaviour is unchanged when a card is
present.

**Design.**
- `StateFs` provides `fs::FS& stateFs()` (the SD), `bool stateFsReady()`
  (card mounted and `/kanikey/state` present), the paths, and
  `stateReplace(tmp, path, bak)`. That is the FAT sequence, moved out of
  `CacheStore.cpp` and shared with the subject cache.
- Every store takes its filesystem from `StateFs` instead of naming
  `LittleFS`. The journal's appends use `"a"`; its compaction uses
  `stateReplace`.
- Boot: `outboxLoad` and the snapshot load move after `mountSd()`.
  `storage.gFsOk` becomes "state store ready" (card mounted); LittleFS is no
  longer mounted except by STO-04.
- `fs` (dev) reports the card's `/kanikey/state` entries instead of LittleFS.

**Tests.**
- Native: the existing store and recovery tests stay green. Add a pure
  `stateRecoverChoice(mainOk, tmpOk, bakOk)` test if the choice is not
  already covered.
- Hardware: a review session end to end; reboot; outbox, journal, critical
  and practice intact; save times logged.

**Docs.** `docs/api-sync.md` (outbox location), `ROADMAP.md`.

**Acceptance.**
- [ ] No `LittleFS` symbol outside STO-04's migration code and the boot
      partition check.
- [ ] Each store survives a cut between the two renames (native or a dev hook).
- [ ] Release and dev images build; the flash and RAM change is reported.

### STO-02 — Settings file on the card

- **Priority:** P1 · **Size:** M
- **Depends on:** ARCH-02 (registry, `settingsGetInt`/`settingsSetInt`)
- **Touches:** `platform/DeviceSettings.{h,cpp}`; new
  `wk/SettingsFile.{h,cpp}`; `app/App.cpp` (load after mount, apply
  brightness and timings after the load); native tests.
- **Settings:** all registry rows (no new rows)

**Problem / goal.** Every setting and the time zone live in NVS namespace
`kanikey` (§1).

**Behaviour.** Settings are read once from `/kanikey/settings.json` after the
card mounts and are written back only when a value changes, as today. The file
can be edited on a computer. A missing or unreadable file means defaults. An
unreadable file is renamed to `settings.bad` and is not overwritten silently.

**Design.**
- File: `{"version":1,"settings":{"bright":160,"dim":30,…},"tzrule":"…","tzname":"…"}`.
  The keys are the registry's NVS keys, so STO-04 is a straight copy. A value
  outside its choice list falls back to its default (the ARCH-02 rule). Unknown
  keys are ignored and dropped on the next save.
- `wk/SettingsFile`: pure parse (the `wk/Json` DOM is fine; the file is under
  2 KB) and serialize (`snprintf` into a fixed buffer).
- `DeviceSettings`: `settingsGetInt`/`settingsSetInt` and the time-zone
  getters read the in-RAM `SettingsCache`. A set rewrites the file through
  `stateReplace` only when the value changes. Without a card a set changes RAM
  only and returns false.
- Boot: the `idle dim/blank/sleep` log line and the brightness apply move
  after the load; until then, defaults.

**Tests.** Native: round trip of every registry row; unknown key; wrong type;
out-of-range value → default; missing file → defaults; truncated JSON → the
error that leads to `settings.bad`; over-long time-zone rule rejected.
Hardware: change brightness and the review order; reboot; edit the file on a
computer and boot.

**Docs.** `docs/ux.md` (settings persistence), `docs/decisions.md`
(supersedes the NVS part of 2026-11-19 ARCH-02).

**Acceptance.**
- [ ] No `Preferences` use in `DeviceSettings.cpp` except STO-04's read-only
      migration.
- [ ] A no-op set performs no card write.

### STO-03 — Credentials file on the card

- **Priority:** P1 · **Size:** M
- **Depends on:** STO-02 (shared JSON writing and `stateReplace`)
- **Touches:** `platform/DevToken.{h,cpp}`, `platform/DevWifi.{h,cpp}`,
  `platform/SetupPortal.cpp` (save path), new `wk/Obfuscation.{h,cpp}`,
  new `wk/CredentialsFile.{h,cpp}`; native tests.
- **Settings:** none

**Problem / goal.** The token and the Wi-Fi network live in NVS (§1). After a
reflash the device has to be set up again.

**Behaviour.** The token and the saved network are read from
`/kanikey/credentials.json` and survive any reflash on the same device (S3). On
another device the file does not decode. Boot then shows `Credentials are from
another device`, and setup starts as for a new device. Secrets never reach a
log or the screen.

**Design.**
- File: `{"version":1,"token_obf":"…","wifi":[{"ssid":"…","password_obf":"…"}]}`.
  KaniKey saves one network today; the array leaves room for more.
- `wk/Obfuscation`: XOR with a 6-byte key plus base64, pure and allocation-light.
  A leading check byte (for example CRC8 of the plaintext, stored inside the
  XOR) detects a wrong key instead of returning garbage.
- The platform key is `esp_efuse_mac_get_default()`.
- `DevToken` and `DevWifi` keep their public API; only the backend changes.
  The setup portal and on-device Wi-Fi setup save through them.
- After this change KaniKey no longer picks up a network saved by Tangocho in
  NVS `net`, except through the one-time STO-04 copy.

**Tests.** Native: obfuscate/deobfuscate round trip; wrong key detected; empty
password; base64 padding; a 128-character token; a file with no wifi array;
plaintext legacy `password` read and flagged for resave.
Hardware: set up, reflash, still connected and synced; move the card to a
second device (or change the key in a dev build) and see the message.

**Docs.** `docs/setup.md` (what the card holds and what to do if it is lost:
revoke the token), `docs/decisions.md`.

**Acceptance.**
- [ ] `grep` finds no token or password in any log format string.
- [ ] Wrong-device credentials never reach `WiFi.begin` or an API request.

### STO-04 — One-time migration from LittleFS and NVS

- **Priority:** P1 · **Size:** M
- **Depends on:** STO-01, STO-02, STO-03
- **Touches:** new `platform/StateMigration.{h,cpp}`, new
  `wk/MigrationPlan.{h,cpp}`, `app/App.cpp` (call once after the mount,
  before the first load); native tests.
- **Settings:** none

**Problem / goal.** Existing devices hold their outbox, journal, settings and
credentials internally. Nothing is lost on the first boot of the new image.

**Behaviour.** At the first boot with a card, the device copies what the card
does not have yet and logs one line per item (for example
`[sto] migrated outbox: 12 records`). After that the card is the only source.

**Design.**
- **State files** (move semantics). If `/kanikey/state/<f>` is missing and
  LittleFS `/state/<f>` (or its `.tmp`/`.bak`) loads with a valid CRC: copy
  it, verify by loading the card copy, then delete the LittleFS source. Moving
  instead of copying prevents a stale outbox from being imported into a second
  card and sending reviews twice.
- **Settings and credentials** (copy semantics). If the card file is missing
  and NVS has values, write the file from NVS. NVS is left as it is (S6).
  Once both items are settled, the NVS marker `kk_sto`/`nvs_done` stops any
  later NVS read (owner decision 2026-11-23, `docs/decisions.md`).
- If the card already has a file, the card wins. The internal copy is logged
  and left alone; nothing is merged.
- LittleFS is mounted without formatting, only for this step. A failed mount
  skips the state files.
- `/kanikey/state/migrated.txt` records the date, the firmware version and
  what was moved (informational only).
- `wk/MigrationPlan`: a pure decision table (card has file / internal exists /
  internal valid) → action, tested natively.

**Tests.** Native: every row of the decision table. Hardware: flash the current
main image, create outbox records and settings, flash the new image, check
the log and the data; then flash Tangocho and KaniKey again with the card in.

**Docs.** `docs/setup.md` §7 (the upgrade path), `docs/decisions.md`.

**Acceptance.**
- [ ] A second boot migrates nothing.
- [ ] A card from another device, inserted into a device with internal data,
      receives the internal state files only if it has none of its own.

### STO-05 — No card and card removal

- **Priority:** P1 · **Size:** M
- **Depends on:** STO-01
- **Touches:** `app/App.cpp`, `app/CacheController.cpp` (`mountSd`, remount),
  `app/ReviewController.cpp`, `app/LessonController.cpp`,
  `app/PowerController.cpp`, `app/HomeScreen.cpp` (notice), new
  `wk/StorageGate.{h,cpp}`; native tests.
- **Settings:** none

**Problem / goal.** With the state on the card, a missing or pulled card must
not lose reviews silently.

**Behaviour.**
- No card at boot: Home shows `No SD card`. Reviews and lessons do not start
  and say why. Settings run on defaults.
- Card pulled during a session: the next write fails. The device marks the
  card gone and shows `SD card removed. Reviews are kept until the card is
  back.`, and the outbox stays in RAM.
- On remount (boot or the existing check-again path) the outbox is saved
  before anything else.
- Idle deep sleep is suppressed while unsaved reviews exist and no card is
  mounted (FIX-12 already suppresses it in the quiz). A low-battery shutdown
  warns once.

**Design.** `wk/StorageGate`: pure functions `canStartSession(cardReady)`,
`mustStayAwake(cardReady, unsavedOutbox)` and the notice choice. The
controllers call them; the views get the text through their view structs.

**Tests.** Native: the gate truth tables. Hardware: boot without a card; pull
the card after two answers, finish, reinsert, check that the outbox is saved
and sent; pull it with unsaved reviews and wait past the idle-sleep time.

**Docs.** `docs/ux.md` (the two notices), `docs/hardware.md`.

**Acceptance.**
- [ ] No path drops an answered review while the device stays powered.

### STO-06 — Docs and hardware pass

- **Priority:** P1 · **Size:** S
- **Depends on:** STO-01…STO-05
- **Touches:** docs only: `docs/setup.md`, `docs/decisions.md`,
  `docs/hardware.md`, `docs/dev-tools.md`, `README.md`, `ROADMAP.md`,
  `docs/spec/README.md`.

**Behaviour / content.**
- `setup.md`: what lives on the card; a backup is a copy of `/kanikey`;
  moving the card to another device means setting up the token and Wi-Fi
  again; a lost card means revoking the token.
- `decisions.md`: one entry that supersedes "2026-10-28 — Offline cache split
  between LittleFS and SD" and the NVS part of ARCH-02.
- `hardware.md`: the measured save times (outbox, journal append, snapshot,
  settings), the open-handle heap, and the cross-firmware test (flash Tangocho
  or `erase_flash`, then KaniKey: everything intact).

**Acceptance.**
- [ ] Every hardware check in STO-01…STO-05 is recorded with its result.

### STO-07 — Drop the LittleFS partition (optional)

- **Priority:** P3 · **Size:** M
- **Depends on:** STO-04 shipped in at least one release

Remove `spiffs` from `partitions/kanikey_8MB.csv` and give its 1.94 MiB to the
app slots or leave it free. This is a table change: USB only, with the
release-note warning used for FLASH-03. Not before every device that matters
has migrated.

---

## 5. Order

1. **Wave 1, in parallel:** STO-01 (stores) and STO-02 (settings). Different
   files; both use `stateReplace`. STO-01 lands it first, and STO-02 rebases.
2. **Wave 2, in parallel:** STO-03 (credentials) and STO-05 (no card and
   removal).
3. **Wave 3:** STO-04 (migration), once the new locations are fixed.
4. **Wave 4:** STO-06 (hardware pass with the owner).
