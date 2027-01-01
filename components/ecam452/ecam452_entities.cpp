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

#include "ecam452_entities.h"

namespace esphome::ecam452 {

// The hub publishes the change.
void ECAM452Select::control(size_t index) {
  switch (this->type_) {
    case SelectType::TEMPERATURE:
      this->parent_->set_temperature(index);
      break;
    case SelectType::AUTO_OFF:
      this->parent_->set_auto_off(index);
      break;
    case SelectType::WATER_HARDNESS:
      this->parent_->set_water_hardness(index);
      break;
    case SelectType::PROFILE:
      this->parent_->set_profile(index);
      break;
    case SelectType::BEANADAPT:
      this->parent_->set_beans(index);
      break;
    case SelectType::BEAN_TEMPERATURE:
      this->parent_->set_beans_temperature(index);
      break;
    case SelectType::BEAN_STRENGTH:
      this->parent_->set_beans_strength(index);
      break;
    case SelectType::BEAN_ROAST:
      this->parent_->set_beans_roast(index);
      break;
    case SelectType::LANGUAGE:
      this->parent_->set_language(index);
      break;
    case SelectType::DARK_AFTER:
      this->parent_->set_dark_after(index);
      break;
    case SelectType::STANDBY_BRIGHTNESS:
      this->parent_->set_standby_brightness(index);
      break;
    case SelectType::RECIPE_DRINK:
      this->parent_->show_recipe_drink(index + 1);
      break;
    case SelectType::RECIPE_SIZE:
      this->parent_->show_recipe_size(index);
      break;
    case SelectType::RECIPE_INTENSITY:
      this->parent_->set_recipe_strength(index);
      break;
    case SelectType::RECIPE_TEA:
      this->parent_->set_recipe_tea(index);
      break;
  }
}

void ECAM452Switch::write_state(bool state) {
  switch (this->type_) {
    case SwitchType::ENERGY_SAVING:
      this->parent_->set_energy_saving(state);
      break;
    case SwitchType::BEEP:
      this->parent_->set_beep(state);
      break;
    case SwitchType::SOFT_TONES:
      this->parent_->set_soft_tones(state);
      break;
    case SwitchType::POWER:
      if (state) {
        this->parent_->power_on();
      } else {
        this->parent_->power_off();
      }
      break;
    case SwitchType::FAVORITE:
      this->parent_->set_favorite(state);
      break;
  }
}

void ECAM452Button::press_action() {
  switch (this->action_) {
    case ButtonAction::BREW:
      this->parent_->brew(this->drink_, this->size_);
      break;
    case ButtonAction::POWER:
      this->parent_->power_toggle();
      break;
    case ButtonAction::CANCEL:
      this->parent_->cancel();
      break;
    case ButtonAction::CONFIRM:
      this->parent_->confirm();
      break;
    case ButtonAction::MORE:
      this->parent_->more();
      break;
    case ButtonAction::RINSE:
      this->parent_->run(Function::RINSE);
      break;
    case ButtonAction::CLEAN_MILK:
      this->parent_->run(Function::CLEAN_MILK);
      break;
    case ButtonAction::DESCALE:
      this->parent_->run(Function::DESCALE);
      break;
    case ButtonAction::CHANGE_FILTER:
      this->parent_->run(Function::CHANGE_FILTER);
      break;
    case ButtonAction::EMPTY:
      this->parent_->run(Function::EMPTY);
      break;
    case ButtonAction::REMOVE_BREW_UNIT:
      this->parent_->run(Function::REMOVE_BREW_UNIT);
      break;
    case ButtonAction::END_QUICK_DISPLAY:
      this->parent_->end_quick_display();
      break;
    case ButtonAction::REMOVE_FILTER:
      this->parent_->remove_filter();
      break;
    case ButtonAction::RECIPE_BREW:
      this->parent_->brew_shown_recipe();
      break;
    case ButtonAction::RECIPE_WRITE:
      this->parent_->keep_recipe();
      break;
    case ButtonAction::RECIPE_RESET:
      this->parent_->reset_recipe();
      break;
    case ButtonAction::BEANADAPT_DELETE:
      this->parent_->delete_beans();
      break;
    case ButtonAction::BEANS_REFILLED:
      this->parent_->beans_refilled();
      break;
  }
}

void ECAM452Number::control(float value) {
  switch (this->type_) {
    case NumberType::RECIPE_COFFEE:
      this->parent_->set_recipe_coffee(value);
      break;
    case NumberType::RECIPE_MILK:
      this->parent_->set_recipe_milk(value);
      break;
    case NumberType::RECIPE_WATER:
      this->parent_->set_recipe_water(value);
      break;
    case NumberType::BEAN_GRIND:
      this->parent_->set_beans_dial(static_cast<uint8_t>(value));
      break;
    case NumberType::BRIGHTNESS:
      this->parent_->set_brightness(static_cast<uint8_t>(value));
      break;
  }
}

void ECAM452Text::control(const std::string &value) {
  switch (this->type_) {
    case TextType::PROFILE_NAME:
      this->parent_->set_profile_name(value);
      break;
    case TextType::BEANADAPT_RENAME:
      if (!value.empty())
        this->parent_->set_beans_name(value);
      break;
    case TextType::BEANADAPT_CREATE:
      if (!value.empty())
        this->parent_->create_beans(value);
      break;
  }
}

}  // namespace esphome::ecam452
