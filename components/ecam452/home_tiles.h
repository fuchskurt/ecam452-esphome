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
#ifdef USE_ECAM452_TILES

#include "ecam452.h"
#include "tiles.h"

#include "esphome/core/component.h"
#include "esphome/core/preferences.h"

#include <array>
#include <deque>
#include <memory>
#include <string>
#include <vector>

namespace esphome::ecam452 {

// Shows entities of Home Assistant on the display, and does their presses. Texts choose the entities at run time.
class HomeTiles : public Component {
 public:
  void set_parent(ECAM452 *parent) { this->parent_ = parent; }
  void set_text(uint8_t place, text::Text *text) { this->places_[place].text = text; }

  void setup() override;
  void loop() override;
  float get_setup_priority() const override { return setup_priority::DATA; }

  // The user has chosen another entity.
  void choose(uint8_t place, const std::string &text);

 protected:
  // Longest text with the zero behind it.
  static constexpr size_t TEXT_ROOM = 65;
  using Stored = std::array<char, TEXT_ROOM>;
  // Entity that Home Assistant tells about. It stays, as the API keeps its subscriptions.
  struct Watched {
    std::string entity;
    TileState state;
  };
  // State or attribute that a client does not know yet.
  struct Wish {
    const Watched *watched;
    const char *attribute;
  };
  struct Place {
    text::Text *text{nullptr};
    ESPPreferenceObject pref;
    TileChoice choice;
    Watched *watched{nullptr};
  };

  void watch_(Place &place);
  void subscribe_(Watched *watched, const char *attribute, std::string TileState::*member);
  void send_wish_();
  void press_(uint8_t place);

  ECAM452 *parent_{nullptr};
  std::array<Place, DisplayTalk::TILES> places_;
  std::vector<std::unique_ptr<Watched>> watched_;
  std::deque<Wish> wishes_;
  bool is_linked_{false};
  bool is_english_{false};
  bool has_changed_{true};
};

}  // namespace esphome::ecam452

#endif
