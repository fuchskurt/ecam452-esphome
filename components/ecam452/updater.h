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

// Update of the whole machine from a release: power board, display board, pictures. This file has no dependency on
// ESPHome, so that it can be tested on a PC.

#include "firmware_store.h"
#include "picture_installer.h"
#include "release.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>

namespace esphome::ecam452 {

// Reads files of the web server.
class Server : public PictureSource {
 public:
  // Selects the file for open(), which reads all of it with a length of 0.
  virtual void select(const std::string &url) = 0;
  // Whether all bytes of the answer were read.
  virtual bool is_whole() const = 0;

 protected:
  ~Server() = default;
};

// What the update needs of the machine.
class Machine {
 public:
  enum class Readiness : uint8_t {
    NOT_YET,      // no connection, or another installation runs
    SWITCHED_ON,  // the part can only be installed in standby
    READY,
  };

  // Installed version, 0 for none, nothing while it is not known.
  virtual std::optional<uint32_t> version_of(Part part) const = 0;
  virtual Readiness readiness_of(Part part) const = 0;
  // Whether the network is up, and a new connection, which can block the loop for seconds, delays nothing.
  virtual bool may_connect() const = 0;

  // Starts an installation. `file` has to stay valid until the end. `is_resumed` is set for is_due().
  virtual bool install(Part part, const StoredFile &file, bool is_resumed) = 0;
  virtual bool install_pictures(PictureSource *source) = 0;
  virtual bool is_busy(Part part) const = 0;
  // In percent.
  virtual float progress_of(Part part) const = 0;
  // DONE or FAILED after an installation, NONE if it goes on after a restart.
  virtual Stage ending_of(Part part) const = 0;
  // Error of the last installation of the power board.
  virtual const char *power_error() const = 0;

  // Whether an installation goes on after a restart, and whether it can go on now.
  virtual bool is_stored(Part part) const = 0;
  virtual bool is_due(Part part) const = 0;
  // Stores that the part has to be installed after the next power-up, as its loader listens then.
  virtual void store(Part part) = 0;

  // Shows a text in Last Request.
  virtual void tell(const std::string &text) = 0;

 protected:
  ~Machine() = default;
};

constexpr uint8_t bit_of(Part part) { return static_cast<uint8_t>(1 << static_cast<int>(part)); }

class Updater {
 public:
  Updater(Machine &machine, Server &server, Flash &flash) : machine_(machine), server_(server), store_(flash) {}

  void set_url(const char *url) { this->url_ = url; }
  // Starts with the order() before the restart, 0 for none.
  void begin(uint32_t order, uint32_t now) {
    this->looked_ = now;
    this->look_wait_ = FIRST_MS;
    for (Known &known : this->known_)
      known.heard = now;
    this->repaired_ = now - AGAIN_MS;
    if (order == 0)
      return;
    this->order_ = {static_cast<uint8_t>(order & PARTS_MASK), (order & FORCED_BIT) != 0, (order & REPAIR_BIT) != 0,
                    false};
    this->resumes_ = static_cast<uint8_t>(order >> RESUMES_SHIFT);
    if (this->resumes_ == 0) {
      this->order_ = {};
      this->machine_.tell("Update stopped after too many restarts: press Install again");
      return;
    }
    this->resumes_--;
    this->tries_ = TRIES;
    this->wait_(now, FIRST_MS);
  }
  // What has to be stored over a restart, 0 for nothing.
  uint32_t order() const {
    if (this->order_.parts == 0 || this->order_.is_automatic)
      return 0;
    return this->order_.parts | (this->order_.is_forced ? FORCED_BIT : 0) | (this->order_.is_repair ? REPAIR_BIT : 0) |
           static_cast<uint32_t>(this->resumes_) << RESUMES_SHIFT;
  }

  // Installs the release. Without `is_forced` only parts with an older version.
  void install(bool is_forced, uint32_t now) {
    if (!is_forced && !this->is_offered()) {
      if (this->notice_.empty() || this->is_running())
        return;
      this->machine_.tell("Update refused: " + this->notice_);
      return;
    }
    this->take_order_(now, {ALL_PARTS, is_forced, false, false});
  }
  // Compares all pictures with the release, and writes what differs.
  void repair_pictures(uint32_t now) {
    if (this->is_running()) {
      this->machine_.tell("Pictures refused: an update runs");
      return;
    }
    this->take_order_(now, {bit_of(Part::PICTURES), false, true, false});
  }
  // Reads firmware.json.
  void check(uint32_t now) {
    if (this->phase_ == Phase::REST && this->machine_.may_connect())
      this->look_(now);
  }

  void loop(uint32_t now) {
    this->follow_(now);
    switch (this->phase_) {
      case Phase::REST:
        this->rest_(now);
        break;
      case Phase::LOOKING:
        this->read_release_(now);
        break;
      case Phase::LOADING:
        this->load_(now);
        break;
      case Phase::INSTALLING:
        this->watch_(now);
        break;
      case Phase::PROVING:
        this->prove_(now);
        break;
    }
  }

  // Whether an update is in progress, not one that waits.
  bool is_running() const { return this->order_.parts != 0 && !this->is_waiting_; }
  bool is_loading() const { return this->phase_ == Phase::LOOKING || this->phase_ == Phase::LOADING; }
  // Of the whole update in percent.
  float progress() const { return this->progress_; }
  // Whether the release has a newer version of a part.
  bool is_offered() const {
    if (!this->release_.is_known)
      return false;
    return this->is_older_(Part::POWER) || this->is_older_(Part::DISPLAY) || this->is_older_(Part::PICTURES);
  }
  const Release &release() const { return this->release_; }
  // Why the release cannot be installed, empty if it can.
  const std::string &notice() const { return this->notice_; }

  // Installed version, with the boards that have another one. Empty while it is not known.
  std::string installed() const {
    const Known &power = this->of_(Part::POWER);
    if (!power.version.has_value())
      return power.is_lost ? "unknown" : "";
    const std::string first = text_(*power.version);
    std::string others;
    for (const Part part : {Part::DISPLAY, Part::PICTURES}) {
      const Known &known = this->of_(part);
      if (known.version.has_value() ? known.version == power.version : !known.is_lost || part == Part::PICTURES)
        continue;
      others += (others.empty() ? "" : ", ") + std::string(name_(part)) + " " +
                (known.version.has_value() ? text_(*known.version) : "unknown");
    }
    return others.empty() ? first : first + " (" + others + ")";
  }

 protected:
  enum class Phase : uint8_t {
    REST,
    LOOKING,     // it reads firmware.json
    LOADING,     // it loads a firmware into the flash of the ESP32
    INSTALLING,
    PROVING,     // the new version has to answer
  };
  struct Order {
    uint8_t parts;      // bits, 0 = none
    bool is_forced;     // also parts with a newer version
    bool is_repair;     // the pictures, also with the same version
    bool is_automatic;  // for a board without a firmware
  };
  struct Known {
    std::optional<uint32_t> version;
    uint32_t heard{0};
    bool is_lost{false};  // no answer for SILENT_MS
  };
  enum class Need : uint8_t { NO, YES, UNKNOWN };
  using Readiness = Machine::Readiness;

  static constexpr uint8_t ALL_PARTS = bit_of(Part::POWER) | bit_of(Part::DISPLAY) | bit_of(Part::PICTURES);
  static constexpr uint32_t PARTS_MASK = ALL_PARTS;
  static constexpr uint32_t FORCED_BIT = 1 << 4;
  static constexpr uint32_t REPAIR_BIT = 1 << 5;
  static constexpr int RESUMES_SHIFT = 8;
  // Restarts of the ESP32 during an update, each pull of the plug included.
  static constexpr uint8_t RESUMES = 5;
  // Tries of an update that cannot load its files.
  static constexpr uint8_t TRIES = 5;
  // Automatic installations on a board without a firmware.
  static constexpr uint8_t REPAIRS = 3;
  // Connections for a file that fail one after the other.
  static constexpr uint8_t FAILURES = 5;

  // Until the first look at the release, so that the network is there.
  static constexpr uint32_t FIRST_MS = 30000;
  static constexpr uint32_t LOOK_MS = 6 * 3600 * 1000;
  // After a look that has failed, and between two downloads for a board without a firmware.
  static constexpr uint32_t AGAIN_MS = 600 * 1000;
  // Until the next try of an update.
  static constexpr uint32_t RETRY_MS = 60000;
  // Until the next connection for the same file.
  static constexpr uint32_t RECONNECT_MS = 5000;
  // Without a byte of the server.
  static constexpr uint32_t STALL_MS = 15000;
  // Until the version of a part without an answer is unknown.
  static constexpr uint32_t SILENT_MS = 60000;
  // Until a part is ready for its installation.
  static constexpr uint32_t READY_MS = 90000;
  // Until a new firmware tells its version.
  static constexpr uint32_t PROOF_MS = 45000;
  static constexpr size_t CHUNK = 1024;

  // Share of each part in the progress, about its seconds. The first one is the download.
  static constexpr std::array<float, PARTS> WEIGHTS{10, 15, 50, 900};

  static const char *name_(Part part) {
    return part == Part::POWER ? "power board" : part == Part::DISPLAY ? "display" : "pictures";
  }
  static std::string text_(uint32_t version) {
    return version == 0 ? "none" : DisplayInstaller::version_text(version);
  }
  const Known &of_(Part part) const { return this->known_[static_cast<size_t>(part)]; }
  Known &of_(Part part) { return this->known_[static_cast<size_t>(part)]; }

  bool is_older_(Part part) const {
    const Known &known = this->of_(part);
    if (known.version.has_value())
      return *known.version < this->release_.version && (part != Part::PICTURES || !this->is_display_newer_());
    // Without an answer of the power board nothing is known of the display.
    return known.is_lost && (part == Part::POWER || (part == Part::DISPLAY && !this->of_(Part::POWER).is_lost));
  }

  // The display takes only pictures of its own version.
  bool is_display_newer_() const {
    const Known &display = this->of_(Part::DISPLAY);
    return display.version.has_value() && *display.version > this->release_.version;
  }

  Need need_(Part part) const {
    if ((this->order_.parts & ~this->proven_ & bit_of(part)) == 0)
      return Need::NO;
    if (this->order_.is_repair)
      return Need::YES;
    const Known &known = this->of_(part);
    if (!known.version.has_value())
      return known.is_lost ? Need::YES : Need::UNKNOWN;
    if (*known.version == this->release_.version)
      return Need::NO;
    return this->order_.is_forced || this->is_older_(part) ? Need::YES : Need::NO;
  }

  void follow_(uint32_t now) {
    const bool is_busy = this->machine_.is_busy(Part::POWER) || this->machine_.is_busy(Part::DISPLAY);
    for (const Part part : {Part::POWER, Part::DISPLAY, Part::PICTURES}) {
      Known &known = this->of_(part);
      const std::optional<uint32_t> version = this->machine_.version_of(part);
      if (version.has_value()) {
        known = {version, now, false};
      } else if (is_busy) {
        known.heard = now;
      } else if (!known.is_lost && now - known.heard >= SILENT_MS) {
        known.version.reset();
        known.is_lost = true;
      }
    }
  }

  void take_order_(uint32_t now, const Order &order) {
    this->order_ = order;
    this->is_waiting_ = false;
    this->pause_ = 0;
    this->resumes_ = RESUMES;
    this->tries_ = TRIES;
    this->is_pressed_ = !order.is_automatic;
    this->is_switched_on_told_ = false;
    this->ready_ms_ = now;
    if (this->phase_ > Phase::LOOKING)
      return;
    this->is_fresh_ = this->phase_ == Phase::LOOKING;
    this->proven_ = 0;
    this->planned_ = 0;
    this->progress_ = 0.0f;
  }
  // The update goes on in `pause` ms.
  void wait_(uint32_t now, uint32_t pause) {
    this->store_.release();
    this->phase_ = Phase::REST;
    this->is_waiting_ = true;
    this->paused_ = now;
    this->pause_ = pause;
  }
  void end_order_() {
    this->store_.release();
    this->phase_ = Phase::REST;
    this->order_ = {};
    this->is_waiting_ = false;
  }
  void stop_(const std::string &reason) {
    this->end_order_();
    this->machine_.tell("Update failed: " + reason);
  }
  // A fault that can go away by itself. The release may have another version then.
  void retry_(const std::string &reason, uint32_t now) {
    this->server_.close();
    // A board without a firmware gets one sooner or later. The flash does not wear out meanwhile.
    const bool is_slow = this->order_.is_automatic && this->phase_ == Phase::LOADING;
    if (!this->order_.is_automatic) {
      if (this->tries_ <= 1) {
        this->stop_(reason);
        return;
      }
      this->tries_--;
    }
    this->is_fresh_ = false;
    this->wait_(now, is_slow ? AGAIN_MS : RETRY_MS);
    this->machine_.tell("Update waits: " + reason + ", next try in " + (is_slow ? "10 minutes" : "1 minute"));
  }

  void rest_(uint32_t now) {
    if (this->resume_(now) || this->repair_(now))
      return;
    if (this->order_.parts != 0 && now - this->paused_ >= this->pause_) {
      this->pause_ = 0;
      this->next_(now);
    }
    if (this->phase_ == Phase::REST && now - this->looked_ >= this->look_wait_ && this->machine_.may_connect())
      this->look_(now);
  }

  // Goes on with an installation from before the restart. Returns whether it has started.
  bool resume_(uint32_t now) {
    for (const Part part : {Part::POWER, Part::DISPLAY}) {
      if (!this->machine_.is_due(part))
        continue;
      const StoredFile *file = this->find_(part);
      if (file != nullptr && this->start_(part, *file, true, now))
        return true;
      if ((this->order_.parts & bit_of(part)) == 0)
        this->take_order_(now, {static_cast<uint8_t>(this->order_.parts | bit_of(part)), false, false, false});
      // The file has to be loaded first, although the installation is stored.
      this->is_pressed_ |= file == nullptr;
    }
    return false;
  }

  // Returns the stored file of a board, nullptr without one. One that is missing is looked for only once.
  const StoredFile *find_(Part part) {
    if ((this->missing_ & bit_of(part)) != 0 || !this->store_.claim())
      return nullptr;
    const StoredFile &file = this->store_.find(part);
    if (file.data != nullptr)
      return &file;
    this->missing_ |= bit_of(part);
    return nullptr;
  }

  // Gives a board without a firmware the stored one, which needs no network, or orders one. Returns whether it has
  // started.
  bool repair_(uint32_t now) {
    for (const Part part : {Part::POWER, Part::DISPLAY}) {
      if (this->of_(part).version != 0u || this->repairs_[static_cast<size_t>(part)] >= REPAIRS ||
          this->machine_.readiness_of(part) != Readiness::READY)
        continue;
      const StoredFile *file = this->find_(part);
      if (this->order_.parts == 0) {
        // An order that has ended without an installation is not repeated at once.
        if (file == nullptr && now - this->repaired_ < AGAIN_MS) {
          this->store_.release();
          continue;
        }
        this->repaired_ = now;
        this->take_order_(now, {bit_of(part), false, false, true});
        this->machine_.tell(std::string("The ") + name_(part) + " has no firmware and gets one");
      }
      if (file != nullptr)
        return this->start_(part, *file, false, now);
    }
    return false;
  }

  // Next step of the order.
  void next_(uint32_t now) {
    if (!this->is_fresh_) {
      if (this->machine_.may_connect())
        this->look_(now);
      return;
    }
    if (!this->release_.is_known) {
      this->end_order_();
      this->machine_.tell("Update refused: " + this->notice_);
      return;
    }
    if (this->planned_ == 0) {
      for (const Part part : {Part::POWER, Part::DISPLAY, Part::PICTURES})
        this->planned_ |= this->need_(part) != Need::NO ? bit_of(part) : 0;
    }
    if (this->has_to_wait_()) {
      this->is_waiting_ = true;
      this->store_.release();
      return;
    }
    // Everything has to be there before the first board is erased.
    for (const Part part : {Part::POWER, Part::DISPLAY}) {
      if (this->need_(part) == Need::NO)
        continue;
      if (!this->store_.claim()) {
        this->is_waiting_ = true;
        return;
      }
      if (this->store_.find(part).sha256 == this->release_.file(part).sha256)
        continue;
      if (this->machine_.may_connect())
        this->start_load_(part, now);
      return;
    }
    for (const Part part : {Part::POWER, Part::DISPLAY, Part::PICTURES}) {
      const Need need = this->need_(part);
      if (need == Need::NO)
        continue;
      if (need == Need::YES)
        this->next_install_(part, now);
      return;
    }
    const bool has_pictures = (this->proven_ & bit_of(Part::PICTURES)) != 0;
    const bool is_empty = this->proven_ == 0;
    this->end_order_();
    // The pictures have a text of their own.
    if (!has_pictures)
      this->machine_.tell(is_empty ? "The machine has the newest firmware already" : "Update done");
  }

  // Whether the next board waits for the user. The flash stays free meanwhile, so that an OTA update can start.
  bool has_to_wait_() const {
    const bool is_power = this->need_(Part::POWER) != Need::NO;
    if (!is_power && this->need_(Part::DISPLAY) == Need::NO)
      return false;
    // The display goes on after the next power-up, see Machine::is_due().
    if (!is_power && !this->is_pressed_ && this->machine_.is_stored(Part::DISPLAY))
      return true;
    return this->is_switched_on_told_ &&
           this->machine_.readiness_of(is_power ? Part::POWER : Part::DISPLAY) == Readiness::SWITCHED_ON;
  }

  void next_install_(Part part, uint32_t now) {
    switch (this->machine_.readiness_of(part)) {
      case Readiness::NOT_YET:
        if (now - this->ready_ms_ >= READY_MS)
          this->stop_(part == Part::POWER ? "the machine does not answer" : "the display does not answer");
        return;
      case Readiness::SWITCHED_ON:
        this->wait_(now, 0);
        this->ready_ms_ = now;
        this->is_switched_on_told_ = true;
        this->machine_.store(part);
        return;
      case Readiness::READY:
        break;
    }
    if (part != Part::PICTURES) {
      if (!this->start_(part, this->store_.find(part), false, now))
        this->stop_(std::string("the ") + name_(part) + " cannot be installed now");
      return;
    }
    if (this->of_(Part::DISPLAY).version != this->release_.version) {
      this->stop_("the pictures are for " + text_(this->release_.version) + ", and the display has another version");
      return;
    }
    // The pictures go to the display at once.
    this->store_.release();
    this->server_.select(this->release_.file(part).url);
    if (!this->machine_.install_pictures(&this->server_)) {
      this->end_order_();
      return;
    }
    this->enter_install_(part, this->release_.version, false);
  }

  bool start_(Part part, const StoredFile &file, bool is_resumed, uint32_t now) {
    const bool is_empty = this->of_(part).version == 0u;
    if (!this->machine_.install(part, file, is_resumed))
      return false;
    if (is_empty)
      this->repairs_[static_cast<size_t>(part)]++;
    // An installation from before the restart is part of an order, also if that was not stored.
    if (this->order_.parts == 0) {
      this->take_order_(now, {bit_of(part), false, false, false});
      this->is_fresh_ = false;
    }
    this->enter_install_(part, file.version, is_resumed);
    return true;
  }
  void enter_install_(Part part, uint32_t version, bool is_resumed) {
    this->phase_ = Phase::INSTALLING;
    this->part_ = part;
    this->version_ = version;
    this->is_resumed_ = is_resumed;
    this->is_waiting_ = false;
    this->is_pressed_ = false;
    this->is_switched_on_told_ = false;
    this->count_(0.0f);
  }

  void watch_(uint32_t now) {
    if (this->machine_.is_busy(this->part_)) {
      this->count_(this->machine_.progress_of(this->part_) / 100.0f);
      return;
    }
    switch (this->machine_.ending_of(this->part_)) {
      case Stage::DONE: {
        Known &known = this->of_(this->part_);
        known = {std::nullopt, now, false};
        // The display is asked only by a power board that runs.
        Known &display = this->of_(Part::DISPLAY);
        display.heard = now;
        display.is_lost = false;
        this->phase_ = Phase::PROVING;
        this->phase_ms_ = now;
        return;
      }
      case Stage::FAILED:
        this->ready_ms_ = now;
        if (this->part_ == Part::PICTURES) {
          this->retry_("the pictures are not complete", now);
        } else if (this->part_ == Part::DISPLAY) {
          this->end_order_();
        } else if (this->is_resumed_) {
          // The ESP32 alone has restarted, so the loader was not there.
          this->wait_(now, 0);
        } else {
          this->stop_(this->machine_.power_error());
        }
        return;
      default:
        this->ready_ms_ = now;
        this->wait_(now, this->part_ == Part::POWER ? RETRY_MS : 0);
        return;
    }
  }

  void prove_(uint32_t now) {
    const std::optional<uint32_t> version = this->machine_.version_of(this->part_);
    if (version == this->version_) {
      this->count_(1.0f);
      this->proven_ |= this->version_ == this->release_.version || this->order_.is_automatic ? bit_of(this->part_) : 0;
      this->phase_ = Phase::REST;
      this->ready_ms_ = now;
      if (this->order_.is_automatic) {
        this->end_order_();
        // The other board can need one, too.
        this->repaired_ = now - AGAIN_MS;
        this->machine_.tell(std::string("The ") + name_(this->part_) + " has its firmware again");
      }
    } else if (now - this->phase_ms_ >= PROOF_MS) {
      this->stop_(std::string("the ") + name_(this->part_) +
                  (version.has_value() ? " starts another version" : " does not answer after its update"));
    }
  }

  void look_(uint32_t now) {
    this->phase_ = Phase::LOOKING;
    this->text_read_.clear();
    this->looked_ = now;
    this->got_ = now;
    this->server_.select(this->url_);
    this->server_.open(0, 0);
  }
  void read_release_(uint32_t now) {
    uint8_t bytes[CHUNK];
    const int count = this->server_.read(bytes, sizeof(bytes));
    if (count > 0) {
      this->text_read_.append(reinterpret_cast<const char *>(bytes), count);
      this->got_ = now;
    }
    const bool is_whole = count >= 0 && this->server_.is_whole();
    const bool is_lost = count < 0 || now - this->got_ >= STALL_MS || this->text_read_.size() > Release::TEXT_MAX;
    if (!is_whole && !is_lost)
      return;
    this->server_.close();
    this->phase_ = Phase::REST;
    this->looked_ = now;
    Release release;
    const bool is_valid = !is_lost && Release::parse(this->text_read_, this->url_, release);
    this->text_read_ = {};
    if (!is_valid) {
      this->look_wait_ = AGAIN_MS;
      if (this->order_.parts != 0)
        this->retry_(is_lost ? "the server does not answer" : "the server has no valid firmware.json", now);
      return;
    }
    this->look_wait_ = LOOK_MS;
    this->is_fresh_ = true;
    if (release.version != this->release_.version)
      this->planned_ = 0;
    this->release_ = std::move(release);
    this->notice_ = this->release_.is_known
                        ? ""
                        : "release " + text_(this->release_.version) +
                              " uses another protocol than this ESP32. Update the ESP32 with ESPHome first";
  }

  void start_load_(Part part, uint32_t now) {
    const ReleaseFile &file = this->release_.file(part);
    if (!this->store_.begin(part, this->release_.version, file.size, file.sha256)) {
      this->stop_("the flash of the ESP32 does not work");
      return;
    }
    this->phase_ = Phase::LOADING;
    this->is_waiting_ = false;
    this->part_ = part;
    this->loaded_ = 0;
    this->failures_ = 0;
    this->is_broken_ = false;
    this->server_.select(file.url);
    this->server_.open(0, file.size);
    this->got_ = now;
  }
  void load_(uint32_t now) {
    const ReleaseFile &file = this->release_.file(this->part_);
    if (this->is_broken_) {
      if (now - this->got_ < RECONNECT_MS || !this->machine_.may_connect())
        return;
      this->is_broken_ = false;
      this->got_ = now;
      this->server_.open(this->loaded_, file.size - this->loaded_);
    }
    uint8_t bytes[CHUNK];
    const int count = this->server_.read(bytes, std::min(sizeof(bytes), file.size - this->loaded_));
    if (count > 0) {
      this->got_ = now;
      this->failures_ = 0;
      this->loaded_ += count;
      if (!this->store_.add(bytes, count)) {
        this->server_.close();
        this->stop_("the flash of the ESP32 does not work");
        return;
      }
    } else if (count < 0 || now - this->got_ >= STALL_MS) {
      this->server_.close();
      this->failures_++;
      if (this->failures_ >= FAILURES) {
        this->retry_(std::string("the firmware of the ") + name_(this->part_) + " cannot be loaded", now);
        return;
      }
      this->is_broken_ = true;
      this->got_ = now;
      return;
    }
    this->count_load_();
    if (this->loaded_ < file.size)
      return;
    this->server_.close();
    if (!this->store_.finish()) {
      this->retry_(std::string("the firmware of the ") + name_(this->part_) + " is damaged", now);
      return;
    }
    this->missing_ &= ~bit_of(this->part_);
    this->phase_ = Phase::REST;
    this->ready_ms_ = now;
  }

  // Counts the progress: `share` of the running part is done.
  void count_(float share) {
    float all = WEIGHTS[0];
    float done = WEIGHTS[0];
    for (const Part part : {Part::POWER, Part::DISPLAY, Part::PICTURES}) {
      const float weight = WEIGHTS[static_cast<size_t>(part)];
      if ((this->planned_ & bit_of(part)) == 0 && part != this->part_)
        continue;
      all += weight;
      if (part == this->part_) {
        done += weight * share;
      } else if ((this->proven_ & bit_of(part)) != 0) {
        done += weight;
      }
    }
    this->progress_ = std::max(this->progress_, std::min(99.0f, 100.0f * done / all));
  }
  void count_load_() {
    size_t all = 0;
    size_t done = this->loaded_;
    float weights = WEIGHTS[0];
    for (const Part part : {Part::POWER, Part::DISPLAY, Part::PICTURES}) {
      if ((this->planned_ & bit_of(part)) == 0)
        continue;
      weights += WEIGHTS[static_cast<size_t>(part)];
      if (part == Part::PICTURES)
        continue;
      all += this->release_.file(part).size;
      if (part < this->part_)
        done += this->release_.file(part).size;
    }
    if (all > 0)
      this->progress_ = std::max(this->progress_, 100.0f * WEIGHTS[0] / weights * done / all);
  }

  Machine &machine_;
  Server &server_;
  FirmwareStore store_;
  std::string url_;
  Release release_;
  std::string notice_;
  std::string text_read_;
  std::array<Known, PARTS> known_;
  std::array<uint8_t, PARTS> repairs_{};
  Order order_{};
  size_t loaded_{0};
  uint32_t version_{0};  // that the running installation has to bring
  uint32_t looked_{0};
  uint32_t look_wait_{0};
  uint32_t got_{0};  // last byte of the server
  uint32_t paused_{0};
  uint32_t pause_{0};
  uint32_t repaired_{0};  // last order for a board without a firmware
  uint32_t phase_ms_{0};
  uint32_t ready_ms_{0};  // since when a part has to become ready
  float progress_{0.0f};
  Phase phase_{Phase::REST};
  Part part_{Part::POWER};
  uint8_t planned_{0};  // parts that the order has to install, as bits
  uint8_t proven_{0};   // parts that the order has installed
  uint8_t missing_{0};  // boards without a stored file, as bits
  uint8_t resumes_{0};
  uint8_t tries_{0};
  uint8_t failures_{0};
  bool is_fresh_{false};  // the release was read for this order
  bool is_waiting_{false};
  bool is_pressed_{false};
  bool is_resumed_{false};
  bool is_broken_{false};            // the connection for a file was lost
  bool is_switched_on_told_{false};  // the user knows that the machine has to be turned off
};

}  // namespace esphome::ecam452
