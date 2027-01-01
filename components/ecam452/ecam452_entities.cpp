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

#include <cstdlib>

namespace esphome::ecam452 {

void ECAM452Select::setup() {
  if (this->initial_ != nullptr)
    this->publish_state(this->initial_);
}

// Optimistic: a later read from the machine corrects a rejected write.
void ECAM452Select::control(size_t index) {
  if (this->type_ != SelectType::PROFILE && this->type_ != SelectType::BEANADAPT)
    this->publish_state(index);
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
      this->parent_->select_user_position(index);
      break;
    case SelectType::BEANADAPT:
      this->parent_->select_bean_position(index);
      break;
    case SelectType::RECIPE_DRINK:
      this->parent_->refresh_selected_recipe();
      break;
    case SelectType::RECIPE_INTENSITY:
    case SelectType::BEAN_ROAST:
    case SelectType::BEAN_TASTE:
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
    case SwitchType::POWER:
      // The state follows the machine.
      if (state) {
        this->parent_->power_on();
      } else {
        this->parent_->power_off();
      }
      return;
  }
  this->publish_state(state);
}

void ECAM452Button::press_action() {
  switch (this->action_) {
    case ButtonAction::BREW:
      this->parent_->brew(this->drink_);
      break;
    case ButtonAction::POWER:
      this->parent_->power_toggle();
      break;
    case ButtonAction::CANCEL:
      this->parent_->cancel();
      break;
    case ButtonAction::RECIPE_WRITE:
      this->parent_->write_recipe_from_inputs();
      break;
    case ButtonAction::RECIPE_RESET:
      this->parent_->reset_selected_recipe();
      break;
    case ButtonAction::BEANADAPT_DELETE:
      this->parent_->delete_selected_beanadapt();
      break;
    case ButtonAction::BEANS_REFILLED:
      this->parent_->beans_refilled();
      break;
  }
}

void ECAM452Text::control(const std::string &value) {
  this->publish_state(value);
  if (value.empty())
    return;
  switch (this->type_) {
    case TextType::PIN:
      this->parent_->set_pin(strtoul(value.c_str(), nullptr, 10));
      break;
    case TextType::BEANADAPT_RENAME:
      this->parent_->rename_selected_beanadapt(value);
      break;
    case TextType::BEANADAPT_CREATE:
      this->parent_->create_beanadapt_from_inputs(value);
      break;
    case TextType::USER_CREATE:
      this->parent_->create_user_profile(value);
      break;
  }
}

}  // namespace esphome::ecam452
