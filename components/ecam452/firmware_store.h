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

// Downloaded firmware of the power board and of the display board in the flash of the ESP32. It stays there over a
// restart, as the loaders listen only for a moment after power-up, before the network is there. This file has no
// dependency on ESPHome, so that it can be tested on a PC.

#include "display_installer.h"
#include "display_talk.h"
#include "installer.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace esphome::ecam452 {

using Sha256 = std::array<uint8_t, 32>;

// Region of the flash, at least FirmwareStore::SIZE bytes long.
class Flash {
 public:
  // Reserves the region. Returns false while an OTA update uses it.
  virtual bool claim() = 0;
  // Gives it free. Its content can change afterwards.
  virtual void release() = 0;
  // Content of the reserved region, nullptr without one.
  virtual const uint8_t *data() const = 0;
  virtual bool erase(size_t offset, size_t length) = 0;
  // Writes a multiple of 16 bytes.
  virtual bool write(size_t offset, const uint8_t *data, size_t length) = 0;
  virtual Sha256 sha256(const uint8_t *data, size_t length) const = 0;

 protected:
  ~Flash() = default;
};

struct StoredFile {
  const uint8_t *data{nullptr};  // nullptr = none
  size_t length{0};
  uint32_t version{0};
  Sha256 sha256{};
};

// Checks the head, the length and the checksum of a file. Returns its version, 0 for a damaged one.
inline uint32_t check_file(Part part, const uint8_t *data, size_t length) {
  const bool is_power = part == Part::POWER;
  static_assert(FILE_HEAD == DISPLAY_FILE_HEAD, "both heads have the same layout");
  if (length <= FILE_HEAD || std::memcmp(data, is_power ? "ECMU" : "ECDU", 4) != 0)
    return 0;
  const uint8_t *firmware = data + FILE_HEAD;
  const size_t size = length - FILE_HEAD;
  const bool has_size = is_power ? size >= 64 && size % 4 == 0 : size >= 1024 && size % 16 == 0;
  if (!has_size || le32(data + 8) != size)
    return 0;
  const uint32_t sum = is_power ? crc32(firmware, size) : packet_crc(firmware, size);
  return sum == le32(data + 12) ? DisplayAnswer::version_of(data + 4) : 0;
}

// Each board has a record in a sector of its own, followed by the file. The record is erased first and written last, so
// only a whole file has one.
class FirmwareStore {
 public:
  static constexpr size_t SECTOR = 4096;
  static constexpr size_t POWER_SIZE = 124 * 1024 - 8 + FILE_HEAD;
  static constexpr size_t DISPLAY_SIZE = 96 * 1024;
  static constexpr size_t DISPLAY_PLACE = 132 * 1024;
  static constexpr size_t SIZE = 256 * 1024;
  static_assert(DISPLAY_PLACE >= SECTOR + POWER_SIZE && DISPLAY_PLACE % SECTOR == 0, "the files must not overlap");
  static_assert(SIZE >= DISPLAY_PLACE + SECTOR + DISPLAY_SIZE, "both files have to fit");

  explicit FirmwareStore(Flash &flash) : flash_(flash) {}

  // Largest file of a board.
  static constexpr size_t size_of(Part part) { return part == Part::POWER ? POWER_SIZE : DISPLAY_SIZE; }

  // Reserves the flash. Returns false while an OTA update uses it.
  bool claim() {
    if (!this->is_claimed_ && this->flash_.claim()) {
      this->is_claimed_ = true;
      this->finds_ = {};
    }
    return this->is_claimed_;
  }
  void release() {
    if (this->is_claimed_)
      this->flash_.release();
    this->is_claimed_ = false;
  }

  // Returns the file of a board with its checksums verified, which is valid until release().
  const StoredFile &find(Part part) {
    static const StoredFile NONE;
    if (!this->is_claimed_ || this->flash_.data() == nullptr)
      return NONE;
    Find &find = this->finds_[index_(part)];
    if (!find.is_done) {
      find.is_done = true;
      find.file = this->read_(part);
    }
    return find.file;
  }

  // Starts to write a file. Returns false if the flash does not work.
  bool begin(Part part, uint32_t version, size_t length, const Sha256 &sha256) {
    if (!this->is_claimed_ || this->flash_.data() == nullptr || length > size_of(part))
      return false;
    this->finds_[index_(part)] = {};
    this->part_ = part;
    this->wanted_ = {nullptr, length, version, sha256};
    this->offset_ = 0;
    this->block_.clear();
    return this->flash_.erase(place_(part), SECTOR);
  }
  // Writes the next bytes. Returns false if the flash does not work.
  bool add(const uint8_t *data, size_t length) {
    while (length > 0) {
      const size_t count = std::min(length, BLOCK - this->block_.size());
      this->block_.insert(this->block_.end(), data, data + count);
      data += count;
      length -= count;
      if (this->block_.size() == BLOCK && !this->write_block_())
        return false;
    }
    return true;
  }
  // Ends the file. Returns whether it is the wanted one.
  bool finish() {
    const bool is_written = this->block_.empty() || this->write_block_();
    this->block_.shrink_to_fit();
    const uint8_t *data = this->flash_.data() + place_(this->part_) + SECTOR;
    if (!is_written || this->flash_.sha256(data, this->wanted_.length) != this->wanted_.sha256 ||
        check_file(this->part_, data, this->wanted_.length) != this->wanted_.version)
      return false;
    this->finds_[index_(this->part_)] = {};
    return this->flash_.write(place_(this->part_), this->record_().data(), RECORD) &&
           this->find(this->part_).data != nullptr;
  }

 protected:
  struct Find {
    StoredFile file;
    bool is_done{false};
  };
  static constexpr size_t BLOCK = 1024;
  // "ECST", the board, 0 (3), the version and the length (4 each), the SHA-256 of the file, the CRC-32 of these 48
  // bytes, and 0 (12).
  static constexpr size_t RECORD = 64;
  static constexpr size_t RECORD_SUM = 48;

  static constexpr size_t place_(Part part) { return part == Part::POWER ? 0 : DISPLAY_PLACE; }
  static constexpr size_t index_(Part part) { return part == Part::POWER ? 0 : 1; }

  bool write_block_() {
    const size_t place = place_(this->part_) + SECTOR + this->offset_;
    if (this->offset_ % SECTOR == 0 && !this->flash_.erase(place, SECTOR))
      return false;
    this->block_.resize((this->block_.size() + 15) / 16 * 16, 0xFF);
    const bool is_written = this->flash_.write(place, this->block_.data(), this->block_.size());
    this->offset_ += this->block_.size();
    this->block_.clear();
    return is_written;
  }

  std::vector<uint8_t> record_() const {
    std::vector<uint8_t> bytes{'E', 'C', 'S', 'T', static_cast<uint8_t>(this->part_), 0, 0, 0};
    const auto add = [&bytes](uint32_t value) {
      for (int place = 0; place < 4; place++)
        bytes.push_back(byte_of(value, place));
    };
    add(this->wanted_.version);
    add(this->wanted_.length);
    bytes.insert(bytes.end(), this->wanted_.sha256.begin(), this->wanted_.sha256.end());
    add(crc32(bytes.data(), bytes.size()));
    bytes.resize(RECORD);
    return bytes;
  }

  StoredFile read_(Part part) const {
    const uint8_t *record = this->flash_.data() + place_(part);
    if (std::memcmp(record, "ECST", 4) != 0 || record[4] != static_cast<uint8_t>(part) ||
        le32(record + RECORD_SUM) != crc32(record, RECORD_SUM))
      return {};
    StoredFile file{record + SECTOR, le32(record + 12), le32(record + 8), {}};
    std::copy_n(record + 16, file.sha256.size(), file.sha256.begin());
    if (file.length > size_of(part) || this->flash_.sha256(file.data, file.length) != file.sha256 ||
        check_file(part, file.data, file.length) != file.version)
      return {};
    return file;
  }

  Flash &flash_;
  std::array<Find, 2> finds_{};
  StoredFile wanted_;
  std::vector<uint8_t> block_;
  size_t offset_{0};
  Part part_{Part::POWER};
  bool is_claimed_{false};
};

}  // namespace esphome::ecam452
