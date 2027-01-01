// AirWatch: the pattern matcher, the network-name signatures and the Fire /
// EMS / transit / school fleet rules, in their own file so the same code runs on the board and on a PC
// (tools/fleet_test.cpp checks them against tools/fleet_cases.txt, and
// server/fleet.py must agree with it: server/test_smoke.py checks that).
// Moved here unchanged from airwatch_v2.ino. Plain C++: no Arduino calls.
#pragma once
#include <ctype.h>
#include <cstddef>
#include <cstdint>
#include <cstring>

constexpr size_t AIRWATCH_FLEET_SSID_MAX = 32;   // = AIRWATCH_MAX_SSID_LEN (the sketch checks)

enum TargetCategory : uint8_t {
  CAT_HIGH_CONF = 0,   // vendor/pattern that is specific to law enforcement
  CAT_LOW_CONF  = 1,   // broad vendor, in-vehicle router, or unconfirmed
  CAT_MINOR     = 2    // worth a single tick only, never more (drones)
};                     // lower value = stronger


enum MatchMode : uint8_t {
  MATCH_EXACT,
  MATCH_PREFIX,
  MATCH_SUBSTRING,
  MATCH_WORD,        // pattern with no letter directly before or after it
  MATCH_TOKEN_END,   // pattern with no letter directly after it
  MATCH_TOKEN_START, // pattern with no letter directly before it ("AXON3", not "JAXON")
  MATCH_PREFIX_AGENCY // MATCH_PREFIX, and the name gives a police agency too (nameGivesAgency)
};

static inline bool nameGivesAgency(const char* text);

// One pattern test, shared by the SSID, ignore-list and WPS matchers.
// text must already be upper-cased.
static inline bool patternMatches(const char* text, const char* pattern, MatchMode mode) {
  switch (mode) {
    case MATCH_EXACT:
      return strcmp(text, pattern) == 0;
    case MATCH_PREFIX:
      return strncmp(text, pattern, strlen(pattern)) == 0;
    case MATCH_PREFIX_AGENCY:
      return strncmp(text, pattern, strlen(pattern)) == 0 && nameGivesAgency(text);
    case MATCH_SUBSTRING:
      return strstr(text, pattern) != nullptr;
    case MATCH_WORD:
    case MATCH_TOKEN_END:
    case MATCH_TOKEN_START: {
      const size_t n = strlen(pattern);
      for (const char* p = strstr(text, pattern); p; p = strstr(p + 1, pattern)) {
        const char after = p[n];
        const bool letterAfter  = (after >= 'A' && after <= 'Z');
        const bool letterBefore = (p > text) && (p[-1] >= 'A' && p[-1] <= 'Z');
        const bool afterOk  = mode == MATCH_TOKEN_START || !letterAfter;
        const bool beforeOk = mode == MATCH_TOKEN_END   || !letterBefore;
        if (afterOk && beforeOk) return true;
      }
      return false;
    }
  }
  return false;
}

// Police agency words that make an equipment maker's network name POLICE
// ("GETAC-HPD-12", "GETAC-SHERIFF-4"): MATCH_PREFIX_AGENCY. POLICE, PATROL and
// COVA-VASP are POLICE wherever they stand (ssidTargets), so they are not here.
struct AgencyWord { const char* pattern; MatchMode mode; };
const AgencyWord agencyWords[] = {
  {"SHERIFF",   MATCH_SUBSTRING},
  {"STATE_POL", MATCH_SUBSTRING},
  {"VSP",       MATCH_WORD},
  {"VASP",      MATCH_WORD},
  {"PD",        MATCH_TOKEN_END}      // "PD", "HPD", "PD12", not "PDX"
};
static inline bool nameGivesAgency(const char* text) {
  for (const AgencyWord& w : agencyWords)
    if (patternMatches(text, w.pattern, w.mode)) return true;
  return false;
}

// The "Govt laptop" label is a placeholder - a government device, agency
// unknown - not an identification: a police agency's name of the same rank is
// more specific and takes the label over it, in either order (noteSighting).
// Only agencies: not a building's network ("VA State Hotspot"), a maker's
// name, a WPS text or a searcher's guess.
static inline bool isGenericGovtLabel(const char* label) {
  return label && strcmp(label, "Govt laptop") == 0;
}

// The LOW agency labels an access point can give that would identify the
// device better than "Govt laptop" (the HIGH agency labels win on rank, not
// on this). "VA State network" and "GRTC/Henrico unit" are not agencies' own
// names; the makers', WPS and search labels are not either.
static inline bool isAgencyLabel(const char* label) {
  static const char* const labels[] = {"State Police", "VA State Police?", "Sheriff Dept"};
  if (!label) return false;
  for (const char* a : labels)
    if (strcmp(label, a) == 0) return true;
  return false;
}

struct SSIDTarget {
  const char* pattern;
  const char* label;
  TargetCategory category;
  MatchMode mode;
};

// Patterns are compared against the upper-cased SSID.
const SSIDTarget ssidTargets[] = {
  {"AXON",        "Axon Fleet/Body",   CAT_HIGH_CONF, MATCH_PREFIX},
  {"WATCHGUARD",  "WatchGuard Video",  CAT_HIGH_CONF, MATCH_PREFIX},
  {"VISTA",       "Motorola Vista",    CAT_LOW_CONF,  MATCH_PREFIX},    // LOW: "Vista..." apartments, hotels
  {"POLICE",      "Police Network",    CAT_HIGH_CONF, MATCH_SUBSTRING},
  {"PATROL",      "Patrol Unit",       CAT_HIGH_CONF, MATCH_SUBSTRING},   // POLICE (owner's call: false alarms over misses)
  // Getac makes rugged computers; utilities, EMS and the military use them too, so
  // the maker's name alone is MAYBE. POLICE when the name gives an agency as well.
  {"GETAC",       "Getac police unit", CAT_HIGH_CONF, MATCH_PREFIX_AGENCY},
  {"GETAC",       "Getac Unit",        CAT_LOW_CONF,  MATCH_PREFIX},
  {"MDT-",        "Mobile Terminal",   CAT_HIGH_CONF, MATCH_PREFIX},
  {"COBAN",       "Coban Unit",        CAT_HIGH_CONF, MATCH_PREFIX},
  {"PANCAR",      "Panasonic Fleet",   CAT_HIGH_CONF, MATCH_PREFIX},
  {"L3-MOBILE",   "L3 MobileVision",   CAT_HIGH_CONF, MATCH_PREFIX},
  {"FIRSTNET",    "FirstNet Uplink",   CAT_LOW_CONF,  MATCH_PREFIX},
  {"CRADLEPOINT", "Cradlepoint",       CAT_LOW_CONF,  MATCH_PREFIX},
  {"CRADLPT",     "Cradlepoint",       CAT_LOW_CONF,  MATCH_PREFIX},
  {"SIERRA",      "Sierra AirLink",    CAT_LOW_CONF,  MATCH_PREFIX},
  {"AIRLINK",     "Sierra AirLink",    CAT_LOW_CONF,  MATCH_PREFIX},
  // Seen on the access points of a Virginia State Police station (marks,
  // Nov 2026): "COVA-VASP" next to "Virginia_Hotspot" on the same radios.
  {"COVA-VASP",   "VA State Police",   CAT_HIGH_CONF, MATCH_SUBSTRING},
  // Any Commonwealth of Virginia network name, e.g. a laptop probing for
  // "COVA-DSA" at a police sighting (drive 179). MAYBE: state offices too.
  // COVA-VASP above still wins (strongest match).
  {"COVA-",       "VA State network",  CAT_LOW_CONF,  MATCH_PREFIX},
  {"VASP",        "VA State Police?",  CAT_LOW_CONF,  MATCH_WORD},
  {"VIRGINIA_HOTSPOT", "VA State Hotspot", CAT_LOW_CONF, MATCH_PREFIX},
  {"VSP",         "State Police",      CAT_LOW_CONF,  MATCH_PREFIX},
  {"SHERIFF",     "Sheriff Dept",      CAT_LOW_CONF,  MATCH_SUBSTRING},
  // "PD-R1900" on a Cradlepoint at a confirmed police sighting (drive 191,
  // Dec 2026). POLICE, prefix only; drop to MAYBE if it ever gets noisy.
  {"PD-",         "Police Dept",       CAT_HIGH_CONF, MATCH_PREFIX},
  // ("NextDVP-U<serial>" was here: 10 units at 8 fixed roadside spots, in 31
  // background samples - traffic-signal detection gear (Iteris Vantage Next).
  // It could not be quieted automatically, police having been seen near those
  // intersections, so it beeped MAYBE there. Removed Dec 2026; still logged.)
  // Brother PocketJet PJ-773 / PJ-883: in-car e-ticket printers, on Wi-Fi
  // Direct ("DIRECT-xxxxx_PJ-773"). Parking and utility crews print too: MAYBE.
  {"_PJ-773",     "PocketJet printer", CAT_LOW_CONF,  MATCH_SUBSTRING},
  {"_PJ-883",     "PocketJet printer", CAT_LOW_CONF,  MATCH_SUBSTRING},
  // Digi TX54 / TX64 vehicle routers' factory network names ("Digi-TX54-<serial>").
  // Buses, rail and utilities use them too: MAYBE, like Cradlepoint.
  {"DIGI-TX54-",  "Digi vehicle router", CAT_LOW_CONF, MATCH_PREFIX},
  {"DIGI-TX64-",  "Digi vehicle router", CAT_LOW_CONF, MATCH_PREFIX},
  // Laptops probing for "govt" at three police sightings (drives 129, 173,
  // 220), but also on drives 204, 205, 209, 211, 215 and 219 with no police
  // confirmed (two of them beside a "govt" building). Whole word, MAYBE.
  // An access point broadcasting it is labelled "Govt network" (buildings).
  {"GOVT",        "Govt laptop",       CAT_LOW_CONF,  MATCH_WORD},
  // Not "brUqab5Yethe" (searchTargets, below): county routers broadcast it, so
  // only a device searching for it alerts. An Axon alerts by its address.
  // A Motorola Solutions radio probing for it, and an access point naming it,
  // at a Virginia State Police office (drives 91, 168).
  {"M-RADIOCONFIG", "Motorola RadioCfg", CAT_LOW_CONF,  MATCH_PREFIX},
  {"STATE_POL",   "State Police",      CAT_LOW_CONF,  MATCH_PREFIX},
  // Confirmed on a marked Henrico PD truck (drive 73, Nov 2026): its
  // Cradlepoint broadcast "GRTC-MT Wifi" and "GRTC-Radio", and its Motorola
  // radio looked for "GRTC-Radio". The names also catch the second network,
  // whose derived address the Cradlepoint prefix does not. LOW until more
  // sightings show these are always police.
  {"GRTC-MT",     "GRTC/Henrico unit", CAT_LOW_CONF,  MATCH_PREFIX},
  {"GRTC-RADIO",  "GRTC/Henrico unit", CAT_LOW_CONF,  MATCH_PREFIX},   // "GRTC-Radio-5G", "GRTC-Radio2" too
  // [new] Cradlepoint factory SSIDs are "<model>-<3 hex digits>"
  {"IBR6",        "Cradlepoint IBR",   CAT_LOW_CONF,  MATCH_PREFIX},
  {"IBR9",        "Cradlepoint IBR",   CAT_LOW_CONF,  MATCH_PREFIX},
  {"IBR1",        "Cradlepoint IBR",   CAT_LOW_CONF,  MATCH_PREFIX},
  {"R1900-",      "Cradlepoint R1900", CAT_LOW_CONF,  MATCH_PREFIX},
  {"R920-",       "Cradlepoint R920",  CAT_LOW_CONF,  MATCH_PREFIX},
  {"R980-",       "Cradlepoint R980",  CAT_LOW_CONF,  MATCH_PREFIX},
  {"R2100-",      "Cradlepoint R2100", CAT_LOW_CONF,  MATCH_PREFIX},
  // Unconfirmed factory / fleet name formats (no capture yet): MAYBE only,
  // and only with the separator, so ordinary names don't match. If the
  // Signature finder never sees them at police marks, delete them.
  {"4RE-",        "WatchGuard 4RE?",   CAT_LOW_CONF,  MATCH_PREFIX},
  {"4RE_",        "WatchGuard 4RE?",   CAT_LOW_CONF,  MATCH_PREFIX},
  {"M500-",       "WatchGuard M500?",  CAT_LOW_CONF,  MATCH_PREFIX},
  {"V300-",       "WatchGuard V300?",  CAT_LOW_CONF,  MATCH_PREFIX},   // restored; Shenzhen Phaten dashcams are quiet (see dashcamV300)
  {"V700-",       "WatchGuard V700?",  CAT_LOW_CONF,  MATCH_PREFIX},
  {"MP70-",       "Sierra MP70?",      CAT_LOW_CONF,  MATCH_PREFIX},
  {"MP70_",       "Sierra MP70?",      CAT_LOW_CONF,  MATCH_PREFIX},
  {"MG90-",       "Sierra MG90?",      CAT_LOW_CONF,  MATCH_PREFIX},
  {"MG90_",       "Sierra MG90?",      CAT_LOW_CONF,  MATCH_PREFIX},
  {"XR60-",       "Sierra XR60?",      CAT_LOW_CONF,  MATCH_PREFIX},
  {"XR80-",       "Sierra XR80?",      CAT_LOW_CONF,  MATCH_PREFIX},
  {"XR90-",       "Sierra XR90?",      CAT_LOW_CONF,  MATCH_PREFIX},
  // Axon Body 2 / 3 / 4, as GhostESP's detector lists them (Dec 2026). Axon's own
  // manuals do not give a camera's network name: unconfirmed like the rest here.
  {"AB2-",        "Axon Body 2?",      CAT_LOW_CONF,  MATCH_PREFIX},
  {"AB3-",        "Axon Body 3?",      CAT_LOW_CONF,  MATCH_PREFIX},
  {"AB4-",        "Axon Body 4?",      CAT_LOW_CONF,  MATCH_PREFIX},
  // [new] educated guesses, unconfirmed in the field
  {"ARBITRATOR",  "Arbitrator Video",  CAT_LOW_CONF,  MATCH_SUBSTRING},
  {"BODYWORN",    "BodyWorn Cam",      CAT_LOW_CONF,  MATCH_SUBSTRING}
};
constexpr size_t NUM_SSID_TARGETS = sizeof(ssidTargets) / sizeof(ssidTargets[0]);

// Several entries can match one name ("VISTA-POLICE" is both VISTA and
// POLICE): the strongest category wins (POLICE over MAYBE over MINOR), then
// the longer, more specific pattern. Table order no longer matters.
static inline bool strongerTarget(TargetCategory cat, const char* pattern,
                                  TargetCategory bestCat, const char* bestPattern) {
  if (cat != bestCat) return cat < bestCat;            // lower value = stronger
  return strlen(pattern) > strlen(bestPattern);
}

static inline const SSIDTarget* matchSSID(const char* ssid, size_t* matchedIndex = nullptr) {
  if (!ssid || !*ssid) return nullptr;

  const SSIDTarget* best = nullptr;
  for (size_t i = 0; i < NUM_SSID_TARGETS; ++i) {
    const SSIDTarget& t = ssidTargets[i];
    if (!patternMatches(ssid, t.pattern, t.mode)) continue;
    if (!best || strongerTarget(t.category, t.pattern, best->category, best->pattern)) {
      best = &t;
      if (matchedIndex) *matchedIndex = i;
    }
  }
  return best;
}

// Names only a device SEARCHING for them (a probe request) matches on. Not in
// ssidTargets, which also matches broadcasters: "brUqab5Yethe" is on what look
// like county routers at three fixed places (19 drives, Dec 2026), so a beacon
// or probe response naming it is no evidence. But two Axon devices and one
// unidentified device (at a police sighting) searched for it (Dec 2026). An
// Axon's own address alerts by itself. Exact name, compared case-insensitively
// (callers pass the upper-cased name, as everywhere else).
struct SearchTarget { const char* pattern; const char* label; };
const SearchTarget searchTargets[] = {
  {"BRUQAB5YETHE", "Axon-net searcher?"},
};
constexpr size_t NUM_SEARCH_TARGETS = sizeof(searchTargets) / sizeof(searchTargets[0]);

// Which searchTargets name this (upper-cased) SSID is, or nullptr.
static inline const SearchTarget* matchSearchTarget(const char* ssid) {
  if (!ssid || !*ssid) return nullptr;
  for (size_t i = 0; i < NUM_SEARCH_TARGETS; ++i) {
    const char* p = searchTargets[i].pattern;
    size_t n = 0;
    while (p[n] && toupper(static_cast<unsigned char>(ssid[n])) == p[n]) ++n;
    if (!p[n] && !ssid[n]) return &searchTargets[i];
  }
  return nullptr;
}

// ... and the subtype gate both callers use: only a probe request (0x04) counts.
// A beacon (0x08), probe response (0x05) or join (0x00, 0x02) naming one is a
// fixed router or a staff laptop joining it: no evidence.
static inline const SearchTarget* searchTargetFor(uint8_t subtype, const char* ssid) {
  return subtype == 0x04 ? matchSearchTarget(ssid) : nullptr;
}

// What a silenced router is labelled (the journal and the review page say it).
constexpr char FLEET_EMERGENCY[]  = "Fire/EMS/school";
constexpr char FLEET_COMMERCIAL[] = "Commercial fleet";
constexpr char FLEET_BUSINESS[]   = "Business router";

struct IgnoredSSIDTarget {
  const char* pattern;
  MatchMode mode;
  const char* label;     // FLEET_EMERGENCY, FLEET_COMMERCIAL or FLEET_BUSINESS
};

// Non-law-enforcement fleets (Fire, EMS, transit, schools) that often use
// Cradlepoint, Sierra AirLink, or Peplink routers. Compared against the
// upper-cased SSID. A router broadcasting one of these is silenced unless
// the same frame also carries a HIGH (police-specific) signature.
//
// Short patterns use TOKEN_START / WORD / TOKEN_END so they cannot fire inside
// ordinary words: "EMS" must start a word ("EMS-4", "COUNTY EMS", "EMS12",
// "EMSdata") and so never matches "SYSTEMS" or "ITEMS"; "MEDIC" matches "MEDIC7"
// and "PARAMEDIC" but not "MEDICAL". A run-together name ending in it, such as
// "HenricoEMS", is NOT caught: add it here as its own line if you see it.
// Also by name, from the owner's drives (Dec 2026): ambulance fleets, commercial
// vehicle fleets, and fixed business backup routers next to a place police were
// seen (so the automatic quiet list could not take them). None was ever at a
// police sighting as what was alerting.
const IgnoredSSIDTarget ignoredSsidTargets[] = {
  {"FIRE",      MATCH_SUBSTRING, FLEET_EMERGENCY},   // e.g. "HenricoFire"
  {"RESCUE",    MATCH_SUBSTRING, FLEET_EMERGENCY},
  {"AMBULANCE", MATCH_SUBSTRING, FLEET_EMERGENCY},
  {"TRANSIT",   MATCH_SUBSTRING, FLEET_EMERGENCY},
  {"SCHOOL",    MATCH_SUBSTRING, FLEET_EMERGENCY},
  {"EMS",       MATCH_TOKEN_START, FLEET_EMERGENCY}, // "EMSdata" (6 alerts) too
  {"EMT",       MATCH_WORD,      FLEET_EMERGENCY},
  {"BUS",       MATCH_WORD,      FLEET_EMERGENCY},
  {"MEDIC",     MATCH_TOKEN_END, FLEET_EMERGENCY},
  {"ENGINE",    MATCH_TOKEN_END, FLEET_EMERGENCY},   // "ENGINE12", not "ENGINEERING"
  {"LADDER",    MATCH_TOKEN_END, FLEET_EMERGENCY},
  {"GMREPCR",   MATCH_PREFIX,    FLEET_EMERGENCY},   // ambulance reports (14 alerts, 7 drives)
  {"RAA",       MATCH_EXACT,     FLEET_EMERGENCY},   // Richmond Ambulance Authority (6; a "nothing" press)
  {"GOENERGY",  MATCH_PREFIX,    FLEET_COMMERCIAL},  // 40 alerts on 9 drives
  {"LWTRANS",   MATCH_PREFIX,    FLEET_COMMERCIAL},  // followed for 1.9 km, a "nothing" press
  {"NIFLEET",   MATCH_PREFIX,    FLEET_COMMERCIAL},
  {"H2H-",      MATCH_PREFIX,    FLEET_COMMERCIAL},
  {"WHUIS",     MATCH_EXACT,     FLEET_BUSINESS},    // a restaurant's backup routers
  {"WHMICROS",  MATCH_EXACT,     FLEET_BUSINESS},
  {"BURGER HAVEN", MATCH_PREFIX, FLEET_BUSINESS},
  {"OEMS",      MATCH_PREFIX,    FLEET_COMMERCIAL},  // "OEMS Plumcase": a "nothing" press (drive 204)
  {"CLUB DEMONSTRATION", MATCH_PREFIX, FLEET_BUSINESS},   // in-store demo staff
  {"H&R BLOCK", MATCH_PREFIX,    FLEET_BUSINESS},
  {"WALMART",   MATCH_PREFIX,    FLEET_BUSINESS}     // "Walmartwifi", from Zebra access points (drive 297)
};
constexpr size_t NUM_IGNORED_SSID_TARGETS = sizeof(ignoredSsidTargets) / sizeof(ignoredSsidTargets[0]);

// Words that contain a fleet word but are not a fleet ("FIREWALL" has FIRE in
// it). They are blanked out before the fleet check, so "HENRICOFIRE" and
// "FIRE-12" still count while "FIREWALL" or "AMAZON FIRETV" do not. Upper case.
const char* const ignoredSsidExceptions[] = {
  "FIREWALL", "FIRESTONE", "FIREFOX", "FIREFLY", "FIRETV", "FIRE TV", "FIRESTICK", "FIRE STICK",
  "FIREPLACE", "FIRESIDE", "CAMPFIRE", "BONFIRE", "SPITFIRE", "FIREBIRD", "FIREBALL", "FIREHOUSE SUBS",
};

// Which fleet rule an (upper-cased) network name matches: its index in
// ignoredSsidTargets, or -1 for none.
static inline int ignoredSsidRule(const char* ssidIn) {
  if (!ssidIn || !*ssidIn) return -1;
  char ssid[AIRWATCH_FLEET_SSID_MAX + 1];
  strncpy(ssid, ssidIn, sizeof(ssid) - 1);
  ssid[sizeof(ssid) - 1] = '\0';
  if (strstr(ssid, "FIRE")) {          // every exception contains FIRE: skip the rest otherwise
    for (const char* x : ignoredSsidExceptions) {
      const size_t n = strlen(x);
      for (char* hit = strstr(ssid, x); hit; hit = strstr(hit + n, x)) memset(hit, ' ', n);
    }
  }

  for (size_t i = 0; i < NUM_IGNORED_SSID_TARGETS; ++i) {
    if (patternMatches(ssid, ignoredSsidTargets[i].pattern, ignoredSsidTargets[i].mode)) return static_cast<int>(i);
  }
  return -1;
}

static inline bool matchIgnoredSSID(const char* ssidIn) { return ignoredSsidRule(ssidIn) >= 0; }
// The label for a silenced router with this (upper-cased) name.
static inline const char* ignoredSsidLabel(const char* ssidIn) {
  const int r = ignoredSsidRule(ssidIn);
  return r >= 0 ? ignoredSsidTargets[r].label : FLEET_EMERGENCY;
}

// LOW name signatures that are police agencies, not equipment makers: like a
// HIGH match, a fleet word in the same name never silences them ("SHERIFF-
// RESCUE-1", "Sheriff School Unit", "VSP-RESCUE"). Makers' names (Cradlepoint,
// FirstNet, Sierra ...) stay LOW and a fleet word still cancels them: a fire
// truck's Cradlepoint is a fire truck's.
const char* const fleetProofSsidPatterns[] = {"SHERIFF", "VSP", "VASP", "STATE_POL"};

static inline bool ssidBeatsFleet(const SSIDTarget* t) {
  if (!t) return false;
  if (t->category == CAT_HIGH_CONF) return true;
  for (const char* p : fleetProofSsidPatterns)
    if (strcmp(t->pattern, p) == 0) return true;
  return false;
}

// A fire department's own network, by name (upper-cased). A device that
// searches for it, or joins it, is the fire department's: on drive 290 (Dec
// 2026) a laptop searched for "govt" and "HenricoFire", and one on drive 233
// did too, so "govt" is a name the whole county's laptops know. Its MAYBE is
// silent (owner's call; fireAskNote, airwatch_track.h). Only this name: a
// school officer's laptop may well know the school's network.
const char* const fireSearchPrefixes[] = {"HENRICOFIRE"};
static inline bool isFireSearchName(const char* ssid) {
  if (!ssid) return false;
  for (const char* p : fireSearchPrefixes)
    if (strncmp(ssid, p, strlen(p)) == 0) return true;
  return false;
}

// Knox Company (40:ED:98) makes the vehicle key / narcotics vaults fire, EMS
// and police carry. One searching for "govt" is the vault itself: the board
// shows "Knox key vault" for that GOVT match's label. Address only, for the
// label - never a signature by itself (docs/candidates.md).
static inline bool isKnoxAddress(const uint8_t mac[6]) {
  return mac && mac[0] == 0x40 && mac[1] == 0xED && mac[2] == 0x98;
}

// Zebra scanners are police ticket printers' and shop staff's alike. One that
// searches for its company's own network says whose it is: a uniform service's
// ("CintasHandheld", drive 1000056, Dec 2026). Its MAYBE is silent, still logged.
// Only for a device with Zebra's address: anyone's phone may know a shop's Wi-Fi.
const char* const scannerSearchPrefixes[] = {"CINTAS", "WALMART"};
static inline bool storeScannerAsks(const char* label, const char* name) {
  if (!label || !name || strcmp(label, "Zebra Device") != 0) return false;
  for (const char* p : scannerSearchPrefixes) {
    size_t i = 0;
    while (p[i] && toupper(static_cast<unsigned char>(name[i])) == p[i]) ++i;
    if (!p[i]) return true;
  }
  return false;
}

// Capture filter: is a frame with a fleet's name and nothing else in it wanted?
// A beacon (0x08) or scan answer (0x05) silences its router, a join request
// (0x00, 0x02) the router it goes to. A search (0x04) says something about its
// sender only when it is for a fire department's network.
static inline bool fleetNameFrameWanted(uint8_t subtype, const char* ssid) {
  if (subtype == 0x04) return isFireSearchName(ssid);
  return subtype == 0x08 || subtype == 0x05 || subtype == 0x00 || subtype == 0x02;
}

// The strongest signature in the name that a fleet word cannot silence, or
// nullptr. Not always matchSSID()'s answer: that is the longest pattern, so in
// "Sheriff BodyWorn School" it is the camera maker's, and the agency's name
// next to it used to be overlooked.
static inline const SSIDTarget* fleetProofSsid(const char* ssid, size_t* matchedIndex = nullptr) {
  if (!ssid || !*ssid) return nullptr;
  const SSIDTarget* best = nullptr;
  for (size_t i = 0; i < NUM_SSID_TARGETS; ++i) {
    const SSIDTarget& t = ssidTargets[i];
    if (!ssidBeatsFleet(&t) || !patternMatches(ssid, t.pattern, t.mode)) continue;
    if (!best || strongerTarget(t.category, t.pattern, best->category, best->pattern)) {
      best = &t;
      if (matchedIndex) *matchedIndex = i;
    }
  }
  return best;
}

// Decides what an (upper-cased) SSID means. Police patterns are checked
// first: a HIGH police match, or a police agency's LOW name (above), always
// wins, so "County Police Systems", "FIRE-POLICE" or "Sheriff School Unit"
// can never be swallowed by the ignore list. Otherwise an ignore-list hit
// marks the network as a non-police fleet and cancels any LOW match (e.g.
// "FIRSTNET-EMS 12").
static inline const SSIDTarget* classifySsid(const char* ssid, bool& ignored, size_t* matchedIndex = nullptr) {
  ignored = false;
  size_t index = 0;
  const SSIDTarget* match = matchSSID(ssid, &index);
  if (!ssidBeatsFleet(match) && matchIgnoredSSID(ssid)) {
    match = fleetProofSsid(ssid, &index);   // an agency's name beside the maker's and the fleet word
    if (!match) {
      ignored = true;
      return nullptr;
    }
  }
  if (match && matchedIndex) *matchedIndex = index;
  return match;
}

// A name that only says "a government building" (one tick when it is broadcast):
// "govt" or "Virginia_Hotspot" with nothing else in it. matchSSID() gives one
// match, and "GOVT" is longer than "VSP": "VSP-govt" is the State Police's.
static inline bool isBuildingName(const SSIDTarget* match, const char* name) {
  if (!match || !name || (strcmp(match->pattern, "GOVT") != 0 && strcmp(match->pattern, "VIRGINIA_HOTSPOT") != 0))
    return false;
  char up[AIRWATCH_FLEET_SSID_MAX + 1];
  strncpy(up, name, sizeof(up) - 1);
  up[sizeof(up) - 1] = '\0';
  for (char* p = up; *p; ++p) *p = static_cast<char>(toupper(static_cast<unsigned char>(*p)));
  if (nameGivesAgency(up)) return false;
  for (const SSIDTarget& t : ssidTargets)
    if (strcmp(t.pattern, match->pattern) != 0 && patternMatches(up, t.pattern, t.mode)) return false;
  return true;
}

// What a name a device searched for (asked=) means: 0 nothing, 1 a LOW target
// or a searchTargets name, 2 a HIGH one. asked= keeps the strongest name a
// device asked for (noteSighting): a later search that matches nothing does
// not overwrite a signature-matched one, and an equal one keeps the first.
static inline uint8_t askedNameWeight(const char* name) {
  if (!name || !*name) return 0;
  char up[AIRWATCH_FLEET_SSID_MAX + 1];
  strncpy(up, name, sizeof(up) - 1);
  up[sizeof(up) - 1] = '\0';
  for (char* p = up; *p; ++p) *p = static_cast<char>(toupper(static_cast<unsigned char>(*p)));
  if (const SSIDTarget* t = matchSSID(up)) return t->category == CAT_HIGH_CONF ? 2 : 1;
  return matchSearchTarget(up) ? 1 : 0;
}
