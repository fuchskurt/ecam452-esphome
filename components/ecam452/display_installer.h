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

// State of the display board, and installation of a firmware by its loader, see docs/display/update.md of its
// firmware. This file has no dependency on ESPHome, so that it can be tested on a PC.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace esphome::ecam452 {

// File for the display board: "ECDU", the version (3), a zero, the length and the CRC-32/MPEG-2 of the firmware (4
// each), and the firmware.
static constexpr size_t DISPLAY_FILE_HEAD = 16;

// Answer of the display board.
struct DisplayAnswer {
  static constexpr uint8_t MARK = 0xF5;
  static constexpr uint8_t ANSWER_BIT = 0x80;
  static constexpr size_t LENGTH = 12;
  enum class Result : uint8_t { DONE = 0, BUSY = 1, INVALID = 2, FLASH = 3 };
  enum class Place : uint8_t { EMPTY = 0, WHOLE = 2 };

  uint8_t command{0};
  Result result{Result::DONE};
  uint8_t messages{0};  // version of the messages
  bool is_firmware{false};
  uint32_t version{0};  // major, minor and patch from the third byte downwards
  Place place{Place::EMPTY};

  // False for a content that is no answer.
  static bool parse(const uint8_t *data, size_t length, DisplayAnswer &out) {
    if (length < LENGTH || data[0] != MARK || (data[1] & ANSWER_BIT) == 0)
      return false;
    out.command = data[1] & ~ANSWER_BIT;
    out.result = static_cast<Result>(data[2]);
    out.messages = data[3];
    out.is_firmware = data[4] != 0;
    out.version = version_of(data + 5);
    out.place = static_cast<Place>(data[8]);  // the bytes behind it are reserved
    return true;
  }
  static uint32_t version_of(const uint8_t *bytes) {
    return static_cast<uint32_t>(bytes[0]) << 16 | static_cast<uint32_t>(bytes[1]) << 8 | bytes[2];
  }
  // Whether the display has a whole firmware.
  bool can_start() const { return this->place == Place::WHOLE; }
};

// Talks to the display board, one request after the other. It asks for the program when it may be another one, and
// installs a firmware.
class DisplayInstaller {
 public:
  using Result = DisplayAnswer::Result;
  enum class State : uint8_t {
    WATCHING,    // it asks for the program after a look()
    ASKING,      // which program runs, and the loader has to stay
    RESTARTING,  // the firmware has to start the loader
    ERASING,
    WRITING,
    FINISHING,
    STARTING,
    CHECKING,  // whether the new firmware runs for some time
    DONE,
    ABSENT,     // the display does not answer
    FORBIDDEN,  // the firmware runs, and must not restart now
    STUCK,      // the firmware does not restart into the loader
    FAILED,     // the loader does not take the firmware
    REJECTED,   // the new firmware does not start
    UNSURE,     // no answer after the start
    FOREIGN,    // another version of the messages
  };
  enum class Program : uint8_t { UNKNOWN, FIRMWARE, LOADER };
  // What the display may be asked now.
  struct Permit {
    bool may_ask;      // the power board knows this request
    bool may_restart;  // the machine is in standby
  };

  // Another first tag than before the last restart of this ESP32, so that no old answer fits.
  void set_tag(uint8_t tag) { this->tag_ = tag; }

  // Install the firmware of a `file`, which has to stay there.
  void begin(const uint8_t *file, size_t length, uint32_t now) {
    this->file_ = file;
    this->length_ = length - DISPLAY_FILE_HEAD;
    this->offset_ = 0;
    this->restarts_ = RESTARTS;
    this->losses_ = LOSSES;
    this->starts_ = STARTS;
    this->has_restarted_ = false;
    this->enter_(State::ASKING, now);
  }
  // Back to watching, after the end of an installation was seen.
  void end(uint32_t now) {
    this->enter_(State::WATCHING, now);
    this->look(now);
  }
  // Ask the display after `wait` ms which program runs, because another one may run now.
  void look(uint32_t now, uint32_t wait = 0) {
    if (this->state_ != State::WATCHING)
      return;
    this->program_ = Program::UNKNOWN;
    this->misses_ = 0;
    this->is_open_ = false;
    this->is_releasing_ = false;
    this->is_looking_ = true;
    this->pause_(now, wait);
  }

  State state() const { return this->state_; }
  bool is_running() const { return this->state_ >= State::ASKING && this->state_ <= State::CHECKING; }
  // In percent. The erasing takes the first tenth.
  float progress() const {
    if (this->state_ >= State::FINISHING)
      return 99.0f;
    if (this->state_ < State::WRITING)
      return 0.0f;
    return this->length_ == 0 ? 0.0f : 10.0f + 88.0f * this->offset_ / this->length_;
  }

  // What the last answers tell.
  Program program() const { return this->program_; }
  uint8_t messages() const { return this->last_.messages; }
  // Whether the loader has no whole firmware.
  bool is_empty() const {
    return this->program_ == Program::LOADER && this->last_.command == HOLD && this->last_.result == Result::DONE &&
           !this->last_.can_start();
  }
  // Version of the running firmware, empty while it is not known.
  std::string version() const {
    return this->program_ == Program::FIRMWARE ? version_text(this->last_.version) : std::string();
  }
  static std::string version_text(uint32_t version) {
    char text[12];
    std::snprintf(text, sizeof(text), "%u.%u.%u", static_cast<unsigned>(version >> 16 & 0xFF),
                  static_cast<unsigned>(version >> 8 & 0xFF), static_cast<unsigned>(version & 0xFF));
    return text;
  }

  // Tag of the last request.
  uint8_t tag() const { return this->tag_; }
  // Whether nothing is asked, so that another request can go to the display.
  bool is_idle() const { return this->state_ == State::WATCHING && !this->is_looking_; }
  // Get a tag for it. Both kinds of requests count with the same numbers, so an answer fits only its own one.
  uint8_t take_tag() {
    this->tag_ = this->tag_ == 0xFF ? 1 : this->tag_ + 1;
    return this->tag_;
  }

  // Content of the request that is due now, or nothing. It is sent with tag().
  std::vector<uint8_t> poll(uint32_t now, const Permit &permit) {
    if (this->state_ > State::CHECKING)
      return {};
    if (this->state_ == State::WATCHING && !permit.may_ask) {
      this->program_ = Program::UNKNOWN;
      return {};
    }
    if (this->state_ == State::WATCHING && !this->is_looking_)
      return {};
    if (this->is_running() && now - this->since_ >= patience_(this->state_))
      this->give_up_(now);
    if (this->is_running() && now - this->heard_ >= SILENCE_MS &&
        (this->state_ == State::ERASING || this->state_ == State::FINISHING)) {
      this->lose_(State::ASKING, now);
    }
    if (this->state_ > State::CHECKING || now - this->last_ms_ < (this->is_open_ ? ANSWER_MS : this->wait_))
      return {};
    if (this->is_open_) {
      this->is_open_ = false;
      this->miss_(now);
      if (this->state_ > State::CHECKING || now - this->last_ms_ < this->wait_)
        return {};
    }
    if (this->state_ == State::RESTARTING && !permit.may_restart) {
      this->state_ = State::FORBIDDEN;
      return {};
    }
    this->take_tag();
    this->tries_ = std::min<uint8_t>(this->tries_ + 1, LATE);
    this->is_open_ = true;
    this->last_ms_ = now;
    return this->request_();
  }

  // Take the content of an answer: the outcome of the power board, then what the display says.
  void receive(uint8_t tag, const uint8_t *data, size_t length, uint32_t now) {
    if (this->state_ > State::CHECKING || length == 0 || !this->is_mine_(tag))
      return;
    if (data[0] != 0) {
      // What became of an earlier try does not matter any more.
      if (tag != this->tag_ || !this->is_open_)
        return;
      this->is_open_ = false;
      if (data[0] == SILENT || (data[0] != BUSY && this->state_ == State::WATCHING)) {
        this->pause_(now, 0);
        this->miss_(now);
      } else {
        this->pause_(now, data[0] == BUSY ? BUSY_MS : REFUSED_MS);
      }
      return;
    }
    DisplayAnswer answer;
    if (!DisplayAnswer::parse(data + 1, length - 1, answer) || answer.command != this->command_())
      return;
    this->is_open_ = false;
    this->misses_ = 0;
    this->heard_ = now;
    this->last_ = answer;
    if (answer.messages != MESSAGES) {
      this->program_ = Program::UNKNOWN;
      if (this->is_running()) {
        this->state_ = State::FOREIGN;
      } else {
        this->is_looking_ = false;
      }
      return;
    }
    this->program_ = answer.is_firmware ? Program::FIRMWARE : Program::LOADER;
    this->handle_(answer, now);
  }

 protected:
  static constexpr uint8_t HOLD = 1;
  static constexpr uint8_t RESTART = 2;
  static constexpr uint8_t BEGIN = 3;
  static constexpr uint8_t WRITE = 4;
  static constexpr uint8_t FINISH = 5;
  static constexpr uint8_t START = 6;
  static constexpr uint8_t MESSAGES = 1;
  // Outcomes of the power board.
  static constexpr uint8_t BUSY = 2;
  static constexpr uint8_t SILENT = 3;

  static constexpr size_t BLOCK = 160;
  // Tries of the current request whose answers still count.
  static constexpr uint8_t LATE = 8;
  static constexpr uint8_t RESTARTS = 4;
  // How often an installation goes back because the display has restarted or has an error.
  static constexpr uint8_t LOSSES = 3;
  // How often a new firmware may start until it has to run.
  static constexpr uint8_t STARTS = 4;

  // The power board tells after 1 s that there is no answer.
  static constexpr uint32_t ANSWER_MS = 1300;
  static constexpr uint32_t BUSY_MS = 20;
  static constexpr uint32_t REFUSED_MS = 250;
  // While the loader erases its flash.
  static constexpr uint32_t WORK_MS = 50;
  // Before an update begins anew after an error of the flash.
  static constexpr uint32_t FLASH_MS = 250;
  static constexpr uint32_t SILENCE_MS = 15000;
  // Until the loader answers after a restart of the firmware.
  static constexpr uint32_t RESTART_MS = 5000;
  // Until a firmware answers after its start.
  static constexpr uint32_t BOOT_MS = 1500;
  static constexpr uint32_t CHECK_MS = 1000;
  // So long the new firmware has to run.
  static constexpr uint32_t PROOF_MS = 10000;
  static constexpr uint32_t LOOK_MS = 1000;

  static constexpr uint32_t patience_(State state) {
    switch (state) {
      case State::ASKING:
        return 15000;
      case State::RESTARTING:
        return 10000;
      case State::ERASING:
        return 60000;
      case State::WRITING:  // one block
        return 8000;
      case State::FINISHING:
      case State::CHECKING:
        return 45000;
      default:
        return 15000;
    }
  }

  uint8_t command_() const {
    switch (this->state_) {
      case State::RESTARTING:
        return RESTART;
      case State::ERASING:
        return BEGIN;
      case State::WRITING:
        return WRITE;
      case State::FINISHING:
        return FINISH;
      case State::STARTING:
        return START;
      default:
        return this->is_releasing_ ? START : HOLD;
    }
  }

  std::vector<uint8_t> request_() const {
    const uint8_t command = this->command_();
    std::vector<uint8_t> out{DisplayAnswer::MARK, command};
    const uint8_t *file = this->file_;
    if (command == RESTART) {
      out.insert(out.end(), {0xB0, 0x07});
    } else if (command == BEGIN || command == FINISH) {
      out.insert(out.end(), file + 8, file + DISPLAY_FILE_HEAD);  // length and CRC-32
      out.insert(out.end(), file + 4, file + 7);
    } else if (command == WRITE) {
      for (int shift = 0; shift < 32; shift += 8)
        out.push_back(static_cast<uint8_t>(this->offset_ >> shift));
      const uint8_t *data = file + DISPLAY_FILE_HEAD + this->offset_;
      out.insert(out.end(), data, data + std::min(BLOCK, this->length_ - this->offset_));
    }
    return out;
  }

  void handle_(const DisplayAnswer &answer, uint32_t now) {
    switch (this->state_) {
      case State::WATCHING:
        this->watch_(answer, now);
        return;
      case State::ASKING:
        if (!answer.is_firmware) {
          this->enter_(State::ERASING, now);
        } else if (this->has_restarted_ && now - this->restarted_ < RESTART_MS) {
          this->pause_(now, BUSY_MS);
        } else if (this->restarts_ == 0) {
          this->state_ = State::STUCK;
        } else {
          this->restarts_--;
          this->enter_(State::RESTARTING, now);
        }
        return;
      case State::RESTARTING:
        if (answer.is_firmware && answer.result != Result::DONE) {
          this->pause_(now, REFUSED_MS);
        } else {
          this->seek_loader_(now);
        }
        return;
      case State::CHECKING:
        this->check_(answer, now);
        return;
      case State::STARTING:
        if (answer.result == Result::BUSY) {
          this->pause_(now, WORK_MS);
        } else {
          this->enter_(State::CHECKING, now, answer.is_firmware || answer.result != Result::DONE ? 0 : BOOT_MS);
        }
        return;
      default:
        break;
    }
    if (answer.is_firmware) {
      // The display has restarted, and its loader has started the old firmware.
      this->lose_(State::ASKING, now);
    } else if (answer.result == Result::BUSY) {
      this->pause_(now, this->state_ == State::WRITING ? 0 : WORK_MS);
    } else if (answer.result != Result::DONE) {
      // The loader has restarted and knows nothing of this installation, or the flash has an error.
      this->lose_(State::ERASING, now, answer.result == Result::FLASH ? FLASH_MS : 0);
    } else if (this->state_ == State::ERASING) {
      this->offset_ = 0;
      this->enter_(State::WRITING, now);
    } else if (this->state_ == State::WRITING) {
      this->offset_ = std::min(this->offset_ + BLOCK, this->length_);
      this->enter_(this->offset_ < this->length_ ? State::WRITING : State::FINISHING, now);
    } else {
      this->enter_(State::STARTING, now);
    }
  }

  void watch_(const DisplayAnswer &answer, uint32_t now) {
    this->tries_ = 0;
    if (!answer.is_firmware && answer.command == HOLD) {
      if (answer.result == Result::BUSY) {
        this->pause_(now, WORK_MS);
        return;
      }
      if (answer.result == Result::DONE && answer.can_start()) {
        // The question keeps the loader for 10 s, and one with a firmware has to go on.
        this->is_releasing_ = true;
        this->pause_(now, 0);
        return;
      }
    }
    this->is_releasing_ = false;
    this->is_looking_ = false;
  }

  void check_(const DisplayAnswer &answer, uint32_t now) {
    if (!answer.is_firmware) {
      // The start was lost, or the new firmware has restarted the chip.
      if (this->starts_ == 0 || !answer.can_start()) {
        this->state_ = State::REJECTED;
      } else {
        this->enter_(State::STARTING, now);
      }
    } else if (answer.version != DisplayAnswer::version_of(this->file_ + 4)) {
      this->state_ = State::REJECTED;
    } else if (this->is_seen_ && now - this->seen_ >= PROOF_MS) {
      this->state_ = State::DONE;
    } else {
      if (!this->is_seen_) {
        this->is_seen_ = true;
        this->seen_ = now;
      }
      this->pause_(now, CHECK_MS);
    }
  }

  // There was no answer to the last try.
  void miss_(uint32_t now) {
    if (this->state_ == State::RESTARTING) {
      // The firmware may have gone before its answer.
      this->seek_loader_(now);
    } else if (this->state_ == State::STARTING) {
      this->enter_(State::CHECKING, now);
    } else if (this->state_ == State::WATCHING) {
      this->is_releasing_ = false;
      this->pause_(now, LOOK_MS);
      this->misses_++;
      if (this->misses_ >= MISSES) {
        this->program_ = Program::UNKNOWN;
        this->is_looking_ = false;
      }
    }
  }

  void seek_loader_(uint32_t now) {
    this->has_restarted_ = true;
    this->restarted_ = now;
    this->enter_(State::ASKING, now);
  }

  // Begin again with a part of the installation. What is in the flash already stays.
  void lose_(State next, uint32_t now, uint32_t wait = 0) {
    if (this->losses_ == 0) {
      this->state_ = State::FAILED;
      return;
    }
    this->losses_--;
    this->has_restarted_ = false;
    this->enter_(next, now, wait);
  }

  // A step takes too long.
  void give_up_(uint32_t now) {
    switch (this->state_) {
      case State::ASKING:
        this->state_ = State::ABSENT;
        break;
      case State::RESTARTING:
        this->state_ = State::STUCK;
        break;
      case State::STARTING:
      case State::CHECKING:
        this->state_ = State::UNSURE;
        break;
      case State::ERASING:
        this->state_ = State::FAILED;
        break;
      default:
        this->lose_(State::ASKING, now);
        break;
    }
  }

  void enter_(State state, uint32_t now, uint32_t wait = 0) {
    if (state == State::STARTING && this->starts_ > 0)
      this->starts_--;
    if (state == State::STARTING)
      this->is_seen_ = false;
    this->state_ = state;
    this->since_ = now;
    this->heard_ = now;
    this->tries_ = 0;
    this->is_open_ = false;
    this->is_releasing_ = false;
    this->pause_(now, wait);
  }
  void pause_(uint32_t now, uint32_t wait) {
    this->last_ms_ = now;
    this->wait_ = wait;
  }

  // Whether `tag` belongs to one of the last tries of the current request.
  bool is_mine_(uint8_t tag) const {
    if (tag == 0)
      return false;
    // The tags go from 1 to 255.
    const int back = (this->tag_ - tag + 255) % 255;
    return back < this->tries_;
  }

  static constexpr uint8_t MISSES = 3;

  const uint8_t *file_{nullptr};
  size_t length_{0};  // of the firmware
  size_t offset_{0};
  DisplayAnswer last_;
  uint32_t last_ms_{0};  // the last request, or the begin of a pause
  uint32_t wait_{0};
  uint32_t since_{0};  // begin of the step
  uint32_t heard_{0};
  uint32_t restarted_{0};
  uint32_t seen_{0};
  State state_{State::WATCHING};
  Program program_{Program::UNKNOWN};
  uint8_t tag_{0};
  uint8_t tries_{0};
  uint8_t misses_{0};
  uint8_t restarts_{0};
  uint8_t losses_{0};
  uint8_t starts_{0};
  bool is_open_{false};  // the last request waits for its answer
  bool is_releasing_{false};
  bool is_looking_{true};
  bool has_restarted_{false};
  bool is_seen_{false};  // the new firmware has answered
};

// Installation that the user wants. A firmware that does not answer needs the plug pulled, which restarts this ESP32,
// too. So the count is stored, and the installation goes on after the start.
class DisplayOrder {
 public:
  using State = DisplayInstaller::State;
  // How often an installation may begin to erase after a restart.
  static constexpr uint8_t RESUMES = 3;

  // What was stored.
  void load(uint8_t resumes) { this->resumes_ = std::min(resumes, RESUMES); }
  // What has to be stored, 0 without an installation that goes on.
  uint8_t resumes() const { return this->resumes_; }
  // Whether it goes on now. The loader listens only for a moment after the plug is put in, so the first try does not
  // wait until the display may restart.
  bool is_due(bool may_restart) const {
    return this->resumes_ > 0 && !this->is_paused_ && (may_restart || !this->has_tried_);
  }
  // The user begins an installation.
  void begin() {
    this->resumes_ = RESUMES;
    this->is_paused_ = false;
    this->is_resumed_ = false;
  }
  // It goes on after a restart.
  void resume() {
    this->has_tried_ = true;
    this->is_resumed_ = true;
    this->is_counted_ = false;
  }
  // Follow the installation. Only one that erases counts.
  void follow(State state) {
    if (!this->is_resumed_ || this->is_counted_ || state < State::ERASING || state > State::CHECKING)
      return;
    this->is_counted_ = true;
    this->resumes_--;
  }
  // Take the end of the installation.
  void end(State state) {
    if (state == State::ABSENT || state == State::STUCK) {
      // It goes on after the next start of this ESP32.
      this->is_paused_ = true;
    } else if (state != State::FORBIDDEN || !this->is_resumed_) {
      this->resumes_ = 0;
    }
  }

 protected:
  uint8_t resumes_{0};
  bool has_tried_{false};   // since the start of this ESP32
  bool is_paused_{false};
  bool is_resumed_{false};
  bool is_counted_{false};
};

}  // namespace esphome::ecam452
