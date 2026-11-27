# KaniKey firmware

KaniKey firmware for the M5Stack Cardputer ADV.

## What it does

- Starts the board layer: display, TCA8418 keyboard, battery and heap report.
- Shows user-facing boot states for a missing SD card, visual pack, token or
  Wi-Fi, and for sync failures. `Enter` retries; no debug UI is shown by
  default.
- Mounts a FAT32 microSD on SPI3 and prints its size.
- Shows every key event on screen and over serial: TCA8418 code, grid position,
  action and character on the main/Shift layer.
- `Esc` from Home opens Settings: brightness, dim/blank/sleep timings, review
  batch size/order, lesson batch size, Setup portal, Sync now, Firmware
  (check/install an OTA release), About (version, slot, pack, cache, heap, last
  sync, zone), Clear cache and Sign out. Values persist in NVS. In a review,
  `Esc` opens Pause (Continue / End session / Settings) instead of quitting
  immediately. Below 20% on battery, starting reviews or lessons asks for
  confirmation.
- Firmware updates use the second 3 MiB app slot: an HTTPS manifest with the
  version, size and SHA-256, `Update` streaming, and bootloader rollback if the
  new image does not reach the loop. See [docs/ota.md](../docs/ota.md).
- On first boot, or when Wi-Fi/token are missing, starts a WPA2 setup access
  point `KaniKey-XXXX` (password on screen). The phone saves the home Wi-Fi,
  the device joins it and serves the second setup page at its station IP.
- On that page the WaniKani token is validated with `GET /user`, the browser
  sets the clock/time zone, and the visual pack can be checked. Setup only
  reads `/user`; it never starts lessons. The first sync after Finish may flush
  the existing outbox.
- Joins the saved network, syncs time with SNTP and calls `GET /v2/user` and
  `GET /summary`.
- With a token, the Home screen shows the account level, due reviews, lessons,
  next review and last sync.
- Shows distinct `Token rejected`, `Missing permissions`, `Rate limited` and
  `WaniKani error` states; `Enter` retries or opens setup.
- Measures internal heap before and after each TLS request.
- Draws Japanese prompts and readings from the microSD visual pack
  (`/kanikey/glyphs.kgp`); the token pack on the card has 7,269 glyphs at
  64/32/20 px and 498 radical bitmaps.
- Draws radical prompts from the pack's 96 px radical bitmaps and includes
  radical-only lessons/reviews. Lesson cards append component meanings, hints
  and the user's study-material notes to the paged mnemonic.
- Fetches `/v2/study_materials` for review and lesson subjects: meaning
  synonyms are accepted answers and meaning/reading notes appear on the lesson
  card and review feedback. A token without that permission still works without
  notes.
- Review sessions follow WaniKani `reviews_presentation_order` (`shuffled` or
  `lower_levels_first`). `Q` on a lesson card opens an optional local
  meaning/reading quiz with feedback, retries and a completion screen; the quiz
  itself makes no `/start` call.
- Reads `current_vacation_started_at` and shows a non-blocking `Vacation mode`
  notice on Home when no more urgent status is present.
- Shows the current SRS stage and lifetime accuracy in the review header, and
  the new stage returned by `POST /v2/reviews` plus the last item's review
  history in the session summary (`SRS 3 -> 4`, `History 18 reviews, 89%`).
- Fetches `/v2/level_progressions` on sync and shows the current level's
  unlock date in the Home status line (`L8 since 03 Feb`).
- `Tab` on review feedback opens the item detail card (meanings, readings,
  mnemonics, notes, components, related subjects; vocabulary adds parts of
  speech and context); `Space` pages and `Tab`/`Esc` returns. Review batches
  keep mnemonics/hints and fetch component subjects for it.
- Writes the pack to the card over the USB serial link or a one-shot Wi-Fi
  upload server.

The Home screen shows live `/user` and `/summary` data. Enter fetches a
20-item due batch, runs a typed meaning/reading session and submits completed
items with `POST /v2/reviews`. Results are persisted in `/state/outbox.bin`
before the request and retried after a reboot. The offline path is verified.
The Home snapshot (summary, user and batch assignments) is persisted in
`/state/cache.bin`, and the batch subjects in `/kanikey/cache/subjects.bin` on
the SD card. After a reboot without network the device restores Home, shows
`Offline` and can run the cached batch; completed items are removed from the
cache and kept in the outbox. Both files use a version, token fingerprint,
CRC32 and `.tmp`/`.bak` writes.
The panel dims after 30 s, blanks after 60 s and deep-sleeps after 2 min when
no review is active. Hardware measurements are in
[docs/hardware.md](../docs/hardware.md).

The full-screen canvas is **8-bit RGB332** (32,400 B). A 16-bit canvas is
64,800 B and could not be reallocated after the subject batches fragmented the
heap; 8 bits always reallocate. `efontJA_16` is no longer linked: Japanese text
comes from the pack, and a missing glyph shows an explicit `no glyph` state.
Removing the font freed ~468 KB of flash (1,741,705 B → 1,273,425 B before the
cache work).

## Visual pack

Run these from the repository root. Generate the full kanji/kana pack locally
(the generated file is ignored by git; it is not WaniKani content shipped with
the app):

```sh
uv run --with pillow python3 tools/glyph-pack/build.py \
    --tangocho --out dist/glyphs-full.kgp
```

Write it to the card. The Wi-Fi path is the reliable one for multi-megabyte
files:

```sh
uv run --with pyserial python3 tools/device.py push \
    dist/glyphs-full.kgp /kanikey/glyphs.kgp
```

`push` opens the serial port, waits for Home, sends `S` to start a one-shot
HTTP server on port 8080 and runs `curl -T`. For a small file the USB path
also works:

```sh
uv run --with pyserial python3 tools/device.py upload \
    dist/glyphs-test.kgp /kanikey/glyphs.kgp
```

The serial uploader uses 2 KiB chunks with an ACK per chunk (the USB RX ring is
4 KiB). It is useful for small files but was not reliable enough for the 2.9 MB
full pack; use `push` for that.

The serial `k` token helper exists only in the development image. The release
image configures the token through the setup portal and stores it in NVS; it is
masked on screen and never logged.

## Build

```sh
cd firmware
pio run -e cardputer-adv
```

For the M0 hardware/debug screen and the `Tab: debug` shortcut, build the
development image instead:

```sh
pio run -e cardputer-adv-dev
```

The build uses two 3 MiB OTA slots (0x300000 each) and 1.94 MiB LittleFS
(`partitions/kanikey_8MB.csv`, since 2026-11-20). `Version.h` is the release
version and must match the `vX.Y.Z` tag; `platformio.ini` sets
`KANIKEY_ENV="cardputer-adv"` for the OTA row. The release image is 1,774,559 B
(56.4% of the slot) and logs at `CORE_DEBUG_LEVEL=0`; the dev image adds the
serial remote and debug screens, keeps library logs at level 1 and is 1,864,643 B
(59.3%). Both are the memory-tuned core build of 2026-11-20 (the release image was
1,786,927 B on the prebuilt core).

The release image keeps a small serial console (`h`, `i`, `p`, `S`, `up`, `r`);
build `cardputer-adv-dev` for the full remote. The loop task uses a 16 KiB
stack (MEM-12, `main.cpp`): about 5.2 KB measured after boot and sync, with the
4 KB OTA copy blocks on the heap. Check `h` after a lesson fetch and an OTA check.

### Custom core (memory-tuned Arduino core)

The Cardputer envs (`cardputer-adv`, `-dev`, `-badapi`) use the `[mem_tuned]`
section of `platformio.ini` (MEM-02, [docs/spec/12-memory.md](../docs/spec/12-memory.md)).
PlatformIO rebuilds the ESP32-S3 Arduino core libraries with that section's
`custom_sdkconfig` and `custom_component_remove`, and reuses them afterwards.

- **Own PlatformIO core:** `platformio.ini` sets `[platformio] core_dir` to
  `firmware/.platformio-core` (git-ignored), so every env of this project
  (`native` too) uses that core and not the global `~/.platformio`. pioarduino
  rebuilds the framework inside the core and reinstalls the
  `framework-arduinoespressif32` packages, which the official espressif32
  platform installs under the same name, so a core shared with other projects
  breaks one of them. An exported `PLATFORMIO_CORE_DIR` overrides the ini line.
  A new checkout or worktree starts with an empty core: the first build downloads
  the platform and its tools (about 5 GB) and rebuilds the tuned core. Do not use
  `git clean -fdX` (it removes the core too).
- **First build:** a cold build of the core and the firmware took about 2 min
  (Apple silicon, 8+ cores, 2026-11-20). The rebuilt core is stored in
  `firmware/.platformio-core/packages/framework-arduinoespressif32-libs/esp32s3`.
- **Cached build:** about 40 s for `cardputer-adv` when nothing changed.
- **Switching to PaperDIY costs a rebuild.** PaperDIY (octal PSRAM) uses the
  prebuilt libs. The core is one directory per chip, so every switch between
  `cardputer-adv` and `paperdiy` reinstalls or rebuilds it: about 1 min 40 s for
  `paperdiy` and 2 min 20 s to come back. Build one family at a time.
- **After a PaperDIY build, build `cardputer-adv` first.** It rebuilds the
  tuned core; starting with `cardputer-adv-dev` fails that rebuild with
  `"CORE_DEBUG_LEVEL" redefined [-Werror]` (the dev env's level-1 flag reaches
  the core build). Once the core is back, `-dev` builds normally.
- **Use PlatformIO Core 6.1.19**, the CI pin (`pip install platformio==6.1.19`).
  Locally, the core's own penv has it: `.platformio-core/penv/bin/pio run -e cardputer-adv`
  (cwd: `firmware/`). Before the penv exists (a new core), or without it:
  `uvx --from platformio==6.1.19 pio run -e cardputer-adv`. Never build this
  project with a PlatformIO 6.2 `pio` (for example a global install).
  The platform needs `>=6.1.19`. PlatformIO Core 6.2.0 fails at the ESP32-S3 link
  with `No module named 'SCons.Tool.FortranCommon'` (seen on macOS, 2026-11-20).
  PlatformIO 6.2 loads its own SCons outside the penv path, and the platform's
  `penv_setup.py` removes that path.
- **Pin the penv's PlatformIO Core too.** A core rebuild ends in a second
  `pio run` taken from pioarduino's penv (`firmware/.platformio-core/penv`). A new penv gets
  the newest `pioarduino` from PyPI (6.2.x), which fails with the same
  `FortranCommon` error (CI, 2026-11-20). `scripts/pin_penv_core.py` creates
  the penv with 6.1.19 and the platform keeps it. Run it with the Python that
  runs `pio`, because the platform recreates a penv made with another minor version:

  ```sh
  cd firmware
  uvx --from platformio==6.1.19 python scripts/pin_penv_core.py
  ```

  The script finds the core as PlatformIO does (`PLATFORMIO_CORE_DIR`, else
  `core_dir` in `platformio.ini`). CI runs it before every build. Run it again
  whenever the penv is recreated (a new `firmware/.platformio-core` or a Python upgrade).
- **macOS CMake:** the first-build CMake configure needed no pin here. It uses the
  platform's bundled `tool-cmake` (4.0.3), not Homebrew's CMake.
- **Stale scaffold:** if an interrupted rebuild fails with
  `multiple definition of 'app_main'`, remove the generated files and rebuild:

  ```sh
  cd firmware
  rm -rf .dummy CMakeLists.txt sdkconfig.defaults .pio/build/<env>
  ```

  Do not use `git clean -fdX`: it removes ignored local files too.

## Flash

```sh
pio run -e cardputer-adv -t upload --upload-port /dev/cu.usbmodemXXXX
pio device monitor -p /dev/cu.usbmodemXXXX -b 115200
```

A device flashed before 2026-11-20 must erase its new LittleFS region once
before the upload; the erase and first-boot steps are in
[docs/setup.md](../docs/setup.md) §7.3.

The Cardputer's USB Serial/JTAG should appear as a `usbmodem` port. On macOS,
`pio device list` shows it; if only Bluetooth/debug ports appear, the board is
off, the cable is charge-only, or the USB port is not enumerating.

## Live screenshots

The firmware's `p` command dumps the 240×135 canvas as RGB332 bytes. Capture it
and save a PNG:

```sh
uv run --with pyserial --with pillow python3 tools/shot.py --out tools/screenshots/out/home.png
```

The board may reset when the port opens; the script waits for the Home screen
before asking for the dump.

## Serial helper

Use the host helper rather than a raw monitor. On this board, DTR/RTS must be
deasserted or the USB CDC port stays silent:

```sh
uv run --with pyserial python3 tools/device.py monitor
uv run --with pyserial python3 tools/device.py wifi
uv run --with pyserial python3 tools/device.py token
```

`wifi` prompts for the SSID and password, sends `w <ssid>|<password>` and never
prints or stores the password. `token` prompts for the WaniKani token, sends
`k <token>` and runs the authenticated `/user` probe. Both commands exist only
in the development image; a release device uses the setup portal.

## Serial commands

The release image keeps only field diagnostics and the asset path. The full
remote is compiled into `cardputer-adv-dev` (`KANIKEY_DEV`): token/Wi-Fi
helpers, synthetic data and the `gDirectReading` answer bypass are not in a
release binary.

| Key | Image | Action |
|---|---|---|
| `h` | both | Print free/largest/minimum heap and the loop stack high-water mark |
| `i` | both | Print the visual pack status |
| `p` | both | Dump the 240×135 canvas for `tools/shot.py` |
| `S` | both | Start the one-shot Wi-Fi asset upload server |
| `up <bytes> <path>` | both | Write a file to the card over USB (2 KiB ACKed chunks) |
| `r` | both | Restart |
| `w` | dev | Join the saved Wi-Fi network |
| `w <ssid>\|<pass>` | dev | Save Wi-Fi credentials and join |
| `t` | dev | Join if needed, then run the TLS probe |
| `u` | dev | Run the authenticated `GET /user` probe |
| `k <token>` | dev | Save a token in NVS and probe `/user` |
| `c` | dev | Clear the saved token |
| `s` | dev | Scan Wi-Fi networks (when not connected) |
| `d` | dev | Disconnect Wi-Fi (test offline) |
| `o` | dev | Print the outbox |
| `f` | dev | Reconnect and flush the outbox |
| `x` | dev | Queue a synthetic review (test persistence) |
| `z` | dev | Clear the outbox (test only) |
| `J` | dev | Seed synthetic rejected/stuck outbox items |
| `C` | dev | Seed a synthetic offline cache (needs a token) |
| `X` | dev | Clear the synthetic cache |
| `R <id>` | dev | Render a radical bitmap by subject id |
| `P` | dev | Open the setup portal (Wi-Fi/token/time/pack) |
| `v` | dev | Fetch (if needed) and start a review session |
| `l` | dev | Fetch and show the lesson list/picker |
| `g` | dev | Next mnemonic page in a lesson, or next review-detail page |
| `D` | dev | Toggle the review detail card from feedback |
| `Q` | dev | Open the optional lesson quiz for the current card |
| `y <text>` | dev | Type text into the current review or lesson-quiz answer |
| `e` | dev | Open the selected lesson / check the answer / advance / start |
| `q` | dev | Quit a review/lesson or close Settings/Firmware |
| `b` | dev | Fetch a 20-item review batch (logs only) |
| `m` | dev | Fetch the summary (logs only) |
| `U <url>` | dev | Point the OTA check at a local manifest (`http://` allowed) |
| `F` | dev | Run a firmware manifest check |
| `I` | dev | Install the offered firmware |
| `V` | dev | Open the Firmware screen |
| `Y` | dev | Clear the remembered rollback version |
| `T` | dev | Save a dev token in NVS without probing it (for `C`) |
| `L` | dev | Seed and open a one-item radical-only lesson (no network) |
| `E` | dev | Simulate zero due reviews (move the summary buckets forward) |
| `H` | dev | Drop the cached review batch and seed one lesson bucket (failed-fetch tests) |
| `A <code>` | dev | Fake the next lesson-start HTTP code; `A` alone restores the real `PUT` |
| `B` | dev | Open `/kanikey/glyphs-bad.kgp` with CRC, then restore the good pack |
| `O` | dev | Toggle forced battery for the idle-sleep test |
| `Z <seconds>` | dev | Set the sleep timeout (`0` = never) |
| `G <n>` | dev | Push `n` events into the real key queue (overflow-marker test) |
| `rem <s> [n]` | dev | REM-01 timer-wake probe: sleep `s` seconds (timer and key wake), `n` times |
| `rem` | dev | Print the REM-01 probe record |
| `rem tone` | dev | Measure the heap a tone takes |
| `cap <bytes>` | dev | FIX-14 body cap: a response body is treated as truncated after `bytes`; `cap 0` turns it off, `cap` alone prints it |
| `devhost <host> <port>` | dev | FIX-06: send every WkClient request to `host:port` with certificate checks off (RAM only, never for real writes) |
| `devhost off` | dev | Restore `api.wanikani.com:443`; `devhost` alone prints the target |

The last group was added for the 2026-11-06 hardware pass. For a multi-command
sequence use `tools/session.py`: opening the USB port resets the board, so
separate `device.py cmd` calls cannot keep UI state. The USB `up` path reads
2 KiB blocks with one ack per block, matching `tools/device.py`; larger chunks
used to deadlock both sides.

## Setup portal

On first boot, or from **Settings › Setup portal** (the dev image also has
`P`), the device starts a WPA2 access point:

1. The screen shows the network (`KaniKey-XXXX`), its password and
   `http://192.168.4.1/`.
2. The phone joins it and saves the home Wi-Fi. The AP then closes; the device
   joins the home network and shows its station IP.
3. The phone moves to the same home network and opens that IP. The page stores
   the WaniKani token only after `GET /user` succeeds, sets the clock and POSIX
   time zone from the browser, and can re-check `/kanikey/glyphs.kgp`.
4. **Start KaniKey** closes the portal and runs the first sync.

The token and Wi-Fi password are never logged, never shown back on the page and
never written to the repository. The portal does not call
`PUT /assignments/{id}/start`, so setup does not move lessons in WaniKani. The
normal first sync after **Start KaniKey** may flush the existing outbox. There
is no deck catalog or progress restore; those Tangocho routes were dropped.

## OTA

The release environment publishes `kanikey-cardputer-adv.bin` and
`kanikey-firmware.txt` from a `vX.Y.Z` tag. The device checks the manifest after
a successful sync (once a day) and from Settings › Firmware. The install keeps
settings, the outbox and the cache; a failed first boot rolls back to the
previous slot. See [docs/ota.md](../docs/ota.md) for the format, trust model and
release steps.

The serial `U <url>`, `F`, `I`, `V` and `Y` commands exist only in the
development image. They point the device at a local manifest, run a check,
install, open the Firmware screen and clear a rollback record.

The default GitHub release URL requires a public repository and release. A
private fork must publish the manifest and image elsewhere and change the
default URL, or test with the development image and a local manifest.

## Notes

- The board layer and keyboard map come from
  [Tangocho](https://github.com/dcarnicer/tamagotcho) (MIT).
- The root CA bundle is Tangocho's `platform/RootCerts.h`.
- If the TLS probe fails with a certificate error, add the missing root to
  `src/platform/RootCerts.h` and retry. Do not disable verification.
