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
#include "esphome/core/component.h"
#include "esphome/core/helpers.h"
#include "esphome/components/button/button.h"
#include "esphome/components/number/number.h"
#include "esphome/components/select/select.h"
#include "esphome/components/switch/switch.h"
#include "esphome/components/text/text.h"

namespace esphome {
namespace ecam452 {

    enum class SelectType : uint8_t {
        TEMPERATURE,
        AUTO_OFF,
        WATER_HARDNESS,
        PROFILE,
        BEANADAPT,
        RECIPE_DRINK,
        RECIPE_INTENSITY,
        BEAN_ROAST, // wizard input, state only
        BEAN_TASTE, // wizard input, state only
    };

    class ECAM452Select : public select::Select, public Component, public Parented<ECAM452> {
    public:
        void set_type(SelectType t) { type_ = t; }
        void set_initial_option(const std::string& o) { initial_ = o; }
        void setup() override;

    protected:
        void control(const std::string& value) override;
        SelectType type_ { SelectType::TEMPERATURE };
        std::string initial_;
    };

    enum class SwitchType : uint8_t { ENERGY_SAVING, BEEP };

    class ECAM452Switch : public switch_::Switch, public Parented<ECAM452> {
    public:
        void set_type(SwitchType t) { type_ = t; }

    protected:
        void write_state(bool state) override;
        SwitchType type_ { SwitchType::ENERGY_SAVING };
    };

    enum class ButtonAction : uint8_t { BREW, POWER, CANCEL, RECIPE_WRITE, RECIPE_RESET, BEANADAPT_DELETE };

    class ECAM452Button : public button::Button, public Parented<ECAM452> {
    public:
        void set_action(ButtonAction a) { action_ = a; }
        void set_drink(uint8_t id)
        {
            action_ = ButtonAction::BREW;
            drink_ = id;
        }

    protected:
        void press_action() override;
        ButtonAction action_ { ButtonAction::BREW };
        uint8_t drink_ { 0 };
    };

    // Optimistic value holder (Recipe: Volume, BeanAdapt: Grind Setting); the hub
    // reads .state when the matching write/create action fires.
    class ECAM452Number : public number::Number, public Component {
    public:
        void set_initial_value(float v) { initial_ = v; }
        void setup() override { this->publish_state(initial_); }

    protected:
        void control(float value) override { this->publish_state(value); }
        float initial_ { 0 };
    };

    enum class TextType : uint8_t { PIN, BEANADAPT_RENAME, BEANADAPT_CREATE, USER_CREATE };

    class ECAM452Text : public text::Text, public Component, public Parented<ECAM452> {
    public:
        void set_type(TextType t) { type_ = t; }
        void setup() override { this->publish_state(""); }

    protected:
        void control(const std::string& value) override;
        TextType type_ { TextType::PIN };
    };

} // namespace ecam452
} // namespace esphome
