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

#include "display_update.h"
#ifdef USE_UPDATE

#include "esphome/core/hal.h"
#include "esphome/core/log.h"

namespace esphome::ecam452 {

static const char *const TAG = "ecam452.display";

// Time after which the version of a silent display is not known any more.
static const uint32_t SILENT_MS = 60000;
static const char *const UNKNOWN = "unknown";
static const char *const EMPTY = "none";
// Installations that begin by themselves, because the display has no firmware.
static const uint8_t REPAIRS = 3;
// Steps in which the progress is told, in percent.
static const float STEP = 2.0f;

void DisplayUpdate::setup() {
  this->update_info_.title = "ECAM452 display board";
  this->update_info_.latest_version = this->version_;
  this->heard_ = millis();
  this->parent_->set_offer(Part::DISPLAY, parse_version(this->version_));
}

void DisplayUpdate::dump_config() {
  if (this->file_ == nullptr) {
    ESP_LOGCONFIG(TAG, "Firmware for the display board: none");
    return;
  }
  ESP_LOGCONFIG(TAG,
                "Firmware for the display board:\n"
                "  Version: %s\n"
                "  Size: %u bytes",
                this->version_, static_cast<unsigned>(this->length_));
}

void DisplayUpdate::loop() {
  const DisplayInstaller &display = this->parent_->get_display();
  if (this->parent_->is_installing_display()) {
    const float progress = display.progress();
    if (this->state_ != update::UPDATE_STATE_INSTALLING || progress >= this->update_info_.progress + STEP) {
      this->update_info_.has_progress = true;
      this->update_info_.progress = progress;
      this->tell_(update::UPDATE_STATE_INSTALLING);
    }
    this->heard_ = millis();
    return;
  }
  if (this->file_ != nullptr && this->parent_->is_display_waiting() &&
      this->parent_->resume_display(this->file_, this->length_))
    return;
  if (this->file_ != nullptr && this->parent_->is_display_empty() && this->repairs_ < REPAIRS) {
    this->repairs_++;
    ESP_LOGW(TAG, "The display has no firmware");
    if (this->parent_->install_display(this->file_, this->length_))
      return;
  }
  const std::string version = this->parent_->is_display_empty() ? EMPTY : display.version();
  if (!this->parent_->is_display_silent())
    this->heard_ = millis();
  if (!version.empty() && version != this->update_info_.current_version) {
    this->check();
  } else if (this->state_ == update::UPDATE_STATE_INSTALLING) {
    this->check();
  } else if (this->update_info_.current_version != UNKNOWN && millis() - this->heard_ >= SILENT_MS) {
    this->update_info_.current_version = UNKNOWN;
    this->check();
  }
}

void DisplayUpdate::check() {
  if (this->parent_->is_installing_display())
    return;
  const std::string version = this->parent_->get_display().version();
  this->update_info_.has_progress = false;
  this->update_info_.progress = 0.0f;
  if (!version.empty()) {
    this->update_info_.current_version = version;
  } else if (this->parent_->is_display_empty()) {
    this->update_info_.current_version = EMPTY;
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

void DisplayUpdate::perform(bool force) {
  if (this->state_ != update::UPDATE_STATE_AVAILABLE && !force)
    return;
  if (this->file_ == nullptr) {
    this->parent_->tell_request("Display update refused: this ESP32 has no firmware for the display");
    return;
  }
  if (!this->parent_->install_display(this->file_, this->length_))
    this->publish_state();
}

void DisplayUpdate::tell_(update::UpdateState state) {
  this->state_ = state;
  this->publish_state();
}

}  // namespace esphome::ecam452

#endif
