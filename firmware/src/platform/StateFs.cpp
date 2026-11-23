#include "platform/StateFs.h"

#include <SD.h>

namespace kk {

fs::FS& stateFs() { return SD; }

namespace {
bool gWriteFailed = false;
StateWriteFailureHook gWriteFailureHook = nullptr;
}  // namespace

void stateNoteWriteFailure() {
    gWriteFailed = true;
    if (gWriteFailureHook) gWriteFailureHook();
}

void stateSetWriteFailureHook(StateWriteFailureHook hook) { gWriteFailureHook = hook; }

bool stateTakeWriteFailure() {
    const bool failed = gWriteFailed;
    gWriteFailed = false;
    return failed;
}

void stateReleaseCard() { SD.end(); }

bool stateFsReady() {
    // cardType() is CARD_NONE until SD.begin() succeeds; SD.exists() is only
    // safe after that.
    return SD.cardType() != CARD_NONE && SD.exists(kStateDir);
}

bool stateEnsureDirs() {
    if (SD.cardType() == CARD_NONE) return false;
    if (!SD.exists(kKanikeyDir) && !SD.mkdir(kKanikeyDir)) return false;
    if (!SD.exists(kStateDir) && !SD.mkdir(kStateDir)) return false;
    return true;
}

bool stateReplace(const char* tmp, const char* path, const char* bak) {
    fs::FS& fs = stateFs();
    // Removing bak first is what lets the renames below succeed on FAT. A cut
    // after this line still leaves path (or tmp) intact.
    if (fs.exists(bak)) fs.remove(bak);
    const bool hadPath = fs.exists(path);
    if (hadPath && !fs.rename(path, bak)) {
        fs.remove(tmp);
        return false;
    }
    if (!fs.rename(tmp, path)) {
        if (hadPath) fs.rename(bak, path);  // put the previous file back
        fs.remove(tmp);
        return false;
    }
    return true;
}

bool stateReadFile(const char* path, size_t minBytes, size_t maxBytes, std::vector<uint8_t>* out) {
    // exists() first: open() on a missing file logs an error on this core (FIX-26).
    fs::FS& fs = stateFs();
    if (!fs.exists(path)) return false;
    File f = fs.open(path, "r");
    if (!f) return false;
    const size_t size = static_cast<size_t>(f.size());
    if (size < minBytes || size > maxBytes) {
        f.close();
        return false;
    }
    out->resize(size);
    size_t got = 0;
    while (got < size) {
        const size_t n = f.read(out->data() + got, size - got);
        if (n == 0) break;
        got += n;
    }
    f.close();
    if (got != size) {
        out->clear();
        return false;
    }
    return true;
}

}  // namespace kk
