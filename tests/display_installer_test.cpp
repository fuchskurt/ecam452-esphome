// Test of display_installer.h on a PC against a model of the display board and of the power board, see
// docs/display-update.md of the firmware.
//
//   g++ -std=c++17 -Wall -Wextra -O1 -Icomponents/ecam452 tests/display_installer_test.cpp -o display_installer_test
//   ./display_installer_test

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <functional>
#include <vector>

#include "display_installer.h"
#include "packet.h"

using namespace esphome::ecam452;
using State = DisplayInstaller::State;
using Bytes = std::vector<uint8_t>;

static int failures = 0;
static const char *scenario = "";

#define CHECK(condition) \
  do { \
    if (!(condition)) { \
      std::printf("%s:%d: %s: %s\n", __FILE__, __LINE__, scenario, #condition); \
      failures++; \
    } \
  } while (false)

static const size_t SECTOR = 4096;
static const size_t ROOM = 0xC0000;

static uint32_t word(const Bytes &bytes, size_t place) {
  uint32_t value = 0;
  for (size_t i = 0; i < 4; i++)
    value |= static_cast<uint32_t>(bytes.at(place + i)) << (8 * i);
  return value;
}

struct Place {
  Bytes flash = Bytes(ROOM, 0xFF);
  bool has_seal{false};
  uint32_t number{0};
  uint32_t length{0};
  uint32_t crc{0};
  uint32_t version{0};
  int starts{3};
  bool is_confirmed{false};

  uint8_t state() const {
    if (!this->has_seal || packet_crc(this->flash, this->length) != this->crc)
      return 0;
    return this->is_confirmed ? 2 : this->starts > 0 ? 1 : 3;
  }
  bool can_start() const { return this->state() == 1 || this->state() == 2; }
};

// Display board with its loader, as docs/display-update.md describes it.
class Display {
 public:
  enum class Mode { OFF, LOADER, BOOTING, FIRMWARE };

  Place places[2];
  Mode mode{Mode::OFF};
  uint32_t since{0};
  uint32_t last_request{0};
  bool is_held{false};
  int running{-1};
  int erase_ms{2};        // for each sector
  uint32_t look_ms{150};  // until the loader has read its places
  uint32_t check_ms{200};  // for the check of a firmware
  int refused_restarts{0};
  int missed_windows{0};  // starts in which the loader hears nothing
  uint8_t messages{1};
  int broken_writes{0};   // the flash fails
  uint32_t dead_version{0};    // this firmware crashes
  uint32_t crash_ms{0};        // so long after its start
  uint32_t confirm_ms{10000};
  int restarts{0}, begins{0}, writes{0}, finishes{0};
  bool was_restarted_by_request{false};

  void install_old(int place, uint32_t version, bool is_confirmed = true) {
    Place &p = this->places[place];
    p.length = 2048;
    std::fill(p.flash.begin(), p.flash.begin() + p.length, 0x42);
    p.crc = packet_crc(p.flash, p.length);
    p.version = version;
    p.number = ++this->numbers_;
    p.has_seal = true;
    p.is_confirmed = is_confirmed;
  }
  void reset(uint32_t now) {
    this->restarts++;
    this->mode = Mode::LOADER;
    this->since = now;
    this->is_held = false;
    this->target_ = -1;
    this->running = -1;
    this->is_deaf_ = this->missed_windows > 0;
    if (this->is_deaf_)
      this->missed_windows--;
  }
  int next() const {
    int best = -1;
    for (int i = 0; i < 2; i++) {
      if (this->places[i].can_start() && (best < 0 || this->places[i].number > this->places[best].number))
        best = i;
    }
    return best;
  }
  void step(uint32_t now) {
    if (this->mode == Mode::LOADER) {
      if (this->target_ >= 0 && this->left_ > 0 && now - this->erased_ >= static_cast<uint32_t>(this->erase_ms)) {
        this->erased_ = now;
        this->left_--;
      }
      const bool is_over = this->is_held ? now - this->last_request >= 10000 : now - this->since >= 300;
      if (is_over)
        this->boot_(now);
    } else if (this->mode == Mode::BOOTING && now - this->since >= 500) {
      this->mode = Mode::FIRMWARE;
      this->since = now;
    } else if (this->mode == Mode::FIRMWARE) {
      Place &p = this->places[this->running];
      if (p.version == this->dead_version && now - this->since >= this->crash_ms) {
        this->reset(now);
      } else if (now - this->since >= this->confirm_ms) {
        p.is_confirmed = true;
      }
    }
  }
  bool hears() const {
    return this->mode == Mode::FIRMWARE || (this->mode == Mode::LOADER && !this->is_deaf_);
  }
  Bytes take(const Bytes &request, uint32_t now) {
    CHECK(request.size() >= 2 && request.size() <= CONTENT_MAX && request[0] == 0xF5);
    const uint8_t command = request.at(1);
    const bool is_loader = this->mode == Mode::LOADER;
    if (is_loader) {
      this->is_held = true;
      this->last_request = now;
    }
    uint8_t result = 0;
    uint16_t progress = 0;
    bool restarts = false, starts = false;
    const bool is_looking = is_loader && now - this->since < this->look_ms;
    switch (command) {
      case 1:
        CHECK(request.size() == 2);
        result = is_looking ? 1 : 0;
        break;
      case 2:
        CHECK(request == Bytes({0xF5, 2, 0xB0, 7}));
        if (!is_loader && this->refused_restarts > 0) {
          this->refused_restarts--;
          result = 2;
        } else {
          restarts = !is_loader;
        }
        break;
      case 3: {
        CHECK(request.size() == 13);
        if (!is_loader) {
          result = 2;
          break;
        }
        if (is_looking) {
          result = 1;
          break;
        }
        const Bytes wish(request.begin() + 2, request.end());
        if (this->target_ < 0 || wish != this->wish_) {
          this->begins++;
          this->wish_ = wish;
          this->target_ = this->choose_();
          Place &p = this->places[this->target_];
          p.has_seal = false;
          std::fill(p.flash.begin(), p.flash.end(), 0xFF);
          this->sectors_ = this->left_ = (word(request, 2) + SECTOR - 1) / SECTOR;
          this->erased_ = now;
        }
        if (this->left_ > 0) {
          result = 1;
          progress = 1000 * (this->sectors_ - this->left_) / this->sectors_;
        }
        break;
      }
      case 4: {
        if (!is_loader || this->target_ < 0 || this->left_ > 0) {
          result = 2;
          break;
        }
        const size_t offset = word(request, 2), length = request.size() - 6;
        CHECK(offset % 4 == 0 && length % 4 == 0 && length >= 4 && length <= 160);
        if (this->broken_writes > 0 && offset > 1000) {
          this->broken_writes--;
          result = 3;
          break;
        }
        this->writes++;
        for (size_t i = 0; i < length; i++)
          this->places[this->target_].flash[offset + i] &= request[6 + i];
        break;
      }
      case 5: {
        if (is_loader && this->target_ >= 0 && this->check_since_ == 0) {
          this->check_since_ = now | 1;
          this->finishes++;
        }
        if (is_loader && this->target_ >= 0 && now - this->check_since_ < this->check_ms) {
          result = 1;
          break;
        }
        this->check_since_ = 0;
        Place &p = this->places[std::max(this->target_, 0)];
        if (!is_loader || this->target_ < 0 || Bytes(request.begin() + 2, request.end()) != this->wish_ ||
            packet_crc(p.flash, word(request, 2)) != word(request, 6)) {
          result = 2;
          break;
        }
        if (!p.has_seal) {
          p.length = word(request, 2);
          p.crc = word(request, 6);
          p.version = request[10] << 16 | request[11] << 8 | request[12];
          p.number = ++this->numbers_;
          p.starts = 3;
          p.is_confirmed = false;
          p.has_seal = true;
        }
        break;
      }
      case 6:
        result = !is_loader ? 0 : is_looking ? 1 : this->next() < 0 ? 2 : 0;
        starts = is_loader && result == 0;
        break;
      default:
        CHECK(false);
    }
    const int shown = is_looking ? -1 : is_loader ? this->next() : this->running;
    const uint32_t version = shown < 0 ? 0 : this->places[shown].version;
    const Bytes answer{0xF5,
                       static_cast<uint8_t>(command | 0x80),
                       result,
                       this->messages,
                       static_cast<uint8_t>(is_loader ? 0 : 1),
                       static_cast<uint8_t>(version >> 16),
                       static_cast<uint8_t>(version >> 8),
                       static_cast<uint8_t>(version),
                       is_looking ? uint8_t{0} : this->places[0].state(),
                       is_looking ? uint8_t{0} : this->places[1].state(),
                       static_cast<uint8_t>(progress),
                       static_cast<uint8_t>(progress >> 8)};
    if (restarts) {
      this->was_restarted_by_request = true;
      this->reset(now);
    }
    if (starts)
      this->boot_(now);
    return answer;
  }

 protected:
  void boot_(uint32_t now) {
    const int place = this->next();
    this->target_ = -1;
    if (place < 0) {
      // It stays.
      this->is_held = true;
      this->last_request = now;
      return;
    }
    if (!this->places[place].is_confirmed)
      this->places[place].starts--;
    this->running = place;
    this->mode = Mode::BOOTING;
    this->since = now;
  }
  int choose_() const {
    for (int i = 0; i < 2; i++) {
      if (!this->places[i].can_start())
        return i;
    }
    for (int i = 0; i < 2; i++) {
      if (!this->places[i].is_confirmed)
        return i;
    }
    return this->places[0].number < this->places[1].number ? 0 : 1;
  }

  uint32_t numbers_{0};
  int target_{-1};
  Bytes wish_;
  size_t sectors_{0}, left_{0};
  uint32_t erased_{0};
  uint32_t check_since_{0};
  bool is_deaf_{false};
};

// The whole way: this ESP32, the power board with one request at a time, and the display.
class Bench {
 public:
  Display display;
  DisplayInstaller installer;
  uint32_t now{0xFFFFF000};  // millis() wraps
  uint32_t begun{0xFFFFF000};
  int loop_ms{1};
  bool is_standby{true};
  bool is_connected{true};
  uint32_t random{12345};
  // In percent: requests and answers that are lost, and answers that come twice or late.
  int lost_requests{0}, lost_answers{0}, doubled{0}, late{0}, busy{0};
  int loops{0};
  int restart_requests{0}, requests{0};
  bool was_restart_forbidden{false};
  std::function<void(uint32_t)> step;

  uint32_t passed() const { return this->now - this->begun; }

  bool happens(int percent) {
    this->random = this->random * 1103515245 + 12345;
    return static_cast<int>((this->random >> 16) % 100) < percent;
  }
  void run_loop() {
    if (this->step)
      this->step(this->passed());
    for (int i = 0; i < this->loop_ms; i++) {
      this->now++;
      this->display.step(this->now);
      this->pass_();
    }
    this->loops++;
    // First all answers, then the next request.
    while (!this->answers_.empty() && static_cast<int32_t>(this->now - this->answers_.front().at) >= 0) {
      const Answer answer = this->answers_.front();
      this->answers_.pop_front();
      this->installer.receive(answer.tag, answer.content.data(), answer.content.size(), this->now);
    }
    const Bytes content = this->installer.poll(this->now, {this->is_connected, this->is_standby});
    if (content.empty())
      return;
    this->requests++;
    if (content.at(1) == 2) {
      this->restart_requests++;
      if (!this->is_standby)
        this->was_restart_forbidden = true;
    }
    if (!this->is_connected || this->happens(this->lost_requests))
      return;
    if (this->is_waiting_ || this->happens(this->busy)) {
      this->send_(this->installer.tag(), {2}, 1);
      return;
    }
    this->is_waiting_ = true;
    this->request_ = content;
    this->tag_ = this->installer.tag();
    this->end_ = this->now + 1000;
    this->ready_ = this->now + 4;
  }
  void run(uint32_t time) {
    for (const uint32_t start = this->now; this->now - start < time;)
      this->run_loop();
  }
  State install(const Bytes &file, uint32_t limit = 900000) {
    this->begun = this->now;
    this->installer.begin(file.data(), file.size(), this->now);
    while (this->installer.is_running() && this->passed() < limit)
      this->run_loop();
    CHECK(!this->was_restart_forbidden);
    return this->installer.state();
  }

 protected:
  struct Answer {
    uint32_t at;
    uint8_t tag;
    Bytes content;
  };
  // The power board sends the request again until the answer is there, and gives up after 1 s.
  void pass_() {
    if (!this->is_waiting_)
      return;
    if (static_cast<int32_t>(this->now - this->end_) >= 0) {
      this->is_waiting_ = false;
      this->send_(this->tag_, {3}, 1);
    } else if (static_cast<int32_t>(this->now - this->ready_) >= 0 && this->display.hears()) {
      this->is_waiting_ = false;
      Bytes content = this->display.take(this->request_, this->now);
      content.insert(content.begin(), 0);
      this->send_(this->tag_, content, 1);
    }
  }
  void send_(uint8_t tag, const Bytes &content, uint32_t delay) {
    if (this->happens(this->lost_answers))
      return;
    if (this->happens(this->late))
      delay += 1500;
    this->insert_({this->now + delay, tag, content});
    if (this->happens(this->doubled))
      this->insert_({this->now + delay + 7, tag, content});
  }
  void insert_(const Answer &answer) {
    auto place = std::find_if(this->answers_.begin(), this->answers_.end(), [&](const Answer &other) {
      return static_cast<int32_t>(other.at - answer.at) > 0;
    });
    this->answers_.insert(place, answer);
  }

  std::deque<Answer> answers_;
  bool is_waiting_{false};
  Bytes request_;
  uint8_t tag_{0};
  uint32_t end_{0}, ready_{0};
};

static Bytes file_of(size_t length, uint8_t patch = 3) {
  Bytes firmware(length);
  for (size_t i = 0; i < length; i++)
    firmware[i] = static_cast<uint8_t>(i * 7 + i / 160 + patch);
  Bytes file{'E', 'C', 'D', 'U', 1, 2, patch, 0};
  for (const uint32_t value : {static_cast<uint32_t>(length), packet_crc(firmware, length)}) {
    for (int shift = 0; shift < 32; shift += 8)
      file.push_back(static_cast<uint8_t>(value >> shift));
  }
  file.insert(file.end(), firmware.begin(), firmware.end());
  return file;
}

static const uint32_t OLD = 0x010000;
static const uint32_t NEW = 0x010203;

// A display with a firmware that works.
static void fit(Bench &bench) {
  bench.display.install_old(0, OLD);
  bench.display.reset(bench.now);
  bench.run(2000);
  CHECK(bench.display.mode == Display::Mode::FIRMWARE);
}
static bool runs(const Bench &bench, uint32_t version) {
  const Display &display = bench.display;
  return display.mode == Display::Mode::FIRMWARE && display.places[display.running].version == version;
}

static void test_usual() {
  scenario = "usual";
  Bench bench;
  fit(bench);
  const Bytes file = file_of(50000);
  CHECK(bench.install(file) == State::DONE);
  CHECK(runs(bench, NEW) && bench.display.places[bench.display.running].is_confirmed);
  CHECK(bench.restart_requests == 1);
  CHECK(bench.display.places[0].state() == 2);  // the old one stays
  CHECK(bench.display.writes == 313 && bench.display.begins == 1 && bench.display.finishes == 1);
  bench.installer.end(bench.now);
  bench.run(40000);
  CHECK(bench.installer.version() == "1.2.3" && runs(bench, NEW));

  // Again, over the older place.
  CHECK(bench.install(file_of(0xC0000, 4)) == State::DONE);
  CHECK(runs(bench, 0x010204) && bench.display.places[1].state() == 2);
}

static void test_one_block_per_loop() {
  scenario = "one block per loop";
  Bench bench;
  fit(bench);
  bench.loop_ms = 7;
  int first = 0, last = 0;
  bench.step = [&](uint32_t) {
    if (bench.display.writes == 10 && first == 0)
      first = bench.loops;
    if (bench.display.writes == 310 && last == 0)
      last = bench.loops;
  };
  CHECK(bench.install(file_of(50000)) == State::DONE);
  CHECK(last - first <= 301);
}

static void test_bad_line() {
  scenario = "bad line";
  for (uint32_t seed = 1; seed <= 40; seed++) {
    Bench bench;
    fit(bench);
    bench.random = seed;
    bench.installer.set_tag(static_cast<uint8_t>(seed * 37));
    bench.lost_requests = 3;
    bench.lost_answers = 3;
    bench.doubled = 20;
    bench.late = 3;
    bench.busy = 5;
    CHECK(bench.install(file_of(30000)) == State::DONE);
    CHECK(runs(bench, NEW));
  }
}

static void test_absent() {
  scenario = "absent";
  Bench bench;
  CHECK(bench.install(file_of(5000)) == State::ABSENT);
  CHECK(bench.passed() < 20000);
}

static void test_not_in_standby() {
  scenario = "not in standby";
  {
    Bench bench;
    fit(bench);
    bench.is_standby = false;
    CHECK(bench.install(file_of(5000)) == State::FORBIDDEN);
    CHECK(bench.restart_requests == 0 && runs(bench, OLD));
  }
  {
    // Somebody turns the machine on while the firmware refuses to restart.
    Bench bench;
    fit(bench);
    bench.display.refused_restarts = 1000;
    bench.step = [&](uint32_t passed) { bench.is_standby = passed < 2000; };
    CHECK(bench.install(file_of(5000)) == State::FORBIDDEN);
    CHECK(bench.restart_requests > 0 && runs(bench, OLD));
  }
  {
    // A loader without a firmware needs no restart.
    Bench bench;
    bench.display.reset(bench.now);
    bench.is_standby = false;
    CHECK(bench.install(file_of(5000)) == State::DONE);
  }
}

static void test_restart() {
  scenario = "restart";
  {
    Bench bench;
    fit(bench);
    bench.display.refused_restarts = 5;
    bench.display.missed_windows = 2;
    CHECK(bench.install(file_of(5000)) == State::DONE);
  }
  {
    Bench bench;
    fit(bench);
    bench.display.missed_windows = 100;
    CHECK(bench.install(file_of(5000)) == State::STUCK);
    bench.run(1000);
    CHECK(runs(bench, OLD));
  }
}

static void test_display_restarts() {
  for (const int writes : {0, 1, 50, 311, 313}) {
    scenario = "the display restarts while it writes";
    Bench bench;
    fit(bench);
    bool is_done = false;
    bench.step = [&](uint32_t) {
      if (!is_done && bench.display.begins == 1 && bench.display.writes >= writes) {
        is_done = true;
        bench.display.reset(bench.now);
      }
    };
    CHECK(bench.install(file_of(50000)) == State::DONE);
    CHECK(is_done && runs(bench, NEW));
  }
  {
    // So long without power that the request goes nowhere.
    scenario = "the display is gone for 12 s";
    Bench bench;
    fit(bench);
    uint32_t gone = 0;
    bench.step = [&](uint32_t passed) {
      if (gone == 0 && bench.display.writes > 50) {
        gone = passed;
        bench.display.mode = Display::Mode::OFF;
      } else if (gone != 0 && bench.display.mode == Display::Mode::OFF && passed - gone > 12000) {
        bench.display.reset(bench.now);
      }
    };
    CHECK(bench.install(file_of(50000)) == State::DONE);
  }
  {
    scenario = "the display restarts again and again";
    Bench bench;
    fit(bench);
    bench.step = [&](uint32_t passed) {
      if (passed % 3000 == 2999)
        bench.display.reset(bench.now);
    };
    const State state = bench.install(file_of(200000));
    CHECK(state == State::FAILED || state == State::STUCK);
    bench.step = nullptr;
    bench.run(15000);
    CHECK(runs(bench, OLD));
  }
}

static void test_esp_restarts() {
  scenario = "the ESP restarts";
  const Bytes file = file_of(50000);
  for (const int writes : {0, 1, 200, 313}) {
    Bench bench;
    fit(bench);
    bench.installer.begin(file.data(), file.size(), bench.now);
    while (bench.display.begins == 0 || bench.display.writes < writes)
      bench.run_loop();
    bench.installer = DisplayInstaller();
    bench.installer.set_tag(static_cast<uint8_t>(writes));
    bench.run(3000);
    CHECK(bench.install(file) == State::DONE);
    CHECK(runs(bench, NEW));
  }
}

static void test_flash() {
  scenario = "the flash fails";
  {
    Bench bench;
    fit(bench);
    bench.display.broken_writes = 2;
    CHECK(bench.install(file_of(5000)) == State::DONE);
  }
  {
    Bench bench;
    fit(bench);
    bench.display.broken_writes = 1000;
    CHECK(bench.install(file_of(5000)) == State::FAILED);
    bench.installer.end(bench.now);
    bench.run(15000);
    CHECK(runs(bench, OLD) && bench.installer.version() == "1.0.0");
  }
}

static void test_slow_erase() {
  scenario = "a slow flash";
  Bench bench;
  fit(bench);
  bench.display.erase_ms = 400;
  float before = -1.0f;
  bool is_rising = true;
  bench.step = [&](uint32_t) {
    is_rising &= bench.installer.progress() >= before;
    before = bench.installer.progress();
  };
  CHECK(bench.install(file_of(0xC0000)) == State::DONE);
  CHECK(is_rising);
}

static void test_bad_firmware() {
  scenario = "the new firmware crashes";
  for (const uint32_t crash_ms : {0u, 3000u}) {
    Bench bench;
    fit(bench);
    bench.display.dead_version = NEW;
    bench.display.crash_ms = crash_ms;
    CHECK(bench.install(file_of(5000)) == State::REJECTED);
    bench.installer.end(bench.now);
    bench.run(60000);
    CHECK(runs(bench, OLD));
  }
}

static void test_foreign() {
  scenario = "foreign messages";
  Bench bench;
  fit(bench);
  bench.display.messages = 2;
  CHECK(bench.install(file_of(5000)) == State::FOREIGN);
  CHECK(bench.restart_requests == 0);
}

static void test_watch() {
  scenario = "watch";
  {
    Bench bench;
    fit(bench);
    bench.run(5000);
    CHECK(bench.installer.version() == "1.0.0" && !bench.installer.is_empty());
    const int before = bench.requests;
    bench.run(60000);
    CHECK(bench.requests - before <= 3 && bench.display.restarts == 1);

    // Its question in the first 300 ms after a start must not keep the loader.
    for (uint32_t wait = 29000; wait < 31000; wait += 50) {
      bench.run(wait);
      bench.display.reset(bench.now);
      bench.run(2000);
      CHECK(runs(bench, OLD));
    }
    // A loader that still reads its flash is not empty.
    bool was_empty = false;
    bench.step = [&](uint32_t) { was_empty |= bench.installer.is_empty(); };
    for (int i = 0; i < 100; i++) {
      bench.run(29990 + i * 7 % 300);
      bench.display.reset(bench.now);
    }
    CHECK(!was_empty);
  }
  {
    Bench bench;
    bench.display.reset(bench.now);
    bench.run(10000);
    CHECK(bench.installer.is_empty() && bench.installer.version().empty());
    bench.display.mode = Display::Mode::OFF;
    bench.run(20000);
    CHECK(!bench.installer.is_empty() && bench.installer.program() == DisplayInstaller::Program::UNKNOWN);
  }
  {
    Bench bench;
    fit(bench);
    bench.is_connected = false;
    const int before = bench.requests;
    bench.run(60000);
    CHECK(bench.requests == before);
  }
}

int main() {
  test_usual();
  test_one_block_per_loop();
  test_bad_line();
  test_absent();
  test_not_in_standby();
  test_restart();
  test_display_restarts();
  test_esp_restarts();
  test_flash();
  test_slow_erase();
  test_bad_firmware();
  test_foreign();
  test_watch();
  if (failures != 0) {
    std::printf("%d checks failed\n", failures);
    return EXIT_FAILURE;
  }
  std::printf("ok\n");
  return EXIT_SUCCESS;
}
