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

namespace esphome {
namespace ecam452 {

    void ECAM452Select::setup()
    {
        if (!initial_.empty())
            this->publish_state(initial_);
    }

    void ECAM452Select::control(const std::string& value)
    {
        // Optimistic: show the choice immediately; a machine readback corrects it
        // if the STM32 rejects or remaps the write.
        this->publish_state(value);
        auto idx = this->index_of(value);
        if (!idx.has_value())
            return;
        switch (type_) {
        case SelectType::TEMPERATURE:
            this->parent_->set_temperature((uint8_t)*idx);
            break;
        case SelectType::AUTO_OFF:
            this->parent_->set_auto_off((uint8_t)*idx);
            break;
        case SelectType::WATER_HARDNESS:
            this->parent_->set_water_hardness((uint8_t)*idx);
            break;
        case SelectType::PROFILE:
            this->parent_->select_user_position(*idx);
            break;
        case SelectType::BEANADAPT:
            this->parent_->select_bean_position(*idx);
            break;
        case SelectType::RECIPE_DRINK:
            // Pull the machine's stored recipe so Volume/Intensity show real values.
            this->parent_->refresh_selected_recipe();
            break;
        case SelectType::RECIPE_INTENSITY:
        case SelectType::BEAN_ROAST:
        case SelectType::BEAN_TASTE:
            break; // pure inputs, consumed by the write/create actions
        }
    }

    void ECAM452Switch::write_state(bool state)
    {
        switch (type_) {
        case SwitchType::ENERGY_SAVING:
            this->parent_->set_energy_saving(state);
            break;
        case SwitchType::BEEP:
            this->parent_->set_beep(state);
            break;
        }
        this->publish_state(state);
    }

    void ECAM452Button::press_action()
    {
        switch (action_) {
        case ButtonAction::BREW:
            this->parent_->brew(drink_);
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
        }
    }

    void ECAM452Text::control(const std::string& value)
    {
        this->publish_state(value);
        if (value.empty())
            return;
        switch (type_) {
        case TextType::PIN:
            this->parent_->set_pin((uint32_t)strtoul(value.c_str(), nullptr, 10));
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

} // namespace ecam452
} // namespace esphome
