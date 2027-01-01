// Fleet rules on a PC: the board's own matching code (airwatch_v2/airwatch_match.h)
// against tools/fleet_cases.txt. Each case says what a network name gets today
// ("now") and what it should get ("want"):
//   police = a HIGH police name: alerts, whatever else the name says
//   maybe  = a LOW name (Sheriff, Cradlepoint ...): alerts as MAYBE
//   fleet  = silenced as Fire / EMS / transit / school
//   none   = no name signature (the device can still alert on other evidence)
// It fails when "now" is not what the code does (so moving or changing the
// code can't change behaviour unnoticed), and lists every case where "want"
// differs from "now": the rule changes to decide on.
//   g++ -std=c++17 -O1 -fsanitize=address,undefined -o /tmp/fleet_test tools/fleet_test.cpp && /tmp/fleet_test
#include <cctype>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>
#include "../airwatch_v2/airwatch_match.h"

static std::string trim(std::string s) {
  while (!s.empty() && isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
  size_t i = 0;
  while (i < s.size() && isspace(static_cast<unsigned char>(s[i]))) ++i;
  return s.substr(i);
}

// What the board decides for a network name (as it does: upper case, the first 32 characters).
static std::string decide(const std::string& name, std::string& rule) {
  std::string up = name.substr(0, AIRWATCH_FLEET_SSID_MAX);
  for (char& c : up) c = static_cast<char>(toupper(static_cast<unsigned char>(c)));
  bool ignored = false;
  const SSIDTarget* m = classifySsid(up.c_str(), ignored);
  rule.clear();
  if (m) rule = m->pattern;
  if (ignored) {
    const int r = ignoredSsidRule(up.c_str());
    rule = r >= 0 ? ignoredSsidTargets[r].pattern : "?";
    return "fleet";
  }
  if (!m) return "none";
  return m->category == CAT_HIGH_CONF ? "police" : m->category == CAT_LOW_CONF ? "maybe" : "minor";
}

int main(int argc, char** argv) {
  const char* path = argc > 1 ? argv[1] : "tools/fleet_cases.txt";
  std::ifstream in(path);
  if (!in) { std::cerr << "cannot open " << path << "\n"; return 2; }
  std::string line;
  int n = 0, wrong = 0, proposals = 0;
  std::vector<std::string> todo;
  while (std::getline(in, line)) {
    if (trim(line).empty() || trim(line)[0] == '#') continue;
    std::vector<std::string> f;
    std::stringstream ss(line);
    std::string part;
    while (std::getline(ss, part, '|')) f.push_back(trim(part));
    if (f.size() < 3) { std::cerr << "bad line: " << line << "\n"; return 2; }
    ++n;
    std::string rule;
    const std::string got = decide(f[0], rule);
    if (got != f[1]) {
      ++wrong;
      std::cerr << "CHANGED: \"" << f[0] << "\" is now " << got << " (" << rule << "), the list says " << f[1] << "\n";
    }
    if (f[2] != f[1]) {
      ++proposals;
      todo.push_back("  \"" + f[0] + "\": " + f[1] + " -> " + f[2] + "   [" + (rule.empty() ? "-" : rule) + "]" +
                     (f.size() > 3 ? "  " + f[3] : ""));
    }
  }
  // MATCH_TOKEN_START (BLE and WPS brand names): a brand inside a longer word is not that brand.
  struct { const char* text; const char* pat; bool want; } modeCases[] = {
    {"AXON BODY 3", "AXON", true},   {"AXON3-X1234", "AXON", true}, {"AXONCAM", "AXON", true},
    {"MY-AXON", "AXON", true},       {"JAXONS-LAPTOP", "AXON", false}, {"JAXON'S BUDS", "AXON", false},
    {"MAXON", "AXON", false},        {"SAXONY", "AXON", false},     {"TASER 7", "TASER", true},
    {"TASER7", "TASER", true},       {"STASER", "TASER", false},
  };
  for (const auto& c : modeCases) {
    if (patternMatches(c.text, c.pat, MATCH_TOKEN_START) != c.want) {
      ++wrong;
      std::cerr << "TOKEN_START: \"" << c.text << "\" vs " << c.pat << " should be " << (c.want ? "a match" : "no match") << "\n";
    }
  }
  // a store's or uniform company's own scanner: Zebra's address and that name, both
  const struct { const char* label; const char* asks; bool want; } scanners[] = {
    {"Zebra Device", "CintasHandheld", true}, {"Zebra Device", "Walmartwifi", true},
    {"Zebra Device", "HenricoPD", false},     {"Zebra Device", "Cin", false},
    {"Zebra Device", "", false},              {"Zebra Device", nullptr, false},
    {"Cradlepoint GW", "CintasHandheld", false}, {nullptr, "CintasHandheld", false},
  };
  for (const auto& c : scanners) {
    if (storeScannerAsks(c.label, c.asks) != c.want) {
      ++wrong;
      std::cerr << "scanner: " << (c.label ? c.label : "-") << " asking for \"" << (c.asks ? c.asks : "-") << "\" is wrong\n";
    }
  }
  // asked= keeps the strongest name a device searched for (askedNameWeight,
  // noteSighting): 0 nothing, 1 a LOW ssidTarget or a searchTargets name,
  // 2 a HIGH one. The name is upper-cased first and cut to 32 characters.
  const struct { std::string asks; uint8_t want; } asked[] = {
    {"", 0},
    {"HOME-NETWORK", 0},             // matches no ssidTarget and no searchTarget
    {"AXON3-X1234", 2},              // HIGH ssidTarget (prefix)
    {"county police", 2},            // HIGH ssidTarget (substring), any case
    {"GETAC-HPD-12", 2},             // HIGH: Getac beside an agency word
    {"GETAC-UNIT", 1},               // LOW: Getac alone
    {"VISTA-HOTEL", 1},              // LOW ssidTarget (prefix)
    {"sheriff dept 5", 1},           // LOW ssidTarget (substring), any case
    {"FirstNet uplink", 1},          // LOW ssidTarget, any case
    {"BRUQAB5YETHE", 1},             // a searchTargets name
    {"brUqab5Yethe", 1},             // ... any case (the helper upper-cases)
    {"brUqab5Yethe2", 0},            // not the exact searchTargets name, and no ssidTarget
    {std::string(27, 'A') + "POLICE", 0},   // cut to 32 characters: "POLICE" is gone
  };
  for (const auto& c : asked) {
    const uint8_t got = askedNameWeight(c.asks.c_str());
    if (got != c.want) {
      ++wrong;
      std::cerr << "asked: \"" << c.asks << "\" weighs " << (int)got << ", should be " << (int)c.want << "\n";
    }
  }
  if (askedNameWeight(nullptr) != 0) {
    ++wrong;
    std::cerr << "asked: nothing (nullptr) should weigh 0\n";
  }
  // A building's own name gives one tick; with an agency's word or any other target in it, it does not.
  const struct { const char* name; bool building; } names[] = {
    {"govt", true}, {"Govt", true}, {"Henrico-govt", true}, {"Virginia_Hotspot", true},
    {"VSP-govt", false}, {"govt PD", false}, {"Sheriff govt", false}, {"IBR600-govt", false},
    {"Virginia_Hotspot SHERIFF", false}, {"HomeNetwork", false},
  };
  for (const auto& c : names) {
    std::string up = c.name;
    for (char& ch : up) ch = static_cast<char>(toupper(static_cast<unsigned char>(ch)));
    if (isBuildingName(matchSSID(up.c_str()), c.name) != c.building) {
      ++wrong;
      std::cerr << "building: \"" << c.name << "\" should be " << c.building << "\n";
    }
  }
  // Labels: "Govt laptop" is the generic placeholder (isGenericGovtLabel);
  // the LOW agency labels (isAgencyLabel) identify better than it. Each
  // agency label must also be a label in ssidTargets, so that renaming it
  // there fails here.
  const struct { const char* label; bool generic; bool agency; } labels[] = {
    {"Govt laptop",        true,  false},
    {"State Police",       false, true},
    {"VA State Police?",   false, true},
    {"Sheriff Dept",       false, true},
    {"VA State Hotspot",   false, false},   // a building's network, not an agency
    {"GRTC/Henrico unit",  false, false},   // not an agency's own name
    {"Axon-net searcher?", false, false},   // a searcher's guess
  };
  for (const auto& l : labels) {
    if (isGenericGovtLabel(l.label) != l.generic) {
      ++wrong;
      std::cerr << "label: \"" << l.label << "\" generic = " << isGenericGovtLabel(l.label)
                << ", should be " << l.generic << "\n";
    }
    if (isAgencyLabel(l.label) != l.agency) {
      ++wrong;
      std::cerr << "label: \"" << l.label << "\" agency = " << isAgencyLabel(l.label)
                << ", should be " << l.agency << "\n";
    }
  }
  if (isGenericGovtLabel(nullptr) || isAgencyLabel(nullptr)) {
    ++wrong;
    std::cerr << "label: nothing (nullptr) is neither generic nor agency\n";
  }
  for (const char* a : {"State Police", "VA State Police?", "Sheriff Dept"}) {
    bool found = false;
    for (size_t i = 0; i < NUM_SSID_TARGETS; ++i)
      if (strcmp(ssidTargets[i].label, a) == 0) { found = true; break; }
    if (!found) {
      ++wrong;
      std::cerr << "label: \"" << a << "\" is not a label in ssidTargets anymore\n";
    }
  }
  std::cout << n << " names checked against the board's code";
  if (!todo.empty()) {
    std::cout << "; " << proposals << " where today's rules and what they should do differ:\n";
    for (const auto& t : todo) std::cout << t << "\n";
  } else {
    std::cout << ", all as they should be\n";
  }
  return wrong ? 1 : 0;
}
