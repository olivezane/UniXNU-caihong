// Build: clang++ -std=c++20 -fsanitize=address,undefined -I package tests/pad_wifi_login.cpp -o /tmp/t && /tmp/t
#include "PadWifiLogin.h"
#include <cassert>
#include <cstdio>
#include <vector>
using Bytes = std::vector<uint8_t>;
static Bytes rsn(std::vector<uint8_t> suites, std::vector<uint8_t> pairwise = {4}) {
  Bytes b = {48, 0, 1, 0, 0, 0x0f, 0xac, 4, (uint8_t)pairwise.size(), 0};
  for (uint8_t c : pairwise) b.insert(b.end(), {0, 0x0f, 0xac, c});
  b.insert(b.end(), {(uint8_t)suites.size(), 0});
  for (uint8_t s : suites) b.insert(b.end(), {0, 0x0f, 0xac, s});
  b.insert(b.end(), {0, 0}); b[1] = b.size() - 2; return b;
}
static Bytes wpa(uint8_t suite) {
  return {221, 22, 0, 0x50, 0xf2, 1, 1, 0, 0, 0x50, 0xf2, 2, 1, 0, 0, 0x50, 0xf2, 2, 1, 0, 0, 0x50, 0xf2, suite};
}
static Bytes operator+(Bytes a, const Bytes &b) { a.insert(a.end(), b.begin(), b.end()); return a; }
static unsigned login(const Bytes &b) { Bytes exact(b); return pad_wifi_login(exact.data(), exact.size()); }
int main() {
  const Bytes name = {0, 5, 'l', 'o', 'g', 'i', 'n'}, wmm = {221, 7, 0, 0x50, 0xf2, 2, 0, 1, 0};
  assert(login({}) == 0 && login(name) == 0 && login(name + wmm) == 0);
  assert(login(name + rsn({2})) == 0 && login(name + rsn({2, 8})) == 0 && login(name + wpa(2)) == 0);
  assert(login(name + rsn({1})) == 4 && login(name + rsn({5})) == 4 && login(name + rsn({2, 1}, {4, 2})) == 4);
  assert(login(name + wpa(1)) == 1 && login(name + wmm + wpa(1) + rsn({1})) == 4 && login(name + wpa(1) + rsn({2})) == 1);
  const Bytes full = name + wpa(1) + rsn({1}, {4, 2});
  for (size_t n = 0; n <= full.size(); n++) login(Bytes(full.begin(), full.begin() + n));   // cut off anywhere: no byte past the end is read
  for (size_t i = 0; i < full.size(); i++) for (unsigned v : {0u, 1u, 0x7fu, 0xffu}) { Bytes bad = full; bad[i] = v; login(bad); }
  pad_wifi_key k{}; k.length = 64; k.cipher = 9; assert(pad_wifi_is_master_key(k)); k.cipher = 7; assert(pad_wifi_is_master_key(k));
  k.length = 0; assert(!pad_wifi_is_master_key(k)); k.length = 5; k.cipher = 1; assert(!pad_wifi_is_master_key(k)); k.length = 65; k.cipher = 9; assert(!pad_wifi_is_master_key(k));
  puts("login networks and master keys are recognised");
}
