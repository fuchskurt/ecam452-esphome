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

#include "firmware_update.h"
#ifdef USE_UPDATE

#include "esphome/core/hal.h"
#include "esphome/core/log.h"

namespace esphome::ecam452 {

static const char *const TAG = "ecam452.update";

// Time until an installed firmware tells its version.
static const uint32_t START_MS = 15000;
// Time after which a silent machine can be installed again.
static const uint32_t SILENT_MS = 60000;
static const char *const UNKNOWN = "unknown";
// Installations that begin by themselves, because the power board has no firmware.
static const uint8_t REPAIRS = 3;
// Steps in which the progress is told, in percent.
static const float STEP = 5.0f;

void FirmwareUpdate::setup() {
  this->update_info_.title = "ECAM452 power board";
  this->update_info_.latest_version = this->version_;
  this->heard_ = millis();
  this->parent_->set_offer(Part::POWER, parse_version(this->version_));
}

void FirmwareUpdate::dump_config() {
  if (this->file_ == nullptr) {
    ESP_LOGCONFIG(TAG, "Firmware for the power board: none");
    return;
  }
  ESP_LOGCONFIG(TAG,
                "Firmware for the power board:\n"
                "  Version: %s\n"
                "  Size: %u bytes",
                this->version_, static_cast<unsigned>(this->length_));
}

void FirmwareUpdate::loop() {
  if (this->parent_->is_installing()) {
    const float progress = this->parent_->get_install_progress();
    if (this->state_ != update::UPDATE_STATE_INSTALLING || progress >= this->update_info_.progress + STEP) {
      this->update_info_.has_progress = true;
      this->update_info_.progress = progress;
      this->tell_(update::UPDATE_STATE_INSTALLING);
    }
    this->is_waiting_ = true;
    this->since_ = millis();
    this->heard_ = this->since_;
    return;
  }
  // One after the other.
  if (this->parent_->is_installing_display())
    return;
  // The machine and this ESP32 were unplugged for an installation. The loader listens only at the start.
  if (this->parent_->is_install_waiting()) {
    if (this->file_ == nullptr)
      this->parent_->forget_install();
    this->perform(true);
    return;
  }
  // An installation that has lost its supply goes on by itself.
  if (this->file_ != nullptr && this->parent_->is_empty() && this->repairs_ < REPAIRS) {
    this->repairs_++;
    ESP_LOGW(TAG, "The power board has no firmware");
    this->perform(true);
    return;
  }
  const std::string &version = this->parent_->get_firmware();
  if (this->is_waiting_) {
    if (version.empty() && !this->parent_->is_empty() && millis() - this->since_ < START_MS)
      return;
    this->is_waiting_ = false;
    this->check();
  } else if (!version.empty() && version != this->update_info_.current_version) {
    this->check();
  } else if (!this->parent_->is_silent()) {
    this->heard_ = millis();
  } else if (this->update_info_.current_version != UNKNOWN && millis() - this->heard_ >= SILENT_MS) {
    this->update_info_.current_version = UNKNOWN;
    this->check();
  }
}

void FirmwareUpdate::check() {
  if (this->parent_->is_installing())
    return;
  const std::string &version = this->parent_->get_firmware();
  this->update_info_.has_progress = false;
  this->update_info_.progress = 0.0f;
  if (!version.empty()) {
    this->repairs_ = 0;
    this->update_info_.current_version = version;
  } else if (this->parent_->is_empty()) {
    this->update_info_.current_version = "none";
  } else if (this->state_ == update::UPDATE_STATE_INSTALLING) {
    this->update_info_.current_version = UNKNOWN;
  }
  if (this->update_info_.current_version.empty())
    return;
  if (this->file_ == nullptr) {
    this->update_info_.latest_version = this->update_info_.current_version;
    this->tell_(update::UPDATE_STATE_NO_UPDATE);
    return;
  }
  const bool is_new = this->update_info_.current_version != this->update_info_.latest_version;
  this->tell_(is_new ? update::UPDATE_STATE_AVAILABLE : update::UPDATE_STATE_NO_UPDATE);
  // An automation that installs must not repeat a failed installation without an end.
  if (!is_new || version.empty() || this->is_told_)
    return;
  this->is_told_ = true;
  this->get_update_available_trigger()->trigger(this->update_info_);
}

void FirmwareUpdate::perform(bool force) {
  if (this->state_ != update::UPDATE_STATE_AVAILABLE && !force)
    return;
  if (this->file_ == nullptr) {
    this->parent_->tell_request("Update refused: this ESP32 has no firmware for the power board");
    return;
  }
  if (!this->parent_->install(this->file_, this->length_))
    this->publish_state();
}

void FirmwareUpdate::tell_(update::UpdateState state) {
  this->state_ = state;
  this->publish_state();
}

}  // namespace esphome::ecam452

#endif
