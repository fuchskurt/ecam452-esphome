# ecam452-esphome

Custom ESPHome firmware for the De'Longhi Eletta Explore ECAM452 coffee machine.

It replaces the factory AY008ESP1 (ESP32-WROVER-B) WiFi module with an ESP32-C6
and gives you full local Home Assistant control over UART, with no cloud account
and no De'Longhi app required. You can brew any drink, read the machine state,
edit recipes, manage profiles and watch the maintenance counters straight from
Home Assistant.

The protocol notes behind this firmware live in [PROTOCOL.md](PROTOCOL.md).

## Hardware

- Target board: ESP32-C6 (for example the ESP32-C6-Zero or esp32-c6-devkitc-1)
- Connector: J1A, a precision machine-pin female socket, 2.54 mm pitch, 8 pin
- Link: UART 115200 8N1, framed with a CRC16/AUG-CCITT checksum

### Wiring

The machine's main board exposes eight pins under the WiFi module. Only five of
them matter:

| J1A pin | Signal   | ESP32-C6               | Notes                                |
| ------- | -------- | ---------------------- | ------------------------------------ |
| 1       | IO0      | leave unconnected      |                                      |
| 2       | IO2      | leave unconnected      |                                      |
| 3       | IO15     | leave unconnected      |                                      |
| 4       | 3.3V     | 3V3                    |                                      |
| 5       | STM32 TX | GP2 (UART RX)          | 100 ohm series resistor on the board |
| 6       | STM32 RX | GP3 (UART TX)          | 100 ohm series resistor on the board |
| 7       | EN-Pin   | GP14 (input, pulldown) | TFT WLAN-disable request             |
| 8       | GND      | GND                    |                                      |

The three pins are set as substitutions in your device YAML (`uart_tx_pin`,
`uart_rx_pin`, `wlan_disable_pin`) and feed the `uart:` block and the `ecam452:`
component config in `ecam452_base.yaml`.

## Usage

Copy `ecam452.yaml` into the device config, adjust the
substitutions, the `esp32:` block and the network blocks, then flash. All the
entities and logic live in `ecam452_base.yaml`, which `ecam452.yaml` pulls in as a
package.

## Entities

Home Assistant groups these into the device's Controls, Configuration and
Diagnostic sections. The names use a `Group: Name` prefix so related entities sit
next to each other.

**Controls**

- Power (toggle) and Cancel Brew.
- One button per drink, named by category so they cluster: `Carafe:`,
  `Coffee:`, `Hot Milk:`, `Cold Milk:`, `Water:`.
- Status: Brew Progress, Machine State, Attached Accessory, Water Level, Machine
  Warnings, Favorite Drinks, plus Brewing, Ready to Brew and Grounds Container
  Full.
- Maintenance levels: Descale Level, Filter Level, Grounds Container Level.

**Configuration**

- `Machine:` Coffee Temperature, Auto-Off, Water Hardness, Energy Saving, Beep,
  PIN.
- `User Profile:` Active (the TFT user, with names read from the machine), Create
  New.
- `BeanAdapt:` Active Profile (names read live, follows switches made on the
  TFT), Roast, Taste, Grind Setting, Create New, Rename Selected, plus the
  Delete Selected button.
- `Recipe:` Drink, Volume, Intensity, Write, Reset. Picking a drink reads its
  stored recipe back from the machine, so Volume and Intensity show the real
  values.

**Diagnostic**

- Lifetime counters (coffee, espresso, latte, cappuccino, hot water, tea, pump
  operations, filter replacements and descale cycles), Total Water Pumped in
  litres (with the `water` device class, so it can feed the Home Assistant
  water dashboard), per-beverage water, milk frothing time, on-time in hours,
  drinks since descale, a second independent Grounds Bin Counter Level
  percentage (full at ~452), BeanAdapt recommended grind, Machine Serial and
  WiFi State (TFT). Raw counters that only duplicate a percentage, static
  service thresholds and the machine's internal descale-calc accumulators are
  not exposed; undecoded UART frames are logged (once per prop code) instead of
  being published as an entity.

Milk, iced and water drinks are gated in firmware. A button press is ignored, and
logged, unless the matching carafe or dispenser is attached. Brews are also
blocked when the grounds bin is full, the water tank is missing or the water is
empty.

The component exposes a few advanced calls (`write_beanadapt`,
`calibrate_beanadapt`, `create_profile`, `delete_profile`, `read_recipe`,
`read_beanadapt`, `write_favorites`, `brew`) that you can drive from your own
lambdas via `id(ecam)` if you want more than the built-in entities. The
monitor problem flags that are folded into the "Machine Warnings" text sensor
(`tank_missing`,
`water_empty`, `water_above_mark`, `grounds_alert`, `milk_clean`) can also be
exposed as individual binary sensors by adding them to the
`binary_sensor: - platform: ecam452` block.

### Hiding drink buttons when the accessory is missing

The firmware already refuses a milk, iced or water drink unless the matching
carafe or dispenser is on the port. Home Assistant cannot grey out a button at
runtime, so to also hide the buttons on a dashboard use a conditional card driven
by the `Attached Accessory` text sensor. Its values are `None`, `Water Spout`,
`Hot Milk Carafe`, `Hot Milk Carafe (Cleaning)`, `Cold Milk Carafe` and
`Cold Milk Carafe (Cleaning)`:

```yaml
type: conditional
conditions:
  - entity: sensor.ecam452_attached_accessory
    state: "Hot Milk Carafe"
card:
  type: entities
  title: Hot Milk Drinks
  entities:
    - button.ecam452_hot_milk_cappuccino
    - button.ecam452_hot_milk_latte_macchiato
    - button.ecam452_hot_milk_flat_white
    - button.ecam452_hot_milk_hot_milk
```

Repeat with `Cold Milk Carafe` for the iced drinks and `Water Spout` for hot
water, tea and americano. Adjust the entity IDs to match your device name.

## Repository layout

```
ecam452-esphome/
  components/
    ecam452/
      __init__.py            Hub component (uart, wlan_disable_pin)
      sensor.py              Entity platforms: each declares its entities in
      binary_sensor.py       YAML and wires them to the hub via codegen
      text_sensor.py
      select.py
      switch.py
      number.py
      button.py              One entry per drink (`drink:`) or action (`action:`)
      text.py
      ecam452.h / .cpp       C++ hub (protocol, framing, polling, dispatch)
      ecam452_entities.h/.cpp Select/switch/button/number/text subclasses
  ecam452_base.yaml    ESPHome package (hardware plus all entities)
  ecam452.yaml         Deployable device config (includes the base package)
  README.md
  PROTOCOL.md
```

## Protocol

See [PROTOCOL.md](PROTOCOL.md) for the reverse-engineered UART protocol as it is
implemented here: the frame and
CRC format, the brew sequence, the monitor packet, the keep-alive and WLAN
handshake, settings, telemetry and the profile and recipe commands.

## License

Copyright 2026 Kurt Fuchs

Licensed under the Apache License, Version 2.0 (the "License");
you may not use this file except in compliance with the License.
You may obtain a copy of the License at

    http://www.apache.org/licenses/LICENSE-2.0

Unless required by applicable law or agreed to in writing, software
distributed under the License is distributed on an "AS IS" BASIS,
WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
See the License for the specific language governing permissions and
limitations under the License.
