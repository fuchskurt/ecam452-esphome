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

#pragma once

// Messages of the power board and their meaning, see PROTOCOL.md. This file has no dependency on ESPHome, so that it
// can be tested on a PC.

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace esphome::ecam452 {

// Requests to the power board. Their answers have the same tag and the bit ANSWER.
enum class Kind : uint8_t {
  HELLO = 0x01,
  RESTART = 0x02,
  RUN = 0x03,
  ACT = 0x04,
  SET = 0x05,
  BEANS = 0x06,
  DISPLAY = 0x07,  // for the display board
  BREW = 0x08,
  RECIPE = 0x09,
  KEEP = 0x0A,
};
static constexpr uint8_t ANSWER = 0x80;
// Messages that the power board sends by itself.
static constexpr uint8_t KIND_STATE = 0x40;
static constexpr uint8_t KIND_VALUES = 0x42;
// Version of these messages. Another one only has HELLO, RESTART and DISPLAY in common.
static constexpr uint8_t PROTOCOL_VERSION = 1;

enum class Outcome : uint8_t {
  DONE = 0,
  FORBIDDEN = 1,
  BUSY = 2,
  SILENT = 3,
  INVALID = 4,
  FULL = 5,
  NOT_READY = 6,
  ACCESSORY = 7,
  WATER = 8,
  GROUNDS = 9,
  FAULT = 10,
};
// Why a request was refused.
const char *outcome_text(uint8_t outcome);

enum class Act : uint8_t { CONFIRM = 1, MORE = 2, STOP = 3 };

// What the machine does. RUN takes those that a user can start.
enum class Function : uint8_t {
  START = 0x00,
  DRINK = 0x01,
  READY = 0x67,
  STANDBY = 0x69,
  SWITCH_ON = 0x6A,
  SWITCH_OFF = 0x6B,
  FILLING = 0x6C,
  RINSE = 0x6D,
  CLEAN_MILK = 0x6E,
  DESCALE = 0x6F,
  BLOCKED = 0x70,
  CHANGE_FILTER = 0x71,
  RESTORE = 0x72,
  MISSING = 0x73,
  EMPTY = 0x74,
  NO_WATER = 0x75,
  REMOVE_BREW_UNIT = 0x79,
};

// Numbers of the values.
static constexpr uint16_t VALUE_HARDNESS = 5;
static constexpr uint16_t VALUE_TEMPERATURE = 16;
static constexpr uint16_t VALUE_AUTO_OFF = 17;
static constexpr uint16_t VALUE_SWITCHES = 18;
static constexpr uint16_t VALUE_GROUNDS = 20;
static constexpr uint16_t VALUE_LIMESCALE = 22;
static constexpr uint16_t VALUE_RADIO = 27;
static constexpr uint16_t VALUE_FILTER = 30;
static constexpr uint16_t VALUE_FAULT = 60;
static constexpr uint16_t VALUE_SERIAL = 500;
static constexpr uint16_t VALUE_GROUND = 8001;
static constexpr uint16_t VALUE_CHOICES = 9000;  // active profile, active beans, brightness, display: a byte each
static constexpr uint16_t VALUE_RECIPES = 9001;
static constexpr uint16_t VALUE_PROFILES = 9048;
static constexpr uint16_t VALUE_BEANS = 9072;
static constexpr uint16_t SHARE = 6;  // values of a profile, and of beans
static constexpr uint8_t PROFILES = 4;
static constexpr uint8_t BEANS = 4;
// Bits of VALUE_SWITCHES, the last one for a water filter in the tank, and the one of VALUE_RADIO for remote control.
static constexpr uint32_t SWITCH_TONES = 0x04;
static constexpr uint32_t SWITCH_SAVING = 0x10;
static constexpr uint32_t SWITCH_FILTER = 0x80;
// Bits that a request sets.
static constexpr uint32_t SWITCHES = SWITCH_TONES | SWITCH_SAVING | SWITCH_FILTER;
static constexpr uint32_t RADIO_REMOTE = 0x02;
// Roast of beans, and the temperature of the coffee plus 1 that it begins with: light ones hot, dark ones cool.
static constexpr uint8_t ROASTS = 4;
static constexpr uint8_t ROAST_TEMPERATURES[ROASTS] = {0, 3, 2, 1};

// What the user wants of the display, byte 3 of VALUE_CHOICES.
struct DisplayBits {
  uint8_t place;
  uint8_t mask;

  uint8_t get(uint8_t byte) const { return byte >> this->place & this->mask; }
  uint8_t with(uint8_t byte, uint8_t value) const {
    return static_cast<uint8_t>((byte & ~(this->mask << this->place)) | (value & this->mask) << this->place);
  }
};
static constexpr DisplayBits DISPLAY_LANGUAGE{0, 1};  // 1 for English
static constexpr DisplayBits DISPLAY_SOFT{1, 1};      // tones
static constexpr DisplayBits DISPLAY_QUICK{2, 1};     // 60 pictures per second, which only the display sets
static constexpr DisplayBits DISPLAY_DARK{3, 3};      // time until it is dark
static constexpr DisplayBits DISPLAY_DIM{5, 7};       // brightness in the standby

// Flow meter pulses: 17 for 8 ml with the pump at full power, 9 for 1 ml with steam, and 0.4 ml as the mean of all.
static constexpr float ML_PER_PULSE = 8.0f / 17.0f;
static constexpr float ML_PER_STEAM_PULSE = 1.0f / 9.0f;
static constexpr float ML_PER_PULSE_TOTAL = 0.4f;
// Counter at which the grounds container is full.
static constexpr float GROUNDS_FULL = 562.0f;
// The machine calculates with this mass of ground coffee per edge of thickness.
static constexpr float GRAMS_PER_EDGE = 0.237f;
// The beans are low from here on.
static constexpr float BEANS_LOW_GRAMS = 50.0f;
// Coffee in 0.1 g from which a puck shows that there are beans.
static constexpr uint32_t GROUND_MIN = 24;
// The ready machine keeps its heat with less than this power in percent.
static constexpr uint8_t HEATER_LEAST = 3;

inline uint16_t le16(const uint8_t *p) { return (uint16_t) (p[0] | (p[1] << 8)); }
inline uint32_t le32(const uint8_t *p) { return le16(p) | ((uint32_t) le16(p + 2) << 16); }
inline uint8_t byte_of(uint32_t value, int place) { return (uint8_t) (value >> (8 * place)); }
inline uint32_t with_byte(uint32_t value, int place, uint8_t byte) {
  return (value & ~(0xFFu << (8 * place))) | ((uint32_t) byte << (8 * place));
}

// Number of the drinks, which have the numbers from 1 on.
static constexpr uint8_t DRINKS = 50;
static constexpr uint8_t DRINK_TEA = 18;
// Whether a drink has water beside its coffee and not milk.
bool has_water(uint8_t drink);

static constexpr uint8_t SIZE_MEDIUM = 1;

// Which recipe is meant.
struct Key {
  uint8_t drink{1};
  uint8_t profile{0};
  uint8_t size{SIZE_MEDIUM};

  std::vector<uint8_t> bytes() const { return {(uint8_t) (this->drink | this->profile << 6), this->size}; }
  // Whether `value` of a changed recipe belongs to it.
  bool is_in(uint32_t value) const {
    return value != 0 && byte_of(value, 0) == (this->drink | this->profile << 6) &&
           (byte_of(value, 1) & 0x03) == this->size;
  }
};

// Recipe of a drink for a profile and a size.
struct Recipe {
  Key key;
  uint8_t coffee{0};    // ml of each brewing
  uint8_t extra{0};     // milk in steps of 0.5 s, or water in steps of 5 ml
  uint8_t strength{0};  // 0 without beans, 1 to 5, and 6 for a double one
  uint8_t tea{0};       // temperature

  std::vector<uint8_t> bytes() const;
  // False for a content that is too short or has an unknown drink.
  static bool parse(const uint8_t *data, size_t length, Recipe &out);
};

// Names have at most 16 bytes of UTF-8 in four values.
static constexpr size_t NAME_LENGTH = 16;
// A text of at most `most` bytes of UTF-8. A longer one is cut behind a whole character, and control characters are
// left out.
std::string clean_text(const std::string &text, size_t most);
std::array<uint32_t, 4> name_values(const std::string &name);
std::string name_text(const std::array<uint32_t, 4> &values);
// The serial number has the first byte of each value highest.
std::string serial_text(const std::array<uint32_t, 5> &values);

// Accessory on the dispensing port.
static constexpr uint8_t ACC_WATER_SPOUT = 0x01;
static constexpr uint8_t ACC_HOT_MILK = 0x02;
static constexpr uint8_t ACC_HOT_MILK_CLEANING = 0x04;
static constexpr uint8_t ACC_COLD_MILK = 0x06;
static constexpr uint8_t ACC_COLD_MILK_CLEANING = 0x07;

// Alarm bits, the four alarm bytes with the first one lowest.
static constexpr uint32_t ALARM_WATER_EMPTY = 1u << 0;
static constexpr uint32_t ALARM_GROUNDS_FULL = 1u << 1;
static constexpr uint32_t ALARM_DESCALE = 1u << 2;
static constexpr uint32_t ALARM_FILTER = 1u << 3;
static constexpr uint32_t ALARM_TOO_FINE = 1u << 4;
static constexpr uint32_t ALARM_FEW_BEANS = 1u << 5;
static constexpr uint32_t ALARM_SERVICE = 1u << 6;
static constexpr uint32_t ALARM_BOILER = 1u << 7;
static constexpr uint32_t ALARM_TOO_MUCH_COFFEE = 1u << 8;
static constexpr uint32_t ALARM_BREW_UNIT = 1u << 9;
static constexpr uint32_t ALARM_WATER_CIRCUIT = 1u << 12;
static constexpr uint32_t ALARM_TANK_MISSING = 1u << 13;
static constexpr uint32_t ALARM_MILK_CLEAN = 1u << 14;
static constexpr uint32_t ALARM_BREW_UNIT_MISSING = 1u << 19;
static constexpr uint32_t ALARM_NO_COFFEE = 1u << 20;  // a drink waits for beans or ground coffee
static constexpr uint32_t ALARM_EEPROM = 1u << 29;
// What needs a repair, not only the user.
static constexpr uint32_t ALARMS_FAULT = ALARM_SERVICE | ALARM_BOILER | ALARM_BREW_UNIT | ALARM_WATER_CIRCUIT |
                                         ALARM_BREW_UNIT_MISSING | ALARM_EEPROM;
// The alarms in words, "OK" for none.
std::string alarm_text(uint32_t alarms, bool container_missing);

// Steps of a program.
static constexpr uint8_t STEP_BREW = 5;

// What answers at the display board.
enum class DisplayBoard : uint8_t { SILENT = 0, LOADER = 1, FIRMWARE = 2 };

// State of the machine, which the power board sends with every change and once per second.
struct MachineState {
  Function function{Function::START};
  uint8_t drink{0};  // 0 = none
  uint8_t step{0};
  uint8_t progress{0};
  uint8_t question{0};  // what the program waits for, 0 = nothing
  uint8_t accessory{0};
  bool tank_missing{false}, container_missing{false}, water_low{false}, water_above_mark{false};
  uint8_t fault{0};  // code, 0 = none
  uint32_t alarms{0};
  // Loads that are on.
  bool motor{false}, pump{false}, grinder{false}, valve_boiler{false}, valve_outlet{false};
  DisplayBoard display{DisplayBoard::SILENT};
  uint8_t heater_level{0};          // percent of the full power
  uint8_t frequency{0};             // Hz, 0 = no mains
  float flow{0};                    // ml/s while the boiler heats the water
  uint8_t puck{0}, puck_wanted{0};  // thickness in encoder edges
  float boiler{0}, target{0};       // degrees C, target 0 = none
  uint16_t voltage{0};              // V
  uint16_t position{0};             // brew unit, encoder edges above home
  uint16_t volume{0};               // ml of the current or last pump job
  uint16_t water_left{0};           // ml above the low mark of the tank
  uint16_t until_off{0};            // s, 0 in standby
  uint16_t coffee{0};               // ml of this drink
  float milk{0};                    // s of this drink
  uint16_t water{0};                // ml of this drink
  uint16_t damaged_display{0}, damaged_module{0};
  uint8_t refills{0};  // how often the hopper was filled up at the display, wrapping

  bool has(uint32_t alarm) const { return (this->alarms & alarm) != 0; }
  bool is_standby() const { return this->function == Function::STANDBY; }
  bool is_on() const { return !this->is_standby() && this->function != Function::SWITCH_OFF; }
  bool is_ready() const { return this->function == Function::READY; }
  bool is_brewing() const { return this->function == Function::DRINK; }
  // Power of the heater in W, from the voltage and the resistance the machine calculates with.
  float heater_power() const { return this->heater_level * 0.01f * this->voltage * this->voltage / 37.786f; }
};
// Wait of a drink for a machine that turns on.
struct Waking {
  static constexpr uint32_t TIMEOUT_MS = 120000;  // standby -> ready, with heating and rinse
  static constexpr uint32_t BEGIN_MS = 5000;      // until a machine in standby begins
  uint32_t since{0};
  bool has_begun{false};  // the machine has turned on since then

  // Why the machine will not get ready, nullptr while it still may. Nobody expects a drink that comes later.
  const char *follow(Function function, uint32_t now);
};

// False for a content that is too short.
bool parse_state(const std::vector<uint8_t> &content, MachineState &out);
const char *function_text(Function function);
// The step of the running program, "None" without one.
const char *step_text(uint8_t step);
// What the user has to do, "Nothing" while no program waits.
const char *question_text(const MachineState &state);
// Name of a program that a user can start.
const char *program_text(Function function);
// What has to be ready before a program, nullptr for one that begins without a question.
const char *preparation_text(Function function);
// Whether the hopper was filled up at the display between two states. A restart of the power board begins at 0 again.
inline bool is_refilled(const MachineState &before, const MachineState &after) {
  const uint8_t count = after.refills - before.refills;
  return count > 0 && count < 0x80;
}
const char *accessory_name(uint8_t accessory);
const char *display_text(DisplayBoard display);
std::string fault_text(uint8_t code);
std::string reset_text(uint8_t cause);

}  // namespace esphome::ecam452
