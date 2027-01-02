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

// Installation of the pictures of the display, see docs/display/pictures.md of its firmware. Only sectors that differ
// are fetched and sent, the index with the sectors 7 to 0 as the last ones. This file has no dependency on ESPHome, so
// that it can be tested on a PC.

#include "ecam452_protocol.h"
#include "packet.h"

#include <algorithm>
#include <bitset>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <vector>

namespace esphome::ecam452 {

// Head of the file: "ECPU", the version (3), 0, the number of sectors and 0 (2 each), and the CRC-32/MPEG-2 of the
// table.
struct PictureHead {
  static constexpr size_t LENGTH = 16;
  // Sectors of the flash, and those of the index, which the file always has.
  static constexpr size_t SECTORS = 4096;
  static constexpr size_t INDEX = 8;
  // Longest file: its head, its table and sectors that cannot be packed.
  static constexpr size_t FILE_MAX = LENGTH + 8 * (SECTORS + 1) + 4096 * SECTORS;

  uint32_t version{0};  // major, minor and patch from the third byte downwards
  uint16_t sectors{0};
  uint32_t sum{0};

  // False for another file.
  static bool parse(const std::vector<uint8_t> &data, PictureHead &out) {
    if (data.size() < LENGTH || data[0] != 'E' || data[1] != 'C' || data[2] != 'P' || data[3] != 'U')
      return false;
    out.version = static_cast<uint32_t>(data[4]) << 16 | static_cast<uint32_t>(data[5]) << 8 | data[6];
    out.sectors = le16(&data[8]);
    out.sum = le32(&data[12]);
    return out.sectors >= INDEX && out.sectors <= SECTORS;
  }
};

// Gives a part of the file.
class PictureSource {
 public:
  // Ask for bytes from `offset` on. What was asked before is forgotten.
  virtual void open(size_t offset, size_t length) = 0;
  // Get at most `length` of the next bytes: their number, 0 while none are there, and less than 0 for a fault.
  virtual int read(uint8_t *into, size_t length) = 0;
  virtual void close() = 0;

 protected:
  ~PictureSource() = default;
};

// Installs a file. Its requests and their answers have no mark and no outcome of the power board.
class PictureInstaller {
 public:
  enum class State : uint8_t {
    IDLE,
    HEAD,       // it reads the head of the file
    TABLE,      // it reads the table of the file
    COMPARING,  // it asks for the check values of the flash
    SENDING,
    RENEWING,  // the display has to take the new pictures
    DONE,
    FAILED,
  };
  // Commands of the display.
  static constexpr uint8_t SUMS = 4;
  static constexpr uint8_t WRITE = 5;
  static constexpr uint8_t STORE = 6;
  static constexpr uint8_t RENEW = 7;
  // Results of the display.
  static constexpr uint8_t RESULT_DONE = 0;
  static constexpr uint8_t RESULT_BUSY = 1;
  static constexpr uint8_t RESULT_REFUSED = 2;

  // Install the file of a `source`, which has to stay there, for a display with the version `display`, 0 if that is not
  // known. The display uses no surface of another version.
  void begin(PictureSource *source, uint32_t display, uint32_t now) {
    this->display_ = display;
    this->may_connect_ = false;
    this->source_ = source;
    this->head_ = {};
    this->table_.clear();
    this->failures_ = 0;
    this->restarts_ = 0;
    this->error_ = nullptr;
    this->is_waiting_ = false;
    this->read_(0, PictureHead::LENGTH, State::HEAD, now);
  }
  // Back to the rest, after the end of an installation was seen.
  void end() { this->state_ = State::IDLE; }
  // The display gets another update, so its silence does not count.
  void hold(uint32_t now) { this->heard_ = now; }
  // Another program of the display runs: it begins with the check values again, and a display that had to take the new
  // pictures has done so.
  void restart(uint32_t now) {
    if (this->state_ == State::RENEWING) {
      this->finish_(State::DONE, nullptr);
    } else if (this->state_ == State::COMPARING || this->state_ == State::SENDING) {
      if (this->restarts_ >= RESTARTS) {
        this->finish_(State::FAILED, "the display restarts again and again");
        return;
      }
      this->restarts_++;
      this->compare_(now);
    }
  }

  State state() const { return this->state_; }
  bool is_running() const { return this->state_ > State::IDLE && this->state_ < State::DONE; }
  // Why it has failed.
  const char *error() const { return this->error_; }
  // Version of the file.
  uint32_t version() const { return this->head_.version; }
  // In percent.
  float progress() const {
    if (this->state_ != State::SENDING || this->total_ == 0)
      return this->state_ >= State::RENEWING ? 99.0f : 0.0f;
    return 99.0f * (this->total_ - this->wanted_.count() - this->queue_.size()) / this->total_;
  }

  // Read the file, as far as there is room for it. A connection can stop the loop for seconds, so a new one begins only
  // if it `may_connect`.
  void loop(uint32_t now, bool may_connect = true) {
    this->may_connect_ = may_connect;
    if (!this->is_running())
      return;
    if (this->must_open_) {
      if (!may_connect) {
        // It waits for the machine, not for the display.
        this->heard_ = now;
        return;
      }
      this->open_(this->position_, this->end_ - this->position_, now);
    }
    if (this->state_ >= State::COMPARING && now - this->heard_ >= SILENT_MS) {
      this->finish_(State::FAILED, "the display does not answer");
      return;
    }
    if (this->is_waiting_) {
      if (now - this->waited_ < RETRY_MS)
        return;
      this->is_waiting_ = false;
      if (this->state_ < State::COMPARING)
        this->read_(0, PictureHead::LENGTH, State::HEAD, now);
    }
    if (this->state_ == State::HEAD || this->state_ == State::TABLE) {
      this->load_(now);
    } else if (this->state_ == State::SENDING) {
      this->fill_(now);
    }
  }

  // Command and content of the request that is due now, or nothing.
  std::vector<uint8_t> poll(uint32_t now) {
    if (now - this->paused_ < this->pause_)
      return {};
    this->pause_ = 0;
    if (this->state_ == State::SENDING && this->queue_.empty() && this->wanted_.none()) {
      this->source_->close();
      this->is_open_ = false;
      this->state_ = State::RENEWING;
    }
    switch (this->state_) {
      case State::COMPARING: {
        const size_t count = std::min<size_t>(SUMS_MOST, this->head_.sectors - this->compared_);
        return {SUMS, byte_of(this->compared_, 0), byte_of(this->compared_, 1), static_cast<uint8_t>(count)};
      }
      case State::SENDING: {
        std::vector<uint8_t> out = this->send_();
        // It waits for the network, not for the display.
        if (out.empty())
          this->heard_ = now;
        return out;
      }
      case State::RENEWING:
        return {RENEW};
      default:
        return {};
    }
  }

  // Take the answer to the last request: its result, and what follows the head.
  void receive(uint8_t result, const uint8_t *data, size_t length, uint32_t now) {
    if (this->state_ < State::COMPARING || !this->is_running())
      return;
    this->heard_ = now;
    if (result > RESULT_REFUSED) {
      this->finish_(State::FAILED, "the external flash of the display does not work");
    } else if (this->state_ == State::COMPARING) {
      this->on_sums_(result, data, length, now);
    } else if (this->state_ == State::RENEWING) {
      if (result == RESULT_DONE) {
        this->finish_(State::DONE, nullptr);
      } else if (result == RESULT_REFUSED) {
        this->finish_(State::FAILED, "the display does not take the pictures");
      } else {
        this->rest_(now);
      }
    } else if (!this->queue_.empty()) {
      this->on_sector_(result, now);
    }
  }

 protected:
  struct Packed {
    uint16_t number;
    size_t length;
    std::vector<uint8_t> bytes;
    size_t sent;
    bool is_begun;  // the display writes it
    uint8_t tries;

    bool is_whole() const { return this->bytes.size() == this->length; }
  };

  static constexpr size_t SECTOR = 4096;
  static constexpr size_t ENTRY = 8;
  static constexpr size_t SUMS_MOST = 42;
  // A request has 180 bytes, and 6 of them are its head.
  static constexpr size_t PART = CONTENT_MAX - 6;
  // Bytes that are read at once.
  static constexpr size_t CHUNK = 512;
  // Unchanged sectors that are read and left out, because another connection takes longer.
  static constexpr size_t GAP = 16;
  // Until the display is asked again while it writes.
  static constexpr uint32_t BUSY_MS = 10;
  static constexpr uint32_t SILENT_MS = 60000;
  // Without a byte of the network.
  static constexpr uint32_t STALL_MS = 15000;
  // Until the next try after a fault of the network.
  static constexpr uint32_t RETRY_MS = 5000;
  static constexpr uint8_t FAILURES = 5;
  static constexpr uint8_t RESTARTS = 5;
  static constexpr uint8_t TRIES = 5;

  size_t place_(size_t sector) const { return le32(&this->table_[sector * ENTRY + 4]); }
  uint32_t sum_(size_t sector) const { return le32(&this->table_[sector * ENTRY]); }

  void rest_(uint32_t now) {
    this->paused_ = now;
    this->pause_ = BUSY_MS;
  }
  void finish_(State state, const char *error) {
    this->source_->close();
    this->is_open_ = false;
    this->must_open_ = false;
    this->queue_.clear();
    this->table_.clear();
    this->table_.shrink_to_fit();
    this->error_ = error;
    this->state_ = state;
  }
  void read_(size_t offset, size_t length, State state, uint32_t now) {
    this->state_ = state;
    this->loaded_.clear();
    this->wish_ = length;
    this->open_(offset, length, now);
  }
  void open_(size_t offset, size_t length, uint32_t now) {
    this->must_open_ = !this->may_connect_;
    if (this->may_connect_)
      this->source_->open(offset, length);
    this->is_open_ = true;
    this->position_ = offset;
    this->end_ = offset + length;
    this->got_ = now;
  }
  // The network has a fault. A sector goes on with the bytes that are missing.
  void lose_(uint32_t now) {
    this->source_->close();
    this->is_open_ = false;
    if (this->failures_ >= FAILURES) {
      this->finish_(State::FAILED, "the file cannot be loaded");
      return;
    }
    this->failures_++;
    this->is_waiting_ = true;
    this->waited_ = now;
  }

  // Read bytes of the open part to the end of `into`, which gets at most `length`. Returns false after a fault.
  bool take_(std::vector<uint8_t> &into, size_t length, uint32_t now) {
    if (this->must_open_)
      return true;
    uint8_t bytes[CHUNK];
    const int count = this->source_->read(bytes, std::min(length - into.size(), CHUNK));
    if (count > 0) {
      into.insert(into.end(), bytes, bytes + count);
      this->position_ += count;
      this->got_ = now;
      return true;
    }
    if (count == 0 && now - this->got_ < STALL_MS)
      return true;
    this->lose_(now);
    return false;
  }

  void load_(uint32_t now) {
    if (!this->take_(this->loaded_, this->wish_, now) || this->loaded_.size() < this->wish_)
      return;
    if (this->state_ == State::HEAD) {
      if (!PictureHead::parse(this->loaded_, this->head_)) {
        this->finish_(State::FAILED, "the file has no pictures for the display");
        return;
      }
      if (this->display_ != 0 && this->head_.version != this->display_) {
        this->finish_(State::FAILED, "they are for another version of the display than its firmware");
        return;
      }
      // The last entry has the length of the file.
      this->read_(PictureHead::LENGTH, ENTRY * (this->head_.sectors + 1), State::TABLE, now);
      return;
    }
    this->table_.swap(this->loaded_);
    this->loaded_ = {};
    if (!this->is_valid_()) {
      this->finish_(State::FAILED, "the file is damaged");
      return;
    }
    this->source_->close();
    this->is_open_ = false;
    this->heard_ = now;
    this->compare_(now);
  }

  bool is_valid_() const {
    if (packet_crc(this->table_, this->table_.size()) != this->head_.sum)
      return false;
    size_t place = PictureHead::LENGTH + this->table_.size();
    for (size_t sector = 0; sector < this->head_.sectors; sector++) {
      const size_t end = this->place_(sector + 1);
      if (this->place_(sector) != place || end <= place || end - place > SECTOR)
        return false;
      place = end;
    }
    return true;
  }

  void compare_(uint32_t now) {
    this->state_ = State::COMPARING;
    this->source_->close();
    this->is_open_ = false;
    this->queue_.clear();
    this->wanted_.reset();
    this->compared_ = 0;
    this->total_ = 0;
    this->rest_(now);
  }

  void on_sums_(uint8_t result, const uint8_t *data, size_t length, uint32_t now) {
    const size_t count = std::min<size_t>(SUMS_MOST, this->head_.sectors - this->compared_);
    if (result != RESULT_DONE || length < 4 * count) {
      this->rest_(now);
      return;
    }
    for (size_t i = 0; i < count; i++) {
      if (le32(data + 4 * i) != this->sum_(this->compared_ + i))
        this->wanted_.set(this->compared_ + i);
    }
    this->compared_ += count;
    if (this->compared_ < this->head_.sectors)
      return;
    // The display erases the first sector before it writes another one.
    if (this->wanted_.any())
      this->wanted_.set(0);
    this->total_ = this->wanted_.count();
    this->state_ = State::SENDING;
  }

  // First the parts from the front, then the index from behind.
  size_t next_() const {
    for (size_t sector = PictureHead::INDEX; sector < this->head_.sectors; sector++) {
      if (this->wanted_[sector])
        return sector;
    }
    size_t sector = PictureHead::INDEX - 1;
    while (sector > 0 && !this->wanted_[sector])
      sector--;
    return sector;
  }

  // Read the next sector while the display writes the one before.
  void fill_(uint32_t now) {
    if (this->queue_.empty() || (this->queue_.size() < 2 && this->queue_.back().is_whole())) {
      if (this->wanted_.none())
        return;
      const size_t sector = this->next_();
      this->wanted_.reset(sector);
      const size_t length = this->place_(sector + 1) - this->place_(sector);
      this->queue_.push_back({static_cast<uint16_t>(sector), length, {}, 0, false, 0});
      this->queue_.back().bytes.reserve(length);
    }
    Packed &own = this->queue_.back();
    if (own.is_whole())
      return;
    const size_t place = this->place_(own.number) + own.bytes.size();
    if (!this->is_open_ || place < this->position_ || place >= this->end_) {
      // All that follows without a large gap comes with one connection.
      size_t last = own.number;
      for (size_t sector = last + 1; last >= PictureHead::INDEX && sector < this->head_.sectors && sector <= last + GAP;
           sector++) {
        if (this->wanted_[sector])
          last = sector;
      }
      this->open_(place, this->place_(last + 1) - place, now);
    }
    if (place > this->position_) {
      std::vector<uint8_t> unused;
      this->take_(unused, place - this->position_, now);
      return;
    }
    if (this->take_(own.bytes, own.length, now) && own.is_whole())
      this->failures_ = 0;
  }

  std::vector<uint8_t> send_() {
    if (this->queue_.empty())
      return {};
    Packed &front = this->queue_.front();
    Packed &own = front.is_begun ? this->queue_.back() : front;
    this->is_store_ = false;
    if (own.sent < own.length) {
      const size_t count = std::min(PART, own.length - own.sent);
      if (own.bytes.size() >= own.sent + count) {
        std::vector<uint8_t> out{WRITE, byte_of(own.number, 0), byte_of(own.number, 1), byte_of(own.sent, 0),
                                 byte_of(own.sent, 1)};
        out.insert(out.end(), own.bytes.begin() + own.sent, own.bytes.begin() + own.sent + count);
        this->asked_ = own.number;
        return out;
      }
      if (!front.is_begun)
        return {};
    }
    this->is_store_ = true;
    this->asked_ = front.number;
    std::vector<uint8_t> out{STORE, byte_of(front.number, 0), byte_of(front.number, 1), byte_of(front.length, 0),
                             byte_of(front.length, 1)};
    for (int place = 0; place < 4; place++)
      out.push_back(byte_of(this->sum_(front.number), place));
    return out;
  }

  void on_sector_(uint8_t result, uint32_t now) {
    Packed &own = this->queue_.front().number == this->asked_ ? this->queue_.front() : this->queue_.back();
    if (result == RESULT_REFUSED) {
      if (own.tries >= TRIES) {
        this->finish_(State::FAILED, "a sector of the file is damaged, or does not reach the display");
        return;
      }
      own.tries++;
      own.is_begun = false;
      // The display has room for one sector beside that which it writes.
      for (Packed &each : this->queue_)
        each.sent = 0;
    } else if (!this->is_store_) {
      if (result == RESULT_DONE) {
        own.sent += std::min(PART, own.length - own.sent);
      } else {
        this->rest_(now);
      }
    } else if (result == RESULT_DONE) {
      this->queue_.pop_front();
    } else {
      // The next sector can come meanwhile.
      const Packed &next = this->queue_.back();
      if (own.is_begun && (next.sent == next.length || !next.is_whole()))
        this->rest_(now);
      own.is_begun = true;
    }
  }

  PictureSource *source_{nullptr};
  PictureHead head_;
  std::vector<uint8_t> table_;
  std::vector<uint8_t> loaded_;  // of the head or the table
  size_t wish_{0};               // their length
  std::bitset<PictureHead::SECTORS> wanted_;  // differ, and are not in the queue yet
  std::deque<Packed> queue_;                  // at most two
  size_t total_{0};
  size_t compared_{0};
  uint32_t display_{0};  // version of the display, 0 if it is not known
  size_t position_{0};   // next byte of the open part
  size_t end_{0};
  const char *error_{nullptr};
  uint32_t got_{0};     // last byte of the network
  uint32_t heard_{0};   // last answer
  uint32_t waited_{0};  // begin of the wait after a fault of the network
  uint32_t paused_{0};
  uint32_t pause_{0};
  uint16_t asked_{0};  // sector of the last request
  uint8_t failures_{0};
  uint8_t restarts_{0};
  State state_{State::IDLE};
  bool is_open_{false};
  bool may_connect_{false};
  bool must_open_{false};  // the open part waits for a connection
  bool is_waiting_{false};
  bool is_store_{false};
};

}  // namespace esphome::ecam452
