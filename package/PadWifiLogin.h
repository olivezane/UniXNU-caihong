// Which login a wireless network asks for, read from the elements of its beacon (IEEE 802.11 9.4.2.23, and Microsoft's WPA element before it).
#pragma once
#include <stddef.h>
#include <stdint.h>

// The values Apple80211 uses for the upper authentication type. eapolclient logs in on a network with one of these.
enum { PadWifiLoginNone = 0, PadWifiLoginWpa = 1, PadWifiLoginWpa2 = 4 };

// The key management list of an RSN or WPA element: version, group cipher, pairwise ciphers, key management suites.
static inline bool pad_wifi_login_suites(const uint8_t *body, size_t size, const uint8_t oui[3]) {
  size_t at = 2 + 4;
  if (size < at + 2) return false;
  at += 2 + 4 * static_cast<size_t>(body[at] | body[at + 1] << 8);
  if (size < at + 2) return false;
  size_t count = body[at] | body[at + 1] << 8; at += 2;
  for (; count && size >= at + 4; count--, at += 4)
    if (body[at] == oui[0] && body[at + 1] == oui[1] && body[at + 2] == oui[2] &&
        (body[at + 3] == 1 || (oui[1] == 0x0f && body[at + 3] == 5))) return true;   // 802.1X; the RSN list also has the SHA-256 form
  return false;
}
// WPA2 is preferred when the network offers both, as wpa_supplicant does.
static inline unsigned pad_wifi_login(const uint8_t *elements, size_t size) {
  static const uint8_t rsn[3] = { 0x00, 0x0f, 0xac }, wpa[3] = { 0x00, 0x50, 0xf2 };
  unsigned found = PadWifiLoginNone;
  for (size_t at = 0; at + 2 <= size && at + 2 + elements[at + 1] <= size; at += 2 + elements[at + 1]) {
    const uint8_t *body = elements + at + 2; const size_t length = elements[at + 1];
    if (elements[at] == 48 && pad_wifi_login_suites(body, length, rsn)) return PadWifiLoginWpa2;
    if (elements[at] == 221 && length > 4 && body[0] == wpa[0] && body[1] == wpa[1] && body[2] == wpa[2] && body[3] == 1 &&
        pad_wifi_login_suites(body + 4, length - 4, wpa)) found = PadWifiLoginWpa;
  }
  return found;
}

// apple80211_key as eapolclient of macOS 27.3 sends it. The master key of a login has cipher 7 with the access point's address and
// 9 without; a length of 0 takes a key back.
struct pad_wifi_key {
  uint32_t version, length, cipher; uint16_t flags, index;
  uint8_t key[0x4c], bssid[6], rest[0x94 - 0x62];
};
static_assert(sizeof(pad_wifi_key) == 0x94 && offsetof(pad_wifi_key, key) == 0x10 && offsetof(pad_wifi_key, bssid) == 0x5c, "key layout");
// The pairwise master key is the first half of what the login gives.
static inline bool pad_wifi_is_master_key(const pad_wifi_key &k) { return (k.cipher == 7 || k.cipher == 9) && k.length >= 32 && k.length <= 64; }
