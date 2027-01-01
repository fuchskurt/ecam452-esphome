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

#include "display_installer.h"
#include "display_talk.h"
#include "ecam452_protocol.h"
#include "installer.h"
#include "link.h"
#include "values.h"

#include "esphome/core/component.h"
#include "esphome/core/hal.h"
#include "esphome/core/helpers.h"
#include "esphome/core/preferences.h"
#include "esphome/components/binary_sensor/binary_sensor.h"
#include "esphome/components/number/number.h"
#include "esphome/components/select/select.h"
#include "esphome/components/sensor/sensor.h"
#include "esphome/components/switch/switch.h"
#include "esphome/components/text/text.h"
#include "esphome/components/text_sensor/text_sensor.h"
#include "esphome/components/uart/uart.h"
#ifdef USE_OTA_STATE_LISTENER
#include "esphome/components/ota/ota_backend.h"
#endif
#ifdef USE_TIME
#include "esphome/components/time/real_time_clock.h"
#endif

#include <array>
#include <initializer_list>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// ESPHome has no such macro for texts.
#define SUB_TEXT(name) \
 protected: \
  text::Text *name##_text_{nullptr}; \
\
 public: \
  void set_##name##_text(text::Text *text) { this->name##_text_ = text; }

namespace esphome::ecam452 {

class ECAM452 : public Component,
#ifdef USE_OTA_STATE_LISTENER
                public ota::OTAGlobalStateListener,
#endif
                public uart::UARTDevice {
 public:
  void setup() override;
  void loop() override;
  void dump_config() override;
  float get_setup_priority() const override { return setup_priority::DATA; }

  void set_wlan_disable_pin(GPIOPin *pin) { this->wlan_pin_ = pin; }
  void set_bean_capacity(uint16_t grams) { this->bean_capacity_ = grams; }
  // Names of the drinks in the order of their numbers.
  void set_drinks(std::initializer_list<const char *> names);
#ifdef USE_TIME
  // Clock of the display.
  void set_clock(time::RealTimeClock *clock) { this->clock_ = clock; }
#endif

  SUB_SENSOR(brew_progress)
  SUB_SENSOR(descale_level)
  SUB_SENSOR(filter_level)
  SUB_SENSOR(filter_replacements)
  SUB_SENSOR(total_water)
  SUB_SENSOR(cups_user_1)
  SUB_SENSOR(total_black_coffee)
  SUB_SENSOR(total_coffee)
  SUB_SENSOR(total_espresso)
  SUB_SENSOR(total_latte)
  SUB_SENSOR(total_cappuccino)
  SUB_SENSOR(total_hot_water)
  SUB_SENSOR(total_tea)
  SUB_SENSOR(descale_cycles)
  SUB_SENSOR(drinks_overdue)
  SUB_SENSOR(milk_cleanings)
  SUB_SENSOR(total_drinks)
  SUB_SENSOR(total_milk_drinks)
  SUB_SENSOR(total_long_coffee)
  SUB_SENSOR(total_doppio)
  SUB_SENSOR(total_americano)
  SUB_SENSOR(total_caffelatte)
  SUB_SENSOR(total_flat_white)
  SUB_SENSOR(total_espresso_macchiato)
  SUB_SENSOR(total_hot_milk)
  SUB_SENSOR(total_cappuccino_doppio)
  SUB_SENSOR(total_iced)
  SUB_SENSOR(total_cold_brew)
  SUB_SENSOR(total_to_go)
  SUB_SENSOR(cups_other_users)
  SUB_SENSOR(total_energy)
  SUB_SENSOR(total_beans)
  SUB_SENSOR(operating_time)
  SUB_SENSOR(switch_ons)
  SUB_SENSOR(rinse_water)
  SUB_SENSOR(rinses)
  SUB_SENSOR(brew_unit_cleanings)
  SUB_SENSOR(brews_since_cleaning)
  SUB_SENSOR(beans_left)
  SUB_SENSOR(grounds_level)
  SUB_SENSOR(grounds_bin_level)
  SUB_SENSOR(black_coffee_water)
  SUB_SENSOR(milk_coffee_water)
  SUB_SENSOR(steam_water)
  SUB_SENSOR(boiler_temperature)
  SUB_SENSOR(boiler_target)
  SUB_SENSOR(heater_level)
  SUB_SENSOR(heater_power)
  SUB_SENSOR(mains_voltage)
  SUB_SENSOR(mains_frequency)
  SUB_SENSOR(brew_unit_position)
  SUB_SENSOR(water_flow)
  SUB_SENSOR(dispensed_water)
  SUB_SENSOR(water_left)
  SUB_SENSOR(puck_thickness)
  SUB_SENSOR(puck_thickness_wanted)
  SUB_SENSOR(until_off)
  SUB_SENSOR(last_dose)
  SUB_SENSOR(last_extraction_time)
  SUB_SENSOR(drink_coffee)
  SUB_SENSOR(drink_milk)
  SUB_SENSOR(drink_water)
  SUB_SENSOR(good_cup_time)
  SUB_SENSOR(good_cup_thickness)
  SUB_SENSOR(damaged_display)
  SUB_SENSOR(damaged_module)
  SUB_TEXT_SENSOR(machine_state)
  SUB_TEXT_SENSOR(accessory)
  SUB_TEXT_SENSOR(water_level)
  SUB_TEXT_SENSOR(warnings)
  SUB_TEXT_SENSOR(favorites)
  SUB_TEXT_SENSOR(serial)
  SUB_TEXT_SENSOR(wifi_state)
  SUB_TEXT_SENSOR(last_fault)
  SUB_TEXT_SENSOR(reset_cause)
  SUB_TEXT_SENSOR(last_request)
  SUB_TEXT_SENSOR(brew_phase)
  SUB_TEXT_SENSOR(waiting_for)
  SUB_TEXT_SENSOR(running_drink)
  SUB_TEXT_SENSOR(display_program)
  SUB_BINARY_SENSOR(brewing)
  SUB_BINARY_SENSOR(ready)
  SUB_BINARY_SENSOR(grounds_full)
  SUB_BINARY_SENSOR(tank_missing)
  SUB_BINARY_SENSOR(water_empty)
  SUB_BINARY_SENSOR(water_above_mark)
  SUB_BINARY_SENSOR(container_missing)
  SUB_BINARY_SENSOR(milk_clean)
  SUB_BINARY_SENSOR(descale_due)
  SUB_BINARY_SENSOR(filter_due)
  SUB_BINARY_SENSOR(beans_empty)
  SUB_BINARY_SENSOR(beans_low)
  SUB_BINARY_SENSOR(fault)
  SUB_BINARY_SENSOR(heater)
  SUB_BINARY_SENSOR(pump)
  SUB_BINARY_SENSOR(grinder)
  SUB_BINARY_SENSOR(brew_unit_motor)
  SUB_BINARY_SENSOR(boiler_valve)
  SUB_BINARY_SENSOR(outlet_valve)
  SUB_BINARY_SENSOR(waiting)
  SUB_BINARY_SENSOR(remote_control)
  SUB_BINARY_SENSOR(quick_display)
  SUB_SELECT(temperature)
  SUB_SELECT(auto_off)
  SUB_SELECT(water_hardness)
  SUB_SELECT(profile)
  SUB_SELECT(beanadapt)
  SUB_SELECT(recipe_drink)
  SUB_SELECT(recipe_size)
  SUB_SELECT(recipe_intensity)
  SUB_SELECT(recipe_tea)
  SUB_SELECT(bean_temperature)
  SUB_SELECT(bean_strength)
  SUB_SELECT(bean_roast)
  SUB_SELECT(language)
  SUB_SELECT(dark_after)
  SUB_SELECT(standby_brightness)
  SUB_SWITCH(energy_saving)
  SUB_SWITCH(beep)
  SUB_SWITCH(soft_tones)
  SUB_SWITCH(power)
  SUB_SWITCH(favorite)
  SUB_NUMBER(recipe_volume)
  SUB_NUMBER(recipe_milk)
  SUB_NUMBER(recipe_water)
  SUB_NUMBER(bean_grind)
  SUB_NUMBER(brightness)
  SUB_TEXT(profile_name)
  SUB_TEXT(beanadapt_name)

  // --- Drinks and programs ---
  // Make a drink by its number with the recipe of the active profile. A machine in standby turns on first.
  void brew(uint8_t drink, uint8_t size = SIZE_MEDIUM);
  // Make the drink with the recipe that the entities show, also one that is not stored.
  void brew_shown_recipe();
  // Stop the running drink or program, also one that was started at the machine.
  void cancel();
  void confirm();
  // More of the last part of the drink.
  void more() { this->act_(Act::MORE, "More"); }
  // Start a program. One that needs a preparation waits for confirm().
  void run(Function function);
  // The water filter was taken out, and no new one follows.
  void remove_filter();
  // Take back the picture rate that only the display can set, if its picture cannot be read.
  void end_quick_display();
  void power_on() { this->run(Function::SWITCH_ON); }
  void power_off() { this->run(Function::SWITCH_OFF); }
  void power_toggle();

  // Show and log what became of a request of the user. It is forgotten after a while, so that the same text shows again.
  void tell_request(const std::string &text);

  // The hopper was filled up: count its beans from the capacity down again.
  void beans_refilled();

  // --- Settings (values are the option indexes of the selects) ---
  void set_temperature(uint8_t v) { this->set_(VALUE_TEMPERATURE, {v}); }
  void set_auto_off(uint8_t v) { this->set_(VALUE_AUTO_OFF, {v}); }
  void set_water_hardness(uint8_t v) { this->set_(VALUE_HARDNESS, {v}); }
  void set_energy_saving(bool on) { this->set_switch_(SWITCH_SAVING, on); }
  void set_beep(bool on) { this->set_switch_(SWITCH_TONES, on); }
  void set_brightness(uint8_t percent) { this->set_choice_(CHOICE_BRIGHTNESS, percent); }
  void set_language(uint8_t v) { this->set_display_(DISPLAY_LANGUAGE, v); }
  void set_soft_tones(bool on) { this->set_display_(DISPLAY_SOFT, on ? 1 : 0); }
  void set_dark_after(uint8_t v) { this->set_display_(DISPLAY_DARK, v); }
  void set_standby_brightness(uint8_t v) { this->set_display_(DISPLAY_DIM, v); }

  // --- Profiles ---
  void set_profile(uint8_t profile) { this->set_choice_(CHOICE_PROFILE, profile); }
  // Name of the active profile.
  void set_profile_name(const std::string &name);
  // Whether the drink that the entities show is a favourite of the active profile.
  void set_favorite(bool on);

  // --- Beans ---
  // Places from 1 on, 0 for none.
  void set_beans(uint8_t place) { this->set_choice_(CHOICE_BEANS, place); }
  void set_beans_name(const std::string &name);
  void set_beans_dial(uint8_t dial) { this->set_beans_change_({{BEANS_DIAL, dial}}); }
  void set_beans_temperature(uint8_t v) { this->set_beans_change_({{BEANS_TEMPERATURE, v}}); }
  void set_beans_strength(uint8_t v) { this->set_beans_change_({{BEANS_STRENGTH, v}}); }
  // The roast only chooses the temperature that these beans begin with.
  void set_beans_roast(uint8_t roast);
  // Put beans on the first free place, and use them.
  void create_beans(const std::string &name);
  // Free the place of the active beans.
  void delete_beans();

  // --- Recipe that the entities show. Only keep_recipe() stores its changes. ---
  void show_recipe(uint8_t drink, uint8_t size);
  void show_recipe_drink(uint8_t drink) { this->show_recipe(drink, this->key_.size); }
  void show_recipe_size(uint8_t size) { this->show_recipe(this->key_.drink, size); }
  void set_recipe_strength(uint8_t strength);
  void set_recipe_tea(uint8_t option);
  void set_recipe_coffee(float ml);
  void set_recipe_milk(float seconds);
  void set_recipe_water(float ml);
  void keep_recipe();
  // Back to the recipe of the firmware.
  void reset_recipe();

  // --- Firmware of the power board ---
  // Install the firmware of a `file` with this length, which has to stay there. Returns whether it begins.
  bool install(const uint8_t *file, size_t length);
  bool is_installing() const { return this->install_ != Install::NONE || this->announced_ == Part::POWER; }
  float get_install_progress() const { return this->installer_.progress(); }
  // Whether the loader waits for a firmware.
  bool is_empty() const { return this->link_.is_empty(); }
  bool is_silent() const { return this->link_.is_silent(); }
  // Whether an installation waits since before the start of this ESP32.
  bool is_install_waiting() const {
    return this->is_install_waiting_ && !this->is_install_paused_ && !this->is_installing();
  }
  // Forget it, for an ESP32 without a firmware for the power board.
  void forget_install() { this->remember_install_(false); }
  // Version, empty while it is not known.
  const std::string &get_firmware() const { return this->link_.firmware(); }

  // --- Firmware of the display board ---
  // Install the firmware of a `file` with this length, which has to stay there. Returns whether it begins.
  bool install_display(const uint8_t *file, size_t length);
  bool is_installing_display() const { return this->display_.is_running() || this->announced_ == Part::DISPLAY; }
  // Go on with an installation that a restart of this ESP32 has ended. Returns whether it begins.
  bool resume_display(const uint8_t *file, size_t length);
  // Whether an installation waits since before the start of this ESP32, and can begin now.
  bool is_display_waiting() const;
  // Whether the display has no firmware and its loader can take one now.
  bool is_display_empty() const { return this->display_.is_empty() && !this->is_installing(); }
  // Whether the display does not answer.
  bool is_display_silent() const {
    return this->may_ask_display_() && this->display_.program() == DisplayInstaller::Program::UNKNOWN;
  }
  const DisplayInstaller &get_display() const { return this->display_; }

  // --- Pictures of the display, tiles and versions ---
  // Install the file of a `source`, which has to stay there. Returns whether it begins.
  bool install_pictures(PictureSource *source);
  const PictureInstaller &get_pictures() const { return this->pictures_; }
  // Whether the display has told which pictures it has, and their version, 0 without whole ones.
  bool knows_pictures() const { return this->talk_.is_present(); }
  uint32_t get_pictures_version() const {
    return this->new_pictures_ != 0 ? this->new_pictures_ : this->talk_.glance().pictures;
  }
  // Version that this ESP32 can install, 0 for none.
  // Whether the machine waits, so that a connection of the network, which can stop the loop for seconds, delays nothing.
  bool may_connect() const { return this->state_.is_ready() || this->state_.is_standby(); }
  void set_offer(Part part, uint32_t version) { this->offers_[static_cast<size_t>(part)] = version; }
  // Content of a tile, empty for none.
  void set_tile(uint8_t place, std::vector<uint8_t> content) { this->talk_.set_tile(place, std::move(content)); }
  // Whether Home Assistant is connected. Without it the display shows no tiles.
  void set_linked(bool is_linked) { this->is_linked_ = is_linked; }
  // Take the place of a tile that was pressed.
  bool take_press(uint8_t &place) { return this->talk_.take_press(place); }
  bool is_english() const {
    return DISPLAY_LANGUAGE.get(byte_of(this->values_.get(VALUE_CHOICES), CHOICE_DISPLAY)) != 0;
  }
#ifdef USE_OTA_STATE_LISTENER
  void on_ota_global_state(ota::OTAState state, float progress, uint8_t error, ota::OTAComponent *component) override;
#endif

  // WLAN-disable request (EN-Pin).
  void set_wlan_disabled(bool disabled);
  bool wlan_disabled() const { return this->wlan_disabled_; }

 protected:
  // Bytes of VALUE_CHOICES.
  static constexpr int CHOICE_PROFILE = 0;
  static constexpr int CHOICE_BEANS = 1;
  static constexpr int CHOICE_BRIGHTNESS = 2;
  static constexpr int CHOICE_DISPLAY = 3;
  // Bytes of the changes of beans.
  static constexpr int BEANS_DIAL = 0;
  static constexpr int BEANS_TEMPERATURE = 1;
  static constexpr int BEANS_STRENGTH = 2;
  static constexpr int BEANS_ROAST = 3;

  // --- Requests ---
  // Why the power board can get no request of the user, nullptr if it can.
  const char *refusal_() const;
  // Returns whether the request is on its way. A `name` tells the user what became of it.
  bool ask_(Kind kind, std::vector<uint8_t> content, const std::string &name = "");
  void act_(Act act, const std::string &name);
  void brew_(std::vector<uint8_t> content, uint8_t drink);
  const char *drink_name_(uint8_t drink) const;
  // Change values that follow each other, in the power board and the entities.
  void set_(uint16_t first, const std::vector<uint32_t> &values);
  void set_switch_(uint32_t bit, bool on);
  void set_choice_(int place, uint8_t choice);
  void set_display_(DisplayBits bits, uint8_t value);
  void set_beans_change_(std::initializer_list<std::pair<int, uint8_t>> changes);
  void set_shares_(uint16_t first, const std::string *name, uint32_t fifth, uint32_t sixth);
  void ask_recipe_();

  // --- Connection ---
  void use_baud_(uint32_t baud);
  void run_link_();
  void on_event_(Link::Event event);
  void on_greeted_();
  void on_lost_();
  void on_answer_(const Request &request, const std::vector<uint8_t> &content);
  void on_failed_(const Request &request);
  void on_state_(const MachineState &state);
  void on_values_(const std::vector<uint8_t> &content);
  void update_wlan_pin_();
  void update_pending_brew_();
  void update_pending_program_();
  void publish_question_();

  // --- Entities ---
  void publish_state_();
  void publish_value_(uint16_t number);
  void publish_choices_();
  void publish_profile_();
  void publish_beans_();
  void publish_recipe_();
  void publish_favorite_();
  void publish_beans_left_();
  void time_extraction_(const MachineState &next);
  void count_beans_(uint32_t ground);
  float beans_left_() const;
  void send_beans_();
  uint8_t profile_() const { return byte_of(this->values_.get(VALUE_CHOICES), CHOICE_PROFILE) % PROFILES; }
  // First value of the active beans, 0 without them.
  uint16_t beans_value_() const;

  // --- Display board ---
  bool may_ask_display_() const;
  void begin_display_(const uint8_t *file, size_t length);
  void run_display_();
  void end_display_();
  void send_display_(uint8_t tag, const std::vector<uint8_t> &content);
  void on_display_(const Packet &packet);
  void run_talk_();
  void end_pictures_();
  std::array<uint8_t, 5> time_() const;
  News news_() const;
  // Show what became of an update on the display for a while.
  void tell_ending_(Part part, Stage stage);
  // Tell the display of an update, which begins with run_announced_().
  void announce_(Part part);
  void run_announced_();
  void remember_display_();

  // --- Installation ---
  enum class Install : uint8_t {
    NONE,
    RESTARTING,  // the firmware has to start the loader
    RUNNING,     // the installer talks to the loader
    STARTING,    // the firmware has to answer after a seal without an answer
  };
  void begin_restart_();
  void begin_loader_(uint32_t patience);
  void run_install_();
  void seek_loader_again_();
  void end_install_(const char *error);
  void remember_install_(bool is_waiting);
  void pause_install_();

  // --- State ---
  GPIOPin *wlan_pin_{nullptr};
  uint32_t wlan_last_high_ms_{0};
  bool wlan_disabled_{false};

  std::array<const char *, DRINKS> drinks_{};

  Link link_;
  bool is_lost_{true};  // the loss of the connection was told
  std::string told_firmware_;

  Installer installer_;
  Install install_{Install::NONE};
  ESPPreferenceObject install_pref_;
  bool is_install_waiting_{false};
  bool is_install_paused_{false};  // until the next start of this ESP32
  const uint8_t *file_{nullptr};
  size_t file_length_{0};
  uint8_t restarts_left_{0};
  bool has_restarted_{false};  // the firmware has confirmed a restart
  uint32_t install_ms_{0};

  MachineState state_{};
  bool has_state_{false};
  Values values_;

  Key key_;  // recipe that the entities show
  Recipe recipe_;
  bool has_recipe_{false};

  struct {
    std::vector<uint8_t> content;  // empty = none
    std::string name;
    Waking waking;
  } pending_brew_{};  // waits for the machine to turn on
  struct PendingProgram {
    Function function;  // READY = none
    uint32_t since;
  } pending_program_{Function::READY, 0};  // waits for the confirmation of its preparation
  uint32_t extraction_ms_{0};  // its start, 0 = none

  uint16_t bean_capacity_{420};
  struct BeanCount {
    uint32_t ground;  // counter of the coffee from the grinder that is already counted, in 0.1 g
    uint32_t used;    // coffee since the refill in 0.1 g
    bool known;       // the machine has reported its counter
    bool empty;       // a drink stopped because there were no beans
  } bean_count_{};
  ESPPreferenceObject bean_count_pref_;
  bool are_beans_low_{false};

  DisplayInstaller display_;
  HighFrequencyLoopRequester fast_loop_;
  ESPPreferenceObject display_pref_;
  DisplayOrder display_order_;
  uint8_t display_stored_{0};  // its count in the flash

  DisplayTalk talk_;
  uint8_t talk_tag_{0};
  PictureInstaller pictures_;
  uint32_t new_pictures_{0};  // version that the display has got and takes with its next restart, 0 = none
  std::array<uint32_t, PARTS> offers_{};
  struct Ending {
    Stage stage;  // NONE = none
    uint32_t since;
  };
  std::array<Ending, PARTS> endings_{};
  std::optional<Part> announced_;  // its update begins once the display knows it
  uint32_t announced_ms_{0};
  const uint8_t *display_file_{nullptr};
  size_t display_length_{0};
  int module_percent_{-1};  // of an update of this ESP32, -1 = none
  bool is_linked_{false};
#ifdef USE_TIME
  time::RealTimeClock *clock_{nullptr};
#endif
};

}  // namespace esphome::ecam452
