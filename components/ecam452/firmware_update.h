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
#ifdef USE_UPDATE

#include "ecam452.h"

#include "esphome/components/update/update_entity.h"
#include "esphome/core/component.h"

namespace esphome::ecam452 {

// Offers the firmware that is stored in the ESP, and installs it by the loader of the power board.
class FirmwareUpdate : public update::UpdateEntity, public Component {
 public:
  void set_parent(ECAM452 *parent) { this->parent_ = parent; }
  // File that `cargo make ota` of the firmware makes.
  void set_file(const uint8_t *file, size_t length) {
    this->file_ = file;
    this->length_ = length;
  }
  void set_version(const char *version) { this->version_ = version; }

  void setup() override;
  void loop() override;
  void dump_config() override;
  float get_setup_priority() const override { return setup_priority::LATE; }

  void perform(bool force) override;
  void check() override;

 protected:
  void tell_(update::UpdateState state);

  ECAM452 *parent_{nullptr};
  const uint8_t *file_{nullptr};
  const char *version_{""};
  size_t length_{0};
  uint32_t heard_{0};  // time of the last sign of the machine
  uint32_t since_{0};
  uint8_t repairs_{0};
  bool is_told_{false};     // on_update_available
  bool is_waiting_{false};  // for the version after an installation
};

}  // namespace esphome::ecam452

#endif
