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

// Installation of a firmware by the loader of the power board, see docs/update.md of its firmware. This file has
// no dependency on ESPHome, so that it can be tested on a PC.

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace esphome::ecam452 {

// File that `cargo make ota` of the firmware makes: "ECMU", the version (3), a zero, the seal and the firmware.
// The seal has the length and the CRC-32 of the firmware (4 each).
static constexpr size_t FILE_HEAD = 16;
static constexpr size_t FILE_SEAL = 8;

// CRC-32 of IEEE 802.3, which the loader uses.
inline uint32_t crc32(const uint8_t *data, size_t length) {
  uint32_t crc = 0xFFFFFFFF;
  for (size_t i = 0; i < length; i++) {
    crc ^= data[i];
    for (int bit = 0; bit < 8; bit++)
      crc = (crc >> 1) ^ ((crc & 1) ? 0xEDB88320 : 0);
  }
  return ~crc;
}

class Installer {
 public:
  // Bit of the state of the loader: there is a whole firmware.
  static constexpr uint8_t WHOLE_BIT = 2;
  enum class State : uint8_t {
    IDLE,
    KNOCKING,  // it waits for the loader
    WRITING,
    SEALING,
    CHECKING,  // it asks the loader after a seal without an answer
    DONE,      // the firmware starts
    ABSENT,    // the loader does not answer
    FAILED,    // the loader does not take the firmware
    UNSURE,    // neither the seal nor the loader has an answer: the firmware runs, or the machine is off
    FOREIGN,   // the loader has another version of its messages
  };

  // Install the firmware of a `file`, which has to stay there. `patience` is the time in ms until the loader answers.
  void begin(const uint8_t *file, size_t length, uint32_t patience, uint32_t now) {
    this->file_ = file;
    this->length_ = length;
    this->pages_ = (length - FILE_HEAD + PAGE - 1) / PAGE;
    this->page_ = 0;
    this->patience_ = patience;
    this->has_checked_ = false;
    this->answers_ = Answers();
    this->go_(State::KNOCKING, now);
  }
  void end() { this->state_ = State::IDLE; }

  State state() const { return this->state_; }
  bool is_running() const {
    return this->state_ == State::KNOCKING || this->state_ == State::WRITING || this->state_ == State::SEALING ||
           this->state_ == State::CHECKING;
  }
  // Version of the messages of a FOREIGN loader.
  uint8_t loader_version() const { return this->answers_.version(); }
  // In percent.
  float progress() const { return this->pages_ == 0 ? 0.0f : 100.0f * this->page_ / this->pages_; }

  // Request that is due now, or nothing.
  std::vector<uint8_t> poll(uint32_t now) {
    if (!this->is_running())
      return {};
    const bool is_checking = this->state_ == State::CHECKING;
    const bool is_knocking = is_checking || this->state_ == State::KNOCKING;
    if (is_knocking && now - this->since_ >= (is_checking ? CHECK_MS : this->patience_)) {
      this->state_ = is_checking ? State::UNSURE : State::ABSENT;
      return {};
    }
    if (this->tries_ > 0 && now - this->last_ < (is_knocking ? HOLD_MS : ANSWER_MS))
      return {};
    if (!is_knocking && this->tries_ >= TRIES) {
      // A seal without an answer is no success: the loader tells whether the firmware is whole.
      if (this->state_ == State::SEALING) {
        this->go_(State::CHECKING, now);
      } else {
        this->state_ = State::FAILED;
      }
      return {};
    }
    this->tries_ = std::min<uint8_t>(this->tries_ + 1, TRIES);
    this->last_ = now;
    if (is_knocking)
      return frame('H', 0, {});
    if (this->state_ == State::SEALING)
      return frame('S', 0, {this->file_ + FILE_SEAL, this->file_ + FILE_HEAD});
    const size_t start = FILE_HEAD + this->page_ * PAGE;
    std::vector<uint8_t> content(this->file_ + start, this->file_ + std::min(start + PAGE, this->length_));
    content.resize(PAGE, 0xFF);
    return frame('P', static_cast<uint8_t>(this->page_), content);
  }

  // Take a byte of the loader. Bytes of the firmware do not matter.
  void receive(uint8_t byte, uint32_t now) {
    uint8_t state;
    uint8_t kind;
    uint8_t number;
    if (!this->answers_.receive(byte, kind, number, state)) {
      if (this->answers_.is_foreign() && this->is_running())
        this->state_ = State::FOREIGN;
      return;
    }
    const bool is_done = (state & DONE_BIT) != 0;
    if (this->state_ == State::KNOCKING && kind == 'H') {
      this->go_(State::WRITING, now);
    } else if (this->state_ == State::WRITING && kind == 'P' && number == this->page_ && is_done) {
      this->page_++;
      this->go_(this->page_ < this->pages_ ? State::WRITING : State::SEALING, now);
    } else if (this->state_ == State::SEALING && kind == 'S') {
      this->state_ = is_done ? State::DONE : State::FAILED;
    } else if (this->state_ == State::CHECKING && kind == 'H') {
      if ((state & WHOLE_BIT) != 0) {
        this->state_ = State::DONE;
      } else if (this->has_checked_) {
        this->state_ = State::FAILED;
      } else {
        // The loader has lost its supply before the seal.
        this->has_checked_ = true;
        this->go_(State::SEALING, now);
      }
    }
  }

  // Finds the answers of the loader between other bytes.
  class Answers {
   public:
    bool receive(uint8_t byte, uint8_t &kind, uint8_t &number, uint8_t &state) {
      std::rotate(this->last_.begin(), this->last_.begin() + 1, this->last_.end());
      this->last_.back() = byte;
      uint32_t sum = 0;
      for (size_t i = 0; i < 4; i++)
        sum |= static_cast<uint32_t>(this->last_[4 + i]) << (8 * i);
      if ((this->last_[0] & 0x80) == 0 || sum != crc32(this->last_.data(), 4))
        return false;
      if (this->last_[3] != LOADER_VERSION) {
        this->is_foreign_ = true;
        this->version_ = this->last_[3];
        return false;
      }
      kind = this->last_[0] & 0x7F;
      number = this->last_[1];
      state = this->last_[2];
      return true;
    }

    // Whether an answer had another version of the messages, and that version.
    bool is_foreign() const { return this->is_foreign_; }
    uint8_t version() const { return this->version_; }

   protected:
    std::array<uint8_t, 8> last_{};
    uint8_t version_{LOADER_VERSION};
    bool is_foreign_{false};
  };

  static std::vector<uint8_t> frame(uint8_t kind, uint8_t number, const std::vector<uint8_t> &content) {
    std::vector<uint8_t> bytes{kind, number, 0x5A, 0xA5};
    bytes.insert(bytes.end(), content.begin(), content.end());
    const uint32_t crc = crc32(bytes.data(), bytes.size());
    for (int shift = 0; shift < 32; shift += 8)
      bytes.push_back(static_cast<uint8_t>(crc >> shift));
    return bytes;
  }

 protected:
  static constexpr size_t PAGE = 2048;
  static constexpr uint8_t LOADER_VERSION = 1;
  // Bit of the state of the loader: the request is done.
  static constexpr uint8_t DONE_BIT = 1;
  static constexpr uint8_t TRIES = 8;
  static constexpr uint32_t ANSWER_MS = 500;
  // The loader listens 500 ms after a reset, and finds the next request after a pause of 30 ms.
  static constexpr uint32_t HOLD_MS = 40;
  // Time in which a loader without a whole firmware answers a `Hold`.
  static constexpr uint32_t CHECK_MS = 1000;

  void go_(State state, uint32_t now) {
    this->state_ = state;
    this->tries_ = 0;
    this->since_ = now;
  }

  Answers answers_;
  const uint8_t *file_{nullptr};
  size_t length_{0};
  size_t pages_{0};
  size_t page_{0};
  uint32_t last_{0};
  uint32_t patience_{0};
  uint32_t since_{0};
  uint8_t tries_{0};
  bool has_checked_{false};
  State state_{State::IDLE};
};

}  // namespace esphome::ecam452
