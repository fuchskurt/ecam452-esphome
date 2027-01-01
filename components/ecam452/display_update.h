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

// Shows the firmware of the display board, and installs the one that is stored in the ESP by the loader of the display.
class DisplayUpdate : public update::UpdateEntity, public Component {
 public:
  void set_parent(ECAM452 *parent) { this->parent_ = parent; }
  // Without a file the entity only shows the version of the display.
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
  uint32_t heard_{0};  // time at which the display has answered, or had no power
  uint8_t repairs_{0};
  bool is_told_{false};  // on_update_available
};

}  // namespace esphome::ecam452

#endif
