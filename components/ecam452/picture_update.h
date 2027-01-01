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
#ifdef USE_ECAM452_PICTURES

#include "ecam452.h"

#include "esphome/components/http_request/http_request.h"
#include "esphome/components/update/update_entity.h"
#include "esphome/core/component.h"

#include <memory>
#include <vector>

namespace esphome::ecam452 {

// Reads a file of a server in parts, without a wait for its bytes.
class HttpSource : public PictureSource {
 public:
  void set_request(http_request::HttpRequestComponent *request) { this->request_ = request; }
  void set_url(const char *url) { this->url_ = url; }

  void open(size_t offset, size_t length) override;
  int read(uint8_t *into, size_t length) override;
  void close() override;

 protected:
  http_request::HttpRequestComponent *request_{nullptr};
  const char *url_{""};
  std::shared_ptr<http_request::HttpContainer> answer_;
  size_t offset_{0};
  bool has_begun_{false};  // the bytes follow
};

// Shows the pictures of the display, and installs those of a file in the network.
class PictureUpdate : public update::UpdateEntity, public Component {
 public:
  void set_parent(ECAM452 *parent) { this->parent_ = parent; }
  // Without a file the entity only shows the version.
  void set_file(http_request::HttpRequestComponent *request, const char *url) {
    this->source_.set_request(request);
    this->source_.set_url(url);
    this->has_file_ = true;
  }

  void setup() override;
  void loop() override;
  float get_setup_priority() const override { return setup_priority::LATE; }

  void perform(bool force) override;
  // Look which version the file has.
  void check() override;

 protected:
  void read_head_();
  // Keeps the version of the file. Returns whether it is another one.
  bool take_(uint32_t version);
  void tell_();

  ECAM452 *parent_{nullptr};
  HttpSource source_;
  std::vector<uint8_t> head_;
  uint32_t latest_{0};  // version, 0 while it is not known
  uint32_t current_{0};
  uint32_t looked_{0};  // the last look at the file
  uint32_t wait_{0};    // until the next one
  bool has_file_{false};
  bool is_reading_{false};
  bool is_known_{false};  // the display has told its version
  bool is_told_{false};   // on_update_available
};

}  // namespace esphome::ecam452

#endif
