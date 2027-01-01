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

namespace esphome::ecam452 {

// The places are those of PROTOCOL.md.
bool parse_state(const std::vector<uint8_t> &content, MachineState &out) {
  if (content.size() < 35)
    return false;
  const uint8_t *d = content.data();
  out.accessory = d[0];
  out.container_missing = d[1] & 0x08;
  out.tank_missing = d[1] & 0x10;
  out.water_above_mark = d[1] & 0x80;
  out.op_type = d[2];
  out.sub_state = d[3];
  out.progress = d[4];
  out.alarms = le32(d + 5);
  out.fault = d[9];
  out.motor_up = d[10] & 0x01;
  out.motor_home = d[10] & 0x02;
  out.heater = d[10] & 0x04;
  out.pump = d[10] & 0x08;
  out.grinder = d[10] & 0x10;
  out.valve_boiler = d[10] & 0x40;
  out.valve_outlet = d[10] & 0x80;
  out.is_supplied = d[11] & 0x80;
  out.digest = le32(d + 12);
  out.heater_level = d[16];
  out.frequency = d[17];
  out.flow = d[18] / 10.0f;
  out.puck = d[19];
  out.puck_wanted = d[20];
  out.boiler = le16(d + 21) / 10.0f;
  out.target = le16(d + 23) / 10.0f;
  out.voltage = le16(d + 25);
  out.position = le16(d + 27);
  out.volume = le16(d + 29);
  out.water_left = le16(d + 31);
  out.until_off = le16(d + 33);
  out.question = content.size() > 35 ? d[35] : 0;  // older firmware does not tell it
  return true;
}

const char *state_name(const MachineState &p) {
  switch (p.op_type) {
    case STATE_STANDBY:
      return "standby";
    case STATE_TURNING_ON:
      return "heating";
    case STATE_TURNING_OFF:
      return "turning off";
    case STATE_DESCALING:
      return "descaling";
    case STATE_STEAM:
      return "steam";
    case STATE_BREW_UNIT_BLOCKED:
      return "brew unit blocked";
    case STATE_COFFEE:
      return p.is_idle() ? "idle" : "brewing";
    case STATE_RINSING:
    case STATE_COLD_RINSE:
    case STATE_HOT_RINSE:
      return "rinsing";
    case STATE_MILK:
      return "milk";
    case STATE_WATER:
      return "dispensing";
    case STATE_CLEANING_MILK:
      return "cleaning";
    case STATE_FILLING:
      return "filling";
    case STATE_EMPTYING:
      return "emptying";
    case STATE_BREW_UNIT_MISSING:
      return "brew unit missing";
    case STATE_BREW_UNIT_CARE:
      return "brew unit care";
    case STATE_RESET:
      return "factory reset";
    default:
      return "unknown";
  }
}

const char *phase_name(const MachineState &p) {
  switch (p.op_type) {
    case STATE_COFFEE:
      break;
    case STATE_COLD_RINSE:
    case STATE_HOT_RINSE:
      return "Rinsing";
    case STATE_MILK:
    case STATE_STEAM:
      return "Milk";
    case STATE_WATER:
      return "Water";
    default:
      return "None";
  }
  if (p.is_idle())
    return "None";
  if (p.sub_state <= 3)
    return "Preparing";
  if (p.sub_state == 4)
    return "Grinding";
  if (p.sub_state <= 7)
    return "Pressing";
  if (p.sub_state <= 10)
    return "Pre-infusion";
  if (p.sub_state == PHASE_EXTRACTION)
    return "Extraction";
  if (p.sub_state <= 13)
    return "Dripping";
  if (p.sub_state == 14)
    return "Ejecting";
  return p.sub_state >= 120 ? "Water" : "Waiting";
}

const char *question_text(uint8_t question) {
  switch (question) {
    case 0:
      return "Nothing";
    case 2:
      return "Fill the tank with fresh water";
    case 3:
      return "Empty the water tank";
    case 4:
      return "Place an empty cup";
    case 5:
      return "Take the cup away";
    case 6:
      return "Fill the tank and empty the grounds container";
    case 7:
      return "Add beans or ground coffee";
    case 8:
      return "Take the tank out and check the brew unit";
    case 9:
      return "Put tank, grounds container and accessory back";
    default:
      return "Confirm on the display";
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
      {ALARM_BEANS_EMPTY, "Few beans"},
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

std::string recipe_error_text(uint8_t errors) {
  std::string out;
  if (errors & 0x01)
    append_text(out, "the machine does not know the recipe");
  if (errors & 0x02)
    append_text(out, "too little water");
  if (errors & 0x04)
    append_text(out, "no room in the grounds container");
  return out;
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
