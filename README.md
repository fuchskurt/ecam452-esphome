# ecam452-esphome

ESPHome firmware for the De'Longhi Eletta Explore ECAM452 coffee machine.

An ESP32-C6 replaces the factory AY008ESP1 (ESP32-WROVER-B) WiFi module and talks
to the machine's STM32 over UART. Everything runs locally in Home Assistant, with
no cloud account or De'Longhi app: brew any drink, read the machine state and
track the maintenance counters.

The power board and the display board need [our own firmware](https://github.com/fuchskurt/OpenHAF/tree/main/devices/coffee/ecam452). The UART protocol is documented in
[PROTOCOL.md](PROTOCOL.md).

## Hardware

- Board: ESP32-C6 (e.g. ESP32-C6-Zero or esp32-c6-devkitc-1)
- Connector: J1A, 8-pin machine-pin socket, 2.54 mm pitch
- Link: UART 500000 8N1 at 3.3 V

| J1A pin | Signal   | ESP32-C6                 | Notes                          |
| ------- | -------- | ------------------------ | ------------------------------ |
| 1       | IO0      | not connected            |                                |
| 2       | IO2      | not connected            |                                |
| 3       | IO15     | not connected            |                                |
| 4       | 3.3V     | 3V3                      |                                |
| 5       | STM32 TX | GPIO2 (UART RX)          | 100 Ω series resistor on board |
| 6       | STM32 RX | GPIO3 (UART TX)          | 100 Ω series resistor on board |
| 7       | EN-Pin   | GPIO14 (input, pulldown) | WLAN-disable request           |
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

- Power as a switch, for schedules and voice assistants, and as a button that toggles. Cancel Brew.
- One button per drink, grouped as `Cold Brew:`, `Coffee:`, `Hot Milk:`,
  `Cold Milk:` and `Water:`.
- Status: Brew Progress, Machine State, Attached Accessory, Water Level, Machine
  Warnings, Brewing, Ready to Brew, Grounds Container Full, Descaling Due,
  Filter Used Up, Beans Empty, Machine Fault.
- Brew Phase: grinding, pressing, pre-infusion, extraction, dripping and ejecting.
- Last Request: what became of the last button press, such as a drink that was sent, waits or was refused with the reason. It is
  `None` again after a minute.
- Waiting For You and Waiting For: a program such as the descaling stands still until the user does what the text says.
- Levels: Descale Level, Filter Level, Grounds Container Level.

**Configuration**

- `Machine:` Coffee Temperature, Auto-Off, Water Hardness, Energy Saving, Beep, PIN.
- `User Profile:`, `BeanAdapt:` and `Recipe:` belonged to the factory firmware of the display. They send nothing, and Last Request shows
  `Not available: the display has its own firmware`.

**Diagnostic**

- Boiler: temperature, target, Heater Level, Heater Power, Heater. Below 3 % they show no power: the ready machine keeps its heat with
  short pulses.
- Water: Water Flow, Dispensed Water, Water Left, Pump, Boiler Valve, Outlet Valve.
- Brew unit and grinder: position, motor, Grinder, Puck Thickness and the wanted one, Last Dose in grams, Last Extraction Time.
- Mains Voltage and Frequency, Time Until Off, Last Fault, Reset Cause.
- Lifetime counters: all drinks, coffees with milk, black coffees, each usual drink, iced coffees, cold brews, drinks to go, cups by
  user profile. A drink to go counts as the drink, too.
- Consumption: Total Energy of the boiler in kWh (`energy` device class, usable in the energy dashboard), Total Beans Ground in kg,
  Operating Time, Times Switched On, Water For Rinses.
- Maintenance: filter replacements, descale cycles, drinks with descaling due, milk cleanings, rinses, brew unit cleanings and Coffees
  Since Brew Unit Cleaning.
- Total Water Pumped in litres (`water` device class, usable in the Home
  Assistant water dashboard), water for black coffee, for coffee with milk and for milk steam,
  Grounds Bin Counter Level, Machine Serial, WiFi State (TFT).

The first four groups come from the state of the machine, which arrives with every change and once per second. Only changes are sent to
Home Assistant.

### Drinks

Each drink has fixed amounts, those of the factory with its smallest cup, and a dose by its intensity.
[`drinks.h`](components/ecam452/drinks.h) has the table. Remote control has to be on in the settings of the machine: hold the
key for the favourites at the display for 5 s, until it says that it is allowed. Cancel Brew stops the running drink, also one that was started at the machine.

### Brew interlocks

A drink is refused, with the reason in Last Request, when the machine is busy, the water tank or the
grounds container is missing, the water is empty, the grounds container is full, or the drink needs an accessory
that is not attached: drinks with hot milk need the hot milk carafe, drinks with
cold milk the cold milk carafe, and hot water and tea the water spout. Hot milk drinks are also refused while the milk
carafe needs cleaning.

### Beans

The machine has no sensor for its beans. Beans Empty turns on only when a drink stops because the
puck is too thin. Beans Left is calculated: press Beans Refilled after filling the hopper up, then
the coffee from the grinder is subtracted, as the machine counts it.
Beans Low turns on below 50 g. Set `bean_capacity` to the grams of a full hopper. When a drink stopped without beans, Beans Left is 0 until the next coffee, which counts
as a refill.

The ESP32 reports low beans to the power board, which tells the display board. Its present firmware does not show them.

### Firmware of the power board

The ESP32 can contain the firmware of the power board, `components/ecam452/firmware.update`. "Power Board Firmware" offers it when its
version differs from that in the machine. Without the file it only shows the version:

1. Install the new version of this component on the ESP32 as usual.
2. Turn the machine off and press **Install** at "Power Board Firmware". It takes some seconds. Settings and counters stay.

All loads stay off during the installation. If the plug is pulled meanwhile, the ESP32 begins again when the machine has power, at most
three times by itself and then with **Install**. If the machine does not answer or does not restart, press **Install**, pull the plug
within 30 s and put it in again: the ESP32 remembers the installation, and the loader listens for 4 s.

The power board needs the loader, which a probe writes once. `cargo make ota` in `devices/coffee/ecam452` of OpenHAF writes the file, if both
repositories are beside each other. Another file replaces it with `file: firmware.update` in the `update:` block, next to the YAML file.

### Firmware of the display board

"Display Firmware" shows the version of the display. With a file `components/ecam452/display.update`, or another one with `file:`, the ESP32
also offers and installs it:

```yaml
update:
  - platform: ecam452
    board: display
    name: "Display Firmware"
    file: display.update
```

1. Turn the machine off.
2. Press **Install** at "Display Firmware". It takes less than a minute, and the display stays dark meanwhile. The lights of the four keys
   show the progress from left to right, and all blink while there is no firmware. No drink can be started.

The display has room for one firmware of at most 98288 bytes. The installation erases the old one first, so the display stays dark until the
new one is complete. If the display or the ESP32 restarts meanwhile, the installation begins anew, at most three times. At the end the new
firmware has to run for 10 s. If it crashes, install another one: the loader of the display takes it between two starts.

If Last Request shows `Display update waits: the display does not answer` after 15 s, pull the plug of the machine and put it in again. There is no
hurry: the ESP32 remembers the installation, and goes on with it as soon as the machine has power. If the same text comes back, repeat it.

A display without a firmware gets this one by itself, at most three times after each start of the ESP32. Power board and display are
installed one after the other. The power board has to have the version of the messages that this component knows, so install its firmware first.

### Tests

The packets, the drinks and both installations run on a PC, too:

```bash
g++ -std=c++17 -Wall -Wextra -Icomponents/ecam452 tests/installer_test.cpp -o installer_test
./installer_test components/ecam452/firmware.update
g++ -std=c++17 -Wall -Wextra -Icomponents/ecam452 tests/packet_test.cpp -o packet_test
./packet_test
g++ -std=c++17 -Wall -Wextra -Icomponents/ecam452 tests/display_installer_test.cpp -o display_installer_test
./display_installer_test
g++ -std=c++17 -Wall -Wextra -Icomponents/ecam452 tests/drinks_test.cpp -o drinks_test
./drinks_test
```

### Advanced

Machine Warnings has all alarms of the machine in words. The `binary_sensor:` platform block also
accepts `tank_missing`, `container_missing`, `water_empty`, `milk_clean` and `water_above_mark` as
separate entities.

The hub (`id(ecam)`) also exposes calls for your own lambdas, e.g. `brew`, `cancel`, `power_on` and `power_off`. See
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

Repeat with `Cold Milk Carafe` for the drinks with cold milk and `Water Spout` for hot
water and tea. Adjust the entity IDs to match your device name.

## Repository layout

```
components/ecam452/
  __init__.py              hub config (uart, wlan_disable_pin)
  *.py                     entity platforms (sensor, select, button, ...)
  ecam452.h / .cpp         hub: UART I/O, polling, brewing, machine state
  ecam452_protocol.h/.cpp  requests, state of the machine
  packet.h                 packets of the power board
  installer.h              protocol of the loader of the power board
  firmware_update.h/.cpp   update entity of the power board
  drinks.h                 drinks with their recipes
  display_installer.h      protocol of the loader of the display board
  display_update.h/.cpp    update entity of the display board
  ecam452_entities.h/.cpp  select / switch / button / number / text classes
ecam452_base.yaml          ESPHome package with all entities
ecam452.yaml               device config to copy
```

## License

[Apache License 2.0](LICENSE).
