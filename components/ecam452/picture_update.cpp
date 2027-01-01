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
#include "picture_update.h"
#ifdef USE_ECAM452_PICTURES

#include "esphome/core/hal.h"
#include "esphome/core/log.h"

namespace esphome::ecam452 {

static const char *const TAG = "ecam452.pictures";

// Until the first look at the file, so that the network is there, between two looks, and after one that failed.
static const uint32_t FIRST_MS = 30000;
static const uint32_t LOOK_MS = 6 * 3600 * 1000;
static const uint32_t AGAIN_MS = 600 * 1000;
// Without the whole head.
static const uint32_t STALL_MS = 15000;
// Steps in which the progress is told, in percent.
static const float STEP = 1.0f;

void HttpSource::open(size_t offset, size_t length) {
  this->close();
  char range[40];
  snprintf(range, sizeof(range), "bytes=%u-%u", static_cast<unsigned>(offset),
           static_cast<unsigned>(offset + length - 1));
  this->offset_ = offset;
  this->has_begun_ = false;
  this->answer_ = this->request_->begin(this->url_, "GET", "", {{"Range", range}}, {}, this->request_->get_timeout());
}

int HttpSource::read(uint8_t *into, size_t length) {
  if (this->answer_ == nullptr)
    return -1;
  if (!this->has_begun_) {
    const http_request::HttpRequestProgress progress = this->answer_->poll();
    if (progress == http_request::HttpRequestProgress::HTTP_REQUEST_PROGRESS_PENDING)
      return 0;
    if (progress == http_request::HttpRequestProgress::HTTP_REQUEST_PROGRESS_FAILED)
      return -1;
    // A server that knows no parts sends the whole file.
    const int status = this->answer_->status_code;
    if (status != http_request::HTTP_STATUS_PARTIAL_CONTENT &&
        !(status == http_request::HTTP_STATUS_OK && this->offset_ == 0)) {
      ESP_LOGW(TAG, "The server answers with the status %d", status);
      return -1;
    }
    this->has_begun_ = true;
  }
  return this->answer_->read_available(into, length);
}

void HttpSource::close() {
  if (this->answer_ == nullptr)
    return;
  this->answer_->end();
  this->answer_ = nullptr;
}

void PictureUpdate::setup() {
  this->update_info_.title = "ECAM452 pictures of the display";
  this->looked_ = millis();
  this->wait_ = FIRST_MS;
}

void PictureUpdate::loop() {
  const PictureInstaller &pictures = this->parent_->get_pictures();
  if (pictures.is_running()) {
    // The installation has read the head, too.
    if (pictures.version() != 0 && pictures.version() != this->latest_) {
      this->take_(pictures.version());
      this->update_info_.latest_version = DisplayInstaller::version_text(this->latest_);
      this->state_ = update::UPDATE_STATE_UNKNOWN;  // so that it is told
    }
    const float progress = pictures.progress();
    if (this->state_ != update::UPDATE_STATE_INSTALLING || progress >= this->update_info_.progress + STEP) {
      this->update_info_.has_progress = true;
      this->update_info_.progress = progress;
      this->state_ = update::UPDATE_STATE_INSTALLING;
      this->publish_state();
    }
    return;
  }
  if (this->is_reading_) {
    this->read_head_();
  } else if (this->has_file_ && millis() - this->looked_ >= this->wait_) {
    this->check();
  }
  // A display that restarts tells its version again soon.
  const bool is_known = this->is_known_ || this->parent_->knows_pictures();
  const uint32_t current = this->parent_->knows_pictures() ? this->parent_->get_pictures_version() : this->current_;
  if (is_known != this->is_known_ || current != this->current_ || this->state_ == update::UPDATE_STATE_INSTALLING) {
    this->is_known_ = is_known;
    this->current_ = current;
    this->tell_();
  }
}

void PictureUpdate::check() {
  if (!this->has_file_ || this->is_reading_ || this->parent_->get_pictures().is_running() ||
      this->parent_->is_installing() || this->parent_->is_installing_display() || !this->parent_->may_connect())
    return;
  this->head_.clear();
  this->is_reading_ = true;
  this->looked_ = millis();
  this->source_.open(0, PictureHead::LENGTH);
}

void PictureUpdate::read_head_() {
  uint8_t bytes[PictureHead::LENGTH];
  const int count = this->source_.read(bytes, sizeof(bytes) - this->head_.size());
  if (count > 0)
    this->head_.insert(this->head_.end(), bytes, bytes + count);
  const bool is_whole = this->head_.size() == PictureHead::LENGTH;
  if (!is_whole && count >= 0 && millis() - this->looked_ < STALL_MS)
    return;
  this->source_.close();
  this->is_reading_ = false;
  this->looked_ = millis();
  PictureHead head;
  if (!is_whole || !PictureHead::parse(this->head_, head)) {
    ESP_LOGW(TAG, "The file with the pictures %s", is_whole ? "is none for this display" : "cannot be loaded");
    this->wait_ = AGAIN_MS;
    return;
  }
  if (this->take_(head.version))
    this->tell_();
}

bool PictureUpdate::take_(uint32_t version) {
  this->wait_ = LOOK_MS;
  if (version == this->latest_)
    return false;
  this->latest_ = version;
  this->parent_->set_offer(Part::PICTURES, version);
  return true;
}

void PictureUpdate::tell_() {
  if (!this->is_known_)
    return;
  this->update_info_.has_progress = false;
  this->update_info_.progress = 0.0f;
  this->update_info_.current_version = this->current_ == 0 ? "none" : DisplayInstaller::version_text(this->current_);
  this->update_info_.latest_version =
      this->latest_ == 0 ? this->update_info_.current_version : DisplayInstaller::version_text(this->latest_);
  const bool is_new = this->latest_ != 0 && this->latest_ != this->current_;
  this->state_ = is_new ? update::UPDATE_STATE_AVAILABLE : update::UPDATE_STATE_NO_UPDATE;
  this->publish_state();
  // An automation that installs must not repeat a failed installation without an end.
  if (!is_new || this->is_told_)
    return;
  this->is_told_ = true;
  this->get_update_available_trigger()->trigger(this->update_info_);
}

void PictureUpdate::perform(bool force) {
  if (this->state_ != update::UPDATE_STATE_AVAILABLE && !force)
    return;
  if (!this->has_file_) {
    this->parent_->tell_request("Pictures refused: the configuration has no file");
    return;
  }
  // The installation reads the head itself.
  if (this->is_reading_) {
    this->source_.close();
    this->is_reading_ = false;
  }
  if (!this->parent_->install_pictures(&this->source_))
    this->publish_state();
}

}  // namespace esphome::ecam452

#endif
