// Test of packet.h on a PC. The fixed bytes are those of the test in the firmware of the power board.
//
//   g++ -std=c++17 -Wall -Wextra -Icomponents/ecam452 tests/packet_test.cpp -o packet_test && ./packet_test

#include <cstdio>
#include <cstdlib>
#include <vector>

#include "packet.h"

using namespace esphome::ecam452;

static int failures = 0;

#define CHECK(condition) \
  do { \
    if (!(condition)) { \
      std::printf("%s:%d: %s\n", __FILE__, __LINE__, #condition); \
      failures++; \
    } \
  } while (false)

static int feed(PacketParser &parser, const std::vector<uint8_t> &bytes, Packet &last) {
  int count = 0;
  for (const uint8_t byte : bytes)
    count += parser.receive(byte, last) ? 1 : 0;
  return count;
}

int main() {
  const std::vector<uint8_t> fixed{0, 2, 1, 3, 1, 2, 5, 0x99, 0xEE, 0x37, 0xAF, 0};
  CHECK(encode_packet({1, 0, {1, 2, 0}}) == fixed);

  const std::vector<std::vector<uint8_t>> contents{
      {}, {0}, {0, 0, 0}, {1, 0, 2}, std::vector<uint8_t>(CONTENT_MAX, 7), std::vector<uint8_t>(CONTENT_MAX, 0)};
  PacketParser parser;
  Packet packet;
  for (const auto &content : contents) {
    CHECK(feed(parser, encode_packet({4, 200, content}), packet) == 1);
    CHECK(packet.kind == 4 && packet.tag == 200 && packet.content == content);
  }

  const std::vector<uint8_t> good = encode_packet({4, 9, {1, 0, 3}});
  for (size_t place = 1; place + 1 < good.size(); place++) {
    for (int bit = 0; bit < 8; bit++) {
      std::vector<uint8_t> damaged = good;
      damaged[place] ^= 1 << bit;
      PacketParser other;
      CHECK(feed(other, damaged, packet) == 0);
      CHECK(feed(other, good, packet) == 1);
    }
  }
  // Noise without an end costs nothing but itself.
  CHECK(feed(parser, std::vector<uint8_t>(1000, 1), packet) == 0);
  CHECK(feed(parser, good, packet) == 1);

  if (failures != 0) {
    std::printf("%d checks failed\n", failures);
    return EXIT_FAILURE;
  }
  std::printf("ok\n");
  return EXIT_SUCCESS;
}
