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

#include "esphome/core/defines.h"
#ifdef USE_ECAM452_UPDATE

#include "ecam452.h"
#include "name_lookup.h"
#include "updater.h"

#include "esphome/components/http_request/http_request.h"
#ifdef USE_OTA
#include "esphome/components/ota/ota_backend.h"
#endif
#include "esphome/components/update/update_entity.h"
#include "esphome/core/component.h"
#include "esphome/core/helpers.h"
#include "esphome/core/preferences.h"

#include <esp_partition.h>

#include <memory>
#include <string>

namespace esphome::ecam452 {

// Reads files of a web server in parts, without waiting for their bytes.
class HttpServer final : public Server {
 public:
  explicit HttpServer(const Machine &machine) : machine_(&machine) {}
  void set_request(http_request::HttpRequestComponent *request) { this->request_ = request; }

  void select(const std::string &url) override { this->url_ = url; }
  void open(size_t offset, size_t length) override;
  int read(uint8_t *into, size_t length) override;
  void close() override;
  bool is_whole() const override;

 protected:
  bool connect_();

  const Machine *machine_;
  http_request::HttpRequestComponent *request_{nullptr};
  NameLookup lookup_;
  std::string url_;
  std::shared_ptr<http_request::HttpContainer> answer_;
  size_t offset_{0};
  size_t length_{0};
  bool is_open_{false};
  bool has_begun_{false};  // the bytes follow
};

// Last part of the inactive OTA partition. An OTA update writes from its front, and the lock of ESPHome keeps both from
// using it at the same time.
class OtaFlash final : public Flash {
 public:
  bool claim() override;
  void release() override;
  const uint8_t *data() const override { return static_cast<const uint8_t *>(this->data_); }
  bool erase(size_t offset, size_t length) override;
  bool write(size_t offset, const uint8_t *data, size_t length) override;
  Sha256 sha256(const uint8_t *data, size_t length) const override;

 protected:
  const esp_partition_t *partition_{nullptr};
  size_t start_{0};
  const void *data_{nullptr};
  esp_partition_mmap_handle_t handle_{0};
#ifdef USE_OTA
  ota::UpdateLock lock_;
#endif
};

// Update entity of the whole machine.
class MachineUpdate : public update::UpdateEntity, public Component {
 public:
  explicit MachineUpdate(ECAM452 *parent) : parent_(parent), server_(*parent), updater_(*parent, this->server_, this->flash_) {}
  void set_request(http_request::HttpRequestComponent *request) { this->server_.set_request(request); }
  // Address of firmware.json.
  void set_url(const char *url) {
    this->url_ = url;
    this->updater_.set_url(url);
  }

  void setup() override;
  void loop() override;
  void dump_config() override;
  // After the hub, and before the network: the loaders listen only for a moment after power-up.
  float get_setup_priority() const override { return setup_priority::DATA - 1.0f; }

  void perform(bool force) override;
  void check() override;
  // Compares the pictures of the display with those of the release, and writes what differs.
  void repair_pictures();

 protected:
  void publish_();

  ECAM452 *parent_;
  HttpServer server_;
  OtaFlash flash_;
  Updater updater_;
  const char *url_{""};
  HighFrequencyLoopRequester fast_loop_;
  ESPPreferenceObject order_pref_;
  uint32_t order_{0};  // as stored
  uint32_t published_{0};
  uint32_t told_{0};  // version of on_update_available
};

}  // namespace esphome::ecam452

#endif
