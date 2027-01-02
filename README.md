# ecam452-esphome

ESPHome component for the De'Longhi Eletta Explore ECAM452 coffee machine with [OpenHAF](https://github.com/fuchskurt/OpenHAF/tree/main/devices/coffee/ecam452)
on its power board and display board. An ESP32-C6 replaces the factory WiFi module, talks to the power board over UART and connects the machine
to Home Assistant without a cloud.

- Drinks, recipes, profiles, beans, settings and care programs
- State, alarms, counters, energy and consumption
- Tiles on the display that show and switch entities of Home Assistant
- Updates of the power board, the display and its pictures

[PROTOCOL.md](PROTOCOL.md) describes the UART protocol.

## Hardware

- Board: ESP32-C6 with at least 4 MB of flash, e.g. ESP32-C6-Zero or esp32-c6-devkitc-1
- Connector: J1A, 8-pin machine-pin socket, 2.54 mm pitch
- UART: 2000000 baud, 8N1, 3.3 V, and 500000 baud for the bootloader of the power board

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

The substitutions `uart_tx_pin`, `uart_rx_pin` and `wlan_disable_pin` set the pins.

## Installation

Copy `ecam452.yaml` into the ESPHome dashboard and adjust the substitutions, the `esp32:` block and the network blocks. It includes
`ecam452_base.yaml` with all entities and the component from this repository. `esp32:` needs the flash size of the board.

`secrets.yaml` needs these keys:

```yaml
wifi_ssid: "your-network"
wifi_password: "your-password"
ecam452_enc_key: "base64-api-key"
ecam452_ota_password: "your-ota-password"
```

Then flash the ESP32:

```sh
esphome run ecam452.yaml
```

## Updates

"Machine Firmware" installs the latest [release](https://github.com/fuchskurt/OpenHAF/releases) on the power board, the display and the picture flash of
the display. The ESP32 checks for a new release after the start, every 6 hours and when Home Assistant requests it.

1. Press **Install** at "Machine Firmware".
2. Turn the machine off. The update starts as soon as the machine is in standby.

Both firmware files are downloaded and verified before the first board is erased. The power board takes a few seconds and the display less than a
minute, during which it is dark and its key LEDs show the progress. The first installation of the pictures takes about 16 minutes, later ones only
transfer what has changed. The machine can make drinks meanwhile, and the display shows the new pictures after its next standby. Until
then it uses plain pages.

Parts that already have the version of the release are skipped, and an interrupted update continues where it stopped. Settings and counters are
kept. "Last Request" shows the state:

| Last Request                                         | Action                                                                          |
| ---------------------------------------------------- | ------------------------------------------------------------------------------- |
| `Update waits: turn the machine off, or pull ...`    | Turn the machine off. If that is not possible, unplug it and plug it in again   |
| `Update waits: pull the plug ... within 30 s`        | Unplug the machine and plug it in again                                         |
| `Display update waits: ... Pull the plug ...`        | Unplug the machine and plug it in again, repeat it if the message returns       |
| `Update waits: ..., next try in 1 minute`            | None, the download is retried up to five times                                  |
| `Update failed: ...`                                 | Press Install again                                                             |
| `No update: ... Update the ESP32 with ESPHome first` | Install this component on the ESP32 again, as the release has a newer protocol  |

- A board without a firmware gets one automatically, up to three times after each start of the ESP32.
- "Repair Display Pictures" compares all pictures with the release and writes those that differ. Use it if "Display Program" shows `Plain`
  although the pictures are up to date.
- Newer versions than that of the release are kept. The action `update.perform` with `force_update: true` replaces them, too.
- The update of the ESP32 itself is that of ESPHome. It is refused while the power board or the display is updated.

The power board needs the OpenHAF bootloader, which is [installed with a probe](https://github.com/fuchskurt/OpenHAF/blob/main/devices/coffee/ecam452/docs/flashing.md).

`firmware_url` is the address of the [`firmware.json`](PROTOCOL.md#releases) for all downloads, for example that of a
[local build](https://github.com/fuchskurt/OpenHAF/blob/main/site/README.md#local-builds):

```yaml
substitutions:
  firmware_url: "http://homeassistant.local:8123/local/ecam452/firmware.json"
```

## Entities

Names have the prefix `Group:`, so that related entities are sorted together.

**Controls**

- Power as a switch and as a button that toggles.
- One button per drink in the groups `Cold Brew:`, `Coffee:`, `Hot Milk:`, `Cold Milk:` and `Water:`.
- Cancel Brew stops the running drink or program. More extends the last part of a drink while Brew Phase is `More Possible`. Confirm answers the
  question in Waiting For.
- `Care:` Rinse, Clean Milk Carafe, Descale, New Filter, Filter Taken Out, Empty Water Circuit and Remove Brew Unit, see [Care](#care).
- State: Brew Progress, Machine State, Running Drink, Attached Accessory, Water Level, Machine Warnings, Brewing, Ready to Brew, Grounds
  Container Full, Descaling Due, Filter Used Up, Beans Empty, Machine Fault.
- Brew Phase: heating, grinding, pressing, pre-infusion, extraction, milk, water, rinsing, dripping and others.
- Last Request: result of the last request, such as `Espresso accepted`, or the reason of a refusal. It returns to `None` after a minute.
- Waiting For You and Waiting For: a program is paused until the user has done what the text says.
- Levels: Descale Level, Filter Level, Grounds Container Level.

**Configuration**

- `Machine:` Coffee Temperature, Auto-Off, Water Hardness, Energy Saving, Beep, Soft Beep, and Language, Brightness, Brightness In Standby and
  Dark After of the display.
- `Display Tile 1` to `18`, see [Tiles](#tiles).
- `User Profile:` active profile of four and its name. Favorite Drinks lists its favourites.
- `Recipe:` see [Recipes](#recipes).
- `BeanAdapt:` see [Beans](#beans).

**Diagnostic**

- Boiler: temperature, target, Heater Level, Heater Power, Heater. They show 0 below 3 %, which hides the short pulses of the ready machine.
- Water: Water Flow, Dispensed Water, Water Left, Pump, Boiler Valve, Outlet Valve.
- `Drink:` Coffee, Milk and Water of the running or last drink.
- Brew unit and grinder: position, motor, Grinder, Puck Thickness and its target, Last Dose in grams, Last Extraction Time.
- Display Program: `Pictures`, or `Plain` without them. `slow` and `pull the plug once` mean that the processor of the display does not run at its
  full clock.
- Mains Voltage and Frequency, Time Until Off, Last Fault, Reset Cause, Remote Control Allowed.
- Link Errors Display and Link Errors WiFi Module: damaged messages that the power board has received since its start.
- Lifetime counters: all drinks, coffees with milk, black coffees, each usual drink, iced coffees, cold brews, drinks to go, cups by user
  profile. A drink to go also counts as its drink.
- Consumption: Total Energy of the boiler in kWh (`energy` device class), Total Beans Ground in kg, Operating Time, Times Switched On, Water For
  Rinses.
- Maintenance: filter replacements, descale cycles, drinks with descaling due, milk cleanings, rinses, brew unit cleanings and Coffees Since
  Brew Unit Cleaning.
- Total Water Pumped in litres (`water` device class), water for black coffee, for coffee with milk and for milk steam, Grounds Bin Counter Level,
  Machine Serial, and WiFi State (TFT), which is `Disabled` while remote control is set to `kein Modul` at the display.

### Remote control

Drinks, programs, Power, Cancel Brew, Confirm and More need the permission for remote control. It can only be set at the display, and Remote
Control Allowed shows it. Settings, recipes and updates work without it.

### Drinks

A drink button makes the medium size with the recipe of the active profile. `size` selects `small` or `large`:

```yaml
button:
  - platform: ecam452
    drink: espresso
    size: large
    name: "Coffee: Large Espresso"
```

A machine in standby is turned on first, and the drink follows once it is ready. The request expires after 2 minutes, or when the machine is turned
off or does something else.

The power board refuses a drink, with the reason in Last Request, if the machine is not ready, the display has no working firmware, the tank may not
have enough water, the grounds container is full or the accessory does not match: the hot milk carafe for hot milk, the cold milk carafe for cold milk
and the water spout for hot water and tea.

### Care

The machine has to be on and ready. All programs except Descale and Empty Water Circuit start immediately.

| Button              | Preparation                                                                                     |
| ------------------- | ----------------------------------------------------------------------------------------------- |
| Rinse               | Place a vessel under the outlets                                                                |
| Clean Milk Carafe   | Attach the milk carafe, turn its dial to Clean and place a vessel                               |
| Descale             | Remove the water filter. Fill 100 ml of descaler and 1 l of water into the tank, attach the water spout and place a vessel for 2 l |
| New Filter          | Put the filter into the tank, attach the water spout and place a vessel                         |
| Filter Taken Out    | None, no water flows. The machine then counts the limescale as without a filter                 |
| Empty Water Circuit | Attach the water spout and place a vessel. The program asks for an empty tank later             |
| Remove Brew Unit    | None, the machine moves the brew unit to its removal position                                   |

Descale and Empty Water Circuit show the preparation in Waiting For and start with Confirm. Cancel Brew or 10 minutes without an answer cancel them.

**A descaling cannot be aborted: the machine continues it after each start until it is complete.** Empty the vessel each time the program asks for fresh
water, as it holds one tank, and insert the filter after the first rinse.

### Recipes

1. Select Recipe: Drink and Recipe: Size. The other entities show the recipe of the active profile: Volume is the coffee in ml, for a pot that of each
   brewing, Milk is in seconds and Water in ml. Ingredients that a drink does not have are 0 and cannot be changed.
2. Change Volume, Milk, Water, Intensity or Tea Temperature. The type of tea sets the water temperature.
3. Recipe: Brew makes the drink without storing the recipe, Recipe: Write stores it in the power board, and Recipe: Reset restores the default.

Recipe: Favorite adds the drink to the favourites of the active profile or removes it. `No Beans` is for ground coffee. `Double` is the only intensity of
2x Espresso and the drinks with Doppio Più. The power board stores up to 47 changed recipes of all profiles and sizes.

### Beans

The power board has four places for beans. BeanAdapt: Create New takes a name of up to 16 characters, stores the beans in the first free place and
activates them. Active Profile selects others, and Delete Selected frees the place.

- **Strength** makes each drink one step stronger or weaker while the beans are active.
- **Coffee Temperature** replaces that of the settings. Roast sets its initial value: high for light, medium for medium and low for dark beans.
- **Time and Puck Of The Good Cup** show the last test espresso at the display that the user has liked.
- **Grind Setting** is a note for the dial of the grinder.

The machine has no bean sensor. Beans Empty turns on when a drink stops because the puck is too thin. Beans Left is calculated from the ground
coffee since Beans Refilled, or `Aufgefüllt` at the display, was pressed. `bean_capacity` is the content of a full hopper in grams. After a drink has
stopped without beans, Beans Left is 0 until the next coffee, which counts as a refill. Beans Low turns on below 50 g, and the display then shows a
warning, too.

### Tiles

After a touch in standby the display shows up to 18 entities of Home Assistant: the first three below the time, the others on pages with six tiles each.
Swipe left or right to change the page. Pages without tiles are left out. A display with a firmware without these pages shows the first six.

Set the entity ID of each tile, such as `light.kitchen`, in `Display Tile 1` to `Display Tile 18`, or use the blueprint
[display_tiles.yaml](homeassistant/display_tiles.yaml):

1. In Home Assistant open Settings, Automations & scenes, Blueprints, Import blueprint, and enter
   `https://github.com/fuchskurt/ecam452-esphome/blob/main/homeassistant/display_tiles.yaml`.
2. Create an automation from it, select the machine and the entities, and save. Each save sends the selection to the machine.

- A touch switches `light`, `switch`, `cover`, `scene` and `script`. `sensor`, `binary_sensor` and `weather` are only shown. All other
  domains, such as locks and alarm systems, are refused.
- **Switching:** a touch sends the event `esphome.ecam452_tile` with `entity_id` and `action`. The automation of the blueprint handles it for the
  selected entities. Without the blueprint, an own automation has to handle the event. The ESPHome option that allows a device to
  perform actions is not needed.
- **Confirmation:** with a question mark after the entity ID, such as `switch.boiler?`, the display asks before it switches. It always asks for a
  `cover` of the class door, garage or gate.
- **Appearance:** name and unit are those of Home Assistant, and the symbol follows the icon, then the device class. The weather
  shows its temperature, its condition and a matching symbol. Binary sensors have words for their device class, such as open and closed. Numbers
  have up to two decimals below 10 and one above, with the decimal separator of the display language.
- **Limits:** names have up to 24 bytes, values 16 and units 8.

The display shows no tiles while Home Assistant is not connected. An unavailable entity keeps its last value, which is marked as old. The clock
of the display is set by Home Assistant.

## Advanced

Machine Warnings lists all alarms of the machine. The `binary_sensor:` platform also has `tank_missing`, `container_missing`, `water_empty`,
`milk_clean` and `water_above_mark` as separate entities.

The hub `id(ecam)` has methods for lambdas, e.g. `brew`, `cancel`, `run`, `power_on` and `power_off`, see [`ecam452.h`](components/ecam452/ecam452.h).

### Hiding drink buttons without the accessory

A conditional card on `Attached Accessory` hides the buttons of drinks that need another accessory. The values are `None`, `Water Spout`,
`Hot Milk Carafe`, `Hot Milk Carafe (Cleaning)`, `Cold Milk Carafe` and `Cold Milk Carafe (Cleaning)`.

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

## Development

```
components/ecam452/
  __init__.py              hub configuration, drinks
  *.py                     entity platforms
  ecam452.h/.cpp           hub: drinks, settings, recipes, entities, installations
  ecam452_entities.h/.cpp  select, switch, button, number and text classes
  ecam452_protocol.h/.cpp  messages, state, recipes and names
  link.h, packet.h         connection to the power board and its packets
  values.h                 settings, counters, profiles and recipes of the power board
  machine_update.h/.cpp    update entity, HTTP client and flash of the ESP32
  updater.h                sequence of an update
  release.h/.cpp           firmware.json
  firmware_store.h         downloaded firmware in the flash of the ESP32
  installer.h              bootloader protocol of the power board
  display_installer.h      bootloader protocol of the display board
  picture_installer.h      pictures of the display
  display_talk.h           tiles, versions and updates for the display
  tiles.h/.cpp             content of a tile
  home_tiles.h/.cpp        entities of Home Assistant for the tiles
ecam452_base.yaml          ESPHome package with all entities
ecam452.yaml               device configuration
```

The protocols, the installations and the update sequence are tested on a PC. `updater_test` needs OpenSSL and
[ArduinoJson](https://arduinojson.org), whose folder is `ARDUINOJSON`:

```sh
FLAGS="-std=c++17 -Wall -Wextra -Icomponents/ecam452 -I$ARDUINOJSON/src"
SOURCES="components/ecam452/ecam452_protocol.cpp components/ecam452/release.cpp components/ecam452/tiles.cpp"
for test in packet protocol link installer display_installer display_talk updater; do
  g++ $FLAGS tests/${test}_test.cpp $SOURCES -lcrypto -o ${test}_test && ./${test}_test || break
done
```

`installer_test` also installs the files of its arguments, and `updater_test` the releases at the URLs of its arguments.

## License

[Apache License 2.0](LICENSE).
