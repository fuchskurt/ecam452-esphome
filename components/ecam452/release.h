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

// firmware.json of a release of OpenHAF, see PROTOCOL.md. This file has no dependency on ESPHome, so that it can be
// tested on a PC.

#include "display_talk.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

namespace esphome::ecam452 {

struct ReleaseFile {
  std::string url;
  size_t size{0};
  std::array<uint8_t, 32> sha256{};
};

struct Release {
  uint32_t version{0};   // 0 = none
  bool is_known{false};  // whether this component supports its format and its messages
  std::string page;
  std::array<ReleaseFile, PARTS> files;  // by Part, that of the module stays empty

  const ReleaseFile &file(Part part) const { return this->files[static_cast<size_t>(part)]; }

  // Longest firmware.json.
  static constexpr size_t TEXT_MAX = 4096;
  // Parses the `text` that was loaded from `url`. Returns false if it is damaged. A release with another format or
  // other messages is valid, but not known.
  static bool parse(const std::string &text, const std::string &url, Release &out);
};

// Resolves the `address` of a file against the `base`, the URL of firmware.json.
std::string resolve_url(const std::string &base, const std::string &address);

}  // namespace esphome::ecam452
