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

uint16_t crc16(const uint8_t *data, size_t len) {
  uint16_t crc = 0x1D0F;
  for (size_t i = 0; i < len; i++) {
    crc ^= (uint16_t) data[i] << 8;
    for (int j = 0; j < 8; j++)
      crc = (crc & 0x8000) ? (uint16_t) ((crc << 1) ^ 0x1021) : (uint16_t) (crc << 1);
  }
  return crc;
}

uint8_t xor8(const uint8_t *data, size_t len) {
  uint8_t value = 0x55;
  for (size_t i = 0; i < len; i++)
    value ^= data[i];
  return value;
}

std::vector<uint8_t> build_sign_in(const uint8_t *mac) {
  std::vector<uint8_t> frame = {START_SIGN_IN_TX, 0x0f, 0xe4, 0x1f, 1, 0, 0, 0, 0};
  frame.insert(frame.end(), mac, mac + 6);
  frame.push_back(xor8(frame.data(), frame.size()));
  return frame;
}

static void append_crc(std::vector<uint8_t> &frame) {
  uint16_t crc = crc16(frame.data(), frame.size());
  frame.push_back(crc >> 8);
  frame.push_back(crc & 0xff);
}

// 0d [len] [prop_hi] [prop_lo] [data] [crc_hi] [crc_lo]; len counts itself, prop, data and CRC.
std::vector<uint8_t> build_frame(uint16_t prop, const std::vector<uint8_t> &data) {
  std::vector<uint8_t> frame = {START_TX, (uint8_t) (data.size() + 5), (uint8_t) (prop >> 8), (uint8_t) prop};
  frame.insert(frame.end(), data.begin(), data.end());
  append_crc(frame);
  return frame;
}

// Byte 4 is the drink id, byte 5 the action (0x03 brew, 0x02 cancel).
static const BrewCmd BREW_CMDS[] = {
    // Coffee / espresso (any accessory)
    {"espresso", 0x01, "0d1383f0010308000100281b0102042701062763"},
    {"coffee", 0x02, "0d1183f002031b010100b402032701065dde"},
    {"long_coffee", 0x03, "0d1183f003030100a01b010203270106b01c"},
    {"2x_espresso", 0x04, "0d1383f0040308010100501b010204270106d738"},
    {"doppio_pl", 0x05, "0d0f83f005030100781b012701067578"},
    {"espresso_bs", 0xc8, "0d0f83f0c8030100281b012701061bf9"},
    // Water spout
    {"americano", 0x06, "0d1483f006030100280f006e1b010203270106f69b"},
    {"hot_water", 0x10, "0d1183f010031c010f00e11b03270106713c"},
    {"tea", 0x16, "0d1383f016031c010f00961b010d01270106b65b"},
    // Coffee pot (any accessory)
    {"coffee_pot", 0x17, "0d1183f0170301007d1b000203270106afb9"},
    // Hot milk carafe
    {"cortado", 0x18, "0d1a83f018030b010c011c020100281b0102030900462701069e96"},
    {"cappuccino", 0x07, "0d1883f007030b021c020100411b0102030900cf27010613c3"},
    {"latte_macch", 0x08, "0d1883f008030b011c020100481b02020509017d27010611e1"},
    {"caffelatte", 0x09, "0d1883f009030b001c0201003c1b0102030901b32701061090"},
    {"flat_white", 0x0a, "0d1a83f00a030b010c011c0201003c1b010203090118270106d2dc"},
    {"espr_macch", 0x0b, "0d1883f00b030b021c0201001e1b01020309003b2701060485"},
    {"hot_milk", 0x0c, "0d1383f00c030b021c020901ba1b01270106e5c9"},
    {"capp_doppio_pl", 0x0d, "0d1683f00d030b021c020100641b010900b82701060569"},
    {"capp_reverse", 0x0f, "0d1a83f00f030b020c011c020100411b0102030900cf270106a38e"},
    // Brew over ice (any accessory)
    {"brew_over_ice", 0x1b, "0d1183f01b030100641b01020127010675b0"},
    // Cold milk carafe
    {"i_americano", 0x32, "0d1483f032030100280f005a1b0102012701061a6e"},
    {"i_cappuccino", 0x33, "0d1883f033030b021c060100411b01020109005e2701062656"},
    {"i_latte_macch", 0x34, "0d1883f034030b011c060100411b0109008f0201270106265d"},
    {"i_capp_mix", 0x35, "0d1a83f035030b020c011c060100411b010900610201270106a0ec"},
    {"i_flatwhite", 0x36, "0d1a83f036030b010c011c0601003c1b0109006802012701061655"},
    {"i_coldmilk", 0x37, "0d1383f037030b021c060900bb1b01270106b917"},
    {"i_caffelatte", 0x38, "0d1a83f038030b001c060c010100411b010900ab02012701065db4"},
    {"ice_espr", 0x39, "0d1183f0390301003c1b010201270106c844"},
    // To go, hot milk carafe
    {"m_americano", 0x50, "0d1483f050031bff01005f0f010402012701065ce1"},
    {"m_cappuccino", 0x51, "0d1883f051030b021bff1c0201005a09013502012701068be4"},
    {"m_latte_macch", 0x52, "0d1883f052030b011bff1c0201004c09017f0201270106f4cd"},
    {"m_caffelatte", 0x53, "0d1883f053030b001bff1c020100440901d402012701068983"},
    {"m_capp_mix", 0x54, "0d1a83f054030b021bff1c020c0101005a09011502012701065242"},
    {"m_flat_white", 0x55, "0d1a83f055030b011bff1c020c0101005a09018602012701068782"},
    {"m_hot_milk", 0x56, "0d1383f056030b021bff1c020901bf270106ca33"},
    // To go, cold milk carafe
    {"mi_over_ice", 0x64, "0d1183f064031bff0100c802012701062109"},
    {"mi_americano", 0x65, "0d1483f065031bff0100370f00960201270106966e"},
    {"mi_capp", 0x66, "0d1883f066030b021bff1c06010041090061020127010675d9"},
    {"mi_latte_macch", 0x67, "0d1883f067030b011bff1c06010031090067020127010665b1"},
    {"mi_cafflatt", 0x68, "0d1a83f068030b001bff1c060c010100310900790201270106641b"},
    {"mi_capp_mix", 0x69, "0d1a83f069030b021bff1c060c010100410900600201270106b813"},
    {"mi_flat_white", 0x6a, "0d1a83f06a030b011bff1c060c0101003c09006402012701062513"},
    {"mi_cold_milk", 0x6b, "0d1383f06b030b021bff1c0609009727010625be"},
    // Cold brew (milk drinks need the cold milk carafe)
    // Tag 0x1f = 3 marks a cold brew and 0x26 its strength. The amounts are those of the TFT.
    {"cb_coffee", 0x78, "0d1283f0780302011b011f032601270106b449"},
    {"cb_coffee_ess", 0x79, "0d1283f0790302011b011f032601270106f12a"},
    {"cb_coffee_pot", 0x7a, "0d1283f07a0302011b011f0326012701063e8f"},
    {"cb_latte", 0x7b, "0d1683f07b030b011c0602011b011f03260127010671cb"},
    {"cb_cappuccino", 0x7c, "0d1883f07c030b020c011c0602011b011f0326012701068aef"},
    {"cb_mug", 0x8c, "0d1283f08c0302011b011f0326012701066548"},
    {"cb_latte_mug", 0x8d, "0d1683f08d030b011c0602011b011f032601270106b988"},
    {"cb_capp_mug", 0x8e, "0d1883f08e030b021c060c0102011b011f03260127010605d9"},
};

const BrewCmd *find_brew(uint8_t id) {
  for (const auto &cmd : BREW_CMDS) {
    if (cmd.id == id)
      return &cmd;
  }
  return nullptr;
}

std::vector<uint8_t> brew_frame(const BrewCmd &cmd, uint8_t user_slot, bool cancel) {
  std::vector<uint8_t> frame;
  parse_hex(cmd.hex, frame, strlen(cmd.hex) / 2);
  if (frame.size() < 9)
    return frame;
  // The table has the frames of user profile 1.
  frame.resize(frame.size() - 2);
  frame.back() = recipe_tail(user_slot, RECIPE_PREPARE);
  if (cancel)
    frame[5] = 0x02;
  append_crc(frame);
  return frame;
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

// d0 [len] 75 0f [accessory] [switches] [containers] [alarms 1, 2] [state] [sub] [progress] [alarms 3, 4] ...
MonitorPacket parse_monitor(const uint8_t *frame, size_t len) {
  MonitorPacket p{};
  if (len < 19)
    return p;
  const uint8_t *d = frame + 4;
  p.accessory = d[0];
  p.container_missing = d[1] & 0x08;
  p.tank_missing = d[1] & 0x10;
  p.water_above_mark = d[1] & 0x80;
  p.alarms = d[3] | (uint32_t) d[4] << 8 | (uint32_t) d[8] << 16 | (uint32_t) d[9] << 24;
  p.op_type = d[5];
  p.sub_state = d[6];
  p.progress = d[7];
  return p;
}

const char *state_name(const MonitorPacket &p) {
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

// Offsets are those of the whole frame, see PROTOCOL.md.
bool parse_diagnostics(const uint8_t *frame, size_t len, DiagnosticsPacket &out) {
  if (len < 63)
    return false;
  const uint8_t loads = frame[14];
  out.motor_up = loads & 0x01;
  out.motor_home = loads & 0x02;
  out.heater = loads & 0x04;
  out.pump = loads & 0x08;
  out.grinder = loads & 0x10;
  out.valve_boiler = loads & 0x40;
  out.valve_outlet = loads & 0x80;
  out.auxiliary = frame[15] & 0x80;
  out.fault = frame[13];
  out.grounds = frame[18] * 10;
  out.voltage = be16(frame + 19);
  out.position = be16(frame + 21);
  out.volume = be16(frame + 25);
  out.water_left = be16(frame + 27);
  out.flow = frame[29] / 10.0f;
  out.reset_cause = frame[36];
  out.boiler = frame[41];
  out.target = frame[42];
  out.heater_level = std::min<uint8_t>(frame[45], 10);
  out.frequency = frame[46] == 0xff ? 0 : frame[46];
  out.puck = frame[53];
  out.puck_wanted = frame[54];
  out.until_off = be16(frame + 55);
  return true;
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
