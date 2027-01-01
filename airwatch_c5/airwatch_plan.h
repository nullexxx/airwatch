// Which 5 GHz channel next. Plain C++: tools/plan_test.cpp runs it on a PC, and
// tools/sched_sim.py reads the lists and works out the odds of hearing a router.
//
// A round is 10 stops: four of the busy channels, a radar channel, the other four,
// then 165 or a second radar channel in turn. Chosen on the owner's own record (14
// drives, ~10,900 routers, Dec 2026): 24 of them on 165, about one in ten on a radar
// channel although each of those got a sixteenth of the time (two of the county fire
// department's vehicle routers on 144 among them).
#pragma once
#include <cstddef>
#include <cstdint>

constexpr uint32_t DWELL_MS = 110;     // one beacon interval (102.4 ms) + the channel change; no Bluetooth sharing the radio here
// A change that takes longer leaves less than a beacon interval of that stop (logged: c5_hop_slow=)
constexpr uint32_t HOP_SLOW_US = DWELL_MS * 1000 - 102400;
static const uint8_t BASE_CH[] = {36, 40, 44, 48, 149, 153, 157, 161};   // every round
constexpr uint8_t    HALF_CH = 165;                                      // every other round
// Radar (DFS) channels, in the order of their visits, three in two rounds: the ones with
// the most routers twice, half the list apart. Once through: 16 rounds, ~18 s.
static const uint8_t DFS_CH[] = {100, 56, 52, 132, 108, 104, 144, 112, 116, 64, 120, 60,
                                 100, 124, 52, 132, 128, 104, 144, 136, 116, 64, 140, 60};
constexpr size_t NUM_BASE = sizeof(BASE_CH), NUM_DFS = sizeof(DFS_CH);

struct ChannelPlan {
  size_t stop = 0;                     // within two rounds
  size_t radar = 0;                    // next of DFS_CH

  uint8_t next(bool radarOn) {
    constexpr size_t HALF = NUM_BASE / 2, ROUND = NUM_BASE + 2;
    for (;;) {
      const size_t s = stop % ROUND;
      const bool second = stop >= ROUND;
      stop = (stop + 1) % (2 * ROUND);
      if (s < HALF) return BASE_CH[s];
      if (s > HALF && s <= NUM_BASE) return BASE_CH[s - 1];
      if (s > NUM_BASE && !second) return HALF_CH;
      if (!radarOn) continue;          // the stop after it, at once
      const uint8_t ch = DFS_CH[radar];
      radar = (radar + 1) % NUM_DFS;
      return ch;
    }
  }
  uint8_t peek(bool radarOn) const { ChannelPlan c = *this; return c.next(radarOn); }
};
