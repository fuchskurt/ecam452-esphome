// Test of release.cpp, firmware_store.h and updater.h on a PC, against a model of the machine.
//
//   g++ -std=c++17 -Wall -Wextra -Icomponents/ecam452 -I<ArduinoJson>/src -o updater_test
//     tests/updater_test.cpp components/ecam452/release.cpp components/ecam452/ecam452_protocol.cpp -lcrypto
//   ./updater_test
//   ./updater_test http://localhost:8000/coffee/ecam452/firmware.json

#include <netdb.h>
#include <openssl/sha.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>

#include "updater.h"

using namespace esphome::ecam452;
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

static constexpr uint32_t MINUTE = 60000;
static constexpr uint32_t OLD = 0x000400;
static constexpr uint32_t NEW = 0x000500;
static const std::string URL = "https://test/coffee/ecam452/firmware.json";

static void add(Bytes &out, uint32_t value) {
  for (int place = 0; place < 4; place++)
    out.push_back(byte_of(value, place));
}
static Bytes firmware_file(Part part, uint32_t version, size_t size) {
  Bytes firmware(size);
  for (size_t i = 0; i < size; i++)
    firmware[i] = static_cast<uint8_t>(i * 7 + i / 256 + version);
  Bytes file{'E', 'C', static_cast<uint8_t>(part == Part::POWER ? 'M' : 'D'), 'U'};
  for (int place = 2; place >= 0; place--)
    file.push_back(byte_of(version, place));
  file.push_back(0);
  add(file, size);
  add(file, part == Part::POWER ? crc32(firmware.data(), size) : packet_crc(firmware, size));
  file.insert(file.end(), firmware.begin(), firmware.end());
  return file;
}
static Sha256 sha_of(const uint8_t *data, size_t length) {
  Sha256 sum;
  SHA256(data, length, sum.data());
  return sum;
}
static std::string hex_of(const Bytes &file) {
  std::string text;
  for (const uint8_t byte : sha_of(file.data(), file.size())) {
    char digits[3];
    std::snprintf(digits, sizeof(digits), "%02x", byte);
    text += digits;
  }
  return text;
}

// Web server in memory.
class Web : public Server {
 public:
  std::map<std::string, Bytes> files;
  std::map<std::string, int> opened;
  bool is_dead{false};
  int breaks{0};        // connections that end after some bytes
  bool is_silent{false};

  void put(const std::string &url, const std::string &text) { this->files[url] = Bytes(text.begin(), text.end()); }

  void select(const std::string &url) override { this->url_ = url; }
  void open(size_t offset, size_t length) override {
    this->opened[this->url_]++;
    const auto found = this->files.find(this->url_);
    this->is_open_ = !this->is_dead && found != this->files.end();
    if (!this->is_open_)
      return;
    this->file_ = found->second;
    this->place_ = offset;
    this->end_ = length == 0 ? this->file_.size() : std::min(this->file_.size(), offset + length);
    this->left_ = 30000;
  }
  int read(uint8_t *into, size_t length) override {
    if (!this->is_open_ || this->is_dead)
      return -1;
    if (this->is_silent || ++this->turn_ % 3 == 0)
      return 0;
    size_t count = std::min({length, this->end_ - this->place_, size_t(700)});
    if (this->breaks > 0) {
      if (this->left_ == 0) {
        this->breaks--;
        return -1;
      }
      count = std::min(count, this->left_);
      this->left_ -= count;
    }
    std::copy_n(this->file_.begin() + this->place_, count, into);
    this->place_ += count;
    return count;
  }
  void close() override { this->is_open_ = false; }
  bool is_whole() const override { return this->is_open_ && this->place_ == this->end_; }

 protected:
  std::string url_;
  Bytes file_;
  size_t place_{0}, end_{0}, left_{0};
  int turn_{0};
  bool is_open_{false};
};

// HTTP/1.0 client for a server on this computer.
class Socket : public Server {
 public:
  ~Socket() { this->close(); }
  void select(const std::string &url) override { this->url_ = url; }
  void open(size_t offset, size_t length) override {
    this->close();
    const size_t start = this->url_.find("://") + 3;
    const size_t slash = this->url_.find('/', start);
    const std::string host = this->url_.substr(start, slash - start);
    const size_t colon = host.find(':');
    addrinfo hints{};
    hints.ai_socktype = SOCK_STREAM;
    addrinfo *found = nullptr;
    const std::string port = colon == std::string::npos ? "80" : host.substr(colon + 1);
    if (getaddrinfo(host.substr(0, colon).c_str(), port.c_str(), &hints, &found) != 0)
      return;
    for (const addrinfo *each = found; each != nullptr && this->socket_ < 0; each = each->ai_next) {
      this->socket_ = socket(each->ai_family, each->ai_socktype, 0);
      if (connect(this->socket_, each->ai_addr, each->ai_addrlen) != 0)
        this->close();
    }
    freeaddrinfo(found);
    std::string request = "GET " + this->url_.substr(slash) + " HTTP/1.0\r\nHost: " + host + "\r\n";
    if (length > 0)
      request += "Range: bytes=" + std::to_string(offset) + "-" + std::to_string(offset + length - 1) + "\r\n";
    request += "\r\n";
    if (this->socket_ < 0 || send(this->socket_, request.data(), request.size(), 0) < 0)
      return;
    std::string head;
    char byte;
    while (head.find("\r\n\r\n") == std::string::npos && recv(this->socket_, &byte, 1, 0) == 1)
      head += byte;
    const int status = head.size() > 12 ? std::atoi(head.c_str() + 9) : 0;
    if (status != 206 && !(status == 200 && offset == 0))
      this->close();
    this->is_whole_ = false;
  }
  int read(uint8_t *into, size_t length) override {
    if (this->socket_ < 0)
      return -1;
    const int count = recv(this->socket_, into, length, 0);
    this->is_whole_ = count == 0;
    return count;
  }
  void close() override {
    if (this->socket_ >= 0)
      ::close(this->socket_);
    this->socket_ = -1;
  }
  bool is_whole() const override { return this->is_whole_; }

 protected:
  std::string url_;
  int socket_{-1};
  bool is_whole_{false};
};

// The OTA partition. It is written like a real flash, which only clears bits.
class Memory : public Flash {
 public:
  Bytes bytes = Bytes(FirmwareStore::SIZE, 0xFF);
  bool is_locked{false};  // by an OTA update
  bool is_claimed{false};
  bool is_broken{false};

  bool claim() override {
    CHECK(!this->is_claimed);
    this->is_claimed = !this->is_locked;
    return this->is_claimed;
  }
  void release() override { this->is_claimed = false; }
  const uint8_t *data() const override { return this->bytes.data(); }
  bool erase(size_t offset, size_t length) override {
    CHECK(this->is_claimed && offset % 4096 == 0 && length % 4096 == 0 && offset + length <= this->bytes.size());
    std::fill_n(this->bytes.begin() + offset, length, 0xFF);
    return true;
  }
  bool write(size_t offset, const uint8_t *data, size_t length) override {
    CHECK(this->is_claimed && offset % 16 == 0 && length % 16 == 0 && offset + length <= this->bytes.size());
    for (size_t i = 0; i < length; i++)
      this->bytes[offset + i] &= data[i];
    return !this->is_broken;
  }
  Sha256 sha256(const uint8_t *data, size_t length) const override { return sha_of(data, length); }
};

class Fake : public Machine {
 public:
  std::map<Part, std::optional<uint32_t>> versions{{Part::POWER, OLD}, {Part::DISPLAY, OLD}, {Part::PICTURES, OLD}};
  std::vector<Part> installed;
  std::vector<std::string> texts;
  bool is_on{false};
  bool has_power{true};    // the boards answer
  bool has_network{true};
  int fails{0};            // installations that fail and leave the board without a firmware
  bool stores_display{false};  // the next one of the display goes on after a power-up
  bool is_power_stored{false}, is_display_stored{false}, is_started{true};
  Memory *flash{nullptr};
  uint32_t now{0};

  std::optional<uint32_t> version_of(Part part) const override {
    return this->has_power && !(this->is_running_ && this->part_ == part) ? this->versions.at(part) : std::nullopt;
  }
  Readiness readiness_of(Part part) const override {
    if (this->is_running_ || (part != Part::POWER && !this->has_power))
      return Readiness::NOT_YET;
    return this->is_on && part != Part::PICTURES && this->versions.at(part) != 0u ? Readiness::SWITCHED_ON
                                                                                 : Readiness::READY;
  }
  bool may_connect() const override {
    return this->has_network && (!this->is_running_ || this->part_ == Part::PICTURES);
  }
  bool install(Part part, const StoredFile &file, bool is_resumed) override {
    CHECK(!this->is_running_ && this->flash->is_claimed);
    CHECK((is_resumed && part == Part::DISPLAY) || this->readiness_of(part) == Readiness::READY);
    CHECK(!is_resumed || this->is_due(part));
    CHECK(check_file(part, file.data, file.length) == file.version);
    this->is_started = false;
    this->start_(part, file.version);
    (part == Part::POWER ? this->is_power_stored : this->is_display_stored) = false;
    return true;
  }
  bool install_pictures(PictureSource *source) override {
    CHECK(!this->is_running_ && !this->flash->is_claimed);
    source->open(0, PictureHead::LENGTH);
    Bytes head;
    for (int i = 0; i < 100 && head.size() < PictureHead::LENGTH; i++) {
      uint8_t bytes[PictureHead::LENGTH];
      const int count = source->read(bytes, sizeof(bytes) - head.size());
      if (count > 0)
        head.insert(head.end(), bytes, bytes + count);
    }
    source->close();
    PictureHead parsed;
    CHECK(PictureHead::parse(head, parsed));
    this->start_(Part::PICTURES, parsed.version);
    return true;
  }
  bool is_busy(Part part) const override { return this->is_running_ && this->part_ == part; }
  float progress_of(Part) const override { return (this->now - this->since_) / 100.0f; }
  Stage ending_of(Part) const override { return this->ending_; }
  const char *power_error() const override { return "no power"; }
  bool is_stored(Part part) const override {
    return part == Part::POWER ? this->is_power_stored : this->is_display_stored;
  }
  // Only after a power-up.
  bool is_due(Part part) const override { return !this->is_running_ && this->is_stored(part) && this->is_started; }
  void store(Part part) override {
    this->is_power_stored |= part == Part::POWER;
    this->is_started = false;
    this->tell("turn the machine off");
  }
  void tell(const std::string &text) override { this->texts.push_back(text); }

  // An installation takes 10 s.
  void run(uint32_t now) {
    this->now = now;
    if (!this->is_running_ || now - this->since_ < 10000)
      return;
    this->is_running_ = false;
    this->installed.push_back(this->part_);
    if (this->part_ == Part::DISPLAY && this->stores_display) {
      this->stores_display = false;
      this->is_display_stored = true;
      return;
    }
    const bool has_failed = this->fails > 0;
    this->fails -= has_failed ? 1 : 0;
    this->ending_ = has_failed ? Stage::FAILED : Stage::DONE;
    if (!has_failed)
      this->versions[this->part_] = this->version_;
    else if (this->part_ != Part::PICTURES)
      this->versions[this->part_] = 0;
  }
  void stop() { this->is_running_ = false; }
  bool has_told(const std::string &text) const {
    return std::any_of(this->texts.begin(), this->texts.end(),
                       [&text](const std::string &each) { return each.find(text) != std::string::npos; });
  }

 protected:
  void start_(Part part, uint32_t version) {
    this->is_running_ = true;
    this->ending_ = Stage::NONE;
    this->part_ = part;
    this->version_ = version;
    this->since_ = this->now;
  }
  Part part_{Part::POWER};
  uint32_t version_{0};
  uint32_t since_{0};
  bool is_running_{false};
  Stage ending_{Stage::NONE};
};

struct Setup {
  Web web;
  Memory flash;
  Fake machine;
  std::optional<Updater> updater;
  uint32_t now{0xFFFFF000};  // millis() wraps
  uint32_t order{0};         // in the preferences
  float progress{0};

  explicit Setup(uint32_t version = NEW, int protocol = PROTOCOL_VERSION) {
    this->machine.flash = &this->flash;
    this->publish(version, protocol);
    this->start();
  }
  void publish(uint32_t version, int protocol = PROTOCOL_VERSION) {
    const std::string text = DisplayInstaller::version_text(version);
    const std::string folder = "https://test/coffee/ecam452/" + text + "/";
    Bytes pictures{'E', 'C', 'P', 'U', 0, byte_of(version, 1), byte_of(version, 0), 0, 8, 0, 0, 0, 0, 0, 0, 0};
    std::string json = "{\"format\":1,\"version\":\"" + text + "\",\"protocol\":" + std::to_string(protocol) +
                       ",\"release\":\"https://test/release\",\"more\":[1],\"files\":{";
    const std::pair<const char *, Bytes> files[] = {{"power", firmware_file(Part::POWER, version, 120000)},
                                                    {"display", firmware_file(Part::DISPLAY, version, 94800)},
                                                    {"pictures", pictures}};
    for (const auto &[name, file] : files) {
      json += std::string(name == files[0].first ? "" : ",") + "\"" + name + "\":{\"url\":\"" + text + "/" + name +
              ".update\",\"size\":" + std::to_string(file.size()) + ",\"sha256\":\"" + hex_of(file) + "\"}";
      this->web.files[folder + name + ".update"] = file;
    }
    this->web.put(URL, json + "}}");
  }
  static std::string url_of(const char *name) {
    return std::string("https://test/coffee/ecam452/0.5.0/") + name + ".update";
  }
  int opened(const char *name) { return this->web.opened[url_of(name)]; }

  void start() {
    this->flash.is_claimed = false;
    this->updater.emplace(this->machine, this->web, this->flash);
    this->updater->set_url(URL.c_str());
    this->updater->begin(this->order, this->now);
  }
  // The plug is pulled, which restarts the boards and the ESP32.
  void replug() {
    this->machine.stop();
    this->machine.is_started = true;
    this->machine.is_on = false;
    this->start();
  }
  void step() {
    this->now += 10;
    this->machine.run(this->now);
    this->updater->loop(this->now);
    this->order = this->updater->order();
    if (this->updater->is_running()) {
      CHECK(this->updater->progress() >= this->progress || this->updater->progress() == 0);
      this->progress = this->updater->progress();
    } else {
      this->progress = 0;
    }
  }
  void run(uint32_t time) {
    for (uint32_t i = 0; i < time; i += 10)
      this->step();
  }
  // Runs until an installation has begun and lasts for 5 s.
  void run_into(size_t count, Part part) {
    for (int i = 0; i < 60000 && !(this->machine.installed.size() == count && this->machine.is_busy(part)); i++)
      this->step();
    CHECK(this->machine.is_busy(part));
    this->run(5000);
  }
  bool has_all(uint32_t version = NEW) const {
    return this->machine.versions.at(Part::POWER) == version && this->machine.versions.at(Part::DISPLAY) == version &&
           this->machine.versions.at(Part::PICTURES) == version;
  }
  bool is_idle() const { return !this->updater->is_running() && this->order == 0 && !this->flash.is_claimed; }
};
using Parts = std::vector<Part>;

static void test_release() {
  scenario = "release";
  const std::string sha(64, 'a');
  const auto file = [&sha](const std::string &url, const std::string &size) {
    return "{\"url\":\"" + url + "\",\"size\":" + size + ",\"sha256\":\"" + sha + "\"}";
  };
  const auto json = [](const std::string &head, const std::string &power, const std::string &display) {
    return "{" + head + ",\"release\":\"https://test/r\",\"files\":{\"power\":" + power + ",\"display\":" + display +
           ",\"pictures\":{\"url\":\"https://other/p\",\"size\":5000000,\"sha256\":\"" + std::string(64, 'B') + "\"}}}";
  };
  const std::string head = "\"format\":1,\"version\":\"1.2.3\",\"protocol\":1";
  const std::string good = file("1.2.3/a", "1000");
  Release release;
  CHECK(Release::parse(json(head, good, file("/b", "2000")), "https://test/x/firmware.json?a=/b", release));
  CHECK(release.is_known && release.version == 0x010203 && release.page == "https://test/r");
  CHECK(release.file(Part::POWER).url == "https://test/x/1.2.3/a" && release.file(Part::POWER).size == 1000);
  CHECK(release.file(Part::DISPLAY).url == "https://test/b" && release.file(Part::DISPLAY).sha256[31] == 0xAA);
  CHECK(release.file(Part::PICTURES).url == "https://other/p" && release.file(Part::PICTURES).sha256[0] == 0xBB);
  CHECK(resolve_url("http://test", "a") == "http://test/a");

  CHECK(Release::parse(json("\"format\":1,\"version\":\"2.0.0\",\"protocol\":2", good, good), URL, release));
  CHECK(!release.is_known && release.version == 0x020000);
  CHECK(Release::parse("{\"format\":2,\"version\":\"3.0.0\"}", URL, release));
  CHECK(!release.is_known && release.version == 0x030000);

  for (const std::string &bad : {
           std::string(), std::string("<html>"), std::string("[]"), std::string("{\"format\":1}"),
           json(head, good, good).substr(0, 200), json("\"format\":1,\"version\":\"x\",\"protocol\":1", good, good),
           json("\"format\":1,\"version\":\"1.2.3\"", good, good), json(head, good, "null"),
           json(head, good, file("b", "98305")), json(head, file("a", "126985"), good), json(head, file("a", "0"), good),
           json(head, file("a", "-1"), good), json(head, file("", "1000"), good),
           json(head, good, "{\"url\":\"b\",\"size\":10,\"sha256\":\"12\"}"),
       })
    CHECK(!Release::parse(bad, URL, release) && !release.is_known);
}

static void test_store() {
  scenario = "store";
  Memory flash;
  FirmwareStore store(flash);
  const Bytes power = firmware_file(Part::POWER, NEW, 124 * 1024 - 8);
  const Bytes display = firmware_file(Part::DISPLAY, NEW, 96 * 1024 - 16);
  const auto put = [&store](Part part, const Bytes &file, const Bytes &wanted) {
    return store.begin(part, NEW, wanted.size(), sha_of(wanted.data(), wanted.size())) &&
           store.add(file.data(), file.size()) && store.finish();
  };
  CHECK(!put(Part::POWER, power, power));
  CHECK(store.claim() && store.find(Part::POWER).data == nullptr);
  CHECK(put(Part::POWER, power, power) && put(Part::DISPLAY, display, display));
  const StoredFile &file = store.find(Part::POWER);
  CHECK(file.length == power.size() && std::equal(power.begin(), power.end(), file.data) && file.version == NEW);

  // Another claim finds them, as after a restart.
  FirmwareStore next(flash);
  store.release();
  CHECK(next.claim() && next.find(Part::POWER).data != nullptr && next.find(Part::DISPLAY).length == display.size());
  next.release();

  // Another content is found out.
  Bytes damaged = display;
  damaged[5000] ^= 1;
  CHECK(store.claim() && !put(Part::DISPLAY, damaged, display));
  CHECK(store.find(Part::DISPLAY).data == nullptr && store.find(Part::POWER).data != nullptr);
  // A valid SHA-256 does not help a file with a wrong checksum, or one for the other board.
  CHECK(!put(Part::DISPLAY, damaged, damaged) && !put(Part::DISPLAY, power, power));
  store.release();
  flash.bytes[20000] ^= 1;
  CHECK(store.claim() && store.find(Part::POWER).data == nullptr);
}

static void test_all() {
  scenario = "all parts";
  Setup setup;
  setup.run(MINUTE);
  CHECK(setup.updater->is_offered() && setup.updater->installed() == "0.4.0" && setup.machine.installed.empty());
  setup.updater->install(false, setup.now);
  setup.run_into(0, Part::POWER);
  CHECK(setup.updater->is_running() && setup.opened("display") == 1);
  setup.run_into(1, Part::DISPLAY);
  CHECK(setup.updater->installed() == "0.5.0 (display 0.4.0, pictures 0.4.0)");
  setup.run(MINUTE);
  CHECK(setup.has_all() && setup.is_idle() && !setup.updater->is_offered());
  CHECK(setup.machine.installed == Parts({Part::POWER, Part::DISPLAY, Part::PICTURES}));
  CHECK(setup.opened("power") == 1 && setup.opened("display") == 1);

  // The next look comes by itself.
  setup.publish(0x000501);
  setup.run(6 * 60 * MINUTE + MINUTE);
  CHECK(setup.updater->is_offered());
}

static void test_skip() {
  scenario = "only the pictures";
  Setup setup;
  setup.machine.versions = {{Part::POWER, NEW}, {Part::DISPLAY, NEW}, {Part::PICTURES, 0}};
  setup.machine.is_on = true;
  setup.run(MINUTE);
  CHECK(setup.updater->installed() == "0.5.0 (pictures none)");
  setup.updater->install(false, setup.now);
  setup.run(MINUTE);
  CHECK(setup.has_all() && setup.machine.installed == Parts({Part::PICTURES}) && setup.opened("power") == 0);

  scenario = "repair of the pictures";
  setup.updater->repair_pictures(setup.now);
  setup.run(MINUTE);
  CHECK(setup.machine.installed.size() == 2 && setup.is_idle());

  scenario = "newer versions";
  setup.machine.versions = {{Part::POWER, 0x000600}, {Part::DISPLAY, 0x000600}, {Part::PICTURES, 0x000400}};
  setup.run(1000);
  CHECK(!setup.updater->is_offered());
  setup.updater->install(false, setup.now);
  setup.run(MINUTE);
  CHECK(setup.machine.installed.size() == 2);
  setup.machine.is_on = false;
  setup.updater->install(true, setup.now);
  setup.run(MINUTE);
  CHECK(setup.has_all());
}

static void test_wait() {
  scenario = "machine on";
  Setup setup;
  setup.machine.is_on = true;
  setup.run(MINUTE);
  setup.updater->install(false, setup.now);
  setup.run(10 * MINUTE);
  CHECK(setup.machine.installed.empty() && setup.machine.texts.size() == 1 && !setup.flash.is_claimed);
  CHECK(setup.opened("power") == 1 && setup.opened("display") == 1 && !setup.updater->is_running());

  // An OTA update uses the flash meanwhile.
  setup.flash.is_locked = true;
  setup.machine.is_on = false;
  setup.run(MINUTE);
  CHECK(setup.machine.installed.empty());
  std::fill_n(setup.flash.bytes.begin() + 100000, 100000, 0x55);
  setup.flash.is_locked = false;
  setup.run(2 * MINUTE);
  CHECK(setup.has_all() && setup.opened("power") == 2 && setup.opened("display") == 2);

  scenario = "pull the plug of a machine that is on";
  Setup pulled;
  pulled.machine.is_on = true;
  pulled.run(MINUTE);
  pulled.updater->install(false, pulled.now);
  pulled.run(MINUTE);
  pulled.web.is_dead = true;
  pulled.replug();
  pulled.run(1000);
  CHECK(pulled.machine.is_busy(Part::POWER));
  pulled.web.is_dead = false;
  pulled.run(2 * MINUTE);
  CHECK(pulled.has_all() && pulled.opened("power") == 1);
}

static void test_restart() {
  for (const Part part : {Part::POWER, Part::DISPLAY, Part::PICTURES}) {
    scenario = "power loss";
    Setup setup;
    setup.run(MINUTE);
    setup.updater->install(false, setup.now);
    setup.run_into(static_cast<size_t>(part) - 1, part);
    setup.machine.versions[part] = 0;
    setup.web.is_dead = part != Part::PICTURES;
    setup.replug();
    setup.run(12000);
    // The board gets its firmware without the network.
    if (part != Part::PICTURES)
      CHECK(setup.machine.versions[part] == NEW);
    setup.web.is_dead = false;
    setup.run(3 * MINUTE);
    CHECK(setup.has_all() && setup.is_idle());
    CHECK(setup.machine.installed == Parts({Part::POWER, Part::DISPLAY, Part::PICTURES}));
    CHECK(setup.opened("power") == 1 && setup.opened("display") == 1);
  }

  scenario = "power loss while it loads";
  Setup loading;
  loading.run(MINUTE);
  loading.updater->install(false, loading.now);
  while (loading.opened("display") == 0)
    loading.step();
  loading.run(300);
  CHECK(loading.machine.installed.empty());
  loading.replug();
  loading.run(3 * MINUTE);
  CHECK(loading.has_all() && loading.opened("power") == 1 && loading.opened("display") == 2);

  for (const bool has_network : {false, true}) {
    for (const Part part : {Part::POWER, Part::DISPLAY, Part::PICTURES}) {
      scenario = has_network ? "power loss, and a slow provider" : "power loss, and a slow router";
      Setup slow;
      slow.run(MINUTE);
      slow.updater->install(false, slow.now);
      if (part == Part::POWER)
        slow.run(300);
      else
        slow.run_into(static_cast<size_t>(part) - 1, part);
      slow.web.is_dead = true;
      slow.machine.has_network = has_network;
      slow.replug();
      slow.run(has_network ? 3 * MINUTE : 20 * MINUTE);
      CHECK(!slow.machine.has_told("Update failed"));
      slow.web.is_dead = false;
      slow.machine.has_network = true;
      slow.run(3 * MINUTE);
      CHECK(slow.has_all() && slow.is_idle());
    }
  }

  scenario = "restarts without an end";
  Setup endless;
  endless.run(MINUTE);
  endless.updater->install(false, endless.now);
  endless.run(100);
  for (int i = 0; i < 10; i++) {
    endless.replug();
    endless.run(100);
  }
  endless.run(5 * MINUTE);
  CHECK(endless.machine.installed.empty() && endless.is_idle() && endless.machine.has_told("too many restarts"));

  scenario = "display that needs the plug";
  Setup display;
  display.run(MINUTE);
  display.machine.stores_display = true;
  display.updater->install(false, display.now);
  display.run(5 * MINUTE);
  CHECK(display.machine.installed == Parts({Part::POWER, Part::DISPLAY}) && !display.updater->is_running());
  CHECK(!display.flash.is_claimed);
  display.replug();
  display.machine.is_on = true;
  display.run(3 * MINUTE);
  CHECK(display.has_all() && display.opened("display") == 1);

  scenario = "display that needs the plug, without its file";
  Setup lost;
  lost.run(MINUTE);
  lost.machine.stores_display = true;
  lost.updater->install(false, lost.now);
  lost.run(5 * MINUTE);
  std::fill(lost.flash.bytes.begin(), lost.flash.bytes.end(), 0xFF);
  lost.replug();
  lost.run(3 * MINUTE);
  CHECK(lost.has_all() && lost.opened("display") == 2);
}

static void test_network() {
  scenario = "lost connections";
  Setup setup;
  setup.run(MINUTE);
  setup.web.breaks = 3;
  setup.updater->install(false, setup.now);
  setup.run(3 * MINUTE);
  CHECK(setup.has_all() && setup.opened("power") == 4);

  scenario = "silent server";
  Setup silent;
  silent.run(MINUTE);
  silent.updater->install(false, silent.now);
  while (silent.opened("power") == 0)
    silent.step();
  silent.web.is_silent = true;
  silent.run(MINUTE);
  CHECK(silent.machine.installed.empty());
  silent.web.is_silent = false;
  silent.run(4 * MINUTE);
  CHECK(silent.has_all());

  scenario = "dead server";
  Setup dead;
  dead.run(MINUTE);
  dead.web.is_dead = true;
  dead.updater->install(false, dead.now);
  dead.run(20 * MINUTE);
  CHECK(dead.machine.installed.empty() && dead.is_idle() && dead.machine.has_told("Update failed"));

  for (const char *name : {"power", "display"}) {
    scenario = "wrong hash";
    Setup wrong;
    Bytes &file = wrong.web.files[Setup::url_of(name)];
    file[40000] ^= 1;
    wrong.run(MINUTE);
    wrong.updater->install(false, wrong.now);
    wrong.run(MINUTE);
    CHECK(wrong.machine.installed.empty() && wrong.machine.has_told("damaged"));
    file[40000] ^= 1;
    wrong.run(3 * MINUTE);
    CHECK(wrong.has_all());
  }

  scenario = "broken flash";
  Setup broken;
  broken.flash.is_broken = true;
  broken.run(MINUTE);
  broken.updater->install(false, broken.now);
  broken.run(MINUTE);
  CHECK(broken.machine.installed.empty() && broken.is_idle() && broken.machine.has_told("flash of the ESP32"));

  scenario = "new release meanwhile";
  Setup renewed;
  renewed.run(MINUTE);
  renewed.web.files.clear();
  renewed.publish(0x000501);
  renewed.updater->install(false, renewed.now);
  renewed.run(2 * MINUTE);
  CHECK(renewed.has_all(0x000501));
}

static void test_protocol() {
  scenario = "other messages";
  Setup setup(NEW, PROTOCOL_VERSION + 1);
  setup.run(MINUTE);
  CHECK(!setup.updater->is_offered() && setup.updater->release().version == NEW);
  CHECK(setup.updater->notice().find("Update the ESP32") != std::string::npos);
  for (const bool is_forced : {false, true}) {
    setup.machine.texts.clear();
    setup.updater->install(is_forced, setup.now);
    setup.run(MINUTE);
    CHECK(setup.machine.installed.empty() && setup.is_idle() && setup.machine.has_told("Update refused"));
  }
}

static void test_empty() {
  for (const Part part : {Part::POWER, Part::DISPLAY}) {
    scenario = "board without a firmware";
    Setup setup;
    setup.machine.versions[part] = 0;
    setup.machine.versions[Part::PICTURES] = OLD;
    setup.run(2 * MINUTE);
    CHECK(setup.machine.installed == Parts({part}) && setup.machine.versions[part] == NEW);
    CHECK(setup.is_idle() && setup.updater->is_offered());

    // The stored file needs no network.
    scenario = "board without a firmware and without a network";
    setup.web.is_dead = true;
    setup.machine.versions[part] = 0;
    setup.replug();
    setup.run(12000);
    CHECK(setup.machine.versions[part] == NEW);

    scenario = "board that loses each firmware";
    setup.machine.installed.clear();
    setup.replug();
    setup.machine.versions[part] = 0;
    setup.machine.fails = 100;
    setup.run(60 * MINUTE);
    CHECK(setup.machine.installed.size() == 3 && setup.is_idle());

    scenario = "board without a firmware and a dead server";
    Setup dead;
    dead.web.is_dead = true;
    dead.machine.versions[part] = 0;
    dead.run(30 * MINUTE);
    CHECK(dead.machine.installed.empty());
    dead.web.is_dead = false;
    dead.run(2 * MINUTE);
    CHECK(dead.machine.versions[part] == NEW);

    scenario = "board without a firmware and a release for another ESP32";
    Setup other(NEW, PROTOCOL_VERSION + 1);
    other.machine.versions[part] = 0;
    other.run(60 * MINUTE);
    CHECK(other.web.opened[URL] <= 8 && other.machine.texts.size() <= 16 && other.machine.installed.empty());
    other.publish(NEW);
    other.run(12 * MINUTE);
    CHECK(other.machine.versions[part] == NEW);

    scenario = "board without a firmware and a broken flash";
    Setup broken;
    broken.flash.is_broken = true;
    broken.machine.versions[part] = 0;
    broken.run(60 * MINUTE);
    CHECK(broken.web.opened[URL] <= 8 && broken.opened(part == Part::POWER ? "power" : "display") <= 7);

    scenario = "board without a firmware and a damaged file";
    Setup damaged;
    Bytes &file = damaged.web.files[Setup::url_of(part == Part::POWER ? "power" : "display")];
    file[40000] ^= 1;
    damaged.machine.versions[part] = 0;
    damaged.run(60 * MINUTE);
    CHECK(damaged.opened(part == Part::POWER ? "power" : "display") <= 7 && damaged.machine.installed.empty());
    file[40000] ^= 1;
    damaged.run(12 * MINUTE);
    CHECK(damaged.machine.versions[part] == NEW);
  }

  scenario = "two boards without a firmware";
  Setup both;
  both.machine.versions = {{Part::POWER, 0}, {Part::DISPLAY, 0}, {Part::PICTURES, 0}};
  both.run(3 * MINUTE);
  CHECK(both.machine.installed == Parts({Part::POWER, Part::DISPLAY}));
}

static void test_silent() {
  scenario = "silent machine";
  Setup setup;
  setup.machine.has_power = false;
  setup.run(2 * MINUTE);
  CHECK(setup.updater->installed() == "unknown" && setup.updater->is_offered());
  setup.updater->install(false, setup.now);
  setup.run_into(0, Part::POWER);
  setup.machine.has_power = true;
  setup.run(2 * MINUTE);
  CHECK(setup.has_all());

  scenario = "installation that fails";
  Setup failed;
  failed.run(MINUTE);
  failed.machine.fails = 1;
  failed.updater->install(false, failed.now);
  failed.run(30000);
  // The board gets its firmware again, and the rest waits for the user.
  CHECK(failed.machine.has_told("no power") && failed.machine.versions[Part::POWER] == NEW);
  CHECK(failed.machine.versions[Part::DISPLAY] == OLD && failed.updater->is_offered());
  failed.updater->install(false, failed.now);
  failed.run(MINUTE);
  CHECK(failed.has_all());
}

// Loads and installs a release from a server.
static void test_server(const char *url) {
  scenario = url;
  Memory flash;
  Fake machine;
  machine.flash = &flash;
  machine.versions = {{Part::POWER, 0x000001}, {Part::DISPLAY, 0x000001}, {Part::PICTURES, 0}};
  Socket server;
  Updater updater(machine, server, flash);
  updater.set_url(url);
  updater.begin(0, 0);
  updater.check(0);
  uint32_t now = 0;
  const auto run = [&](uint32_t time) {
    for (const uint32_t end = now + time; now < end; now += 10) {
      machine.run(now);
      updater.loop(now);
    }
  };
  run(1000);
  CHECK(updater.is_offered());
  updater.install(false, now);
  run(2 * MINUTE);
  CHECK(machine.installed == Parts({Part::POWER, Part::DISPLAY, Part::PICTURES}) && !updater.is_running());
  std::printf("%s\n", updater.installed().c_str());
}

int main(int argc, char **argv) {
  test_release();
  test_store();
  test_all();
  test_skip();
  test_wait();
  test_restart();
  test_network();
  test_protocol();
  test_empty();
  test_silent();
  for (int i = 1; i < argc; i++)
    test_server(argv[i]);
  if (failures != 0) {
    std::printf("%d checks failed\n", failures);
    return EXIT_FAILURE;
  }
  std::printf("ok\n");
  return EXIT_SUCCESS;
}
