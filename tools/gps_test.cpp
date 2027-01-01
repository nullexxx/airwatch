// The board's own GPS reader (airwatch_v2.ino, copied out by tools/extract.py into
// gps_code.inc): every mark, alert and "am I home" rests on it. Fed the way the
// module sends: byte by byte, cut off, damaged, without a fix.
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <string>
#include <sys/time.h>

static uint32_t nowMs = 1000;
static uint32_t millis() { return nowMs; }
static time_t boardClock = 0;                                   // not this PC's
static int clockSets = 0;
static time_t boardTime(time_t*) { return boardClock; }
static int boardSetTime(const struct timeval* tv, const void*) { boardClock = tv->tv_sec; ++clockSets; return 0; }
struct { template <class... A> void printf(const char*, A...) {} } Console;
struct Wire {
  std::string in;
  size_t at = 0;
  int available() { return static_cast<int>(in.size() - at); }
  int read() { return static_cast<unsigned char>(in[at++]); }
} Serial1;
#define ENABLE_GPS 1
#define time(x) boardTime(x)
#define settimeofday(a, b) boardSetTime(a, b)
#include "gps_code.inc"
#undef time
#undef settimeofday

static int wrong = 0;
static void check(bool ok, const char* what) {
  if (!ok) { ++wrong; std::printf("wrong: %s\n", what); }
}
static std::string line(const std::string& body) {              // with its checksum
  uint8_t sum = 0;
  for (char c : body) sum ^= static_cast<uint8_t>(c);
  char end[8];
  std::snprintf(end, sizeof(end), "*%02X\r\n", sum);
  return "$" + body + end;
}
static void feed(const std::string& s) { Serial1.in = s; Serial1.at = 0; gpsPoll(); }
static void fresh() { feed("\r\n"); gps = GpsState{}; boardClock = 0; clockSets = 0; nowMs = 100000; }
static bool near(double a, double b) { return std::fabs(a - b) < 1e-5; }
static std::string rmc(const char* status, const char* lat, const char* lon, const char* knots, const char* mode,
                       const char* hms = "182541.00", const char* dmy = "311226") {
  return line(std::string("GNRMC,") + hms + "," + status + "," + lat + "," + lon + "," + knots + ",084.4," + dmy + ",,," + mode);
}

int main() {
  const char *LAT = "3739.0054,N", *LON = "07728.1406,W";
  fresh();
  feed(rmc("A", LAT, LON, "35.0", "A"));
  check(gps.fix && near(gps.lat, 37.650090) && near(gps.lon, -77.469010), "a position, west is negative");
  check(std::fabs(gps.speedMph - 40.277f) < 0.01f, "knots to mph");
  check(gpsFixFresh(nowMs), "fresh fix");
  check(gps.clockSet && boardClock == 1798741541, "the clock: 2026-12-31 18:25:41 UTC");
  check(!gpsFixFresh(nowMs + GPS_FIX_FRESH_MS), "a fix goes stale");
  check(gpsFixFresh(nowMs - 5), "a now taken just before the sentence");

  // south and east, and the same line in pieces of one byte, cut by another's start
  fresh();
  feed(rmc("A", "3352.1000,S", "15112.6000,E", "0", "D"));
  check(near(gps.lat, -33.868333) && near(gps.lon, 151.21), "south and east");
  fresh();
  for (char c : rmc("A", LAT, LON, "1", "A")) feed(std::string(1, c));
  check(gps.fix && gps.sentences == 1, "byte by byte");
  fresh();
  const std::string whole = rmc("A", LAT, LON, "1", "A");
  feed(whole.substr(0, 30) + whole);
  check(gps.fix && gps.sentences == 1 && gps.badChecksums == 0, "a cut line, then a whole one");

  // damage is never a position
  for (size_t i = 1; i + 5 < whole.size(); ++i) {
    fresh();
    std::string bad = whole;
    bad[i] = static_cast<char>(bad[i] ^ 0x01);
    feed(bad);
    check(!gps.fix && !gps.clockSet, "one damaged byte");
  }
  for (size_t n = 0; n + 2 < whole.size(); ++n) {
    fresh();
    feed(whole.substr(0, n) + "\r\n");
    check(!gps.fix, "a line cut short");
  }
  fresh();
  feed("$" + std::string(5000, 'A') + "\r\n" + std::string(300, ',') + "\n$*\n$*0\n$*00\n$,,,,,,*00\n" + line("") + line("GP") +
       line("GNRMC") + line("GNRMC,,,,,,,,,,,,") + line("GNGGA,,,,,,,,") + line("GNRMC,1,A," + std::string(40, ',')));
  check(!gpsFixFresh(nowMs) && !gps.clockSet, "junk");        // ("A" without a position sets the flag, and is no fix)
  feed(whole);
  check(gps.fix, "and it still reads after junk");
  uint32_t seed = 7;                                            // any bytes: the sanitizers watch
  for (int i = 0; i < 20000; ++i) {
    std::string s;
    for (int k = 0; k < 90; ++k) {
      seed = seed * 1664525u + 1013904223u;
      s += (seed >> 28) < 3 ? "$,*\r\nAG"[(seed >> 8) % 7] : whole[(seed >> 8) % whole.size()];
    }
    feed(s);
  }

  // "A" is not enough: estimated, typed-in and simulated positions are no fix
  for (const char* mode : {"E", "M", "S", "N"}) {
    fresh();
    feed(rmc("A", LAT, LON, "1", mode));
    check(!gps.fix && !gpsFixFresh(nowMs), "a position that was not measured");
  }
  fresh();
  feed(line("GPRMC,182541.00,A,3739.0054,N,07728.1406,W,35.0,084.4,311226,,"));
  check(gps.fix, "an older module without the mode field");
  fresh();
  feed(rmc("A", "0000.0000,N", "00000.0000,E", "0", "A"));
  check(!gps.fix && gps.clockSet, "0,0 is no place, its time is good");
  fresh();
  feed(rmc("A", LAT, LON, "1", "A"));
  feed(rmc("V", ",", ",", "", "N"));
  check(!gps.fix && !gpsFixFresh(nowMs), "the fix is lost at once (a garage)");

  // a poor fix (HDOP), only while the module still says so
  fresh();
  feed(rmc("A", LAT, LON, "1", "A") + line("GNGGA,182541.00,3739.0054,N,07728.1406,W,1,04,25.0,60.0,M,-33.0,M,,"));
  check(gps.sats == 4 && gps.fix && !gpsFixFresh(nowMs), "a poor fix is not used");
  feed(line("GNGGA,182542.00,3739.0054,N,07728.1406,W,1,11,0.9,60.0,M,-33.0,M,,"));
  check(gps.sats == 11 && gpsFixFresh(nowMs), "a good one is");

  // the clock
  struct { const char *hms, *dmy; bool sets; const char* what; } clocks[] = {
    {"000000.00", "010127", true, "new year"}, {"235959.00", "280228", true, "the day before a leap day"},
    {"120000.00", "290228", true, "a leap day"}, {"120000.00", "160507", false, "a module a week-number turn behind (2007)"},
    {"120000.00", "320127", false, "day 32"}, {"120000.00", "011327", false, "month 13"}, {"250000.00", "010127", false, "hour 25"},
    {"", "", false, "no time yet"}, {"12a000.00", "010127", false, "a letter in it"}};
  for (const auto& c : clocks) {
    fresh();
    feed(rmc("A", LAT, LON, "1", "A", c.hms, c.dmy));
    check(gps.clockSet == c.sets && gps.fix, c.what);
  }
  fresh();
  feed(rmc("A", LAT, LON, "1", "A", "120000.00", "290228"));
  const time_t leap = boardClock;
  feed(rmc("A", LAT, LON, "1", "A", "120000.00", "010328"));
  check(boardClock - leap == 86400, "the day after the leap day");
  boardClock += 2;
  feed(rmc("A", LAT, LON, "1", "A", "120000.00", "010328"));
  check(clockSets == 2, "2 s off is left alone");
  boardClock += 1;
  feed(rmc("A", LAT, LON, "1", "A", "120000.00", "010328"));
  check(clockSets == 3, "3 s off is set again");

  if (wrong) { std::printf("%d wrong\n", wrong); return 1; }
  std::printf("GPS: positions, speed and clock right; damaged, cut, estimated and empty ones are never a position\n");
  return 0;
}
