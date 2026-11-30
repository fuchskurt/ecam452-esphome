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

// Wire-level definitions and pure helpers for the ECAM452 UART protocol.
// See PROTOCOL.md for the frame format and the meaning of each prop.

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace esphome::ecam452 {

// Frame start bytes.
static constexpr uint8_t START_TX = 0x0d;  // ESP -> STM32
static constexpr uint8_t START_RX = 0xd0;  // STM32 -> ESP

// Prop codes (frame bytes 2-3).
static constexpr uint16_t PROP_MONITOR = 0x750f;
static constexpr uint16_t PROP_POWER = 0x840f;
static constexpr uint16_t PROP_SETTING_WRITE = 0x900f;  // also the STM32's PIN query
static constexpr uint16_t PROP_SETTING_READ = 0x950f;
static constexpr uint16_t PROP_TELEMETRY = 0xa10f;
static constexpr uint16_t PROP_PROFILE_CHANGED = 0xe10f;
static constexpr uint16_t PROP_RECIPE = 0x83f0;  // brew / cancel / write recipe, ready notify
static constexpr uint16_t PROP_PROFILE_READ = 0x95f0;
static constexpr uint16_t PROP_USER_LIST = 0xa4f0;
static constexpr uint16_t PROP_USER_WRITE = 0xa5f0;
static constexpr uint16_t PROP_RECIPE_READ = 0xa6f0;
static constexpr uint16_t PROP_USER_ACTIVE = 0xa9f0;
static constexpr uint16_t PROP_FAVORITES = 0xacf0;
static constexpr uint16_t PROP_BEAN_ACTIVE = 0xb9f0;
static constexpr uint16_t PROP_BEAN_READ = 0xbaf0;
static constexpr uint16_t PROP_BEAN_WRITE = 0xbbf0;
static constexpr uint16_t PROP_KEEPALIVE = 0xedf0;

// Setting addresses (90 0f / 95 0f, 95 f0).
static constexpr uint16_t ADDR_WATER_HARDNESS = 0x0032;
static constexpr uint16_t ADDR_TEMPERATURE = 0x003d;
static constexpr uint16_t ADDR_AUTO_OFF = 0x003e;
static constexpr uint16_t ADDR_USER_CONF = 0x003f;
static constexpr uint16_t ADDR_PIN = 0x00d2;
static constexpr uint16_t ADDR_ACTIVE_USER = 0x03ee;  // 0-based, read via 95 f0

// user_conf bits.
static constexpr uint32_t USER_CONF_BEEP = 0x04;
static constexpr uint32_t USER_CONF_ENERGY_SAVING = 0x10;

// Telemetry addresses (a1 0f).
static constexpr uint16_t TEL_GROUNDS_COUNT = 0x0028;
static constexpr uint16_t TEL_DESCALE = 0x002a;
static constexpr uint16_t TEL_ON_TIME = 0x0064;
static constexpr uint16_t TEL_DESCALE_WATER = 0x0069;
static constexpr uint16_t TEL_FILTER = 0x006c;
static constexpr uint16_t TEL_DRINKS_SINCE_DESCALE = 0x0074;
static constexpr uint16_t TEL_SERIAL = 0x00cd;
static constexpr uint16_t TEL_COUNT_COFFEE = 0x0bb8;
static constexpr uint16_t TEL_COUNT_MILK = 0x0bc2;
static constexpr uint16_t TEL_COUNT_WATER = 0x0bca;
static constexpr uint16_t TEL_COUNT_TEA = 0x0bd1;
static constexpr uint16_t TEL_BEVERAGE_WATER = 0x59da;
static constexpr uint16_t TEL_PUMP = 0xa802;

// Accessory on the dispensing port (monitor d[0]).
static constexpr uint8_t ACC_ANY = 0x00;
static constexpr uint8_t ACC_WATER_SPOUT = 0x01;
static constexpr uint8_t ACC_HOT_MILK = 0x02;
static constexpr uint8_t ACC_HOT_MILK_CLEANING = 0x04;
static constexpr uint8_t ACC_COLD_MILK = 0x06;
static constexpr uint8_t ACC_COLD_MILK_CLEANING = 0x07;

// Machine capacities.
static constexpr uint8_t BEAN_SLOTS = 7;  // BeanAdapt profiles 0 (Standard) .. 6
static constexpr uint8_t USER_SLOTS = 4;  // TFT user profiles 1 .. 4
static constexpr size_t FAV_MAX = 11;     // favourite drinks per profile

inline uint16_t be16(const uint8_t *p) { return (uint16_t) ((p[0] << 8) | p[1]); }
inline uint32_t be32(const uint8_t *p) {
  return ((uint32_t) p[0] << 24) | ((uint32_t) p[1] << 16) | ((uint32_t) p[2] << 8) | p[3];
}

// CRC16/AUG-CCITT over everything but the two trailing CRC bytes.
uint16_t crc16(const uint8_t *data, size_t len);
std::vector<uint8_t> build_frame(uint16_t prop, const std::vector<uint8_t> &data);

// Pre-built 83 f0 brew frames, one per drink. Keep in sync with DRINKS in button.py.
struct BrewCmd {
  const char *name;
  uint8_t id;
  const char *hex;
};
const BrewCmd *find_brew(uint8_t id);
// The brew frame, or with cancel=true the matching cancel frame.
std::vector<uint8_t> brew_frame(const BrewCmd &cmd, bool cancel = false);
// Accessory a drink needs on the port, ACC_ANY if it works with any.
uint8_t required_accessory(uint8_t id);

// Monitor packet (75 0f).
struct MonitorPacket {
  uint8_t accessory{0}, latte_mode{0}, op_type{0}, sub_state{0}, progress{0};
  bool grounds_alert{false}, tank_missing{false}, water_warning{false};
  bool water_above_mark{false}, water_empty{false}, grounds_full{false};
  bool milk_clean_required{false}, water_below_mark{false};

  // Cold / auto-off standby: the machine must heat up (~12 s) before it can brew.
  bool is_cold_standby() const { return op_type == 0x00 && sub_state == 0x02 && progress == 100; }
  // Heated and at the drink menu; indistinguishable from "ready to brew".
  bool is_warm_idle() const { return op_type == 0x07 && sub_state == 0x00 && progress == 0; }
  bool is_ready_to_brew() const { return is_warm_idle() && !tank_missing && !water_empty; }
  bool is_brewing() const { return op_type == 0x07 && progress > 0; }
  bool is_milk_brewing() const { return op_type == 0x0a; }
  bool is_water_disp() const { return op_type == 0x0b; }
  bool is_heating() const { return op_type == 0x01; }
  bool is_rinsing() const { return op_type == 0x09; }
  bool is_cleaning() const { return accessory == ACC_HOT_MILK_CLEANING || accessory == ACC_COLD_MILK_CLEANING; }
  bool is_dispensing() const { return is_brewing() || is_milk_brewing() || is_water_disp(); }
};
MonitorPacket parse_monitor(const uint8_t *frame, size_t len);
const char *state_name(const MonitorPacket &p);
const char *accessory_name(uint8_t accessory);

// Profile names are stored as zero-padded UTF-16BE (BMP only).
std::string utf16be_decode(const uint8_t *p, size_t bytes);
void utf16be_encode(std::vector<uint8_t> &out, const std::string &s, size_t bytes);

// BeanAdapt wizard: roast/grinder/taste feedback -> B0 (roast), B1 (temp), B2 (grind) and the
// recommended grinder dial.
struct BeanAdaptResult {
  uint8_t b0, b1, b2;
  int dial;
};
BeanAdaptResult beanadapt_calc(const std::string &roast, int grinder, const std::string &feedback);

// Value length of a tag in an a6 f0 recipe body, -1 for an unknown tag.
int recipe_tag_len(uint8_t tag);
static constexpr uint8_t RECIPE_TAG_VOLUME = 0x01;     // 2 bytes, ml
static constexpr uint8_t RECIPE_TAG_INTENSITY = 0x02;  // 1 byte, 1-5

}  // namespace esphome::ecam452
