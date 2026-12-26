// SPDX-License-Identifier: BSD-2-Clause-Patent
// What an access point says it can do, from the elements of its beacon (IEEE 802.11 9.4.2): next to the rate in use this tells whether a
// slow link is the access point's or ours. C, because it is built into the wireless module too. Test: tests/pad_wifi_offer.cpp.
#pragma once
#include <stddef.h>
#include <stdint.h>

// standard: 0 older than Wi-Fi 4, else 4 (n), 5 (ac), 6 (ax), 7 (be). width in MHz.
struct pad_wifi_offer { unsigned standard, width; };

static inline struct pad_wifi_offer pad_wifi_offer_of(const uint8_t *elements, size_t size) {
  struct pad_wifi_offer offer = { 0, 20 };
  for (size_t at = 0; at + 2 <= size && at + 2 + elements[at + 1] <= size; at += 2 + elements[at + 1]) {
    const uint8_t *body = elements + at + 2;
    const size_t length = elements[at + 1];
    unsigned standard = 0, width = 0;
    switch (elements[at]) {
    case 45: standard = 4; break;                                          // HT capabilities
    case 61: if (length >= 2 && (body[1] & 3) && (body[1] & 4)) width = 40; break;  // HT operation: a second channel, any width allowed
    case 191: standard = 5; break;                                         // VHT capabilities
    case 192:                                                              // VHT operation: width, two segment centres
      if (length < 3 || !body[0]) break;
      {
        const unsigned apart = body[1] > body[2] ? body[1] - body[2] : body[2] - body[1];
        width = body[0] == 2 || (body[2] && apart == 8) ? 160 : 80;
      }
      break;
    case 255:
      if (!length) break;
      if (body[0] == 35) standard = 6;                                     // HE capabilities
      if (body[0] == 108) standard = 7;                                    // EHT capabilities
      if (body[0] == 106 && length >= 7 && (body[1] & 1) && (body[6] & 7) <= 4) width = 20u << (body[6] & 7);   // EHT operation
      break;
    }
    if (standard > offer.standard) offer.standard = standard;
    if (width > offer.width) offer.width = width;
  }
  return offer;
}
