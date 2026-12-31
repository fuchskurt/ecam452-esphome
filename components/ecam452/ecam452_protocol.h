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
// See PROTOCOL.md for the packets and their meaning.

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace esphome::ecam452 {

// Requests to the power board. Their answers have the same tag and the bit ANSWER.
enum class Kind : uint8_t {
  HELLO = 0x01,
  RESTART = 0x02,
  POWER = 0x03,
  READ = 0x04,
  WRITE = 0x05,
  BEANS = 0x06,
  DISPLAY = 0x07,  // for the TFT
};
static constexpr uint8_t ANSWER = 0x80;
// Messages that the power board sends by itself.
static constexpr uint8_t KIND_STATE = 0x40;
static constexpr uint8_t KIND_NOTICE = 0x41;
// Version of these messages.
static constexpr uint8_t PROTOCOL_VERSION = 1;

enum class Outcome : uint8_t { DONE = 0, REFUSED = 1, BUSY = 2, SILENT = 3 };

// Operations of the TFT, behind Kind::DISPLAY.
static constexpr uint8_t OP_RECIPE = 0x83;  // brew / cancel / write recipe
static constexpr uint8_t OP_READ = 0x95;
static constexpr uint8_t OP_USER_LIST = 0xa4;
static constexpr uint8_t OP_USER_WRITE = 0xa5;
static constexpr uint8_t OP_RECIPE_READ = 0xa6;
static constexpr uint8_t OP_USER_ACTIVE = 0xa9;
static constexpr uint8_t OP_FAVORITES = 0xac;
static constexpr uint8_t OP_FAVORITES_WRITE = 0xad;
static constexpr uint8_t OP_BEAN_ACTIVE = 0xb9;
static constexpr uint8_t OP_BEAN_READ = 0xba;
static constexpr uint8_t OP_BEAN_WRITE = 0xbb;
static constexpr uint8_t OP_KEEPALIVE = 0xed;

// External numbers of the settings.
static constexpr uint16_t ADDR_WATER_HARDNESS = 0x0032;
static constexpr uint16_t ADDR_TEMPERATURE = 0x003d;
static constexpr uint16_t ADDR_AUTO_OFF = 0x003e;
static constexpr uint16_t ADDR_USER_CONF = 0x003f;
static constexpr uint16_t ADDR_PIN = 0x00d2;
static constexpr uint16_t ADDR_ACTIVE_USER = 0x03ee;  // 0-based, read from the TFT

// user_conf bits.
static constexpr uint32_t USER_CONF_BEEP = 0x04;
static constexpr uint32_t USER_CONF_ENERGY_SAVING = 0x10;

// External numbers of the counters.
static constexpr uint16_t TEL_GROUNDS_PERCENT = 0x0028;
static constexpr uint16_t TEL_DESCALE = 0x002a;
static constexpr uint16_t TEL_SCALE = 0x0064;
static constexpr uint16_t TEL_DESCALE_WATER = 0x0069;
static constexpr uint16_t TEL_FILTER = 0x006c;
static constexpr uint16_t TEL_MILK_CLEANINGS = 0x0073;
static constexpr uint16_t TEL_DRINKS_OVERDUE = 0x0074;
static constexpr uint16_t TEL_SERIAL = 0x00cd;
static constexpr uint16_t TEL_COUNT_COFFEE = 0x0bb8;
static constexpr uint16_t TEL_COUNT_MILK = 0x0bc2;
static constexpr uint16_t TEL_COUNT_WATER = 0x0bca;
static constexpr uint16_t TEL_COUNT_TEA = 0x0bd1;
static constexpr uint16_t TEL_BEVERAGE_WATER = 0x59da;
static constexpr uint16_t TEL_USER_CUPS = 0xa802;
static constexpr uint16_t TEL_RINSES = 0x0072;
static constexpr uint16_t TEL_BREW_UNIT_CLEANINGS = 0x0075;
static constexpr uint16_t TEL_SINCE_CLEANING = 0x01ae;
static constexpr uint16_t TEL_TO_GO = 0x0be7;
static constexpr uint16_t TEL_ICED = 0xa7f8;
// Counters that only our firmware has.
static constexpr uint16_t TEL_METER = 0xfa00;

// Flow meter pulses: 17 for 8 ml with the pump at full power, 9 for 1 ml with steam. Both are
// the machine's own table.
static constexpr float ML_PER_PULSE = 8.0f / 17.0f;
static constexpr float ML_PER_STEAM_PULSE = 1.0f / 9.0f;
// The mean for all water, with which the machine shows its total.
static constexpr float ML_PER_PULSE_TOTAL = 0.4f;
// Counter at which the grounds container is full (0x0065).
static constexpr float GROUNDS_FULL = 562.0f;
// The machine calculates with this mass of ground coffee per edge of thickness.
static constexpr float GRAMS_PER_EDGE = 0.237f;
// The beans are low from here on.
static constexpr float BEANS_LOW_GRAMS = 50.0f;
// Sub-state in which the main water of a coffee flows.
static constexpr uint8_t PHASE_EXTRACTION = 11;
// Coffee in 0.1 g from which a puck shows that there are beans.
static constexpr uint32_t GROUND_MIN = 24;
// The ready machine keeps its heat with less than this power in percent.
static constexpr uint8_t HEATER_LEAST = 3;

// Accessory on the dispensing port.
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

inline uint16_t le16(const uint8_t *p) { return (uint16_t) (p[0] | (p[1] << 8)); }
inline uint32_t le32(const uint8_t *p) { return le16(p) | ((uint32_t) le16(p + 2) << 16); }

// Data of the brew requests for the TFT, one per drink. Keep in sync with DRINKS in button.py.
struct BrewCmd {
  const char *name;
  uint8_t id;
  const char *hex;
};
const BrewCmd *find_brew(uint8_t id);
// Second byte of a recipe that is a drink.
static constexpr uint8_t RECIPE_CANCEL = 2;
static constexpr uint8_t RECIPE_START = 3;
// Last byte of a recipe: the user profile and what to do with the recipe.
static constexpr uint8_t RECIPE_RESET = 0;
static constexpr uint8_t RECIPE_SAVE = 1;
static constexpr uint8_t RECIPE_PREPARE = 2;
inline uint8_t recipe_tail(uint8_t user_slot, uint8_t operation) { return (uint8_t) (user_slot << 2 | operation); }
// The brew request for a user profile, or with cancel=true the matching cancel request.
std::vector<uint8_t> brew_data(const BrewCmd &cmd, uint8_t user_slot, bool cancel = false);
// Accessory a drink needs on the port, ACC_ANY if it works with any.
uint8_t required_accessory(uint8_t id);

// Machine state.
static constexpr uint8_t STATE_STANDBY = 0x00;
static constexpr uint8_t STATE_TURNING_ON = 0x01;
static constexpr uint8_t STATE_TURNING_OFF = 0x02;
static constexpr uint8_t STATE_DESCALING = 0x04;
static constexpr uint8_t STATE_STEAM = 0x05;
static constexpr uint8_t STATE_BREW_UNIT_BLOCKED = 0x06;
static constexpr uint8_t STATE_COFFEE = 0x07;  // also the ready machine
static constexpr uint8_t STATE_RINSING = 0x08;
static constexpr uint8_t STATE_MILK = 0x0a;
static constexpr uint8_t STATE_WATER = 0x0b;
static constexpr uint8_t STATE_CLEANING_MILK = 0x0c;
static constexpr uint8_t STATE_FILLING = 0x0e;  // first filling, or a new filter
static constexpr uint8_t STATE_EMPTYING = 0x0f;
static constexpr uint8_t STATE_COLD_RINSE = 0x1c;
static constexpr uint8_t STATE_HOT_RINSE = 0x1d;
static constexpr uint8_t STATE_BREW_UNIT_MISSING = 0x1e;
static constexpr uint8_t STATE_BREW_UNIT_CARE = 0x1f;
static constexpr uint8_t STATE_RESET = 0x32;

// Alarm bits, the four alarm bytes with the first one lowest.
static constexpr uint32_t ALARM_WATER_EMPTY = 1u << 0;
static constexpr uint32_t ALARM_GROUNDS_FULL = 1u << 1;
static constexpr uint32_t ALARM_DESCALE = 1u << 2;
static constexpr uint32_t ALARM_FILTER = 1u << 3;
static constexpr uint32_t ALARM_TOO_FINE = 1u << 4;
static constexpr uint32_t ALARM_BEANS_EMPTY = 1u << 5;
static constexpr uint32_t ALARM_SERVICE = 1u << 6;
static constexpr uint32_t ALARM_BOILER = 1u << 7;
static constexpr uint32_t ALARM_TOO_MUCH_COFFEE = 1u << 8;
static constexpr uint32_t ALARM_BREW_UNIT = 1u << 9;
static constexpr uint32_t ALARM_WATER_CIRCUIT = 1u << 12;
static constexpr uint32_t ALARM_TANK_MISSING = 1u << 13;
static constexpr uint32_t ALARM_MILK_CLEAN = 1u << 14;
static constexpr uint32_t ALARM_TANK_NOT_FULL = 1u << 16;  // the usual level, no alarm
static constexpr uint32_t ALARM_BREW_UNIT_MISSING = 1u << 19;
static constexpr uint32_t ALARM_NO_COFFEE = 1u << 20;  // a drink waits for beans or ground coffee
static constexpr uint32_t ALARM_MODULE = 1u << 26;  // the power board has not heard this ESP32 for 120 s
static constexpr uint32_t ALARM_EEPROM = 1u << 29;
// What needs a repair, not only the user.
static constexpr uint32_t ALARMS_FAULT = ALARM_SERVICE | ALARM_BOILER | ALARM_BREW_UNIT | ALARM_WATER_CIRCUIT |
                                         ALARM_BREW_UNIT_MISSING | ALARM_EEPROM;
// The alarms in words, "OK" for none.
std::string alarm_text(uint32_t alarms, bool container_missing);

// State of the machine, which the power board sends with every change and once per second.
struct MachineState {
  uint8_t accessory{0}, op_type{0}, sub_state{0}, progress{0};
  uint32_t alarms{0};
  bool container_missing{false}, tank_missing{false}, water_above_mark{false};
  uint8_t fault{0};  // code, 0 = none; the last one while there is none
  // Loads that are on.
  bool motor_up{false}, motor_home{false}, heater{false}, pump{false}, grinder{false}, valve_boiler{false},
      valve_outlet{false};
  bool is_supplied{false};       // the TFT has power
  uint32_t digest{0};            // differs after a change of a parameter
  uint8_t heater_level{0};       // percent of the full power
  uint8_t frequency{0};          // Hz, 0 = no mains
  float flow{0};                 // ml/s while the boiler heats the water
  uint8_t puck{0}, puck_wanted{0};  // thickness in encoder edges
  float boiler{0}, target{0};    // degrees C, target 0 = none
  uint16_t voltage{0};           // V
  uint16_t position{0};          // brew unit, encoder edges above home
  uint16_t volume{0};            // ml of the current or last pump job
  uint16_t water_left{0};        // ml above the low mark of the tank
  uint16_t until_off{0};         // s, 0 in standby
  uint8_t question{0};           // what the program waits for, 0 = nothing

  bool has(uint32_t alarm) const { return (this->alarms & alarm) != 0; }
  bool water_empty() const { return this->has(ALARM_WATER_EMPTY); }
  bool grounds_full() const { return this->has(ALARM_GROUNDS_FULL); }
  bool milk_clean_required() const { return this->has(ALARM_MILK_CLEAN); }
  // Every kind of standby: just turned off, dozing, or with the tank taken out.
  bool is_standby() const { return this->op_type == STATE_STANDBY; }
  bool is_on() const { return !this->is_standby() && this->op_type != STATE_TURNING_OFF; }
  // Heated and at the drink menu.
  bool is_idle() const { return this->op_type == STATE_COFFEE && this->sub_state == 0 && this->progress == 0; }
  bool is_ready_to_brew() const { return this->is_idle() && !this->tank_missing && !this->water_empty(); }
  bool is_brewing() const { return this->op_type == STATE_COFFEE && !this->is_idle(); }
  bool is_dispensing() const {
    return this->is_brewing() || this->op_type == STATE_MILK || this->op_type == STATE_WATER ||
           this->op_type == STATE_STEAM || this->op_type == STATE_COLD_RINSE || this->op_type == STATE_HOT_RINSE;
  }
  // Power of the heater in W, from the voltage and the resistance the machine calculates with.
  float heater_power() const { return this->heater_level * 0.01f * this->voltage * this->voltage / 37.786f; }
};
// False for a content that is too short.
bool parse_state(const std::vector<uint8_t> &content, MachineState &out);
const char *state_name(const MachineState &p);
// The part of a drink that is made, "None" without a drink.
const char *phase_name(const MachineState &p);
// What the user has to do, "Nothing" while no program waits.
const char *question_text(uint8_t question);
const char *accessory_name(uint8_t accessory);
std::string fault_text(uint8_t code);
std::string reset_text(uint8_t cause);

// Profile names are stored as zero-padded UTF-16BE (BMP only).
std::string utf16be_decode(const uint8_t *p, size_t bytes);
void utf16be_encode(std::vector<uint8_t> &out, const std::string &s, size_t bytes);

// BeanAdapt wizard: roast/grinder/taste feedback -> B0 (grind in half steps), B1 (temperature), B2 (aroma) and the
// recommended grinder dial.
struct BeanAdaptResult {
  uint8_t b0, b1, b2;
  int dial;
};
BeanAdaptResult beanadapt_calc(const std::string &roast, int grinder, const std::string &feedback);

// Value length of a tag in a stored recipe, -1 for an unknown tag.
int recipe_tag_len(uint8_t tag);
static constexpr uint8_t RECIPE_TAG_VOLUME = 0x01;     // 2 bytes, coffee in ml
static constexpr uint8_t RECIPE_TAG_INTENSITY = 0x02;  // 1 byte, 1-5
static constexpr uint8_t RECIPE_TAG_WATER = 0x0f;      // 2 bytes, ml
static constexpr uint8_t RECIPE_TAG_RINSE = 0x27;

}  // namespace esphome::ecam452
