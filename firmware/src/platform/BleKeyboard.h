#pragma once
// BT-01 probe: a Bluetooth LE HID keyboard host on NimBLE-Arduino (docs/spec/
// 10-bluetooth-paperdiy.md §1.7). Built only in the cardputer-adv-bt env, where
// KK_BLE_PROBE is 1; nothing in this file is compiled in any other image.
//
// The host is started on demand (`bt on`), scans for HID (0x1812) devices,
// connects to one, pairs (Just Works, or a host-displayed passkey), subscribes
// to the keyboard input report and copies each 8-byte boot report into a
// FreeRTOS queue from the NimBLE host task. pump(), called from the loop task,
// diffs the reports with wk/HidKeyboard and pushes KeyEvents with
// KeySource::Ble into the board's key queue, the same one the matrix uses.
#if KK_BLE_PROBE

#include <cstdint>

namespace kk::ble {

// Scan results kept for `bt connect <n>`: the first matches only.
constexpr int kMaxFound = 8;

// `bt on`: NimBLE init and the security setup. Idempotent.
bool on();
// `bt off`: disconnect, stop the host and release it. Bonds are kept.
void off();
bool isOn();

// `bt scan [seconds]`: blocking scan for HID devices; the list is replaced.
bool scan(uint32_t seconds);
// `bt list`: the last scan's devices.
void list();
// `bt connect <n>`: connect, pair, discover 0x1812 and subscribe. Blocking.
bool connect(int index);
// `bt status`: state and counters.
void status();
// `bt forget`: delete every bond (NimBLE keeps them in NVS).
void forget();

// Loop task, once per loop(): drains the report queue into the key queue and
// handles a disconnect (releaseAll and a Key::None so nothing stays stuck).
void pump();

}  // namespace kk::ble

#endif  // KK_BLE_PROBE
