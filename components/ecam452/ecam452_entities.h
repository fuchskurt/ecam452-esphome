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

#include "ecam452.h"
#include "home_tiles.h"
#include "esphome/core/component.h"
#include "esphome/core/helpers.h"
#include "esphome/components/button/button.h"
#include "esphome/components/number/number.h"
#include "esphome/components/select/select.h"
#include "esphome/components/switch/switch.h"
#include "esphome/components/text/text.h"

namespace esphome::ecam452 {

enum class SelectType : uint8_t {
  TEMPERATURE,
  AUTO_OFF,
  WATER_HARDNESS,
  PROFILE,
  BEANADAPT,
  BEAN_TEMPERATURE,
  BEAN_STRENGTH,
  BEAN_ROAST,
  LANGUAGE,
  DARK_AFTER,
  STANDBY_BRIGHTNESS,
  RECIPE_DRINK,
  RECIPE_SIZE,
  RECIPE_INTENSITY,
  RECIPE_TEA,
};

class ECAM452Select : public select::Select, public Parented<ECAM452> {
 public:
  void set_type(SelectType type) { this->type_ = type; }

 protected:
  void control(size_t index) override;
  SelectType type_{SelectType::TEMPERATURE};
};

enum class SwitchType : uint8_t { ENERGY_SAVING, BEEP, SOFT_TONES, POWER, FAVORITE };

class ECAM452Switch : public switch_::Switch, public Parented<ECAM452> {
 public:
  void set_type(SwitchType type) { this->type_ = type; }

 protected:
  void write_state(bool state) override;
  SwitchType type_{SwitchType::ENERGY_SAVING};
};

enum class ButtonAction : uint8_t {
  BREW,
  POWER,
  CANCEL,
  CONFIRM,
  MORE,
  RINSE,
  CLEAN_MILK,
  DESCALE,
  CHANGE_FILTER,
  EMPTY,
  REMOVE_BREW_UNIT,
  REMOVE_FILTER,
  RECIPE_BREW,
  RECIPE_WRITE,
  RECIPE_RESET,
  BEANADAPT_DELETE,
  BEANS_REFILLED,
  END_QUICK_DISPLAY,
};

class ECAM452Button : public button::Button, public Parented<ECAM452> {
 public:
  void set_action(ButtonAction action) { this->action_ = action; }
  void set_drink(uint8_t drink, uint8_t size) {
    this->action_ = ButtonAction::BREW;
    this->drink_ = drink;
    this->size_ = size;
  }

 protected:
  void press_action() override;
  ButtonAction action_{ButtonAction::BREW};
  uint8_t drink_{1};
  uint8_t size_{SIZE_MEDIUM};
};

enum class NumberType : uint8_t { RECIPE_COFFEE, RECIPE_MILK, RECIPE_WATER, BEAN_GRIND, BRIGHTNESS };

class ECAM452Number : public number::Number, public Parented<ECAM452> {
 public:
  void set_type(NumberType type) { this->type_ = type; }

 protected:
  void control(float value) override;
  NumberType type_{NumberType::RECIPE_COFFEE};
};

enum class TextType : uint8_t { PROFILE_NAME, BEANADAPT_RENAME, BEANADAPT_CREATE };

class ECAM452Text : public text::Text, public Component, public Parented<ECAM452> {
 public:
  void set_type(TextType type) { this->type_ = type; }
  // The machine tells the names. Nobody tells the one of new beans.
  void setup() override {
    if (this->type_ == TextType::BEANADAPT_CREATE)
      this->publish_state("");
  }

 protected:
  void control(const std::string &value) override;
  TextType type_{TextType::PROFILE_NAME};
};

#ifdef USE_ECAM452_TILES
// Entity of a tile. HomeTiles keeps it.
class TileText : public text::Text, public Parented<HomeTiles> {
 public:
  void set_place(uint8_t place) { this->place_ = place; }

 protected:
  void control(const std::string &value) override { this->parent_->choose(this->place_, value); }
  uint8_t place_{0};
};
#endif

}  // namespace esphome::ecam452
