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

#include "ecam452.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <iterator>

#include "esphome/core/hal.h"
#include "esphome/core/helpers.h"
#include "esphome/core/log.h"

namespace esphome::ecam452 {

static const char *const TAG = "ecam452";

static constexpr uint32_t BEANS_INTERVAL_MS = 30000;      // the power board forgets them after 120 s
static constexpr uint32_t WAKE_TIMEOUT_MS = 120000;       // standby -> ready, with heating and rinse
static constexpr uint32_t REQUEST_SHOWN_MS = 60000;
static constexpr uint32_t SETTLE_MS = 500;                // changed parameters are read together
static constexpr uint32_t WLAN_OFF_HOLD_MS = 3000;        // keep a short EN-Pin pulse visible
static constexpr uint32_t ANSWER_MS = 200;
static constexpr uint8_t REQUEST_TRIES = 5;
static constexpr size_t REQUESTS_MAX = 64;
static const char *const ALLOW = "allow remote control: hold the key for the favourites at the display for 5 s";

// Requests of the restart, and of the version after a seal without an answer.
static constexpr uint32_t INSTALL_STEP_MS = 300;
static constexpr uint8_t INSTALL_TRIES = 5;
static constexpr uint8_t CHECK_TRIES = 15;
static constexpr uint8_t RESTARTS = 2;                    // further restarts if the loader does not answer after one
static constexpr uint32_t RESTART_MS = 3000;              // until the loader answers after a restart
static constexpr uint32_t REPLUG_MS = 30000;              // for pulling the plug of a machine that does not answer
static constexpr uint32_t SILENT_MS = 5000;               // the power board sends its state every second
static constexpr uint32_t HELLO_MS = 2000;                // until the power board answers
static constexpr uint32_t LOOK_MS = 7000;                 // longer than the 5 s that a loader with a firmware waits
static constexpr uint8_t LOADER_WHOLE = 2;                // state of the loader: it has a whole firmware
// The request for a restart of the first firmware with a loader, which had the frames of De'Longhi.
static constexpr uint8_t OLD_RESTART[] = {0x0d, 0x07, 0xf5, 0x0f, 0xb0, 0x07, 0x79, 0x7a};

// What the sensors show, as external numbers with their count.
static constexpr struct {
  uint16_t first;
  uint8_t count;
} PARAMETERS[] = {
    {ADDR_TEMPERATURE, 3},  // with ADDR_AUTO_OFF and ADDR_USER_CONF
    {ADDR_WATER_HARDNESS, 1}, {TEL_GROUNDS_PERCENT, 1}, {TEL_DESCALE, 1},      {TEL_SCALE, 2},
    {TEL_DESCALE_WATER, 2},   {TEL_FILTER, 2},          {TEL_MILK_CLEANINGS, 2}, {TEL_SERIAL, 5},
    {TEL_COUNT_COFFEE, 10},   {TEL_COUNT_MILK, 7},      {TEL_COUNT_WATER, 2},  {TEL_COUNT_TEA, 1},
    {TEL_BEVERAGE_WATER, 8},  {TEL_USER_CUPS, 2},
    {TEL_RINSES, 1},          {TEL_BREW_UNIT_CLEANINGS, 1}, {TEL_SINCE_CLEANING, 2}, {TEL_TO_GO, 1},
    {TEL_ICED, 1},            {TEL_METER, 6},
};

static void publish(sensor::Sensor *s, float value) {
  if (s != nullptr)
    s->publish_state(value);
}
// For values that are read often: only changes are published.
static void publish_change(sensor::Sensor *s, float value) {
  if (s != nullptr && (!s->has_state() || s->get_raw_state() != value))
    s->publish_state(value);
}
static void publish_step(sensor::Sensor *s, float value, float step) {
  if (s != nullptr && (!s->has_state() || std::fabs(s->get_raw_state() - value) >= step))
    s->publish_state(value);
}
static void publish(binary_sensor::BinarySensor *s, bool value) {
  if (s != nullptr)
    s->publish_state(value);
}
static void publish(text_sensor::TextSensor *s, const std::string &value) {
  if (s != nullptr && (!s->has_state() || s->state != value))
    s->publish_state(value);
}
static float percent_of(uint32_t value, float full) { return std::min(100.0f, value * 100.0f / full); }

void publish_select_index(select::Select *sel, size_t index) {
  if (sel == nullptr || index >= sel->size())
    return;
  auto current = sel->active_index();
  if (!sel->has_state() || !current.has_value() || *current != index)
    sel->publish_state(index);
}

void ECAM452::setup() {
  if (this->wlan_pin_ != nullptr)
    this->wlan_pin_->setup();

  this->install_pref_ = global_preferences->make_preference<bool>(0xECA45204);
  if (!this->install_pref_.load(&this->is_install_waiting_))
    this->is_install_waiting_ = false;
  this->display_pref_ = global_preferences->make_preference<uint8_t>(0xECA45206);
  if (!this->display_pref_.load(&this->display_stored_))
    this->display_stored_ = 0;
  this->display_order_.load(this->display_stored_);
  this->display_.set_tag(static_cast<uint8_t>(random_uint32()));
  this->bean_count_pref_ = global_preferences->make_preference<BeanCount>(0xECA45205);
  if (!this->bean_count_pref_.load(&this->bean_count_)) {
    // Before, the thickness of the pucks was counted, with 0.237 g for each edge.
    auto old = global_preferences->make_preference<BeanCount>(0xECA45203);
    if (!old.load(&this->bean_count_))
      this->bean_count_ = {};
    this->bean_count_.used = this->bean_count_.used * 237 / 100;
    this->bean_count_.known = false;
  }
  this->publish_beans_();
  publish(this->wifi_state_text_sensor_, this->wlan_disabled_ ? "Disabled" : "Enabled");
  publish(this->last_request_text_sensor_, "None");

  // The hello tells a start of the power board that was too short to be noticed.
  this->set_interval("beans", BEANS_INTERVAL_MS, [this] {
    this->send_beans_();
    if (!this->is_silent_ && !this->is_installing())
      this->say_hello_();
  });
}

void ECAM452::dump_config() {
  ESP_LOGCONFIG(TAG, "ECAM452:");
  LOG_PIN("  WLAN-disable pin: ", this->wlan_pin_);
}

void ECAM452::loop() {
  if (this->is_installing()) {
    this->run_install_();
    return;
  }
  this->read_uart_();
  this->watch_link_();
  this->update_wlan_pin_();
  if (this->has_state_ && this->is_stale_ && millis() - this->changed_ms_ >= SETTLE_MS) {
    this->is_stale_ = false;
    this->read_parameters_();
  }
  this->run_requests_();
  this->run_display_();
}

void ECAM452::read_uart_() {
  uint8_t b;
  Packet packet;
  while (this->available() && this->read_byte(&b)) {
    uint8_t kind, number, state;
    if (this->is_silent_ && this->answers_.receive(b, kind, number, state) && kind == 'H')
      this->is_empty_ = (state & LOADER_WHOLE) == 0;
    if (this->parser_.receive(b, packet))
      this->on_packet_(packet);
  }
}

// The power board raises the EN-Pin while the radio is off in the settings. React to the rising edge at once, but
// hold the state for a while after it drops so a short pulse is not missed.
void ECAM452::update_wlan_pin_() {
  if (this->wlan_pin_ == nullptr)
    return;
  const uint32_t now = millis();
  if (this->wlan_pin_->digital_read()) {
    this->wlan_last_high_ms_ = now;
    if (!this->wlan_disabled_) {
      ESP_LOGW(TAG, "EN-Pin went HIGH");
      this->set_wlan_disabled(true);
    }
  } else if (this->wlan_disabled_ && now - this->wlan_last_high_ms_ >= WLAN_OFF_HOLD_MS) {
    ESP_LOGW(TAG, "EN-Pin went LOW");
    this->set_wlan_disabled(false);
  }
}

void ECAM452::set_wlan_disabled(bool disabled) {
  this->wlan_disabled_ = disabled;
  publish(this->wifi_state_text_sensor_, disabled ? "Disabled" : "Enabled");
}

// ---------------------------------------------------------------------------
// TX
// ---------------------------------------------------------------------------

// Whether a request starts a drink.
bool ECAM452::is_brew(const Request &request) {
  return request.kind == Kind::COMMAND && request.content.size() >= 2 && request.content[1] == ACTION_START_CHECKED;
}

uint8_t ECAM452::send_(Kind kind, const std::vector<uint8_t> &content) {
  this->tag_ = this->tag_ == 0xff ? 1 : this->tag_ + 1;  // 0 is that of the messages
  const std::vector<uint8_t> bytes = encode_packet({static_cast<uint8_t>(kind), this->tag_, content});
  this->write_array(bytes.data(), bytes.size());
  return this->tag_;
}

// Whether `next` makes `waiting` superfluous: the same question, or another value for the same thing.
static bool replaces(Kind kind, const std::vector<uint8_t> &next, const std::vector<uint8_t> &waiting) {
  if (kind == Kind::BEANS || next == waiting)
    return true;
  if (kind == Kind::WRITE)
    return next[0] == waiting[0] && next[1] == waiting[1];
  return false;
}

// What the user presses goes first.
void ECAM452::ask_(Kind kind, std::vector<uint8_t> content, Rank rank) {
  // Nobody listens.
  if (this->is_installing() || this->is_silent_) {
    if (rank == Rank::URGENT)
      this->tell_request("Failed: the machine does not answer");
    return;
  }
  // The first one may be sent already.
  const size_t sent = this->request_tries_ > 0 ? 1 : 0;
  if (rank != Rank::URGENT) {
    for (size_t i = sent; i < this->requests_.size(); i++) {
      if (this->requests_[i].kind == kind && replaces(kind, content, this->requests_[i].content)) {
        this->requests_.erase(this->requests_.begin() + i);
        break;
      }
    }
  }
  if (this->requests_.size() >= REQUESTS_MAX) {
    ESP_LOGW(TAG, "Too many requests, dropping one of kind %u", static_cast<unsigned>(kind));
    return;
  }
  size_t place = sent;
  while (place < this->requests_.size() && this->requests_[place].rank <= rank)
    place++;
  this->requests_.insert(this->requests_.begin() + place, {kind, std::move(content), rank});
}

void ECAM452::run_requests_() {
  if (this->requests_.empty())
    return;
  const Request &request = this->requests_.front();
  if (this->request_tries_ > 0 && millis() - this->last_request_ms_ < ANSWER_MS)
    return;
  // A drink is not asked for twice: only the answer may be lost.
  if (this->request_tries_ >= (is_brew(request) ? 1 : REQUEST_TRIES)) {
    ESP_LOGW(TAG, "No answer to a request of kind %u", static_cast<unsigned>(request.kind));
    if (request.rank == Rank::URGENT)
      this->tell_request("Failed: the machine does not answer");
    this->end_request_();
    return;
  }
  this->request_tries_++;
  this->last_request_ms_ = millis();
  this->request_tag_ = this->send_(request.kind, request.content);
}

void ECAM452::end_request_() {
  this->requests_.pop_front();
  this->request_tries_ = 0;
}

void ECAM452::write_setting_(uint16_t addr, uint32_t value) {
  this->ask_(Kind::WRITE, {(uint8_t) addr, (uint8_t) (addr >> 8), (uint8_t) value, (uint8_t) (value >> 8),
                           (uint8_t) (value >> 16), (uint8_t) (value >> 24)});
}

void ECAM452::set_user_conf_bit_(uint32_t bit, bool on) {
  if (!this->user_conf_known_) {
    ESP_LOGW(TAG, "Setting not changed: the machine has not reported its settings yet");
    this->read_values_(ADDR_TEMPERATURE, 3);
    return;
  }
  if (on) {
    this->user_conf_ |= bit;
  } else {
    this->user_conf_ &= ~bit;
  }
  this->write_setting_(ADDR_USER_CONF, this->user_conf_);
}

void ECAM452::set_pin(uint32_t pin) { this->write_setting_(ADDR_PIN, pin); }

// ---------------------------------------------------------------------------
// Brewing
// ---------------------------------------------------------------------------

void ECAM452::brew(uint8_t drink_id) {
  const Drink *drink = find_drink(drink_id);
  if (drink == nullptr) {
    ESP_LOGW(TAG, "Unknown drink id 0x%02x", drink_id);
    return;
  }
  const std::string name = drink->name;
  if (this->is_installing() || this->is_installing_display()) {
    this->tell_request(name + " refused: an installation runs");
    return;
  }
  if (this->messages_ != PROTOCOL_VERSION) {
    this->tell_request(name + (this->messages_ == 0 ? " refused: the machine does not answer"
                                                    : " refused: update the power board first"));
    return;
  }
  // Refuse up front what the power board would refuse anyway.
  const MachineState &m = this->state_;
  if (m.tank_missing || m.container_missing || m.water_empty() || m.grounds_full()) {
    this->tell_request(name + " refused: " +
                       (m.tank_missing        ? "water tank missing"
                        : m.container_missing ? "grounds container missing"
                        : m.water_empty()     ? "water empty"
                                              : "grounds container full"));
    return;
  }
  const uint8_t accessory = drink->accessory();
  if (accessory != ACC_ANY && m.accessory != accessory) {
    this->tell_request(name + " refused: needs " + accessory_name(accessory) + ", attached: " +
                       accessory_name(m.accessory));
    return;
  }
  if (accessory == ACC_HOT_MILK && m.milk_clean_required()) {
    this->tell_request(name + " refused: milk carafe needs cleaning");
    return;
  }

  const bool standby = m.is_standby();
  if (!m.is_ready_to_brew() && !standby && m.op_type != STATE_TURNING_ON) {
    this->tell_request(name + " refused: the machine is busy (" + state_name(m) + ")");
    return;
  }
  this->active_brew_id_ = drink_id;
  this->brew_seen_dispensing_ = false;
  this->pending_brew_id_ = 0;
  if (m.is_ready_to_brew()) {
    this->tell_request(name + " sent");
    this->send_drink_(drink_id);
    return;
  }
  // The recipe follows as soon as the machine is ready.
  this->tell_request(name + " waits until the machine is ready");
  if (standby)
    this->power_on();
  this->pending_brew_id_ = drink_id;
  this->pending_since_ms_ = millis();
}

void ECAM452::cancel() {
  this->pending_brew_id_ = 0;
  // A drink that was not sent yet is only forgotten.
  for (size_t i = this->request_tries_ > 0 ? 1 : 0; i < this->requests_.size(); i++) {
    if (is_brew(this->requests_[i])) {
      this->requests_.erase(this->requests_.begin() + i);
      this->active_brew_id_ = 0;
      return;
    }
  }
  const Drink *drink = find_drink(this->active_brew_id_);
  if (drink == nullptr && !this->state_.is_dispensing()) {
    this->tell_request("Cancel refused: no drink runs");
    return;
  }
  this->ask_(Kind::COMMAND, stop_content(drink == nullptr ? 0 : drink->code), Rank::URGENT);
}

void ECAM452::power_on() {
  // The display has no firmware to show anything.
  if (this->is_installing_display()) {
    this->tell_request("Power refused: the display gets its firmware");
    return;
  }
  this->ask_(Kind::POWER, {1}, Rank::URGENT);
}

void ECAM452::tell_request(const std::string &text) {
  ESP_LOGI(TAG, "%s", text.c_str());
  publish(this->last_request_text_sensor_, text);
  this->set_timeout("request", REQUEST_SHOWN_MS, [this] { publish(this->last_request_text_sensor_, "None"); });
}

void ECAM452::power_toggle() {
  if (this->state_.is_standby()) {
    this->power_on();
  } else {
    this->power_off();
  }
}

void ECAM452::send_drink_(uint8_t drink_id) {
  if (const Drink *drink = find_drink(drink_id))
    this->ask_(Kind::COMMAND, start_content(*drink), Rank::URGENT);
}

// Send the recipe that waits for the machine once it is ready.
void ECAM452::update_pending_brew_() {
  if (this->pending_brew_id_ == 0)
    return;
  if (this->state_.is_ready_to_brew()) {
    this->tell_request(std::string(find_drink(this->pending_brew_id_)->name) + " sent");
    this->send_drink_(this->pending_brew_id_);
    this->pending_brew_id_ = 0;
  } else if (millis() - this->pending_since_ms_ >= WAKE_TIMEOUT_MS) {
    this->tell_request(std::string(find_drink(this->pending_brew_id_)->name) + " given up: the machine did not get ready");
    this->pending_brew_id_ = 0;
    this->active_brew_id_ = 0;
  }
}

// ---------------------------------------------------------------------------
// Polling
// ---------------------------------------------------------------------------

void ECAM452::read_parameters_() {
  for (const auto &block : PARAMETERS)
    this->read_values_(block.first, block.count);
}

// ---------------------------------------------------------------------------
// RX
// ---------------------------------------------------------------------------

void ECAM452::on_packet_(const Packet &packet) {
  this->last_packet_ms_ = millis();
  if (this->is_silent_) {
    this->is_silent_ = false;
    this->is_empty_ = false;
    this->last_hello_ms_ = millis() - HELLO_MS;
    // The machine may have started anew, and the parameters may be others.
    this->is_stale_ = true;
    this->changed_ms_ = millis();
  }
  const std::vector<uint8_t> &content = packet.content;
  if (packet.kind == KIND_STATE) {
    MachineState state;
    if (parse_state(content, state))
      this->on_state_(state);
  } else if (packet.kind == KIND_NOTICE) {
    ESP_LOGD(TAG, "The display sent a message of %u bytes", static_cast<unsigned>(content.size()));
  } else if (packet.kind == (static_cast<uint8_t>(Kind::DISPLAY) | ANSWER)) {
    this->display_.receive(packet.tag, content.data(), content.size(), millis());
  } else if (packet.kind == (static_cast<uint8_t>(Kind::HELLO) | ANSWER)) {
    this->on_hello_(content);
  } else if (packet.kind == (static_cast<uint8_t>(Kind::RESTART) | ANSWER)) {
    this->on_restart_(content);
  } else if (this->request_tries_ > 0 && !this->requests_.empty() && packet.tag == this->request_tag_ &&
             packet.kind == (static_cast<uint8_t>(this->requests_.front().kind) | ANSWER)) {
    const Request request = this->requests_.front();
    this->end_request_();
    this->on_answer_(request, content);
  }
}

void ECAM452::on_answer_(const Request &request, const std::vector<uint8_t> &content) {
  switch (request.kind) {
    case Kind::READ: {
      std::vector<uint32_t> values;
      for (size_t i = 2; i + 4 <= content.size(); i += 4)
        values.push_back(le32(content.data() + i));
      if (!values.empty())
        this->on_values_(le16(content.data()), values);
      return;
    }
    case Kind::COMMAND:
      this->on_command_(request, content);
      return;
    default:
      break;
  }
  if (content.empty() || content.back() == static_cast<uint8_t>(Outcome::DONE))
    return;
  if (request.kind == Kind::POWER) {
    this->tell_request(std::string("Power refused: ") + ALLOW);
  } else {
    ESP_LOGW(TAG, "Request of kind %u refused", static_cast<unsigned>(request.kind));
  }
}

// [outcome] [action] [errors of the recipe]
void ECAM452::on_command_(const Request &request, const std::vector<uint8_t> &content) {
  const bool is_start = is_brew(request);
  const bool is_done = !content.empty() && content[0] == static_cast<uint8_t>(Outcome::DONE);
  if (!is_done) {
    this->tell_request(std::string(is_start ? "Drink" : "Cancel") + " refused: " + ALLOW);
  } else if (is_start && content.size() >= 3) {
    const std::string reason = recipe_error_text(content[2]);
    if (reason.empty())
      return;
    this->tell_request("Drink refused: " + reason);
  }
  if (is_done || is_start) {
    this->active_brew_id_ = 0;
    this->brew_seen_dispensing_ = false;
  }
}

void ECAM452::on_state_(const MachineState &p) {
  // A drink that waits for beans tells that the hopper is empty, whatever was counted.
  if (p.has(ALARM_NO_COFFEE) && !this->state_.has(ALARM_NO_COFFEE)) {
    this->bean_count_.empty = true;
    this->bean_count_pref_.save(&this->bean_count_);
    this->publish_beans_();
  }
  if (this->has_state_ && p.digest != this->state_.digest) {
    this->is_stale_ = true;
    this->changed_ms_ = millis();
  }
  this->time_extraction_(p);
  this->state_ = p;
  if (!this->has_state_) {
    this->has_state_ = true;
    this->send_beans_();
  }

  const uint32_t sig = encode_uint32(p.accessory, p.op_type, p.sub_state, p.progress);
  if (sig != this->last_state_sig_) {
    this->last_state_sig_ = sig;
    ESP_LOGD(TAG, "State acc=%02x op=%02x sub=%02x prog=%u ready=%d alarms=%08x", p.accessory, p.op_type, p.sub_state,
             p.progress, p.is_ready_to_brew(), (unsigned) p.alarms);
  }

  this->update_pending_brew_();

  // Forget the cancel target once its brew has dispensed and finished.
  const bool dispensing = p.is_dispensing();
  if (this->active_brew_id_ != 0 && this->pending_brew_id_ == 0) {
    if (dispensing) {
      this->brew_seen_dispensing_ = true;
    } else if (this->brew_seen_dispensing_) {
      this->brew_seen_dispensing_ = false;
      this->active_brew_id_ = 0;
    }
  }

  publish(this->machine_state_text_sensor_, state_name(p));
  publish(this->accessory_text_sensor_, accessory_name(p.accessory));
  publish(this->brew_phase_text_sensor_, phase_name(p));
  publish(this->waiting_for_text_sensor_, question_text(p.question));
  publish(this->waiting_binary_sensor_, p.question != 0);
  // The machine has the last word, so that a refused command jumps back.
  if (this->power_switch_ != nullptr)
    this->power_switch_->publish_state(p.is_on());
  // The raw progress byte reads 100 in standby, so only report it while dispensing.
  publish_change(this->brew_progress_sensor_, dispensing ? p.progress : 0);
  publish(this->brewing_binary_sensor_, dispensing);
  publish(this->ready_binary_sensor_, p.is_ready_to_brew());
  publish(this->tank_missing_binary_sensor_, p.tank_missing);
  publish(this->container_missing_binary_sensor_, p.container_missing);
  publish(this->water_empty_binary_sensor_, p.water_empty());
  publish(this->water_above_mark_binary_sensor_, p.water_above_mark);
  publish(this->grounds_full_binary_sensor_, p.grounds_full());
  publish(this->milk_clean_binary_sensor_, p.milk_clean_required());
  publish(this->descale_due_binary_sensor_, p.has(ALARM_DESCALE));
  publish(this->filter_due_binary_sensor_, p.has(ALARM_FILTER));
  publish(this->beans_empty_binary_sensor_, p.has(ALARM_NO_COFFEE));
  publish(this->fault_binary_sensor_, p.has(ALARMS_FAULT));
  publish(this->warnings_text_sensor_, alarm_text(p.alarms, p.container_missing));
  publish(this->last_fault_text_sensor_, fault_text(p.fault));

  if (this->water_level_text_sensor_ != nullptr) {
    const char *level = p.tank_missing       ? "Tank missing"
                        : p.water_empty()    ? "Empty"
                        : p.water_above_mark ? "Above level 1"
                                             : "Below level 1";
    publish(this->water_level_text_sensor_, level);
  }

  // The short pulses of the ready machine would fill the history.
  const uint8_t level = p.heater_level < HEATER_LEAST ? 0 : p.heater_level;
  publish(this->heater_binary_sensor_, level > 0);
  publish(this->pump_binary_sensor_, p.pump);
  publish(this->grinder_binary_sensor_, p.grinder);
  publish(this->brew_unit_motor_binary_sensor_, p.motor_up || p.motor_home);
  publish(this->boiler_valve_binary_sensor_, p.valve_boiler);
  publish(this->outlet_valve_binary_sensor_, p.valve_outlet);

  // Half a degree, so that the noise of the sensor does not fill the history.
  publish_step(this->boiler_temperature_sensor_, p.boiler, 0.5f);
  publish_change(this->boiler_target_sensor_, std::round(p.target));
  publish_change(this->heater_level_sensor_, level);
  publish_change(this->heater_power_sensor_, level > 0 ? std::round(p.heater_power()) : 0);
  publish_change(this->mains_voltage_sensor_, p.voltage);
  publish_change(this->mains_frequency_sensor_, p.frequency);
  publish_change(this->brew_unit_position_sensor_, p.position);
  publish_change(this->water_flow_sensor_, p.flow);
  publish_change(this->dispensed_water_sensor_, p.volume);
  publish_change(this->water_left_sensor_, p.water_left);
  publish_change(this->puck_thickness_sensor_, p.puck);
  publish_change(this->puck_thickness_wanted_sensor_, p.puck_wanted);
  publish_change(this->last_dose_sensor_, std::round(p.puck * GRAMS_PER_EDGE * 10.0f) / 10.0f);
  // In minutes, so that it does not change with every state.
  publish_change(this->until_off_sensor_, std::ceil(p.until_off / 60.0f));
}

// The seconds in which the main water of a coffee flows, with its pauses.
void ECAM452::time_extraction_(const MachineState &next) {
  const bool is_extracting = next.op_type == STATE_COFFEE && next.sub_state == PHASE_EXTRACTION;
  if (is_extracting && this->extraction_ms_ == 0) {
    this->extraction_ms_ = std::max<uint32_t>(millis(), 1);
  } else if (!is_extracting && this->extraction_ms_ != 0) {
    publish(this->last_extraction_time_sensor_, std::round((millis() - this->extraction_ms_) / 100.0f) / 10.0f);
    this->extraction_ms_ = 0;
  }
}

// The power board counts the coffee from the grinder, also that which was thrown away.
void ECAM452::count_beans_(uint32_t ground) {
  BeanCount &count = this->bean_count_;
  if (count.known && ground == count.ground)
    return;
  // A lower counter is that of a new or restored EEPROM.
  if (count.known && ground > count.ground) {
    const uint32_t added = ground - count.ground;
    // Coffee after an empty hopper: somebody has filled it up.
    if (count.empty && added >= GROUND_MIN) {
      count.empty = false;
      count.used = 0;
    }
    count.used += added;
  }
  count.ground = ground;
  count.known = true;
  this->bean_count_pref_.save(&count);
  this->publish_beans_();
}

void ECAM452::beans_refilled() {
  this->bean_count_.used = 0;
  this->bean_count_.empty = false;
  this->bean_count_pref_.save(&this->bean_count_);
  this->publish_beans_();
  this->send_beans_();
}

float ECAM452::beans_left_() const {
  if (this->bean_count_.empty)
    return 0.0f;
  return std::max(0.0f, std::round(this->bean_capacity_ - this->bean_count_.used / 10.0f));
}

void ECAM452::publish_beans_() {
  publish_change(this->beans_left_sensor_, this->beans_left_());
  publish(this->beans_low_binary_sensor_, this->beans_left_() < BEANS_LOW_GRAMS);
}

// The power board forgets it after two minutes.
void ECAM452::send_beans_() {
  const uint8_t low = this->beans_left_() < BEANS_LOW_GRAMS ? 1 : 0;
  this->ask_(Kind::BEANS, {low});
}

void ECAM452::on_values_(uint16_t first, const std::vector<uint32_t> &values) {
  auto word = [&](size_t i) -> uint32_t { return i < values.size() ? values[i] : 0; };
  switch (first) {
    case ADDR_TEMPERATURE:
      publish_select_index(this->temperature_select_, word(0));
      publish_select_index(this->auto_off_select_, word(1));
      break;
    case ADDR_WATER_HARDNESS:
      publish_select_index(this->water_hardness_select_, word(0));
      break;
    case TEL_DESCALE:
      publish_change(this->descale_level_sensor_, word(0));
      break;
    case TEL_GROUNDS_PERCENT:
      publish_change(this->grounds_level_sensor_, word(0));
      break;
    case TEL_FILTER:
      publish_change(this->filter_replacements_sensor_, word(0));
      // The machine wants a new filter after 100000 pulses.
      publish_change(this->filter_level_sensor_, std::min(100.0f, word(1) / 1000.0f));
      break;
    case TEL_DESCALE_WATER:
      publish_change(this->descale_cycles_sensor_, word(0));
      publish_change(this->total_water_sensor_, word(1) * ML_PER_PULSE_TOTAL / 1000.0f);  // litres
      break;
    case TEL_SCALE:  // word 0 is the limescale counter, shown in % by TEL_DESCALE
      publish_change(this->grounds_bin_level_sensor_, percent_of(word(1), GROUNDS_FULL));
      break;
    case TEL_MILK_CLEANINGS:  // followed by TEL_DRINKS_OVERDUE
      publish_change(this->milk_cleanings_sensor_, word(0));
      publish_change(this->drinks_overdue_sensor_, word(1));
      break;
    case TEL_BEVERAGE_WATER:
      publish_change(this->black_coffee_water_sensor_, std::round(word(2) * ML_PER_PULSE));
      publish_change(this->milk_coffee_water_sensor_, std::round(word(3) * ML_PER_PULSE));
      publish_change(this->steam_water_sensor_, std::round(word(4) * ML_PER_STEAM_PULSE));
      break;
    case TEL_COUNT_COFFEE:
      publish_change(this->total_drinks_sensor_, word(0) + word(1) + word(2) + word(3));
      publish_change(this->total_milk_drinks_sensor_, word(1));
      publish_change(this->total_black_coffee_sensor_, word(4));
      publish_change(this->total_espresso_sensor_, word(5));
      publish_change(this->total_coffee_sensor_, word(6));
      publish_change(this->total_long_coffee_sensor_, word(7));
      publish_change(this->total_doppio_sensor_, word(8));
      publish_change(this->total_americano_sensor_, word(9));
      break;
    case TEL_COUNT_MILK:
      publish_change(this->total_cappuccino_sensor_, word(0));
      publish_change(this->total_latte_sensor_, word(1));
      publish_change(this->total_caffelatte_sensor_, word(2));
      publish_change(this->total_flat_white_sensor_, word(3));
      publish_change(this->total_espresso_macchiato_sensor_, word(4));
      publish_change(this->total_hot_milk_sensor_, word(5));
      publish_change(this->total_cappuccino_doppio_sensor_, word(6));
      break;
    case TEL_COUNT_WATER:
      publish_change(this->total_hot_water_sensor_, word(1));
      break;
    case TEL_COUNT_TEA:
      publish_change(this->total_tea_sensor_, word(0));
      break;
    case TEL_USER_CUPS:
      publish_change(this->cups_user_1_sensor_, word(0));
      publish_change(this->cups_other_users_sensor_, word(1));
      break;
    case TEL_RINSES:
      publish_change(this->rinses_sensor_, word(0));
      break;
    case TEL_BREW_UNIT_CLEANINGS:
      publish_change(this->brew_unit_cleanings_sensor_, word(0));
      break;
    case TEL_SINCE_CLEANING:  // hot, cold
      publish_change(this->brews_since_cleaning_sensor_, word(0) + word(1));
      break;
    case TEL_TO_GO:
      publish_change(this->total_to_go_sensor_, word(0));
      break;
    case TEL_ICED:
      publish_change(this->total_iced_sensor_, word(0));
      break;
    case TEL_METER:
      publish_change(this->total_energy_sensor_, word(0) / 1000.0f);
      publish_change(this->total_beans_sensor_, word(1) / 10000.0f);
      this->count_beans_(word(1));
      publish_change(this->operating_time_sensor_, word(2) / 60.0f);
      publish_change(this->switch_ons_sensor_, word(3));
      publish_change(this->rinse_water_sensor_, word(4) * ML_PER_PULSE_TOTAL / 1000.0f);
      publish_change(this->total_cold_brew_sensor_, word(5));
      break;
    case TEL_SERIAL: {  // 19 ASCII bytes, the first one of each value first
      std::string serial;
      for (const uint32_t value : values) {
        for (int shift = 24; shift >= 0; shift -= 8)
          serial += (char) (value >> shift);
      }
      serial.resize(std::min<size_t>(serial.size(), 19));
      while (!serial.empty() && (serial.back() == '\0' || serial.back() == ' '))
        serial.pop_back();
      publish(this->serial_text_sensor_, serial);
      break;
    }
  }
  if (first == ADDR_TEMPERATURE && values.size() >= 3) {
    this->user_conf_ = word(2);
    this->user_conf_known_ = true;
    if (this->energy_saving_switch_ != nullptr)
      this->energy_saving_switch_->publish_state(this->user_conf_ & USER_CONF_ENERGY_SAVING);
    if (this->beep_switch_ != nullptr)
      this->beep_switch_->publish_state(this->user_conf_ & USER_CONF_BEEP);
  }
}

// ---------------------------------------------------------------------------
// Firmware of the power board
// ---------------------------------------------------------------------------

bool ECAM452::install(const uint8_t *file, size_t length) {
  if (this->is_installing() || length <= FILE_HEAD)
    return false;
  if (this->is_installing_display()) {
    this->tell_request("Update refused: the display gets its firmware");
    return false;
  }
  if (!this->is_silent_ && !this->state_.is_standby()) {
    this->tell_request("Update refused: turn the machine off first");
    return false;
  }
  ESP_LOGI(TAG, "Installing a firmware on the power board");
  this->file_ = file;
  this->file_length_ = length;
  this->requests_.clear();
  this->request_tries_ = 0;
  this->pending_brew_id_ = 0;
  this->parser_.reset();
  this->firmware_.clear();
  this->messages_ = 0;
  // Each installation without a firmware needs a new answer of the loader.
  this->is_empty_ = false;
  // A power board without a firmware is in its loader already.
  this->restarts_left_ = this->is_silent_ ? 0 : RESTARTS;
  this->remember_install_(this->is_silent_);
  if (this->is_silent_) {
    this->write_array(OLD_RESTART, sizeof(OLD_RESTART));
    this->begin_install_(Install::RUNNING, REPLUG_MS);
  } else {
    this->begin_install_(Install::RESTARTING, 0);
  }
  this->is_silent_ = true;
  return true;
}

// The plug of the machine is that of this ESP32, too, so the installation goes on after its start.
void ECAM452::remember_install_(bool is_waiting) {
  if (this->is_install_waiting_ == is_waiting)
    return;
  this->is_install_waiting_ = is_waiting;
  this->install_pref_.save(&this->is_install_waiting_);
  global_preferences->sync();
}

void ECAM452::begin_install_(Install step, uint32_t patience) {
  this->install_ = step;
  this->install_tries_ = 0;
  if (step == Install::RUNNING)
    this->installer_.begin(this->file_, this->file_length_, patience, millis());
}

void ECAM452::run_install_() {
  const uint32_t now = millis();
  if (this->install_ == Install::RUNNING) {
    uint8_t b;
    while (this->available() && this->read_byte(&b))
      this->installer_.receive(b, now);
    const std::vector<uint8_t> frame = this->installer_.poll(now);
    if (!frame.empty())
      this->write_array(frame);
    switch (this->installer_.state()) {
      case Installer::State::DONE:
        this->end_install_(nullptr);
        break;
      case Installer::State::ABSENT:
        // This ESP was busy while the loader listened.
        if (this->restarts_left_ > 0) {
          this->restarts_left_--;
          this->begin_install_(Install::RESTARTING, 0);
          break;
        }
        this->end_install_("the loader does not answer. If that repeats, it is missing and needs a probe once");
        break;
      case Installer::State::FAILED:
        this->end_install_("the loader does not take the firmware");
        break;
      case Installer::State::UNSURE:
        this->begin_install_(Install::STARTING, 0);
        break;
      case Installer::State::FOREIGN:
        ESP_LOGE(TAG, "The loader has version %u of its messages", this->installer_.loader_version());
        this->end_install_("this component does not know the loader");
        break;
      default:
        break;
    }
    return;
  }
  // The answer changes the step, see on_restart_() and on_hello_().
  this->read_uart_();
  if (this->install_ == Install::NONE || this->install_ == Install::RUNNING)
    return;
  if (this->install_tries_ > 0 && now - this->last_install_ms_ < INSTALL_STEP_MS)
    return;
  const bool is_starting = this->install_ == Install::STARTING;
  if (is_starting && this->install_tries_ >= CHECK_TRIES) {
    this->end_install_("neither the loader nor the firmware answers after the seal");
    return;
  }
  if (!is_starting && this->install_tries_ >= INSTALL_TRIES) {
    ESP_LOGW(TAG, "The power board does not restart: pull the plug and put it in again within %u s",
             (unsigned) (REPLUG_MS / 1000));
    this->restarts_left_ = 0;
    this->remember_install_(true);
    this->begin_install_(Install::RUNNING, REPLUG_MS);
    return;
  }
  this->install_tries_++;
  this->last_install_ms_ = now;
  if (is_starting) {
    this->say_hello_();
  } else {
    this->send_(Kind::RESTART, {0xb0, 0x07});
  }
}

void ECAM452::end_install_(const char *error) {
  this->remember_install_(false);
  if (error == nullptr) {
    ESP_LOGI(TAG, "The firmware is sent, the power board starts it");
  } else {
    ESP_LOGE(TAG, "Installation failed: %s", error);
  }
  this->install_ = Install::NONE;
  this->installer_.end();
  this->parser_.reset();
  this->last_look_ms_ = millis();
  // The machine starts anew.
  this->is_silent_ = true;
  this->has_state_ = false;
}

void ECAM452::say_hello_() { this->send_(Kind::HELLO, {}); }

// [version of the messages] [major] [minor] [patch] [cause of the reset]
void ECAM452::on_hello_(const std::vector<uint8_t> &content) {
  if (content.size() < 5)
    return;
  // Only a whole firmware answers.
  if (this->install_ == Install::STARTING)
    this->end_install_(nullptr);
  char version[16];
  snprintf(version, sizeof(version), "%u.%u.%u", content[1], content[2], content[3]);
  if (this->firmware_ != version)
    ESP_LOGI(TAG, "Firmware of the power board: %s", version);
  if (content[0] != PROTOCOL_VERSION)
    ESP_LOGE(TAG, "The power board has version %u of the messages instead of %u: update it", content[0],
             PROTOCOL_VERSION);
  this->firmware_ = version;
  this->messages_ = content[0];
  publish(this->reset_cause_text_sensor_, reset_text(content[4]));
}

void ECAM452::on_restart_(const std::vector<uint8_t> &content) {
  if (this->install_ != Install::RESTARTING || content.empty())
    return;
  if (content[0] == static_cast<uint8_t>(Outcome::DONE)) {
    this->begin_install_(Install::RUNNING, RESTART_MS);
  } else {
    this->end_install_("the machine is not in standby, or still stores its settings");
  }
}

// A silent power board may be in its loader without a firmware.
void ECAM452::watch_link_() {
  const uint32_t now = millis();
  if (!this->is_silent_ && now - this->last_packet_ms_ >= SILENT_MS) {
    ESP_LOGW(TAG, "The power board does not answer");
    this->is_silent_ = true;
    this->has_state_ = false;
    this->requests_.clear();
    this->request_tries_ = 0;
    this->firmware_.clear();
    this->messages_ = 0;
    this->last_look_ms_ = now;
  }
  if (this->firmware_.empty() && now - this->last_hello_ms_ >= HELLO_MS) {
    this->last_hello_ms_ = now;
    this->say_hello_();
  }
  if (!this->is_silent_ || now - this->last_look_ms_ < LOOK_MS)
    return;
  this->last_look_ms_ = now;
  this->write_array(Installer::frame('H', 0, {}));
}

// ---------------------------------------------------------------------------
// Firmware of the display board
// ---------------------------------------------------------------------------

bool ECAM452::may_ask_display_() const {
  return !this->is_installing() && !this->is_silent_ && this->has_state_ && this->messages_ == PROTOCOL_VERSION;
}

bool ECAM452::install_display(const uint8_t *file, size_t length) {
  if (this->is_installing_display() || length <= DISPLAY_FILE_HEAD)
    return false;
  const char *reason = nullptr;
  if (this->is_installing() || this->is_install_waiting()) {
    reason = "the power board gets its firmware";
  } else if (this->is_silent_ || !this->has_state_ || this->messages_ == 0) {
    reason = "the machine does not answer";
  } else if (this->messages_ != PROTOCOL_VERSION) {
    reason = "update the power board first";
  } else if (!this->state_.is_standby() && !this->display_.is_empty()) {
    reason = "turn the machine off first";
  }
  if (reason != nullptr) {
    this->tell_request(std::string("Display update refused: ") + reason);
    return false;
  }
  ESP_LOGI(TAG, "Installing a firmware on the display board");
  this->display_order_.begin();
  this->begin_display_(file, length);
  return true;
}

void ECAM452::begin_display_(const uint8_t *file, size_t length) {
  this->pending_brew_id_ = 0;
  this->display_.begin(file, length, millis());
  this->fast_loop_.start();
}

bool ECAM452::is_display_waiting() const {
  return !this->is_installing_display() && !this->is_install_waiting() && this->may_ask_display_() &&
         this->display_order_.is_due(this->state_.is_standby() || this->display_.is_empty());
}

bool ECAM452::resume_display(const uint8_t *file, size_t length) {
  if (!this->is_display_waiting() || length <= DISPLAY_FILE_HEAD)
    return false;
  ESP_LOGI(TAG, "Going on with the firmware of the display board");
  this->display_order_.resume();
  this->begin_display_(file, length);
  return true;
}

void ECAM452::remember_display_() {
  if (this->display_stored_ == this->display_order_.resumes())
    return;
  this->display_stored_ = this->display_order_.resumes();
  this->display_pref_.save(&this->display_stored_);
  global_preferences->sync();
}

// The answer of this loop was handled already, so its next block follows at once.
void ECAM452::run_display_() {
  const uint32_t now = millis();
  const std::vector<uint8_t> content =
      this->display_.poll(now, {this->may_ask_display_(), this->has_state_ && this->state_.is_standby()});
  if (!content.empty()) {
    const std::vector<uint8_t> bytes =
        encode_packet({static_cast<uint8_t>(Kind::DISPLAY), this->display_.tag(), content});
    this->write_array(bytes.data(), bytes.size());
  }
  this->display_order_.follow(this->display_.state());
  if (this->display_.state() >= DisplayInstaller::State::DONE)
    this->end_display_();
  // The request goes first, because the loader waits only for a moment.
  this->remember_display_();
}

void ECAM452::end_display_() {
  const char *error = nullptr;
  const DisplayInstaller::State state = this->display_.state();
  this->display_order_.end(state);
  switch (state) {
    case DisplayInstaller::State::DONE:
      break;
    case DisplayInstaller::State::ABSENT:
      error = "the display does not answer";
      break;
    case DisplayInstaller::State::FORBIDDEN:
      error = "the machine is not in standby";
      break;
    case DisplayInstaller::State::STUCK:
      error = "the display does not restart";
      break;
    case DisplayInstaller::State::FAILED:
      error = "the loader of the display does not take the firmware";
      break;
    case DisplayInstaller::State::REJECTED:
      error = "the new firmware of the display does not run";
      break;
    case DisplayInstaller::State::FOREIGN:
      error = "this component does not know the loader of the display";
      break;
    default:
      error = "the display does not answer after its start";
      break;
  }
  this->fast_loop_.stop();
  this->display_.end(millis());
  if (this->display_order_.resumes() == 0) {
    this->tell_request(error == nullptr ? "Display update done" : std::string("Display update failed: ") + error);
  } else if (state == DisplayInstaller::State::FORBIDDEN) {
    this->tell_request("Display update waits: turn the machine off");
  } else {
    this->tell_request(std::string("Display update waits: ") + error +
                       ". Pull the plug of the machine and put it in again");
  }
}

}  // namespace esphome::ecam452
