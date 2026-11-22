#include "wk/AudioKeepAlive.h"

#include "wk/HeaderLine.h"

namespace kk {

bool audioCanReuseConnection(const AudioReuseState& s) {
    return s.burstActive && s.sameHost && s.connected && s.keepAlive;
}

bool audioReuseHeapOk(size_t largestFree, size_t totalFree) {
    return largestFree >= kAudioReuseMinBytes && totalFree >= kAudioReuseMinBytes;
}

bool audioParseStatusLine(const char* line, AudioClipHeaders* out) {
    if (!line || !out) return false;
    HeaderLine text;
    for (const char* p = line; *p; ++p) text.push(*p);
    text.trim();
    if (!text.hasPrefix("HTTP/")) return false;
    out->http11 = text.hasPrefix("HTTP/1.1");
    // "HTTP/1.x NNN": the code follows the first space.
    const char* sp = nullptr;
    for (const char* p = text.c_str(); *p; ++p) {
        if (*p == ' ') {
            sp = p;
            break;
        }
    }
    out->code = sp ? static_cast<int>(text.valueFrom(static_cast<size_t>(sp + 1 - text.c_str())))
                   : 0;
    return true;
}

void audioAddClipHeader(const char* line, AudioClipHeaders* out) {
    if (!line || !out) return;
    HeaderLine text;
    for (const char* p = line; *p; ++p) text.push(*p);
    text.trim();
    text.toLower();
    if (text.hasPrefix("content-length:")) {
        out->contentLength = text.valueFrom(15);
    } else if (text.hasPrefix("transfer-encoding:")) {
        if (text.contains("chunked")) out->chunked = true;
    } else if (text.hasPrefix("connection:")) {
        if (text.contains("close")) out->connectionClose = true;
        if (text.contains("keep-alive")) out->connectionKeepAlive = true;
    }
}

bool audioClipKeepAlive(const AudioClipHeaders& h) {
    return h.http11 && !h.connectionClose;
}

AudioClipFraming audioClipFraming(const AudioClipHeaders& h, size_t maxBytes) {
    if (h.code != 200) return AudioClipFraming::Status;
    if (h.chunked) return AudioClipFraming::Chunked;
    if (h.contentLength <= 0) return AudioClipFraming::NoLength;
    if (static_cast<unsigned long>(h.contentLength) > maxBytes) return AudioClipFraming::TooLarge;
    return AudioClipFraming::Ok;
}

}  // namespace kk
