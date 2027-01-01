// Test of link.h on a PC against a power board as PROTOCOL.md describes it.
//
//   g++ -std=c++17 -Wall -Wextra -Icomponents/ecam452 tests/link_test.cpp components/ecam452/ecam452_protocol.cpp
//     -o link_test && ./link_test

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <map>
#include <vector>

#include "display_installer.h"
#include "link.h"
#include "values.h"

using namespace esphome::ecam452;
using Bytes = std::vector<uint8_t>;
using Event = Link::Event;

static int failures = 0;
static const char *scenario = "";

#define CHECK(condition) \
  do { \
    if (!(condition)) { \
      std::printf("%s:%d: %s: %s\n", __FILE__, __LINE__, scenario, #condition); \
      failures++; \
    } \
  } while (false)

// Power board whose firmware has one of the two rates. Bytes with another rate are noise.
class Board {
 public:
  uint32_t baud{Link::FAST_BAUD};
  uint8_t version{PROTOCOL_VERSION};
  bool is_on{true};
  bool is_loader{false};  // without a firmware
  bool is_dumb{false};    // it answers no Hello
  bool has_greeted{false};
  std::map<uint16_t, uint32_t> values;
  std::deque<uint16_t> changed;
  int hellos{0}, brews{0}, looks{0}, restarts{0}, messages{0};
  Bytes kinds;  // of all requests

  void restart() {
    this->has_greeted = false;
    this->changed.clear();
    this->is_waiting_ = false;
    this->last_ = {};
  }
  void change(uint16_t number, uint32_t value) {
    this->values[number] = value;
    if (this->has_greeted && std::find(this->changed.begin(), this->changed.end(), number) == this->changed.end())
      this->changed.push_back(number);
  }
  void receive(const Bytes &bytes) {
    if (!this->is_loader) {
      for (const uint8_t byte : bytes) {
        Packet packet;
        if (this->parser_.receive(byte, packet))
          this->take_(packet);
      }
      return;
    }
    // The loader leaves out everything that follows other bytes without a pause.
    if (bytes == Installer::frame('H', 0, {})) {
      this->looks++;
      Bytes answer{'H' | 0x80, 0, 0, 1};
      const uint32_t crc = crc32(answer.data(), 4);
      for (int place = 0; place < 4; place++)
        answer.push_back(byte_of(crc, place));
      this->out.insert(this->out.end(), answer.begin(), answer.end());
    }
  }
  void step(uint32_t now) {
    if (this->is_loader)
      return;
    // A change goes out at once.
    if (now - this->state_ms_ >= (this->has_told_ == this->has_greeted ? 1000 : 100)) {
      this->state_ms_ = now;
      this->send({KIND_STATE, static_cast<uint8_t>(this->has_greeted ? 1 : 0), Bytes(44)});
      this->has_told_ = this->has_greeted;
    }
    if (this->version != PROTOCOL_VERSION || !this->has_greeted)
      return;
    if (this->is_waiting_ && now - this->values_ms_ < 200)
      return;
    if (!this->is_waiting_) {
      if (this->changed.empty())
        return;
      this->group_.clear();
      while (!this->changed.empty() && this->group_.size() < 25) {
        this->group_.push_back(this->changed.front());
        this->changed.pop_front();
      }
      this->is_waiting_ = true;
      this->values_tag_ = this->values_tag_ == 0xFF ? 1 : this->values_tag_ + 1;
    }
    this->values_ms_ = now;
    Bytes content;
    for (const uint16_t number : this->group_) {
      content.insert(content.end(), {byte_of(number, 0), byte_of(number, 1), 1});
      for (int place = 0; place < 4; place++)
        content.push_back(byte_of(this->values[number], place));
    }
    this->messages++;
    this->send({KIND_VALUES, this->values_tag_, content});
  }
  void send(const Packet &packet) {
    const Bytes bytes = encode_packet(packet);
    this->out.insert(this->out.end(), bytes.begin(), bytes.end());
  }

  Bytes out;

 protected:
  void take_(const Packet &packet) {
    this->kinds.push_back(packet.kind);
    if (packet.kind == (KIND_VALUES | ANSWER)) {
      if (packet.tag == this->values_tag_)
        this->is_waiting_ = false;
      return;
    }
    Bytes answer{0};
    if (packet.kind == 1 && this->is_dumb)
      return;
    if (packet.kind == 1) {
      this->hellos++;
      this->has_greeted = true;
      this->last_ = {};
      this->changed.clear();
      this->is_waiting_ = false;
      for (const auto &value : this->values)
        this->changed.push_back(value.first);
      answer = {this->version, 1, 2, 3, 0x10};
    } else if (packet.kind != this->last_.kind || packet.tag != this->last_.tag) {
      this->last_ = packet;
      if (packet.kind == 2)
        this->restarts++;
      if (packet.kind == 8)
        this->brews++;
    }
    this->send({static_cast<uint8_t>(packet.kind | ANSWER), packet.tag, answer});
  }

  PacketParser parser_;
  Packet last_;
  std::vector<uint16_t> group_;
  uint32_t state_ms_{0}, values_ms_{0};
  uint8_t values_tag_{0};
  bool is_waiting_{false};
  bool has_told_{false};
};

// Both ends of the cable.
class Bench {
 public:
  Board board;
  Link link;
  Values values;
  uint32_t now{0xFFFFF000};  // millis() wraps
  int lost{0};               // in percent of the packets in each direction
  int events[6]{};
  std::vector<Request> failed;

  Bench() { this->link.seek(this->now); }
  bool happens(int percent) {
    this->random_ = this->random_ * 1103515245 + 12345;
    return static_cast<int>((this->random_ >> 16) % 100) < percent;
  }
  void run(uint32_t time) {
    for (const uint32_t start = this->now; this->now - start < time;) {
      this->now += 7;
      const Bytes bytes = this->link.poll(this->now);
      const bool fits = this->board.is_on && this->board.baud == this->link.baud();
      if (fits && !this->happens(this->lost))
        this->board.receive(bytes);
      Request request;
      while (this->link.take_failed(request))
        this->failed.push_back(request);
      this->board.step(this->now);
      if (fits && !this->happens(this->lost)) {
        for (const uint8_t byte : this->board.out)
          this->take_(this->link.receive(byte, this->now));
      }
      this->board.out.clear();
    }
  }
  int count(Event event) const { return this->events[static_cast<int>(event)]; }

 protected:
  void take_(Event event) {
    this->events[static_cast<int>(event)]++;
    if (event != Event::VALUES)
      return;
    for (const Value &value : parse_values(this->link.packet().content))
      this->values.set(value.number, value.value);
  }
  uint32_t random_{12345};
};

static void test_search() {
  for (const uint32_t baud : {Link::FAST_BAUD, Link::SLOW_BAUD}) {
    scenario = "the firmware is found at both rates";
    Bench bench;
    bench.board.baud = baud;
    bench.run(2500);
    CHECK(bench.link.is_known() && bench.link.firmware() == "1.2.3" && bench.link.reset_cause() == 0x10);
    CHECK(bench.link.baud() == baud && bench.board.hellos == 1);
    bench.run(60000);
    CHECK(bench.board.hellos == 1 && bench.count(Event::GREETED) == 1);

    // Another firmware with another rate comes in its place.
    bench.board.baud = baud == Link::FAST_BAUD ? Link::SLOW_BAUD : Link::FAST_BAUD;
    bench.board.restart();
    bench.run(8000);
    CHECK(bench.link.is_known() && bench.link.baud() == bench.board.baud && bench.board.hellos == 2);

    bench.board.is_on = false;
    bench.run(5500);
    CHECK(bench.link.is_silent() && bench.link.firmware().empty());
    CHECK(!bench.link.ask({Kind::BREW, {1, 1}, ""}));
  }
}

static void test_late_packet() {
  scenario = "a packet that came just before the change of the rate";
  Bench bench;
  bench.board.is_on = false;
  while (bench.link.baud() != Link::SLOW_BAUD)
    bench.run(7);
  for (const uint8_t byte : encode_packet({KIND_STATE, 0, Bytes(44)}))
    bench.link.receive(byte, bench.now);
  bench.board.is_on = true;
  bench.run(200);
  CHECK(bench.link.is_known() && bench.link.baud() == Link::FAST_BAUD);
}

static void test_other_version() {
  for (const uint8_t version : {2, 4}) {
    scenario = "a firmware with other messages";
    Bench bench;
    bench.board.version = version;
    bench.board.baud = version == 2 ? Link::SLOW_BAUD : Link::FAST_BAUD;
    bench.run(20000);
    CHECK(!bench.link.is_silent() && bench.link.messages() == version && !bench.link.is_known());
    CHECK(bench.count(Event::STATE) == 0);
    CHECK(!bench.link.ask({Kind::SET, {5, 0, 1, 0, 0, 0}, ""}));
    CHECK(bench.link.ask({Kind::RESTART, {0xB0, 7}, ""}));
    bench.run(100);
    CHECK(bench.board.restarts == 1 && bench.count(Event::ANSWER) == 1);
    CHECK(bench.board.kinds == Bytes({1, 2}));
  }
  for (const uint32_t baud : {Link::FAST_BAUD, Link::SLOW_BAUD}) {
    scenario = "a firmware that answers no Hello can be replaced";
    Bench bench;
    bench.board.baud = baud;
    bench.board.is_dumb = true;
    bench.run(3000);
    CHECK(!bench.link.is_silent() && bench.link.messages() == 0);
    CHECK(bench.link.ask({Kind::RESTART, {0xB0, 7}, ""}));
    bench.run(100);
    CHECK(bench.board.restarts == 1);
  }
  // Its state has the tag 0 at all times.
  scenario = "version 2 is greeted once";
  Bench bench;
  bench.board.version = 2;
  bench.board.baud = Link::SLOW_BAUD;
  bench.run(3000);
  bench.board.has_greeted = false;
  bench.run(20000);
  CHECK(bench.board.hellos == 1);
}

static void test_values() {
  scenario = "values";
  for (const int lost : {0, 20}) {
    Bench bench;
    bench.lost = lost;
    for (uint16_t i = 0; i < 48; i++)
      bench.board.values[VALUE_PROFILES + i] = 1000u + i;
    bench.run(8000);
    const auto fits = [&bench] {
      return std::all_of(bench.board.values.begin(), bench.board.values.end(),
                         [&bench](const auto &value) { return bench.values.get(value.first) == value.second; });
    };
    CHECK(fits());
    const int messages = bench.board.messages;
    bench.run(30000);
    if (lost == 0)
      CHECK(bench.board.messages == messages && messages == 2);
    bench.board.change(VALUE_CHOICES, 0x0201);
    bench.run(lost == 0 ? 50 : 10000);
    CHECK(fits() && bench.values.has(VALUE_CHOICES) && !bench.values.has(VALUE_HARDNESS));
  }
}

static void test_changes() {
  scenario = "an old value does not replace the one that is on its way";
  Bench bench;
  bench.run(2500);
  CHECK(!bench.link.is_setting(VALUE_BEANS));
  CHECK(bench.link.ask({Kind::BREW, {1, 1}, ""}) && !bench.link.is_setting(0x0101));
  CHECK(bench.link.ask({Kind::SET, set_content(VALUE_BEANS, {1, 2, 3}), ""}));
  CHECK(bench.link.is_setting(VALUE_BEANS) && bench.link.is_setting(VALUE_BEANS + 2));
  CHECK(!bench.link.is_setting(VALUE_BEANS + 3) && !bench.link.is_setting(VALUE_BEANS - 1));
  bench.run(500);
  CHECK(!bench.link.is_setting(VALUE_BEANS));
}

static void test_requests() {
  scenario = "a drink is made once";
  for (int lost = 0; lost <= 30; lost += 10) {
    Bench bench;
    bench.run(2500);
    bench.lost = lost;
    int answered = 0;
    for (int i = 1; i <= 50; i++) {
      const int brews = bench.board.brews, hellos = bench.board.hellos;
      const int answers = bench.count(Event::ANSWER);
      bench.failed.clear();
      CHECK(bench.link.ask({Kind::BREW, {static_cast<uint8_t>(i), 1}, "Drink"}));
      bench.run(1500);
      CHECK(bench.board.brews - brews <= 1);
      if (bench.board.hellos == hellos)
        CHECK(bench.count(Event::ANSWER) - answers + bench.failed.size() == 1);
      answered += bench.count(Event::ANSWER) - answers;
    }
    CHECK(answered >= 45);
  }
  {
    scenario = "a request without an answer";
    Bench bench;
    bench.run(2500);
    bench.board.is_on = false;
    CHECK(bench.link.ask({Kind::BREW, {1, 1}, "Drink"}));
    bench.run(1300);
    CHECK(bench.failed.size() == 1 && bench.failed[0].name == "Drink");
  }
  {
    scenario = "requests go one after the other";
    Bench bench;
    bench.run(2500);
    for (uint8_t i = 1; i <= 10; i++)
      CHECK(bench.link.ask({Kind::BREW, {i, 1}, ""}));
    bench.run(200);
    CHECK(bench.board.brews == 10 && bench.count(Event::ANSWER) == 10);
  }
  {
    scenario = "a restart drops what was on its way";
    Bench bench;
    bench.run(2500);
    bench.lost = 100;
    CHECK(bench.link.ask({Kind::BREW, {1, 1}, "Drink"}));
    bench.run(50);
    bench.lost = 0;
    bench.link.greet(bench.now);
    bench.run(1500);
    CHECK(bench.board.brews == 0 && bench.failed.size() == 1);
  }
}

static void test_restart() {
  scenario = "the power board restarts for a moment";
  Bench bench;
  bench.run(2500);
  bench.board.restart();
  bench.board.values[VALUE_HARDNESS] = 3;
  bench.run(1500);
  CHECK(bench.board.hellos == 2 && bench.values.get(VALUE_HARDNESS) == 3);
}

// The plug was pulled for a display firmware that does not answer. Its loader listens for 500 ms after the first block
// of the power board, whose start can have any distance to that of this ESP32.
static bool reaches_display(uint32_t start) {
  static const Bytes FILE(DISPLAY_FILE_HEAD + 1024);
  Bench bench;
  bench.now = 0;
  bench.link.seek(0);
  bench.board.is_on = false;
  DisplayInstaller display;
  DisplayOrder order;
  order.load(DisplayOrder::RESUMES);
  while (bench.now < start + 600) {
    if (!bench.board.is_on && bench.now >= start)
      bench.board.is_on = true;
    bench.run(14);
    const bool may_ask = bench.link.is_known() && bench.count(Event::STATE) > 0;
    if (!display.is_running() && may_ask && order.is_due(false)) {
      order.resume();
      display.begin(FILE.data(), FILE.size(), bench.now);
    }
    if (!display.poll(bench.now, {may_ask, true}).empty() && display.is_running())
      // The rest is for a busy ESP32.
      return bench.now < start + 250;
  }
  return false;
}

static void test_plug() {
  scenario = "the loader of the display is reached after the plug was put in";
  for (uint32_t start = 2000; start < 6000; start += 20)
    CHECK(reaches_display(start));
}

static void test_loader() {
  scenario = "a loader without a firmware";
  Bench bench;
  bench.board.baud = Link::SLOW_BAUD;
  bench.board.is_loader = true;
  bench.run(6900);
  // A loader with a firmware starts it after 5 s without a request.
  CHECK(bench.board.looks == 0);
  bench.run(2500);
  CHECK(bench.board.looks == 1 && bench.link.is_silent() && bench.link.is_empty());
  bench.board.is_loader = false;
  bench.run(3000);
  CHECK(!bench.link.is_empty() && bench.link.is_known());
}

int main() {
  test_search();
  test_late_packet();
  test_other_version();
  test_values();
  test_changes();
  test_requests();
  test_restart();
  test_plug();
  test_loader();
  if (failures != 0) {
    std::printf("%d checks failed\n", failures);
    return EXIT_FAILURE;
  }
  std::printf("ok\n");
  return EXIT_SUCCESS;
}
