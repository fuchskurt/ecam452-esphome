// Test of the state, the values, recipes and names on a PC.
//
//   g++ -std=c++17 -Wall -Wextra -Icomponents/ecam452 tests/protocol_test.cpp components/ecam452/ecam452_protocol.cpp
//     -o protocol_test && ./protocol_test

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "ecam452_protocol.h"
#include "values.h"

using namespace esphome::ecam452;
using Bytes = std::vector<uint8_t>;

static int failures = 0;

#define CHECK(condition) \
  do { \
    if (!(condition)) { \
      std::printf("%s:%d: %s\n", __FILE__, __LINE__, #condition); \
      failures++; \
    } \
  } while (false)

static void test_state() {
  Bytes content{0x01, 8, 5, 42, 4, 2, 0x0B, 0x15, 0x04, 0, 0x10, 0, 0x58, 2, 99, 50, 12, 30, 31};
  for (const uint16_t word : {925, 930, 231, 480, 65, 700, 540, 33, 205, 0, 7, 8}) {
    content.push_back(byte_of(word, 0));
    content.push_back(byte_of(word, 1));
  }
  MachineState state;
  CHECK(content.size() == 43 && parse_state(content, state));
  CHECK(state.is_brewing() && state.is_on() && !state.is_ready() && state.drink == 8 && state.step == STEP_BREW);
  CHECK(state.progress == 42 && state.question == 4 && state.accessory == ACC_HOT_MILK && state.fault == 0x15);
  CHECK(!state.tank_missing && !state.container_missing && state.water_above_mark);
  CHECK(alarm_text(state.alarms, state.container_missing) == "No beans, Descale");
  CHECK(!state.motor && state.pump && state.grinder && state.valve_boiler && !state.valve_outlet);
  CHECK(state.display == DisplayBoard::FIRMWARE && state.heater_level == 99 && state.frequency == 50);
  CHECK(state.flow == 1.2f && state.puck == 30 && state.puck_wanted == 31);
  CHECK(state.boiler == 92.5f && state.target == 93.0f && state.voltage == 231 && state.position == 480);
  CHECK(state.volume == 65 && state.water_left == 700 && state.until_off == 540);
  CHECK(state.coffee == 33 && state.milk == 20.5f && state.water == 0);
  CHECK(state.damaged_display == 7 && state.damaged_module == 8);
  content.push_back(1);  // of a later version
  CHECK(parse_state(content, state));
  content.resize(42);
  CHECK(!parse_state(content, state));
}

static void test_recipes() {
  // A cappuccino of the third profile, large, strong, 85 ml and 27.5 s of milk.
  const Recipe recipe{{8, 2, 2}, 85, 55, 4, 0};
  const Bytes bytes{0x88, 0x12, 85, 55};
  CHECK(recipe.bytes() == bytes && recipe.key.bytes() == Bytes({0x88, 2}));
  Recipe read;
  CHECK(Recipe::parse(bytes.data(), 4, read) && read.bytes() == bytes && read.strength == 4);
  CHECK(!Recipe::parse(bytes.data(), 3, read));
  const Bytes unknown{51, 1, 0, 0};
  CHECK(!Recipe::parse(unknown.data(), 4, read));
  const Recipe tea{{DRINK_TEA, 0, 1}, 0, 30, 0, 3};
  CHECK(tea.bytes() == Bytes({18, 0x61, 0, 30}));
  // A changed recipe belongs to one drink, profile and size.
  CHECK(recipe.key.is_in(le32(bytes.data())));
  CHECK(!Key({8, 2, 1}).is_in(le32(bytes.data())) && !Key({8, 1, 2}).is_in(le32(bytes.data())));
  CHECK(!Key().is_in(0));
  CHECK(has_water(6) && has_water(18) && !has_water(8) && !has_water(1));
}

static void test_names() {
  CHECK((name_values("Jo") == std::array<uint32_t, 4>{0x6F4A, 0, 0, 0}));
  for (const char *name : {"", "J\u00fcrgen", "0123456789abcdef", "\u00e4\u00f6\u00fc\u00c4\u00d6\u00dc\u00df\u00e9"})
    CHECK(name_text(name_values(name)) == name);
  CHECK(name_text(name_values("0123456789abcdefg")) == "0123456789abcdef");
  // No half character at the end.
  CHECK(name_text(name_values("0123456789abcde\u00fc")) == "0123456789abcde");
  CHECK(name_text(name_values("a\n\u0085b\x7f")) == "ab");
  CHECK(serial_text({0x31323334, 0x35363738, 0x39200000, 0, 0}) == "123456789");
}

static void test_values() {
  Values values;
  CHECK(!values.has(VALUE_CHOICES) && values.get(VALUE_CHOICES) == 0);
  const uint16_t last = VALUE_BEANS + SHARE * BEANS - 1;
  CHECK(values.set(last, 7) && values.get(last) == 7 && !values.set(last + 1, 7) && !values.set(6, 7));
  // Each one has a place of its own.
  for (const bool is_read : {false, true}) {
    for (uint32_t number = 0; number < 10000; number++) {
      if (is_read ? values.has(number) : values.set(number, number))
        CHECK(!is_read || values.get(number) == number);
    }
  }
  const std::vector<Value> read = parse_values({0x28, 0x23, 2, 4, 3, 2, 1, 5, 0, 0, 0, 16, 0, 1, 2, 0, 0, 0, 17, 0, 1, 9});
  CHECK(read.size() == 3 && read[0].number == VALUE_CHOICES && read[0].value == 0x01020304);
  CHECK(read[1].number == VALUE_RECIPES && read[1].value == 5 && read[2].number == VALUE_TEMPERATURE);
  CHECK(parse_values({}).empty());
  CHECK(set_content(VALUE_CHOICES, {0x01020304}) == Bytes({0x28, 0x23, 4, 3, 2, 1}));
  CHECK(with_byte(0x01020304, 1, 9) == 0x01020904 && byte_of(0x01020904, 1) == 9);
}

static void test_texts() {
  CHECK(std::string(step_text(0)) == "None" && std::string(step_text(14)) == "Saving");
  CHECK(std::string(step_text(15)) == "Unknown");
  CHECK(alarm_text(0, false) == "OK" && alarm_text(0, true) == "Grounds container missing");
  CHECK(reset_text(0x30) == "Power on" && fault_text(0x29) == "Boiler sensor");
  CHECK(std::string(function_text(Function::READY)) == "idle");
}

int main() {
  test_state();
  test_recipes();
  test_names();
  test_values();
  test_texts();
  if (failures != 0) {
    std::printf("%d checks failed\n", failures);
    return EXIT_FAILURE;
  }
  std::printf("ok\n");
  return EXIT_SUCCESS;
}
