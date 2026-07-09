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

namespace esphome {
namespace ecam452 {

    // Machine capacities (wire-level slot counts)
    static constexpr uint8_t BEAN_SLOTS = 7; // BeanAdapt profiles 0 (Standard) .. 6
    static constexpr uint8_t USER_SLOTS = 4; // TFT user profiles 1 .. 4
    static constexpr size_t FAV_MAX = 11; // favourite drinks per profile (ac f0)

    // Monitor packet (75 0f / d0 12 75 0f ...)
    struct MonitorPacket {
        uint8_t accessory { 0 }, latte_mode { 0 }, op_type { 0 }, sub_state { 0 }, progress { 0 };
        bool grounds_alert { false }, tank_missing { false }, water_warning { false };
        bool water_above_mark { false }, water_empty { false }, grounds_full { false };
        bool milk_clean_required { false }, water_below_mark { false };
        // Genuine cold/auto-off standby: machine must heat (~12s) before it can brew.
        // Note: warm idle and "ready to brew" share op07/sub00/prog0, so they are NOT
        // cold standby and a recipe can be sent immediately.
        bool is_cold_standby() const { return op_type == 0x00 && sub_state == 0x02 && progress == 100; }
        // Heated and sitting at the drink menu (indistinguishable from ready to brew).
        bool is_warm_idle() const { return op_type == 0x07 && sub_state == 0x00 && progress == 0; }
        bool is_ready_to_brew() const { return is_warm_idle() && !tank_missing && !water_empty; }
        bool is_brewing() const { return op_type == 0x07 && progress > 0; }
        bool is_milk_brewing() const { return op_type == 0x0a; }
        bool is_water_disp() const { return op_type == 0x0b; }
        bool is_heating() const { return op_type == 0x01; }
        bool is_rinsing() const { return op_type == 0x09; }
        bool is_cleaning() const { return accessory == 0x04 || accessory == 0x07; }
    };

    class ECAM452 : public Component, public uart::UARTDevice {
    public:
        void setup() override;
        void loop() override;
        void dump_config() override;
        // After UART (BUS), so the bus is up before setup() sends the wake frames.
        float get_setup_priority() const override { return setup_priority::DATA; }

        void set_wlan_disable_pin(GPIOPin* pin) { wlan_pin_ = pin; }

        SUB_SENSOR(brew_progress)
        SUB_SENSOR(descale_level)
        SUB_SENSOR(filter_level)
        SUB_SENSOR(filter_replacements)
        SUB_SENSOR(total_water)
        SUB_SENSOR(on_time)
        SUB_SENSOR(pump_operations)
        SUB_SENSOR(total_coffee)
        SUB_SENSOR(total_espresso)
        SUB_SENSOR(total_latte)
        SUB_SENSOR(total_cappuccino)
        SUB_SENSOR(total_hot_water)
        SUB_SENSOR(total_tea)
        SUB_SENSOR(descale_cycles)
        SUB_SENSOR(drinks_since_descale)
        SUB_SENSOR(grounds_level) // grounds fill % (0x0028 / 105)
        SUB_SENSOR(grounds_bin_level) // grounds-bin counter fill % (0x0064 w1 / 452)
        SUB_SENSOR(beverage_water) // d740 b_water_qty (0x59da w2)
        SUB_SENSOR(b2c_coffee_water) // d740 bw_coff_water_qty (0x59da w3)
        SUB_SENSOR(milk_frothing_time) // d740 bw_milk_time_qty (0x59da w4)
        SUB_SENSOR(bean_dial) // recommended grinder dial from the wizard
        SUB_TEXT_SENSOR(machine_state)
        SUB_TEXT_SENSOR(accessory)
        SUB_TEXT_SENSOR(water_level)
        SUB_TEXT_SENSOR(warnings)
        SUB_TEXT_SENSOR(favorites)
        SUB_TEXT_SENSOR(serial)
        SUB_TEXT_SENSOR(wifi_state)
        SUB_BINARY_SENSOR(brewing)
        SUB_BINARY_SENSOR(ready)
        SUB_BINARY_SENSOR(grounds_full)
        SUB_BINARY_SENSOR(tank_missing)
        SUB_BINARY_SENSOR(water_empty)
        SUB_BINARY_SENSOR(water_above_mark)
        SUB_BINARY_SENSOR(grounds_alert)
        SUB_BINARY_SENSOR(milk_clean)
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
        SUB_NUMBER(recipe_volume)
        SUB_NUMBER(bean_grind)

        // Brewing
        void brew(uint8_t drink_id);
        void cancel();

        // Power / wake (84 0f): [action][param]. 0x02 0x01 = on, 0x01 0x01 = off,
        // 0x03 0x02 = wake/brew trigger (starts the default drink on a warm machine).
        void power_on() { build_and_send(0x84, 0x0f, { 0x02, 0x01 }); }
        void power_off() { build_and_send(0x84, 0x0f, { 0x01, 0x01 }); }
        // Single button: wake a cold/off machine, otherwise send it to standby.
        void power_toggle();

        // Settings (90 0f write / 95 0f read). Values are the select option indexes.
        void set_temperature(uint8_t v) { write_setting(0x003d, v); }
        void set_auto_off(uint8_t v) { write_setting(0x003e, v); }
        void set_water_hardness(uint8_t v) { write_setting(0x0032, v); }
        void set_energy_saving(bool on);
        void set_beep(bool on);
        void read_setting(uint16_t a) { enqueue(0x95, 0x0f, { (uint8_t)(a >> 8), (uint8_t)(a & 0xff), 0x01 }); }
        // Machine PIN (mach_sett_pin @ 0x00d2), stored as a plain decimal value.
        // Reads it straight back so the log shows whether the STM32 accepted the write.
        void set_pin(uint32_t pin);

        // Recipe write / read (83 f0 action=0x00 / a6 f0)
        // intensity: 1=extra_light, 2=light, 3=medium, 4=strong, 5=extra_strong
        void write_recipe(uint8_t drink_id, uint16_t volume_ml, uint8_t intensity);
        void reset_recipe(uint8_t drink_id);
        void read_recipe(uint8_t profile, uint8_t drink_id) { enqueue(0xa6, 0xf0, { profile, drink_id }); }
        // Read the machine's stored recipe for whichever drink is selected, so the
        // volume/intensity controls show the real values. Called on selection change
        // and on a slow interval.
        void refresh_selected_recipe();
        // Write / reset the recipe for the drink chosen in the "Recipe: Drink"
        // dropdown. write_recipe_from_inputs() takes volume/intensity from the
        // "Recipe: Volume" / "Recipe: Intensity" entities (the Write button).
        void write_selected_recipe(uint16_t volume_ml, uint8_t intensity);
        void reset_selected_recipe();
        void write_recipe_from_inputs();

        // TFT user profiles (a5 f0 create/delete, a9 f0 switch)
        void switch_profile(uint8_t slot) { build_and_send(0xa9, 0xf0, { slot }); } // slot 1-4
        void create_profile(uint8_t slot, const std::string& name, uint8_t total);
        void delete_profile(uint8_t slot, uint8_t total);
        // Rename a TFT user profile (1-4).  Only the name is sent; the icon/colour
        // cannot be changed over UART (the wire format has no field for them).
        void set_user_profile_name(uint8_t slot, const std::string& name);
        // Add (create) a TFT user profile in the first free slot.
        void create_user_profile(const std::string& name);
        // Switch the active user from a dropdown position (maps through user_slot_map_).
        void select_user_position(size_t pos);
        // Replace a profile's favourite drinks (ac f0 write): up to FAV_MAX drink ids
        // from the BREW_CMDS table. Advanced call for user lambdas; the "Favorite
        // Drinks" text sensor confirms the result via the read-back.
        void write_favorites(uint8_t profile, const std::vector<uint8_t>& drinks);

        // BeanAdapt (b9 f0 activate, bb f0 write/delete, ba f0 read)
        void set_bean_profile(uint8_t idx) { build_and_send(0xb9, 0xf0, { idx }); } // 0-6
        void read_beanadapt(uint8_t idx) { enqueue(0xba, 0xf0, { idx }); }
        void write_beanadapt(uint8_t idx, const std::string& name,
            uint8_t b0, uint8_t b1, uint8_t b2, uint8_t b4 = 0x01);
        void delete_beanadapt(uint8_t idx);
        // Run the wizard algorithm then store the result on the given profile slot.
        void calibrate_beanadapt(uint8_t idx, const std::string& name,
            const std::string& roast, int grinder, const std::string& feedback);
        void set_beanadapt_name(uint8_t idx, const std::string& name);
        void rename_selected_beanadapt(const std::string& name);
        void delete_selected_beanadapt();
        // Create (configure) a new BeanAdapt profile in the first free slot (1-6).
        void create_beanadapt(const std::string& name, const std::string& roast,
            int grinder, const std::string& feedback);
        // Same, taking roast/taste/grind from the BeanAdapt wizard input entities.
        void create_beanadapt_from_inputs(const std::string& name);
        // Switch the active BeanAdapt profile from a dropdown position (handles the
        // position->slot map so hidden placeholders don't shift the index).
        void select_bean_position(size_t pos);

        // TFT WLAN-disable request state (EN-Pin), also settable from user lambdas.
        void set_wlan_disabled(bool disabled);
        bool wlan_disabled() const { return wlan_disabled_; }

    protected:
        // --- frame TX ---
        void send_raw(const std::vector<uint8_t>& b) { this->write_array(b.data(), b.size()); }
        void build_and_send(uint8_t ph, uint8_t pl, const std::vector<uint8_t>& data);
        // Queue a read so it is sent paced (one per ~100ms) instead of rapid-fire - the
        // STM32 drops back-to-back requests, which is why bulk reads only returned one
        // reply. Drained in loop().
        void enqueue(uint8_t ph, uint8_t pl, const std::vector<uint8_t>& data);
        void write_setting(uint16_t a, uint32_t v);
        void read_tel(uint16_t a, uint8_t w) { enqueue(0xa1, 0x0f, { (uint8_t)(a >> 8), (uint8_t)(a & 0xff), w }); }
        void read_active_user() { enqueue(0x95, 0xf0, { 0x03, 0xee, 0x01 }); } // active user idx (0-based)
        void read_favorites(uint8_t profile) { enqueue(0xac, 0xf0, { profile }); }
        void read_user_profiles();
        // Sweep every slot: a TFT-side BeanAdapt switch only shows up in the ba f0
        // B5 flag, and favourites have no push at all.
        void read_all_beanadapt_();
        void read_all_favorites_();
        void send_brew_recipe(uint8_t id);
        void send_keepalive();
        void send_monitor_poll() { build_and_send(0x75, 0x0f, { }); }

        // --- polling ---
        void poll_telemetry();
        void poll_settings_if_idle();
        void poll_profiles_if_idle();
        bool idle_for_poll_();
        void request_settings();
        void read_settings_();
        void read_profiles_();

        // --- RX dispatch ---
        void dispatch(const uint8_t* f, size_t len);
        void on_monitor(const uint8_t* f, size_t len);
        void on_telemetry(const uint8_t* f, size_t len);
        void on_settings(const uint8_t* f, size_t len);
        void on_stm32_query(const uint8_t* f, size_t len);
        void on_profile_addr(const uint8_t* f, size_t len);
        void on_brew_notify(const uint8_t* f, size_t len);
        void on_beanadapt(const uint8_t* f, size_t len);
        void on_bean_active(const uint8_t* f, size_t len);
        void on_recipe(const uint8_t* f, size_t len);
        void on_user_profiles(const uint8_t* f, size_t len);
        void on_active_slot(const uint8_t* f, size_t len);
        void on_favorites(const uint8_t* f, size_t len);
        void on_profile_changed();
        void log_unknown_(const uint8_t* f, size_t len);

        // --- select helpers ---
        void apply_user_options_();
        void apply_bean_options_();
        void publish_user_active_(uint8_t slot);
        void publish_bean_active_(uint8_t idx);
        static void set_select_options_(select::Select* s, std::vector<std::string>& store,
            std::vector<std::string>&& opts);
        static void publish_select_index_(select::Select* s, int idx);
        int selected_recipe_id_();
        int selected_bean_idx_();

        // --- state ---
        GPIOPin* wlan_pin_ { nullptr };
        uint32_t wlan_last_high_ms_ { 0 };
        // A frame is at most 256 bytes (start byte + len byte value, len <= 0xff).
        uint8_t rx_buf_[260] { };
        size_t rx_len_ { 0 };
        uint8_t active_brew_id_ { 0 };
        bool brew_was_active_ { false }; // the started brew has been seen dispensing
        uint8_t pending_brew_id_ { 0 };
        uint32_t pending_since_ms_ { 0 };
        std::deque<std::vector<uint8_t>> tx_queue_;
        uint32_t last_tx_ms_ { 0 };
        std::string bean_opts_applied_; // last option list pushed to the select (change guard)
        std::string user_opts_applied_; // same, for the user-profile dropdown
        std::vector<uint8_t> bean_slot_map_ { 0 }; // dropdown position -> BeanAdapt slot (0-6)
        std::vector<uint8_t> user_slot_map_; // dropdown position -> user slot (1-4)
        // Persistent backing for the select options: SelectTraits keeps the const char*
        // pointers, so these strings must outlive the set_options() call.
        std::vector<std::string> bean_opt_store_, user_opt_store_;
        uint8_t pending_rename_idx_ { 0xff }; // BeanAdapt rename/delete pending a fresh flag read
        std::string pending_rename_name_; // empty => keep the machine's current name
        uint8_t pending_b4_ { 0x01 }; // B4 to write: 1=configured (rename), 0=deleted
        struct UserNames {
            // 10 UTF-16 units on the wire -> at most 30 UTF-8 bytes + NUL, so a
            // name always fits whole and never truncates mid-sequence.
            char n[USER_SLOTS][32];
        };
        std::string user_names_[USER_SLOTS]; // TFT user-profile names fetched from a4 f0
        ESPPreferenceObject user_names_pref_; // persisted across reboots
        bool wlan_disabled_ { false }; // TFT requested WLAN off (EN-Pin)
        uint16_t logged_unknown_[64] { }; // unknown props already logged (once each)
        uint8_t logged_unknown_count_ { 0 };
        uint32_t last_pin_ { 0 }; // machine PIN, read from the machine on connect, echoed on the STM32 re-enable query
        uint32_t last_pin_resp_ms_ { 0 };
        uint32_t last_user_conf_ { 0x9d };
        bool settings_synced_ { false };
        uint32_t last_mon_sig_ { 0xffffffff };
        MonitorPacket last_monitor_ { };
        std::string bean_names_[BEAN_SLOTS]; // live BeanAdapt profile names read from the machine
        std::string fav_[USER_SLOTS + 1]; // favourite drinks per TFT profile 1..4
        uint8_t bean_b0_[BEAN_SLOTS] { }, bean_b1_[BEAN_SLOTS] { }, bean_b2_[BEAN_SLOTS] { }; // roast / temp / grind, preserved
        bool bean_configured_[BEAN_SLOTS] { }; // B4 configured flag per slot (for "create")
        uint8_t bean_b5_[BEAN_SLOTS] { }; // B5 active flag per slot, for TFT-switch detection
        bool bean_b5_known_[BEAN_SLOTS] { }; // slot has been read at least once
        uint8_t user_count_ { 0 }; // number of configured TFT users (from a4 f0)
        uint8_t active_user_slot_ { 1 }; // active TFT user slot 1-4 (from 95 f0 0x03ee), for recipe reads
        uint8_t user_icon_[USER_SLOTS + 1] { }; // icon byte per TFT slot 1..4, preserved on rename
    };

} // namespace ecam452
} // namespace esphome
