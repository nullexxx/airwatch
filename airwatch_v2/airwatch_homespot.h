// AirWatch: where home is, learned from the GPS while parked next to your own
// Wi-Fi. The pure part, in its own file so the same code runs on the board and
// on a PC (tools/homespot_test.cpp). Plain C++: no Arduino calls.
#pragma once
#include <cmath>
#include <cstdint>

// (moved here unchanged from airwatch_v2.ino)
static inline float metersBetween(float aLat, float aLon, float bLat, float bLon) {
  const float dy = (aLat - bLat) * 111320.0f;
  const float dx = (aLon - bLon) * 111320.0f * cosf(aLat * 0.01745329f);
  return sqrtf(dx * dx + dy * dy);
}

// The home spot was taken from whichever single fix was current when the stop
// had lasted long enough. A receiver that has just woken, or sits under a
// carport, can report a position hundreds of metres off for a second or two
// while saying it is stopped: one such fix was learned as home, or, parked at
// home for five minutes, read as "you moved" and replaced the spot. Now the
// position itself has to hold: every fix within HOME_SPOT_HOLD_M of where the
// count began, for the whole time. A fix further off starts the count again
// from there, so a jump that does not last is never used.
constexpr float HOME_SPOT_HOLD_M = 30.0f;
struct HomeSpotVote {
  float    lat = 0, lon = 0;   // where the count began
  uint32_t since = 0;          // millis() then
  bool     on = false;
};
static inline void homeVoteClear(HomeSpotVote& v) { v.on = false; }
// One stopped fix next to your Wi-Fi: how long (ms) the position has held.
static inline uint32_t homeVoteHeld(HomeSpotVote& v, uint32_t now, float lat, float lon) {
  if (!v.on || metersBetween(lat, lon, v.lat, v.lon) > HOME_SPOT_HOLD_M) {
    v.lat = lat; v.lon = lon; v.since = now; v.on = true;
  }
  return now - v.since;
}

// Parked next to your Wi-Fi d metres from the saved spot (not far enough to
// have moved house): the share of the way the saved spot moves toward today's,
// once per power-up. Close by, a fifth (parking is not always in the same
// place). Beyond joinM, the distance within which the board joins the Wi-Fi at
// once, the saved spot is plainly off (a wrong HOME_LAT / HOME_LON, a bad
// first fix): a fifth a day left the board several drives outside its own
// home area, where it does not join at all, so it goes half way.
static inline float homeRefineShare(float d, float joinM) {
  return d <= 10.0f ? 0.0f : d <= joinM ? 0.2f : 0.5f;
}

// Inside the home area: join now, or wait a moment? It used to join the second
// the GPS said "within 75 m", however faint the Wi-Fi: rolling up the street at
// 12-15 mph with -82 dBm the join ran out its 20 s and restarted the board, and
// the logs waited for the tries after that (drives 332 and 339, Dec 2026). A
// join at a good signal takes about a second, so waiting for one costs less
// than a failed try.
//   heard      home heard in the last few seconds; rssi = its strongest access point
//   mph        speed now: one reading under 10 mph used to be enough to start
//   stoppedMs  stopped this long (0 = moving)
//   insideMs   in the area and under HOME_ROLL_MPH this long
constexpr float    HOME_ROLL_MPH        = 10.0f;
constexpr int      HOME_ROLL_RSSI       = -70;      // still rolling: only at this or better
constexpr int      HOME_STOP_RSSI       = -78;      // stopped HOME_STOP_MS: at this or better
constexpr uint32_t HOME_STOP_MS         = 2000;
constexpr uint32_t HOME_STOP_ANYWAY_MS  = 8000;     // stopped this long: whatever the signal (it will not get better)
constexpr uint32_t HOME_INSIDE_ANYWAY_MS = 30000;   // a GPS that never quite says "stopped"
enum HomeGo : uint8_t { HOME_GO_JOIN, HOME_GO_ROLLING, HOME_GO_WEAK };
static inline HomeGo homeInsideGo(bool heard, int rssi, float mph, uint32_t stoppedMs, uint32_t insideMs) {
  if (mph >= HOME_ROLL_MPH) return HOME_GO_ROLLING;
  if (heard && rssi >= HOME_ROLL_RSSI) return HOME_GO_JOIN;
  if (heard && rssi >= HOME_STOP_RSSI && stoppedMs >= HOME_STOP_MS) return HOME_GO_JOIN;
  if (stoppedMs >= HOME_STOP_ANYWAY_MS || insideMs >= HOME_INSIDE_ANYWAY_MS) return HOME_GO_JOIN;
  return HOME_GO_WEAK;
}

// The wait after the n-th failed try in a row (n from 1): 5 s, 10 s, 20 s ... 5 min.
// It began at 20 s, longer than many people stay in the car. After a crash or a
// power dip it still does: that one must not turn into a restart loop.
static inline uint32_t homeRetryWaitMs(uint32_t n, bool crashed) {
  const uint32_t first = crashed ? 20000UL : 5000UL, most = 300000UL;
  uint32_t wait = first;
  while (n-- > 1 && wait < most) wait *= 2;
  return wait < most ? wait : most;
}

// Which listed access point a try goes to, counted on from the one just heard
// (0 = that one). turn = failed tries so far. Every other try is the one heard,
// the first two both: a first try usually fails for being made too far out, and
// the next one used to go to an access point that might be out of reach, for
// another 20 s, until a power cycle cleared the count.
static inline uint32_t homeJoinStep(uint32_t turn) {
  return (turn < 2 || (turn & 1u)) ? 0u : turn / 2u;
}
