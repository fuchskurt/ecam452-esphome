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
- Flash: 8 MB. The pictures of the display are not in it, the ESP32 only passes them on
- Link: UART 2000000 8N1 at 3.3 V, and 500000 for updates of the power board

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

The power board has all recipes, profiles, beans, favourites and settings. It tells each change by itself, also one that was made at the
display, and checks each request.

**Controls**

- Power as a switch, for schedules and voice assistants, and as a button that toggles.
- One button per drink, grouped as `Cold Brew:`, `Coffee:`, `Hot Milk:`, `Cold Milk:` and `Water:`.
- Cancel Brew stops the running drink or program, also one that was started at the machine. More gives more of the last part of a drink while
  Brew Phase is `More Possible`. Confirm answers the question in Waiting For.
- `Care:` Rinse, Clean Milk Carafe, Descale, New Filter, Filter Taken Out, Empty Water Circuit, Remove Brew Unit, see [Care](#care).
- Status: Brew Progress, Machine State, Running Drink, Attached Accessory, Water Level, Machine Warnings, Brewing, Ready to Brew, Grounds
  Container Full, Descaling Due, Filter Used Up, Beans Empty, Machine Fault.
- Brew Phase: heating, grinding, pressing, pre-infusion, extraction, milk, water, rinsing, dripping and so on.
- Last Request: what became of the last request: `Espresso accepted`, or refused with the reason. It is `None` again after a minute.
- Waiting For You and Waiting For: a program stands still until the user does what the text says.
- Levels: Descale Level, Filter Level, Grounds Container Level.

**Configuration**

- `Machine:` Coffee Temperature, Auto-Off, Water Hardness, Energy Saving, Beep, Soft Beep, and of the display Language, Brightness, Brightness In
  Standby and Dark After.
- `Display Tile 1` to `18`: see [Tiles](#tiles-on-the-display).
- `User Profile:` the active one of four profiles, and its name. Favorite Drinks lists its favourites.
- `Recipe:` see [Recipes](#recipes).
- `BeanAdapt:` see [Beans](#beans).

**Diagnostic**

- Boiler: temperature, target, Heater Level, Heater Power, Heater. Below 3 % they show no power: the ready machine keeps its heat with
  short pulses.
- Water: Water Flow, Dispensed Water, Water Left, Pump, Boiler Valve, Outlet Valve.
- `Drink:` Coffee, Milk and Water of the running or last drink.
- Brew unit and grinder: position, motor, Grinder, Puck Thickness and the wanted one, Last Dose in grams, Last Extraction Time.
- Display Program: `Pictures`, or `Plain` without them. `slow` and `pull the plug once` tell that its processor has not its full clock.
- Mains Voltage and Frequency, Time Until Off, Last Fault, Reset Cause, Remote Control Allowed.
- Link Errors Display and Link Errors WiFi Module: damaged messages that the power board has got since its start.
- Lifetime counters: all drinks, coffees with milk, black coffees, each usual drink, iced coffees, cold brews, drinks to go, cups by
  user profile. A drink to go counts as the drink, too.
- Consumption: Total Energy of the boiler in kWh (`energy` device class, usable in the energy dashboard), Total Beans Ground in kg,
  Operating Time, Times Switched On, Water For Rinses.
- Maintenance: filter replacements, descale cycles, drinks with descaling due, milk cleanings, rinses, brew unit cleanings and Coffees
  Since Brew Unit Cleaning.
- Total Water Pumped in litres (`water` device class, usable in the Home
  Assistant water dashboard), water for black coffee, for coffee with milk and for milk steam,
  Grounds Bin Counter Level, Machine Serial, WiFi State (TFT), which is `Disabled` while remote control is set to `kein Modul` at the display.

### Remote control

Drinks, programs, Power, Cancel Brew, Confirm and More need the permission for remote control. It is given only in the settings at the display,
and Remote Control Allowed shows it. Settings, recipes and updates work without it.

### Drinks

A drink button makes the medium size with the recipe of the active profile. `size: small` or `size: large` at a button gives another one:

```yaml
button:
  - platform: ecam452
    drink: espresso
    size: large
    name: "Coffee: Large Espresso"
```

A machine in standby turns on first, and the drink follows once it is ready. It is given up after 2 minutes, or as soon as the
machine is turned off or does something else.

The power board refuses a drink, with the reason in Last Request, if the machine is not ready, the display has no working firmware, another
accessory is needed, the tank may not have enough water or the grounds container has no room. Drinks with hot milk need the hot milk carafe,
those with cold milk the cold milk carafe, and hot water and tea the water spout.

### Care

The machine has to be on and ready. Each program except Descale and Empty Water Circuit starts at once, so prepare it first:

| Button              | Before                                                                                          |
| ------------------- | ----------------------------------------------------------------------------------------------- |
| Rinse               | Place a vessel under the outlets                                                                |
| Clean Milk Carafe   | Attach the milk carafe, turn its dial to Clean and place a vessel                               |
| Descale             | Take the water filter out if there is one. Fill 100 ml of descaler and 1 l of water into the tank, attach the water spout and place a vessel for 2 l. Empty the vessel each time it asks for fresh water, as it has room for one tank only, and put the filter in after the first rinse. **It cannot be taken back: the machine goes on with it at each start until it is done** |
| New Filter          | Put the filter into the tank, attach the water spout and place a vessel                         |
| Filter Taken Out    | Nothing flows. The machine then counts the limescale as without a filter                        |
| Empty Water Circuit | Attach the water spout and place a vessel. It asks for an empty tank later                      |
| Remove Brew Unit    | The machine moves the brew unit to where it can be taken out                                    |

Descale and Empty Water Circuit first show in Waiting For what has to be ready. They begin with Confirm, and Cancel Brew or 10 minutes
without an answer end them.

### Recipes

1. Choose Recipe: Drink and Recipe: Size. The other entities show the recipe of the active profile: Volume is the coffee in ml, and of each
   brewing in a pot. Milk is in seconds, and Water in ml. What a drink does not have is 0 and stays so.
2. Change Volume, Milk, Water, Intensity or Tea Temperature. The kind of the tea gives the temperature of its water.
3. Recipe: Brew makes the drink as shown without storing it. Recipe: Write stores it in the power board. Recipe: Reset goes back to the recipe
   of the firmware.

Recipe: Favorite puts the drink on the page of favourites of the active profile, or takes it away. `No Beans` is for coffee that is already
ground. `Double` is the only intensity of 2x Espresso and the drinks with Doppio Più. The power board has room for 47 changed
recipes of all profiles and sizes.

### Beans

The power board has four places for beans. BeanAdapt: Create New takes a name of at most 16 characters, puts the beans on the first free place
and uses them. Active Profile chooses others. While beans are active, Strength makes each drink one step stronger or weaker, and Coffee
Temperature replaces that of the settings. Roast chooses the temperature to begin with: high for light beans, medium for medium ones and low for
dark ones. The display has a test espresso with advice for the grinder. Time and Puck Of The Good Cup show the last one that the user has
liked. Grind Setting is a note for the dial of the grinder, which only the user can turn. Delete Selected
frees the place.

The machine has no sensor for its beans. Beans Empty turns on only when a drink stops because the
puck is too thin. Beans Left is calculated: press Beans Refilled after filling the hopper up, then
the coffee from the grinder is subtracted, as the machine counts it. The key `Aufgefüllt` at the display does the same.
Beans Low turns on below 50 g. Set `bean_capacity` to the grams of a full hopper. When a drink stopped without beans, Beans Left is 0 until the next coffee, which counts
as a refill.

The ESP32 reports low beans to the power board, which warns at the display, too.

### Tiles on the display

The display shows up to 18 entities of Home Assistant after a touch in the standby: the first three as square tiles below the large time, the
others on pages with six tiles each. A swipe to the left or right turns the page, and a page without tiles is left out. Write the name of an entity into `Display Tile 1` to `Display Tile 18`, such as
`light.kitchen`. It works at once, without a new firmware, and is kept. A display with a firmware before these pages shows the first six.

Without writing names, the blueprint [display_tiles.yaml](homeassistant/display_tiles.yaml) has a list to search for each tile:

1. In Home Assistant open Settings, Automations & scenes, Blueprints, Import blueprint, and give the address
   `https://github.com/fuchskurt/ecam452-esphome/blob/main/homeassistant/display_tiles.yaml`.
2. Create an automation from it, choose the machine and the entities, and save. Each time it is saved the choice goes to the machine.

- A touch switches `light`, `switch`, `cover`, `scene` and `script`. `sensor`, `binary_sensor` and `weather` are only shown, the weather with
  its temperature, its condition in words and a symbol for it. Locks, alarm systems and all others
  are refused.
- A question mark behind the name, such as `switch.boiler?`, lets the display ask before it switches. It always asks for a `cover` that is a
  door, a garage or a gate.
- Name and unit are those of Home Assistant, except for the weather. The symbol follows its icon, for example `mdi:washing-machine`, then the device class.
- A window or a door is open or closed, and other binary sensors have words that fit to their device class. Numbers get at most two decimals
  below 10 and one above, with the sign of the language of the display.
- Names have room for 24 bytes, values for 16 and units for 8.
- **Switching:** a touch is the event `esphome.ecam452_tile` with `entity_id` and `action`. The automation of the blueprint does it, and only for
  the entities that were chosen there. The option of ESPHome that lets a device perform actions can stay off. Without the blueprint an automation
  of your own has to follow the event.

While Home Assistant is not connected the display shows no tiles. An entity that is not available keeps its last value, which is shown as an
old one. The clock of the display comes from Home Assistant, too.

### Firmware of the power board

The ESP32 can contain the firmware of the power board, `components/ecam452/firmware.update`. "Power Board Firmware" offers it when its
version differs from that in the machine. Without the file it only shows the version:

1. Install the new version of this component on the ESP32 as usual.
2. Turn the machine off and press **Install** at "Power Board Firmware". It takes some seconds. Settings and counters stay.

The ESP32 finds a firmware with 2000000 and with 500000 baud, and one with other messages can always be updated. Until then only its version
is shown.

All loads stay off during the installation. If the plug is pulled meanwhile, the ESP32 begins again when the machine has power, at most
three times by itself and then with **Install**. If the machine does not answer or does not restart, press **Install**, pull the plug
within 30 s and put it in again: the ESP32 remembers the installation, and the loader listens for 4 s. A machine that cannot be turned off is
replaced in the same way, and then there is no hurry: Last Request shows `Update waits`.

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

The display tells before that it stays dark. It shows updates of the power board and of this ESP32, too, and its page of the information has all
versions.

The display has room for one firmware of at most 98288 bytes. The installation erases the old one first, so the display stays dark until the
new one is complete. If the display or the ESP32 restarts meanwhile, the installation begins anew, at most three times. At the end the new
firmware has to run for 10 s. If it crashes, install another one: the loader of the display takes it between two starts.

If Last Request shows `Display update waits: the display does not answer` after 15 s, pull the plug of the machine and put it in again. There is no
hurry: the ESP32 remembers the installation, and goes on with it as soon as the machine has power. If the same text comes back, repeat it.

A display without a firmware gets this one by itself, at most three times after each start of the ESP32. Power board and display are
installed one after the other. The power board has to have the version of the messages that this component knows, so install its firmware first.

### Pictures of the display

The display works plainly without its pictures. They are in a file of several MB, `pictures.update`, which is beside the other files of a
release of the firmware. Give its address in your device file, `http://` or `https://`:

```yaml
substitutions:
  pictures_url: "http://homeassistant.local:8123/local/pictures.update"
```

This address is a file in the folder `www` of the configuration of Home Assistant. The server has to send parts of a file (`Range`).

"Display Pictures" looks for a new version every 6 hours, and after a look without an answer again in 10 minutes. Press **Install** to send it to the display. The first time takes about 16 minutes, and the machine
can make drinks meanwhile. While it makes one, no new connection to the server begins, so that Cancel Brew is not late. Only parts that differ
are loaded. After a loss of the network or the supply press **Install** again: it goes on with
what is missing. The display shows the new pictures after its next standby. It uses only those of its own version, so update its firmware first. Until the
pictures of the new version are there it shows plain pages.

"Repair Display Pictures" compares all of them with the file, also with the same version, and writes what differs. Press it if "Display Program" tells
`Plain` or a picture is missing, although "Display Pictures" is up to date.

### Tests

The messages, the connection and all installations run on a PC, too:

```bash
g++ -std=c++17 -Wall -Wextra -Icomponents/ecam452 tests/installer_test.cpp -o installer_test
./installer_test
g++ -std=c++17 -Wall -Wextra -Icomponents/ecam452 tests/packet_test.cpp -o packet_test
./packet_test
g++ -std=c++17 -Wall -Wextra -Icomponents/ecam452 tests/display_installer_test.cpp -o display_installer_test
./display_installer_test
g++ -std=c++17 -Wall -Wextra -Icomponents/ecam452 tests/protocol_test.cpp components/ecam452/ecam452_protocol.cpp -o protocol_test
./protocol_test
g++ -std=c++17 -Wall -Wextra -Icomponents/ecam452 tests/link_test.cpp components/ecam452/ecam452_protocol.cpp -o link_test
./link_test
g++ -std=c++17 -Wall -Wextra -Icomponents/ecam452 tests/display_talk_test.cpp components/ecam452/tiles.cpp components/ecam452/ecam452_protocol.cpp -o display_talk_test
./display_talk_test
```

`installer_test` also takes files of `cargo make ota` and installs them.

### Advanced

Machine Warnings has all alarms of the machine in words. The `binary_sensor:` platform block also
accepts `tank_missing`, `container_missing`, `water_empty`, `milk_clean` and `water_above_mark` as
separate entities.

The hub (`id(ecam)`) also exposes calls for your own lambdas, e.g. `brew`, `cancel`, `run`, `power_on` and `power_off`. See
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
  __init__.py              hub config (uart, wlan_disable_pin), drinks
  *.py                     entity platforms (sensor, select, button, ...)
  ecam452.h / .cpp         hub: drinks, settings, recipes, entities, updates
  ecam452_protocol.h/.cpp  messages, state, recipes and names
  link.h                   search for the power board, requests, acknowledgements
  values.h                 settings, counters, profiles and recipes of the power board
  packet.h                 packets of the power board
  installer.h              protocol of the loader of the power board
  firmware_update.h/.cpp   update entity of the power board
  display_installer.h      protocol of the loader of the display board
  display_update.h/.cpp    update entity of the display board
  display_talk.h           tiles, versions and updates for the display
  picture_installer.h      pictures for the display
  picture_update.h/.cpp    update entity of the pictures
  tiles.h/.cpp             content of a tile
  home_tiles.h/.cpp        entities of Home Assistant for the tiles
  ecam452_entities.h/.cpp  select / switch / button / number / text classes
ecam452_base.yaml          ESPHome package with all entities
ecam452.yaml               device config to copy
```

## License

[Apache License 2.0](LICENSE).
