// Test of display_talk.h, picture_installer.h and tiles.cpp on a PC. The fixed bytes are those of the tests in the
// firmware of the display.
//
//   g++ -std=c++17 -Wall -Wextra -Icomponents/ecam452 tests/display_talk_test.cpp components/ecam452/tiles.cpp
//     components/ecam452/ecam452_protocol.cpp -o display_talk_test && ./display_talk_test

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
#include <vector>

#include "display_talk.h"
#include "tiles.h"

using namespace esphome::ecam452;
using Bytes = std::vector<uint8_t>;
using State = PictureInstaller::State;

static int failures = 0;
static const char *scenario = "";

#define CHECK(condition) \
  do { \
    if (!(condition)) { \
      std::printf("%s:%d: %s: %s\n", __FILE__, __LINE__, scenario, #condition); \
      failures++; \
    } \
  } while (false)

static void add(Bytes &out, uint32_t value, int count) {
  for (int place = 0; place < count; place++)
    out.push_back(byte_of(value, place));
}

// File with sectors of other lengths, whose packed bytes are their content here.
static Bytes make_file(const std::vector<Bytes> &sectors, uint8_t patch) {
  Bytes table;
  size_t place = PictureHead::LENGTH + 8 * (sectors.size() + 1);
  for (const Bytes &sector : sectors) {
    add(table, packet_crc(sector, sector.size()), 4);
    add(table, place, 4);
    place += sector.size();
  }
  add(table, 0, 4);
  add(table, place, 4);
  Bytes file{'E', 'C', 'P', 'U', 1, 2, patch, 0};
  add(file, sectors.size(), 2);
  add(file, 0, 2);
  add(file, packet_crc(table, table.size()), 4);
  file.insert(file.end(), table.begin(), table.end());
  for (const Bytes &sector : sectors)
    file.insert(file.end(), sector.begin(), sector.end());
  return file;
}

static std::vector<Bytes> make_sectors(size_t count) {
  std::vector<Bytes> sectors;
  for (size_t i = 0; i < count; i++) {
    Bytes sector(i % 5 == 4 ? 4096 : 300 + 37 * i % 900);
    for (size_t j = 0; j < sector.size(); j++)
      sector[j] = static_cast<uint8_t>(i * 31 + j * 7 + j / 256);
    sectors.push_back(sector);
  }
  return sectors;
}

// Network that gives some bytes at a time.
class Network : public PictureSource {
 public:
  Bytes file;
  size_t loaded{0};
  int opened{0};
  int broken{0};       // connections that end after 2000 bytes
  bool is_dead{false};

  void open(size_t offset, size_t length) override {
    CHECK(offset + length <= this->file.size());
    this->opened++;
    this->place_ = offset;
    this->end_ = offset + length;
    this->left_ = 2000;
  }
  int read(uint8_t *into, size_t length) override {
    if (this->is_dead)
      return -1;
    if (this->broken > 0 && this->left_ == 0) {
      this->broken--;
      return -1;
    }
    this->turn_++;
    if (this->turn_ % 3 == 0)
      return 0;
    size_t count = std::min({length, this->end_ - this->place_, size_t(400)});
    if (this->broken > 0)
      count = std::min(count, this->left_);
    std::copy_n(this->file.begin() + this->place_, count, into);
    this->place_ += count;
    this->left_ -= std::min(count, this->left_);
    this->loaded += count;
    return count;
  }
  void close() override {}

 protected:
  size_t place_{0}, end_{0}, left_{0};
  int turn_{0};
};

// Firmware of the display, as docs/display/module.md describes it.
class Display {
 public:
  std::map<size_t, uint32_t> sums;  // of the flash
  std::vector<size_t> written;
  std::vector<Bytes> requests;
  uint8_t program{2};
  uint8_t flags{0};
  uint8_t press{0}, tile{0};
  int lost{0};        // answers
  int damaged{0};     // parts
  bool is_old{false};  // it does not know these messages
  uint8_t places{DisplayTalk::TILES};
  bool is_flash_broken{false};
  bool has_renewed{false};

  void restart() {
    this->inbox_.clear();
    this->inbox_sector_ = -1;
    this->writes_ = -1;
  }
  // The outcome of the power board, and the answer.
  Bytes answer(const Bytes &request, uint32_t now) {
    CHECK(request.size() >= 2 && request.size() <= CONTENT_MAX && request[0] == 0xF6);
    this->requests.push_back(request);
    if (this->writes_ >= 0 && now >= this->ready_) {
      this->sums[this->writes_] = this->sum_;
      this->last_ = this->writes_;
      this->written.push_back(this->writes_);
      this->writes_ = -1;
    }
    if (this->is_old)
      return {3};
    Bytes out{0, 0xF6, static_cast<uint8_t>(request[1] | 0x80), 0, 1};
    out[3] = this->act_(request, now, out);
    if (this->lost > 0) {
      this->lost--;
      return {3};
    }
    return out;
  }

 protected:
  uint8_t act_(const Bytes &request, uint32_t now, Bytes &out) {
    const int sector = request.size() >= 4 ? le16(&request[2]) : 0;
    switch (request[1]) {
      case 1:
        CHECK(request.size() == 9);
        out.insert(out.end(), {this->program, this->flags, 1, 2, 3, this->press, this->tile});
        return 0;
      case 2:
        CHECK(request.size() == 3 || request.size() >= 9);
        if (request[2] >= this->places)
          return 2;
        return 0;
      case 3:
        CHECK(request.size() == 34);
        return 0;
      case 4:
        CHECK(request.size() == 5 && request[4] >= 1 && request[4] <= 42);
        this->has_begun_ = true;
        for (int i = 0; i < request[4]; i++)
          add(out, this->sums.count(sector + i) != 0 ? this->sums[sector + i] : 0xFFFFFFFF, 4);
        return 0;
      case 5: {
        if (this->is_flash_broken)
          return 3;
        const size_t offset = le16(&request[4]);
        if (this->inbox_sector_ != sector || offset == 0) {
          this->inbox_sector_ = sector;
          this->inbox_.clear();
        }
        if (!this->has_begun_ || offset > this->inbox_.size())
          return 2;
        this->inbox_.resize(offset);
        this->inbox_.insert(this->inbox_.end(), request.begin() + 6, request.end());
        if (this->damaged > 0) {
          this->damaged--;
          this->inbox_.back() ^= 1;
        }
        return 0;
      }
      case 6: {
        CHECK(request.size() == 10);
        const uint32_t sum = le32(&request[6]);
        if (this->writes_ >= 0)
          return 1;
        if (this->last_ == sector && this->sums[sector] == sum)
          return 0;
        if (this->inbox_sector_ != sector || this->inbox_.size() != le16(&request[4]) ||
            packet_crc(this->inbox_, this->inbox_.size()) != sum)
          return 2;
        // A flash without the first sector has no pictures.
        if (sector != 0)
          this->sums.erase(0);
        this->writes_ = sector;
        this->sum_ = sum;
        this->ready_ = now + 60;
        return 1;
      }
      case 7:
        CHECK(request.size() == 2);
        this->has_renewed = true;
        return 0;
    }
    return 2;
  }

  Bytes inbox_;
  int inbox_sector_{-1};
  int writes_{-1};  // sector
  int last_{-1};
  uint32_t sum_{0};
  uint32_t ready_{0};
  bool has_begun_{false};
};

struct Bench {
  Display display;
  Network network;
  DisplayTalk talk;
  PictureInstaller pictures;
  DisplayTalk::Around around{true, true, {0xCE, 1, 4, 31, 12}};
  uint32_t now{1000};
  uint32_t version{0x010203};  // of the display
  bool may_connect{true};
  std::vector<uint8_t> presses;

  // One turn of the loop, and the time of a message to the display and back.
  Bytes step() {
    this->pictures.loop(this->now, this->may_connect);
    const Bytes request = this->talk.poll(this->now, this->around, this->pictures);
    this->now += 10;
    if (!request.empty()) {
      const Bytes answer = this->display.answer(request, this->now);
      // The power board tells after 1 s that there is none.
      if (answer.size() == 1)
        this->now += 1000;
      this->talk.receive(answer.data(), answer.size(), this->now, this->pictures);
    }
    uint8_t place;
    if (this->talk.take_press(place))
      this->presses.push_back(place);
    return request;
  }
  void run(uint32_t time) {
    for (const uint32_t end = this->now + time; this->now < end;)
      this->step();
  }
  void install(const Bytes &file) {
    this->network.file = file;
    this->display.written.clear();
    this->pictures.begin(&this->network, this->version, this->now);
  }
  bool finish(uint32_t limit = 600000) {
    for (const uint32_t end = this->now + limit; this->now < end && this->pictures.is_running();)
      this->step();
    return this->pictures.state() == State::DONE;
  }
  bool has(const std::vector<Bytes> &sectors) {
    for (size_t i = 0; i < sectors.size(); i++) {
      if (this->display.sums.count(i) == 0 || this->display.sums[i] != packet_crc(sectors[i], sectors[i].size()))
        return false;
    }
    return true;
  }
  size_t count(uint8_t command) const {
    return std::count_if(this->display.requests.begin(), this->display.requests.end(),
                         [command](const Bytes &each) { return each[1] == command; });
  }
};

static void test_talk() {
  scenario = "talk";
  Bench bench;
  const Bytes tile = tile_content({"light.kitchen", false}, {"on", "K\u00fcche", "W", "", "", false}, false);
  bench.talk.set_tile(5, tile);
  News news;
  news[0] = {Stage::RUNNING, 42, 0x010203, 0x010300};
  news[1].stage = Stage::FAILED;
  bench.talk.set_news(news);
  CHECK(!bench.talk.is_present() && !bench.talk.is_told());
  CHECK(bench.step() == Bytes({0xF6, 1, 0, 1, 0xCE, 1, 4, 31, 12}));
  CHECK(bench.talk.is_present() && bench.talk.glance().program == Glance::Program::FIRMWARE);
  CHECK(bench.talk.glance().pictures == 0);
  Bytes told{0xF6, 3, 3, 42, 1, 2, 3, 1, 3, 0, 5};
  told.resize(34);
  CHECK(bench.step() == told && bench.talk.is_told());
  for (uint8_t place = 0; place < 5; place++)
    CHECK(bench.step() == Bytes({0xF6, 2, place}));
  Bytes own{0xF6, 2, 5};
  own.insert(own.end(), tile.begin(), tile.end());
  CHECK(bench.step() == own);
  for (uint8_t place = 6; place < DisplayTalk::TILES; place++)
    CHECK(bench.step() == Bytes({0xF6, 2, place}));
  // Then only looks, each 2 s, and more often while the tiles are shown.
  bench.display.requests.clear();
  bench.run(10000);
  CHECK(bench.count(1) >= 4 && bench.count(1) <= 6 && bench.display.requests.size() == bench.count(1));
  bench.display.flags = 1;
  bench.run(3000);
  bench.display.requests.clear();
  bench.run(2000);
  CHECK(bench.count(1) >= 8);
  // Only what changes.
  bench.talk.set_tile(5, tile);
  bench.talk.set_tile(2, tile);
  bench.display.requests.clear();
  bench.run(1000);
  CHECK(bench.count(2) == 1 && bench.count(3) == 0);
  // The version of whole pictures.
  bench.display.flags = 7;
  bench.run(1000);
  CHECK(bench.talk.glance().pictures == 0x010203 && bench.talk.glance().needs_plug);
}

// A display with six places refuses the others, and each is told only once.
static void test_fewer_places() {
  scenario = "fewer places";
  Bench bench;
  bench.display.places = 6;
  const Bytes tile = tile_content({"light.kitchen", false}, {"on", "K\u00fcche", "", "", "", false}, false);
  for (uint8_t place = 0; place < DisplayTalk::TILES; place++)
    bench.talk.set_tile(place, tile);
  bench.run(10000);
  CHECK(bench.count(2) == DisplayTalk::TILES && bench.talk.is_present() && bench.talk.is_told());
  CHECK(bench.display.requests.size() == bench.count(1) + bench.count(2) + bench.count(3));
  bench.display.press = 2;
  bench.display.tile = 5;
  bench.run(3000);
  CHECK(bench.presses == Bytes{5});
}

// All places come soon, also while the display is looked at, and the last one can be pressed.
static void test_all_places() {
  scenario = "all places";
  Bench bench;
  bench.display.flags = 1;
  const Bytes tile = tile_content({"light.kitchen", false}, {"on", "K\u00fcche", "", "", "", false}, false);
  for (uint8_t place = 0; place < DisplayTalk::TILES; place++)
    bench.talk.set_tile(place, tile);
  // A look, the news and the tiles, with 10 ms for each message here.
  bench.run(250);
  CHECK(bench.count(2) == DisplayTalk::TILES);
  bench.display.press = 2;
  bench.display.tile = DisplayTalk::TILES - 1;
  bench.run(1000);
  CHECK(bench.presses == Bytes{DisplayTalk::TILES - 1});
  bench.display.press = 3;
  bench.display.tile = DisplayTalk::TILES;
  bench.run(1000);
  CHECK(bench.presses.size() == 1);
}

static void test_presses() {
  scenario = "presses";
  Bench bench;
  bench.run(3000);
  bench.display.press = 7;
  bench.display.tile = 4;
  bench.run(5000);
  CHECK(bench.presses == Bytes{4});
  CHECK(bench.display.requests.back()[2] == 7);
  bench.display.press = 8;
  bench.display.tile = 1;
  bench.run(3000);
  CHECK(bench.presses == Bytes({4, 1}));
  // Without Home Assistant nobody takes it.
  bench.around.is_linked = false;
  bench.display.press = 9;
  bench.run(3000);
  CHECK(bench.presses.size() == 2 && bench.display.requests.back()[2] == 8 && bench.display.requests.back()[3] == 0);
  bench.around.is_linked = true;
  // A display that has restarted counts from the beginning, and gets all tiles again.
  bench.display.press = 0;
  bench.talk.reset(true);
  bench.display.requests.clear();
  bench.run(1000);
  CHECK(bench.count(2) == DisplayTalk::TILES && bench.count(3) == 1 && bench.display.requests.front()[2] == 0);
  bench.display.press = 8;
  bench.run(3000);
  CHECK(bench.presses.size() == 3);
  // Another program is a restart, too.
  bench.display.press = 0;
  bench.display.program = 0;
  bench.display.requests.clear();
  bench.run(3000);
  CHECK(bench.count(2) == DisplayTalk::TILES && bench.count(3) == 1);
}

static void test_silence() {
  scenario = "silence";
  Bench bench;
  bench.display.is_old = true;
  bench.run(300000);
  CHECK(!bench.talk.is_present() && bench.display.requests.size() == bench.count(1));
  CHECK(bench.count(1) >= 5 && bench.count(1) <= 9);
  bench.display.is_old = false;
  bench.talk.reset(true);
  bench.run(1000);
  CHECK(bench.talk.is_present() && bench.talk.is_told());
  // One lost answer changes nothing for the user.
  News news;
  news[1].stage = Stage::ANNOUNCED;
  bench.talk.set_news(news);
  CHECK(!bench.talk.is_told());
  bench.display.lost = 1;
  bench.run(3000);
  CHECK(bench.talk.is_present() && bench.talk.is_told());
  // Nothing is asked during an update.
  bench.around.may_ask = false;
  bench.display.requests.clear();
  bench.run(5000);
  CHECK(bench.display.requests.empty());
  // A busy power board gets the same request again, and an answer to nothing does not matter.
  bench.around.may_ask = true;
  news[1].stage = Stage::NONE;
  bench.talk.set_news(news);
  Bytes request = bench.talk.poll(bench.now, bench.around, bench.pictures);
  CHECK(!request.empty() && bench.talk.is_open());
  const Bytes busy{2};
  bench.talk.receive(busy.data(), busy.size(), bench.now, bench.pictures);
  CHECK(!bench.talk.is_open() && bench.talk.poll(bench.now, bench.around, bench.pictures).empty());
  bench.talk.receive(busy.data(), busy.size(), bench.now, bench.pictures);
  bench.run(2000);
  CHECK(bench.talk.is_told());
}

static void test_pictures() {
  std::vector<Bytes> sectors = make_sectors(100);
  Bench bench;
  bench.run(1000);
  {
    scenario = "all pictures";
    bench.install(make_file(sectors, 3));
    CHECK(bench.finish() && bench.has(sectors) && bench.display.has_renewed);
    CHECK(bench.pictures.version() == 0x010203 && bench.pictures.error() == nullptr);
    const std::vector<size_t> &written = bench.display.written;
    CHECK(written.size() == 100 && written.front() == 8);
    CHECK(std::equal(written.end() - 8, written.end(), std::vector<size_t>{7, 6, 5, 4, 3, 2, 1, 0}.begin()));
    bench.pictures.end();
  }
  {
    scenario = "another version";
    bench.version = 0x010204;
    bench.install(make_file(sectors, 3));
    CHECK(!bench.finish() && bench.pictures.error() != nullptr && bench.display.written.empty());
    bench.version = 0x010203;
    bench.pictures.end();
  }
  {
    scenario = "the same again";
    const size_t loaded = bench.network.loaded;
    bench.install(make_file(sectors, 3));
    CHECK(bench.finish() && bench.display.written.empty() && bench.network.loaded - loaded == 16 + 101 * 8);
    bench.pictures.end();
  }
  {
    scenario = "a program of the machine";
    bench.may_connect = false;
    bench.network.opened = 0;
    bench.install(make_file(sectors, 3));
    CHECK(!bench.finish(120000) && bench.pictures.is_running() && bench.network.opened == 0);
    bench.may_connect = true;
    CHECK(bench.finish() && bench.has(sectors));
    bench.pictures.end();
  }
  {
    scenario = "two sectors";
    for (const size_t place : {20, 90})
      sectors[place][5] ^= 1;
    bench.network.opened = 0;
    const size_t loaded = bench.network.loaded;
    bench.version = 0x010204;
    bench.install(make_file(sectors, 4));
    // The index has to come again, as the display erases it first.
    CHECK(bench.finish() && bench.has(sectors) && bench.display.written == std::vector<size_t>({20, 90, 0}));
    CHECK(bench.network.opened == 5 && bench.network.loaded - loaded < 16 + 101 * 8 + 10000);
    bench.pictures.end();
  }
  {
    scenario = "faults on the way";
    sectors = make_sectors(60);
    sectors[3][0] ^= 1;
    for (Bytes &sector : sectors)
      sector[1] ^= 0x55;
    bench.network.broken = 4;
    bench.display.damaged = 2;
    bench.version = 0x010205;
    bench.install(make_file(sectors, 5));
    for (int i = 0; i < 4; i++) {
      bench.run(1500);
      bench.display.lost = 1;
    }
    bench.display.restart();
    CHECK(bench.finish() && bench.has(sectors));
    bench.pictures.end();
  }
}

static void test_broken_installations() {
  const std::vector<Bytes> sectors = make_sectors(30);
  const Bytes file = make_file(sectors, 3);
  {
    scenario = "no network";
    Bench bench;
    bench.run(1000);
    bench.network.is_dead = true;
    bench.install(file);
    CHECK(!bench.finish(200000) && bench.pictures.state() == State::FAILED && bench.pictures.error() != nullptr);
    bench.pictures.end();
    bench.network.is_dead = false;
    bench.install(file);
    CHECK(bench.finish() && bench.has(sectors));
  }
  for (const size_t place : {0, 9, 13, 20, 27}) {
    scenario = "damaged file";
    Bench bench;
    bench.run(1000);
    Bytes damaged = file;
    damaged[place] ^= 0x80;
    bench.install(damaged);
    CHECK(!bench.finish() && bench.pictures.state() == State::FAILED && bench.display.written.empty());
  }
  {
    scenario = "broken flash";
    Bench bench;
    bench.run(1000);
    bench.display.is_flash_broken = true;
    bench.install(file);
    CHECK(!bench.finish() && bench.pictures.state() == State::FAILED);
  }
  {
    scenario = "a sector that is never right";
    Bench bench;
    bench.run(1000);
    bench.display.damaged = 100000;
    bench.install(file);
    CHECK(!bench.finish() && bench.pictures.state() == State::FAILED && bench.display.written.empty());
  }
  {
    scenario = "the display goes away";
    Bench bench;
    bench.run(1000);
    bench.install(file);
    bench.run(1000);
    bench.display.is_old = true;
    CHECK(!bench.finish(200000) && bench.pictures.state() == State::FAILED);
  }
  {
    scenario = "another program in the middle";
    Bench bench;
    bench.run(1000);
    bench.install(file);
    bench.run(3000);
    CHECK(!bench.display.written.empty() && bench.pictures.state() == State::SENDING);
    bench.display.restart();
    bench.display.program = 1;
    bench.display.requests.clear();
    CHECK(bench.finish() && bench.has(sectors) && bench.count(4) == 1);
  }
  {
    scenario = "an update of the display in the middle";
    Bench bench;
    bench.run(1000);
    bench.install(file);
    bench.run(1000);
    bench.around.may_ask = false;
    for (int i = 0; i < 100; i++) {
      bench.run(1000);
      bench.pictures.hold(bench.now);
    }
    bench.around.may_ask = true;
    bench.display.restart();
    bench.talk.reset(true);
    CHECK(bench.finish() && bench.has(sectors));
  }
}

static void test_tiles() {
  scenario = "tiles";
  TileChoice choice;
  CHECK(TileChoice::parse(" Light.Kitchen ", choice) == nullptr && choice.entity == "light.kitchen" && !choice.asks);
  CHECK(TileChoice::parse("switch.boiler?", choice) == nullptr && choice.asks && choice.text() == "switch.boiler?");
  for (const char *wrong : {"lock.door", "alarm_control_panel.home", "light", "light.", ".x", "light.a-b", "person.ada"})
    CHECK(TileChoice::parse(wrong, choice) != nullptr && choice.entity == "switch.boiler");
  CHECK(TileChoice::parse("", choice) == nullptr && choice.entity.empty());
  CHECK(tile_content(choice, {}, false).empty());

  const TileState lit{"on", "K\u00fcche", "W", "", "", false};
  CHECK(tile_content({"light.kitchen", false}, lit, false) ==
        Bytes({1, 1, 0, 6, 'K', 0xC3, 0xBC, 'c', 'h', 'e', 2, 'o', 'n', 1, 'W'}));
  CHECK(tile_content({"light.kitchen", true}, lit, false)[0] == 2);
  CHECK(std::string(tile_action({"light.kitchen", false}, lit)) == "light.turn_off");
  CHECK(std::string(tile_action({"light.kitchen", false}, {"off", "", "", "", "", false})) == "light.turn_on");
  CHECK(std::string(tile_action({"script.evening", false}, lit)) == "script.turn_on");
  // Nothing is known yet: its name is that of the entity, and it cannot be touched.
  CHECK(tile_content({"light.a", false}, {}, false) == Bytes({0, 2, 0, 1, 'a', 0, 0}));
  // A sensor is only shown.
  const TileState outside{"4.5", "Outside", "\u00b0C", "temperature", "", false};
  const Bytes shown = tile_content({"sensor.outside", true}, outside, false);
  CHECK(shown[0] == 0 && shown[1] == 0 && shown[2] == 4 && tile_action({"sensor.outside", true}, outside) == nullptr);
  // The weather has its temperature above its condition, or else its name.
  TileState weather{"partlycloudy", "Home", "\u00b0C", "", "", false, "4.5"};
  CHECK(tile_content({"weather.home", false}, weather, false) ==
        Bytes({0, 0, 15, 13, 'S', 'o', 'n', 'n', 'e', ',', ' ', 'W', 'o', 'l', 'k', 'e', 'n', 3, '4', ',', '5', 3, 0xC2, 0xB0, 'C'}));
  weather = {"rainy", "Home", "", "", "", false, ""};
  CHECK(tile_content({"weather.home", false}, weather, true) == Bytes({0, 0, 17, 4, 'H', 'o', 'm', 'e', 4, 'R', 'a', 'i', 'n', 0}));
  // An icon of the user goes first.
  CHECK(tile_content({"sensor.x", false}, {"23", "", "min", "duration", "mdi:washing-machine", false}, false)[2] == 6);
  CHECK(tile_content({"sensor.x", false}, {"2", "", "W", "power", "mdi:lightning-bolt", false}, false)[2] == 10);
  CHECK(tile_content({"cover.x", false}, {"open", "", "", "shutter", "mdi:window-shutter", false}, false)[2] == 8);
  // A scene has no state to show, and an entrance never opens by one touch.
  CHECK(tile_content({"scene.tv", false}, {"2026-12-31T20:00:00", "TV", "", "", "", false}, false) ==
        Bytes({1, 0, 7, 2, 'T', 'V', 5, 'S', 'z', 'e', 'n', 'e', 0}));
  for (const char *own : {"scene.tv", "script.tv"})
    CHECK(!is_lost_state(own, "unknown") && is_lost_state(own, "unavailable") &&
          tile_content({own, false}, {"unknown", "", "", "", "", false}, false)[0] == 1);
  CHECK(is_lost_state("sensor.a", "unknown") && !is_lost_state("sensor.a", "4"));
  // Words and numbers as the user expects them.
  const auto value = [](const char *entity, const char *state, const char *device_class, bool is_english) {
    const Bytes own = tile_content({entity, false}, {state, "", "", device_class, "", false}, is_english);
    const size_t place = 3 + 1 + own[3];
    return std::string(own.begin() + place + 1, own.begin() + place + 1 + own[place]);
  };
  CHECK(value("binary_sensor.a", "on", "window", false) == "offen" && value("binary_sensor.a", "off", "window", true) == "closed");
  CHECK(value("binary_sensor.a", "on", "motion", false) == "Bewegung" && value("binary_sensor.a", "on", "", false) == "on");
  CHECK(value("script.a", "on", "", false) == "läuft" && value("script.a", "off", "", true) == "Script");
  CHECK(value("sensor.a", "4.5", "", false) == "4,5" && value("sensor.a", "4.5", "", true) == "4.5");
  CHECK(value("sensor.a", "4.2345678", "", false) == "4,23" && value("sensor.a", "-21.4567", "", true) == "-21.5");
  CHECK(value("sensor.a", "1013", "", false) == "1013" && value("sensor.a", "1.2.3", "", false) == "1.2.3");
  CHECK(value("sensor.a", "9.999", "", false) == "10,00" && value("sensor.a", "ready", "", false) == "ready");
  CHECK(tile_content({"cover.garage", false}, {"closed", "", "", "garage", "", false}, false)[0] == 2);
  CHECK(tile_content({"cover.blind", false}, {"closed", "", "", "blind", "", false}, false)[0] == 1);
  const Bytes german = tile_content({"cover.a", false}, {"closed", "", "", "", "", false}, false);
  const Bytes english = tile_content({"cover.a", false}, {"closed", "", "", "", "", false}, true);
  CHECK(german.size() == 9 && german[6] == 'z' && english.size() == 13);
  // Long texts are cut behind a whole character.
  const TileState longest{std::string(40, '9'), std::string(23, 'x') + "\u00fc", "microgram/m3", "", "", false};
  const Bytes cut = tile_content({"sensor.a", false}, longest, false);
  CHECK(cut.size() == 3 + 1 + 23 + 1 + 16 + 1 + 8 && cut[3] == 23 && cut.size() + 3 <= CONTENT_MAX);
}

static void test_versions() {
  scenario = "versions";
  CHECK(parse_version("1.2.3") == 0x010203 && parse_version("0.0.0") == 0 && parse_version("255.0.1") == 0xFF0001);
  for (const char *wrong : {"", "1.2", "1.2.3.4", "1.2.300", "v1.2.3", "unknown"})
    CHECK(parse_version(wrong) == 0);
}

int main() {
  test_talk();
  test_fewer_places();
  test_all_places();
  test_presses();
  test_silence();
  test_pictures();
  test_broken_installations();
  test_tiles();
  test_versions();
  if (failures != 0) {
    std::printf("%d checks failed\n", failures);
    return EXIT_FAILURE;
  }
  std::printf("ok\n");
  return EXIT_SUCCESS;
}
