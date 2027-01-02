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

#include "release.h"

#include "firmware_store.h"

#include <ArduinoJson.h>

#include <cstring>

namespace esphome::ecam452 {

static constexpr uint32_t FORMAT = 1;
static constexpr size_t URL_MAX = 512;
// Release page that Home Assistant takes.
static constexpr size_t PAGE_MAX = 255;

static bool is_absolute(const std::string &url) {
  return url.rfind("http://", 0) == 0 || url.rfind("https://", 0) == 0;
}

std::string resolve_url(const std::string &base, const std::string &address) {
  if (is_absolute(address))
    return address;
  const std::string path = base.substr(0, base.find_first_of("?#"));
  const size_t host = path.find("://");
  const size_t root = path.find('/', host == std::string::npos ? 0 : host + 3);
  if (root == std::string::npos)
    return path + (address[0] == '/' ? "" : "/") + address;
  if (address[0] == '/')
    return path.substr(0, root) + address;
  return path.substr(0, path.rfind('/') + 1) + address;
}

static int digit_of(char c) {
  if (c >= '0' && c <= '9')
    return c - '0';
  if (c >= 'a' && c <= 'f')
    return c - 'a' + 10;
  return c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

static bool parse_sha256(const char *text, std::array<uint8_t, 32> &out) {
  if (strlen(text) != 2 * out.size())
    return false;
  for (size_t i = 0; i < out.size(); i++) {
    const int high = digit_of(text[2 * i]);
    const int low = digit_of(text[2 * i + 1]);
    if (high < 0 || low < 0)
      return false;
    out[i] = static_cast<uint8_t>(high << 4 | low);
  }
  return true;
}

static bool parse_file(JsonVariantConst json, const std::string &url, size_t least, size_t most, ReleaseFile &out) {
  const char *address = json["url"] | "";
  out.size = json["size"] | 0u;
  if (*address == '\0' || out.size < least || out.size > most || !parse_sha256(json["sha256"] | "", out.sha256))
    return false;
  out.url = resolve_url(url, address);
  return out.url.size() <= URL_MAX;
}

bool Release::parse(const std::string &text, const std::string &url, Release &out) {
  out = {};
  JsonDocument json;
  if (deserializeJson(json, text.data(), text.size()) != DeserializationError::Ok || !json["format"].is<uint32_t>())
    return false;
  const char *page = json["release"] | "";
  if (is_absolute(page) && strlen(page) <= PAGE_MAX)
    out.page = page;
  out.version = parse_version(json["version"] | "");
  // Another format may have another layout.
  if (json["format"].as<uint32_t>() != FORMAT)
    return true;
  if (out.version == 0 || !json["protocol"].is<uint32_t>())
    return false;
  if (json["protocol"].as<uint32_t>() != PROTOCOL_VERSION)
    return true;
  const JsonVariantConst files = json["files"];
  const auto file_of = [&out](Part part) -> ReleaseFile & { return out.files[static_cast<size_t>(part)]; };
  out.is_known = parse_file(files["power"], url, 1, FirmwareStore::size_of(Part::POWER), file_of(Part::POWER)) &&
                 parse_file(files["display"], url, 1, FirmwareStore::size_of(Part::DISPLAY), file_of(Part::DISPLAY)) &&
                 parse_file(files["pictures"], url, PictureHead::LENGTH, PictureHead::FILE_MAX,
                            file_of(Part::PICTURES));
  return out.is_known;
}

}  // namespace esphome::ecam452
