// A bad update on a helper board: does it find its own way back? The board's own
// crash guard (airwatch_bt/airwatch_helper.h, copied out by tools/extract.py into
// guard_boot.inc and guard_tick.inc; airwatch_c5 has the same file). Without it a
// helper with a bad build could only be reached with a USB cable.
#include <cstdint>
#include <cstdio>
#include <map>
#include <string>

struct String : std::string {
  using std::string::string;
  String(const std::string& s) : std::string(s) {}
};
static std::map<std::string, std::string> nvsText;              // survives restarts
static std::map<std::string, uint8_t> nvsByte;
struct Preferences {
  bool begin(const char*, bool) { return true; }
  void end() {}
  uint8_t getUChar(const char* k, uint8_t d) { return nvsByte.count(k) ? nvsByte[k] : d; }
  void putUChar(const char* k, uint8_t v) { nvsByte[k] = v; }
  String getString(const char* k, const char* d) { return nvsText.count(k) ? String(nvsText[k]) : String(d); }
  void putString(const char* k, const char* v) { nvsText[k] = v; }
};
enum esp_reset_reason_t { ESP_RST_POWERON, ESP_RST_SW, ESP_RST_PANIC, ESP_RST_INT_WDT, ESP_RST_TASK_WDT, ESP_RST_WDT,
                          ESP_RST_BROWNOUT };
struct esp_partition_t { const char* build; };
constexpr int ESP_OK = 0;
static esp_partition_t slots[2] = {{"old"}, {"new"}};
static int running = 0, bootNext = 0;                           // which slot
static esp_reset_reason_t why = ESP_RST_POWERON;
static bool setBootFails = false;
static esp_reset_reason_t esp_reset_reason() { return why; }
static const esp_partition_t* esp_ota_get_next_update_partition(const void*) { return &slots[1 - running]; }
static int esp_ota_set_boot_partition(const esp_partition_t* p) {
  if (setBootFails) return -1;
  bootNext = static_cast<int>(p - slots);
  return ESP_OK;
}
struct Restart {};
[[noreturn]] static void esp_restart() { throw Restart{}; }
static void delay(int) {}
struct { template <class... A> void printf(const char*, A...) {} } Serial;
#define HELPER_NAME "test"
#define AIRWATCH_BUILD (slots[running].build)
static uint8_t  hRolledBack = 0;
static uint32_t hConfigAt = 0;

#include "guard_boot.inc"
template <int START>                                            // its static variables are new at every start
#include "guard_tick.inc"

// One start of the board: up to runMs, hearing the main board from hearsAt on (0 = never).
// Returns true when the guard restarted it.
template <int START>
static bool start(esp_reset_reason_t reason, uint32_t runMs, uint32_t hearsAt) {
  running = bootNext;
  why = reason;
  hRolledBack = 0;
  hConfigAt = 0;
  try {
    helperGuardBoot();
    for (uint32_t now = 0; now < runMs; now += 500) {
      if (hearsAt && now >= hearsAt) hConfigAt = now;
      helperGuardTick<START>(now);
    }
  } catch (const Restart&) { return true; }
  return false;
}
static void installed() {                                       // an update has just been written
  nvsText.clear(); nvsByte.clear();
  running = 0; bootNext = 1;
  setBootFails = false;
  nvsText["pending"] = "new";
}
static int wrong = 0;
static void check(bool ok, const char* what) {
  if (!ok) { ++wrong; std::printf("wrong: %s\n", what); }
}

int main() {
  installed();
  check(!start<0>(ESP_RST_SW, 70000, 5000) && nvsText["pending"].empty(), "a good build is kept after a minute");
  for (int i = 0; i < 9; ++i) check(!start<1>(ESP_RST_PANIC, 5000, 0), "a kept build is not undone by later crashes");
  check(bootNext == 1, "... and stays");

  installed();
  check(!start<2>(ESP_RST_SW, 3000, 0) && !start<3>(ESP_RST_PANIC, 3000, 0) && !start<4>(ESP_RST_TASK_WDT, 3000, 0), "two crashes: still tried");
  check(start<5>(ESP_RST_INT_WDT, 3000, 0) && bootNext == 0, "the third crash goes back to the old build");
  check(!start<6>(ESP_RST_SW, 50000, 2000) && running == 0 && hRolledBack == 1, "the old build says it undid an update");
  check(!start<7>(ESP_RST_POWERON, 50000, 0) && hRolledBack == 1, "... also after a power cut, until the main board heard it");
  check(!start<8>(ESP_RST_POWERON, 200000, 2000) && hRolledBack == 0 && nvsByte["rolled"] == 0, "... then no more");
  check(!start<9>(ESP_RST_PANIC, 200000, 0) && bootNext == 0, "a crash of the old build does not bring the bad one back");

  installed();
  check(!start<10>(ESP_RST_SW, 179000, 0) && bootNext == 1, "never hears the main board: waits three minutes");
  check(start<11>(ESP_RST_POWERON, 190000, 0) && bootNext == 0, "... then goes back");
  check(!start<18>(ESP_RST_SW, 50000, 2000) && running == 0 && hRolledBack == 1, "... and the old build says so");

  installed();
  check(!start<12>(ESP_RST_SW, 170000, 100000) && nvsText["pending"].empty(), "hears it late, in time: kept");

  installed();                                                  // the car is switched off and on
  check(!start<13>(ESP_RST_SW, 20000, 2000), "switched off early");
  for (int i = 0; i < 20; ++i) check(!start<14>(i % 2 ? ESP_RST_POWERON : ESP_RST_BROWNOUT, 20000, 2000), "power cuts are no crashes");
  check(bootNext == 1 && nvsText["pending"] == "new", "... still on trial");
  check(!start<15>(ESP_RST_POWERON, 70000, 2000) && nvsText["pending"].empty(), "... and kept once it runs a minute");

  installed();                                                  // the other slot will not take the boot
  setBootFails = true;
  for (int i = 0; i < 6; ++i) check(!start<16>(ESP_RST_PANIC, 3000, 0), "no way back: it goes on, no restart loop");
  check(!start<17>(ESP_RST_POWERON, 200000, 2000) && nvsText["pending"].empty(), "... and is kept if it runs after all");

  if (wrong) { std::printf("%d wrong\n", wrong); return 1; }
  std::printf("helper guard: three crashes or three minutes of silence bring the old build back; power cuts do not\n");
  return 0;
}
