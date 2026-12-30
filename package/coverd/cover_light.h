// SPDX-License-Identifier: BSD-2-Clause-Patent
// The Caps Lock light of the keyboard over Bluetooth: which value has to be written, and when.
//
// The keyboard's own firmware (KA026_A_1.5.7 in the stock IPeManager.apk, report map at 0x41ba7c) has five lights in output report 1,
// Caps Lock is the second. The stock Bluetooth library (bta_hh_le_write_rpt in libbluetooth_jni.so, 0x62fce8) writes the report without
// its number, one byte, and without a response when the characteristic allows that.
#pragma once
#include <stdbool.h>
#include <stdint.h>

struct cover_light {
    bool wanted;        // what macOS asks for
    bool ready;         // the output report of this connection is known
    bool known, sent;   // sent went out on this connection
    uint32_t writes;
};

static inline void cover_light_connected(struct cover_light *l) { l->ready = l->known = false; }
static inline void cover_light_ready(struct cover_light *l) { l->ready = true; l->known = false; }
// can: the connection takes a write now. True when *report has to be written. A new connection always gets one, so that both sides agree.
static inline bool cover_light_next(struct cover_light *l, bool can, uint8_t *report) {
    if (!l->ready || !can || (l->known && l->sent == l->wanted)) return false;
    l->known = true;
    l->sent = l->wanted;
    ++l->writes;
    *report = l->wanted ? 2 : 0;
    return true;
}
