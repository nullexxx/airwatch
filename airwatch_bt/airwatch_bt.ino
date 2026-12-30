/*
 * AirWatch Bluetooth board (Seeed XIAO ESP32-S3, ESP32-C3 or ESP32-C6)
 * ===================================================================
 * The three-board AirWatch (docs/perfboard.md): this board listens to
 * Bluetooth LE full time and passes every advert it hears to the main board,
 * which matches it against the signatures, alerts and logs it, exactly as if
 * it had heard it itself. With this board running, the main board's own
 * Bluetooth scan is off and its Wi-Fi gets the radio all the time.
 *
 * By default it never transmits over the air: the scan is passive (no scan
 * requests). Only when the main board's build says so (BT_ACTIVE_SCAN 1) does it
 * ask scannable devices for their extra data, under a random address made
 * anew at each start; the chip's own address is never sent.
 *
 * Any of the three XIAOs works, in the same spot with the same wires: the job
 * (one radio, two wires) needs little, and all three have a BLE 5 radio. The
 * board tells the main board its chip, and the builder makes the matching
 * build, so updates keep working if you swap one for another (flash the new
 * one by USB first). On the C6 the external antenna socket is switched on
 * (the case's pigtail goes there); define BT_ONBOARD_ANTENNA to use its
 * built-in one instead.
 *
 * First install by USB (once; after that the main board updates it at home),
 * with FQBN esp32:esp32:XIAO_ESP32S3, XIAO_ESP32C3 or XIAO_ESP32C6 (BLE 5 is
 * switched on by build_opt.h in this folder, nothing to add):
 *   arduino-cli compile --fqbn esp32:esp32:XIAO_ESP32C6 --upload -p PORT airwatch_bt
 * Libraries: NimBLE-Arduino 2.6.0 (as the main firmware).
 *
 * USB serial (115200), for checking it on the bench: a summary every 10 s.
 *   s summary now | v print every advert sent on/off | h help
 *
 * Wires: D6 (TX) -> main board D10, D7 (RX) <- main board D0, 5V, GND.
 */
#include <Arduino.h>

// Adverts wait in NimBLE's own buffers until its task gets to them. The library
// has 8, and drops what does not fit without telling anyone, so in a crowd the
// adverts lost there would show nowhere ("lost 0"). build_opt.h asks for 24
// (about 4 KB more RAM). Not more: on the ESP32-S3 and -C3 they then wait in a
// queue of 32 (fixed in the library), and a full queue does not drop, it stops
// the Bluetooth controller. On the C6 the number goes to its controller.
// Checked before the library's header, which would fill in its own number.
#if !defined(MYNEWT_VAL_BLE_TRANSPORT_EVT_DISCARDABLE_COUNT)
  #error "build_opt.h (next to this file) is out of date: it also sets NimBLE's advert buffers"
#elif MYNEWT_VAL_BLE_TRANSPORT_EVT_DISCARDABLE_COUNT > 24
  #error "more than 24 advert buffers can fill NimBLE's event queue (32) and block the Bluetooth controller"
#endif
#include <NimBLEDevice.h>
#include <esp_random.h>

#define HELPER_ROLE  LINK_ROLE_BT
#define HELPER_NAME  "BT"
#define LINK_RX_PIN  D7          // <- main board D0  (S3 GPIO44, C3 GPIO20, C6 GPIO17)
#define LINK_TX_PIN  D6          // -> main board D10 (S3 GPIO43, C3 GPIO21, C6 GPIO16)
#if !(CONFIG_IDF_TARGET_ESP32S3 || CONFIG_IDF_TARGET_ESP32C3 || CONFIG_IDF_TARGET_ESP32C6)
  #error "The Bluetooth board is a XIAO ESP32-S3, ESP32-C3 or ESP32-C6"
#endif
#include "airwatch_helper.h"

// BLE 5 (extended adverts, long range), always: build_opt.h next to this file
// passes NimBLE's switch to every file of the build, the library included (the
// Arduino IDE and arduino-cli both read it). Without it BLE 5 adverts would go
// unheard, so a build without it stops here.
#if (defined(MYNEWT_VAL_BLE_EXT_ADV) && MYNEWT_VAL_BLE_EXT_ADV) || \
    (defined(CONFIG_BT_NIMBLE_EXT_ADV) && CONFIG_BT_NIMBLE_EXT_ADV)
  #define AIRWATCH_BLE5 1
#else
  #error "BLE 5 is off: build_opt.h (next to this file) is missing - it switches BLE 5 on"
#endif

// Full time: the window is the whole interval. With long range on (only
// with the main board's "bt coded on") the two radio modes get half
// each, 100 % in all: the same window on both, as NimBLE sets them, and never
// more than the radio has (asking for 100 % in both may be refused).
constexpr uint16_t SCAN_INTERVAL_MS     = 100;
constexpr uint16_t SCAN_WINDOW_MS       = 100;
constexpr uint16_t SCAN_WINDOW_BOTH_MS  = 50;
// The same device saying the same thing again within this time is not sent
// again (counted as a repeat): 4 updates a second per device is plenty for
// presence and signal strength, and keeps a crowd of phones off the wire.
constexpr uint32_t REPEAT_MS        = 250;
constexpr uint32_t STALL_RESTART_MS = 30000;   // scanning but nothing heard this long: restart it
constexpr uint32_t ACTIVE_RETRY_MS  = 60000;   // the active scan would not start: passive this long, then again

static bool longRange = false;          // the main board's setting (CONFIG)
static bool codedRefused = false;       // the radio would not scan long range: regular only
static volatile bool verbose = false;
// Adverts for the console (verbose): loop() prints them. Printing in the callback
// would hold up NimBLE's task, and with it the adverts behind.
struct Shown { uint8_t le[6]; int8_t rssi; uint8_t len; };
static QueueHandle_t shownQ = nullptr;
static volatile uint32_t hCoded = 0;    // long-range adverts heard

// ---- repeats: a small table of (address + advert) fingerprints ----
constexpr size_t REPEAT_SLOTS = 1024;
static uint32_t repKey[REPEAT_SLOTS];
static uint32_t repAt[REPEAT_SLOTS];

static uint32_t fnv(const uint8_t* p, size_t n, uint32_t h = 2166136261UL) {
  while (n--) h = (h ^ *p++) * 16777619UL;
  return h;
}

// reply: an answer to a scan request is not a repeat of an advert with the same (or no) contents.
static uint32_t repeatKey(const uint8_t* addr, bool reply, const uint8_t* payload, size_t len) {
  return fnv(payload, len, fnv(addr, 6) ^ (reply ? 0x5CA45B5EUL : 0UL));
}

static bool isRepeat(const uint8_t* addr, bool reply, const uint8_t* payload, size_t len, uint32_t now) {
  uint32_t key = repeatKey(addr, reply, payload, len);
  if (key == 0) key = 1;
  const size_t slot = key % REPEAT_SLOTS;
  if (repKey[slot] == key && now - repAt[slot] < REPEAT_MS) return true;
  repKey[slot] = key;
  repAt[slot] = now;
  return false;
}

// It did not go out (link busy): the next one is not a repeat.
static void forgetRepeat(const uint8_t* addr, bool reply, const uint8_t* payload, size_t len) {
  uint32_t key = repeatKey(addr, reply, payload, len);
  if (key == 0) key = 1;
  if (repKey[key % REPEAT_SLOTS] == key) repKey[key % REPEAT_SLOTS] = 0;
}

// ---- the scan (NimBLE host task) ----
// One advert (or a reply to our scan request) on its way to the main board.
// flags: LINK_ADV_... wasCut: only its first part was received.
static void forwardAdvert(const uint8_t* le, bool isPublic, int8_t rssi, uint8_t flags,
                          const uint8_t* data, size_t total, bool wasCut) {
  const bool reply = (flags & LINK_ADV_REPLY) != 0;
  // Replies are no adverts: counted by the main board (bt_replies=), so that
  // "heard" means the same with active scanning on and off.
  if (!reply) hBump(hHeard);
  if (flags & LINK_ADV_CODED) hBump(hCoded);
  // The link carries 255 bytes of an advert. Longer ones (BLE 5 allows up to
  // 1650) are counted, so real drives show whether they happen at all before
  // the link changes for them.
  const size_t len = std::min<size_t>(total, 255);
  if (isRepeat(le, reply, data, len, millis())) { hBump(hShed); return; }
  LinkBleAdv a{};
  memcpy(a.addr, le, 6);
  a.addrType = isPublic ? 0 : 1;
  a.rssi = rssi;
  a.flags = flags;
  a.len = static_cast<uint8_t>(len);
  if (helperQueue(LINK_BLE_ADV, &a, sizeof(a), data, len)) {
    hBump(hSent);
    if (wasCut || total > 255) hBump(hCut);    // sent, but only its first part
    if (verbose && shownQ) {
      Shown s{};
      memcpy(s.le, le, 6);
      s.rssi = a.rssi;
      s.len = static_cast<uint8_t>(len);
      xQueueSend(shownQ, &s, 0);               // full: not shown (it was sent all the same)
    }
  } else {
    forgetRepeat(le, reply, data, len);
  }
}

// Passive scan (the default): through the library.
class Callbacks : public NimBLEScanCallbacks {
  void onResult(const NimBLEAdvertisedDevice* dev) override {
    if (!dev) return;
    const NimBLEAddress& addr = dev->getAddress();
    const uint8_t* le = addr.getVal();
    if (!le) return;
    const std::vector<uint8_t>& payload = dev->getPayload();
    const bool legacy = dev->isLegacyAdvertisement();
    const bool directed = legacy && dev->getAdvType() == 1;      // ADV_DIRECT_IND
    const uint8_t props = (legacy ? 16 : 0) | (dev->isConnectable() ? 1 : 0) | (dev->isScannable() ? 2 : 0) | (directed ? 5 : 0);
    const bool coded = dev->getPrimaryPhy() == BLE_HCI_LE_PHY_CODED || dev->getSecondaryPhy() == BLE_HCI_LE_PHY_CODED;
    forwardAdvert(le, addr.getType() == BLE_ADDR_PUBLIC, static_cast<int8_t>(dev->getRSSI()),
                  linkAdvFlags(props, coded), payload.data(), payload.size(), false);
  }
  void onScanEnd(const NimBLEScanResults&, int) override { hListening = false; }
};
static Callbacks callbacks;

// ---- active scan (off unless the main board's build has BT_ACTIVE_SCAN 1) ----
// Asks every scannable device for its scan response, as a phone does. Not
// through the library's scan: that one holds an advert back until its reply is
// in, and merges the two. Here each report goes on the moment it arrives, so
// asking never delays an alert, and the main board can tell what only a reply said.
static bool activeWanted = false;       // the main board's setting (CONFIG)
static bool activeRefused = false;      // it would not start: passive, tried again every minute

// Our address in the scan requests: random, made once at each start. The
// chip's own (public, the same for ever) is never sent: if the random one cannot
// be set, there is no active scan. Set again before every start of the scan,
// because a restart of the Bluetooth stack forgets it.
static bool setOwnRandomAddress() {
  static uint8_t own[6];                // least-significant byte first
  static bool made = false;
  if (!made) {
    esp_fill_random(own, sizeof(own));
    own[5] |= 0xC0;                     // "static random" address
    if (own[0] == 0x00 || own[0] == 0xFF) own[0] = 0x5A;   // all zeros or all ones is not allowed
    made = true;
  }
  return NimBLEDevice::setOwnAddr(own);
}

// An extended advert can arrive in pieces: put together here (one at a time).
static struct { bool on; uint8_t addr[6]; uint8_t addrType, sid, flags; int8_t rssi; size_t len; uint8_t data[256]; } part;
// part belongs to the NimBLE host task (the report callback below), but a scan
// restart clears it from the loop task (startActive): without the spinlock a
// restart can land between a report's checks and its use, mixing one advert's
// tail into the next. What goes over the link is copied out under the lock and
// forwarded after it, so the ring-buffer send never runs in a critical section.
static portMUX_TYPE partMux = portMUX_INITIALIZER_UNLOCKED;

static void partAdd(const uint8_t* data, size_t n) {          // under partMux
  const size_t room = sizeof(part.data) - part.len;     // 256: one more than the link carries, so "too long" shows
  const size_t take = std::min(n, room);
  if (take) memcpy(part.data + part.len, data, take);
  part.len += take;
}

static int onActiveReport(struct ble_gap_event* event, void*) {
  if (event->type == BLE_GAP_EVENT_DISC_COMPLETE) { hListening = false; return 0; }
  if (event->type != BLE_GAP_EVENT_EXT_DISC) return 0;
  const struct ble_gap_ext_disc_desc& r = event->ext_disc;
  const uint8_t flags = linkAdvFlags(static_cast<uint8_t>(r.props),
                                     r.prim_phy == BLE_HCI_LE_PHY_CODED || r.sec_phy == BLE_HCI_LE_PHY_CODED);
  bool send = false, fromPart = false, sendCut = false;
  uint8_t sAddr[6], sType = 0, sFlags = 0;
  int8_t  sRssi = 0;
  size_t  sLen = 0;
  static uint8_t sBuf[sizeof(part.data)];   // only this task forwards, so one is enough
  const uint8_t* sData = r.data;            // a whole advert in one piece needs no copy
  portENTER_CRITICAL(&partMux);
  const bool same = part.on && part.sid == r.sid && part.addrType == r.addr.type && part.flags == flags &&
                    memcmp(part.addr, r.addr.val, 6) == 0;
  if (r.data_status == BLE_GAP_EXT_ADV_DATA_STATUS_INCOMPLETE) {       // more to come
    if (!same) {
      if (part.on) {                                      // the rest of that one never came
        memcpy(sBuf, part.data, part.len);
        memcpy(sAddr, part.addr, 6);
        sType = part.addrType; sFlags = part.flags; sRssi = part.rssi; sLen = part.len;
        fromPart = true; sendCut = true; send = true;
      }
      part.on = true;
      memcpy(part.addr, r.addr.val, 6);
      part.addrType = r.addr.type;
      part.sid = r.sid;
      part.flags = flags;
      part.rssi = r.rssi;
      part.len = 0;
    }
    partAdd(r.data, r.length_data);
  } else if (same) {                                      // its last piece
    partAdd(r.data, r.length_data);
    sendCut = r.data_status == BLE_GAP_EXT_ADV_DATA_STATUS_TRUNCATED;
    memcpy(sBuf, part.data, part.len);
    memcpy(sAddr, part.addr, 6);
    sType = part.addrType; sFlags = part.flags; sRssi = part.rssi; sLen = part.len;
    fromPart = true; send = true;
    part.on = false;
  } else {
    memcpy(sAddr, r.addr.val, 6);
    sType = r.addr.type; sFlags = flags; sRssi = r.rssi; sLen = r.length_data;
    sendCut = r.data_status == BLE_GAP_EXT_ADV_DATA_STATUS_TRUNCATED;
    send = true;
  }
  portEXIT_CRITICAL(&partMux);
  if (send) {
    if (fromPart) forwardAdvert(sAddr, sType == BLE_ADDR_PUBLIC, sRssi, sFlags, sBuf, sLen, sendCut);
    else          forwardAdvert(sAddr, sType == BLE_ADDR_PUBLIC, sRssi, sFlags, sData, sLen, sendCut);
  }
  return 0;
}

static bool bothModes() { return AIRWATCH_BLE5 && longRange && !codedRefused; }
static bool activeOn()  { return activeWanted && !activeRefused; }

static void applyPhy(NimBLEScan* scan) {
#if AIRWATCH_BLE5
  scan->setPhy(bothModes() ? NimBLEScan::SCAN_ALL : NimBLEScan::SCAN_1M);
#endif
  scan->setInterval(SCAN_INTERVAL_MS);
  scan->setWindow(bothModes() ? SCAN_WINDOW_BOTH_MS : SCAN_WINDOW_MS);
  hFlags = (bothModes() ? 1 : 0) | (activeOn() ? 4 : 0);   // what the main board sees as "long range on", "active scan on"
}

static bool startActive() {
  if (!setOwnRandomAddress()) return false;
  portENTER_CRITICAL(&partMux);
  part.on = false;                     // a restart abandons any half-assembled advert
  portEXIT_CRITICAL(&partMux);
  struct ble_gap_ext_disc_params p{};
  p.itvl    = SCAN_INTERVAL_MS * 8 / 5;                                    // in 0.625 ms units
  p.window  = (bothModes() ? SCAN_WINDOW_BOTH_MS : SCAN_WINDOW_MS) * 8 / 5;
  p.passive = 0;
  // no end, every repeat, no filter list, both general and limited devices
  return ble_gap_ext_disc(BLE_OWN_ADDR_RANDOM, 0, 0, 0, 0, 0, &p, bothModes() ? &p : nullptr, onActiveReport, nullptr) == 0;
}

static bool startScan(NimBLEScan* scan) {
  applyPhy(scan);                       // the current settings (they may have changed during an update)
  return activeOn() ? startActive() : scan->start(0, false, true);
}

static void helperListenStart() {
  NimBLEScan* scan = NimBLEDevice::getScan();
  hListening = startScan(scan);
  if (!hListening && activeOn()) {
    // Never deaf because of the active scan: passive, and say so. Not to blame if passive fails too.
    activeRefused = true;
    scan->stop();
    hListening = startScan(scan);
    if (hListening) Serial.println(F("[BT] the active scan would not start: passive for now"));
    else            activeRefused = false;
  }
  if (!hListening && bothModes()) {
    // Never deaf because of long range: regular only, and say so (once per setting)
    codedRefused = true;                // needed here so applyPhy() picks regular only
    scan->stop();
    hListening = startScan(scan);
    // Any failed start used to switch long range off until the setting changed, also when the radio
    // was only busy or restarting. Long range is the cause only if regular alone starts; if that
    // fails too, nothing is known about long range and the next start tries both again.
    if (hListening) Serial.println(F("[BT] the radio would not scan long range: regular mode only, full time"));
    else            codedRefused = false;
  }
  hSetup = hListening ? LINK_SETUP_OK : LINK_SETUP_BT_SCAN;
}

static void helperListenStop() {
  NimBLEDevice::getScan()->stop();
  hListening = false;
}

static void helperConfig(const LinkConfig& c) {
  const bool want = (c.flags & LINK_CFG_BT_CODED) != 0;
  const bool ask  = (c.flags & LINK_CFG_BT_ACTIVE) != 0;
#if AIRWATCH_BLE5
  if (want != longRange || ask != activeWanted) {
    if (want != longRange) Serial.printf("[BT] long range (Coded PHY) %s, as the main board says\n", want ? "on" : "off");
    if (ask != activeWanted) Serial.printf("[BT] active scan %s, as the main board says\n", ask ? "on" : "off");
    longRange = want;
    activeWanted = ask;
    codedRefused = activeRefused = false; // a new setting: try again
    if (!hUpdating) {
      NimBLEScan* scan = NimBLEDevice::getScan();
      scan->stop();
      helperListenStart();
    }
  }
#else
  (void)want; (void)ask;
#endif
}

static void watchdog(uint32_t now) {
  static uint32_t lastCheck = 0, lastHeard = 0, lastProgress = 0;
  if (hUpdating || now - lastCheck < 2000) return;
  lastCheck = now;
  const uint32_t heard = hHeard;
  if (heard != lastHeard) { lastHeard = heard; lastProgress = now; }
  NimBLEScan* scan = NimBLEDevice::getScan();
  static uint32_t refusedAt = 0;
  if (!activeRefused) refusedAt = now;
  const bool tryActive = activeWanted && activeRefused && now - refusedAt >= ACTIVE_RETRY_MS;
  if (tryActive) { activeRefused = false; refusedAt = now; }
  if (tryActive || !scan->isScanning() || now - lastProgress >= STALL_RESTART_MS) {
    Serial.println(tryActive ? F("[BT] trying the active scan again") : F("[BT] scan stopped or silent: restarting it"));
    scan->stop();
    helperListenStart();
    lastProgress = now;
  }
}

static void summary(uint32_t now) {
  static uint32_t lastHeard = 0, lastSent = 0, lastAt = 0;
  const float secs = (now - lastAt) / 1000.0f;
  const uint32_t heard = hHeard, sent = hSent;
  Serial.printf("[BT] %.0f adverts/s heard, %.0f/s sent, repeats left out %lu, lost %lu, over 255 bytes %lu, "
                "long range heard %lu, %s, %s, main board %s, build %s, free %u KB\n",
                lastAt ? (heard - lastHeard) / secs : 0.0f, lastAt ? (sent - lastSent) / secs : 0.0f,
                static_cast<unsigned long>(hShed), static_cast<unsigned long>(hDropped),
                static_cast<unsigned long>(hCut), static_cast<unsigned long>(hCoded),
                hListening ? (bothModes() ? "listening (regular + long range, half each)"
                                          : longRange ? "listening (regular only: long range refused)" : "listening")
                           : "NOT listening",
                activeOn() ? "ACTIVE scan" : activeWanted ? "passive (active scan refused)" : "passive",
                hConfigAt && static_cast<int32_t>(now - hConfigAt) < 12000 ? "connected" : "not heard",
                AIRWATCH_BUILD, static_cast<unsigned>(ESP.getFreeHeap() / 1024));
  lastHeard = heard; lastSent = sent; lastAt = now;
}

void setup() {
  Serial.begin(115200);
  const uint32_t t0 = millis();
  while (!Serial && millis() - t0 < 1500) delay(10);
#if ARDUINO_USB_CDC_ON_BOOT
  Serial.setTxTimeoutMs(0);             // no computer attached: never wait on USB
#endif
#ifdef LED_BUILTIN                     // S3 / C6 (the C3 has none)
  pinMode(LED_BUILTIN, OUTPUT);
  digitalWrite(LED_BUILTIN, HIGH);      // user LED off (it is active low)
#endif
#if CONFIG_IDF_TARGET_ESP32C6
  // The XIAO C6 has an antenna switch: WIFI_ENABLE low powers it (the core's
  // start-up code does that too; set here so it never depends on it), and
  // WIFI_ANT_CONFIG picks the antenna: HIGH = the U.FL socket, LOW = built-in.
  pinMode(WIFI_ENABLE, OUTPUT);
  digitalWrite(WIFI_ENABLE, LOW);
  pinMode(WIFI_ANT_CONFIG, OUTPUT);
#ifdef BT_ONBOARD_ANTENNA
  digitalWrite(WIFI_ANT_CONFIG, LOW);
#else
  digitalWrite(WIFI_ANT_CONFIG, HIGH);
#endif
#endif
  Serial.printf("\n[BT] AirWatch Bluetooth board (%s), build %s (listens only, unless the main board asks for an active scan)\n",
                ESP.getChipModel(), AIRWATCH_BUILD);
  helperBegin();
  shownQ = xQueueCreate(64, sizeof(Shown));

  if (!NimBLEDevice::init("")) {
    Serial.println(F("[BT] Bluetooth would not start - restarting in 5 s"));
    delay(4000);
    abort();   // counted as a crash: a new build that keeps failing here is undone
  }
  NimBLEScan* scan = NimBLEDevice::getScan();
  scan->setScanCallbacks(&callbacks, /*wantDuplicates=*/true);
  scan->setActiveScan(false);           // the library's scan is always passive (startActive has its own)
  scan->setDuplicateFilter(0);
  scan->setMaxResults(0);
  helperListenStart();
  Serial.printf("[BT] scanning full time%s: %s (long range follows the main board)\n", AIRWATCH_BLE5 ? " (BLE 5)" : "",
                hListening ? "ok" : "FAILED");
  Serial.println(F("[BT] s summary | v print every advert sent | h help"));
  helperWatchdogOn();
}

void loop() {
  const uint32_t now = millis();
  helperTick(now);
  watchdog(now);
  static uint32_t lastSum = 0;
  if (now - lastSum >= 10000) { lastSum = now; summary(now); }
  Shown sh;
  for (int i = 0; i < 16 && shownQ && xQueueReceive(shownQ, &sh, 0) == pdTRUE; ++i)
    Serial.printf("[BT] %02X:%02X:%02X:%02X:%02X:%02X %4d dBm %u bytes\n", sh.le[5], sh.le[4], sh.le[3], sh.le[2],
                  sh.le[1], sh.le[0], sh.rssi, static_cast<unsigned>(sh.len));
  while (Serial.available()) {
    const char c = static_cast<char>(Serial.read());
    if (c == 's') summary(now);
    else if (c == 'v') { verbose = !verbose; Serial.printf("[BT] every advert %s\n", verbose ? "printed" : "not printed"); }
    else if (c == 'h') Serial.println(F("[BT] s summary | v print every advert sent | h help"));
  }
  delay(1);
}
