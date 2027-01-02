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

// Packets between the ESP32 and the power board, see PROTOCOL.md. This file has no dependency on ESPHome, so that it
// can be tested on a PC.

#include <cstddef>
#include <cstdint>
#include <vector>

namespace esphome::ecam452 {

struct Packet {
  uint8_t kind{0};
  uint8_t tag{0};
  std::vector<uint8_t> content;
};

// Longest content that the power board takes and sends.
static constexpr size_t CONTENT_MAX = 180;

// CRC-32/MPEG-2, which the power board calculates in hardware.
inline uint32_t packet_crc(const uint8_t *bytes, size_t length) {
  uint32_t crc = 0xFFFFFFFF;
  for (size_t i = 0; i < length; i++) {
    crc ^= static_cast<uint32_t>(bytes[i]) << 24;
    for (int bit = 0; bit < 8; bit++)
      crc = (crc << 1) ^ ((crc >> 31) ? 0x04C11DB7 : 0);
  }
  return crc;
}
inline uint32_t packet_crc(const std::vector<uint8_t> &bytes, size_t length) {
  return packet_crc(bytes.data(), length);
}

inline std::vector<uint8_t> encode_packet(const Packet &packet) {
  std::vector<uint8_t> body{packet.kind, packet.tag};
  body.insert(body.end(), packet.content.begin(), packet.content.end());
  const uint32_t crc = packet_crc(body, body.size());
  for (int shift = 0; shift < 32; shift += 8)
    body.push_back(static_cast<uint8_t>(crc >> shift));
  // The first zero ends what noise has begun. The body is shorter than the longest run without a zero.
  std::vector<uint8_t> bytes{0, 1};
  size_t code = 1;
  for (const uint8_t byte : body) {
    if (byte == 0) {
      code = bytes.size();
      bytes.push_back(1);
    } else {
      bytes.push_back(byte);
      bytes[code]++;
    }
  }
  bytes.push_back(0);
  return bytes;
}

// Collects the bytes of the port into packets.
class PacketParser {
 public:
  // Whether `byte` completes a packet, which is then in `packet`.
  bool receive(uint8_t byte, Packet &packet) {
    if (byte != 0) {
      if (this->raw_.size() <= RAW_MAX)
        this->raw_.push_back(byte);
      return false;
    }
    const bool is_whole = this->is_synced_ && this->raw_.size() <= RAW_MAX && this->decode_(packet);
    this->raw_.clear();
    this->is_synced_ = true;
    return is_whole;
  }

  void reset() {
    this->raw_.clear();
    this->is_synced_ = false;
  }

 protected:
  // Kind, tag, content, CRC and the first code byte.
  static constexpr size_t RAW_MAX = CONTENT_MAX + 7;

  bool decode_(Packet &packet) {
    std::vector<uint8_t> body;
    for (size_t place = 0; place < this->raw_.size();) {
      const size_t end = place + this->raw_[place];
      if (end > this->raw_.size())
        return false;
      for (place++; place < end; place++)
        body.push_back(this->raw_[place]);
      if (place < this->raw_.size())
        body.push_back(0);
    }
    if (body.size() < 6)
      return false;
    const size_t length = body.size() - 4;
    uint32_t crc = 0;
    for (size_t i = 0; i < 4; i++)
      crc |= static_cast<uint32_t>(body[length + i]) << (8 * i);
    if (crc != packet_crc(body, length))
      return false;
    packet.kind = body[0];
    packet.tag = body[1];
    packet.content.assign(body.begin() + 2, body.begin() + length);
    return true;
  }

  std::vector<uint8_t> raw_;
  bool is_synced_{false};
};

}  // namespace esphome::ecam452
