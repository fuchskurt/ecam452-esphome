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
#include <cstring>

#include "esphome/core/log.h"
#ifdef USE_NETWORK
#include "esphome/components/network/util.h"
#endif

namespace esphome::ecam452 {

static const char *const TAG = "ecam452";

static constexpr uint32_t PREPARATION_MS = 600000;  // for the preparation of a program
static constexpr uint32_t REQUEST_SHOWN_MS = 60000;
static constexpr uint32_t WLAN_OFF_HOLD_MS = 3000;  // keep a short EN-Pin pulse visible
// The loader of the display goes on with its firmware after 500 ms, and a question would keep it.
static constexpr uint32_t DISPLAY_LOADER_MS = 1000;
// Home Assistant takes at most 255 characters.
static constexpr size_t TEXT_MAX = 255;

static constexpr uint8_t RESTARTS = 2;          // further restarts if the loader does not answer after one
static constexpr uint32_t RESTART_MS = 3000;    // until the loader answers after a restart
static constexpr uint32_t REPLUG_MS = 30000;    // for pulling the plug of a machine that does not answer
static constexpr uint32_t CHECK_MS = 10000;     // until a new firmware is found after a seal without an answer
static constexpr uint32_t ANNOUNCE_MS = 1000;   // for the display to tell of an update before it begins
static constexpr uint32_t ENDING_MS = 60000;    // in which the display can tell what became of an update
// Waits for the display while an update of this ESP32 stops its loop: at each step, and at the begin and the end.
static constexpr uint32_t STEP_MS = 50;
static constexpr uint32_t LAST_MS = 300;

static const char *const NO_ANSWER = "the machine does not answer";
// Within REPLUG_MS.
static const char *const REPLUG_TEXT = "Update waits: pull the plug of the machine and put it in again within 30 s";

static void publish(sensor::Sensor *s, float value) {
  if (s != nullptr)
    s->publish_state(value);
}
// For values that come often: only changes are published.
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

// What the user can change. A setting is logged as `what` when it gets another value.
static void log_setting(const char *what, bool is_known, const char *value) {
  if (what != nullptr && is_known)
    ESP_LOGI(TAG, "%s: %s", what, value);
}
static void publish(select::Select *s, size_t index, const char *what = nullptr) {
  if (s == nullptr || index >= s->size())
    return;
  const auto current = s->active_index();
  if (s->has_state() && current.has_value() && *current == index)
    return;
  log_setting(what, s->has_state(), s->option_at(index));
  s->publish_state(index);
}
static void publish(switch_::Switch *s, bool value, const char *what = nullptr) {
  if (s == nullptr || (s->has_state() && s->state == value))
    return;
  log_setting(what, s->has_state(), ONOFF(value));
  s->publish_state(value);
}
static void publish(number::Number *s, float value, const char *what = nullptr) {
  if (s == nullptr || (s->has_state() && s->state == value))
    return;
  char text[16];
  snprintf(text, sizeof(text), "%g", value);
  log_setting(what, s->has_state(), text);
  s->publish_state(value);
}
static void publish(text::Text *s, const std::string &value, const char *what) {
  if (s == nullptr || (s->has_state() && s->state == value))
    return;
  log_setting(what, s->has_state(), value.empty() ? "(none)" : value.c_str());
  s->publish_state(value);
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
  this->link_.seek(millis());
  this->display_.set_tag(static_cast<uint8_t>(random_uint32()));
  this->bean_count_pref_ = global_preferences->make_preference<BeanCount>(0xECA45205);
  if (!this->bean_count_pref_.load(&this->bean_count_))
    this->bean_count_ = {};
  this->publish_beans_left_();
  this->publish_recipe_();
#ifdef USE_OTA_STATE_LISTENER
  ota::get_global_ota_callback()->add_global_state_listener(this);
#endif
  publish(this->wifi_state_text_sensor_, this->wlan_disabled_ ? "Disabled" : "Enabled");
  publish(this->last_request_text_sensor_, "None");
}

void ECAM452::dump_config() {
  ESP_LOGCONFIG(TAG, "ECAM452:");
  LOG_PIN("  WLAN-disable pin: ", this->wlan_pin_);
}

void ECAM452::set_drinks(std::initializer_list<const char *> names) {
  std::copy_n(names.begin(), std::min(names.size(), this->drinks_.size()), this->drinks_.begin());
}

void ECAM452::loop() {
  if (this->install_ != Install::NONE) {
    this->run_install_();
    return;
  }
  this->run_link_();
  this->update_wlan_pin_();
  this->update_pending_brew_();
  this->update_pending_program_();
  this->run_display_();
  this->run_announced_();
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
      ESP_LOGI(TAG, "WiFi is off in the settings of the machine");
      this->set_wlan_disabled(true);
    }
  } else if (this->wlan_disabled_ && now - this->wlan_last_high_ms_ >= WLAN_OFF_HOLD_MS) {
    ESP_LOGI(TAG, "WiFi is on in the settings of the machine");
    this->set_wlan_disabled(false);
  }
}

void ECAM452::set_wlan_disabled(bool disabled) {
  this->wlan_disabled_ = disabled;
  publish(this->wifi_state_text_sensor_, disabled ? "Disabled" : "Enabled");
}

// ---------------------------------------------------------------------------
// Connection
// ---------------------------------------------------------------------------

void ECAM452::use_baud_(uint32_t baud) {
  if (this->parent_->get_baud_rate() == baud)
    return;
  this->flush();
  this->parent_->set_baud_rate(baud);
#ifdef USE_ESP32
  this->parent_->load_settings(false);
#endif
}

void ECAM452::run_link_() {
  const uint32_t now = millis();
  uint8_t bytes[128];
  while (const size_t count = std::min(this->available(), sizeof(bytes))) {
    if (!this->read_array(bytes, count))
      break;
    for (size_t i = 0; i < count; i++)
      this->on_event_(this->link_.receive(bytes[i], now));
  }
  // The answer to a restart has given the port to the loader, which has a rate of its own.
  if (this->install_ == Install::RUNNING)
    return;
  const std::vector<uint8_t> out = this->link_.poll(now);
  this->use_baud_(this->link_.baud());
  if (!out.empty())
    this->write_array(out);
  Request failed;
  while (this->link_.take_failed(failed))
    this->on_failed_(failed);
  if (this->link_.is_silent() && !this->is_lost_)
    this->on_lost_();
}

void ECAM452::on_event_(Link::Event event) {
  const Packet &packet = this->link_.packet();
  switch (event) {
    case Link::Event::NONE:
      break;
    case Link::Event::GREETED:
      this->on_greeted_();
      break;
    case Link::Event::STATE: {
      MachineState state;
      if (parse_state(packet.content, state))
        this->on_state_(state);
      break;
    }
    case Link::Event::VALUES:
      this->on_values_(packet.content);
      break;
    case Link::Event::ANSWER:
      this->on_answer_(this->link_.request(), packet.content);
      break;
    case Link::Event::DISPLAY:
      this->on_display_(packet);
      break;
  }
}

// All values come afterwards.
void ECAM452::on_greeted_() {
  const std::string &firmware = this->link_.firmware();
  if (this->is_lost_ || firmware != this->told_firmware_) {
    ESP_LOGI(TAG, "Connected to the power board with firmware %s", firmware.c_str());
    if (!this->link_.is_known())
      ESP_LOGE(TAG, "This component does not know the messages of this firmware: update the power board");
  }
  this->is_lost_ = false;
  this->told_firmware_ = firmware;
  publish(this->reset_cause_text_sensor_, reset_text(this->link_.reset_cause()));
  if (this->install_ == Install::STARTING)
    this->end_install_(nullptr);
  this->has_recipe_ = false;
  this->send_beans_();
  this->display_.look(millis());
  this->talk_.reset(false);
}

void ECAM452::on_lost_() {
  ESP_LOGW(TAG, "The power board does not answer");
  this->is_lost_ = true;
  this->has_state_ = false;
  this->pending_brew_.content.clear();
  this->pending_program_.function = Function::READY;
  publish(this->machine_state_text_sensor_, "not connected");
}

// ---------------------------------------------------------------------------
// Requests
// ---------------------------------------------------------------------------

const char *ECAM452::refusal_() const {
  if (this->is_installing_() || this->is_installing_display_())
    return "an installation runs";
  if (this->link_.messages() == 0)
    return NO_ANSWER;
  return this->link_.is_known() ? nullptr : "update the power board first";
}

bool ECAM452::ask_(Kind kind, std::vector<uint8_t> content, const std::string &name) {
  const char *reason = name.empty() ? nullptr : this->refusal_();
  if (reason == nullptr && !this->is_installing_() && this->link_.ask({kind, std::move(content), name}))
    return true;
  if (!name.empty())
    this->tell_request(name + " refused: " + (reason != nullptr ? reason : NO_ANSWER));
  return false;
}

void ECAM452::on_answer_(const Request &request, const std::vector<uint8_t> &content) {
  const uint8_t outcome = content[0];
  const bool is_done = outcome == static_cast<uint8_t>(Outcome::DONE);
  switch (request.kind) {
    case Kind::RESTART:
      if (this->install_ != Install::RESTARTING)
        return;
      if (is_done) {
        this->has_restarted_ = true;
        this->begin_loader_(RESTART_MS);
      } else {
        this->install_ = Install::NONE;
        this->pause_install_();
      }
      return;
    case Kind::RECIPE: {
      // The user may have chosen another one meanwhile.
      Recipe recipe;
      if (!is_done || !Recipe::parse(content.data() + 1, content.size() - 1, recipe) ||
          recipe.key.bytes() != this->key_.bytes())
        return;
      this->recipe_ = recipe;
      this->has_recipe_ = true;
      this->publish_recipe_();
      return;
    }
    case Kind::SET:
      if (is_done)
        return;
      // The entities show the wish, so get what the power board has.
      this->link_.greet(millis());
      break;
    case Kind::KEEP:
      if (is_done)
        this->ask_recipe_();
      break;
    case Kind::RUN:
      if (!this->pending_brew_.content.empty() &&
          request.content[0] == static_cast<uint8_t>(Function::SWITCH_ON)) {
        if (is_done)
          return;
        this->tell_request(this->pending_brew_.name + " refused: " + outcome_text(outcome));
        this->pending_brew_.content.clear();
        return;
      }
      break;
    case Kind::ACT:
    case Kind::BREW:
      break;
    default:
      return;
  }
  this->tell_request(request.name + (is_done ? " accepted" : std::string(" refused: ") + outcome_text(outcome)));
}

void ECAM452::on_failed_(const Request &request) {
  if (request.kind == Kind::RESTART) {
    // Only the answer may be lost.
    if (this->install_ == Install::RESTARTING)
      this->begin_loader_(RESTART_MS);
    return;
  }
  if (!request.name.empty())
    this->tell_request(request.name + " failed: " + NO_ANSWER);
  if (request.kind == Kind::SET && !this->link_.is_silent())
    this->link_.greet(millis());
}

void ECAM452::tell_request(const std::string &text) {
  ESP_LOGI(TAG, "%s", text.c_str());
  publish(this->last_request_text_sensor_, text);
  this->set_timeout("request", REQUEST_SHOWN_MS, [this] { publish(this->last_request_text_sensor_, "None"); });
}

// ---------------------------------------------------------------------------
// Drinks and programs
// ---------------------------------------------------------------------------

const char *ECAM452::drink_name_(uint8_t drink) const {
  const char *name = drink >= 1 && drink <= DRINKS ? this->drinks_[drink - 1] : nullptr;
  return name == nullptr ? "None" : name;
}

void ECAM452::brew(uint8_t drink, uint8_t size) {
  this->brew_(Key{drink, this->profile_(), size}.bytes(), drink);
}

void ECAM452::brew_shown_recipe() {
  if (!this->has_recipe_) {
    this->tell_request("Drink refused: its recipe is not known yet");
    return;
  }
  this->brew_(this->recipe_.bytes(), this->key_.drink);
}

// The power board checks everything else.
void ECAM452::brew_(std::vector<uint8_t> content, uint8_t drink) {
  const std::string name = this->drink_name_(drink);
  this->pending_brew_.content.clear();
  const Function function = this->state_.function;
  const bool is_standby = function == Function::STANDBY;
  if (!this->has_state_ || (!is_standby && function != Function::SWITCH_ON)) {
    this->ask_(Kind::BREW, std::move(content), name);
    return;
  }
  if (const char *reason = this->refusal_()) {
    this->tell_request(name + " refused: " + reason);
    return;
  }
  this->tell_request(name + " waits until the machine is ready");
  this->pending_brew_ = {std::move(content), name, {millis(), !is_standby}};
  if (is_standby)
    this->power_on();
}

// Send the drink that waits for the machine once it is ready.
void ECAM452::update_pending_brew_() {
  if (this->pending_brew_.content.empty())
    return;
  const char *reason = nullptr;
  if (this->state_.is_ready()) {
    this->ask_(Kind::BREW, std::move(this->pending_brew_.content), this->pending_brew_.name);
  } else {
    reason = this->pending_brew_.waking.follow(this->state_.function, millis());
    if (reason == nullptr)
      return;
  }
  this->pending_brew_.content.clear();
  if (reason != nullptr)
    this->tell_request(this->pending_brew_.name + " given up: " + reason);
}

// A program with a preparation begins only if the machine is ready all the time.
void ECAM452::update_pending_program_() {
  PendingProgram &pending = this->pending_program_;
  if (pending.function == Function::READY)
    return;
  const bool is_late = millis() - pending.since >= PREPARATION_MS;
  if (this->state_.is_ready() && !is_late)
    return;
  const char *name = program_text(pending.function);
  pending.function = Function::READY;
  this->publish_question_();
  this->tell_request(std::string(name) + " given up: " +
                     (is_late ? "nobody has confirmed it" : "the machine is not ready any more"));
}

void ECAM452::confirm() {
  if (this->pending_program_.function == Function::READY) {
    this->act_(Act::CONFIRM, "Confirmation");
    return;
  }
  const Function function = this->pending_program_.function;
  this->pending_program_.function = Function::READY;
  this->publish_question_();
  this->ask_(Kind::RUN, {static_cast<uint8_t>(function)}, program_text(function));
}

void ECAM452::cancel() {
  if (!this->pending_brew_.content.empty()) {
    this->pending_brew_.content.clear();
    this->tell_request(this->pending_brew_.name + " cancelled");
    return;
  }
  if (this->pending_program_.function != Function::READY) {
    this->tell_request(std::string(program_text(this->pending_program_.function)) + " cancelled");
    this->pending_program_.function = Function::READY;
    this->publish_question_();
    return;
  }
  this->act_(Act::STOP, "Stop");
}

void ECAM452::act_(Act act, const std::string &name) { this->ask_(Kind::ACT, {static_cast<uint8_t>(act)}, name); }

void ECAM452::run(Function function) {
  const char *name = program_text(function);
  const char *preparation = preparation_text(function);
  if (preparation == nullptr) {
    this->ask_(Kind::RUN, {static_cast<uint8_t>(function)}, name);
    return;
  }
  const char *reason = this->refusal_();
  if (reason == nullptr && !this->state_.is_ready())
    reason = "turn the machine on and wait until it is ready";
  if (reason == nullptr && (this->values_.get(VALUE_RADIO) & RADIO_REMOTE) == 0)
    reason = outcome_text(static_cast<uint8_t>(Outcome::FORBIDDEN));
  if (reason != nullptr) {
    this->tell_request(std::string(name) + " refused: " + reason);
    return;
  }
  this->pending_program_ = {function, millis()};
  this->publish_question_();
  this->tell_request(std::string(name) + " waits: " + preparation);
}

void ECAM452::remove_filter() {
  if ((this->values_.get(VALUE_SWITCHES) & SWITCH_FILTER) == 0) {
    this->tell_request("Removal of the filter refused: the machine knows no filter");
    return;
  }
  this->set_switch_(SWITCH_FILTER, false);
  this->tell_request("The water filter is taken out");
}

void ECAM452::power_toggle() { this->run(this->state_.is_standby() ? Function::SWITCH_ON : Function::SWITCH_OFF); }

// ---------------------------------------------------------------------------
// Settings, profiles and beans
// ---------------------------------------------------------------------------

void ECAM452::set_(uint16_t first, const std::vector<uint32_t> &values) {
  if (!this->values_.has(first)) {
    this->tell_request("Setting refused: the machine has not told its settings yet");
    return;
  }
  // The power board keeps the other switches by itself.
  std::vector<uint32_t> sent = values;
  if (first == VALUE_SWITCHES)
    sent[0] &= SWITCHES;
  if (!this->ask_(Kind::SET, set_content(first, sent), "Setting"))
    return;
  // The power board tells the change, too. A next one may come before.
  for (size_t i = 0; i < values.size(); i++)
    this->values_.set(first + i, values[i]);
  this->publish_value_(first);
}

void ECAM452::set_switch_(uint32_t bit, bool on) {
  const uint32_t value = this->values_.get(VALUE_SWITCHES);
  this->set_(VALUE_SWITCHES, {on ? value | bit : value & ~bit});
}

void ECAM452::set_choice_(int place, uint8_t choice) {
  this->set_(VALUE_CHOICES, {with_byte(this->values_.get(VALUE_CHOICES), place, choice)});
}

void ECAM452::set_display_(DisplayBits bits, uint8_t value) {
  this->set_choice_(CHOICE_DISPLAY, bits.with(byte_of(this->values_.get(VALUE_CHOICES), CHOICE_DISPLAY), value));
}

// A profile and beans have a name in four values, and two others.
void ECAM452::set_shares_(uint16_t first, const std::string *name, uint32_t fifth, uint32_t sixth) {
  const std::array<uint32_t, 4> text = name != nullptr ? name_values(*name) : this->values_.get_all<4>(first);
  this->set_(first, {text[0], text[1], text[2], text[3], fifth, sixth});
}

void ECAM452::set_profile_name(const std::string &name) {
  const uint16_t first = VALUE_PROFILES + SHARE * this->profile_();
  this->set_shares_(first, &name, this->values_.get(first + 4), this->values_.get(first + 5));
}

void ECAM452::set_favorite(bool on) {
  const uint16_t first = VALUE_PROFILES + SHARE * this->profile_();
  uint32_t bits[] = {this->values_.get(first + 4), this->values_.get(first + 5)};
  const int place = this->key_.drink - 1;
  const uint32_t bit = 1u << (place % 32);
  bits[place / 32] = on ? bits[place / 32] | bit : bits[place / 32] & ~bit;
  this->set_shares_(first, nullptr, bits[0], bits[1]);
}

uint16_t ECAM452::beans_value_() const {
  const uint8_t place = byte_of(this->values_.get(VALUE_CHOICES), CHOICE_BEANS);
  return place >= 1 && place <= BEANS ? VALUE_BEANS + SHARE * (place - 1) : 0;
}

void ECAM452::set_beans_name(const std::string &name) {
  const uint16_t first = this->beans_value_();
  if (first == 0) {
    this->tell_request("Beans refused: choose them first");
    return;
  }
  this->set_shares_(first, &name, this->values_.get(first + 4), this->values_.get(first + 5));
}

void ECAM452::set_beans_change_(std::initializer_list<std::pair<int, uint8_t>> changes) {
  const uint16_t first = this->beans_value_();
  if (first == 0) {
    this->tell_request("Beans refused: choose them first");
    return;
  }
  uint32_t value = this->values_.get(first + 4);
  for (const auto &[place, change] : changes)
    value = with_byte(value, place, change);
  this->set_shares_(first, nullptr, value, this->values_.get(first + 5));
}

void ECAM452::set_beans_roast(uint8_t roast) {
  if (roast == 0) {
    this->set_beans_change_({{BEANS_ROAST, roast}});
  } else if (roast < ROASTS) {
    this->set_beans_change_({{BEANS_ROAST, roast}, {BEANS_TEMPERATURE, ROAST_TEMPERATURES[roast]}});
  }
}

void ECAM452::create_beans(const std::string &name) {
  for (uint8_t place = 1; place <= BEANS; place++) {
    const uint16_t first = VALUE_BEANS + SHARE * (place - 1);
    if (this->values_.get(first) != 0)
      continue;
    this->set_shares_(first, &name, 0, 0);
    this->set_beans(place);
    return;
  }
  this->tell_request("Beans refused: all places have beans, delete some first");
}

void ECAM452::delete_beans() {
  const uint16_t first = this->beans_value_();
  if (first == 0) {
    this->tell_request("Beans refused: choose them first");
    return;
  }
  this->set_beans(0);
  this->set_(first, std::vector<uint32_t>(SHARE, 0));
}

// ---------------------------------------------------------------------------
// Recipe that the entities show
// ---------------------------------------------------------------------------

void ECAM452::show_recipe(uint8_t drink, uint8_t size) {
  this->key_ = {drink, this->profile_(), size};
  this->publish_recipe_();
  this->publish_favorite_();
  this->ask_recipe_();
}

void ECAM452::ask_recipe_() {
  this->has_recipe_ = false;
  this->ask_(Kind::RECIPE, this->key_.bytes());
}

// A drink has an amount, a strength or a temperature only if its recipe has it, so others jump back.
void ECAM452::set_recipe_strength(uint8_t strength) {
  if (this->has_recipe_ && this->recipe_.coffee > 0)
    this->recipe_.strength = strength;
  this->publish_recipe_();
}

void ECAM452::set_recipe_tea(uint8_t option) {
  if (this->has_recipe_ && this->key_.drink == DRINK_TEA && option > 0)
    this->recipe_.tea = option - 1;
  this->publish_recipe_();
}

void ECAM452::set_recipe_coffee(float ml) {
  if (this->has_recipe_ && this->recipe_.coffee > 0)
    this->recipe_.coffee = static_cast<uint8_t>(clamp(ml, 20.0f, 250.0f));
  this->publish_recipe_();
}

void ECAM452::set_recipe_milk(float seconds) {
  if (this->has_recipe_ && this->recipe_.extra > 0 && !has_water(this->key_.drink))
    this->recipe_.extra = static_cast<uint8_t>(std::round(clamp(seconds, 3.0f, 75.0f) * 2.0f));
  this->publish_recipe_();
}

void ECAM452::set_recipe_water(float ml) {
  if (this->has_recipe_ && this->recipe_.extra > 0 && has_water(this->key_.drink))
    this->recipe_.extra = static_cast<uint8_t>(std::round(clamp(ml, 20.0f, 500.0f) / 5.0f));
  this->publish_recipe_();
}

void ECAM452::keep_recipe() {
  if (!this->has_recipe_) {
    this->tell_request("Recipe refused: it is not known yet");
    return;
  }
  this->ask_(Kind::KEEP, this->recipe_.bytes(), "Recipe of " + std::string(this->drink_name_(this->key_.drink)));
}

void ECAM452::reset_recipe() {
  this->ask_(Kind::KEEP, this->key_.bytes(),
             "Reset of the recipe of " + std::string(this->drink_name_(this->key_.drink)));
}

// ---------------------------------------------------------------------------
// State of the machine
// ---------------------------------------------------------------------------

void ECAM452::on_state_(const MachineState &p) {
  const MachineState before = this->state_;
  const bool is_first = !this->has_state_;
  this->time_extraction_(p);
  this->state_ = p;
  this->has_state_ = true;

  // A drink that waits for beans tells that the hopper is empty, whatever was counted.
  if (p.has(ALARM_NO_COFFEE) && !before.has(ALARM_NO_COFFEE)) {
    this->bean_count_.empty = true;
    this->bean_count_pref_.save(&this->bean_count_);
    this->publish_beans_left_();
  }
  if (!is_first && is_refilled(before, p)) {
    ESP_LOGI(TAG, "The hopper was filled up at the display");
    this->beans_refilled();
  }
  if (is_first || p.display != before.display) {
    this->display_.look(millis(), p.display == DisplayBoard::LOADER ? DISPLAY_LOADER_MS : 0);
    this->talk_.reset(!is_first);
    this->new_pictures_ = 0;
  }

  // Each change in words.
  if (is_first || p.function != before.function || p.drink != before.drink) {
    ESP_LOGI(TAG, "Machine: %s%s%s", function_text(p.function), p.drink != 0 ? " " : "",
             p.drink != 0 ? this->drink_name_(p.drink) : "");
  }
  if (p.step != before.step && p.step != 0)
    ESP_LOGI(TAG, "Step: %s", step_text(p.step));
  const char *const question = question_text(p);
  if (p.question != 0 && (before.question == 0 || question != question_text(before)))
    ESP_LOGI(TAG, "The machine waits: %s", question);
  if (is_first || p.accessory != before.accessory)
    ESP_LOGI(TAG, "Accessory: %s", accessory_name(p.accessory));
  const std::string warnings = alarm_text(p.alarms, p.container_missing);
  if (is_first || warnings != alarm_text(before.alarms, before.container_missing))
    ESP_LOGI(TAG, "Warnings: %s", warnings.c_str());
  if (!is_first && p.fault != before.fault && p.fault != 0)
    ESP_LOGW(TAG, "Fault: %s", fault_text(p.fault).c_str());
  if (is_first || p.display != before.display)
    ESP_LOGI(TAG, "Display board: %s", display_text(p.display));

  this->publish_state_();
}

// What the running program waits for, or the preparation of the next one.
void ECAM452::publish_question_() {
  const char *const preparation = preparation_text(this->pending_program_.function);
  publish(this->waiting_for_text_sensor_, preparation != nullptr ? preparation : question_text(this->state_));
  publish(this->waiting_binary_sensor_, preparation != nullptr || this->state_.question != 0);
}

void ECAM452::publish_state_() {
  const MachineState &p = this->state_;
  publish(this->machine_state_text_sensor_, function_text(p.function));
  publish(this->running_drink_text_sensor_, this->drink_name_(p.drink));
  publish(this->accessory_text_sensor_, accessory_name(p.accessory));
  publish(this->brew_phase_text_sensor_, step_text(p.step));
  this->publish_question_();
  // The machine has the last word, so that a refused command jumps back.
  if (this->power_switch_ != nullptr)
    this->power_switch_->publish_state(p.is_on());
  publish_change(this->brew_progress_sensor_, p.is_brewing() ? p.progress : 0);
  publish(this->brewing_binary_sensor_, p.is_brewing());
  publish(this->ready_binary_sensor_, p.is_ready() && !p.tank_missing && !p.has(ALARM_WATER_EMPTY));
  publish(this->tank_missing_binary_sensor_, p.tank_missing);
  publish(this->container_missing_binary_sensor_, p.container_missing);
  publish(this->water_empty_binary_sensor_, p.has(ALARM_WATER_EMPTY));
  publish(this->water_above_mark_binary_sensor_, p.water_above_mark);
  publish(this->grounds_full_binary_sensor_, p.has(ALARM_GROUNDS_FULL));
  publish(this->milk_clean_binary_sensor_, p.has(ALARM_MILK_CLEAN));
  publish(this->descale_due_binary_sensor_, p.has(ALARM_DESCALE));
  publish(this->filter_due_binary_sensor_, p.has(ALARM_FILTER));
  publish(this->beans_empty_binary_sensor_, p.has(ALARM_NO_COFFEE));
  publish(this->fault_binary_sensor_, p.has(ALARMS_FAULT));
  publish(this->warnings_text_sensor_, alarm_text(p.alarms, p.container_missing));
  publish(this->water_level_text_sensor_, p.tank_missing               ? "Tank missing"
                                          : p.has(ALARM_WATER_EMPTY) ? "Empty"
                                          : p.water_above_mark         ? "Above level 1"
                                                                       : "Below level 1");

  // The short pulses of the ready machine would fill the history.
  const uint8_t level = p.heater_level < HEATER_LEAST ? 0 : p.heater_level;
  publish(this->heater_binary_sensor_, level > 0);
  publish(this->pump_binary_sensor_, p.pump);
  publish(this->grinder_binary_sensor_, p.grinder);
  publish(this->brew_unit_motor_binary_sensor_, p.motor);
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
  publish_change(this->drink_coffee_sensor_, p.coffee);
  publish_change(this->drink_milk_sensor_, p.milk);
  publish_change(this->drink_water_sensor_, p.water);
  publish_change(this->damaged_display_sensor_, p.damaged_display);
  publish_change(this->damaged_module_sensor_, p.damaged_module);
  // In minutes, so that it does not change with every state.
  publish_change(this->until_off_sensor_, std::ceil(p.until_off / 60.0f));
}

// The seconds in which the main water of a coffee flows, with its pauses.
void ECAM452::time_extraction_(const MachineState &next) {
  const bool is_extracting = next.is_brewing() && next.step == STEP_BREW;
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
  this->publish_beans_left_();
}

void ECAM452::beans_refilled() {
  this->bean_count_.used = 0;
  this->bean_count_.empty = false;
  this->bean_count_pref_.save(&this->bean_count_);
  this->publish_beans_left_();
}

float ECAM452::beans_left_() const {
  if (this->bean_count_.empty)
    return 0.0f;
  return std::max(0.0f, std::round(this->bean_capacity_ - this->bean_count_.used / 10.0f));
}

void ECAM452::publish_beans_left_() {
  const float left = this->beans_left_();
  const bool are_low = left < BEANS_LOW_GRAMS;
  publish_change(this->beans_left_sensor_, left);
  publish(this->beans_low_binary_sensor_, are_low);
  if (are_low == this->are_beans_low_)
    return;
  this->are_beans_low_ = are_low;
  this->send_beans_();
}

void ECAM452::send_beans_() { this->ask_(Kind::BEANS, {static_cast<uint8_t>(this->are_beans_low_ ? 1 : 0)}); }

// ---------------------------------------------------------------------------
// Changed values
// ---------------------------------------------------------------------------

void ECAM452::on_values_(const std::vector<uint8_t> &content) {
  std::vector<Value> values = parse_values(content);
  values.erase(std::remove_if(values.begin(), values.end(),
                              [this](const Value &value) { return this->link_.is_setting(value.number); }),
               values.end());
  bool is_recipe_changed = false;
  for (const Value &value : values) {
    if (value.number >= VALUE_RECIPES && value.number < VALUE_PROFILES) {
      const uint32_t old = this->values_.get(value.number);
      is_recipe_changed |= old != value.value && (this->key_.is_in(old) || this->key_.is_in(value.value));
    }
    this->values_.set(value.number, value.value);
  }
  for (const Value &value : values) {
    this->publish_value_(value.number);
    is_recipe_changed |=
        value.number == VALUE_CHOICES && (!this->has_recipe_ || this->profile_() != this->key_.profile);
  }
  if (is_recipe_changed) {
    this->key_.profile = this->profile_();
    this->ask_recipe_();
  }
}

// Show what depends on the value with this number.
void ECAM452::publish_value_(uint16_t number) {
  const auto value = [this](uint16_t own) { return this->values_.get(own); };
  // Numbers, sensors and units of the values that are shown as they are.
  const struct {
    uint16_t number;
    sensor::Sensor *sensor;
    float unit;
  } SHOWN[] = {
      {VALUE_GROUNDS, this->grounds_level_sensor_, 1.0f},
      {VALUE_LIMESCALE, this->descale_level_sensor_, 1.0f},
      {VALUE_FILTER, this->filter_level_sensor_, 1.0f},
      {1002, this->descale_cycles_sensor_, 1.0f},
      {1003, this->total_water_sensor_, ML_PER_PULSE_TOTAL / 1000.0f},  // litres
      {1004, this->filter_replacements_sensor_, 1.0f},
      {1007, this->drinks_overdue_sensor_, 1.0f},
      {1010, this->milk_cleanings_sensor_, 1.0f},
      {1013, this->rinses_sensor_, 1.0f},
      {1014, this->brew_unit_cleanings_sensor_, 1.0f},
      {2001, this->total_milk_drinks_sensor_, 1.0f},
      {2004, this->total_black_coffee_sensor_, 1.0f},
      {2009, this->total_espresso_sensor_, 1.0f},
      {2010, this->total_coffee_sensor_, 1.0f},
      {2011, this->total_long_coffee_sensor_, 1.0f},
      {2012, this->total_doppio_sensor_, 1.0f},
      {2013, this->total_americano_sensor_, 1.0f},
      {2014, this->total_cappuccino_sensor_, 1.0f},
      {2015, this->total_latte_sensor_, 1.0f},
      {2016, this->total_caffelatte_sensor_, 1.0f},
      {2017, this->total_flat_white_sensor_, 1.0f},
      {2018, this->total_espresso_macchiato_sensor_, 1.0f},
      {2019, this->total_hot_milk_sensor_, 1.0f},
      {2020, this->total_cappuccino_doppio_sensor_, 1.0f},
      {2023, this->total_hot_water_sensor_, 1.0f},
      {2029, this->total_tea_sensor_, 1.0f},
      {2041, this->total_to_go_sensor_, 1.0f},
      {4000, this->total_iced_sensor_, 1.0f},
      {4002, this->cups_user_1_sensor_, 1.0f},
      {4003, this->cups_other_users_sensor_, 1.0f},
      {8000, this->total_energy_sensor_, 0.001f},
      {VALUE_GROUND, this->total_beans_sensor_, 0.0001f},
      {8002, this->operating_time_sensor_, 1.0f / 60.0f},
      {8003, this->switch_ons_sensor_, 1.0f},
      {8004, this->rinse_water_sensor_, ML_PER_PULSE_TOTAL / 1000.0f},
      {8005, this->total_cold_brew_sensor_, 1.0f},
  };
  for (const auto &shown : SHOWN) {
    if (shown.number == number)
      publish_change(shown.sensor, value(number) * shown.unit);
  }
  switch (number) {
    case VALUE_HARDNESS:
      publish(this->water_hardness_select_, value(number), "Water hardness");
      break;
    case VALUE_TEMPERATURE:
      publish(this->temperature_select_, value(number), "Coffee temperature");
      break;
    case VALUE_AUTO_OFF:
      publish(this->auto_off_select_, value(number), "Auto-off");
      break;
    case VALUE_SWITCHES:
      publish(this->beep_switch_, (value(number) & SWITCH_TONES) != 0, "Tones");
      publish(this->energy_saving_switch_, (value(number) & SWITCH_SAVING) != 0, "Energy saving");
      break;
    case VALUE_FAULT:
      publish(this->last_fault_text_sensor_, fault_text(value(number)));
      break;
    case VALUE_RADIO:
      publish(this->remote_control_binary_sensor_, (value(number) & RADIO_REMOTE) != 0);
      break;
    case 1001:
      publish_change(this->grounds_bin_level_sensor_, std::min(100.0f, value(number) * 100.0f / GROUNDS_FULL));
      break;
    case 2000:
    case 2001:
    case 2002:
    case 2003:
      if (this->values_.has(2000) && this->values_.has(2001) && this->values_.has(2002) && this->values_.has(2003))
        publish_change(this->total_drinks_sensor_, value(2000) + value(2001) + value(2002) + value(2003));
      break;
    case 3004:
      publish_change(this->black_coffee_water_sensor_, std::round(value(number) * ML_PER_PULSE));
      break;
    case 3005:
      publish_change(this->milk_coffee_water_sensor_, std::round(value(number) * ML_PER_PULSE));
      break;
    case 3006:
      publish_change(this->steam_water_sensor_, std::round(value(number) * ML_PER_STEAM_PULSE));
      break;
    case 7026:
    case 7027:
      if (this->values_.has(7026) && this->values_.has(7027))
        publish_change(this->brews_since_cleaning_sensor_, value(7026) + value(7027));
      break;
    case VALUE_GROUND:
      this->count_beans_(value(number));
      break;
    case VALUE_SERIAL:
      publish(this->serial_text_sensor_, serial_text(this->values_.get_all<5>(VALUE_SERIAL)));
      break;
    case VALUE_CHOICES:
      this->publish_choices_();
      break;
    default:
      if (number >= VALUE_PROFILES && number < VALUE_BEANS) {
        this->publish_profile_();
      } else if (number >= VALUE_BEANS) {
        this->publish_beans_();
      }
      break;
  }
}

void ECAM452::publish_choices_() {
  const uint32_t choices = this->values_.get(VALUE_CHOICES);
  const uint8_t brightness = byte_of(choices, CHOICE_BRIGHTNESS);
  publish(this->profile_select_, this->profile_(), "Profile");
  publish(this->beanadapt_select_, byte_of(choices, CHOICE_BEANS), "Beans");
  publish(this->brightness_number_, brightness == 0 ? 100 : brightness, "Brightness of the display");
  const uint8_t display = byte_of(choices, CHOICE_DISPLAY);
  publish(this->language_select_, DISPLAY_LANGUAGE.get(display), "Language of the display");
  publish(this->soft_tones_switch_, DISPLAY_SOFT.get(display) != 0, "Soft tones");
  publish(this->dark_after_select_, DISPLAY_DARK.get(display), "Time until the display is dark");
  publish(this->standby_brightness_select_, DISPLAY_DIM.get(display), "Brightness in the standby");
  this->publish_profile_();
  this->publish_beans_();
}

void ECAM452::publish_profile_() {
  const uint16_t first = VALUE_PROFILES + SHARE * this->profile_();
  if (!this->values_.has(VALUE_CHOICES) || !this->values_.has(first + SHARE - 1))
    return;
  publish(this->profile_name_text_, name_text(this->values_.get_all<4>(first)), "Name of the profile");
  static const char *const MORE = ", ...";
  std::string favorites;
  for (uint8_t drink = 1; drink <= DRINKS; drink++) {
    const int place = drink - 1;
    if ((this->values_.get(first + 4 + place / 32) >> (place % 32) & 1) == 0)
      continue;
    const std::string name = this->drink_name_(drink);
    if (favorites.size() + 2 + name.size() + strlen(MORE) > TEXT_MAX) {
      favorites += MORE;
      break;
    }
    favorites += (favorites.empty() ? "" : ", ") + name;
  }
  publish(this->favorites_text_sensor_, favorites.empty() ? "None" : favorites);
  this->publish_favorite_();
}

void ECAM452::publish_favorite_() {
  const int place = this->key_.drink - 1;
  const uint16_t number = VALUE_PROFILES + SHARE * this->profile_() + 4 + place / 32;
  if (this->values_.has(number))
    publish(this->favorite_switch_, (this->values_.get(number) >> (place % 32) & 1) != 0);
}

void ECAM452::publish_beans_() {
  const uint16_t first = this->beans_value_();
  if (!this->values_.has(VALUE_CHOICES) || (first != 0 && !this->values_.has(first + SHARE - 1)))
    return;
  // Without beans nothing is changed.
  const uint32_t changes = first == 0 ? 0 : this->values_.get(first + 4);
  publish(this->beanadapt_name_text_, first == 0 ? "" : name_text(this->values_.get_all<4>(first)), "Name of the beans");
  publish(this->bean_grind_number_, byte_of(changes, BEANS_DIAL), "Grinder for these beans");
  publish(this->bean_temperature_select_, byte_of(changes, BEANS_TEMPERATURE), "Coffee temperature of these beans");
  publish(this->bean_strength_select_, byte_of(changes, BEANS_STRENGTH), "Strength of these beans");
  publish(this->bean_roast_select_, byte_of(changes, BEANS_ROAST), "Roast of these beans");
  // Time of the coffee in 0.1 s, and its thickness. Both are 0 without a good cup.
  const uint32_t cup = first == 0 ? 0 : this->values_.get(first + 5);
  publish_change(this->good_cup_time_sensor_, (cup & 0xFFFF) / 10.0f);
  publish_change(this->good_cup_thickness_sensor_, byte_of(cup, 2));
}

void ECAM452::publish_recipe_() {
  publish(this->recipe_drink_select_, this->key_.drink - 1);
  publish(this->recipe_size_select_, this->key_.size);
  if (!this->has_recipe_)
    return;
  const Recipe &recipe = this->recipe_;
  const bool is_water = has_water(recipe.key.drink);
  publish(this->recipe_intensity_select_, recipe.strength);
  publish(this->recipe_tea_select_, recipe.key.drink == DRINK_TEA ? recipe.tea + 1 : 0);
  publish(this->recipe_volume_number_, recipe.coffee);
  publish(this->recipe_milk_number_, is_water ? 0.0f : recipe.extra / 2.0f);
  publish(this->recipe_water_number_, is_water ? recipe.extra * 5.0f : 0.0f);
}

// ---------------------------------------------------------------------------
// Firmware of the power board
// ---------------------------------------------------------------------------

void ECAM452::install_power_(bool is_resumed) {
  ESP_LOGI(TAG, "Installing firmware %s on the power board",
           DisplayInstaller::version_text(this->file_.version).c_str());
  this->is_install_paused_ = false;
  this->pending_brew_.content.clear();
  this->has_restarted_ = false;
  // A power board without a firmware is in its loader already.
  const bool is_silent = this->link_.is_silent();
  this->restarts_left_ = is_silent ? 0 : RESTARTS;
  if (is_silent && !is_resumed && !this->link_.is_empty())
    this->tell_request(REPLUG_TEXT);
  this->remember_install_(is_silent);
  if (is_silent) {
    this->begin_loader_(REPLUG_MS);
  } else {
    this->announce_(Part::POWER);
  }
}

// The plug of the machine is that of this ESP32, too, so the installation goes on after its start.
void ECAM452::remember_install_(bool is_waiting) {
  if (this->is_install_waiting_ == is_waiting)
    return;
  this->is_install_waiting_ = is_waiting;
  this->install_pref_.save(&this->is_install_waiting_);
  global_preferences->sync();
}

// A machine that does not get into standby can still be replaced: its loader listens after the plug was put in, and
// this ESP32 then begins with the loader.
void ECAM452::pause_install_() {
  this->remember_install_(true);
  this->is_install_paused_ = true;
  this->tell_request("Update waits: turn the machine off, or pull its plug and put it in again");
}

void ECAM452::begin_restart_() {
  this->install_ = Install::RESTARTING;
  this->link_.resume(millis());
  if (!this->link_.ask({Kind::RESTART, {0xb0, 0x07}, ""}))
    this->begin_loader_(RESTART_MS);
}

// The loader has a rate of its own.
void ECAM452::begin_loader_(uint32_t patience) {
  this->install_ = Install::RUNNING;
  // It is no loss, and the machine starts anew afterwards.
  this->is_lost_ = true;
  this->has_state_ = false;
  this->use_baud_(Link::SLOW_BAUD);
  this->installer_.begin(this->file_.data, this->file_.length, patience, millis());
}

void ECAM452::run_install_() {
  const uint32_t now = millis();
  this->pictures_.hold(now);
  // The answer ends these steps, see on_answer_(), on_failed_() and on_greeted_().
  if (this->install_ != Install::RUNNING) {
    this->run_link_();
    if (this->install_ == Install::STARTING && now - this->install_ms_ >= CHECK_MS)
      this->end_install_("neither the loader nor the firmware answers after the seal");
    return;
  }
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
      this->seek_loader_again_();
      break;
    case Installer::State::FAILED:
      this->end_install_("the loader does not take the firmware");
      break;
    case Installer::State::UNSURE:
      this->install_ = Install::STARTING;
      this->install_ms_ = now;
      this->link_.seek(now);
      break;
    case Installer::State::FOREIGN:
      ESP_LOGE(TAG, "The loader has version %u of its messages", this->installer_.loader_version());
      this->end_install_("this component does not know the loader");
      break;
    default:
      break;
  }
}

// This ESP32 was busy while the loader listened, or the firmware has not got the request.
void ECAM452::seek_loader_again_() {
  if (this->restarts_left_ > 0) {
    this->restarts_left_--;
    this->begin_restart_();
  } else if (!this->has_restarted_ && !this->is_install_waiting_) {
    this->tell_request(REPLUG_TEXT);
    this->remember_install_(true);
    this->begin_loader_(REPLUG_MS);
  } else {
    this->end_install_("the loader does not answer. If that repeats, it is missing and needs a probe once");
  }
}

void ECAM452::end_install_(const char *error) {
  this->remember_install_(false);
  if (error == nullptr) {
    ESP_LOGI(TAG, "The firmware is sent, the power board starts it");
  } else {
    ESP_LOGE(TAG, "Installation failed: %s", error);
    this->install_error_ = error;
  }
  this->tell_ending_(Part::POWER, error == nullptr ? Stage::DONE : Stage::FAILED);
  if (this->install_ == Install::RUNNING)
    this->link_.seek(millis());
  this->install_ = Install::NONE;
  this->installer_.end();
}

// ---------------------------------------------------------------------------
// Firmware of the display board
// ---------------------------------------------------------------------------

bool ECAM452::may_ask_display_() const {
  return this->install_ == Install::NONE && !this->link_.is_silent() && this->has_state_ && this->link_.is_known();
}

void ECAM452::begin_display_() {
  this->pending_brew_.content.clear();
  this->display_.begin(this->display_file_.data, this->display_file_.length, millis());
}

void ECAM452::remember_display_() {
  if (this->display_stored_ == this->display_order_.resumes())
    return;
  this->display_stored_ = this->display_order_.resumes();
  this->display_pref_.save(&this->display_stored_);
  global_preferences->sync();
}

void ECAM452::send_display_(uint8_t tag, const std::vector<uint8_t> &content) {
  this->write_array(encode_packet({static_cast<uint8_t>(Kind::DISPLAY), tag, content}));
}

void ECAM452::on_display_(const Packet &packet) {
  const std::vector<uint8_t> &content = packet.content;
  if (this->talk_.is_open() && packet.tag == this->talk_tag_) {
    this->talk_.receive(content.data(), content.size(), millis(), this->pictures_);
  } else {
    this->display_.receive(packet.tag, content.data(), content.size(), millis());
  }
}

// The answer of this loop was handled already, so its next block follows at once.
void ECAM452::run_display_() {
  const std::vector<uint8_t> content =
      this->display_.poll(millis(), {this->may_ask_display_(), this->has_state_ && this->state_.is_standby()});
  if (!content.empty())
    this->send_display_(this->display_.tag(), content);
  this->display_order_.follow(this->display_.state());
  if (this->display_.state() >= DisplayInstaller::State::DONE)
    this->end_display_();
  // The request goes first, because the loader waits only for a moment.
  this->remember_display_();
  this->run_talk_();
  this->fast_loop_.set(this->display_.is_running() || this->pictures_.is_running());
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
  this->display_.end(millis());
  this->talk_.reset(true);
  if (this->display_order_.resumes() == 0) {
    this->tell_ending_(Part::DISPLAY, error == nullptr ? Stage::DONE : Stage::FAILED);
    this->tell_request(error == nullptr ? "Display update done" : std::string("Display update failed: ") + error);
  } else if (state == DisplayInstaller::State::FORBIDDEN) {
    this->tell_request("Display update waits: turn the machine off");
  } else {
    this->tell_request(std::string("Display update waits: ") + error +
                       ". Pull the plug of the machine and put it in again");
  }
}

// ---------------------------------------------------------------------------
// Talk with the firmware of the display board
// ---------------------------------------------------------------------------

void ECAM452::run_talk_() {
  const uint32_t now = millis();
  // A connection of the network can stop the loop for seconds, and the loader listens only for a moment.
  if (this->display_.is_running()) {
    this->pictures_.hold(now);
  } else {
    this->pictures_.loop(now, this->may_connect());
  }
  this->talk_.set_news(this->news_());
  const bool may_ask = this->may_ask_display_() && this->display_.is_idle() &&
                       this->display_.program() == DisplayInstaller::Program::FIRMWARE;
  const std::vector<uint8_t> content =
      this->talk_.poll(now, {may_ask, this->is_linked_, this->time_()}, this->pictures_);
  if (!content.empty()) {
    this->talk_tag_ = this->display_.take_tag();
    this->send_display_(this->talk_tag_, content);
  }
  if (this->pictures_.state() >= PictureInstaller::State::DONE)
    this->end_pictures_();
  if (!this->talk_.is_present())
    return;
  const Glance &glance = this->talk_.glance();
  const std::string program = glance.program == Glance::Program::SURFACE        ? "Pictures"
                              : glance.program == Glance::Program::SLOW_SURFACE ? "Pictures, slow"
                                                                                : "Plain";
  publish(this->display_program_text_sensor_, program + (glance.needs_plug ? ", pull the plug once" : ""));
}

std::array<uint8_t, 5> ECAM452::time_() const {
#ifdef USE_TIME
  if (this->clock_ != nullptr) {
    const ESPTime time = this->clock_->now();
    if (time.is_valid()) {
      const uint16_t minutes = time.hour * 60 + time.minute;
      // Here Sunday is the first day, and for the display Monday is.
      return {byte_of(minutes, 0), byte_of(minutes, 1), static_cast<uint8_t>((time.day_of_week + 5) % 7),
              time.day_of_month, time.month};
    }
  }
#endif
  return DisplayTalk::NO_CLOCK;
}

News ECAM452::news_() const {
  const uint32_t running[PARTS] = {
#ifdef ESPHOME_PROJECT_VERSION
      parse_version(ESPHOME_PROJECT_VERSION),
#else
      0,
#endif
      parse_version(this->link_.firmware().c_str()), parse_version(this->display_.version().c_str()),
      this->get_pictures_version_()};
  News news;
  for (size_t i = 0; i < PARTS; i++) {
    const Part part = static_cast<Part>(i);
    NewsItem &item = news[i];
    item.running = running[i];
    item.offered = this->offers_[i];
    if (this->announced_ == part) {
      item.stage = Stage::ANNOUNCED;
    } else if (part == Part::MODULE && this->module_percent_ >= 0) {
      item.stage = Stage::RUNNING;
      item.percent = this->module_percent_;
    } else if (part == Part::PICTURES && this->pictures_.is_running()) {
      item.stage = Stage::RUNNING;
      item.percent = static_cast<uint8_t>(this->pictures_.progress());
    } else if (this->endings_[i].stage != Stage::NONE && millis() - this->endings_[i].since < ENDING_MS) {
      item.stage = this->endings_[i].stage;
    } else if (item.running < item.offered && (item.running != 0 || part == Part::PICTURES)) {
      item.stage = Stage::WAITING;
    }
  }
  return news;
}

void ECAM452::tell_ending_(Part part, Stage stage) { this->endings_[static_cast<size_t>(part)] = {stage, millis()}; }

void ECAM452::announce_(Part part) {
  this->announced_ = part;
  this->announced_ms_ = millis();
}

// The screen of a board that restarts would tell a fault. A display that does not know these messages gets no news.
void ECAM452::run_announced_() {
  if (!this->announced_.has_value() || (this->talk_.is_present() && !this->talk_.is_told() &&
                                        millis() - this->announced_ms_ < ANNOUNCE_MS))
    return;
  const Part part = *this->announced_;
  this->announced_.reset();
  if (part == Part::POWER) {
    this->begin_restart_();
  } else {
    this->begin_display_();
  }
}

// ---------------------------------------------------------------------------
// Updates
// ---------------------------------------------------------------------------

std::optional<uint32_t> ECAM452::version_of(Part part) const {
  const auto known = [](const std::string &text) {
    const uint32_t version = parse_version(text.c_str());
    return version != 0 ? std::optional<uint32_t>(version) : std::nullopt;
  };
  switch (part) {
    case Part::POWER:
      return this->link_.is_empty() && !this->is_installing_() ? 0 : known(this->link_.firmware());
    case Part::DISPLAY:
      return this->is_display_empty_() ? 0 : known(this->display_.version());
    case Part::PICTURES:
      return this->talk_.is_present() ? std::optional<uint32_t>(this->get_pictures_version_()) : std::nullopt;
    default:
      return std::nullopt;
  }
}

Machine::Readiness ECAM452::readiness_of(Part part) const {
  if (this->is_installing_() || this->is_installing_display_() || this->pictures_.is_running())
    return Readiness::NOT_YET;
  const bool is_on = this->has_state_ && !this->state_.is_standby();
  switch (part) {
    case Part::POWER:
      // A firmware with other messages checks the standby itself.
      if (this->link_.is_known() && !this->has_state_)
        return Readiness::NOT_YET;
      return is_on ? Readiness::SWITCHED_ON : Readiness::READY;
    case Part::DISPLAY:
      if (this->is_install_waiting_now_() || !this->may_ask_display_())
        return Readiness::NOT_YET;
      return is_on && !this->display_.is_empty() ? Readiness::SWITCHED_ON : Readiness::READY;
    case Part::PICTURES:
      return this->refusal_() == nullptr && this->talk_.is_present() ? Readiness::READY : Readiness::NOT_YET;
    default:
      return Readiness::NOT_YET;
  }
}

bool ECAM452::may_connect() const {
#ifdef USE_NETWORK
  if (!network::is_connected())
    return false;
#endif
  return !this->is_installing_() && !this->is_installing_display_() &&
         (!this->has_state_ || this->state_.is_ready() || this->state_.is_standby());
}

bool ECAM452::install(Part part, const StoredFile &file, bool is_resumed) {
  // A loader listens only for a moment after power-up, so a display that is due does not wait for the standby.
  const bool is_possible = part == Part::DISPLAY && is_resumed ? this->is_due(part)
                                                               : this->readiness_of(part) == Readiness::READY;
  if (!is_possible)
    return false;
  this->endings_[static_cast<size_t>(part)] = {};
  if (part == Part::POWER) {
    this->file_ = file;
    this->install_power_(is_resumed);
    return true;
  }
  ESP_LOGI(TAG, "Installing firmware %s on the display board", DisplayInstaller::version_text(file.version).c_str());
  this->display_file_ = file;
  if (is_resumed) {
    // The loader listens only for a moment, so the display is not told before.
    this->display_order_.resume();
    this->begin_display_();
  } else {
    this->display_order_.begin();
    this->announce_(Part::DISPLAY);
  }
  return true;
}

bool ECAM452::is_busy(Part part) const {
  return part == Part::POWER     ? this->is_installing_()
         : part == Part::DISPLAY ? this->is_installing_display_()
                                 : this->pictures_.is_running();
}

float ECAM452::progress_of(Part part) const {
  return part == Part::POWER     ? this->installer_.progress()
         : part == Part::DISPLAY ? this->display_.progress()
                                 : this->pictures_.progress();
}

bool ECAM452::is_stored(Part part) const {
  return part == Part::POWER ? this->is_install_waiting_ : this->display_order_.resumes() > 0;
}

bool ECAM452::is_due(Part part) const {
  if (part == Part::POWER)
    return this->is_install_waiting_now_();
  return !this->is_installing_display_() && !this->is_install_waiting_now_() && this->may_ask_display_() &&
         this->display_order_.is_due(this->state_.is_standby() || this->display_.is_empty());
}

void ECAM452::store(Part part) {
  if (part == Part::POWER) {
    this->pause_install_();
  } else {
    this->tell_request("Update waits: turn the machine off");
  }
}

bool ECAM452::install_pictures(PictureSource *source) {
  if (this->pictures_.is_running())
    return false;
  const char *reason = this->refusal_();
  if (reason == nullptr && !this->talk_.is_present())
    reason = "the display does not take pictures. Update its firmware first";
  if (reason != nullptr) {
    this->tell_request(std::string("Pictures refused: ") + reason);
    return false;
  }
  ESP_LOGI(TAG, "Installing the pictures of the display");
  this->endings_[static_cast<size_t>(Part::PICTURES)] = {};
  this->pictures_.begin(source, parse_version(this->display_.version().c_str()), millis());
  return true;
}

void ECAM452::end_pictures_() {
  const char *error = this->pictures_.error();
  if (error == nullptr)
    this->new_pictures_ = this->pictures_.version();
  this->tell_ending_(Part::PICTURES, error == nullptr ? Stage::DONE : Stage::FAILED);
  this->pictures_.end();
  this->tell_request(error == nullptr ? std::string("Pictures installed, the display shows them after its next standby")
                                      : std::string("Pictures failed: ") + error);
}

#ifdef USE_OTA_STATE_LISTENER
// The update stops the loop, so the display gets its news from here.
void ECAM452::on_ota_global_state(ota::OTAState state, float progress, uint8_t error, ota::OTAComponent *component) {
  const bool is_running = state == ota::OTA_STARTED || state == ota::OTA_IN_PROGRESS;
  this->module_percent_ = is_running ? static_cast<int>(progress) : -1;
  if (!is_running)
    this->tell_ending_(Part::MODULE, state == ota::OTA_COMPLETED ? Stage::DONE : Stage::FAILED);
  if (this->install_ != Install::NONE)
    return;
  const uint32_t since = millis();
  const uint32_t limit = state == ota::OTA_IN_PROGRESS ? STEP_MS : LAST_MS;
  do {
    this->run_link_();
    this->run_display_();
    delay(1);
  } while (this->talk_.is_present() && !this->talk_.is_told() && millis() - since < limit);
}
#endif

}  // namespace esphome::ecam452
