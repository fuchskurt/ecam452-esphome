# ecam452-esphome

ESPHome firmware for the De'Longhi Eletta Explore ECAM452 coffee machine.

An ESP32-C6 replaces the factory AY008ESP1 (ESP32-WROVER-B) WiFi module and talks
to the machine's STM32 over UART. Everything runs locally in Home Assistant, with
no cloud account or De'Longhi app: brew any drink, read the machine state, edit
recipes, manage profiles and track the maintenance counters.

The UART protocol is documented in [PROTOCOL.md](PROTOCOL.md).

## Hardware

- Board: ESP32-C6 (e.g. ESP32-C6-Zero or esp32-c6-devkitc-1)
- Connector: J1A, 8-pin machine-pin socket, 2.54 mm pitch
- Link: UART 115200 8N1 at 3.3 V

| J1A pin | Signal   | ESP32-C6                 | Notes                          |
| ------- | -------- | ------------------------ | ------------------------------ |
| 1       | IO0      | not connected            |                                |
| 2       | IO2      | not connected            |                                |
| 3       | IO15     | not connected            |                                |
| 4       | 3.3V     | 3V3                      |                                |
| 5       | STM32 TX | GPIO2 (UART RX)          | 100 Ω series resistor on board |
| 6       | STM32 RX | GPIO3 (UART TX)          | 100 Ω series resistor on board |
| 7       | EN-Pin   | GPIO14 (input, pulldown) | TFT WLAN-disable request       |
| 8       | GND      | GND                      |                                |

The pins are set by the `uart_tx_pin`, `uart_rx_pin` and `wlan_disable_pin`
substitutions.

## Usage

Copy `ecam452.yaml` into your ESPHome dashboard, adjust the substitutions, the
`esp32:` block and the network blocks, then flash:

```bash
esphome run ecam452.yaml
```

It pulls in `ecam452_base.yaml` (all entities) and the `ecam452` component from
this repository, so nothing else needs to be copied. Add these keys to your
`secrets.yaml`:

```yaml
wifi_ssid: "your-network"
wifi_password: "your-password"
ecam452_enc_key: "base64-api-key"
ecam452_ota_password: "your-ota-password"
```

## Entities

Names use a `Group: Name` prefix so related entities sort together.

**Controls**

- Power (toggle) and Cancel Brew.
- One button per drink, grouped as `Carafe:`, `Coffee:`, `Hot Milk:`,
  `Cold Milk:` and `Water:`.
- Status: Brew Progress, Machine State, Attached Accessory, Water Level, Machine
  Warnings, Favorite Drinks, Brewing, Ready to Brew, Grounds Container Full.
- Levels: Descale Level, Filter Level, Grounds Container Level.

**Configuration**

- `Machine:` Coffee Temperature, Auto-Off, Water Hardness, Energy Saving, Beep, PIN.
- `User Profile:` Active, Create New. Names are read from the machine.
- `BeanAdapt:` Active Profile, Roast, Taste, Grind Setting, Create New, Rename
  Selected, Delete Selected. Profile names are read from the machine and the
  active profile follows switches made on the TFT.
- `Recipe:` Drink, Volume, Intensity, Write, Reset. Selecting a drink loads its
  stored volume and intensity.

**Diagnostic**

- Lifetime counters: coffee, espresso, latte, cappuccino, hot water, tea, pump
  operations, filter replacements, descale cycles.
- Total Water Pumped in litres (`water` device class, usable in the Home
  Assistant water dashboard), per-beverage water, milk frothing time, on-time,
  drinks since descale, Grounds Bin Counter Level, BeanAdapt recommended grind,
  Machine Serial, WiFi State (TFT).

Undecoded UART frames are logged once per prop code.

### Brew interlocks

A drink is refused (and the reason logged) when the water tank is missing, the
water is empty, the grounds container is full, or the drink needs an accessory
that is not attached: hot milk drinks need the hot milk carafe, iced drinks and
the `Carafe:` latte/cappuccino drinks the cold milk carafe, and hot water, tea
and americano the water spout. Hot milk drinks are also refused while the milk
carafe needs cleaning.

### Advanced

Machine Warnings summarises tank missing, water empty, grounds container full
and clean milk carafe. The `binary_sensor:` platform block also accepts
`tank_missing`, `water_empty`, `milk_clean`, `grounds_alert` and
`water_above_mark` as separate entities; the last two are not part of Machine
Warnings.

The hub (`id(ecam)`) also exposes calls for your own lambdas, e.g. `brew`,
`read_recipe`, `write_favorites`, `read_beanadapt`, `write_beanadapt`,
`calibrate_beanadapt`, `create_profile` and `delete_profile`. See
[`ecam452.h`](components/ecam452/ecam452.h).

### Hiding drink buttons without the accessory

Home Assistant cannot disable a button at runtime, but a conditional card on the
`Attached Accessory` sensor can hide them. Its values are `None`, `Water Spout`,
`Hot Milk Carafe`, `Hot Milk Carafe (Cleaning)`, `Cold Milk Carafe` and
`Cold Milk Carafe (Cleaning)`.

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
components/ecam452/
  __init__.py              hub config (uart, wlan_disable_pin)
  *.py                     entity platforms (sensor, select, button, ...)
  ecam452.h / .cpp         hub: UART I/O, polling, brewing, machine state
  ecam452_profiles.cpp     recipes, user profiles, favourites, BeanAdapt
  ecam452_protocol.h/.cpp  framing, CRC, brew table, packet decoding
  ecam452_entities.h/.cpp  select / switch / button / number / text classes
ecam452_base.yaml          ESPHome package with all entities
ecam452.yaml               device config to copy
```

## License

[Apache License 2.0](LICENSE).
