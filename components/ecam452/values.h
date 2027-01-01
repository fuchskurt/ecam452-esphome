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

// Settings, counters, recipes and profiles as the power board tells them. This file has no dependency on ESPHome, so
// that it can be tested on a PC.

#include "ecam452_protocol.h"

#include <array>
#include <bitset>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace esphome::ecam452 {

struct Value {
  uint16_t number;
  uint32_t value;
};

// Read the records of a message: number, count, and the values. An incomplete record ends it.
inline std::vector<Value> parse_values(const std::vector<uint8_t> &content) {
  std::vector<Value> values;
  for (size_t place = 0; place + 3 <= content.size();) {
    const uint16_t first = le16(content.data() + place);
    const uint8_t count = content[place + 2];
    place += 3;
    if (place + 4 * count > content.size())
      break;
    for (uint8_t i = 0; i < count; i++, place += 4)
      values.push_back({(uint16_t) (first + i), le32(content.data() + place)});
  }
  return values;
}

// Content of a request that sets values.
inline std::vector<uint8_t> set_content(uint16_t first, const std::vector<uint32_t> &values) {
  std::vector<uint8_t> content{(uint8_t) first, (uint8_t) (first >> 8)};
  for (const uint32_t value : values) {
    for (int place = 0; place < 4; place++)
      content.push_back(byte_of(value, place));
  }
  return content;
}

// The values that this component shows. The power board has more.
class Values {
 public:
  bool has(uint16_t number) const {
    const size_t place = place_(number);
    return place < ROOM && this->known_[place];
  }
  // 0 for an unknown one.
  uint32_t get(uint16_t number) const {
    const size_t place = place_(number);
    return place < ROOM ? this->values_[place] : 0;
  }
  // Values that follow each other.
  template<size_t COUNT> std::array<uint32_t, COUNT> get_all(uint16_t first) const {
    std::array<uint32_t, COUNT> out{};
    for (size_t i = 0; i < COUNT; i++)
      out[i] = this->get(first + i);
    return out;
  }
  // False for a value that is not kept.
  bool set(uint16_t number, uint32_t value) {
    const size_t place = place_(number);
    if (place >= ROOM)
      return false;
    this->known_[place] = true;
    this->values_[place] = value;
    return true;
  }

 protected:
  struct Range {
    uint16_t first;
    uint16_t count;
  };
  static constexpr Range RANGES[] = {{5, 1},    {16, 3},   {20, 3},   {27, 1},   {30, 1},   {500, 5},  {1000, 15},
                                     {2000, 42}, {3004, 3}, {4000, 4}, {7026, 2}, {8000, 6}, {9000, 96}};
  static constexpr size_t ROOM = 1 + 3 + 3 + 1 + 1 + 5 + 15 + 42 + 3 + 4 + 2 + 6 + 96;
  // ROOM for a value that is not kept.
  static constexpr size_t place_(uint16_t number) {
    size_t place = 0;
    for (const Range &range : RANGES) {
      if (number >= range.first && number < range.first + range.count)
        return place + (number - range.first);
      place += range.count;
    }
    return ROOM;
  }

  std::array<uint32_t, ROOM> values_{};
  std::bitset<ROOM> known_;
};

}  // namespace esphome::ecam452
