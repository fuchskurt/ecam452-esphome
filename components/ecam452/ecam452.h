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
#include "ecam452_protocol.h"
#include "installer.h"
#include "packet.h"

#include "esphome/core/component.h"
#include "esphome/core/defines.h"
#include "esphome/core/gpio.h"
#include "esphome/core/helpers.h"
#include "esphome/core/preferences.h"

#include "esphome/components/binary_sensor/binary_sensor.h"
#include "esphome/components/number/number.h"
#include "esphome/components/select/select.h"
#include "esphome/components/sensor/sensor.h"
#include "esphome/components/switch/switch.h"
#include "esphome/components/text_sensor/text_sensor.h"
#include "esphome/components/uart/uart.h"

#include <deque>
#include <string>
#include <vector>

namespace esphome::ecam452 {

// Publish a select state by option index. Never calls control(), so a value read from the
// machine is not written straight back. Out-of-range indexes are ignored.
void publish_select_index(select::Select *sel, size_t index);

class ECAM452 : public Component, public uart::UARTDevice {
 public:
  void setup() override;
  void loop() override;
  void dump_config() override;
  float get_setup_priority() const override { return setup_priority::DATA; }

  void set_wlan_disable_pin(GPIOPin *pin) { this->wlan_pin_ = pin; }
  void set_bean_capacity(uint16_t grams) { this->bean_capacity_ = grams; }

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
  SUB_SENSOR(bean_dial)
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
  SUB_SELECT(temperature)
  SUB_SELECT(auto_off)
  SUB_SELECT(water_hardness)
  SUB_SELECT(profile)
  SUB_SELECT(beanadapt)
  SUB_SELECT(recipe_drink)
  SUB_SELECT(recipe_intensity)
  SUB_SELECT(bean_roast)
  SUB_SELECT(bean_taste)
  SUB_SWITCH(energy_saving)
  SUB_SWITCH(beep)
  SUB_SWITCH(power)
  SUB_NUMBER(recipe_volume)
  SUB_NUMBER(bean_grind)

  // --- Brewing and power ---
  void brew(uint8_t drink_id);
  // Stop the running drink, also one that was started at the machine.
  void cancel();
  void power_on();
  void power_off() { this->ask_(Kind::POWER, {0}, Rank::URGENT); }
  // Turn a machine in any kind of standby on, otherwise turn it off.
  void power_toggle();

  // Show and log what became of a request of the user. It is forgotten after a while, so that the same text shows again.
  void tell_request(const std::string &text);

  // The hopper was filled up: count its beans from the capacity down again.
  void beans_refilled();

  // --- Machine settings (values are the select option indexes) ---
  void set_temperature(uint8_t v) { this->write_setting_(ADDR_TEMPERATURE, v); }
  void set_auto_off(uint8_t v) { this->write_setting_(ADDR_AUTO_OFF, v); }
  void set_water_hardness(uint8_t v) { this->write_setting_(ADDR_WATER_HARDNESS, v); }
  void set_energy_saving(bool on) { this->set_user_conf_bit_(USER_CONF_ENERGY_SAVING, on); }
  void set_beep(bool on) { this->set_user_conf_bit_(USER_CONF_BEEP, on); }
  void read_setting(uint16_t addr) { this->read_values_(addr, 1); }
  // Machine PIN, a plain decimal value.
  void set_pin(uint32_t pin);

  // --- Recipes, user profiles, favourites and BeanAdapt ---
  // They belonged to the factory firmware of the display. Nothing is sent.
  void write_recipe(uint8_t drink_id, uint16_t volume_ml, uint8_t intensity) { this->tell_unavailable_(); }
  void reset_recipe(uint8_t drink_id) { this->tell_unavailable_(); }
  void read_recipe(uint8_t profile, uint8_t drink_id) { this->tell_unavailable_(); }
  void refresh_selected_recipe() { this->tell_unavailable_(); }
  void write_selected_recipe(uint16_t volume_ml, uint8_t intensity) { this->tell_unavailable_(); }
  void reset_selected_recipe() { this->tell_unavailable_(); }
  void write_recipe_from_inputs() { this->tell_unavailable_(); }
  void switch_profile(uint8_t slot) { this->tell_unavailable_(); }
  void create_profile(uint8_t slot, const std::string &name, uint8_t total) { this->tell_unavailable_(); }
  void delete_profile(uint8_t slot, uint8_t total) { this->tell_unavailable_(); }
  void set_user_profile_name(uint8_t slot, const std::string &name) { this->tell_unavailable_(); }
  void create_user_profile(const std::string &name) { this->tell_unavailable_(); }
  void select_user_position(size_t pos) { this->tell_unavailable_(); }
  void write_favorites(uint8_t profile, const std::vector<uint8_t> &drinks) { this->tell_unavailable_(); }
  void set_bean_profile(uint8_t slot) { this->tell_unavailable_(); }
  void read_beanadapt(uint8_t slot) { this->tell_unavailable_(); }
  void write_beanadapt(uint8_t slot, const std::string &name, uint8_t b0, uint8_t b1, uint8_t b2, uint8_t b4 = 0x01) {
    this->tell_unavailable_();
  }
  void delete_beanadapt(uint8_t slot) { this->tell_unavailable_(); }
  void calibrate_beanadapt(uint8_t slot, const std::string &name, const std::string &roast, int grinder,
                           const std::string &feedback) {
    this->tell_unavailable_();
  }
  void set_beanadapt_name(uint8_t slot, const std::string &name) { this->tell_unavailable_(); }
  void rename_selected_beanadapt(const std::string &name) { this->tell_unavailable_(); }
  void delete_selected_beanadapt() { this->tell_unavailable_(); }
  void create_beanadapt(const std::string &name, const std::string &roast, int grinder, const std::string &feedback) {
    this->tell_unavailable_();
  }
  void create_beanadapt_from_inputs(const std::string &name) { this->tell_unavailable_(); }
  void select_bean_position(size_t pos) { this->tell_unavailable_(); }

  // --- Firmware of the power board ---
  // Install the firmware of a `file` with this length, which has to stay there. Returns whether it begins.
  bool install(const uint8_t *file, size_t length);
  bool is_installing() const { return this->install_ != Install::NONE; }
  float get_install_progress() const { return this->installer_.progress(); }
  // Whether the loader waits for a firmware.
  bool is_empty() const { return this->is_empty_; }
  bool is_silent() const { return this->is_silent_; }
  // Whether an installation waits since before the start of this ESP32.
  bool is_install_waiting() const { return this->is_install_waiting_ && !this->is_installing(); }
  // Forget it, for an ESP32 without a firmware for the power board.
  void forget_install() { this->remember_install_(false); }
  // Version, empty while it is not known.
  const std::string &get_firmware() const { return this->firmware_; }

  // --- Firmware of the display board ---
  // Install the firmware of a `file` with this length, which has to stay there. Returns whether it begins.
  bool install_display(const uint8_t *file, size_t length);
  bool is_installing_display() const { return this->display_.is_running(); }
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

  // WLAN-disable request (EN-Pin).
  void set_wlan_disabled(bool disabled);
  bool wlan_disabled() const { return this->wlan_disabled_; }

 protected:
  // --- Requests ---
  enum class Rank : uint8_t { URGENT, OWN };
  struct Request {
    Kind kind;
    std::vector<uint8_t> content;
    Rank rank;
  };
  // Requests wait for the answer to the one before.
  void ask_(Kind kind, std::vector<uint8_t> content, Rank rank = Rank::OWN);
  static bool is_brew(const Request &request);
  uint8_t send_(Kind kind, const std::vector<uint8_t> &content);  // returns the tag
  void end_request_();
  void run_requests_();
  void read_values_(uint16_t first, uint8_t count) { this->ask_(Kind::READ, {(uint8_t) first, (uint8_t) (first >> 8), count}); }
  void write_setting_(uint16_t addr, uint32_t value);
  void set_user_conf_bit_(uint32_t bit, bool on);
  void send_drink_(uint8_t drink_id);
  void tell_unavailable_() { this->tell_request("Not available: the display has its own firmware"); }

  // --- Display board ---
  bool may_ask_display_() const;
  // `resumes` is how often it may go on after a restart of this ESP32.
  void begin_display_(const uint8_t *file, size_t length);
  void run_display_();
  void end_display_();
  void remember_display_();

  // --- Installation ---
  enum class Install : uint8_t {
    NONE,
    RESTARTING,  // the firmware has to start the loader
    RUNNING,     // the installer talks to the loader
    STARTING,    // the firmware has to answer after a seal without an answer
  };
  void begin_install_(Install step, uint32_t patience);
  void run_install_();
  void end_install_(const char *error);
  void remember_install_(bool is_waiting);
  void say_hello_();
  void on_restart_(const std::vector<uint8_t> &content);
  void watch_link_();

  // What the power board has. It tells when something has changed.
  void read_parameters_();

  // --- RX ---
  void read_uart_();
  void update_wlan_pin_();
  void on_packet_(const Packet &packet);
  void on_answer_(const Request &request, const std::vector<uint8_t> &content);
  void on_hello_(const std::vector<uint8_t> &content);
  void on_state_(const MachineState &state);
  void on_values_(uint16_t first, const std::vector<uint32_t> &values);
  void on_command_(const Request &request, const std::vector<uint8_t> &content);
  void update_pending_brew_();
  void count_beans_(uint32_t ground);
  void time_extraction_(const MachineState &next);
  void publish_beans_();
  float beans_left_() const;
  void send_beans_();

  // --- State ---
  GPIOPin *wlan_pin_{nullptr};
  uint32_t wlan_last_high_ms_{0};
  bool wlan_disabled_{false};

  PacketParser parser_;
  uint8_t tag_{0};

  Installer installer_;
  Installer::Answers answers_;
  Install install_{Install::NONE};
  ESPPreferenceObject install_pref_;
  bool is_install_waiting_{false};
  const uint8_t *file_{nullptr};
  size_t file_length_{0};
  uint8_t install_tries_{0};
  uint8_t restarts_left_{0};
  uint32_t last_install_ms_{0};
  std::string firmware_;
  uint8_t messages_{0};  // version of the messages of the power board, 0 while it is not known
  bool is_empty_{false};
  bool is_silent_{true};
  uint32_t last_packet_ms_{0};
  uint32_t last_hello_ms_{0};
  uint32_t last_look_ms_{0};

  std::deque<Request> requests_;  // the first one may be sent already
  uint8_t request_tag_{0};
  uint8_t request_tries_{0};
  uint32_t last_request_ms_{0};

  MachineState state_{};
  uint32_t last_state_sig_{0xffffffff};
  bool has_state_{false};
  bool is_stale_{true};  // the parameters have to be read
  uint32_t changed_ms_{0};

  uint8_t active_brew_id_{0};  // drink started from here
  bool brew_seen_dispensing_{false};
  uint8_t pending_brew_id_{0};  // recipe waiting for the machine to wake up
  uint32_t pending_since_ms_{0};
  uint32_t extraction_ms_{0};  // its start, 0 = none

  uint16_t bean_capacity_{420};
  struct BeanCount {
    uint32_t ground;   // counter of the coffee from the grinder that is already counted, in 0.1 g
    uint32_t used;     // coffee since the refill in 0.1 g
    bool known;        // the machine has reported its counter
    bool empty;        // a drink stopped because there were no beans
  } bean_count_{};
  ESPPreferenceObject bean_count_pref_;

  uint32_t user_conf_{0};
  bool user_conf_known_{false};  // the other bits, such as the water filter, must not change

  DisplayInstaller display_;
  HighFrequencyLoopRequester fast_loop_;
  ESPPreferenceObject display_pref_;
  DisplayOrder display_order_;
  uint8_t display_stored_{0};  // its count in the flash
};

}  // namespace esphome::ecam452
