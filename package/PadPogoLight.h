// SPDX-License-Identifier: BSD-2-Clause-Patent
// The Caps Lock light of the magnetic keyboard, as in the stock driver (oplus_bsp_pogo_keyboard.ko).
//
// pogo_keyboard_led_process (0x3064) remembers what the light has to be and queues the command for the driver's thread.
// pogo_keyboard_event_handler (0x4320) waits 15 ms (15 times 1 ms) and sends it, pogo_keyboard_write (0x1e98) tries a busy line up to
// three times. Every heartbeat of the keyboard names its lights: when Caps Lock differs from what is remembered, the command is queued
// again (pogo_keyboard_recv 0x1aa4 and 0x1d48, "sync capslock"). So a lost command corrects itself.
// macOS starts every new keyboard with the light off (IOHIDKeyboardFilter), so that is what a new one of these remembers.
#pragma once
#include <stdint.h>

struct PadPogoLight {
    static constexpr unsigned kTries = 3, kDelayMs = 15;
    bool wanted = false, queued = false;
    unsigned tries = 0;

    void want(bool on) { wanted = on; queue(); }
    void queue() { queued = true; tries = 0; }
    // The keyboard told its state: true when the command goes out again.
    bool heard(bool on) { if (on == wanted || queued) return false; queue(); return true; }
    void sent(bool ok) { if (ok || ++tries >= kTries) queued = false; }
};
