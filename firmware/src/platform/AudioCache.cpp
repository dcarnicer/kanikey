#include "platform/AudioCache.h"

#include <Arduino.h>
#include <WiFiClientSecure.h>
#include <esp_heap_caps.h>

#include <algorithm>
#include <cstring>
#include <ctime>
#include <new>

#include "Version.h"
#include "platform/HeapMark.h"
#include "platform/RootCerts.h"
#include "platform/StateFs.h"
#include "wk/AudioKeepAlive.h"
#include "wk/Crc32.h"

namespace kk {

namespace {
constexpr const char* kDir = "/kanikey/audio";
constexpr const char* kIndexPath = "/kanikey/audio/index.bin";
constexpr const char* kIndexTmp = "/kanikey/audio/index.tmp";
constexpr size_t kMaxClipBytes = 5u * 1024u * 1024u;

struct AudioState {
    bool open = false;
    uint32_t accountKey = 0;
    uint32_t savedAt = 0;
    std::vector<AudioEntry> entries;
    uint64_t bytes = 0;
};

AudioState gAudio;
bool gCreatedPending = false;  // set by a fresh cache, read once by audioCacheTakeCreated()

// MEM-30: the connection kept open for one inline drain. `client` is heap-allocated
// only while a burst is open and freed when the outermost burst ends.
struct BurstState {
    uint32_t depth = 0;
    WiFiClientSecure* client = nullptr;
    char host[96] = {};      // host of the open connection
    bool keepAlive = false;  // the last clip left the connection reusable
    uint32_t clips = 0;
    uint32_t handshakes = 0;
    uint32_t reconnects = 0;
    uint32_t reuses = 0;
};
BurstState gBurst;

uint32_t nowSeconds() {
    const uint32_t now = static_cast<uint32_t>(time(nullptr));
    return now >= 1700000000u ? now : 0;
}

void audioPath(const AudioEntry& entry, char* out, size_t n) {
    char name[48];
    if (!audioFileName(entry, name, sizeof name)) {
        if (n) out[0] = 0;
        return;
    }
    snprintf(out, n, "%s/%s", kDir, name);
}

AudioEntry* findEntry(uint32_t subjectId, uint8_t voice, AudioFormat format) {
    for (AudioEntry& entry : gAudio.entries)
        if (entry.subjectId == subjectId && entry.voice == voice && entry.format == format)
            return &entry;
    return nullptr;
}

void recountBytes() {
    gAudio.bytes = 0;
    for (const AudioEntry& entry : gAudio.entries) gAudio.bytes += entry.bytes;
}

bool writeIndex(fs::FS& sd) {
    std::vector<uint8_t> bytes;
    if (!encodeAudioIndex(gAudio.entries, gAudio.accountKey, nowSeconds(), &bytes)) return false;
    File file = sd.open(kIndexTmp, "w");
    if (!file) {
        stateNoteWriteFailure();  // STO-05: a pulled card fails here first
        return false;
    }
    const bool ok = file.write(bytes.data(), bytes.size()) == bytes.size();
    file.close();
    if (!ok) {
        sd.remove(kIndexTmp);
        return false;
    }
    if (sd.exists(kIndexPath)) sd.remove(kIndexPath);
    if (!sd.rename(kIndexTmp, kIndexPath)) {
        sd.remove(kIndexTmp);
        return false;
    }
    gAudio.savedAt = nowSeconds();
    return true;
}

bool readIndex(fs::FS& sd) {
    File file = sd.open(kIndexPath, "r");
    if (!file) return false;
    const size_t size = static_cast<size_t>(file.size());
    if (size < 20 || size > 16 + kAudioIndexMaxEntries * 16 + 4) {
        file.close();
        return false;
    }
    std::vector<uint8_t> bytes(size);
    size_t got = 0;
    while (got < size) {
        const int n = file.read(bytes.data() + got, size - got);
        if (n <= 0) break;
        got += static_cast<size_t>(n);
    }
    file.close();
    if (got != size || !decodeAudioIndex(bytes.data(), bytes.size(), gAudio.accountKey,
                                         &gAudio.entries))
        return false;
    recountBytes();
    return true;
}

void clearDir(fs::FS& sd) {
    File dir = sd.open(kDir);
    if (dir) {
        while (true) {
            File entry = dir.openNextFile();
            if (!entry) break;
            if (!entry.isDirectory()) sd.remove(entry.path());
            entry.close();
        }
        dir.close();
    }
    if (sd.exists(kIndexPath)) sd.remove(kIndexPath);
    if (sd.exists(kIndexTmp)) sd.remove(kIndexTmp);
    gAudio = AudioState{};
}

bool parseHttpsUrl(const String& url, String* host, String* path) {
    if (!url.startsWith("https://")) return false;
    const int slash = url.indexOf('/', 8);
    if (slash < 0) return false;
    *host = url.substring(8, slash);
    *path = url.substring(slash);
    return host->length() > 0 && path->length() > 1;
}

// Closes the socket and keeps the fd sentinel, as platform/WkClient closeClient().
void closeSocket(WiFiClientSecure& client) {
    client.stop();
    client.socket();  // sets sslclient->socket = -1
}

// Ends the burst's connection and forgets its host. The client object stays
// allocated until the burst ends.
void dropBurstConnection() {
    if (gBurst.client) closeSocket(*gBurst.client);
    gBurst.keepAlive = false;
    gBurst.host[0] = '\0';
}

bool downloadClip(fs::FS& sd, const AudioEntry& entry, const String& url, uint32_t handshakeSec,
                  uint8_t* chunk, size_t chunkBytes, String* error) {
    String host;
    String path;
    if (!parseHttpsUrl(url, &host, &path)) {
        if (error) *error = "bad audio URL";
        return false;
    }
    char finalPath[80];
    char tmpPath[84];
    audioPath(entry, finalPath, sizeof finalPath);
    snprintf(tmpPath, sizeof tmpPath, "%s.tmp", finalPath);
    if (sd.exists(tmpPath)) sd.remove(tmpPath);

    // MEM-30: inside a burst the clip uses the burst's client; outside, a stack
    // client that is closed after the clip, as before. If the burst client cannot
    // be allocated, the clip falls back to the stack client.
    const bool inBurst = gBurst.depth > 0;
    WiFiClientSecure local;
    WiFiClientSecure* client = &local;
    if (inBurst) {
        if (!gBurst.client) gBurst.client = new (std::nothrow) WiFiClientSecure();
        if (gBurst.client) client = gBurst.client;
    }
    bool keep = inBurst && client != &local;
    if (keep && host.length() >= sizeof gBurst.host) keep = false;
    if (inBurst) ++gBurst.clips;

    kk::AudioReuseState reuseState;
    reuseState.burstActive = keep;
    reuseState.sameHost = keep && std::strcmp(gBurst.host, host.c_str()) == 0;
    reuseState.connected = reuseState.sameHost && client->connected();
    reuseState.keepAlive = keep && gBurst.keepAlive;
    bool reuse = kk::audioCanReuseConnection(reuseState);

    // One retry, and only for a reused connection that closed before any byte of
    // the status line (the server dropped the idle keep-alive).
    for (int attempt = 0; attempt < 2; ++attempt) {
        if (reuse) {
            ++gBurst.reuses;
            Serial.printf("[audio] tls reuse %u\n", static_cast<unsigned>(gBurst.reuses));
        } else {
            if (keep) dropBurstConnection();
            client->setCACert(tgc::kRootCaPem);
            client->setHandshakeTimeout(handshakeSec);
            // The only connect of a clip: the handshake is what a burst saves.
            kk::devHeapMark("tls audio");
            if (!client->connect(host.c_str(), 443)) {
                if (error) *error = "audio connect";
                if (keep) dropBurstConnection();
                return false;
            }
            Serial.printf("[audio] tls handshake %s\n", host.c_str());
            if (keep) {
                ++gBurst.handshakes;
                snprintf(gBurst.host, sizeof gBurst.host, "%s", host.c_str());
            }
        }

        client->print("GET ");
        client->print(path);
        client->print(keep ? " HTTP/1.1\r\nHost: " : " HTTP/1.0\r\nHost: ");
        client->print(host);
        client->print("\r\nUser-Agent: KaniKey/");
        client->print(kk::kFirmwareVersion);
        client->print(keep ? " (unofficial WaniKani client)\r\nConnection: keep-alive\r\n\r\n"
                           : " (unofficial WaniKani client)\r\nConnection: close\r\n\r\n");

        String status = client->readStringUntil('\n');
        status.trim();
        if (status.isEmpty() && reuse && attempt == 0) {
            ++gBurst.reconnects;
            Serial.println("[audio] tls reconnect: idle connection closed");
            dropBurstConnection();
            reuse = false;
            continue;
        }
        // Any failure below leaves the connection in an unknown state: it is closed
        // (a burst drops it, a stack client stops), and the clip fails.
        auto abandon = [&]() {
            if (keep)
                dropBurstConnection();
            else
                client->stop();
        };
        kk::AudioClipHeaders headers;
        if (!kk::audioParseStatusLine(status.c_str(), &headers)) {
            abandon();
            if (error) *error = "audio status";
            return false;
        }
        while (client->connected() || client->available()) {
            String line = client->readStringUntil('\n');
            if (line == "\r" || line.isEmpty()) break;
            kk::audioAddClipHeader(line.c_str(), &headers);
        }
        const kk::AudioClipFraming framing = kk::audioClipFraming(headers, kMaxClipBytes);
        if (framing != kk::AudioClipFraming::Ok) {
            abandon();
            if (error) {
                *error = framing == kk::AudioClipFraming::Chunked
                             ? String("audio chunked")
                             : "audio HTTP " + String(headers.code);
            }
            return false;
        }
        const size_t contentLength = static_cast<size_t>(headers.contentLength);
        File file = sd.open(tmpPath, "w");
        if (!file) {
            abandon();
            stateNoteWriteFailure();  // STO-05: stops the drain until the card is re-checked
            if (error) *error = "audio SD write";
            return false;
        }
        size_t total = 0;
        uint32_t lastData = millis();
        bool ok = true;
        while (total < contentLength) {
            const int avail = client->available();
            if (avail > 0) {
                const size_t want = std::min<size_t>(chunkBytes, contentLength - total);
                const int n = client->read(chunk, want);
                if (n > 0) {
                    if (file.write(chunk, static_cast<size_t>(n)) != static_cast<size_t>(n)) {
                        ok = false;
                        break;
                    }
                    total += static_cast<size_t>(n);
                    lastData = millis();
                    continue;
                }
            }
            if (!client->connected() && !client->available()) break;
            if (millis() - lastData > 5000) break;
            delay(2);
        }
        file.close();
        const bool complete = ok && total == contentLength;
        // Reusable only when the body was read in full, the server did not say
        // close, and no byte of the next response is already waiting.
        const bool reusable =
            keep && complete && kk::audioClipKeepAlive(headers) && !client->available();
        if (keep) {
            if (reusable)
                gBurst.keepAlive = true;
            else
                dropBurstConnection();
        } else {
            client->stop();
        }
        if (!complete) {
            sd.remove(tmpPath);
            if (error) *error = "audio short";
            return false;
        }
        if (sd.exists(finalPath)) sd.remove(finalPath);
        if (!sd.rename(tmpPath, finalPath)) {
            sd.remove(tmpPath);
            if (error) *error = "audio rename";
            return false;
        }
        return true;
    }
    if (error) *error = "audio status";
    return false;
}
}  // namespace

void audioCacheBeginBurst() { ++gBurst.depth; }

bool audioCacheBurstActive() { return gBurst.depth > 0; }

void audioCacheEndBurst() {
    if (gBurst.depth == 0) return;
    if (--gBurst.depth > 0) return;
    if (gBurst.clips)
        Serial.printf("[audio] burst: %u clips, %u handshakes, %u reconnects\n",
                      static_cast<unsigned>(gBurst.clips),
                      static_cast<unsigned>(gBurst.handshakes),
                      static_cast<unsigned>(gBurst.reconnects));
    dropBurstConnection();
    delete gBurst.client;  // its destructor stops it too
    gBurst.client = nullptr;
    gBurst.clips = 0;
    gBurst.handshakes = 0;
    gBurst.reconnects = 0;
    gBurst.reuses = 0;
}

bool audioCacheWillReuse(const char* url) {
    if (gBurst.depth == 0 || !gBurst.client || !url) return false;
    String host;
    String path;
    if (!parseHttpsUrl(String(url), &host, &path)) return false;
    kk::AudioReuseState s;
    s.burstActive = true;
    s.sameHost = std::strcmp(gBurst.host, host.c_str()) == 0;
    s.connected = s.sameHost && gBurst.client->connected();
    s.keepAlive = gBurst.keepAlive;
    return kk::audioCanReuseConnection(s);
}

bool audioCacheOpen(fs::FS& sd, uint32_t accountKey) {
    if (accountKey == 0) return false;
    if (gAudio.open && gAudio.accountKey == accountKey) return true;
    gAudio = AudioState{};
    gAudio.accountKey = accountKey;
    sd.mkdir("/kanikey");
    sd.mkdir(kDir);
    if (readIndex(sd)) {
        gAudio.open = true;
        Serial.printf("[audio] %u clips, %u bytes\n",
                      static_cast<unsigned>(gAudio.entries.size()),
                      static_cast<unsigned>(gAudio.bytes));
        return true;
    }
    clearDir(sd);
    gAudio.accountKey = accountKey;
    gAudio.open = true;
    writeIndex(sd);
    gCreatedPending = true;
    Serial.println("[audio] cache created");
    return true;
}

bool audioCacheTakeCreated() {
    const bool created = gCreatedPending;
    gCreatedPending = false;
    return created;
}

constexpr size_t kClipChunkBytes = kAudioClipChunkBytes;

namespace {

// Evicts the least recently used clips until the cache is under its cap.
void trimToCap(fs::FS& sd) {
    while (gAudio.bytes > kAudioCacheMaxBytes) {
        std::vector<AudioEntry> victims = audioEvict(gAudio.entries, gAudio.bytes, 0);
        if (victims.empty()) break;
        const AudioEntry victim = victims.front();
        char path[80];
        audioPath(victim, path, sizeof path);
        sd.remove(path);
        gAudio.bytes = gAudio.bytes > victim.bytes ? gAudio.bytes - victim.bytes : 0;
        gAudio.entries.erase(std::remove_if(gAudio.entries.begin(), gAudio.entries.end(),
                                            [&victim](const AudioEntry& e) {
                                                return e.subjectId == victim.subjectId &&
                                                       e.voice == victim.voice &&
                                                       e.format == victim.format;
                                            }),
                             gAudio.entries.end());
        Serial.printf("[audio] evicted %u\n", static_cast<unsigned>(victim.subjectId));
    }
}

}  // namespace

bool audioCacheHasMp3(fs::FS& sd, uint32_t subjectId, uint8_t voice) {
    if (!gAudio.open) return false;
    const AudioEntry* entry = findEntry(subjectId, voice, AudioFormat::Mp3);
    if (!entry) return false;
    char path[80];
    audioPath(*entry, path, sizeof path);
    return sd.exists(path);
}

uint32_t audioCacheFetchClip(fs::FS& sd, uint32_t subjectId, uint8_t voice, const char* url,
                             uint32_t handshakeSec, std::string* error) {
    if (!gAudio.open) {
        if (error) *error = "cache closed";
        return 0;
    }
    uint8_t* chunk = static_cast<uint8_t*>(
        heap_caps_malloc(kClipChunkBytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
    if (!chunk) {
        if (error) *error = "heap";
        return 0;
    }
    AudioEntry entry;
    entry.subjectId = subjectId;
    entry.voice = voice;
    entry.format = AudioFormat::Mp3;
    // A missing file left an index entry behind: drop it before the new one.
    gAudio.entries.erase(std::remove_if(gAudio.entries.begin(), gAudio.entries.end(),
                                        [&entry](const AudioEntry& e) {
                                            return e.subjectId == entry.subjectId &&
                                                   e.voice == entry.voice &&
                                                   e.format == entry.format;
                                        }),
                         gAudio.entries.end());
    entry.usedAt = nowSeconds();
    String reason;
    const bool ok = downloadClip(sd, entry, String(url), handshakeSec, chunk,
                                 kClipChunkBytes, &reason);
    heap_caps_free(chunk);
    if (!ok) {
        if (error) *error = reason.c_str();
        return 0;
    }
    char path[80];
    audioPath(entry, path, sizeof path);
    File file = sd.open(path, "r");
    entry.bytes = file ? static_cast<uint32_t>(file.size()) : 0;
    if (file) file.close();
    if (entry.bytes == 0) {
        sd.remove(path);
        if (error) *error = "audio empty";
        return 0;
    }
    gAudio.entries.push_back(entry);
    gAudio.bytes += entry.bytes;
    trimToCap(sd);
    writeIndex(sd);
    return entry.bytes;
}

size_t audioCacheCount() { return gAudio.open ? gAudio.entries.size() : 0; }
uint64_t audioCacheBytes() { return gAudio.open ? gAudio.bytes : 0; }

AudioPlan audioCachePlan(uint32_t subjectId, SubjectType type, uint8_t voice) {
    if (!gAudio.open) {
        AudioPlan plan;
        plan.applicable = audioSubjectPlayable(type);
        return plan;
    }
    return planAudio(gAudio.entries, type, subjectId, voice);
}

bool audioCachePath(const AudioEntry& entry, char* out, size_t n) {
    if (!out || n == 0) return false;
    audioPath(entry, out, n);
    return out[0] != 0;
}

void audioCacheClear(fs::FS& sd) {
    clearDir(sd);
    Serial.println("[audio] cleared");
}

}  // namespace kk
