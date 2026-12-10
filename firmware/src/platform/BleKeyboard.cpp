// BT-01 probe: see BleKeyboard.h. Everything here is compiled only with
// KK_BLE_PROBE (the cardputer-adv-bt env). Callbacks run on the NimBLE host
// task and touch only the report queue and the atomics; the HID state, the
// key queue and the NimBLE client calls stay on the loop task.
#if KK_BLE_PROBE

#include "platform/BleKeyboard.h"

#include <Arduino.h>
#include <NimBLEDevice.h>
#include <esp_random.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>

#include <atomic>
#include <cstring>
#include <string>

#include "board/Board.h"
#include "platform/HeapMark.h"
#include "ui/KeyInput.h"
#include "wk/HidKeyboard.h"

namespace kk::ble {
namespace {

using tgc::Key;
using tgc::KeyEvent;

constexpr int kQueueLen = 16;
constexpr uint16_t kUuidHid = 0x1812;
constexpr uint16_t kUuidReport = 0x2A4D;
constexpr uint16_t kUuidReportMap = 0x2A4B;
constexpr uint16_t kUuidBootInput = 0x2A22;
constexpr uint16_t kUuidProtocolMode = 0x2A4E;
constexpr uint16_t kUuidReportRef = 0x2908;
constexpr uint8_t kProtocolBoot = 0x00;
constexpr uint8_t kReportTypeInput = 0x01;
constexpr uint32_t kBootReportLen = 8;

// One boot report as copied from the notification (the report ID byte, when
// the keyboard uses one, is already stripped).
struct Report {
    uint8_t data[kBootReportLen];
};

// A scan result: copied out of NimBLE's list, which the next scan replaces.
struct Found {
    char name[24];
    char addr[18];
    uint8_t addrType;
    int8_t rssi;
    uint16_t appearance;
};

std::atomic<bool> gOn{false};
std::atomic<bool> gScanDone{false};
Found gFound[kMaxFound];
int gFoundCount = 0;

QueueHandle_t gReports = nullptr;
NimBLEClient* gClient = nullptr;
std::atomic<bool> gConnected{false};
std::atomic<bool> gDisconnectPending{false};
std::atomic<int> gDisconnectReason{0};
std::atomic<bool> gBootProtocol{false};  // true: subscribed to the boot input (0x2A22)
std::atomic<uint8_t> gReportId{0};       // report ID prefix of the report-map path, 0 = none

std::atomic<uint32_t> gReportCount{0};
std::atomic<uint32_t> gOverflowCount{0};
std::atomic<uint32_t> gShortCount{0};
std::atomic<uint32_t> gLostCount{0};
std::atomic<uint32_t> gDisconnects{0};

HidKeyboard gHid;

// Finds the keyboard input report in a HID report map: a 64-bit input report
// with Keyboard-page (0x07) items, which is the boot layout (modifiers,
// reserved byte, six keys) possibly behind a report ID. *reportId is 0 when the
// map uses no report IDs. False when there is none, or the map is not short
// items only (a long item stops the walk).
bool findKeyboardInput(const uint8_t* map, size_t len, uint8_t* reportId) {
    constexpr uint8_t kIdSlots = 8;
    uint32_t bits[kIdSlots] = {};
    bool keyboard[kIdSlots] = {};
    bool usesIds = false;
    uint32_t usagePage = 0, reportSize = 0, reportCount = 0;
    uint8_t curId = 0;
    size_t i = 0;
    while (i < len) {
        const uint8_t prefix = map[i];
        if (prefix == 0xFE) return false;  // long item
        const uint8_t sizeCode = prefix & 0x03;
        const size_t dataLen = sizeCode == 3 ? 4 : sizeCode;
        if (i + 1 + dataLen > len) return false;
        uint32_t value = 0;
        for (size_t k = 0; k < dataLen; ++k) value |= static_cast<uint32_t>(map[i + 1 + k]) << (8 * k);
        const uint8_t type = (prefix >> 2) & 0x03;
        const uint8_t tag = (prefix >> 4) & 0x0F;
        i += 1 + dataLen;
        if (type == 1) {  // global items
            if (tag == 0x0) usagePage = value;
            else if (tag == 0x7) reportSize = value;
            else if (tag == 0x8) {
                curId = static_cast<uint8_t>(value);
                usesIds = true;
            } else if (tag == 0x9) reportCount = value;
        } else if (type == 0 && tag == 0x8 && curId < kIdSlots) {  // Input
            bits[curId] += reportSize * reportCount;
            if (usagePage == 0x07) keyboard[curId] = true;
        }
    }
    for (uint8_t id = 0; id < kIdSlots; ++id) {
        if (keyboard[id] && bits[id] == 64) {
            *reportId = usesIds ? id : 0;
            return true;
        }
    }
    return false;
}

// Keeps the first kMaxFound devices that advertise the HID service.
void collect(const NimBLEScanResults& results) {
    gFoundCount = 0;
    const int n = results.getCount();
    for (int i = 0; i < n && gFoundCount < kMaxFound; ++i) {
        const NimBLEAdvertisedDevice* d = results.getDevice(static_cast<uint32_t>(i));
        if (!d || !d->isAdvertisingService(NimBLEUUID(kUuidHid))) continue;
        Found& f = gFound[gFoundCount];
        snprintf(f.name, sizeof f.name, "%s", d->getName().c_str());
        snprintf(f.addr, sizeof f.addr, "%s", d->getAddress().toString().c_str());
        f.addrType = d->getAddressType();
        f.rssi = d->getRSSI();
        f.appearance = d->getAppearance();
        ++gFoundCount;
    }
}

class ScanCallbacks : public NimBLEScanCallbacks {
public:
    void onScanEnd(const NimBLEScanResults& results, int) override {
        collect(results);
        gScanDone = true;
    }
};

class ClientCallbacks : public NimBLEClientCallbacks {
public:
    void onDisconnect(NimBLEClient*, int reason) override {
        gDisconnectReason = reason;
        gConnected = false;
        gDisconnectPending = true;
    }
    // Keyboard-only peers (passkey entry) are answered here: the passkey is
    // printed so the user can type it on the keyboard. Display is a later task.
    uint32_t onPassKeyDisplay(NimBLEConnInfo&) override {
        const uint32_t pin = esp_random() % 1000000u;
        Serial.printf("[bt] passkey %06u\n", static_cast<unsigned>(pin));
        return pin;
    }
    void onConfirmPasskey(NimBLEConnInfo& info, uint32_t pin) override {
        Serial.printf("[bt] confirm %06u\n", static_cast<unsigned>(pin));
        NimBLEDevice::injectConfirmPasskey(info, true);
    }
    void onAuthenticationComplete(NimBLEConnInfo& info) override {
        Serial.printf("[bt] auth bonded %d encrypted %d authenticated %d\n", info.isBonded() ? 1 : 0,
                      info.isEncrypted() ? 1 : 0, info.isAuthenticated() ? 1 : 0);
    }
};

ScanCallbacks gScanCb;
ClientCallbacks gClientCb;

// Notification handler, on the host task: no allocation, bounded queue.
void onReport(NimBLERemoteCharacteristic*, uint8_t* data, size_t length, bool) {
    gReportCount = gReportCount + 1;
    if (!gBootProtocol) {
        const uint8_t id = gReportId;
        if (id) {
            if (length < 1 || data[0] != id) return;  // another report on the same characteristic
            ++data;
            --length;
        }
    }
    if (length < kBootReportLen) {
        gShortCount = gShortCount + 1;
        return;
    }
    Report r;
    memcpy(r.data, data, kBootReportLen);
    if (!gReports || xQueueSend(gReports, &r, 0) != pdTRUE) gOverflowCount = gOverflowCount + 1;
}

// Boot input first (after Protocol Mode = boot); otherwise the Report
// characteristics whose Report Reference names the keyboard's input report.
bool subscribeKeyboard(NimBLERemoteService* hid) {
    gBootProtocol = false;
    gReportId = 0;

    NimBLERemoteCharacteristic* boot = hid->getCharacteristic(NimBLEUUID(kUuidBootInput));
    if (boot && boot->canNotify()) {
        NimBLERemoteCharacteristic* mode = hid->getCharacteristic(NimBLEUUID(kUuidProtocolMode));
        if (mode && mode->canWrite()) {
            const uint8_t proto = kProtocolBoot;
            if (!mode->writeValue(&proto, 1, true)) Serial.println("[bt] protocol mode write failed");
        }
        if (boot->subscribe(true, onReport, true)) {
            gBootProtocol = true;
            Serial.println("[bt] subscribed: boot keyboard input 0x2A22");
            return true;
        }
        Serial.println("[bt] boot input subscribe failed; trying the report map");
    }

    NimBLERemoteCharacteristic* map = hid->getCharacteristic(NimBLEUUID(kUuidReportMap));
    if (!map) {
        Serial.println("[bt] no report map (0x2A4B)");
        return false;
    }
    const NimBLEAttValue mapValue = map->readValue();
    uint8_t id = 0;
    if (!findKeyboardInput(mapValue.data(), mapValue.size(), &id)) {
        Serial.printf("[bt] unsupported: no 64-bit keyboard input in the %u-byte report map\n",
                      static_cast<unsigned>(mapValue.size()));
        return false;
    }
    Serial.printf("[bt] report map %u bytes, keyboard input report id %u\n",
                  static_cast<unsigned>(mapValue.size()), static_cast<unsigned>(id));

    int subscribed = 0;
    for (NimBLERemoteCharacteristic* c : hid->getCharacteristics()) {
        if (!(c->getUUID() == NimBLEUUID(kUuidReport)) || !c->canNotify()) continue;
        NimBLERemoteDescriptor* ref = c->getDescriptor(NimBLEUUID(kUuidReportRef));
        if (!ref) continue;
        const NimBLEAttValue rr = ref->readValue();
        if (rr.size() < 2 || rr.data()[0] != id || rr.data()[1] != kReportTypeInput) continue;
        if (c->subscribe(true, onReport, true)) ++subscribed;
    }
    if (subscribed == 0) return false;
    gReportId = id;
    Serial.printf("[bt] subscribed: %d report characteristic(s)\n", subscribed);
    return true;
}

// Forwards one HID diff into the board's key queue (loop task only).
void pushDiff(const HidDiff& d) {
    if (d.lost) gLostCount = gLostCount + 1;
    for (uint8_t i = 0; i < d.count; ++i) tgc::board::devPushKeyEvent(d.events[i]);
}

}  // namespace

bool on() {
    if (gOn) {
        Serial.println("[bt] already on");
        return true;
    }
    devHeapMark("bt before init");
    gReports = xQueueCreate(kQueueLen, sizeof(Report));
    if (!gReports) {
        Serial.println("[bt] queue allocation failed");
        return false;
    }
    if (!NimBLEDevice::init("KaniKey")) {
        vQueueDelete(gReports);
        gReports = nullptr;
        Serial.println("[bt] NimBLE init failed");
        return false;
    }
    // Bonding and MITM with a display-only IO capability: a keyboard without
    // input (NoInputNoOutput) pairs Just Works, and a keyboard that types a
    // passkey gets the one printed by onPassKeyDisplay().
    NimBLEDevice::setSecurityAuth(true, true, true);
    NimBLEDevice::setSecurityIOCap(BLE_HS_IO_DISPLAY_ONLY);
    NimBLEScan* scan = NimBLEDevice::getScan();
    NimBLEScan* nimScan = NimBLEDevice::getScan();
    nimScan->setScanCallbacks(&gScanCb, false);
    nimScan->setActiveScan(true);
    gOn = true;
    devHeapMark("bt after init");
    Serial.println("[bt] on");
    return true;
}

void off() {
    if (!gOn) {
        Serial.println("[bt] already off");
        return;
    }
    NimBLEScan* nimScan = NimBLEDevice::getScan();
    if (nimScan->isScanning()) nimScan->stop();
    if (gConnected && gClient) gClient->disconnect();
    const uint32_t t0 = millis();
    while (gConnected && millis() - t0 < 2000) delay(20);
    pump();  // releases the keys and deletes the client while the host still runs
    NimBLEDevice::deinit(false);
    gOn = false;
    gConnected = false;
    gClient = nullptr;
    if (gReports) {
        vQueueDelete(gReports);
        gReports = nullptr;
    }
    devHeapMark("bt after deinit");
    Serial.println("[bt] off (bonds kept)");
}

bool isOn() { return gOn; }

bool scan(uint32_t seconds) {
    if (!gOn) {
        Serial.println("[bt] off: run bt on first");
        return false;
    }
    const uint32_t durationMs = seconds * 1000u;
    gScanDone = false;
    if (!NimBLEDevice::getScan()->start(durationMs, false, true)) {
        Serial.println("[bt] scan did not start");
        return false;
    }
    const uint32_t t0 = millis();
    while (!gScanDone && millis() - t0 < durationMs + 3000u) delay(20);
    devHeapMark("bt after scan");
    Serial.printf("[bt] scan done: %d HID device(s)\n", gFoundCount);
    return true;
}

void list() {
    if (gFoundCount == 0) {
        Serial.println("[bt] list: empty (run bt scan)");
        return;
    }
    for (int i = 0; i < gFoundCount; ++i) {
        const Found& f = gFound[i];
        Serial.printf("[bt] %d \"%s\" %s type %u rssi %d appearance 0x%04X\n", i, f.name, f.addr,
                      static_cast<unsigned>(f.addrType), static_cast<int>(f.rssi),
                      static_cast<unsigned>(f.appearance));
    }
}

bool connect(int index) {
    if (!gOn) {
        Serial.println("[bt] off: run bt on first");
        return false;
    }
    if (gConnected) {
        Serial.println("[bt] already connected: bt off to drop it");
        return false;
    }
    if (index < 0 || index >= gFoundCount) {
        Serial.printf("[bt] no device %d: run bt scan and bt list\n", index);
        return false;
    }
    const Found& f = gFound[index];
    NimBLEClient* client = NimBLEDevice::createClient();
    if (!client) {
        Serial.println("[bt] no client");
        return false;
    }
    client->setClientCallbacks(&gClientCb, false);
    const NimBLEAddress addr(std::string(f.addr), f.addrType);
    Serial.printf("[bt] connecting %s\n", f.addr);
    if (!client->connect(addr, true, false, true)) {
        Serial.println("[bt] connect failed");
        NimBLEDevice::deleteClient(client);
        return false;
    }
    gClient = client;
    gConnected = true;
    if (!client->secureConnection()) Serial.println("[bt] security request failed; continuing");
    NimBLERemoteService* hid = client->getService(NimBLEUUID(kUuidHid));
    if (!hid) {
        Serial.println("[bt] no HID service (0x1812)");
        client->disconnect();
        return false;
    }
    gHid.reset();
    if (!subscribeKeyboard(hid)) {
        client->disconnect();
        return false;
    }
    devHeapMark("bt after connect");
    Serial.printf("[bt] connected %s\n", f.addr);
    return true;
}

void status() {
    Serial.printf("[bt] on %d connected %d subscribed %s report id %u\n", gOn ? 1 : 0,
                  gConnected ? 1 : 0, gBootProtocol ? "boot" : "report",
                  static_cast<unsigned>(gReportId));
    Serial.printf("[bt] reports %u overflows %u short %u lost %u disconnects %u\n",
                  static_cast<unsigned>(gReportCount), static_cast<unsigned>(gOverflowCount),
                  static_cast<unsigned>(gShortCount), static_cast<unsigned>(gLostCount),
                  static_cast<unsigned>(gDisconnects));
    if (gOn) Serial.printf("[bt] bonds %d\n", NimBLEDevice::getNumBonds());
    devHeapMark("bt status");
}

void forget() {
    if (!gOn) {
        Serial.println("[bt] off: run bt on first");
        return;
    }
    const int n = NimBLEDevice::getNumBonds();
    NimBLEDevice::deleteAllBonds();
    Serial.printf("[bt] forgot %d bond(s)\n", n);
}

void pump() {
    if (!gOn || !gReports) return;
    Report r;
    while (xQueueReceive(gReports, &r, 0) == pdTRUE) {
        HidBootReport report;
        if (hidBootReportParse(r.data, sizeof r.data, &report)) pushDiff(gHid.diff(report));
    }
    if (!gDisconnectPending.exchange(false)) return;
    // Every key the keyboard still held is released, then one Key::None so the
    // app clears its modifier globals too.
    pushDiff(gHid.releaseAll());
    tgc::board::devPushKeyEvent(KeyEvent{Key::None, false});
    gHid.reset();
    gDisconnects = gDisconnects + 1;
    if (gClient && !gClient->isConnected()) {
        NimBLEDevice::deleteClient(gClient);
        gClient = nullptr;
    }
    devHeapMark("bt after disconnect");
    Serial.printf("[bt] disconnected (reason %d): keys released\n",
                  static_cast<int>(gDisconnectReason));
}

}  // namespace kk::ble

#endif  // KK_BLE_PROBE
