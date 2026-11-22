#pragma once
// MEM-30 audio keep-alive, pure rules. Inside one inline drain (a burst) the
// clips of one host share one TLS connection: this decides when a clip may reuse
// it, classifies the response headers (HTTP/1.0 or 1.1, Connection, chunked,
// Content-Length) and gives the heap rule for a clip that reuses a live
// connection. No Arduino headers, so the native tests cover them.
#include <cstddef>
#include <cstdint>

namespace kk {

// Heap a reused clip download needs: the chunk buffer it reads into (4 KB, as
// AUD-02), one 512 B sector window for the open SD file (the card's sector size,
// CONFIG_WL_SECTOR_SIZE=512 in the MEM-02 core), and a 4 KB margin for the
// caller's own allocations and fragmentation. No handshake runs, so the
// 28 KB largest block and 60 KB total of kAudioDrainMinLargest/kAudioDrainMinFree
// are not needed: the live connection already holds the TLS buffers, and that
// is why the old rule would stop the drain early after one clip.
inline constexpr size_t kAudioClipChunkBytes = 4096;
inline constexpr size_t kAudioSdWindowBytes = 512;
inline constexpr size_t kAudioReuseMarginBytes = 4096;
inline constexpr size_t kAudioReuseMinBytes =
    kAudioClipChunkBytes + kAudioSdWindowBytes + kAudioReuseMarginBytes;  // 8704 B

struct AudioReuseState {
    bool burstActive = false;  // an inline drain holds a burst
    bool sameHost = false;     // the clip's host is the open connection's host
    bool connected = false;    // the socket is still up
    bool keepAlive = false;    // the last clip's response allowed reuse
};

// True when the clip may skip the handshake: every condition holds.
bool audioCanReuseConnection(const AudioReuseState& s);

// The heap rule for a clip that reuses a live connection: both the largest
// block and the total free must cover kAudioReuseMinBytes.
bool audioReuseHeapOk(size_t largestFree, size_t totalFree);

// What the response headers say about the connection and the body.
struct AudioClipHeaders {
    int code = 0;               // status code, 0 until a status line is parsed
    bool http11 = false;        // status line is HTTP/1.1
    bool connectionClose = false;
    bool connectionKeepAlive = false;
    bool chunked = false;
    long contentLength = -1;    // -1 when absent
};

// Parses "HTTP/1.x NNN reason" (any case of the protocol name is not accepted:
// the server sends it upper case). False when the line is not a status line.
bool audioParseStatusLine(const char* line, AudioClipHeaders* out);

// Adds one header line (for example "CONTENT-length: 12"). Names and values are
// compared case-insensitively. Lines that are not kept are ignored.
void audioAddClipHeader(const char* line, AudioClipHeaders* out);

// True when the connection may serve another request after this body: HTTP/1.1
// and no "Connection: close". Checked after the body is read in full.
bool audioClipKeepAlive(const AudioClipHeaders& h);

// Whether the body can be read as exactly Content-Length bytes.
enum class AudioClipFraming : uint8_t {
    Ok,         // 200, Content-Length in 1..maxBytes, not chunked
    Status,     // not 200
    Chunked,    // Transfer-Encoding: chunked, not supported here
    NoLength,   // Content-Length missing or 0
    TooLarge,   // Content-Length above maxBytes
};
AudioClipFraming audioClipFraming(const AudioClipHeaders& h, size_t maxBytes);

}  // namespace kk
