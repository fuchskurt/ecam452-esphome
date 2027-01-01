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

// Drinks and their recipes for the power board, see PROTOCOL.md. This file has no dependency on ESPHome, so that it can
// be tested on a PC.

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace esphome::ecam452 {

// Accessory on the dispensing port.
static constexpr uint8_t ACC_ANY = 0x00;
static constexpr uint8_t ACC_WATER_SPOUT = 0x01;
static constexpr uint8_t ACC_HOT_MILK = 0x02;
static constexpr uint8_t ACC_HOT_MILK_CLEANING = 0x04;
static constexpr uint8_t ACC_COLD_MILK = 0x06;
static constexpr uint8_t ACC_COLD_MILK_CLEANING = 0x07;

// Actions of a command.
static constexpr uint8_t ACTION_STOP = 5;
// Start only with enough water, and with room for the grounds.
static constexpr uint8_t ACTION_START_CHECKED = 8;

// Traits of a drink.
static constexpr uint8_t COFFEE_FIRST = 1 << 0;  // before the milk
static constexpr uint8_t DOUBLE = 1 << 1;        // counts as two
static constexpr uint8_t LARGE = 1 << 2;         // the largest dose
static constexpr uint8_t TO_GO = 1 << 3;
static constexpr uint8_t COLD = 1 << 4;  // needs cold milk
static constexpr uint8_t COLD_BREW = 1 << 5;
static constexpr uint8_t POT = 1 << 6;  // several brewings

struct Drink {
  const char *name;
  uint8_t id;         // that of DRINKS in button.py
  uint8_t code;       // function code of the power board
  uint16_t coffee;    // ml of each brewing
  uint16_t water;     // ml
  uint16_t milk;      // 0.1 s
  uint8_t intensity;  // 1 to 5, 0 without coffee
  uint8_t traits;

  // What has to be on the port, ACC_ANY if it does not matter. The water of a coffee comes through the brew unit.
  constexpr uint8_t accessory() const {
    if (this->milk > 0)
      return (this->traits & (COLD | COLD_BREW)) != 0 ? ACC_COLD_MILK : ACC_HOT_MILK;
    return this->coffee == 0 ? ACC_WATER_SPOUT : ACC_ANY;
  }
  // Dose of each brewing in 0.1 g, 0 without coffee.
  constexpr uint8_t dose() const {
    // A single coffee has at most 11.4 g, and all others 14 g.
    constexpr std::array<uint8_t, 6> DOSES{0, 75, 85, 95, 105, 114};
    if ((this->traits & LARGE) != 0)
      return 140;
    return this->intensity < DOSES.size() ? DOSES[this->intensity] : 0;
  }
};

inline constexpr uint8_t CODE_TEA = 0x2b;
// Cups of a pot.
inline constexpr uint8_t POT_CUPS = 4;
// Temperatures of a cold brew.
inline constexpr uint8_t COLD_BREW_PROFILE = 3;
// Temperature of the tea, 86 degrees C.
inline constexpr uint8_t TEA_PROFILE = 1;

// Keep the numbers in sync with DRINKS in button.py.
inline constexpr Drink DRINKS[] = {
    // Coffee
    {"espresso", 0x01, 0x03, 40, 0, 0, 4, 0},
    {"coffee", 0x02, 0x05, 180, 0, 0, 3, 0},
    {"long_coffee", 0x03, 0x06, 160, 0, 0, 3, 0},
    {"2x_espresso", 0x04, 0x0a, 80, 0, 0, 4, DOUBLE | LARGE},
    {"doppio_pl", 0x05, 0x07, 120, 0, 0, 4, LARGE},
    {"espresso_bs", 0xc8, 0x03, 40, 0, 0, 4, 0},
    {"americano", 0x06, 0x29, 40, 110, 0, 3, 0},
    {"coffee_pot", 0x17, 0x2c, 125, 0, 0, 3, POT},
    {"brew_over_ice", 0x1b, 0x2e, 100, 0, 0, 3, 0},
    // Water
    {"hot_water", 0x10, 0x25, 0, 150, 0, 0, 0},
    {"tea", 0x16, CODE_TEA, 0, 150, 0, 0, 0},
    // Hot milk
    {"cappuccino", 0x07, 0x0e, 65, 0, 207, 3, 0},
    {"latte_macch", 0x08, 0x0f, 60, 0, 318, 3, 0},
    {"caffelatte", 0x09, 0x10, 60, 0, 435, 3, 0},
    {"flat_white", 0x0a, 0x11, 60, 0, 280, 3, COFFEE_FIRST},
    {"espr_macch", 0x0b, 0x12, 30, 0, 59, 3, 0},
    {"hot_milk", 0x0c, 0x13, 0, 0, 442, 0, 0},
    {"capp_doppio_pl", 0x0d, 0x14, 100, 0, 184, 4, LARGE},
    {"capp_reverse", 0x0f, 0x15, 65, 0, 207, 3, COFFEE_FIRST},
    {"cortado", 0x18, 0x16, 40, 0, 70, 3, COFFEE_FIRST},
    // Iced
    {"i_americano", 0x32, 0x19, 40, 90, 0, 3, COLD},
    {"i_cappuccino", 0x33, 0x1a, 65, 0, 94, 3, COLD},
    {"i_latte_macch", 0x34, 0x1b, 65, 0, 143, 3, COLD},
    {"i_capp_mix", 0x35, 0x1c, 65, 0, 97, 3, COLD | COFFEE_FIRST},
    {"i_flatwhite", 0x36, 0x1d, 60, 0, 104, 3, COLD | COFFEE_FIRST},
    {"i_coldmilk", 0x37, 0x1e, 0, 0, 187, 0, COLD},
    {"i_caffelatte", 0x38, 0x1f, 65, 0, 171, 3, COLD | COFFEE_FIRST},
    {"ice_espr", 0x39, 0x20, 60, 0, 0, 3, COLD},
    // To go, with hot milk
    {"m_americano", 0x50, 0x29, 95, 260, 0, 3, TO_GO},
    {"m_cappuccino", 0x51, 0x0e, 90, 0, 309, 3, TO_GO},
    {"m_latte_macch", 0x52, 0x0f, 68, 0, 342, 3, TO_GO},
    {"m_caffelatte", 0x53, 0x10, 68, 0, 468, 3, TO_GO},
    {"m_capp_mix", 0x54, 0x15, 90, 0, 277, 3, TO_GO | COFFEE_FIRST},
    {"m_flat_white", 0x55, 0x11, 90, 0, 390, 3, TO_GO | COFFEE_FIRST},
    {"m_hot_milk", 0x56, 0x13, 0, 0, 447, 0, TO_GO},
    // To go, iced
    {"mi_over_ice", 0x64, 0x2e, 200, 0, 0, 3, TO_GO | COLD},
    {"mi_americano", 0x65, 0x19, 55, 150, 0, 3, TO_GO | COLD},
    {"mi_capp", 0x66, 0x1a, 65, 0, 97, 3, TO_GO | COLD},
    {"mi_latte_macch", 0x67, 0x1b, 49, 0, 103, 3, TO_GO | COLD},
    {"mi_cafflatt", 0x68, 0x1f, 49, 0, 121, 3, TO_GO | COLD | COFFEE_FIRST},
    {"mi_capp_mix", 0x69, 0x1c, 65, 0, 96, 3, TO_GO | COLD | COFFEE_FIRST},
    {"mi_flat_white", 0x6a, 0x1d, 60, 0, 100, 3, TO_GO | COLD | COFFEE_FIRST},
    {"mi_cold_milk", 0x6b, 0x1e, 0, 0, 151, 0, TO_GO | COLD},
    // Cold brew
    {"cb_coffee", 0x78, 0x32, 120, 0, 0, 4, COLD_BREW},
    {"cb_coffee_ess", 0x79, 0x34, 60, 0, 0, 4, COLD_BREW},
    {"cb_coffee_pot", 0x7a, 0x33, 120, 0, 0, 4, COLD_BREW | POT},
    {"cb_latte", 0x7b, 0x35, 60, 0, 159, 4, COLD_BREW},
    {"cb_cappuccino", 0x7c, 0x36, 60, 0, 88, 4, COLD_BREW | COFFEE_FIRST},
    {"cb_mug", 0x8c, 0x32, 180, 0, 0, 4, COLD_BREW | TO_GO},
    {"cb_latte_mug", 0x8d, 0x35, 40, 0, 106, 4, COLD_BREW | TO_GO},
    {"cb_capp_mug", 0x8e, 0x36, 60, 0, 96, 4, COLD_BREW | TO_GO | COFFEE_FIRST},
};

inline const Drink *find_drink(uint8_t id) {
  for (const Drink &drink : DRINKS) {
    if (drink.id == id)
      return &drink;
  }
  return nullptr;
}

// Content of the request that starts a drink: function code, action, and the recipe as pairs of number and value.
// Amounts of water and milk have two bytes, the high one first. Each number may come only once.
inline std::vector<uint8_t> start_content(const Drink &drink) {
  std::vector<uint8_t> out{drink.code, ACTION_START_CHECKED};
  const auto add = [&out](uint8_t number, uint8_t value) { out.insert(out.end(), {number, value}); };
  const auto add_amount = [&out](uint8_t number, uint16_t value) {
    out.insert(out.end(), {number, static_cast<uint8_t>(value >> 8), static_cast<uint8_t>(value)});
  };
  if (drink.coffee > 0) {
    add_amount(1, drink.coffee);
    add(2, drink.intensity);
    add(30, (drink.traits & POT) != 0 ? POT_CUPS : 1);
    add(34, drink.dose());
    // The machine rinses a cold brew unit before a small coffee, and a hot one before a cold brew.
    add(39, 1);
  }
  if ((drink.traits & DOUBLE) != 0)
    add(8, 1);
  if (drink.milk > 0)
    add_amount(9, drink.milk);
  if ((drink.traits & COFFEE_FIRST) != 0)
    add(12, 1);
  if (drink.code == CODE_TEA)
    add(13, TEA_PROFILE);
  if (drink.water > 0)
    add_amount(15, drink.water);
  // The cups count for user profile 1.
  add(29, 1);
  if ((drink.traits & COLD_BREW) != 0)
    add(31, COLD_BREW_PROFILE);
  if ((drink.traits & TO_GO) != 0)
    add(32, 1);
  return out;
}

// Content of the request that ends the running drink with this function code.
inline std::vector<uint8_t> stop_content(uint8_t code) { return {code, ACTION_STOP}; }

}  // namespace esphome::ecam452
