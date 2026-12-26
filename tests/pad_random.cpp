// c++ -std=c++20 -fsanitize=address,undefined -I package tests/pad_random.cpp
#include "PadRandom.h"
#include <cassert>
#include <cstdio>
#include <vector>
int main() {
  std::vector<uint32_t> words; size_t next = 0; unsigned busy = 0, left = 0, waits = 0; bool early = false;
  auto read = [&](unsigned at) -> uint32_t {
    if (at == 4) { if (left) { --left; return 0xfffffffe; } return next < words.size() ? 1 : 0; }
    if (left) early = true;
    left = busy; return words[next++];
  };
  auto wait = [&] { ++waits; };
  auto start = [&](std::vector<uint32_t> w, unsigned b) { words = w; next = waits = 0; busy = left = b; };
  uint32_t out[5] = {0, 0, 0, 0, 0xabcd};
  start({5, 6, 5, 7}, 3); assert(padRandomFill(out, 4, read, wait) == PadRandomGood);
  assert(out[0] == 5 && out[3] == 7 && out[4] == 0xabcd && waits == 12 && !early);   // each word waited for, none too many
  start({5, 6, 6, 7}, 0); assert(padRandomFill(out, 4, read, wait) == PadRandomStuck);
  start({0, 1}, 0); assert(padRandomFill(out, 2, read, wait) == PadRandomStuck);
  start({1, ~0u}, 0); assert(padRandomFill(out, 2, read, wait) == PadRandomStuck);
  start({5}, 0); assert(padRandomFill(out, 2, read, wait) == PadRandomNoAnswer && waits == 1000);   // 10 ms, then given up
  puts("ok");
}
