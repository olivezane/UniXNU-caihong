// c++ -std=c++20 -fsanitize=address,undefined -I package tests/pad_wifi_offer.cpp
#include "PadWifiOffer.h"
#include <cassert>
#include <cstdio>
#include <vector>
using Bytes = std::vector<uint8_t>;
static void is(Bytes b, unsigned standard, unsigned width) {
  // A buffer of the exact size: the address sanitizer sees every byte read behind it.
  uint8_t *exact = new uint8_t[b.size()]; for (size_t i = 0; i < b.size(); ++i) exact[i] = b[i];
  const auto o = pad_wifi_offer_of(exact, b.size()); delete[] exact;
  if (o.standard != standard || o.width != width) { printf("got %u %u, wanted %u %u\n", o.standard, o.width, standard, width); assert(false); }
}
static Bytes element(uint8_t id, Bytes body) { Bytes b{id, uint8_t(body.size())}; b.insert(b.end(), body.begin(), body.end()); return b; }
static Bytes operator+(Bytes a, const Bytes &b) { a.insert(a.end(), b.begin(), b.end()); return a; }
int main() {
  const Bytes name = element(0, {'h', 'o', 'm', 'e'}), ht = element(45, Bytes(26)), vht = element(191, Bytes(12));
  const Bytes he = element(255, Bytes{35} + Bytes(20)), eht = element(255, Bytes{108} + Bytes(12));
  const auto htOp = [](uint8_t second) { return element(61, Bytes{36, second} + Bytes(20)); };
  is({}, 0, 20); is(name, 0, 20);
  is(name + ht + htOp(0), 4, 20); is(name + ht + htOp(5), 4, 40); is(name + ht + htOp(1), 4, 20);
  is(ht + htOp(5) + vht + element(192, {0, 0, 0, 0, 0}), 5, 40);        // ac at 40 MHz: what the tablet was seen to use
  is(ht + htOp(5) + vht + element(192, {1, 42, 0, 0, 0}), 5, 80);
  is(ht + htOp(5) + vht + element(192, {1, 42, 50, 0, 0}) + he, 6, 160);
  is(ht + htOp(5) + vht + element(192, {1, 42, 155, 0, 0}) + he, 6, 80); // 80+80 counts as 80
  is(ht + htOp(5) + vht + element(192, {2, 50, 0, 0, 0}) + he, 6, 160);
  is(ht + htOp(5) + vht + he + eht + element(255, {106, 1, 0, 0, 0, 0, 3, 50, 0}), 7, 160);
  is(ht + eht + element(255, {106, 1, 0, 0, 0, 0, 4, 63, 0}), 7, 320);
  is(ht + eht + element(255, {106, 0, 0, 0, 0, 0}), 7, 20);
  const Bytes all = name + ht + htOp(5) + vht + element(192, {1, 42, 50, 0, 0}) + he + eht + element(255, {106, 1, 0, 0, 0, 0, 3, 50, 0}) + element(255, {});
  for (size_t n = 0; n <= all.size(); ++n) { uint8_t *cut = new uint8_t[n]; for (size_t i = 0; i < n; ++i) cut[i] = all[i]; (void)pad_wifi_offer_of(cut, n); delete[] cut; }
  puts("ok");
}
