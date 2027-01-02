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

#include "machine_update.h"
#ifdef USE_ECAM452_UPDATE

#include "esphome/components/sha256/sha256.h"
#include "esphome/core/hal.h"
#include "esphome/core/log.h"

#include <esp_ota_ops.h>

#include <cinttypes>

namespace esphome::ecam452 {

static const char *const TAG = "ecam452.update";

static constexpr uint32_t ORDER_KEY = 0xECA45207;
// Between two looks at what the entity shows.
static constexpr uint32_t PUBLISH_MS = 250;
// Steps of the progress in percent.
static constexpr float STEP = 1.0f;

// ---------------------------------------------------------------------------
// Web server
// ---------------------------------------------------------------------------

void HttpServer::open(size_t offset, size_t length) {
  this->close();
  this->offset_ = offset;
  this->length_ = length;
  this->has_begun_ = false;
  this->is_open_ = true;
  this->lookup_.begin(this->url_);
}

// Returns false if the request cannot be sent.
bool HttpServer::connect_() {
  // The machine can have started a drink since open().
  if (!this->machine_->may_connect())
    return true;
  const NameLookup::State state = this->lookup_.poll();
  if (state != NameLookup::State::FOUND)
    return state == NameLookup::State::PENDING;
  std::vector<http_request::Header> headers;
  if (this->length_ > 0) {
    char range[40];
    snprintf(range, sizeof(range), "bytes=%u-%u", static_cast<unsigned>(this->offset_),
             static_cast<unsigned>(this->offset_ + this->length_ - 1));
    headers.push_back({"Range", range});
  }
  this->answer_ = this->request_->begin(this->url_.c_str(), "GET", "", headers, {}, this->request_->get_timeout());
  return this->answer_ != nullptr;
}

int HttpServer::read(uint8_t *into, size_t length) {
  if (!this->is_open_)
    return -1;
  if (this->answer_ == nullptr)
    return this->connect_() ? 0 : -1;
  if (!this->has_begun_) {
    const http_request::HttpRequestProgress progress = this->answer_->poll();
    if (progress == http_request::HttpRequestProgress::HTTP_REQUEST_PROGRESS_PENDING)
      return 0;
    if (progress == http_request::HttpRequestProgress::HTTP_REQUEST_PROGRESS_FAILED)
      return -1;
    // A server without support for Range sends the whole file.
    const int status = this->answer_->status_code;
    if (status != http_request::HTTP_STATUS_PARTIAL_CONTENT &&
        !(status == http_request::HTTP_STATUS_OK && this->offset_ == 0)) {
      ESP_LOGW(TAG, "Status %d for %s", status, this->url_.c_str());
      return -1;
    }
    this->has_begun_ = true;
  }
  return this->answer_->read_available(into, length);
}

void HttpServer::close() {
  this->is_open_ = false;
  if (this->answer_ == nullptr)
    return;
  this->answer_->end();
  this->answer_ = nullptr;
}

bool HttpServer::is_whole() const {
  return this->answer_ != nullptr && this->has_begun_ && this->answer_->is_read_complete();
}

// ---------------------------------------------------------------------------
// Flash
// ---------------------------------------------------------------------------

bool OtaFlash::claim() {
#ifdef USE_OTA
  if (!this->lock_.is_held() && !this->lock_.try_acquire())
    return false;
#endif
  // The other partition is the way back while a new firmware of the ESP32 is on trial.
  esp_ota_img_states_t state;
  if (esp_ota_get_state_partition(esp_ota_get_running_partition(), &state) == ESP_OK &&
      state == ESP_OTA_IMG_PENDING_VERIFY) {
    this->release();
    return false;
  }
  this->partition_ = esp_ota_get_next_update_partition(nullptr);
  if (this->partition_ == nullptr || this->partition_->size < FirmwareStore::SIZE)
    return true;
  this->start_ = this->partition_->size - FirmwareStore::SIZE;
  const esp_err_t error = esp_partition_mmap(this->partition_, this->start_, FirmwareStore::SIZE,
                                             ESP_PARTITION_MMAP_DATA, &this->data_, &this->handle_);
  if (error != ESP_OK) {
    ESP_LOGE(TAG, "The OTA partition cannot be mapped: %s", esp_err_to_name(error));
    this->data_ = nullptr;
  }
  return true;
}

void OtaFlash::release() {
  if (this->data_ != nullptr)
    esp_partition_munmap(this->handle_);
  this->data_ = nullptr;
#ifdef USE_OTA
  this->lock_.release();
#endif
}

bool OtaFlash::erase(size_t offset, size_t length) {
  return esp_partition_erase_range(this->partition_, this->start_ + offset, length) == ESP_OK;
}

bool OtaFlash::write(size_t offset, const uint8_t *data, size_t length) {
  return esp_partition_write(this->partition_, this->start_ + offset, data, length) == ESP_OK;
}

Sha256 OtaFlash::sha256(const uint8_t *data, size_t length) const {
  sha256::SHA256 hasher;
  hasher.init();
  hasher.add(data, length);
  hasher.calculate();
  Sha256 sum;
  hasher.get_bytes(sum.data());
  return sum;
}

// ---------------------------------------------------------------------------
// Entity
// ---------------------------------------------------------------------------

void MachineUpdate::setup() {
  this->update_info_.title = "ECAM452";
  this->order_pref_ = global_preferences->make_preference<uint32_t>(ORDER_KEY);
  if (!this->order_pref_.load(&this->order_))
    this->order_ = 0;
  this->updater_.begin(this->order_, millis());
}

void MachineUpdate::dump_config() { ESP_LOGCONFIG(TAG, "Machine update:\n  URL: %s", this->url_); }

void MachineUpdate::loop() {
  this->updater_.loop(millis());
  const uint32_t order = this->updater_.order();
  if (order != this->order_) {
    this->order_ = order;
    this->order_pref_.save(&this->order_);
    global_preferences->sync();
  }
  this->fast_loop_.set(this->updater_.is_loading());
  if (millis() - this->published_ >= PUBLISH_MS) {
    this->published_ = millis();
    this->publish_();
  }
}

void MachineUpdate::publish_() {
  const Release &release = this->updater_.release();
  const std::string &notice = this->updater_.notice();
  this->parent_->set_offer(release.is_known ? release.version : 0);
  std::string installed = this->updater_.installed();
  if (installed.empty())
    return;
  const bool is_running = this->updater_.is_running();
  const bool is_offered = this->updater_.is_offered();
  const float progress = this->updater_.progress();
  const bool has_release = release.version != 0 && (is_running || is_offered);
  const std::string latest = has_release ? DisplayInstaller::version_text(release.version) : installed;
  const update::UpdateState state = is_running   ? update::UPDATE_STATE_INSTALLING
                                    : is_offered ? update::UPDATE_STATE_AVAILABLE
                                                 : update::UPDATE_STATE_NO_UPDATE;
  update::UpdateInfo &info = this->update_info_;
  const bool is_step = is_running && (progress < info.progress || progress >= info.progress + STEP);
  if (this->has_state() && state == this->state_ && installed == info.current_version &&
      latest == info.latest_version && notice == info.summary && release.page == info.release_url && !is_step)
    return;
  if (notice != info.summary && !notice.empty())
    this->parent_->tell_request("No update: " + notice);
  info.current_version = std::move(installed);
  info.latest_version = latest;
  info.summary = notice;
  info.release_url = release.page;
  info.has_progress = is_running;
  info.progress = is_running ? progress : 0.0f;
  this->state_ = state;
  this->publish_state();
  // Once for each release, so that an automation does not repeat a failed installation without an end.
  if (state != update::UPDATE_STATE_AVAILABLE || this->told_ == release.version)
    return;
  this->told_ = release.version;
  this->get_update_available_trigger()->trigger(info);
}

void MachineUpdate::perform(bool force) { this->updater_.install(force, millis()); }

void MachineUpdate::check() { this->updater_.check(millis()); }

void MachineUpdate::repair_pictures() { this->updater_.repair_pictures(millis()); }

}  // namespace esphome::ecam452

#endif
