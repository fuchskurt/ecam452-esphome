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

// Talk with the firmware of the display board: tiles, versions, updates and pictures, see docs/display/module.md of its
// firmware. This file has no dependency on ESPHome, so that it can be tested on a PC.

#include "ecam452_protocol.h"
#include "picture_installer.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

namespace esphome::ecam452 {

// Parts that have a version and updates, in the order of the message.
enum class Part : uint8_t { MODULE, POWER, DISPLAY, PICTURES };
static constexpr size_t PARTS = 4;

enum class Stage : uint8_t {
  NONE = 0,
  WAITING = 1,    // a newer version is there, and the user can install it
  ANNOUNCED = 2,  // it begins now
  RUNNING = 3,
  DONE = 4,
  FAILED = 5,
};

struct NewsItem {
  Stage stage{Stage::NONE};
  uint8_t percent{0};
  uint32_t running{0};  // versions, 0 for none
  uint32_t offered{0};

  bool operator==(const NewsItem &other) const {
    return this->stage == other.stage && this->percent == other.percent && this->running == other.running &&
           this->offered == other.offered;
  }
};
using News = std::array<NewsItem, PARTS>;

// Read a version such as "1.2.3", 0 for another text.
inline uint32_t parse_version(const char *text) {
  uint32_t version = 0;
  for (int place = 0; place < 3; place++) {
    char *end = nullptr;
    const unsigned long number = std::strtoul(text, &end, 10);
    if (end == text || number > 0xFF || *end != (place < 2 ? '.' : '\0'))
      return 0;
    version = version << 8 | static_cast<uint32_t>(number);
    text = end + 1;
  }
  return version;
}

// What the display says about itself.
struct Glance {
  enum class Program : uint8_t { SURFACE = 0, SLOW_SURFACE = 1, FIRMWARE = 2 };
  Program program{Program::FIRMWARE};
  bool has_tiles{false};   // they are on the display
  bool needs_plug{false};  // for the full clock of its processor
  uint32_t pictures{0};    // version, 0 without whole ones
};

class DisplayTalk {
 public:
  // Three pages. A display with fewer places refuses the last ones, which does no harm.
  static constexpr uint8_t TILES = 18;
  static constexpr uint8_t MARK = 0xF6;
  static constexpr uint8_t VERSION = 1;
  // Time of an unknown clock.
  static constexpr std::array<uint8_t, 5> NO_CLOCK{0xFF, 0xFF, 0, 0, 0};
  struct Around {
    bool may_ask;    // no update runs, and the firmware of the display answers
    bool is_linked;  // Home Assistant is connected
    std::array<uint8_t, 5> clock;  // minutes since midnight (2), weekday from Monday on, day, month
  };

  // Ask the display anew. One that has restarted has forgotten all, and begins to count its presses again.
  void reset(bool has_restarted) {
    this->is_present_ = false;
    this->misses_ = 0;
    this->open_ = Ask::NOTHING;
    this->pause_ = 0;
    this->look_wait_ = 0;
    this->forget_();
    if (has_restarted)
      this->taken_ = 0;
  }

  void set_news(const News &news) { this->news_ = news; }
  // Content of a tile without its place, empty for none.
  void set_tile(uint8_t place, std::vector<uint8_t> content) {
    if (place >= TILES || this->tiles_[place].content == content)
      return;
    this->tiles_[place] = {std::move(content), false};
  }

  // Whether the display knows these messages.
  bool is_present() const { return this->is_present_; }
  // Whether the display has the newest news.
  bool is_told() const { return this->is_news_told_ && this->told_ == this->news_; }
  const Glance &glance() const { return this->glance_; }
  // Take the place of a tile that was pressed. Each press comes once.
  bool take_press(uint8_t &place) {
    if (!this->has_press_)
      return false;
    this->has_press_ = false;
    place = this->press_;
    return true;
  }

  // Content of the request that is due now, or nothing.
  std::vector<uint8_t> poll(uint32_t now, const Around &around, PictureInstaller &pictures) {
    this->is_linked_ = around.is_linked;
    if (!around.may_ask) {
      this->open_ = Ask::NOTHING;
      return {};
    }
    if (this->open_ != Ask::NOTHING) {
      if (now - this->sent_ms_ < ANSWER_MS)
        return {};
      this->miss_(now);
    }
    if (now - this->paused_ < this->pause_)
      return {};
    this->pause_ = 0;
    std::vector<uint8_t> out = this->next_(now, around, pictures);
    if (out.empty())
      return out;
    this->sent_ms_ = now;
    this->command_ = out[0];
    out.insert(out.begin(), MARK);
    return out;
  }

  // Whether the last request waits for its answer.
  bool is_open() const { return this->open_ != Ask::NOTHING; }

  // Take the content of its answer: the outcome of the power board, then what the display says.
  void receive(const uint8_t *data, size_t length, uint32_t now, PictureInstaller &pictures) {
    const Ask ask = this->open_;
    if (ask == Ask::NOTHING || length == 0)
      return;
    this->open_ = Ask::NOTHING;
    if (data[0] == static_cast<uint8_t>(Outcome::BUSY)) {
      this->rest_(now, BUSY_MS);
      return;
    }
    if (data[0] != 0 || length < HEAD || data[1] != MARK || data[2] != (this->command_ | ANSWER) ||
        data[4] != VERSION) {
      this->miss_(now);
      return;
    }
    const uint8_t result = data[3];
    data += HEAD;
    length -= HEAD;
    this->misses_ = 0;
    if (ask == Ask::PICTURES) {
      pictures.receive(result, data, length, now);
    } else if (ask == Ask::LOOK) {
      this->on_look_(result, data, length, now, pictures);
    } else if (result == PictureInstaller::RESULT_BUSY) {
      this->rest_(now, BUSY_MS);
    } else if (ask == Ask::NEWS) {
      this->told_ = this->sent_news_;
      this->is_news_told_ = true;
    } else {
      // Another content may have come since the request.
      Tile &tile = this->tiles_[this->sent_tile_];
      tile.is_told = tile.content == this->sent_content_;
    }
  }

 protected:
  enum class Ask : uint8_t { NOTHING, LOOK, NEWS, TILE, PICTURES };
  struct Tile {
    std::vector<uint8_t> content;
    bool is_told{false};
  };

  static constexpr uint8_t LOOK = 1;
  static constexpr uint8_t TILE = 2;
  static constexpr uint8_t NEWS = 3;
  // Outcome, mark, command, result and version.
  static constexpr size_t HEAD = 5;
  static constexpr uint8_t MISSES = 3;
  // The power board tells after 1 s that there is no answer.
  static constexpr uint32_t ANSWER_MS = 1300;
  static constexpr uint32_t BUSY_MS = 20;
  static constexpr uint32_t LOOK_MS = 2000;
  // While the tiles are on the display.
  static constexpr uint32_t QUICK_MS = 200;
  static constexpr uint32_t MISS_MS = 500;
  // A display that does not know these messages, and one that has known them since its start.
  static constexpr uint32_t ABSENT_MS = 60000;
  static constexpr uint32_t LOST_MS = 5000;

  void rest_(uint32_t now, uint32_t wait) {
    this->paused_ = now;
    this->pause_ = wait;
  }
  void forget_() {
    this->is_news_told_ = false;
    for (Tile &tile : this->tiles_)
      tile.is_told = false;
  }
  void miss_(uint32_t now) {
    this->open_ = Ask::NOTHING;
    this->misses_ = std::min<uint8_t>(this->misses_ + 1, MISSES);
    this->look_wait_ = 0;
    this->rest_(now, this->misses_ < MISSES ? MISS_MS : this->has_glance_ ? LOST_MS : ABSENT_MS);
    if (this->misses_ == MISSES) {
      this->is_present_ = false;
      this->forget_();
    }
  }

  std::vector<uint8_t> next_(uint32_t now, const Around &around, PictureInstaller &pictures) {
    const bool is_announced = std::any_of(this->news_.begin(), this->news_.end(),
                                          [](const NewsItem &item) { return item.stage == Stage::ANNOUNCED; });
    if (this->is_present_ && is_announced && !this->is_told())
      return this->tell_news_();
    if (!this->is_present_ || now - this->look_ms_ >= this->look_wait_) {
      this->open_ = Ask::LOOK;
      this->look_ms_ = now;
      std::vector<uint8_t> out{LOOK, this->taken_, static_cast<uint8_t>(around.is_linked ? 1 : 0)};
      out.insert(out.end(), around.clock.begin(), around.clock.end());
      return out;
    }
    if (!this->is_told())
      return this->tell_news_();
    for (uint8_t place = 0; place < TILES; place++) {
      if (this->tiles_[place].is_told)
        continue;
      this->open_ = Ask::TILE;
      this->sent_tile_ = place;
      this->sent_content_ = this->tiles_[place].content;
      std::vector<uint8_t> out{TILE, place};
      out.insert(out.end(), this->sent_content_.begin(), this->sent_content_.end());
      return out;
    }
    std::vector<uint8_t> out = pictures.poll(now);
    if (!out.empty())
      this->open_ = Ask::PICTURES;
    return out;
  }

  std::vector<uint8_t> tell_news_() {
    this->open_ = Ask::NEWS;
    this->sent_news_ = this->news_;
    std::vector<uint8_t> out{NEWS};
    for (const NewsItem &item : this->news_) {
      out.push_back(static_cast<uint8_t>(item.stage));
      out.push_back(item.percent);
      for (const uint32_t version : {item.running, item.offered}) {
        for (int place = 2; place >= 0; place--)
          out.push_back(byte_of(version, place));
      }
    }
    return out;
  }

  void on_look_(uint8_t result, const uint8_t *data, size_t length, uint32_t now, PictureInstaller &pictures) {
    if (result != PictureInstaller::RESULT_DONE || length < 7) {
      this->miss_(now);
      return;
    }
    const auto program = static_cast<Glance::Program>(data[0]);
    if (this->has_glance_ && program != this->glance_.program) {
      this->forget_();
      this->taken_ = 0;
      pictures.restart(now);
    }
    this->has_glance_ = true;
    this->is_present_ = true;
    this->glance_ = {program, (data[1] & 1) != 0, (data[1] & 4) != 0, 0};
    if ((data[1] & 2) != 0)
      this->glance_.pictures = static_cast<uint32_t>(data[2]) << 16 | static_cast<uint32_t>(data[3]) << 8 | data[4];
    this->look_wait_ = this->glance_.has_tiles ? QUICK_MS : LOOK_MS;
    // Nobody can do a press without Home Assistant, and the display shows that.
    const uint8_t number = data[5];
    if (number == 0 || number == this->taken_ || data[6] >= TILES || !this->is_linked_)
      return;
    this->taken_ = number;
    this->press_ = data[6];
    this->has_press_ = true;
    this->look_wait_ = 0;
  }

  News news_{};
  News sent_news_{};
  News told_{};
  std::array<Tile, TILES> tiles_;
  std::vector<uint8_t> sent_content_;
  Glance glance_;
  uint32_t sent_ms_{0};
  uint32_t look_ms_{0};
  uint32_t look_wait_{0};
  uint32_t paused_{0};
  uint32_t pause_{0};
  Ask open_{Ask::NOTHING};
  uint8_t command_{0};
  uint8_t misses_{0};
  uint8_t sent_tile_{0};
  uint8_t taken_{0};  // number of the last press that was done
  uint8_t press_{0};
  bool has_press_{false};
  bool has_glance_{false};
  bool is_present_{false};
  bool is_news_told_{false};
  bool is_linked_{false};
};

}  // namespace esphome::ecam452
