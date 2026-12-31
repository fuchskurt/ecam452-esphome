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
#include <cstring>

#include "esphome/core/helpers.h"

namespace esphome::ecam452 {

// Byte 0 is the drink id, byte 1 the action (0x03 brew, 0x02 cancel).
static const BrewCmd BREW_CMDS[] = {
    // Coffee / espresso (any accessory)
    {"espresso", 0x01, "010308000100281b010204270106"},
    {"coffee", 0x02, "02031b010100b40203270106"},
    {"long_coffee", 0x03, "03030100a01b010203270106"},
    {"2x_espresso", 0x04, "040308010100501b010204270106"},
    {"doppio_pl", 0x05, "05030100781b01270106"},
    {"espresso_bs", 0xc8, "c8030100281b01270106"},
    // Water spout
    {"americano", 0x06, "06030100280f006e1b010203270106"},
    {"hot_water", 0x10, "10031c010f00e11b03270106"},
    {"tea", 0x16, "16031c010f00961b010d01270106"},
    // Coffee pot (any accessory)
    {"coffee_pot", 0x17, "170301007d1b000203270106"},
    // Hot milk carafe
    {"cortado", 0x18, "18030b010c011c020100281b010203090046270106"},
    {"cappuccino", 0x07, "07030b021c020100411b0102030900cf270106"},
    {"latte_macch", 0x08, "08030b011c020100481b02020509017d270106"},
    {"caffelatte", 0x09, "09030b001c0201003c1b0102030901b3270106"},
    {"flat_white", 0x0a, "0a030b010c011c0201003c1b010203090118270106"},
    {"espr_macch", 0x0b, "0b030b021c0201001e1b01020309003b270106"},
    {"hot_milk", 0x0c, "0c030b021c020901ba1b01270106"},
    {"capp_doppio_pl", 0x0d, "0d030b021c020100641b010900b8270106"},
    {"capp_reverse", 0x0f, "0f030b020c011c020100411b0102030900cf270106"},
    // Brew over ice (any accessory)
    {"brew_over_ice", 0x1b, "1b030100641b010201270106"},
    // Cold milk carafe
    {"i_americano", 0x32, "32030100280f005a1b010201270106"},
    {"i_cappuccino", 0x33, "33030b021c060100411b01020109005e270106"},
    {"i_latte_macch", 0x34, "34030b011c060100411b0109008f0201270106"},
    {"i_capp_mix", 0x35, "35030b020c011c060100411b010900610201270106"},
    {"i_flatwhite", 0x36, "36030b010c011c0601003c1b010900680201270106"},
    {"i_coldmilk", 0x37, "37030b021c060900bb1b01270106"},
    {"i_caffelatte", 0x38, "38030b001c060c010100411b010900ab0201270106"},
    {"ice_espr", 0x39, "390301003c1b010201270106"},
    // To go, hot milk carafe
    {"m_americano", 0x50, "50031bff01005f0f01040201270106"},
    {"m_cappuccino", 0x51, "51030b021bff1c0201005a0901350201270106"},
    {"m_latte_macch", 0x52, "52030b011bff1c0201004c09017f0201270106"},
    {"m_caffelatte", 0x53, "53030b001bff1c020100440901d40201270106"},
    {"m_capp_mix", 0x54, "54030b021bff1c020c0101005a0901150201270106"},
    {"m_flat_white", 0x55, "55030b011bff1c020c0101005a0901860201270106"},
    {"m_hot_milk", 0x56, "56030b021bff1c020901bf270106"},
    // To go, cold milk carafe
    {"mi_over_ice", 0x64, "64031bff0100c80201270106"},
    {"mi_americano", 0x65, "65031bff0100370f00960201270106"},
    {"mi_capp", 0x66, "66030b021bff1c060100410900610201270106"},
    {"mi_latte_macch", 0x67, "67030b011bff1c060100310900670201270106"},
    {"mi_cafflatt", 0x68, "68030b001bff1c060c010100310900790201270106"},
    {"mi_capp_mix", 0x69, "69030b021bff1c060c010100410900600201270106"},
    {"mi_flat_white", 0x6a, "6a030b011bff1c060c0101003c0900640201270106"},
    {"mi_cold_milk", 0x6b, "6b030b021bff1c06090097270106"},
    // Cold brew (milk drinks need the cold milk carafe)
    // Tag 0x1f = 3 marks a cold brew and 0x26 its strength. The amounts are those of the TFT.
    {"cb_coffee", 0x78, "780302011b011f032601270106"},
    {"cb_coffee_ess", 0x79, "790302011b011f032601270106"},
    {"cb_coffee_pot", 0x7a, "7a0302011b011f032601270106"},
    {"cb_latte", 0x7b, "7b030b011c0602011b011f032601270106"},
    {"cb_cappuccino", 0x7c, "7c030b020c011c0602011b011f032601270106"},
    {"cb_mug", 0x8c, "8c0302011b011f032601270106"},
    {"cb_latte_mug", 0x8d, "8d030b011c0602011b011f032601270106"},
    {"cb_capp_mug", 0x8e, "8e030b021c060c0102011b011f032601270106"},
};

const BrewCmd *find_brew(uint8_t id) {
  for (const auto &cmd : BREW_CMDS) {
    if (cmd.id == id)
      return &cmd;
  }
  return nullptr;
}

std::vector<uint8_t> brew_data(const BrewCmd &cmd, uint8_t user_slot, bool cancel) {
  std::vector<uint8_t> data;
  parse_hex(cmd.hex, data, strlen(cmd.hex) / 2);
  if (data.size() < 3)
    return data;
  // The table has the requests of user profile 1.
  data.back() = recipe_tail(user_slot, RECIPE_PREPARE);
  if (cancel)
    data[1] = RECIPE_CANCEL;
  return data;
}

uint8_t required_accessory(uint8_t id) {
  if ((id >= 0x07 && id <= 0x0d) || id == 0x0f || id == 0x18 || (id >= 0x50 && id <= 0x56))
    return ACC_HOT_MILK;
  if ((id >= 0x32 && id <= 0x39) || (id >= 0x64 && id <= 0x6b) || id == 0x7b || id == 0x7c || id == 0x8d || id == 0x8e)
    return ACC_COLD_MILK;
  if (id == 0x06 || id == 0x10 || id == 0x16)
    return ACC_WATER_SPOUT;
  return ACC_ANY;
}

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

// A surrogate half (nothing a name should contain) becomes '?'.
std::string utf16be_decode(const uint8_t *p, size_t bytes) {
  std::string s;
  for (size_t i = 0; i + 1 < bytes; i += 2) {
    uint16_t cp = be16(p + i);
    if (cp == 0)
      break;
    if (cp < 0x80) {
      s += (char) cp;
    } else if (cp < 0x800) {
      s += (char) (0xc0 | (cp >> 6));
      s += (char) (0x80 | (cp & 0x3f));
    } else if (cp >= 0xd800 && cp <= 0xdfff) {
      s += '?';
    } else {
      s += (char) (0xe0 | (cp >> 12));
      s += (char) (0x80 | ((cp >> 6) & 0x3f));
      s += (char) (0x80 | (cp & 0x3f));
    }
  }
  return s;
}

// 4-byte (non-BMP) and malformed sequences become '?'.
void utf16be_encode(std::vector<uint8_t> &out, const std::string &s, size_t bytes) {
  size_t written = 0, i = 0;
  while (i < s.size() && written + 2 <= bytes) {
    const uint8_t c = s[i];
    uint16_t cp = '?';
    if (c < 0x80) {
      cp = c;
      i += 1;
    } else if ((c & 0xe0) == 0xc0 && i + 1 < s.size()) {
      cp = ((c & 0x1f) << 6) | ((uint8_t) s[i + 1] & 0x3f);
      i += 2;
    } else if ((c & 0xf0) == 0xe0 && i + 2 < s.size()) {
      cp = ((c & 0x0f) << 12) | (((uint8_t) s[i + 1] & 0x3f) << 6) | ((uint8_t) s[i + 2] & 0x3f);
      i += 3;
    } else {
      i += 1;
      while (i < s.size() && ((uint8_t) s[i] & 0xc0) == 0x80)
        i += 1;
    }
    out.push_back(cp >> 8);
    out.push_back(cp & 0xff);
    written += 2;
  }
  out.insert(out.end(), bytes - written, 0x00);
}

BeanAdaptResult beanadapt_calc(const std::string &roast, int grinder, const std::string &feedback) {
  const bool dark = roast == "dark";
  const uint8_t b0 = dark ? 0x08 : 0x0a;
  uint8_t b1 = dark ? 0x01 : 0x02;
  int b2 = dark ? 0x03 : 0x04;
  const int dial = dark ? std::max(1, grinder - 1) : grinder;

  if (feedback == "too_watery") {
    b2 += 1;
  } else if (feedback == "too_strong") {
    if (dark) {
      b1 = std::min<uint8_t>(b1 + 1, 0x02);
      b2 += 1;
    } else {
      b2 -= 1;
    }
  }
  return {b0, b1, (uint8_t) std::clamp(b2, 1, 7), dial};
}

// From the table of the machine, which knows the tags 0x00 to 0x27.
int recipe_tag_len(uint8_t tag) {
  if (tag > 0x27)
    return -1;
  return tag == 0x01 || tag == 0x09 || tag == 0x0f ? 2 : 1;
}

}  // namespace esphome::ecam452
