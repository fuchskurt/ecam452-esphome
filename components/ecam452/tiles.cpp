/*
 * Copyright 2026 Kurt Fuchs
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */
#include "tiles.h"

#include "ecam452_protocol.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>

namespace esphome::ecam452 {

// Longest texts that the display takes, in bytes.
static constexpr size_t NAME_MAX_BYTES = 24;
static constexpr size_t VALUE_MAX_BYTES = 16;
static constexpr size_t UNIT_MAX_BYTES = 8;
// Longest number that is rounded.
static constexpr size_t NUMBER_MAX_BYTES = 32;

enum class Symbol : uint8_t {
  LAMP = 0,
  SOCKET = 1,
  WINDOW = 2,
  DOOR = 3,
  TEMPERATURE = 4,
  HUMIDITY = 5,
  WASHING_MACHINE = 6,
  SCENE = 7,
  BLIND = 8,
  FAN = 9,
  ENERGY = 10,
  PERSON = 11,
  MOTION = 12,
  OTHER = 13,
  SUN = 14,
  PARTLY = 15,
  CLOUD = 16,
  RAIN = 17,
  SNOW = 18,
  FOG = 19,
  STORM = 20,
};

struct SymbolName {
  const char *name;
  Symbol symbol;
};

// Parts of the names of icons, which a user can choose in Home Assistant. The first one that fits counts.
static constexpr SymbolName ICONS[] = {
    {"wash", Symbol::WASHING_MACHINE},
    {"dryer", Symbol::WASHING_MACHINE},
    {"flash", Symbol::ENERGY},
    {"lightning", Symbol::ENERGY},
    {"solar", Symbol::ENERGY},
    {"bulb", Symbol::LAMP},
    {"lamp", Symbol::LAMP},
    {"light", Symbol::LAMP},
    {"power-", Symbol::SOCKET},
    {"blind", Symbol::BLIND},
    {"shutter", Symbol::BLIND},
    {"curtain", Symbol::BLIND},
    {"window", Symbol::WINDOW},
    {"door", Symbol::DOOR},
    {"garage", Symbol::DOOR},
    {"gate", Symbol::DOOR},
    {"thermometer", Symbol::TEMPERATURE},
    {"water-percent", Symbol::HUMIDITY},
    {"palette", Symbol::SCENE},
    {"fan", Symbol::FAN},
    {"account", Symbol::PERSON},
    {"motion", Symbol::MOTION},
};
static constexpr SymbolName CLASSES[] = {
    {"window", Symbol::WINDOW},         {"door", Symbol::DOOR},         {"garage", Symbol::DOOR},
    {"garage_door", Symbol::DOOR},      {"gate", Symbol::DOOR},         {"opening", Symbol::DOOR},
    {"temperature", Symbol::TEMPERATURE}, {"humidity", Symbol::HUMIDITY}, {"moisture", Symbol::HUMIDITY},
    {"energy", Symbol::ENERGY},         {"power", Symbol::ENERGY},      {"current", Symbol::ENERGY},
    {"voltage", Symbol::ENERGY},        {"battery", Symbol::ENERGY},    {"motion", Symbol::MOTION},
    {"occupancy", Symbol::MOTION},      {"presence", Symbol::PERSON},
};
static constexpr SymbolName DOMAINS[] = {
    {"light", Symbol::LAMP},   {"switch", Symbol::SOCKET}, {"scene", Symbol::SCENE},
    {"script", Symbol::SCENE}, {"cover", Symbol::BLIND},
};

// Conditions of a weather entity with their words.
struct Weather {
  const char *state;
  Symbol symbol;
  const char *words[2];  // German and English
};
static constexpr Weather WEATHER[] = {
    {"clear-night", Symbol::SCENE, {"Klare Nacht", "Clear night"}},
    {"cloudy", Symbol::CLOUD, {"Wolken", "Clouds"}},
    {"fog", Symbol::FOG, {"Nebel", "Fog"}},
    {"hail", Symbol::SNOW, {"Hagel", "Hail"}},
    {"lightning", Symbol::STORM, {"Gewitter", "Thunder"}},
    {"lightning-rainy", Symbol::STORM, {"Gewitter", "Thunder"}},
    {"partlycloudy", Symbol::PARTLY, {"Sonne, Wolken", "Sun, clouds"}},
    {"pouring", Symbol::RAIN, {"Starkregen", "Heavy rain"}},
    {"rainy", Symbol::RAIN, {"Regen", "Rain"}},
    {"snowy", Symbol::SNOW, {"Schnee", "Snow"}},
    {"snowy-rainy", Symbol::SNOW, {"Schneeregen", "Sleet"}},
    {"sunny", Symbol::SUN, {"Sonne", "Sun"}},
    {"windy", Symbol::FOG, {"Wind", "Wind"}},
    {"windy-variant", Symbol::FOG, {"Wind", "Wind"}},
};

static const Weather *weather_of(const TileChoice &choice, const TileState &state) {
  if (choice.domain() != "weather")
    return nullptr;
  for (const Weather &each : WEATHER) {
    if (state.state == each.state)
      return &each;
  }
  return nullptr;
}

static Symbol symbol_of(const TileChoice &choice, const TileState &state) {
  if (const Weather *weather = weather_of(choice, state))
    return weather->symbol;
  for (const SymbolName &each : ICONS) {
    if (state.icon.find(each.name) != std::string::npos)
      return each.symbol;
  }
  for (const SymbolName &each : CLASSES) {
    if (state.device_class == each.name)
      return each.symbol;
  }
  for (const SymbolName &each : DOMAINS) {
    if (choice.domain() == each.name)
      return each.symbol;
  }
  return Symbol::OTHER;
}

const char *TileChoice::parse(const std::string &text, TileChoice &out) {
  TileChoice choice;
  for (const char byte : text) {
    if (byte == ' ')
      continue;
    choice.entity += byte >= 'A' && byte <= 'Z' ? static_cast<char>(byte + 'a' - 'A') : byte;
  }
  if (!choice.entity.empty() && choice.entity.back() == '?') {
    choice.entity.pop_back();
    choice.asks = true;
  }
  if (choice.entity.empty()) {
    out = {};
    return nullptr;
  }
  const size_t point = choice.entity.find('.');
  const bool is_valid = point != std::string::npos && point + 1 < choice.entity.size() &&
                        std::all_of(choice.entity.begin() + point + 1, choice.entity.end(), [](char byte) {
                          return (byte >= 'a' && byte <= 'z') || (byte >= '0' && byte <= '9') || byte == '_';
                        });
  if (!is_valid)
    return "it is not the name of an entity such as light.kitchen";
  static const char *const KNOWN[] = {"switch", "light", "scene", "script", "cover", "sensor", "binary_sensor",
                                      "weather"};
  const std::string domain = choice.domain();
  if (std::none_of(std::begin(KNOWN), std::end(KNOWN), [&domain](const char *each) { return domain == each; }))
    return "only switch, light, scene, script, cover, sensor, binary_sensor and weather can be a tile";
  out = choice;
  return nullptr;
}

static bool is_on(const TileChoice &choice, const TileState &state) {
  // A scene has the time of its last start as its state.
  if (choice.domain() == "cover")
    return state.state == "open" || state.state == "opening";
  return state.state == "on";
}

const char *tile_action(const TileChoice &choice, const TileState &state) {
  const std::string domain = choice.domain();
  const bool is_lit = is_on(choice, state);
  if (domain == "light")
    return is_lit ? "light.turn_off" : "light.turn_on";
  if (domain == "switch")
    return is_lit ? "switch.turn_off" : "switch.turn_on";
  if (domain == "cover")
    return "cover.toggle";
  if (domain == "scene")
    return "scene.turn_on";
  if (domain == "script")
    return "script.turn_on";
  return nullptr;
}

struct StateWords {
  const char *device_class;
  const char *off[2];  // German and English
  const char *on[2];
};

// Words for the states of a binary sensor. The display itself has those for on and off.
static constexpr StateWords STATES[] = {
    {"window", {"zu", "closed"}, {"offen", "open"}},
    {"door", {"zu", "closed"}, {"offen", "open"}},
    {"garage_door", {"zu", "closed"}, {"offen", "open"}},
    {"opening", {"zu", "closed"}, {"offen", "open"}},
    {"motion", {"ruhig", "clear"}, {"Bewegung", "motion"}},
    {"occupancy", {"frei", "clear"}, {"belegt", "occupied"}},
    {"presence", {"weg", "away"}, {"da", "home"}},
    {"moisture", {"trocken", "dry"}, {"nass", "wet"}},
    {"battery", {"gut", "normal"}, {"schwach", "low"}},
    {"problem", {"gut", "OK"}, {"Problem", "problem"}},
    {"smoke", {"gut", "clear"}, {"Rauch", "smoke"}},
    {"gas", {"gut", "clear"}, {"Gas", "gas"}},
};

// Give a number at most two decimals below 10 and one above, with the sign of the language. Other texts stay.
static std::string number_of(const std::string &text, bool is_english) {
  const size_t point = text.find('.');
  const size_t first = !text.empty() && text[0] == '-' ? 1 : 0;
  const auto is_digit = [](char byte) { return byte >= '0' && byte <= '9'; };
  if (point == std::string::npos || point <= first || point + 1 == text.size() || text.size() > NUMBER_MAX_BYTES ||
      !std::all_of(text.begin() + first, text.begin() + point, is_digit) ||
      !std::all_of(text.begin() + point + 1, text.end(), is_digit))
    return text;
  const size_t most = point - first == 1 ? 2 : 1;
  std::string out = text;
  if (text.size() - point - 1 > most) {
    char shown[NUMBER_MAX_BYTES + 4];
    std::snprintf(shown, sizeof(shown), "%.*f", static_cast<int>(most), std::strtod(text.c_str(), nullptr));
    out = shown;
  }
  if (!is_english)
    std::replace(out.begin(), out.end(), '.', ',');
  return out;
}

bool is_lost_state(const std::string &entity, const std::string &state) {
  // A scene or a script that was never used has the state "unknown", and can be started.
  const bool is_start = entity.rfind("scene.", 0) == 0 || entity.rfind("script.", 0) == 0;
  return state == "unavailable" || (state == "unknown" && !is_start);
}

static std::string value_of(const TileChoice &choice, const TileState &state, bool is_english) {
  const std::string domain = choice.domain();
  if (domain == "scene")
    return is_english ? "Scene" : "Szene";
  if (domain == "script") {
    if (is_on(choice, state))
      return is_english ? "running" : "läuft";
    return is_english ? "Script" : "Skript";
  }
  if (domain == "sensor")
    return number_of(state.state, is_english);
  if (domain == "weather" && !state.temperature.empty())
    return number_of(state.temperature, is_english);
  if (const Weather *weather = weather_of(choice, state))
    return weather->words[is_english ? 1 : 0];
  if (domain == "binary_sensor" && (state.state == "on" || state.state == "off")) {
    for (const StateWords &each : STATES) {
      if (state.device_class == each.device_class)
        return (state.state == "on" ? each.on : each.off)[is_english ? 1 : 0];
    }
  }
  if (domain == "cover" && !is_english) {
    static constexpr struct {
      const char *state;
      const char *word;
    } WORDS[] = {{"open", "offen"}, {"closed", "zu"}, {"opening", "öffnet"}, {"closing", "schließt"}};
    for (const auto &each : WORDS) {
      if (state.state == each.state)
        return each.word;
    }
  }
  return state.state;
}

std::vector<uint8_t> tile_content(const TileChoice &choice, const TileState &state, bool is_english) {
  if (choice.entity.empty())
    return {};
  // An entrance never opens by one touch.
  const bool is_entrance =
      choice.domain() == "cover" && symbol_of(choice, {"", "", "", state.device_class, "", false}) == Symbol::DOOR;
  const uint8_t touch =
      tile_action(choice, state) == nullptr || state.state.empty() ? 0 : choice.asks || is_entrance ? 2 : 1;
  std::vector<uint8_t> out{touch, static_cast<uint8_t>((is_on(choice, state) ? 1 : 0) | (state.is_old ? 2 : 0)),
                           static_cast<uint8_t>(symbol_of(choice, state))};
  const auto add = [&out](const std::string &text, size_t most) {
    const std::string own = clean_text(text, most);
    out.push_back(static_cast<uint8_t>(own.size()));
    out.insert(out.end(), own.begin(), own.end());
  };
  // Below the temperature is what the weather is like.
  const Weather *weather = state.temperature.empty() ? nullptr : weather_of(choice, state);
  const std::string name = state.name.empty() ? choice.entity.substr(choice.entity.find('.') + 1) : state.name;
  add(weather != nullptr ? weather->words[is_english ? 1 : 0] : name, NAME_MAX_BYTES);
  add(value_of(choice, state, is_english), VALUE_MAX_BYTES);
  add(state.unit, UNIT_MAX_BYTES);
  return out;
}

}  // namespace esphome::ecam452
