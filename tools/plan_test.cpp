// The 5 GHz board's channel order (airwatch_c5/airwatch_plan.h). With --cycle it
// prints one whole cycle, which must be the one tools/sched_sim.py works with.
#include "../airwatch_c5/airwatch_plan.h"
#include "../airwatch_c5/airwatch_link.h"
#include <cstdio>
#include <cstring>
#include <map>
#include <vector>

static int wrong = 0;
static void check(bool ok, const char* what, int ch = 0) {
  if (!ok) { ++wrong; std::printf("wrong: %s (%d)\n", what, ch); }
}

int main(int argc, char** argv) {
  constexpr size_t ROUND = NUM_BASE + 2, CYCLE = ROUND * NUM_DFS * 2 / 3;
  static_assert(NUM_DFS % 3 == 0 && CYCLE % (2 * ROUND) == 0, "three radar visits in two rounds: the list must come out even");
  ChannelPlan p;
  if (argc > 1 && !std::strcmp(argv[1], "--cycle")) {
    for (size_t i = 0; i < CYCLE; ++i) std::printf("%u\n", p.next(true));
    return 0;
  }
  std::vector<int> c;
  for (size_t i = 0; i < CYCLE; ++i) {
    const uint8_t ahead = p.peek(true);
    c.push_back(p.next(true));
    check(ahead == c.back(), "peek is the next stop and moves nothing", ahead);
  }
  check(p.stop == 0 && p.radar == 0, "a cycle ends where it began");
  std::map<int, std::vector<size_t>> at;
  for (size_t i = 0; i < c.size(); ++i) at[c[i]].push_back(i);
  check(at.size() == sizeof(LINK_5G_CHANNELS), "every channel of the board's status is visited", static_cast<int>(at.size()));
  for (uint8_t ch : LINK_5G_CHANNELS) {
    check(at.count(ch) != 0, "missing", ch);
    size_t longest = 0;
    const auto& v = at[ch];
    for (size_t i = 0; i < v.size(); ++i) {
      const size_t gap = (i + 1 < v.size() ? v[i + 1] : v[0] + CYCLE) - v[i];
      if (gap > longest) longest = gap;
    }
    const bool radar = ch >= 52 && ch <= 144;
    if (ch == HALF_CH) check(longest == 2 * ROUND, "every other round", ch);
    else if (!radar) check(longest == ROUND, "every round", ch);
    else check(longest <= (v.size() > 1 ? CYCLE / 2 : CYCLE), "a radar channel's longest wait", ch);
  }
  for (size_t i = 0; i < c.size(); ++i) check(c[i] != c[(i + 1) % c.size()], "never twice in a row", c[i]);

  ChannelPlan off;                     // radar channels switched off ('d'), at any point
  for (int i = 0; i < 500; ++i) {
    const uint8_t ch = off.next(false);
    check(ch < 52 || ch > 144, "a radar channel while they are off", ch);
    if (i % 37 == 0) off.next(true);
  }
  if (wrong) { std::printf("%d wrong\n", wrong); return 1; }
  std::printf("5 GHz plan: busy channels every round, 165 every other, every radar channel in %.1f s, the busy ones twice\n",
              CYCLE * DWELL_MS / 1000.0);
  return 0;
}
