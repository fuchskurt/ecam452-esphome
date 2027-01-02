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

#include "esphome/core/defines.h"
#ifdef USE_ECAM452_UPDATE

#include <atomic>
#include <cstdint>
#include <string>

#ifdef USE_ESP32
#include "esphome/core/helpers.h"

#include <lwip/dns.h>
#endif

namespace esphome::ecam452 {

// Resolves the host of a URL in the background. The HTTP client then finds the address in the cache of lwIP. Its own
// lookup blocks the main loop for up to 7 s per DNS server, which can trigger the watchdog.
class NameLookup {
 public:
  enum class State : uint8_t { IDLE, PENDING, FOUND, FAILED };

  // Selects the host for poll(). A pending lookup of the same host is continued.
  void begin(const std::string &url) {
    std::string host = host_of(url);
    if (this->state_ != State::PENDING || host != this->host_)
      this->is_started_ = false;
    this->host_ = std::move(host);
  }

  State poll() {
    if (this->state_ == State::PENDING)
      return State::PENDING;
    if (!this->is_started_) {
      this->is_started_ = true;
      this->start_();
    }
    return this->state_;
  }

  // Empty for an IPv6 address, which needs no lookup.
  static std::string host_of(const std::string &url) {
    const size_t scheme = url.find("://");
    const size_t start = scheme == std::string::npos ? 0 : scheme + 3;
    std::string host = url.substr(start, url.find_first_of("/?#", start) - start);
    host.erase(0, host.rfind('@') + 1);
    return host[0] == '[' ? "" : host.substr(0, host.find(':'));
  }

 protected:
#ifdef USE_ESP32
  void start_() {
    if (this->host_.empty()) {
      this->state_ = State::FOUND;
      return;
    }
    this->state_ = State::PENDING;
    ip_addr_t address;
    err_t error;
    {
      LwIPLock lock;
      error = dns_gethostbyname(this->host_.c_str(), &address, NameLookup::on_found, this);
    }
    if (error != ERR_INPROGRESS)
      this->state_ = error == ERR_OK ? State::FOUND : State::FAILED;
  }
  // Called by the lwIP task.
  static void on_found(const char *, const ip_addr_t *address, void *lookup) {
    static_cast<NameLookup *>(lookup)->state_ = address != nullptr ? State::FOUND : State::FAILED;
  }
#else
  void start_() { this->state_ = State::FOUND; }
#endif

  std::string host_;
  std::atomic<State> state_{State::IDLE};
  bool is_started_{false};
};

}  // namespace esphome::ecam452

#endif
