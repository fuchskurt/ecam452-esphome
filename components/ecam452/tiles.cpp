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
#include <cstring>

namespace esphome::ecam452 {

// Longest texts that the display takes, in bytes.
static constexpr size_t NAME_MAX_BYTES = 24;
static constexpr size_t VALUE_MAX_BYTES = 16;
static constexpr size_t UNIT_MAX_BYTES = 8;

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

static Symbol symbol_of(const TileChoice &choice, const TileState &state) {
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
  static const char *const KNOWN[] = {"switch", "light", "scene", "script", "cover", "sensor", "binary_sensor"};
  const std::string domain = choice.domain();
  if (std::none_of(std::begin(KNOWN), std::end(KNOWN), [&domain](const char *each) { return domain == each; }))
    return "only switch, light, scene, script, cover, sensor and binary_sensor can be a tile";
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

// The display knows only the words for on and off.
static std::string value_of(const TileChoice &choice, const TileState &state, bool is_english) {
  const std::string domain = choice.domain();
  if (domain == "scene")
    return "";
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
  add(state.name.empty() ? choice.entity.substr(choice.entity.find('.') + 1) : state.name, NAME_MAX_BYTES);
  add(value_of(choice, state, is_english), VALUE_MAX_BYTES);
  add(state.unit, UNIT_MAX_BYTES);
  return out;
}

}  // namespace esphome::ecam452
