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

// Tiles with states of Home Assistant, see docs/display/module.md of the firmware. This file has no dependency on
// ESPHome, so that it can be tested on a PC.

#include <cstdint>
#include <string>
#include <vector>

namespace esphome::ecam452 {

// What a user has chosen for a place.
struct TileChoice {
  std::string entity;  // empty for none
  bool asks{false};    // the display asks before it switches

  // Read a text such as "light.kitchen", or "switch.boiler?" for a tile that asks. Returns why it is refused, else
  // nullptr.
  static const char *parse(const std::string &text, TileChoice &out);
  std::string text() const { return this->entity + (this->asks ? "?" : ""); }
  std::string domain() const { return this->entity.substr(0, this->entity.find('.')); }
};

// What Home Assistant tells about an entity. A text that it does not have is empty.
struct TileState {
  std::string state;
  std::string name;
  std::string unit;
  std::string device_class;
  std::string icon;
  bool is_old{true};  // the state is not the newest one
  std::string temperature{};  // only of the weather
};

// Whether the state of an entity tells that it has none now.
bool is_lost_state(const std::string &entity, const std::string &state);
// Action of Home Assistant for a touch, nullptr for an entity that is only shown.
const char *tile_action(const TileChoice &choice, const TileState &state);
// Content for the display without the place.
std::vector<uint8_t> tile_content(const TileChoice &choice, const TileState &state, bool is_english);

}  // namespace esphome::ecam452
