# Memory headroom

Status: **investigation, 2026-11-20.** Four read-only audits (static RAM, runtime
heap, TLS/Wi-Fi, peripherals) plus measurements on the owner's Cardputer ADV.
MEM-01 phase 1 (the Arduino 3 migration) is merged and owner-verified (§2.2). MEM-02 (custom core) is built on the host, hardware pending (§2.3). Track B (MEM-10 … MEM-18) is implemented and builds on the host; hardware checks pending (§3, Track B status). Track A/C/D are not started.
Figures are marked **M** (measured on the device with the dev `hh`/`h` commands
or the boot/HTTP log lines), **B** (from the build/map of `9a95e38`) or **E**
(estimate from code and struct sizes).

Owner decisions (2026-11-20): Arduino 3 is fine (M5Unified runs on it with the
Cardputer ADV in the owner's tangocho project); breaking OTA compatibility with
existing installs is fine, the app has no users yet; update the libraries.

## 1. Why this matters

Three things need large blocks of internal RAM (no PSRAM on the Cardputer ADV):

| Need | Size | Notes |
|---|---:|---|
| TLS connection | 2 × ~16.7 KB contiguous + handshake temporaries | mbedTLS is built with 16 KB records both ways (`CONFIG_MBEDTLS_SSL_MAX_CONTENT_LEN=16384`, no asymmetric lengths) in both the 2.0.17 and the 3.3.x prebuilt libs (B) |
| MP3 playback | 31,616 B (largest piece 16,240) | minimp3 state 6,672, scratch 16,240, window 4,096, 2 × 2,304 PCM (M) |
| Display canvas | 32,404 B, DMA-capable | 240×135 RGB332 sprite; already released for TLS and lent to audio (M/B) |

What failed on 2026-11-20 because of it: the Home sync (`-32512` SSL alloc at
98 KB free / 30.7 KB largest), R in reviews (37 KB free / 21.5 KB largest), the
Home clip drain (127 KB free / 41 KB largest). All were patched case by case
(`880b1be`, `e1277ad`, `9a95e38`); this spec is about getting real headroom.

## 2. The budget today (Arduino 2.0.17, `9a95e38`)

| Point | Free | Largest | Source |
|---|---:|---:|---|
| Static DRAM (`.data` + `.bss`) | 108,880 B used | — | B |
| Boot, before SD | ~200 KB | 164 KB | M |
| SD mounted (`SD.begin(…, 4)`) | −23,344 B | | M |
| Home after boot, no Wi-Fi | 160,620 B | | M |
| + review batch (20 assignments, 49 subjects) and session | 102,780 B (−57.8 KB) | | M |
| In that review, feedback frame | 94,916 B | 69,620 B | M |
| Same review, Wi-Fi joined (idle) | 42,104 B (−52.8 KB) | 31,732 B | M |
| After `WiFi.mode(WIFI_OFF)` | 78,428 B | 32,756 B | M |

So in a review with Wi-Fi up there is no room for TLS or audio without
borrowing the canvas. Wi-Fi off gives back 36 KB of free memory but not a
large block (the netifs, event loop and tcpip task stay, E/B).

### 2.2 Arduino 3.3.11 baseline (MEM-01, prebuilt libs, M)

| Point | 2.0.17 | 3.3.11 |
|---|---:|---:|
| Static DRAM (B) | 108,880 B | 110,880 B |
| Release image (B) | 1,669,264 B (53.1%) | 1,786,927 B (56.8%) |
| Boot heap, before SD | ~200 KB free / 164 KB largest | 179,512 / 122,868 |
| SD mount | −23,344 B | −26,104 B |
| Home after the boot sync | ~100–106 KB | 80,972 / 31,732 (61% fragmented) |
| First TLS request (canvas released) | — | before 114,572 / 38,900; after 71,816 / 31,732 |
| Review feedback, Wi-Fi up, clip playing | — | 31,136 / 17,396 after the 31.6 KB alloc (no canvas borrow needed) |

The prebuilt 3.3.x core uses about 20 KB more heap than 2.0.17, so MEM-02 is
what pays for the move.

### 2.4 MEM-02 on the device (2026-11-20, dev image, M)

| Point | MEM-01 (prebuilt core) | MEM-02 (tuned core) | main 2026-12-10 |
|---|---:|---:|---:|
| Boot heap, before SD | 179,512 free / 122,868 largest | 186,160 / 131,060 | 210,076 / 163,828 |
| SD mount | −26,104 B | −8,184 B | −8,700 B |
| One TLS connection (first request, before → after) | 114,572 → 71,816 (−42.8 KB) | 108,588 → 78,584 (−30.0 KB) | 133,196 → 103,096 (−30.1 KB) |
| Home after the boot sync | 80,972 / 31,732 | **108,008 / 61,428** | 127,612 / 49,140 |
| Review question, batch from the card, Wi-Fi up | ~37 KB / 21.5 KB | **49,180 / 23,540** | 86,168 / 32,756 |
| Home after End session and the clip drain | — | 107,268 / 59,380 | 126,060 / 32,756 |

The 2026-12-10 column is main `e4aea64` (MEM-20, Track B, MEM-21/30/31/33 on top
of MEM-02), measured on the real account with a manual full sync instead of
the boot sync. Nothing turned the link off after a sync before MEM-32, so the
review points had Wi-Fi up and idle, the same condition as the older columns.
Details in `docs/hardware.md`, 2026-12-10 (MEM-03 table, 3.3.11 column). The largest block in a review (32–39 KB) is still under
the §4 target of 40 KB, which is why MEM-22 goes ahead.

The runtime gain is about 27 KB on Home and 12 KB in a review, and the largest
block on Home doubles. A clip (39.8 KB free, 20.3 KB block) now fits in a review
with Wi-Fi up without borrowing the canvas. The review batch (58 KB, Track C)
is the next lever: the largest block in a review is still under 24 KB.

### 2.3 MEM-02 custom core (2026-11-20, host measurements, B)

Setup: `cardputer-adv` on pioarduino 55.03.311 (Arduino 3.3.11, IDF 5.5.5), PlatformIO
Core 6.1.19 (the CI pin). `[mem_tuned]` in `firmware/platformio.ini`. The effective
values were read from the generated `firmware/sdkconfig.cardputer-adv`, and each
was checked against its default.

**Effective settings** (one line each: why)

| Setting | Effective | Why |
|---|---|---|
| `CONFIG_MBEDTLS_ASYMMETRIC_CONTENT_LEN=y`, `SSL_IN_CONTENT_LEN=16384`, `SSL_OUT_CONTENT_LEN=4096` | yes | Output records are small requests; input keeps 16 KB servers may send. IDF estimate −12.3 KB per connection (E, runtime). |
| `CONFIG_WL_SECTOR_SIZE_512=y`, `CONFIG_WL_SECTOR_SIZE_4096=n` | yes | `WL_SECTOR_SIZE` is a Kconfig choice; `CONFIG_WL_SECTOR_SIZE=512` alone stayed at 4096 (the base template's `_4096=y` line came after the custom lines). `ffconf.h` takes `FF_MAX_SS = max(512, WL)`, so this fixes the FatFs buffers at 512 (per `FIL`, FATFS: −3.5 KB each, E, runtime). Needs `-D_MAX_SS=512` (below). No FFat or wear-levelled partition is used. |
| `CONFIG_ESP_WIFI_IRAM_OPT=n`, `RX_IRAM_OPT=n`, `EXTRA_IRAM_OPT=n` | yes | Wrapper hot paths go to flash; the freed SRAM goes to the heap. Only 1.6 KB moved (see analysis); the Wi-Fi blobs keep their IRAM. |
| `CONFIG_ESP_WIFI_CSI_ENABLED=n`, `CONFIG_ESP_WIFI_FTM_ENABLE=n` | yes | Unused. Arduino's `initiateFTM()` is not guarded by the option, but the link succeeded. |
| `CONFIG_ESP_WIFI_MGMT_SBUF_NUM=16` | yes | Management frame buffers, 32 → 16. Not overridden by Arduino. |
| `CONFIG_ESP_WIFI_DYNAMIC_RX_BUFFER_NUM=16` | **not applied, left out** | Arduino overrides `dynamic_rx_buf_num = 32` (and `dynamic_tx_buf_num = 32`) in `WiFiGeneric.cpp:280-287` at `wifiLowLevelInit`. The Kconfig value has no effect. A framework patch would be needed; not done. |
| `CONFIG_ESP_TIMER_TASK_STACK_SIZE=4096`, `CONFIG_FREERTOS_TIMER_TASK_STACK_DEPTH=2560` | yes | The same high-water measurements as the paperdiy reader (esp_timer under 1 KB of 8 KB; timer service under 1 KB of 4 KB). These are runtime heap, not static. |
| `CONFIG_ARDUINO_SELECTIVE_COMPILATION=y` + 23 wrappers `=n` | yes | Disabled only where `firmware/src` and the M5Unified/M5GFX sources (not examples) do not include the library: ArduinoOTA, BLE, BluetoothSerial, DNSServer, EEPROM, ESPmDNS, ESP_SR, ESP_Video, Ethernet, FFat, HTTPClient, Insights, Matter, NetBIOS, OpenThread, PPP, RainMaker, SD_MMC, SPIFFS, SimpleBLE, Ticker, WiFiProv, Zigbee. Kept: SD, LittleFS, FS, WiFi, WiFiClientSecure, WebServer, Update, Preferences, SPI, Wire (M5GFX's ESP32 platform includes SPI and Wire). |
| `CONFIG_BT_ENABLED=y` | yes | BT-01 plans a BLE keyboard. The Arduino BLE and SimpleBLE wrappers are off; NimBLE-Arduino does not need them. |
| `custom_component_remove`: insights, rainmaker, diagnostics, diag_data_store, cbor, zboss-lib, zigbee-lib, esp-sr | removed | Cloud and Zigbee components the framework lists in `idf_component.yml`. esp-sr is S3-only and unused. |
| Core dumps, IPv4 | unchanged | Prebuilt values (`ESP_COREDUMP_ENABLE=y`). |
| `CONFIG_LWIP_IPV6` (kept `y`), `CONFIG_MBEDTLS_DYNAMIC_BUFFER` (kept unset) | optional, not enabled | IPv6 off: about 1.3 KB (E, not measured). Dynamic buffers allocate the SSL record buffers only while a connection is active, so they reclaim the full record buffers between connections. Known link trouble on pioarduino (§3, MEM-02). Commented in the ini. |

**Build settings that are not sdkconfig** (each needed for this build):
- `-D_MAX_SS=512` (cardputer envs): with a fixed 512-byte FatFs there is no
  `FATFS::ssize` field, and Arduino's `SD.cpp` reads it unless `_MAX_SS` is 512.
- `build_src_flags = -Isrc` instead of `build_flags`: as a build flag, `-Isrc` reached
  the managed libsodium component, where `#include "version.h"` matched
  `src/Version.h` on macOS's case-insensitive filesystem.
- `pre:scripts/patch_pioarduino_cache.py` (copied from paperdiy-reader; its cache
  check is what keeps the global core from being reused for the wrong env).
- PlatformIO Core **6.1.19**. PlatformIO 6.2.0 fails at the link with
  `No module named 'SCons.Tool.FortranCommon'`. Core 6.2 loads its own SCons from a
  `site-packages` path, and the platform's `penv_setup.py` removes that path
  from `sys.path`. Not a CMake issue: the bundled CMake 4.0.3 configured fine.

**Numbers** (`cardputer-adv` release, MEM-01 prebuilt → MEM-02):

| | MEM-01 | MEM-02 | Δ |
|---|---:|---:|---:|
| Flash image (B) | 1,786,927 | 1,774,559 | −12,368 |
| Static RAM, `.data`+`.bss` (B) | 110,880 | 110,668 | −212 |
| `.iram0.text` (B) | 81,799 | 80,187 | −1,612 |
| `.dram0.dummy` (IRAM mirror, B) | 66,560 | 65,024 | −1,536 |
| `.dram0.data` / `.bss` (B) | 23,528 / 87,352 | 23,436 / 87,232 | −92 / −120 |
| Heap start, offset from `0x3FC88000` (B) | 177,440 | 175,696 | −1,744 |
| Flash `.flash.text` (B) | 1,387,008 | 1,377,180 | −9,828 |

Other envs: `cardputer-adv-dev` 1,864,643 B flash, 110,988 B static RAM; `-badapi`
1,857,731 B, 78,204 B (its 32 KB `gBodyBuffer` is dropped by the linker on the fail-API
path, so its RAM is not comparable). `paperdiy` stays on the prebuilt core: 1,874,187 B,
111,548 B (not re-baselined against MEM-01; its config path is unchanged). Native tests:
621 pass.

**Build times** (Apple silicon, 8+ cores): cold build of the core and firmware about
1 min 54 s; cached `cardputer-adv` 41 s; `-dev` 44 s; `-badapi` 49 s; `paperdiy`
1 min 43 s; switching back to `cardputer-adv` 2 min 22 s (rebuilds the core).

**IRAM and heap.** On the S3 the 512 KB internal SRAM is one physical pool. Code in
IRAM, static data, and the heap all come from it. The linker's `.dram0.dummy` reserves
in DRAM address space the bytes IRAM sections occupy, because the two aliases map the
same SRAM. Anything moved out of IRAM to flash therefore enlarges the heap. Here only
1.6 KB moved: the Wi-Fi blobs (`libnet80211`, `libpp`) are prebuilt with IRAM placement
and are not recompiled by the custom core, which rebuilds only IDF's wrapper sources.
So the 25–30 KB the paperdiy reader measured on the C3 does not appear here; the S3
heap gains 1.7 KB statically. The runtime gains come from the allocations, not the
linker: TLS record buffers (about 12 KB per connection), FatFs `FIL`/`FATFS` buffers
(the SD mount), the two task stacks, and the Wi-Fi buffer counts. None of these is in the
static numbers above.

**Pending on hardware (parent).** Repeat §5 points 1–7 on the MEM-02 image and compare
with MEM-01 §2.2. Check in particular:
- `[sd] mounted … heap a -> b`: expect the mount to take noticeably less than the
  26.1 KB of MEM-01 (FatFs buffers at 512).
- `[http] before/after` at the first TLS connect: expect about 12 KB more free per
  connection.
- Boot heap after the boot sync (`hh`): the 80,972 B / 31,732 B baseline.
- A clip playing (`[audio] alloc … heap a/b after`) and Wi-Fi throughput during an OTA
  download (IRAM_OPT=n costs some throughput).
- Any `ESP_WIFI` or FatFs misbehaviour, and that Bluetooth and core dumps behave as before.

### 2.1 Where the memory goes

**Static DRAM, 108.9 KB (B).** Our code 58.6 KB, Wi-Fi libs 14.8 KB, IDF/lwIP/
mbedTLS/FreeRTOS 11.3 KB, unresolved SDK 8.3 KB, unnamed `.data` 10.3 KB,
M5Unified/M5GFX 3.1 KB. Ours:

| Symbol | Bytes | Note |
|---|---:|---|
| `WkClient gBodyBuffer` | 32,768 | whole-body HTTP buffer for JSON pages (`WkClient.cpp:24`) |
| `gAppState` | 11,908 | includes two `std::mt19937` (~2.5 KB each) in the review and lesson `ReviewQueue`s |
| `uploadSdFile()::buf` | 8,192 | dev serial upload, compiled into the release |
| `AudioQueue gQueue` | 3,272 | 24 × 136 B URL slots |
| `dumpCanvas()::line` | 978 | dev screenshot, compiled into the release |

**Review batch, 57.8 KB (M; split E).** `Subject` is 384 B inline on xtensa;
the 49-subject array is 18.8 KB, the 20 review subjects' strings/vectors about
23 KB, the **29 component subjects about 19 KB in total** (they only feed the Tab card),
assignments and queue about 2 KB, block overhead the rest. Detail-only fields
(mnemonics, context sentences, parts of speech, related ids) are about 12 KB of
it. `Subject::audios` (all clip structs and URLs) is never cleared after the URLs
are chosen: 3–7 KB on a fresh fetch.

**Wi-Fi, 52.8 KB joined (M).** Arduino forces dynamic TX (32), dynamic RX 32,
static RX 4, cache TX 4; CSI, FTM, AMPDU on; lwIP TCP window 5,760. The Wi-Fi
driver's hot paths are in IRAM (`CONFIG_ESP_WIFI_IRAM_OPT`), which on the S3
comes out of the same SRAM as the heap.

**Peripherals (B/E).** SD mount 23.3 KB, of which about 17.9 KB is FatFs
buffers sized for 4 KB sectors (`CONFIG_WL_SECTOR_SIZE=4096`) on a card that
uses 512-byte sectors: 1 `FATFS` + 4 `FIL` × 3,584 B wasted. The speaker task and
I2S DMA hold about 6.4 KB (E) for the whole session after the first sound
(`M5.Speaker.end()` is never called). The loop task stack is 24,576 B
(`main.cpp:15`), and its measured peak use is about 8.8 KB. Fixed task
stacks: esp_timer 8 KB, tcpip 4 KB, event 2 KB (prebuilt).

**Fragmentation (M/E).** Things allocated while TLS buffers are live outlive
them and split the heap: subject arrays (7.7 + 11.1 + 18.8 KB requests during a
fresh fetch), the DOM parse of `study_materials`/`review_statistics` (~20–25 KB
in ~100 blocks per 10-id page), vectors grown by `push_back` without `reserve`
(subjects, summary ids, audio index), Arduino `String` header reads (one
realloc per 16 chars). One full TLS handshake per downloaded clip (new
`WiFiClientSecure`, `Connection: close`) and per OTA request. The 11 PEM roots
in `RootCerts.h` are parsed before the record buffers on every handshake.

## 3. Tasks

Savings are free heap gained (static savings count fully). "Peak" means the
transient maximum during a flow, not steady state.

### Track A — platform (biggest lever)

| ID | Task | Saving | Risk | Depends |
|---|---|---|---|---|
| MEM-01 | **Arduino 3 migration, phase 1.** pioarduino `55.03.311` (Arduino 3.3.11, IDF 5.5.5, as the owner's paperdiy-reader), prebuilt libs, M5Unified `96576a1` (0.3.0) and M5GFX 0.3.0 pinned, code fixed for IDF 5/mbedTLS 3. The firmware builds with the framework's gnu++2b (gnu++17 linked part of Matter: +560 KB flash, +20 KB RAM). **Done 2026-11-20, owner-verified** (orientation, keyboard, sync, reviews, R audio). Costs ~20 KB of heap against 2.0.17 (§2.2). | baseline only (−20 KB vs 2.0.17) | OTA from 0.2.x breaks (accepted) | — |
| MEM-02 | **Done 2026-11-20; device-measured (§2.4).** `custom_sdkconfig` for memory (§2.3; the PlatformIO Core 6.1.19 pin, not a CMake pin, is what macOS needed). Candidates, each A/B measured: `CONFIG_MBEDTLS_ASYMMETRIC_CONTENT_LEN=y` + `SSL_OUT_CONTENT_LEN=4096` (−12.3 KB per connection; IN stays 16384); `CONFIG_WL_SECTOR_SIZE=512` (−~17.9 KB SD mount); `CONFIG_ESP_WIFI_IRAM_OPT=n`, `CONFIG_ESP_WIFI_RX_IRAM_OPT=n` (paperdiy-reader measured ~25–30 KB on the C3; on the S3 the freed IRAM also returns to DRAM, to measure); `CONFIG_ESP_WIFI_CSI_ENABLED=n`, `CONFIG_ESP_WIFI_FTM_ENABLE=n` (−~2.8 KB static); dynamic RX 32→16 and `MGMT_SBUF_NUM` 32→16 (peak); `CONFIG_ESP_TIMER_TASK_STACK_SIZE=4096`, `CONFIG_FREERTOS_TIMER_TASK_STACK_DEPTH=2560` (−~5.5 KB); `CONFIG_ARDUINO_SELECTIVE_COMPILATION` for unused wrappers. Keep BT (BT-01 plans a BLE keyboard), keep core dumps unless space is short, keep IPv4 only if IPv6 is off without side effects (−~1.3 KB, measure). Optional: `CONFIG_MBEDTLS_DYNAMIC_BUFFER=y` (known link trouble on pioarduino; try last). | **Static −12.4 KB flash, heap start −1.7 KB (B); on the device +27 KB free and a 61 KB largest block on Home, +12 KB in a review, SD mount −17.9 KB, TLS −12.8 KB per connection (M, §2.4).** | med: build time and CI, Wi-Fi throughput (OTA download time), one-time setup | MEM-01 |
| MEM-03 | **Status 2026-12-11: built on `spec/MEM-03-pioarduino-313`, not merged; heap neutral on the device; the 0.9 s TLS slowdown seen on 2026-12-10 was the open serial monitor (3.3.13's HWCDC interrupts on every IN token), with the port closed it matches 3.3.11 (`docs/hardware.md`). Merge after v0.3.0.** **Arduino 3.3.13 bump: pioarduino 55.03.311 to 55.03.313.** Bump every `platform =` line in `firmware/platformio.ini` (the two pioarduino lines, `:125` and `:190`) and the copy in `firmware/scripts/patch_pioarduino_cache.py`. Its header says to keep it in step with paperdiy-reader, which also pins 55.03.311: bump that repo in the same change (outside this repo). Upstream: 55.03.312 (Arduino 3.3.12, 2026-09-18) includes the WebServer hardening (arduino-esp32 #12794; the setup portal uses WebServer) and the HTTPUpdateServer CMake fix (#12786); 55.03.312-1 the SCons 4.11.1 verbose-compile fix; 55.03.313 (Arduino 3.3.13, 2026-11-17) the USB FAT register fix for IDF 6+, new boards and the `pioarduino-build.py` fix for SCons 4.11.1 (#12922). On 2026-11-17 pioarduino also landed 3c4b8fe "Remove Arduino framework patching logic", which may change what `patch_pioarduino_cache.py` patches. Steps: bump the pins; run `python3 firmware/scripts/patch_pioarduino_cache.py --self-test` and check that the patch still matches the new builder; rebuild the custom core (`[mem_tuned]`, §2.3); native tests; all Cardputer and PaperDIY builds; re-measure the §5 points against §2.4; check `.github/workflows/*.yml` and `firmware/scripts/pin_penv_core.py` (PlatformIO Core 6.1.19; optionally test whether 6.2 now links). Out of scope: 61.04.00 (2026-11-19, Arduino 4.0.0 on IDF 6.1.1), a separate later evaluation. Arduino 4.0 refactors BT Classic and BLE (arduino-esp32 #12564), which matters for BT-01. Risk low–med. Depends on MEM-02. | none expected; §2.4 numbers must not regress | low–med | MEM-02 |

### Track B — quick code wins (any platform)

| ID | Task | Saving | Risk |
|---|---|---|---|
| MEM-10 | Put `uploadSdFile`'s 8 KB buffer and `dumpCanvas`'s line buffer behind `KANIKEY_DEV` (or allocate on use). Check first whether release serial `up`/`p` are needed for field recovery. | 9,170 B static | low |
| MEM-11 | Replace the two `std::mt19937` in `ReviewQueue` with a 4-byte xorshift32 (as `wk/IdSample.cpp`); keep deterministic tests by seed. | ~4,990 B static | low–med |
| MEM-12 | Loop stack 24,576 → 16,384 (`main.cpp:15`) after checking the high-water mark from `h` across a lesson fetch, an OTA install and a full sync; keep ≥4 KB margin. | 8,192 B | low–med |
| MEM-13 | Clear `Subject::audios` once `audioUrl[]` is chosen (one line in `AudioPlan.cpp`/the parsers). | 3–7 KB on a fresh fetch | none |
| MEM-14 | SD `max_files` 4 → 3 (`CacheController.cpp:442`): steady state holds font pack + radical pack + one clip. | 4,136 B | low–med |
| MEM-15 | Speaker: `M5.Speaker.end()` after ~2 s idle (no clip, no cue), and `dma_buf_count` 8→4 / `dma_buf_len` 256→128 via `M5.Speaker.config()`. Listen for clicks and first-sound latency. | ~6.4 KB idle; ~3.6 KB while on (E) | med |
| MEM-16 | Playback set: minimp3 `MAX_FREE_FORMAT_FRAME_SIZE` 2,304 → 1,440, file window 4,096 → 2,880, half-frame PCM buffers (576 samples). Drops the clip set from 31.6 KB to ~27.2 KB and its largest piece stays 15.4 KB. | ~4.4 KB per clip | low–med |
| MEM-17 | `std::move` instead of copies when applying study materials; read HTTP header lines into a fixed `char[]` instead of `String`. | 1–2 KB peak; fewer reallocs | low |
| MEM-18 | `reserve` in the subject and summary parsers and for the audio index (`gAudio.entries`) from known counts. | fragmentation (no bytes) | low |

#### Track B status (2026-11-20, host build, hardware pending)

Native tests: 633 pass (621 before, +12 in `test/test_wk/test_mem.cpp`). No
existing expected order changed: the ReviewQueue and IdSample tests check
permutations, seed determinism and the fixed `sampleIds` golden order, which
the xorshift keeps.

| ID | Status | Change (file) | Saving |
|---|---|---|---|
| MEM-10 | done | `app/DevConsole.cpp`: `uploadSdFile` takes its 2 KiB transfer block on use, and `dumpCanvas` its row buffer (978 B at 240 px), both `heap_caps_malloc` with RAII free. Both stay in the release; a short heap logs `[up]`/`[shot]` and writes nothing. The remaining `static` in the file is `kSeeds`, inside the dev block. | −9,170 B static (B, exact: 8,192 + 978) |
| MEM-11 | done | `wk/Xorshift.h` (new): 4-byte `Xorshift32`, a UniformRandomBitGenerator for `std::shuffle`. `IdSample.cpp` and `ReviewQueue` (member and the Random-order shuffle) use it. | −4,982 B static (B; the residual of two 2,504 B `mt19937`); the 2.5 KB stack local in `selectDueSubjectIds` is gone (B) |
| MEM-12 | done | `main.cpp`: loop stack 16,384 (comment updated). `platform/Ota.cpp`: the two 4 KB copy blocks are on the heap, taken inside the request callback after TLS is up (before `Update.begin`); a failed allocation logs and fails with `WriteFailed`. README line updated. | 8,192 B more heap at boot (E: the task stack; B) |
| MEM-13 | done | `wk/AudioPlan.cpp` `audioChooseSubjectUrls` releases `audios` (capacity too) on every path; both parsers call it right before the push. Grep: nothing reads `audios` afterwards. `test_wk.cpp` (`test_subject_audio_parse`) now asserts the release; the clip-field checks (voice, pronunciation) are no longer visible after the parse. | 3–7 KB per fresh fetch (E) |
| MEM-14 | **skipped** | — | — |
| MEM-15 | done, device check pending | `platform/SpeakerPower.*` (new): `kIdleMs = 3000`; `wake()` before a cue step (`Sound.cpp`) and before a clip (`AudioPlayer.cpp`); `tick()` after `soundTick` in `App::loop`. `board/BoardCardputerAdv.cpp`: `dma_buf_count 4`, `dma_buf_len 128`, read-modify-write after `M5.begin`. Logs `[audio] speaker on` / `off`. | DMA ring 2,048 → 512 B (B, from the config); about 6.4 KB released while idle (E) |
| MEM-16 | done, half-frame PCM skipped | `audio/Minimp3.cpp`: `MAX_FREE_FORMAT_FRAME_SIZE` 1,440, with a `static_assert` against `kk::audio::kMp3MaxFrameBytes` (`Minimp3.h`). `platform/AudioPlayer.cpp`: `kMinFrameWindow` = 1,440, `kFileBytes` = 2,880. `test_audio_heap_admission_rule` updated to the new sizes. Half-frame PCM skipped: minimp3 writes a whole 1,152-sample frame per call, so the half buffers would need carry-over state across loop ticks. | per clip: scratch 16,240 → 15,376 (raw sizeof 15,372, checked in the object: 12 + 0x3C00), window 4,096 → 2,880; set 31,616 → 29,536 B (B). The free-format search stops at 1,440 (standard streams top out there). |
| MEM-17 | done | `wk/StudyMaterial.cpp`: `applyStudyMaterials` takes the materials non-const and moves the notes and synonyms out (each material is used once). `wk/HeaderLine.*` (new): a fixed 256-byte line with the old checks (lower-case, prefix, token, number). `platform/WkClient.cpp` reads the status and header lines into it, with the old first-byte deadline and gap timeout (`min(timeout, 5 s)`); bytes past 256 are read and dropped so the stream stays in step. | no static bytes; no String reallocs per header line (E); 2 × 260 B on the stack in `performRequest` |
| MEM-18 | done, summary skipped | `wk/SubjectParser.cpp`: `parseSubjectsStream(…, reserveHint)`, reserve capped at 64 subjects (384 B each); `platform/WkJson.*`: `wkGetSubjectsRetry(…, reserveHint)`; review and lesson subject pages pass the id count. The DOM parser already reserved `data->size()`. `wk/AudioIndex.cpp`: reserve `count + 8`, capped at 2,000 (the index's own maximum). Summary buckets skipped: their id counts are not in the JSON before the arrays are streamed. | fragmentation (no bytes) |

**Static RAM (`.dram0.data` + `.dram0.bss`, `xtensa-esp32s3-elf-size`):**

| Build | MEM-02 (§2.3) | Track B | Δ |
|---|---:|---:|---:|
| `cardputer-adv` | 110,668 | 96,516 | −14,152 |
| `cardputer-adv-dev` | 110,988 | 96,836 | −14,152 |
| `cardputer-adv-badapi` | 78,204 | 64,044 | −14,160 (not a like-for-like: its 32 KB `gBodyBuffer` is dropped on the fail-API path, as in §2.3) |

**Flash (PlatformIO "Flash used"):** release 1,774,559 → 1,773,791 (−768);
dev 1,864,643 → 1,863,207 (−1,436); badapi 1,857,731 → 1,856,555 (−1,176). The
before numbers are the §2.3 figures; the same PlatformIO line was used for the
after numbers.

**Stack, MEM-12.** Measured before this change on the device under Arduino 3:
high-water 19,356 B free of 24,576 after boot and sync (about 5.2 KB used; the
earlier peak estimate was 8.8 KB, §2.1). The largest stack users left, from a
grep of the local arrays in `src/` (fixed-size locals and the parser members):
`GlyphPack::openPath` CRC buffer 1,024 B; asset upload buffer 1,024 B
(`DevConsole.cpp`, Wi-Fi upload); manifest read buffer 512 B (`Ota.cpp`); the
Wi-Fi scan's 32 `WifiNetwork` (36 B each, 1.2 KB, `WifiSetupController.cpp`);
the Minimp3 locals (under 1 KB; the 2.3 KB `maindata` is in the heap scratch);
the two HeaderLines (520 B) in `performRequest`. The grep found nothing else at
or over 2 KB. `h` after a lesson fetch and an OTA check is the proof for 16 KB.

**Device checks (parent):**
- MEM-15: `[audio] speaker off` after a clip or cue, and `on` before the next; clicks or a cut at the start of a clip or cue (the DMA ring is 512 B now); the first-sound latency after an idle period.
- MEM-16: a clip with a 6.4 KB ID3 tag (`skipped a 6400 B ID3 tag`), a stereo clip, and a clip with a 2,880-byte window (`[audio] alloc 29536…`). Check the `[audio] play` lines for frame errors.
- MEM-12: `h` stack high-water after a lesson fetch and after an OTA check (the copy blocks are on the heap now).
- MEM-10: `up <bytes> <path>` and `p` on the serial line.
- MEM-17: an HTTP session end to end (headers parsed: `Content-Length`, chunked, keep-alive, rate-limit) on the review and lesson fetch.

### Track C — batch structure

| ID | Task | Saving | Risk |
|---|---|---|---|
| MEM-20 | **Done 2026-11-20; device-measured with the rest of main on 2026-12-10 (§2.4, last column).** **Components out of the review batch.** Each component is a fixed 48 B `SubjectRef` (id, type, 12 B characters, 28 B meaning; `wk/SubjectRef.*`, no heap) in `ReviewBatch::components`, instead of a full `Subject`. Fresh fetch: components are fetched in pages of 3 and converted per page, and the reviewed subjects reserve at their id count (20 × 384 B); the 11.1 KB and 18.8 KB array requests are gone. KKCS v14 appends the records after the subjects. The Tab components page reads the full subject if the session has one, else the record. | Estimated ~17.5 KB resident (19 KB less 1.4 KB of records); largest request under TLS 18.8 → 7.7 KB (the 20-subject array); component requests 11.1 KB → 1.4 KB. | med |
| MEM-21 | **Done (host build); device 2026-11-22: a manual sync logged `[critical] page 1: 8 statistics (complete)`; this account cannot reach a truncated page (native tests only).** `wk/StudyMaterial.cpp`, `wk/ReviewStatistics.cpp`: `parseStudyMaterialsStream`, `parseReviewStatisticsStream` (a record counts once it closes; `pages.next_url` seen anywhere; a body cut mid-record keeps its complete records); `platform/WkJson.*`: `wkGetStudyMaterialsRetry`, `wkGetReviewStatisticsRetry(…, acceptPartial)`. `fetchCriticalStatistics` continues a truncated page after its last complete id, without retrying it; the 10-request cap is logged. The `reserve` parameter already exists as `wkGetSubjectsRetry(…, reserveHint)` (MEM-18), so nothing was added for it. | 15–25 KB peak per page; ~100 blocks | med |
| MEM-22 | **Done 2026-12-11; device-checked the same day (`docs/hardware.md`, integ/2026-12-11): +24 KB released after a fresh fetch, review question 102,648 free (was 86,168), detail read from the card on demand; the v14 refusal line was not captured.** **Detail-only fields out of the resident `Subject`.** `SubjectDetail` (`wk/Types.h`: meaning/reading mnemonic, parts of speech, context sentences, similar and amalgamation ids) hangs off `Subject::detail`, a `shared_ptr` that is null for a batch loaded from the card and for a fetched batch once its cache is saved (`saveSubjectCache` drops it after a good save). `sizeof(Subject)` 384 → 296 B on the device (the detail was 96 B; the pointer is 8 B; the hints stay because the feedback line shows them after every wrong answer, which is why this is 20 B above the 276 B first estimated). KKCS v15 writes the detail records in a section at the end of the payload with an offset table (`u32` id, offset, length, crc per subject; the section offset is the payload's last `u32`), so `readSubjectDetail()` reads one record with a few small reads. `subjectDetailFor()` (`ReviewController`) gives the card its detail: resident copy, else the batch file, else the subject catalog, else a one-subject fetch when Wi-Fi is up (also stored in the catalog); offline the card copy serves it. One detail is kept for the open Tab card and released when it closes or the review ends. Lessons and practice/critical subjects are fetched or read from the catalog whole and keep their detail resident (`buildLessonPages(subject, detail, components)`). A v14 file is refused (batch fetched again), never misread. Format: `docs/api-sync.md` §7.2. To measure: `[cache] detail released for N subjects, heap A -> B free` after a fresh fetch, `h` after loading a 20-subject batch from the card against the 2026-12-10 main image (86–92 KB free, 32–39 KB largest block), `[detail] subject … from batch file` on Tab/`D`. | ~12 KB + 96 B × N headroom for a 20-subject batch (mnemonics are the bulk); measured gain pending | high |
| MEM-23 | **Deferred (2026-12-11), after v0.3.0.** With MEM-22/31/32 a review question has 102,648 B free with Wi-Fi up (136,380 after the idle-off) and a 38,900 B largest block, against the 70 KB / 40 KB target (§4); TLS and clips ran in reviews on the device. Revisit only if a handshake or clip allocation fails in a review. Smaller `gBodyBuffer` (32 KB static): every JSON page parsed in streaming from the socket, so the body buffer shrinks to a few KB. Needs MEM-21 and response-size data first (log the largest bodies). | up to ~28 KB static | high |
| MEM-24 | **Deferred (2026-12-11), after v0.3.0.** With MEM-22/31/32 a review question has 102,648 B free with Wi-Fi up (136,380 after the idle-off) and a 38,900 B largest block, against the 70 KB / 40 KB target (§4); TLS and clips ran in reviews on the device. Revisit only if a handshake or clip allocation fails in a review. One string arena per batch instead of ~450 small blocks (after MEM-20/22). | ~5–6 KB overhead + fragmentation | high |

### Track D — network behaviour

| ID | Task | Saving | Risk |
|---|---|---|---|
| MEM-30 | **Audio inline drain done; device 2026-11-22: 5 lesson clips with 1 handshake and 4 reuses (`burst: 5 clips, 1 handshakes, 0 reconnects`), 804 then 436–560 ms per clip; OTA: not done, the manifest and the image are separate HTTPS requests with their own connections, and the image URL is absolute and may sit on another host than the manifest (GitHub redirects to the asset host), so a keep-alive OTA sequence needs a per-host design first.** One TLS connection per audio drain (HTTP/1.1 keep-alive, `Content-Length`), and per OTA download sequence, instead of a handshake per clip/request. | N−1 handshake peaks per drain | low |
| MEM-31 | **Done (2026-12-10; device-checked the same day).** Per-host CA subsets (`wk/CaPolicy`, `platform/TlsCa.h`, `kWaniKaniCaPem` and `kGitHubCaPem` in `platform/RootCerts.h`): `*.wanikani.com` parses 3 roots (GTS Root R1, R4, Amazon Root CA 1), `github.com` and `*.githubusercontent.com` parse 6 (Sectigo E46 and R46, USERTrust ECC and RSA, ISRG Root X1 and X2), any other host (custom catalog URL) the full 11-root `kRootCaPem`, which is also the fallback. A subset that fails certificate verification retries that connection once with the full set and logs `[tls] ca fallback host=<host>`; other connect errors do not retry. The IDF bundle is not used (policy). Device check (2026-12-10, `docs/hardware.md`): no `[tls] ca fallback` on a 35-request sync, the GitHub OTA check or 16 clips; on the same 17-request manual sync against the pre-MEM-31 image, the minimum free heap rose from 70,160 to 87,360 B and the largest block after the first handshake from 34,804 to 53,236 B, with the steady free heap unchanged. | most of the transient CA parse per handshake (full set ~16 KB of internal heap) | low–med |
| MEM-32 | **Done 2026-12-11; device-checked the same day (`docs/hardware.md`, integ/2026-12-11): idle off at 60/30 s, fast rejoin 1.7 s against 2.3–2.4 s, send after an idle off; `[wifi] off before light sleep` seen on 2026-12-11 (idle 60 s blank, then light sleep with the link already off, before the 60 s idle off; `off before deep sleep` not captured, the board stayed in deep sleep until a key).** The link goes off after an idle timeout counted from the last network use (60 s on Home, 30 s on a review/lesson screen; constants in `wk/WifiPolicy.h`), never while a sync job, WkClient session, audio burst, send loop, OTA, portal or asset server is active; before every off (idle, light and deep sleep) the WkClient clients are closed (`wkResetClients()`). A request with the link down rejoins through a hook. Rejoin tries the stored channel/BSSID first (RTC memory, `[wifi] fast rejoin ch N ok\|failed`), then the scan join. Reasoning in docs/decisions.md 2026-12-11. **To measure:** free heap and largest block during a review with the link off after 30 s (expect the Wi-Fi-off figures, 86-92 KB), the join time with a fast rejoin against ~2.3 s, the log lines above, and that a review sent at the end of the session rejoins and posts. | total free (not the largest block) and power | med |
| MEM-33 | **Done; device 2026-11-22: the first join keeps ~19 KB after `WIFI_OFF` (183,828 → 164,864 free); `wloop 3` then loses ~32 B per cycle with the largest block steady at 86,004 (docs/hardware.md).** Measurement hooks (dev): heap free/largest right before each TLS `connect` (after the canvas release), and around `WiFi.mode(WIFI_STA)`/`begin`/connected/off; `wloop [n]` repeats the join/off cycle (default 3) and prints the figures per cycle. Tags and usage in dev-tools §2.6. | data for MEM-02/32 | none |

### Not recommended

- 4 bpp palette canvas (16.2 KB): the UI uses 19 colour roles and anti-aliased
  glyph text needs 16 levels per colour pair.
- Two half-height canvas strips (16.1 KB): no origin shift in M5GFX; every draw
  twice.
- TLS `max_fragment_length`: deprecated, server support unknown, and it does
  not shrink fixed-size buffers.
- Patching the Arduino Wi-Fi library to free netifs and the event loop on
  `WIFI_OFF`.

## 4. Order

1. MEM-01 (running), flash and smoke on the device; record the §2 table again
   on Arduino 3 as the new baseline (`hh` at the same points).
2. MEM-33, then MEM-02 one group at a time (TLS, SD sector, Wi-Fi IRAM/buffers,
   task stacks), measuring each against the baseline.
3. MEM-03 (pioarduino 55.03.313) once MEM-02 is device-measured, before Track B,
   so that Track B is measured on the final core. Repeat §5 points 1–7.
4. Track B in one or two batches (each item is small and independent).
5. MEM-20 and MEM-21, then MEM-30/31/32.
6. MEM-22/23/24 only if the review with Wi-Fi up still has less than ~70 KB
   free with a 40 KB block after the above.

Target after steps 1–5: a review with Wi-Fi up keeps at least one 40 KB block
and ~70 KB free, so TLS (≤ 21 KB with MEM-02) and a clip (27 KB with MEM-16)
can both run without borrowing the canvas.

Status 2026-12-11 (integ image, `docs/hardware.md`): 102,648 B free and a
38,900 B largest block on a review question with Wi-Fi up. The free-heap target
is met; the largest block is 1.1 KB short. MEM-23/24 are deferred (Track C).

## 5. Measuring

Use the dev `hh` (free, largest, fragmented %, free/allocated blocks) and `h`
(free, largest, minimum, loop stack high-water mark) at fixed points:

1. Home after boot, no Wi-Fi.
2. Home after the boot sync.
3. Review question after a batch loaded from the card.
4. Same review after a fresh fetch (`H`, Enter).
5. Review feedback with Wi-Fi joined and idle.
6. During a clip (`[audio] alloc … heap a/b after`).
7. Home after End session and the clip drain.

and read the `[sd] mounted … heap a -> b` and `[http] before/after` lines.
`heap_caps_dump` over USB trips the interrupt watchdog: do not use it.
