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

#include "ecam452_protocol.h"

#include <algorithm>
#include <cstdio>
#include <iterator>

namespace esphome::ecam452 {

// The places are those of PROTOCOL.md.
bool parse_state(const std::vector<uint8_t> &content, MachineState &out) {
  if (content.size() < 44)
    return false;
  const uint8_t *d = content.data();
  out.function = static_cast<Function>(d[0]);
  out.drink = d[1] <= DRINKS ? d[1] : 0;
  out.step = d[2];
  out.progress = d[3];
  out.question = d[4];
  out.accessory = d[5];
  out.tank_missing = (d[6] & 0x01) == 0;
  out.container_missing = (d[6] & 0x02) == 0;
  out.water_low = d[6] & 0x04;
  out.water_above_mark = d[6] & 0x08;
  out.fault = d[7];
  out.alarms = le32(d + 8);
  out.motor = d[12] & 0x03;  // up, home
  out.pump = d[12] & 0x08;
  out.grinder = d[12] & 0x10;
  out.valve_boiler = d[12] & 0x40;
  out.valve_outlet = d[12] & 0x80;
  out.display = static_cast<DisplayBoard>(d[13]);
  out.heater_level = d[14];
  out.frequency = d[15];
  out.flow = d[16] / 10.0f;
  out.puck = d[17];
  out.puck_wanted = d[18];
  out.boiler = le16(d + 19) / 10.0f;
  out.target = le16(d + 21) / 10.0f;
  out.voltage = le16(d + 23);
  out.position = le16(d + 25);
  out.volume = le16(d + 27);
  out.water_left = le16(d + 29);
  out.until_off = le16(d + 31);
  out.coffee = le16(d + 33);
  out.milk = le16(d + 35) / 10.0f;
  out.water = le16(d + 37);
  out.damaged_display = le16(d + 39);
  out.damaged_module = le16(d + 41);
  out.refills = d[43];
  return true;
}

const char *function_text(Function function) {
  switch (function) {
    case Function::START:
      return "waiting for the mains";
    case Function::DRINK:
      return "brewing";
    case Function::READY:
      return "idle";
    case Function::STANDBY:
      return "standby";
    case Function::SWITCH_ON:
      return "heating";
    case Function::SWITCH_OFF:
      return "turning off";
    case Function::FILLING:
      return "filling";
    case Function::RINSE:
      return "rinsing";
    case Function::CLEAN_MILK:
      return "cleaning";
    case Function::DESCALE:
      return "descaling";
    case Function::BLOCKED:
      return "brew unit blocked";
    case Function::CHANGE_FILTER:
      return "new filter";
    case Function::RESTORE:
      return "factory reset";
    case Function::MISSING:
      return "brew unit missing";
    case Function::EMPTY:
      return "emptying";
    case Function::NO_WATER:
      return "no water flow";
    case Function::REMOVE_BREW_UNIT:
      return "brew unit care";
  }
  return "unknown";
}

const char *step_text(uint8_t step) {
  static constexpr const char *STEPS[] = {"None",        "Heating", "Grinding", "Pressing",  "Pre-infusion",
                                          "Extraction",  "Milk",    "Water",    "Rinsing",   "Descaling",
                                          "Drying",      "Dripping", "Waiting", "More Possible", "Saving"};
  return step < std::size(STEPS) ? STEPS[step] : "Unknown";
}

const char *outcome_text(uint8_t outcome) {
  switch (static_cast<Outcome>(outcome)) {
    case Outcome::DONE:
      return "done";
    case Outcome::FORBIDDEN:
      return "allow remote control in the settings at the display";
    case Outcome::BUSY:
      return "the display board is busy";
    case Outcome::SILENT:
      return "the display board does not answer";
    case Outcome::INVALID:
      return "a value is not valid";
    case Outcome::FULL:
      return "no room for another changed recipe";
    case Outcome::NOT_READY:
      return "the machine is not ready for it";
    case Outcome::ACCESSORY:
      return "it needs another accessory";
    case Outcome::WATER:
      return "too little water";
    case Outcome::GROUNDS:
      return "no room in the grounds container";
    case Outcome::FAULT:
      return "a fault was open and is confirmed now, try again";
  }
  return "the machine does not tell why";
}

const char *display_text(DisplayBoard display) {
  switch (display) {
    case DisplayBoard::LOADER:
      return "its loader runs";
    case DisplayBoard::FIRMWARE:
      return "its firmware runs";
    default:
      return "does not answer";
  }
}

bool has_water(uint8_t drink) {
  // Americano, hot water and tea, hot, iced and to go.
  static constexpr uint8_t WITH_WATER[] = {6, 17, DRINK_TEA, 21, 33, 41};
  return std::find(std::begin(WITH_WATER), std::end(WITH_WATER), drink) != std::end(WITH_WATER);
}

std::vector<uint8_t> Recipe::bytes() const {
  std::vector<uint8_t> out = this->key.bytes();
  out[1] |= this->strength << 2 | this->tea << 5;
  out.push_back(this->coffee);
  out.push_back(this->extra);
  return out;
}

bool Recipe::parse(const uint8_t *data, size_t length, Recipe &out) {
  if (length < 4)
    return false;
  out.key = {(uint8_t) (data[0] & 0x3F), (uint8_t) (data[0] >> 6), (uint8_t) (data[1] & 0x03)};
  out.strength = data[1] >> 2 & 0x07;
  out.tea = data[1] >> 5 & 0x07;
  out.coffee = data[2];
  out.extra = data[3];
  return out.key.drink >= 1 && out.key.drink <= DRINKS;
}

std::string clean_text(const std::string &name, size_t most) {
  std::string text;
  for (size_t i = 0; i < name.size();) {
    const uint8_t first = name[i];
    const size_t length = first < 0x80 ? 1 : first < 0xE0 ? 2 : first < 0xF0 ? 3 : 4;
    const std::string character = name.substr(i, length);
    i += length;
    // Control characters are U+0000 to U+001F and U+007F to U+009F.
    const bool is_control = first < 0x20 || first == 0x7F ||
                            (first == 0xC2 && character.size() == 2 && (uint8_t) character[1] < 0xA0);
    if (is_control)
      continue;
    if (text.size() + character.size() > most)
      break;
    text += character;
  }
  return text;
}

std::array<uint32_t, 4> name_values(const std::string &name) {
  const std::string text = clean_text(name, NAME_LENGTH);
  std::array<uint32_t, 4> values{};
  for (size_t i = 0; i < text.size(); i++)
    values[i / 4] |= (uint32_t) (uint8_t) text[i] << (8 * (i % 4));
  return values;
}

std::string name_text(const std::array<uint32_t, 4> &values) {
  std::string text;
  for (size_t i = 0; i < NAME_LENGTH; i++) {
    const uint8_t byte = byte_of(values[i / 4], i % 4);
    if (byte == 0)
      break;
    text += (char) byte;
  }
  return text;
}

std::string serial_text(const std::array<uint32_t, 5> &values) {
  std::string serial;
  for (size_t i = 0; i < 19; i++)
    serial += (char) byte_of(values[i / 4], 3 - i % 4);
  serial.resize(std::min(serial.find('\0'), serial.size()));
  while (!serial.empty() && serial.back() == ' ')
    serial.pop_back();
  return serial;
}

static const char *refit_text(const MachineState &state) {
  if (state.tank_missing)
    return "Put the water tank in";
  if (state.container_missing)
    return "Put the grounds container in";
  switch (state.function) {
    case Function::CLEAN_MILK:
      return "Attach the milk carafe and turn its dial to Clean";
    case Function::DESCALE:
    case Function::EMPTY:
    case Function::FILLING:
    case Function::CHANGE_FILTER:
    case Function::NO_WATER:
      return "Attach the water spout";
    case Function::DRINK:
      return has_water(state.drink) ? "Attach the water spout" : "Attach the milk carafe again";
    default:
      return "Attach the accessory again";
  }
}

static const char *confirm_text(const MachineState &state) {
  if (state.has(ALARM_WATER_CIRCUIT))
    return "Check the water tank and put it in firmly, then confirm";
  switch (state.function) {
    case Function::CLEAN_MILK:
      return "Confirm to clean the milk carafe now";
    case Function::DESCALE:
      return "Confirm to go on with the descaling";
    case Function::BLOCKED:
    case Function::MISSING:
    case Function::REMOVE_BREW_UNIT:
      return "Take the brew unit out, rinse it with water and put it in, then confirm";
    default:
      return "Confirm the next step";
  }
}

// The function decides, as the display does.
const char *question_text(const MachineState &state) {
  switch (state.question) {
    case 0:
      return "Nothing";
    case 2:
      if (state.function == Function::DESCALE) {
        // The vessel has room for one tank, and the filter comes back after the first rinse.
        return state.progress > 50
                   ? "Empty the vessel and put it back. Rinse the tank, put the water filter in if there is one, and fill "
                     "the tank with fresh water, then confirm"
                   : "Empty the vessel and put it back. Rinse the tank and fill it with fresh water, then confirm";
      }
      if (state.function == Function::FILLING)
        return "Rinse the tank and fill it with fresh water, then confirm";
      return state.function == Function::CHANGE_FILTER ? "Fill the tank, then confirm"
                                                       : "Fill the tank, the program goes on by itself";
    case 3:
      return "Empty the water tank and put it in, then confirm";
    case 4:
      return "Place an empty cup, then confirm";
    case 5:
      return "Take the cup away, then confirm";
    case 6:
      if (state.tank_missing || state.container_missing)
        return refit_text(state);
      if (!state.has(ALARM_GROUNDS_FULL))
        return "Fill the tank";
      return state.water_low ? "Fill the tank and empty the grounds container"
                             : "Empty the grounds container and leave it out for 10 s";
    case 7:
      return state.has(ALARM_NO_COFFEE) ? "Fill in beans, then confirm" : "Fill in ground coffee, then confirm";
    case 8:
      return "Take the tank out, check the brew unit behind it and put the tank in";
    case 9:
      return refit_text(state);
    case 10:
      return "The program is done, confirm it";
    default:
      return confirm_text(state);
  }
}

const char *Waking::follow(Function function, uint32_t now) {
  if (function != Function::SWITCH_ON && (function != Function::STANDBY || this->has_begun))
    return "the machine was turned off or does something else";
  this->has_begun |= function == Function::SWITCH_ON;
  return now - this->since >= (this->has_begun ? TIMEOUT_MS : BEGIN_MS) ? "the machine did not get ready" : nullptr;
}

const char *program_text(Function function) {
  switch (function) {
    case Function::SWITCH_ON:
      return "Power on";
    case Function::SWITCH_OFF:
      return "Power off";
    case Function::RINSE:
      return "Rinse";
    case Function::CLEAN_MILK:
      return "Cleaning of the milk carafe";
    case Function::DESCALE:
      return "Descaling";
    case Function::CHANGE_FILTER:
      return "New filter";
    case Function::EMPTY:
      return "Emptying";
    case Function::REMOVE_BREW_UNIT:
      return "Removal of the brew unit";
    default:
      return "Program";
  }
}

const char *preparation_text(Function function) {
  switch (function) {
    case Function::DESCALE:
      return "Take the water filter out if there is one, fill 100 ml of descaler and 1 l of water into the tank, attach "
             "the water spout and place a vessel for 2 l, then confirm";
    case Function::EMPTY:
      return "Attach the water spout and place a vessel, then confirm";
    default:
      return nullptr;
  }
}

static void append_text(std::string &list, const char *text) {
  if (!list.empty())
    list += ", ";
  list += text;
}

std::string alarm_text(uint32_t alarms, bool container_missing) {
  static constexpr struct {
    uint32_t bit;
    const char *text;
  } ALARMS[] = {
      {ALARM_TANK_MISSING, "Water tank missing"},
      {ALARM_WATER_EMPTY, "Water empty"},
      {ALARM_GROUNDS_FULL, "Grounds container full"},
      {ALARM_NO_COFFEE, "No beans"},
      {ALARM_FEW_BEANS, "Few beans"},
      {ALARM_MILK_CLEAN, "Clean milk carafe"},
      {ALARM_DESCALE, "Descale"},
      {ALARM_FILTER, "Replace filter"},
      {ALARM_TOO_FINE, "Ground too fine"},
      {ALARM_TOO_MUCH_COFFEE, "Too much coffee"},
      {ALARM_BREW_UNIT_MISSING, "Brew unit missing"},
      {ALARM_BREW_UNIT, "Brew unit fault"},
      {ALARM_WATER_CIRCUIT, "No water flow"},
      {ALARM_BOILER, "Boiler fault"},
      {ALARM_EEPROM, "Settings memory fault"},
      {ALARM_SERVICE, "Service needed"},
  };
  std::string out;
  for (const auto &alarm : ALARMS) {
    if (alarms & alarm.bit)
      append_text(out, alarm.text);
  }
  if (container_missing)
    append_text(out, "Grounds container missing");
  return out.empty() ? "OK" : out;
}

std::string fault_text(uint8_t code) {
  switch (code) {
    case 0x00:
      return "None";
    case 0x01:
      return "Brew unit missing";
    case 0x02:
      return "Brew unit blocked";
    case 0x07:
      return "Brew unit went too far";
    case 0x08:
      return "Brew unit moved too long";
    case 0x09:
      return "Brew unit switches";
    case 0x0b:
      return "Brew unit stopped";
    case 0x0c:
      return "Brew unit tried too often";
    case 0x15:
    case 0x16:
      return "No water flow";
    case 0x17:
      return "Tank empty";
    case 0x29:
      return "Boiler sensor";
    case 0x2a:
      return "Boiler does not heat as expected";
    case 0x40:
      return "Something ran for too long";
    case 0x41:
      return "Switches of the water tank";
    default: {
      char text[16];
      snprintf(text, sizeof(text), "Code 0x%02x", code);
      return text;
    }
  }
}

// RCC_CSR2 of the STM32G0, bit 31 (low power) in bit 0 down to bit 25 (option bytes) in bit 6.
std::string reset_text(uint8_t cause) {
  static constexpr const char *CAUSES[] = {"Low power", "Window watchdog", "Watchdog",    "Software",
                                           "Power on",  "Reset pin",       "Option bytes"};
  // The other causes pull the reset pin, too.
  static constexpr uint8_t PIN = 1 << 5;
  const uint8_t shown = (cause & ~PIN & 0x7f) != 0 ? cause & ~PIN : cause;
  std::string out;
  for (size_t i = 0; i < 7; i++) {
    if (shown & (1 << i))
      append_text(out, CAUSES[i]);
  }
  return out.empty() ? "Unknown" : out;
}

const char *accessory_name(uint8_t accessory) {
  switch (accessory) {
    case ACC_WATER_SPOUT:
      return "Water Spout";
    case ACC_HOT_MILK:
      return "Hot Milk Carafe";
    case ACC_HOT_MILK_CLEANING:
      return "Hot Milk Carafe (Cleaning)";
    case ACC_COLD_MILK:
      return "Cold Milk Carafe";
    case ACC_COLD_MILK_CLEANING:
      return "Cold Milk Carafe (Cleaning)";
    default:
      return "None";
  }
}

}  // namespace esphome::ecam452
