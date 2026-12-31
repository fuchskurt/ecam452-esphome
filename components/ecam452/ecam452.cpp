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

#include "esphome/core/hal.h"
#include "esphome/core/helpers.h"
#include "esphome/core/log.h"

#ifdef USE_ESP32
#include <esp_system.h>
#endif
#ifdef USE_API
#include "esphome/components/api/api_server.h"
#endif
#ifdef USE_WIFI
#include "esphome/components/wifi/wifi_component.h"
#endif

namespace esphome::ecam452 {

static const char *const TAG = "ecam452";

static constexpr uint32_t KEEPALIVE_INTERVAL_MS = 5000;
static constexpr uint32_t MONITOR_INTERVAL_MS = 2130;
static constexpr uint32_t SETTINGS_INTERVAL_MS = 15000;
static constexpr uint32_t TELEMETRY_INTERVAL_MS = 30000;
static constexpr uint32_t PROFILES_INTERVAL_MS = 15 * 60 * 1000;
static constexpr uint32_t DIAGNOSTICS_ACTIVE_MS = 1000;  // while a program runs
static constexpr uint32_t DIAGNOSTICS_IDLE_MS = 5000;
static constexpr uint32_t WAKE_TIMEOUT_MS = 120000;       // standby -> ready, with heating and rinse
static constexpr uint8_t BUSY_RETRIES_MAX = 5;
static constexpr uint32_t TX_PACE_MS = 100;               // min gap between queued reads
static constexpr uint32_t WLAN_OFF_HOLD_MS = 3000;        // keep a short EN-Pin pulse visible
static constexpr uint32_t SIGN_IN_DELAY_MS = 1500;        // the STM32 takes no sign-in in the first second
static constexpr uint32_t SIGN_IN_RETRY_MS = 90000;       // longer than the 60 s in which it has to be confirmed
static constexpr uint32_t PIN_REPLY_MIN_GAP_MS = 1000;
static constexpr size_t TX_QUEUE_MAX = 64;
static constexpr size_t MAX_LOGGED_UNKNOWN = 64;

// Requests of the restart, and of the version after a seal without an answer.
static constexpr uint32_t INSTALL_STEP_MS = 300;
static constexpr uint8_t INSTALL_TRIES = 5;
static constexpr uint8_t CHECK_TRIES = 15;
static constexpr uint8_t RESTARTS = 2;                    // further restarts if the loader does not answer after one
static constexpr uint32_t RESTART_MS = 3000;              // until the loader answers after a restart
static constexpr uint32_t REPLUG_MS = 30000;              // for pulling the plug of a machine that does not answer
static constexpr uint32_t SILENT_MS = 10000;              // without an answer of the power board
static constexpr uint32_t LOOK_MS = 7000;                 // longer than the 5 s that a loader with a firmware waits
static constexpr uint8_t LOADER_WHOLE = 2;                // state of the loader: it has a whole firmware
// States in the answer to f5 0f.
static constexpr uint8_t FIRMWARE_RESTARTS = 1;
static constexpr uint8_t FIRMWARE_REFUSES = 2;

// Keep-alive (ed f0) values: upper nibble = TFT WiFi icon, lower nibble = cloud icon.
static constexpr uint8_t KA_FULL_BARS = 0x31;
static constexpr uint8_t KA_CLOUD_DOWN = 0x32;
static constexpr uint8_t KA_THREE_BARS = 0x33;
static constexpr uint8_t KA_ONE_BAR = 0x34;
static constexpr uint8_t KA_NO_WIFI = 0x35;
static constexpr uint8_t KA_WLAN_OFF_ACK = 0x06;  // the STM32 hangs if a WLAN-off is not acknowledged

// A module that signs in twice loses its connection for 5 s, so after a restart of the ESP32 alone it
// stays signed in.
static bool is_power_on() {
#ifdef USE_ESP32
  return esp_reset_reason() == ESP_RST_POWERON;
#else
  return true;
#endif
}

static void publish(sensor::Sensor *s, float value) {
  if (s != nullptr)
    s->publish_state(value);
}
// For values that are read often: only changes are published.
static void publish_change(sensor::Sensor *s, float value) {
  if (s != nullptr && (!s->has_state() || s->get_raw_state() != value))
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
static uint16_t prop_of(const std::vector<uint8_t> &frame) { return frame.size() < 4 ? 0 : be16(frame.data() + 2); }

// Whether Home Assistant is connected; assumed true without the API.
static bool ha_connected() {
#ifdef USE_API
  return api::global_api_server != nullptr && api::global_api_server->is_connected();
#else
  return true;
#endif
}

void ECAM452::setup() {
  if (this->wlan_pin_ != nullptr)
    this->wlan_pin_->setup();
  this->sign_in_due_ = is_power_on();

  // Restore the TFT user names so the dropdown is populated before the machine reports them.
  StoredUserNames stored{};
  this->user_names_pref_ = global_preferences->make_preference<StoredUserNames>(0xECA45201);
  if (this->user_names_pref_.load(&stored)) {
    for (uint8_t i = 0; i < USER_SLOTS; i++)
      this->users_[i].name = stored.names[i];
  }
  this->bean_count_pref_ = global_preferences->make_preference<BeanCount>(0xECA45203);
  if (!this->bean_count_pref_.load(&this->bean_count_))
    this->bean_count_ = {};
  this->publish_beans_();
  this->apply_user_options_();
  this->apply_bean_options_();
  publish(this->wifi_state_text_sensor_, this->wlan_disabled_ ? "Disabled" : "Enabled");

  this->send_keepalive_();
  this->read_setting(ADDR_USER_CONF);
  this->read_telemetry_(TEL_SERIAL, 5);

  this->set_interval("keepalive", KEEPALIVE_INTERVAL_MS, [this] { this->send_keepalive_(); });
  this->set_interval("monitor", MONITOR_INTERVAL_MS, [this] { this->send_frame_(PROP_MONITOR, {}); });
  this->set_interval("telemetry", TELEMETRY_INTERVAL_MS, [this] { this->poll_telemetry_(); });
  // Settings changed on the TFT are only seen by polling; skip while brewing.
  this->set_interval("settings", SETTINGS_INTERVAL_MS, [this] {
    if (this->idle_for_poll_())
      this->read_settings_();
  });
  this->set_interval("profiles", PROFILES_INTERVAL_MS, [this] {
    if (this->idle_for_poll_())
      this->read_profiles_();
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

  const uint32_t interval = this->last_monitor_.is_standby() || this->last_monitor_.is_idle() ? DIAGNOSTICS_IDLE_MS
                                                                                             : DIAGNOSTICS_ACTIVE_MS;
  if (millis() - this->last_diagnostics_ms_ >= interval)
    this->poll_diagnostics_();

  if (!this->tx_queue_.empty() && millis() - this->last_tx_ms_ >= TX_PACE_MS) {
    this->send_raw_(this->tx_queue_.front());
    this->tx_queue_.pop_front();
    this->last_tx_ms_ = millis();
  }
}

void ECAM452::read_uart_() {
  uint8_t b;
  while (this->available() && this->read_byte(&b)) {
    uint8_t kind, number, state;
    if (this->install_ == Install::NONE && this->is_silent_ && this->answers_.receive(b, kind, number, state) &&
        kind == 'H')
      this->is_empty_ = (state & LOADER_WHOLE) == 0;
    if (this->rx_len_ == 0) {
      if (b == START_RX || b == START_SIGN_IN_RX)
        this->rx_buf_[this->rx_len_++] = b;
      continue;
    }
    this->rx_buf_[this->rx_len_++] = b;
    if (this->rx_buf_[0] == START_SIGN_IN_RX) {
      if (this->rx_buf_[1] != IDENTITY_LEN) {
        this->rx_len_ = 0;
      } else if (this->rx_len_ == IDENTITY_LEN + 1) {
        if (this->rx_buf_[2] == 0xee && xor8(this->rx_buf_, IDENTITY_LEN) == this->rx_buf_[IDENTITY_LEN]) {
          this->send_raw_({START_SIGN_IN_TX, 0x05, 0xee, 0x1f, 0x01, 0x60});
          ESP_LOGI(TAG, "Signed in at the power board");
        }
        this->rx_len_ = 0;
      }
      continue;
    }
    // Total length is len + 1. Using >= lets a corrupt len of 0 fail the CRC and resync
    // instead of jamming the parser.
    if (this->rx_len_ < 2 || this->rx_len_ < (size_t) this->rx_buf_[1] + 1)
      continue;
    const uint16_t calc = crc16(this->rx_buf_, this->rx_len_ - 2);
    if (calc == be16(this->rx_buf_ + this->rx_len_ - 2)) {
      this->dispatch_(this->rx_buf_, this->rx_len_);
    } else {
      ESP_LOGW(TAG, "CRC mismatch on %02x%02x", this->rx_buf_[2], this->rx_buf_[3]);
    }
    this->rx_len_ = 0;
  }
}

// The STM32 raises the EN-Pin to request WLAN off. React to the rising edge at once, but
// hold the state for a while after it drops so a short pulse is not missed.
void ECAM452::update_wlan_pin_() {
  if (this->wlan_pin_ == nullptr)
    return;
  const uint32_t now = millis();
  if (this->wlan_pin_->digital_read()) {
    this->wlan_last_high_ms_ = now;
    if (!this->wlan_disabled_) {
      ESP_LOGW(TAG, "EN-Pin (WLAN-disable request) went HIGH");
      this->set_wlan_disabled(true);
    }
  } else if (this->wlan_disabled_ && now - this->wlan_last_high_ms_ >= WLAN_OFF_HOLD_MS) {
    ESP_LOGW(TAG, "EN-Pin (WLAN-disable request) went LOW");
    this->set_wlan_disabled(false);
  }
}

// Signs in once after the power came on or the EN-Pin was high, and again if the STM32 reports a fault
// of the module.
void ECAM452::check_sign_in_(bool failed) {
  if (this->wlan_disabled_)
    return;
  if (!this->sign_in_due_ &&
      !(failed && (this->last_sign_in_ms_ == 0 || millis() - this->last_sign_in_ms_ >= SIGN_IN_RETRY_MS)))
    return;
  this->sign_in_due_ = false;
  this->last_sign_in_ms_ = millis();
  this->set_timeout("sign_in", SIGN_IN_DELAY_MS, [this] {
    if (this->wlan_disabled_)
      return;  // it is due again when the EN-Pin goes low
    uint8_t mac[6];
    get_mac_address_raw(mac);
    this->send_raw_(build_sign_in(mac));
  });
}

void ECAM452::set_wlan_disabled(bool disabled) {
  this->wlan_disabled_ = disabled;
  // The STM32 has forgotten the module.
  this->sign_in_due_ |= !disabled;
  publish(this->wifi_state_text_sensor_, disabled ? "Disabled" : "Enabled");
}

// ---------------------------------------------------------------------------
// TX
// ---------------------------------------------------------------------------

void ECAM452::send_raw_(const std::vector<uint8_t> &frame) {
  const uint16_t prop = prop_of(frame);
  // The port belongs to the installation.
  if (this->is_installing() && prop != PROP_FIRMWARE)
    return;
  // xx f0 goes to the TFT, one request at a time. The machine refuses the next one with e1 0f.
  // The keep-alive is never answered.
  if ((prop & 0xff) == 0xf0 && prop != PROP_KEEPALIVE) {
    if (frame != this->last_forward_)
      this->busy_retries_ = 0;
    this->last_forward_ = frame;
  }
  this->write_array(frame.data(), frame.size());
}

// e1 0f: the machine still waits for the TFT's answer to an earlier request and dropped this one.
void ECAM452::on_busy_() {
  if (this->last_forward_.empty())
    return;
  if (this->busy_retries_ >= BUSY_RETRIES_MAX) {
    ESP_LOGW(TAG, "Machine busy, giving up on %04x", prop_of(this->last_forward_));
    this->busy_retries_ = 0;
    this->last_forward_.clear();
    return;
  }
  this->busy_retries_++;
  this->tx_queue_.push_front(this->last_forward_);
  this->last_tx_ms_ = millis();
}

void ECAM452::poll_diagnostics_() {
  this->last_diagnostics_ms_ = millis();
  for (const auto &frame : this->tx_queue_) {
    if (prop_of(frame) == PROP_DIAGNOSTICS)
      return;
  }
  this->tx_queue_.push_front(build_frame(PROP_DIAGNOSTICS, {}));
}

void ECAM452::enqueue_(uint16_t prop, const std::vector<uint8_t> &data) {
  if (this->is_installing())
    return;
  if (this->tx_queue_.size() >= TX_QUEUE_MAX) {
    ESP_LOGW(TAG, "TX queue full, dropping %04x", prop);
    return;
  }
  this->tx_queue_.push_back(build_frame(prop, data));
}

void ECAM452::write_setting_(uint16_t addr, uint32_t value) {
  this->send_frame_(PROP_SETTING_WRITE, {(uint8_t) (addr >> 8), (uint8_t) addr, (uint8_t) (value >> 24),
                                         (uint8_t) (value >> 16), (uint8_t) (value >> 8), (uint8_t) value});
}

void ECAM452::set_user_conf_bit_(uint32_t bit, bool on) {
  if (!this->user_conf_known_) {
    ESP_LOGW(TAG, "Setting not changed: the machine has not reported its settings yet");
    this->read_setting(ADDR_USER_CONF);
    return;
  }
  if (on) {
    this->user_conf_ |= bit;
  } else {
    this->user_conf_ &= ~bit;
  }
  this->write_setting_(ADDR_USER_CONF, this->user_conf_);
}

void ECAM452::set_pin(uint32_t pin) {
  this->pin_ = pin;
  this->pin_known_ = true;
  this->write_setting_(ADDR_PIN, pin);
  this->read_setting(ADDR_PIN);
}

// Shows the ESP's WiFi link on the TFT: grey without WiFi, cloud grey without Home Assistant,
// otherwise bars by RSSI.
void ECAM452::send_keepalive_() {
  bool wifi_up = true;
  int rssi = -60;
#ifdef USE_WIFI
  if (wifi::global_wifi_component != nullptr) {
    wifi_up = wifi::global_wifi_component->is_connected();
    rssi = wifi::global_wifi_component->wifi_rssi();
  }
#endif
  uint8_t value;
  if (this->wlan_disabled_) {
    value = KA_WLAN_OFF_ACK;
  } else if (!wifi_up) {
    value = KA_NO_WIFI;
  } else if (!ha_connected()) {
    value = KA_CLOUD_DOWN;
  } else if (rssi >= -60) {
    value = KA_FULL_BARS;
  } else if (rssi >= -75) {
    value = KA_THREE_BARS;
  } else {
    value = KA_ONE_BAR;
  }
  this->send_frame_(PROP_KEEPALIVE, {value});
}

// ---------------------------------------------------------------------------
// Brewing
// ---------------------------------------------------------------------------

void ECAM452::brew(uint8_t drink_id) {
  if (find_brew(drink_id) == nullptr) {
    ESP_LOGW(TAG, "Unknown drink id 0x%02x", drink_id);
    return;
  }
  // Refuse up front what the STM32 would reject anyway.
  const MonitorPacket &m = this->last_monitor_;
  if (m.tank_missing || m.container_missing || m.water_empty() || m.grounds_full()) {
    ESP_LOGW(TAG, "Brew 0x%02x blocked: %s", drink_id,
             m.tank_missing        ? "water tank missing"
             : m.container_missing ? "grounds container missing"
             : m.water_empty()     ? "water empty"
                                   : "grounds container full");
    return;
  }
  const uint8_t accessory = required_accessory(drink_id);
  if (accessory != ACC_ANY && m.accessory != accessory) {
    ESP_LOGW(TAG, "Brew 0x%02x blocked: needs %s, attached: %s", drink_id, accessory_name(accessory),
             accessory_name(m.accessory));
    return;
  }
  if (accessory == ACC_HOT_MILK && m.milk_clean_required()) {
    ESP_LOGW(TAG, "Brew 0x%02x blocked: milk carafe needs cleaning", drink_id);
    return;
  }

  const bool standby = m.is_standby();
  if (!m.is_ready_to_brew() && !standby && m.op_type != STATE_TURNING_ON) {
    ESP_LOGW(TAG, "Brew 0x%02x blocked: the machine is busy (%s)", drink_id, state_name(m));
    return;
  }
  this->active_brew_id_ = drink_id;
  this->brew_seen_dispensing_ = false;
  this->pending_brew_id_ = 0;
  if (m.is_ready_to_brew()) {
    ESP_LOGI(TAG, "Brew 0x%02x: ready, sending recipe", drink_id);
    this->send_brew_recipe_(drink_id);
    return;
  }
  // The recipe follows as soon as the machine is ready.
  ESP_LOGI(TAG, "Brew 0x%02x: waiting for the machine (%s)", drink_id, state_name(m));
  if (standby)
    this->power_on();
  this->pending_brew_id_ = drink_id;
  this->pending_since_ms_ = millis();
}

void ECAM452::cancel() {
  this->pending_brew_id_ = 0;
  // The cancel frame is derived from the brew frame, so only a brew started here can be cancelled.
  const BrewCmd *cmd = find_brew(this->active_brew_id_);
  if (cmd == nullptr) {
    ESP_LOGW(TAG, "Cancel: no brew started from here");
    return;
  }
  this->send_raw_(brew_frame(*cmd, this->active_user_slot_, true));
  this->active_brew_id_ = 0;
  this->brew_seen_dispensing_ = false;
}

void ECAM452::power_toggle() {
  if (this->last_monitor_.is_standby()) {
    this->power_on();
  } else {
    this->power_off();
  }
}

void ECAM452::send_brew_recipe_(uint8_t drink_id) {
  if (const BrewCmd *cmd = find_brew(drink_id))
    this->send_raw_(brew_frame(*cmd, this->active_user_slot_));
}

// Send the recipe that waits for the machine once it is ready.
void ECAM452::update_pending_brew_() {
  if (this->pending_brew_id_ == 0)
    return;
  if (this->last_monitor_.is_ready_to_brew()) {
    this->send_brew_recipe_(this->pending_brew_id_);
    this->pending_brew_id_ = 0;
  } else if (millis() - this->pending_since_ms_ >= WAKE_TIMEOUT_MS) {
    ESP_LOGW(TAG, "Brew 0x%02x given up: the machine did not get ready", this->pending_brew_id_);
    this->pending_brew_id_ = 0;
    this->active_brew_id_ = 0;
  }
}

// ---------------------------------------------------------------------------
// Polling
// ---------------------------------------------------------------------------

bool ECAM452::idle_for_poll_() const {
  if (!this->settings_synced_ || this->pending_brew_id_ != 0)
    return false;
  return this->last_monitor_.progress == 0 && !this->last_monitor_.is_dispensing();
}

void ECAM452::poll_telemetry_() {
  this->send_beans_();
  this->read_telemetry_(TEL_DESCALE, 2);
  this->read_telemetry_(TEL_FILTER, 2);
  this->read_telemetry_(TEL_DESCALE_WATER, 2);
  this->read_telemetry_(TEL_SCALE, 2);
  this->read_telemetry_(TEL_COUNT_COFFEE, 10);
  this->read_telemetry_(TEL_COUNT_MILK, 7);
  this->read_telemetry_(TEL_COUNT_WATER, 2);
  this->read_telemetry_(TEL_COUNT_TEA, 1);
  this->read_telemetry_(TEL_USER1_CUPS, 1);
  this->read_telemetry_(TEL_BEVERAGE_WATER, 8);
  this->read_telemetry_(TEL_GROUNDS_PERCENT, 1);
  this->read_telemetry_(TEL_MILK_CLEANINGS, 2);
  this->read_telemetry_(TEL_SERIAL, 5);
}

// Frequently changed settings.
void ECAM452::read_settings_() {
  this->enqueue_(PROP_FIRMWARE, {});
  this->read_setting(ADDR_TEMPERATURE);
  this->read_setting(ADDR_AUTO_OFF);
  this->read_setting(ADDR_WATER_HARDNESS);
  this->read_setting(ADDR_USER_CONF);
  this->read_active_user_();
  // A BeanAdapt switch on the TFT is only visible in the ba f0 active flag.
  this->read_all_beanadapt_();
}

// Rarely changed items.
void ECAM452::read_profiles_() {
  this->read_setting(ADDR_PIN);
  this->read_telemetry_(TEL_SERIAL, 5);
  this->read_all_favorites_();
  this->read_user_profiles_();
  this->refresh_selected_recipe();
}

// ---------------------------------------------------------------------------
// RX
// ---------------------------------------------------------------------------

void ECAM452::dispatch_(const uint8_t *frame, size_t len) {
  if (len < 4)
    return;
  this->last_frame_ms_ = millis();
  if (this->is_silent_) {
    this->is_silent_ = false;
    this->is_empty_ = false;
    this->send_frame_(PROP_FIRMWARE, {});
  }
  switch (be16(frame + 2)) {
    case PROP_FIRMWARE:
      this->on_firmware_(frame, len);
      break;
    case PROP_MONITOR:
      this->on_monitor_(frame, len);
      break;
    case PROP_TELEMETRY:
      this->on_telemetry_(frame, len);
      break;
    case PROP_SETTING_WRITE:
      this->on_pin_query_(frame, len);
      break;
    case PROP_SETTING_READ:
      this->on_setting_(frame, len);
      break;
    case PROP_PROFILE_READ:
      this->on_profile_setting_(frame, len);
      break;
    case PROP_DIAGNOSTICS:
      this->on_diagnostics_(frame, len);
      break;
    case PROP_RECIPE:
      this->on_recipe_answer_(frame, len);
      break;
    case PROP_BEAN_READ:
      this->on_beanadapt_(frame, len);
      break;
    case PROP_BEAN_ACTIVE:
      this->on_bean_active_(frame, len);
      break;
    case PROP_RECIPE_READ:
      this->on_recipe_(frame, len);
      break;
    case PROP_USER_LIST:
      this->on_user_profiles_(frame, len);
      break;
    case PROP_USER_ACTIVE:
      this->on_user_active_(frame, len);
      break;
    case PROP_FAVORITES:
      this->on_favorites_(frame, len);
      break;
    case PROP_BUSY:
      this->on_busy_();
      break;
    default:
      this->log_unknown_(frame, len);
      break;
  }
}

// Log each undecoded prop once, so new commands surface in the log.
void ECAM452::log_unknown_(const uint8_t *frame, size_t len) {
  static constexpr uint16_t IGNORED[] = {0xa8f0, 0xaaf0, 0xe8f0, 0xe9f0, 0xedf0, 0x84f0, 0xbbf0, 0xa5f0};
  const uint16_t prop = be16(frame + 2);
  if (std::find(std::begin(IGNORED), std::end(IGNORED), prop) != std::end(IGNORED))
    return;
  if (std::find(this->logged_unknown_.begin(), this->logged_unknown_.end(), prop) != this->logged_unknown_.end())
    return;
  if (this->logged_unknown_.size() < MAX_LOGGED_UNKNOWN)
    this->logged_unknown_.push_back(prop);
  char hex[format_hex_size(sizeof(this->rx_buf_))];
  ESP_LOGW(TAG, "Unknown prop %04x (%u bytes): %s", prop, (unsigned) len, format_hex_to(hex, frame, len));
}

void ECAM452::on_monitor_(const uint8_t *frame, size_t len) {
  const MonitorPacket p = parse_monitor(frame, len);
  // A drink that waits for beans tells that the hopper is empty, whatever was counted.
  if (p.has(ALARM_NO_COFFEE) && !this->last_monitor_.has(ALARM_NO_COFFEE)) {
    this->bean_count_.empty = true;
    this->bean_count_pref_.save(&this->bean_count_);
    this->publish_beans_();
  }
  this->last_monitor_ = p;
  this->check_sign_in_(p.has(ALARM_MODULE));

  // The STM32 is up: populate the controls with the machine's values.
  if (!this->settings_synced_) {
    this->settings_synced_ = true;
    this->read_settings_();
    this->read_profiles_();
  }

  const uint32_t sig = encode_uint32(p.accessory, p.op_type, p.sub_state, p.progress);
  if (sig != this->last_monitor_sig_) {
    this->last_monitor_sig_ = sig;
    ESP_LOGD(TAG, "Monitor acc=%02x op=%02x sub=%02x prog=%u ready=%d alarms=%08x", p.accessory, p.op_type,
             p.sub_state, p.progress, p.is_ready_to_brew(), (unsigned) p.alarms);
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

  if (this->water_level_text_sensor_ != nullptr) {
    const char *level = p.tank_missing       ? "Tank missing"
                        : p.water_empty()    ? "Empty"
                        : p.water_above_mark ? "Above level 1"
                                             : "Below level 1";
    publish(this->water_level_text_sensor_, level);
  }
}

// Every puck adds its thickness to the grounds counter, also one that was thrown away. The
// counter begins at 0 again when the container was emptied.
void ECAM452::count_beans_(uint32_t grounds) {
  BeanCount &count = this->bean_count_;
  if (count.known && grounds == count.grounds)
    return;
  if (count.known) {
    const uint32_t added = grounds > count.grounds ? grounds - count.grounds : grounds;
    // The machine calls a thinner puck empty, and a container that is called full has got no coffee.
    if (added >= PUCK_MIN && (grounds != GROUNDS_FORCED || added <= PUCK_MAX)) {
      // Coffee after an empty hopper: somebody has filled it up.
      if (count.empty) {
        count.empty = false;
        count.edges = 0;
      }
      count.edges += added;
    }
  }
  count.grounds = grounds;
  count.known = true;
  this->bean_count_pref_.save(&count);
  this->publish_beans_();
}

void ECAM452::beans_refilled() {
  this->bean_count_.edges = 0;
  this->bean_count_.empty = false;
  this->bean_count_pref_.save(&this->bean_count_);
  this->publish_beans_();
  this->send_beans_();
}

float ECAM452::beans_left_() const {
  if (this->bean_count_.empty)
    return 0.0f;
  return std::max(0.0f, std::round(this->bean_capacity_ - this->bean_count_.edges * GRAMS_PER_EDGE));
}

void ECAM452::publish_beans_() {
  publish_change(this->beans_left_sensor_, this->beans_left_());
  publish(this->beans_low_binary_sensor_, this->beans_left_() < BEANS_LOW_GRAMS);
}

// The power board forgets it after two minutes.
void ECAM452::send_beans_() {
  const uint8_t low = this->beans_left_() < BEANS_LOW_GRAMS ? 1 : 0;
  this->enqueue_(PROP_SETTING_WRITE, {(uint8_t) (ADDR_BEANS_LOW >> 8), (uint8_t) ADDR_BEANS_LOW, 0, 0, 0, low});
}

// 83 f0: d0 07 83 f0 [01] [code] [crc 2]. Code 0 = accepted, 5 = too little water for the drink.
void ECAM452::on_recipe_answer_(const uint8_t *frame, size_t len) {
  if (len < 8 || frame[4] != 0x01 || frame[5] == 0x00)
    return;
  ESP_LOGW(TAG, "Drink refused by the machine, code %02x%s", frame[5],
           frame[5] == 0x05 ? " (too little water)" : "");
  this->active_brew_id_ = 0;
}

// 7a 0f, answered by the power board itself, also in standby.
void ECAM452::on_diagnostics_(const uint8_t *frame, size_t len) {
  DiagnosticsPacket p;
  if (!parse_diagnostics(frame, len, p))
    return;
  publish_change(this->boiler_temperature_sensor_, p.boiler);
  publish_change(this->boiler_target_sensor_, p.target);
  publish_change(this->heater_level_sensor_, p.heater_level * 10);
  publish_change(this->heater_power_sensor_, std::round(p.heater_power()));
  publish_change(this->mains_voltage_sensor_, p.voltage);
  publish_change(this->mains_frequency_sensor_, p.frequency);
  publish_change(this->brew_unit_position_sensor_, p.position);
  publish_change(this->water_flow_sensor_, p.flow);
  publish_change(this->dispensed_water_sensor_, p.volume);
  publish_change(this->water_left_sensor_, p.water_left);
  publish_change(this->puck_thickness_sensor_, p.puck);
  publish_change(this->puck_thickness_wanted_sensor_, p.puck_wanted);
  // In minutes, so that it does not change with every packet.
  publish_change(this->until_off_sensor_, std::ceil(p.until_off / 60.0f));
  publish(this->heater_binary_sensor_, p.heater);
  publish(this->pump_binary_sensor_, p.pump);
  publish(this->grinder_binary_sensor_, p.grinder);
  publish(this->brew_unit_motor_binary_sensor_, p.motor_up || p.motor_home);
  publish(this->boiler_valve_binary_sensor_, p.valve_boiler);
  publish(this->outlet_valve_binary_sensor_, p.valve_outlet);
  publish(this->last_fault_text_sensor_, fault_text(p.fault));
  publish(this->reset_cause_text_sensor_, reset_text(p.reset_cause));
}

// a1 0f: d0 [len] a1 0f [addr 2] [uint32 BE words] [crc 2]
void ECAM452::on_telemetry_(const uint8_t *frame, size_t len) {
  if (len < 8)
    return;
  const uint16_t addr = be16(frame + 4);
  const uint8_t *data = frame + 6;
  const size_t data_len = len - 8;
  ESP_LOGV(TAG, "Telemetry 0x%04x, %u bytes", addr, (unsigned) data_len);
  auto word = [&](size_t i) -> uint32_t { return i * 4 + 4 <= data_len ? be32(data + i * 4) : 0; };

  switch (addr) {
    case TEL_DESCALE:  // word 1 is not a reliable hardness reading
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
      if (data_len < 8)
        break;
      publish_change(this->grounds_bin_level_sensor_, percent_of(word(1), GROUNDS_FULL));
      this->count_beans_(word(1));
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
      publish_change(this->total_black_coffee_sensor_, word(4));
      publish_change(this->total_espresso_sensor_, word(5));
      publish_change(this->total_coffee_sensor_, word(6));
      break;
    case TEL_COUNT_MILK:
      publish_change(this->total_cappuccino_sensor_, word(0));
      publish_change(this->total_latte_sensor_, word(1));
      break;
    case TEL_COUNT_WATER:
      publish_change(this->total_hot_water_sensor_, word(1));
      break;
    case TEL_COUNT_TEA:
      publish_change(this->total_tea_sensor_, word(0));
      break;
    case TEL_USER1_CUPS:
      publish_change(this->cups_user_1_sensor_, word(0));
      break;
    case TEL_SERIAL:  // 19 ASCII bytes, mostly from the machine's boot push
      if (data_len >= 19) {
        std::string serial((const char *) data, 19);
        while (!serial.empty() && (serial.back() == '\0' || serial.back() == ' '))
          serial.pop_back();
        publish(this->serial_text_sensor_, serial);
      }
      break;
  }
}

// 95 0f: d0 [len] 95 0f [addr 2] [value 4] [crc 2]
void ECAM452::on_setting_(const uint8_t *frame, size_t len) {
  if (len < 12)
    return;
  const uint16_t addr = be16(frame + 4);
  const uint32_t value = be32(frame + 6);
  ESP_LOGD(TAG, "Setting 0x%04x = %u", addr, (unsigned) value);
  switch (addr) {
    case ADDR_TEMPERATURE:
      publish_select_index(this->temperature_select_, value);
      break;
    case ADDR_AUTO_OFF:
      publish_select_index(this->auto_off_select_, value);
      break;
    case ADDR_WATER_HARDNESS:
      publish_select_index(this->water_hardness_select_, value);
      break;
    case ADDR_USER_CONF:
      this->user_conf_ = value;
      this->user_conf_known_ = true;
      if (this->energy_saving_switch_ != nullptr)
        this->energy_saving_switch_->publish_state(value & USER_CONF_ENERGY_SAVING);
      if (this->beep_switch_ != nullptr)
        this->beep_switch_->publish_state(value & USER_CONF_BEEP);
      break;
    case ADDR_PIN:
      this->pin_ = value;
      this->pin_known_ = true;
      break;
  }
}

// ---------------------------------------------------------------------------
// Firmware of the power board
// ---------------------------------------------------------------------------

bool ECAM452::install(const uint8_t *file, size_t length) {
  if (this->is_installing() || length <= FILE_HEAD)
    return false;
  const MonitorPacket &m = this->last_monitor_;
  if (!this->is_silent_ && !m.is_standby()) {
    ESP_LOGW(TAG, "Installation refused: turn the machine off first");
    return false;
  }
  ESP_LOGI(TAG, "Installing a firmware on the power board");
  this->file_ = file;
  this->file_length_ = length;
  this->tx_queue_.clear();
  this->last_forward_.clear();
  this->pending_brew_id_ = 0;
  this->rx_len_ = 0;
  this->firmware_.clear();
  // Each installation without a firmware needs a new answer of the loader.
  this->is_empty_ = false;
  // A power board without a firmware is in its loader already.
  this->restarts_left_ = this->is_silent_ ? 0 : RESTARTS;
  if (this->is_silent_) {
    this->begin_install_(Install::RUNNING, REPLUG_MS);
  } else {
    this->begin_install_(Install::RESTARTING, 0);
  }
  this->is_silent_ = true;
  return true;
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
  // The answer changes the step, see on_firmware_().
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
    this->begin_install_(Install::RUNNING, REPLUG_MS);
    return;
  }
  this->install_tries_++;
  this->last_install_ms_ = now;
  this->send_frame_(PROP_FIRMWARE, is_starting ? std::vector<uint8_t>{} : std::vector<uint8_t>{0xb0, 0x07});
}

void ECAM452::end_install_(const char *error) {
  if (error == nullptr) {
    ESP_LOGI(TAG, "The firmware is sent, the power board starts it");
  } else {
    ESP_LOGE(TAG, "Installation failed: %s", error);
  }
  this->install_ = Install::NONE;
  this->installer_.end();
  this->rx_len_ = 0;
  this->last_look_ms_ = millis();
  // The machine starts anew, and with it all that was read.
  this->settings_synced_ = false;
  this->sign_in_due_ = true;
}

// f5 0f: d0 09 f5 0f [major] [minor] [patch] [state] [crc 2]
void ECAM452::on_firmware_(const uint8_t *frame, size_t len) {
  if (len < 10)
    return;
  const uint8_t state = frame[7];
  if (this->install_ == Install::RESTARTING) {
    if (state == FIRMWARE_RESTARTS) {
      this->begin_install_(Install::RUNNING, RESTART_MS);
    } else if (state == FIRMWARE_REFUSES) {
      this->end_install_("the machine is not in standby, or still stores its settings");
    }
    return;
  }
  // Only a whole firmware answers.
  if (this->install_ == Install::STARTING)
    this->end_install_(nullptr);
  char version[16];
  snprintf(version, sizeof(version), "%u.%u.%u", frame[4], frame[5], frame[6]);
  if (this->firmware_ != version)
    ESP_LOGI(TAG, "Firmware of the power board: %s", version);
  this->firmware_ = version;
}

// A silent power board may be in its loader without a firmware.
void ECAM452::watch_link_() {
  const uint32_t now = millis();
  if (!this->is_silent_ && now - this->last_frame_ms_ >= SILENT_MS) {
    ESP_LOGW(TAG, "The power board does not answer");
    this->is_silent_ = true;
    this->firmware_.clear();
    this->last_look_ms_ = now;
  }
  if (!this->is_silent_ || now - this->last_look_ms_ < LOOK_MS)
    return;
  this->last_look_ms_ = now;
  this->write_array(Installer::frame('H', 0, {}));
}

// On WLAN re-enable the STM32 asks for the PIN (90 0f 00 d2) and hangs until it is echoed.
// Rate-limited so it cannot loop with our own PIN writes.
void ECAM452::on_pin_query_(const uint8_t *frame, size_t len) {
  // An unread PIN is not echoed, it would set the PIN to 0.
  if (len < 8 || !this->pin_known_ || be16(frame + 4) != ADDR_PIN || millis() - this->last_pin_reply_ms_ <= PIN_REPLY_MIN_GAP_MS)
    return;
  this->last_pin_reply_ms_ = millis();
  ESP_LOGI(TAG, "STM32 PIN query, echoing the stored PIN");
  this->write_setting_(ADDR_PIN, this->pin_);
}

}  // namespace esphome::ecam452
