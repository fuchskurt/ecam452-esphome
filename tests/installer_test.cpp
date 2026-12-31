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

// Test of installer.h on a PC against a model of the loader, see docs/update.md of the firmware.
//
//   g++ -std=c++17 -Wall -Wextra -O0 -Icomponents/ecam452 tests/installer_test.cpp -o installer_test
//   ./installer_test components/ecam452/firmware.update

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <vector>

#include "installer.h"

using namespace esphome::ecam452;

static int failures = 0;

#define CHECK(condition) \
  do { \
    if (!(condition)) { \
      std::printf("%s:%d: %s\n", __FILE__, __LINE__, #condition); \
      failures++; \
    } \
  } while (false)

static const size_t PAGE = 2048;
static const size_t PAGES = 62;
static const size_t ROOM = PAGE * PAGES;
static const size_t SEAL = ROOM - 8;
static const size_t SHORTEST = 64;
static const uint8_t DONE_BIT = 1;
static const uint8_t WHOLE_BIT = 2;

static uint32_t word(const uint8_t *bytes) {
  uint32_t value = 0;
  for (size_t i = 0; i < 4; i++)
    value |= static_cast<uint32_t>(bytes[i]) << (8 * i);
  return value;
}

// The loader as docs/update.md describes it, without its times.
class Loader {
 public:
  std::vector<uint8_t> flash = std::vector<uint8_t>(ROOM, 0xFF);
  uint8_t version{1};
  bool has_supply{true};
  bool is_started{false};  // the firmware runs, and nothing answers a request of the loader
  int silent_seals{0};     // seals that are done without an answer
  int deaf_seals{0};       // seals that do not arrive
  int holds{0};
  int pages{0};
  int seals{0};

  bool is_whole() const {
    const size_t length = word(&this->flash[SEAL]);
    return length >= SHORTEST && length <= SEAL && length % 4 == 0 &&
           crc32(this->flash.data(), length) == word(&this->flash[SEAL + 4]);
  }

  // A reset, as after a loss of the supply.
  void reset() {
    this->has_supply = true;
    this->is_started = false;
  }

  std::vector<uint8_t> take(const std::vector<uint8_t> &frame) {
    if (!this->has_supply || this->is_started || frame.size() < 8 || frame[2] != 0x5A || frame[3] != 0xA5 ||
        crc32(frame.data(), frame.size() - 4) != word(&frame[frame.size() - 4]))
      return {};
    const uint8_t kind = frame[0];
    const uint8_t number = frame[1];
    const std::vector<uint8_t> content(frame.begin() + 4, frame.end() - 4);
    bool is_done = false;
    if (kind == 'H' && content.empty()) {
      this->holds++;
      is_done = true;
    } else if (kind == 'P' && number < PAGES && content.size() == PAGE) {
      this->pages++;
      // The seal goes before a page changes.
      std::fill(this->flash.begin() + (PAGES - 1) * PAGE, this->flash.end(), 0xFF);
      std::copy(content.begin(), content.end(), this->flash.begin() + number * PAGE);
      is_done = true;
    } else if (kind == 'S' && number == 0 && content.size() == 8) {
      if (this->deaf_seals > 0) {
        this->deaf_seals--;
        return {};
      }
      this->seals++;
      const bool is_erased =
          std::all_of(this->flash.begin() + SEAL, this->flash.end(), [](uint8_t byte) { return byte == 0xFF; });
      if (is_erased)
        std::copy(content.begin(), content.end(), this->flash.begin() + SEAL);
      is_done = std::equal(content.begin(), content.end(), this->flash.begin() + SEAL) && this->is_whole();
      this->is_started = is_done;
      if (this->silent_seals > 0) {
        this->silent_seals--;
        return {};
      }
    } else {
      return {};
    }
    const uint8_t state = (is_done ? DONE_BIT : 0) | (this->is_whole() ? WHOLE_BIT : 0);
    std::vector<uint8_t> answer{static_cast<uint8_t>(kind | 0x80), number, state, this->version};
    const uint32_t crc = crc32(answer.data(), answer.size());
    for (int shift = 0; shift < 32; shift += 8)
      answer.push_back(static_cast<uint8_t>(crc >> shift));
    return answer;
  }
};

// A file as `cargo make ota` makes it.
static std::vector<uint8_t> file_of(const std::vector<uint8_t> &firmware) {
  std::vector<uint8_t> file{'E', 'C', 'M', 'U', 1, 2, 3, 0};
  const uint32_t words[2] = {static_cast<uint32_t>(firmware.size()), crc32(firmware.data(), firmware.size())};
  for (uint32_t value : words)
    for (int shift = 0; shift < 32; shift += 8)
      file.push_back(static_cast<uint8_t>(value >> shift));
  file.insert(file.end(), firmware.begin(), firmware.end());
  return file;
}

static std::vector<uint8_t> small_file() {
  std::vector<uint8_t> firmware(2 * PAGE + 1000);
  for (size_t i = 0; i < firmware.size(); i++)
    firmware[i] = static_cast<uint8_t>(i * 7 + i / 256);
  return file_of(firmware);
}

// Runs an installation, with bytes of a firmware before each answer. Returns the time it took in ms.
template<typename Step>
static uint32_t run(Installer &installer, Loader &loader, const std::vector<uint8_t> &file, uint32_t patience,
                    Step step) {
  const uint32_t begin = 0xFFFFF000;  // millis() wraps
  uint32_t now = begin;
  installer.begin(file.data(), file.size(), patience, now);
  for (; installer.is_running() && now - begin < 120000; now++) {
    step(now - begin);
    const std::vector<uint8_t> frame = installer.poll(now);
    if (frame.empty())
      continue;
    for (uint8_t byte : {0x00, 0x03, 0x81, 0x00})
      installer.receive(byte, now);
    for (uint8_t byte : loader.take(frame))
      installer.receive(byte, now);
  }
  return now - begin;
}

static uint32_t run(Installer &installer, Loader &loader, const std::vector<uint8_t> &file, uint32_t patience = 3000) {
  return run(installer, loader, file, patience, [](uint32_t) {});
}

static void test_frames() {
  const std::vector<uint8_t> hold{0x48, 0x00, 0x5A, 0xA5, 0x77, 0x4D, 0x0C, 0x99};
  CHECK(Installer::frame('H', 0, {}) == hold);
  const std::vector<uint8_t> seal = Installer::frame('S', 0, {1, 2, 3, 4, 5, 6, 7, 8});
  CHECK(seal.size() == 16 && seal[0] == 0x53 && seal[2] == 0x5A && seal[3] == 0xA5);
  CHECK(crc32(seal.data(), 12) == word(&seal[12]));

  Installer::Answers answers;
  uint8_t kind = 0;
  uint8_t number = 0;
  uint8_t state = 0;
  int found = 0;
  // Answers to `Hold` of a loader without and with a whole firmware, to a page and to a seal.
  const std::vector<uint8_t> bytes{0xC8, 0x00, 0x01, 0x01, 0x22, 0x18, 0xA1, 0xFC, 0xC8, 0x00, 0x03,
                                   0x01, 0xA0, 0x7A, 0x97, 0xCE, 0xD0, 0x07, 0x01, 0x01, 0xD7, 0x71,
                                   0x43, 0x6C, 0xD3, 0x00, 0x03, 0x01, 0x3E, 0xAA, 0x8F, 0x49};
  const uint8_t kinds[4] = {'H', 'H', 'P', 'S'};
  const uint8_t numbers[4] = {0, 0, 7, 0};
  const uint8_t states[4] = {1, 3, 1, 3};
  for (uint8_t byte : bytes) {
    if (!answers.receive(byte, kind, number, state))
      continue;
    CHECK(found < 4 && kind == kinds[found] && number == numbers[found] && state == states[found]);
    found++;
  }
  CHECK(found == 4);
  CHECK(!answers.is_foreign());
  // The same answer with version 2.
  for (uint8_t byte : {0xC8, 0x00, 0x01, 0x02, 0x98, 0x49, 0xA8, 0x65})
    CHECK(!answers.receive(byte, kind, number, state));
  CHECK(answers.is_foreign() && answers.version() == 2);
}

static void test_install(const std::vector<uint8_t> &file) {
  Loader loader;
  Installer installer;
  run(installer, loader, file);
  const size_t length = file.size() - FILE_HEAD;
  CHECK(installer.state() == Installer::State::DONE);
  CHECK(installer.progress() == 100.0f);
  CHECK(loader.is_started && loader.is_whole());
  CHECK(std::equal(file.begin() + FILE_HEAD, file.end(), loader.flash.begin()));
  CHECK(std::equal(file.begin() + FILE_SEAL, file.begin() + FILE_HEAD, loader.flash.begin() + SEAL));
  CHECK(loader.holds == 1 && loader.seals == 1);
  CHECK(loader.pages == static_cast<int>((length + PAGE - 1) / PAGE));

  // Over a whole firmware.
  loader.reset();
  Installer again;
  run(again, loader, file);
  CHECK(again.state() == Installer::State::DONE && loader.is_whole());
}

static void test_absent() {
  Loader loader;
  loader.has_supply = false;
  Installer installer;
  const std::vector<uint8_t> file = small_file();
  const uint32_t time = run(installer, loader, file);
  CHECK(installer.state() == Installer::State::ABSENT);
  CHECK(time >= 3000 && time < 3100);

  // It comes back while the installer knocks.
  Installer late;
  run(late, loader, file, 30000, [&](uint32_t passed) {
    if (passed == 20000)
      loader.reset();
  });
  CHECK(late.state() == Installer::State::DONE && loader.is_whole());
}

static void test_page_refused() {
  Loader loader;
  Installer installer;
  const std::vector<uint8_t> file = small_file();
  run(installer, loader, file, 3000, [&](uint32_t) {
    if (installer.progress() > 0.0f)
      loader.has_supply = false;
  });
  CHECK(installer.state() == Installer::State::FAILED);
  CHECK(!loader.is_whole());
}

static void test_seal_without_answer() {
  const std::vector<uint8_t> file = small_file();
  {
    // The answer is lost, and the firmware runs: only the firmware can tell.
    Loader loader;
    loader.silent_seals = 1;
    Installer installer;
    run(installer, loader, file);
    CHECK(installer.state() == Installer::State::UNSURE);
    CHECK(loader.is_whole());
  }
  {
    // The supply is lost before the seal.
    Loader loader;
    Installer installer;
    run(installer, loader, file, 3000, [&](uint32_t) {
      if (installer.state() == Installer::State::SEALING)
        loader.has_supply = false;
    });
    CHECK(installer.state() == Installer::State::UNSURE);
    CHECK(!loader.is_whole());
  }
  {
    // The answer is lost, and the machine restarts: its loader tells that the firmware is whole.
    Loader loader;
    loader.silent_seals = 1;
    Installer installer;
    run(installer, loader, file, 3000, [&](uint32_t) {
      if (installer.state() == Installer::State::CHECKING)
        loader.reset();
    });
    CHECK(installer.state() == Installer::State::DONE);
    CHECK(loader.holds == 2 && loader.seals == 1);
  }
  {
    // The seals are lost: the loader tells that the firmware is not whole, and takes the seal then.
    Loader loader;
    loader.deaf_seals = 8;
    Installer installer;
    run(installer, loader, file);
    CHECK(installer.state() == Installer::State::DONE);
    CHECK(loader.is_whole() && loader.seals == 1);
  }
  {
    // No seal ever arrives.
    Loader loader;
    loader.deaf_seals = 1000;
    Installer installer;
    run(installer, loader, file);
    CHECK(installer.state() == Installer::State::FAILED);
    CHECK(!loader.is_whole());
  }
}

static void test_seal_refused() {
  std::vector<uint8_t> file = small_file();
  file[FILE_SEAL + 4] ^= 1;
  Loader loader;
  Installer installer;
  run(installer, loader, file);
  CHECK(installer.state() == Installer::State::FAILED);
  CHECK(!loader.is_started && !loader.is_whole());
}

static void test_foreign() {
  Loader loader;
  loader.version = 2;
  Installer installer;
  const std::vector<uint8_t> file = small_file();
  const uint32_t time = run(installer, loader, file);
  CHECK(installer.state() == Installer::State::FOREIGN);
  CHECK(installer.loader_version() == 2);
  CHECK(time < 100 && loader.pages == 0);

  // The next installation forgets it.
  loader.version = 1;
  run(installer, loader, file);
  CHECK(installer.state() == Installer::State::DONE);
}

int main(int argc, char **argv) {
  test_frames();
  test_install(small_file());
  test_install(file_of(std::vector<uint8_t>(SEAL, 0x5A)));
  for (int i = 1; i < argc; i++) {
    std::ifstream input(argv[i], std::ios::binary);
    const std::vector<uint8_t> file((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
    CHECK(file.size() > FILE_HEAD + SHORTEST && file.size() <= FILE_HEAD + SEAL);
    if (file.size() > FILE_HEAD + SHORTEST)
      test_install(file);
  }
  test_absent();
  test_page_refused();
  test_seal_without_answer();
  test_seal_refused();
  test_foreign();
  if (failures != 0) {
    std::printf("%d checks failed\n", failures);
    return EXIT_FAILURE;
  }
  std::printf("ok\n");
  return EXIT_SUCCESS;
}
