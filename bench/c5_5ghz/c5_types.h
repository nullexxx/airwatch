// Types for c5_5ghz.ino, in a header so the Arduino build's generated
// function prototypes (placed above the sketch's own code) can see them.
#pragma once
#include <stdint.h>

enum : uint8_t { EV_BEACON = 1, EV_PROBE_RESP, EV_PROBE_REQ, EV_DATA };
struct Ev {
  uint8_t kind, ch, dsCh;
  int8_t  rssi;
  bool    hidden;
  uint8_t a[6];                         // network (BSSID) or the probing device
  uint8_t b[6];                         // data: the device talking to it
  char    ssid[33];
};

struct Net { uint8_t bssid[6]; char ssid[33]; int8_t best; uint8_t ch, dsCh; bool hidden; uint32_t beacons, data; uint8_t nTalk; uint8_t talk[4][6]; };
struct Probe { uint8_t mac[6]; char ssid[33]; int8_t best; uint8_t ch; };
