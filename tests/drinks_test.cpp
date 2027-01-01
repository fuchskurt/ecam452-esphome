// Test of drinks.h on a PC against the limits of the power board, see docs/protocol.md of the firmware.
//
//   g++ -std=c++17 -Wall -Wextra -Icomponents/ecam452 tests/drinks_test.cpp -o drinks_test
//   ./drinks_test
//
// With an argument it prints the drinks with accessory and request, as input for a test of the firmware.

#include <cstdio>
#include <cstdlib>
#include <set>

#include "drinks.h"

using namespace esphome::ecam452;

static int failures = 0;

#define CHECK(condition) \
  do { \
    if (!(condition)) { \
      std::printf("%s:%d: %s: %s\n", __FILE__, __LINE__, drink.name, #condition); \
      failures++; \
    } \
  } while (false)

static bool is_valid(uint8_t number, uint16_t value) {
  switch (number) {
    case 1:
    case 15:
      return value <= 1000;
    case 2:
    case 30:
      return value >= 1 && value <= 6;
    case 8:
    case 12:
    case 39:
      return value <= 1;
    case 9:
      return value >= 30 && value <= 1800;
    case 13:
    case 31:
      return value <= 3;
    case 29:
    case 32:
      return value <= 255;
    case 34:
      return value >= 50 && value <= 140;
    default:
      return false;
  }
}

static void check(const Drink &drink) {
  const std::vector<uint8_t> content = start_content(drink);
  CHECK(content.size() <= 180 && content[0] == drink.code && content[1] == ACTION_START_CHECKED);
  CHECK(drink.code >= 2 && drink.code <= 0x60);
  std::set<uint8_t> seen;
  for (size_t i = 2; i < content.size();) {
    const uint8_t number = content[i++];
    const bool is_long = number == 1 || number == 9 || number == 15;
    CHECK(i + (is_long ? 2 : 1) <= content.size());
    uint16_t value = content[i++];
    if (is_long && i < content.size())
      value = static_cast<uint16_t>(value << 8 | content[i++]);
    CHECK(is_valid(number, value));
    CHECK(seen.insert(number).second);
  }
  const bool has_coffee = drink.coffee > 0, has_milk = drink.milk > 0, has_water = drink.water > 0;
  // The machine makes coffee, water or milk, and coffee with one of the others.
  CHECK(has_coffee || has_milk || has_water);
  CHECK(!(has_milk && has_water));
  CHECK((drink.traits & COFFEE_FIRST) == 0 || (has_coffee && has_milk));
  // Coffee needs a dose and a number of brewings.
  CHECK(seen.count(34) == (has_coffee ? 1u : 0u) && seen.count(30) == (has_coffee ? 1u : 0u));
  CHECK((drink.intensity > 0) == has_coffee);
  CHECK((drink.code >= 0x32 && drink.code <= 0x36) == ((drink.traits & COLD_BREW) != 0));
  CHECK(!has_milk || drink.accessory() == ACC_HOT_MILK || drink.accessory() == ACC_COLD_MILK);
  CHECK((drink.accessory() == ACC_WATER_SPOUT) == (!has_coffee && has_water));
}

int main(int argc, char **) {
  std::set<uint8_t> ids;
  for (const Drink &drink : DRINKS) {
    check(drink);
    CHECK(ids.insert(drink.id).second && find_drink(drink.id) == &drink);
    if (argc > 1) {
      std::printf("%s %u ", drink.name, drink.accessory());
      for (const uint8_t byte : start_content(drink))
        std::printf("%02x", byte);
      std::printf("\n");
    }
  }
  if (failures != 0) {
    std::printf("%d checks failed\n", failures);
    return EXIT_FAILURE;
  }
  if (argc == 1)
    std::printf("ok\n");
  return EXIT_SUCCESS;
}
