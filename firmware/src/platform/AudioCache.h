#pragma once
// Account-scoped vocabulary audio cache on the microSD:
// /kanikey/audio/<subject>-<voice>.<mp3|ogg> plus index.bin.
#include <FS.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "wk/AudioIndex.h"
#include "wk/AudioPlan.h"
#include "wk/Types.h"

namespace kk {

bool audioCacheOpen(fs::FS& sd, uint32_t accountKey);

// True once after audioCacheOpen() created an empty clip cache (no usable index
// before: a first use, an account change or a version change). Reading it
// clears it. The app asks for a refill of the queue then.
bool audioCacheTakeCreated();

// AUD-02: true when the MP3 clip for this subject and voice is on the card
// (index entry and file). Call audioCacheOpen() first.
bool audioCacheHasMp3(fs::FS& sd, uint32_t subjectId, uint8_t voice);

// AUD-02 queue step: downloads one MP3 clip into the cache. Streams the body to
// the card in 4 KB chunks, drops a stale index entry for the same subject and
// voice, evicts to the 50 MB cap and rewrites the index. Returns the stored
// bytes, or 0 with `error` set. The caller checks the heap and the link first;
// `handshakeSec` bounds the TLS handshake. Call audioCacheOpen() first.
uint32_t audioCacheFetchClip(fs::FS& sd, uint32_t subjectId, uint8_t voice, const char* url,
                             uint32_t handshakeSec, std::string* error);

// MEM-30: a burst is one inline drain. Inside it, clips of the same host share one
// TLS connection (HTTP/1.1 keep-alive) instead of a handshake each. Bursts nest;
// the outermost end closes the connection and frees its client, and logs
// `[audio] burst: <k> clips, <h> handshakes, <r> reconnects`. Outside a burst
// every clip opens and closes its own connection, as before.
void audioCacheBeginBurst();
void audioCacheEndBurst();

// True while a burst is open. The app keeps the canvas released meanwhile and
// restores it once, after the burst (AppUi requestAfter()).
bool audioCacheBurstActive();

// True when the next audioCacheFetchClip() for this URL reuses the open
// connection. The heap rule for that clip is the smaller one (wk/AudioKeepAlive).
bool audioCacheWillReuse(const char* url);

// Ends the burst when it goes out of scope, so every return path closes it.
class AudioCacheBurst {
public:
    AudioCacheBurst() { audioCacheBeginBurst(); }
    ~AudioCacheBurst() { audioCacheEndBurst(); }
    AudioCacheBurst(const AudioCacheBurst&) = delete;
    AudioCacheBurst& operator=(const AudioCacheBurst&) = delete;
};
size_t audioCacheCount();
uint64_t audioCacheBytes();
void audioCacheClear(fs::FS& sd);

// AUD-03: the MP3-only selection for one subject. Call audioCacheOpen() first;
// a closed cache returns an applicable but unplayable plan.
AudioPlan audioCachePlan(uint32_t subjectId, SubjectType type, uint8_t voice);
// `/kanikey/audio/<subject>-<voice>.<ext>` for an index entry.
bool audioCachePath(const AudioEntry& entry, char* out, size_t n);

}  // namespace kk
