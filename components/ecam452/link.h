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

// Connection to the power board: it looks for the firmware at both rates, greets it, sends one request after the
// other and acknowledges changed values. This file has no dependency on ESPHome, so that it can be tested on a PC.

#include "ecam452_protocol.h"
#include "installer.h"
#include "packet.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <string>
#include <utility>
#include <vector>

namespace esphome::ecam452 {

struct Request {
  Kind kind;
  std::vector<uint8_t> content;
  std::string name;  // for the user
};

class Link {
 public:
  static constexpr uint32_t FAST_BAUD = 2000000;
  // The loader of the power board, and its firmware with older messages.
  static constexpr uint32_t SLOW_BAUD = 500000;

  enum class Event : uint8_t {
    NONE,
    GREETED,  // the firmware has told its versions
    STATE,
    VALUES,
    ANSWER,   // to request(), which is done
    DISPLAY,  // answer of the display board
  };

  // Forget the power board, and look for it again.
  void seek(uint32_t now) {
    this->is_silent_ = true;
    this->has_window_ = false;
    this->needs_hello_ = true;
    this->is_empty_ = false;
    this->messages_ = 0;
    this->firmware_.clear();
    this->acknowledgements_.clear();
    this->give_up_all_();
    // A loader with a firmware has to be left alone for 5 s until it starts it.
    this->look_ms_ = now;
    this->parser_.reset();
  }
  // Talk to the firmware again after a talk with its loader.
  void resume(uint32_t now) {
    this->heard_ms_ = now;
    this->parser_.reset();
  }
  // Greet again, to get all values.
  void greet(uint32_t now) {
    this->needs_hello_ = true;
    this->hello_ms_ = now - HELLO_MS;
  }

  // Rate of the firmware. It is valid for what poll() gives.
  uint32_t baud() const { return this->baud_; }
  bool is_silent() const { return this->is_silent_; }
  // Whether the loader waits for a firmware.
  bool is_empty() const { return this->is_empty_; }
  // Whether the firmware has the messages of this component.
  bool is_known() const { return this->messages_ == PROTOCOL_VERSION; }
  // Version of the messages, 0 while it is not known.
  uint8_t messages() const { return this->messages_; }
  // Version of the firmware, empty while it is not known.
  const std::string &firmware() const { return this->firmware_; }
  uint8_t reset_cause() const { return this->reset_cause_; }
  // The last packet, and the request that it answers.
  const Packet &packet() const { return this->packet_; }
  const Request &request() const { return this->request_; }

  // Send a request after those before. Returns whether the power board can get it.
  bool ask(Request request) {
    const bool is_common = request.kind == Kind::RESTART;
    if (this->is_silent_ || (!is_common && !this->is_known()) || this->requests_.size() >= REQUESTS_MAX)
      return false;
    this->requests_.push_back(std::move(request));
    return true;
  }
  // Whether a request on its way sets the value with this number, so that what the power board tells is an old one.
  bool is_setting(uint16_t number) const {
    return std::any_of(this->requests_.begin(), this->requests_.end(), [number](const Request &request) {
      if (request.kind != Kind::SET || request.content.size() < 2)
        return false;
      const uint16_t first = le16(request.content.data());
      return number >= first && number - first < static_cast<int>((request.content.size() - 2) / 4);
    });
  }
  // Take a request that was not answered.
  bool take_failed(Request &out) {
    if (this->failed_.empty())
      return false;
    out = std::move(this->failed_.front());
    this->failed_.pop_front();
    return true;
  }

  // Bytes that have to be sent now with baud().
  std::vector<uint8_t> poll(uint32_t now) {
    std::vector<uint8_t> out;
    if (!this->is_silent_ && now - this->heard_ms_ >= SILENT_MS)
      this->seek(now);
    // A firmware that only answers to a restart can be replaced, too.
    const bool is_restarting =
        !this->is_silent_ && !this->requests_.empty() && this->requests_.front().kind == Kind::RESTART;
    // A packet can come just before the change of the rate, so the search goes on until the answer to a Hello.
    if (this->messages_ == 0 && !is_restarting) {
      if (this->has_window_ && now - this->hello_ms_ < WINDOW_MS)
        return out;
      if (!this->has_heard_) {
        this->baud_ = this->has_window_ && this->baud_ == FAST_BAUD ? SLOW_BAUD : FAST_BAUD;
        this->parser_.reset();
      }
      this->has_heard_ = false;
      this->has_window_ = true;
      if (this->baud_ != SLOW_BAUD || !this->is_silent_ || now - this->look_ms_ < LOOK_MS) {
        this->say_hello_(out, now);
        return out;
      }
      // The loader takes a request only after a pause, so this window has no Hello.
      this->look_ms_ = now;
      this->hello_ms_ = now;
      return Installer::frame('H', 0, {});
    }
    if (this->messages_ == 0)
      this->baud_ = this->heard_baud_;
    out.swap(this->acknowledgements_);
    if (this->needs_hello_ && !is_restarting) {
      if (now - this->hello_ms_ >= HELLO_MS)
        this->say_hello_(out, now);
      return out;
    }
    this->send_request_(out, now);
    return out;
  }

  // Take a byte of the power board.
  Event receive(uint8_t byte, uint32_t now) {
    uint8_t kind, number, state;
    if (this->is_silent_ && this->answers_.receive(byte, kind, number, state) && kind == 'H')
      this->is_empty_ = (state & Installer::WHOLE_BIT) == 0;
    if (!this->parser_.receive(byte, this->packet_))
      return Event::NONE;
    // The loader of the display listens only for a moment after the start, so the Hello follows at once.
    if (this->is_silent_) {
      this->hello_ms_ = now - HELLO_MS;
      this->has_heard_ = true;
    }
    this->heard_ms_ = now;
    this->heard_baud_ = this->baud_;
    this->is_silent_ = false;
    this->is_empty_ = false;
    return this->on_packet_();
  }

 protected:
  static constexpr uint32_t HELLO_MS = 1000;
  // Time at each rate of the search. An answer takes some ms, and both rates together have to leave most of the 500 ms
  // of the loader of the display.
  static constexpr uint32_t WINDOW_MS = 60;
  // The power board sends its state every second.
  static constexpr uint32_t SILENT_MS = 5000;
  // Longer than the 5 s that a loader with a firmware waits.
  static constexpr uint32_t LOOK_MS = 7000;
  static constexpr uint32_t ANSWER_MS = 200;
  // The first one and five repetitions.
  static constexpr uint8_t TRIES = 6;
  // The loader listens for 500 ms after a restart whose answer was lost.
  static constexpr uint8_t RESTART_TRIES = 2;
  static constexpr size_t REQUESTS_MAX = 16;
  // Its state has the tag 0 at all times.
  static constexpr uint8_t OLD_VERSION = 2;

  static void append_(std::vector<uint8_t> &out, const std::vector<uint8_t> &bytes) {
    out.insert(out.end(), bytes.begin(), bytes.end());
  }

  void next_tag_() { this->tag_ = this->tag_ == 0xFF ? 1 : this->tag_ + 1; }

  // Each tag is a new one afterwards, so a request on its way must not be done twice.
  void say_hello_(std::vector<uint8_t> &out, uint32_t now) {
    if (this->tries_ > 0)
      this->give_up_();
    this->hello_ms_ = now;
    this->next_tag_();
    append_(out, encode_packet({static_cast<uint8_t>(Kind::HELLO), this->tag_, {}}));
  }

  void send_request_(std::vector<uint8_t> &out, uint32_t now) {
    if (this->tries_ > 0 && now - this->request_ms_ < ANSWER_MS)
      return;
    if (!this->requests_.empty() &&
        this->tries_ >= (this->requests_.front().kind == Kind::RESTART ? RESTART_TRIES : TRIES))
      this->give_up_();
    if (this->requests_.empty())
      return;
    if (this->tries_ == 0)
      this->next_tag_();
    this->tries_++;
    this->request_ms_ = now;
    const Request &request = this->requests_.front();
    append_(out, encode_packet({static_cast<uint8_t>(request.kind), this->tag_, request.content}));
  }

  void give_up_() {
    this->failed_.push_back(std::move(this->requests_.front()));
    this->requests_.pop_front();
    this->tries_ = 0;
  }
  void give_up_all_() {
    while (!this->requests_.empty())
      this->give_up_();
  }

  Event on_packet_() {
    const std::vector<uint8_t> &content = this->packet_.content;
    switch (this->packet_.kind) {
      case KIND_STATE:
        // The power board has started, or has forgotten this module.
        if (this->packet_.tag == 0 && this->messages_ != OLD_VERSION)
          this->needs_hello_ = true;
        return this->is_known() ? Event::STATE : Event::NONE;
      case KIND_VALUES:
        if (!this->is_known())
          return Event::NONE;
        append_(this->acknowledgements_, encode_packet({KIND_VALUES | ANSWER, this->packet_.tag, {}}));
        return Event::VALUES;
      case static_cast<uint8_t>(Kind::HELLO) | ANSWER: {
        if (content.size() < 5)
          return Event::NONE;
        char version[16];
        std::snprintf(version, sizeof(version), "%u.%u.%u", content[1], content[2], content[3]);
        this->messages_ = content[0];
        this->firmware_ = version;
        this->reset_cause_ = content[4];
        this->needs_hello_ = false;
        return Event::GREETED;
      }
      case static_cast<uint8_t>(Kind::DISPLAY) | ANSWER:
        return Event::DISPLAY;
      default:
        break;
    }
    if (this->tries_ == 0 || content.empty() || this->packet_.tag != this->tag_ ||
        this->packet_.kind != (static_cast<uint8_t>(this->requests_.front().kind) | ANSWER))
      return Event::NONE;
    this->request_ = std::move(this->requests_.front());
    this->requests_.pop_front();
    this->tries_ = 0;
    return Event::ANSWER;
  }

  PacketParser parser_;
  Installer::Answers answers_;
  Packet packet_;
  Request request_{};
  std::deque<Request> requests_;  // the first one is on its way if tries_ > 0
  std::deque<Request> failed_;
  std::vector<uint8_t> acknowledgements_;
  std::string firmware_;
  uint32_t baud_{FAST_BAUD};
  uint32_t heard_baud_{FAST_BAUD};  // that of the last packet
  uint32_t heard_ms_{0};
  uint32_t hello_ms_{0};
  uint32_t look_ms_{0};
  uint32_t request_ms_{0};
  uint8_t tag_{0};
  uint8_t tries_{0};
  uint8_t messages_{0};
  uint8_t reset_cause_{0};
  bool is_silent_{true};
  bool has_window_{false};  // a Hello was sent at the present rate
  bool has_heard_{false};   // the present rate has ended the silence
  bool needs_hello_{true};
  bool is_empty_{false};
};

}  // namespace esphome::ecam452
