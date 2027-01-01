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
#include "home_tiles.h"
#ifdef USE_ECAM452_TILES

#include "esphome/components/api/api_server.h"
#include "esphome/core/log.h"

#include <algorithm>

namespace esphome::ecam452 {

static const char *const TAG = "ecam452.tiles";

static constexpr uint32_t PREFERENCE = 0xECA45210;  // and the next ones, one for each place

void HomeTiles::setup() {
  for (size_t i = 0; i < this->places_.size(); i++) {
    Place &place = this->places_[i];
    place.pref = global_preferences->make_preference<Stored>(PREFERENCE + i);
    Stored stored{};
    if (place.text != nullptr && place.pref.load(&stored)) {
      stored.back() = '\0';
      TileChoice::parse(stored.data(), place.choice);
    }
    this->watch_(place);
    if (place.text != nullptr)
      place.text->publish_state(place.choice.text());
  }
}

void HomeTiles::loop() {
  const bool is_linked = api::global_api_server->is_connected_with_state_subscription();
  if (is_linked != this->is_linked_) {
    this->is_linked_ = is_linked;
    this->parent_->set_linked(is_linked);
    if (!is_linked) {
      for (const auto &watched : this->watched_)
        watched->state.is_old = true;
      this->has_changed_ = true;
    }
  }
  this->send_wish_();
  const bool is_english = this->parent_->is_english();
  if (this->has_changed_ || is_english != this->is_english_) {
    this->has_changed_ = false;
    this->is_english_ = is_english;
    for (size_t i = 0; i < this->places_.size(); i++) {
      const Place &place = this->places_[i];
      this->parent_->set_tile(
          i, place.watched == nullptr ? std::vector<uint8_t>()
                                      : tile_content(place.choice, place.watched->state, is_english));
    }
  }
  uint8_t pressed;
  if (this->parent_->take_press(pressed))
    this->press_(pressed);
}

void HomeTiles::choose(uint8_t number, const std::string &text) {
  Place &place = this->places_[number];
  TileChoice choice;
  const char *reason = text.size() < TEXT_ROOM ? TileChoice::parse(text, choice) : "the name is too long";
  if (reason != nullptr) {
    this->parent_->tell_request(std::string("Tile refused: ") + reason);
  } else {
    place.choice = choice;
    Stored stored{};
    const std::string own = choice.text();
    std::copy(own.begin(), own.end(), stored.begin());
    place.pref.save(&stored);
    this->watch_(place);
    this->has_changed_ = true;
  }
  place.text->publish_state(place.choice.text());
}

void HomeTiles::watch_(Place &place) {
  place.watched = nullptr;
  if (place.choice.entity.empty())
    return;
  for (const auto &watched : this->watched_) {
    if (watched->entity == place.choice.entity)
      place.watched = watched.get();
  }
  if (place.watched != nullptr)
    return;
  this->watched_.push_back(std::make_unique<Watched>());
  Watched *own = this->watched_.back().get();
  own->entity = place.choice.entity;
  place.watched = own;
  this->subscribe_(own, "friendly_name", &TileState::name);
  const bool is_weather = place.choice.domain() == "weather";
  this->subscribe_(own, is_weather ? "temperature_unit" : "unit_of_measurement", &TileState::unit);
  if (is_weather)
    this->subscribe_(own, "temperature", &TileState::temperature);
  this->subscribe_(own, "device_class", &TileState::device_class);
  this->subscribe_(own, "icon", &TileState::icon);
  this->subscribe_(own, nullptr, &TileState::state);
}

void HomeTiles::subscribe_(Watched *watched, const char *attribute, std::string TileState::*member) {
  api::global_api_server->subscribe_home_assistant_state(
      watched->entity.c_str(), attribute, [this, watched, member](StringRef value) {
        // Without a value the last one stays, and is shown as an old one.
        const bool is_lost = member == &TileState::state && is_lost_state(watched->entity, value.str());
        if (!is_lost)
          watched->state.*member = value.str();
        if (member == &TileState::state)
          watched->state.is_old = is_lost;
        this->has_changed_ = true;
      });
  this->wishes_.push_back({watched, attribute});
}

// A client gets the subscriptions only once, at its begin, so later ones are sent from here.
void HomeTiles::send_wish_() {
  if (this->wishes_.empty())
    return;
  if (this->is_linked_) {
    const Wish &wish = this->wishes_.front();
    api::SubscribeHomeAssistantStateResponse message;
    message.entity_id = StringRef(wish.watched->entity);
    message.attribute = StringRef::from_maybe_nullptr(wish.attribute);
    for (const auto &client : api::global_api_server->active_clients()) {
      if (client->is_authenticated() && !client->send_message(message))
        return;
    }
  }
  this->wishes_.pop_front();
}

void HomeTiles::press_(uint8_t number) {
  const Place &place = this->places_[number];
  const char *action = place.watched == nullptr ? nullptr : tile_action(place.choice, place.watched->state);
  if (action == nullptr)
    return;
  ESP_LOGI(TAG, "Tile %u: %s %s", number + 1, action, place.choice.entity.c_str());
  // An event needs no permission in Home Assistant. The blueprint switches, and only what the user has chosen there.
  api::HomeassistantActionRequest request;
  request.is_event = true;
  request.service = ProgmemStringRef(StringRef("esphome.ecam452_tile"));
  request.data.init(2);
  const auto add = [&request](const char *key, const char *value) {
    auto &entry = request.data.emplace_back();
    entry.key = ProgmemStringRef(StringRef(key));
    entry.value = ProgmemStringRef(StringRef(value));
  };
  add("entity_id", place.choice.entity.c_str());
  add("action", action);
  if (!api::global_api_server->send_homeassistant_action(request))
    this->parent_->tell_request("Tile failed: Home Assistant did not take the touch");
}

}  // namespace esphome::ecam452

#endif
