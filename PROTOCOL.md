# Protocol between the ESP32 and the power board

De'Longhi Eletta Explore ECAM450/ECAM452 with [our own firmware](https://github.com/fuchskurt/OpenHAF/tree/main/devices/coffee/ecam452) on the power board (STM32)
and on the display board, and an ESP32-C6 in place of the factory WiFi module. The factory firmware does not know this protocol.

The port has 500000 baud, 8N1.

## Packets

```
00 <kind> <tag> <content> <CRC-32> 00
```

The body between the zeros has none itself: a code byte in front of it and in the place of each zero tells the distance to the next one, or to
the end (COBS). The CRC-32/MPEG-2 covers kind, tag and content. A content has at most 180 bytes, numbers are little endian.
`components/ecam452/packet.h` has both directions.

Each request has a new tag from 1 to 255. Its answer has the same tag and the kind with the bit `0x80`.

| kind | request | content                             | content of the answer                                                  |
| ---- | ------- | ----------------------------------- | ---------------------------------------------------------------------- |
| `01` | hello   |                                     | `[version of the messages, 2][firmware 3][cause of the reset]`         |
| `02` | restart | `b0 07`                             | `[outcome]`, then the loader takes an update                           |
| `03` | power   | `00` off, `01` on                   | `[outcome]`                                                            |
| `04` | read    | `[number 2][count 1-40]`            | `[number 2][values 4 each]`                                            |
| `05` | write   | `[number 2][value 4]`               | `[number 2][outcome]`                                                  |
| `06` | beans   | `01` while few are left, else `00`  | `[outcome]`, holds for 120 s                                           |
| `07` | display | `[data]`, for the display board     | `[outcome][answer of the display board, up to 179 bytes]`              |
| `08` | command | `[function code][action][recipe]`   | `[outcome][action][errors of the recipe]`                              |

| outcome | meaning                                                                          |
| ------- | -------------------------------------------------------------------------------- |
| 0       | done                                                                             |
| 1       | refused. Power and command need remote control in the settings of the machine, a restart the standby and stored settings |
| 2       | busy, another request waits for the display board                                |
| 3       | the display board did not answer within 1 s                                      |

The power board sends two messages by itself, with the tag 0:

| kind | message | content                                                                                  |
| ---- | ------- | ---------------------------------------------------------------------------------------- |
| `40` | state   | see below, within 0.1 s after a change and at least once per second                      |
| `41` | notice  | what the display board sends without a request                                           |

This component sends one request after the other and waits for each answer. What the user presses goes first. Requests `07` for the display
board run beside the others.
A request is sent up to five times, but a drink only once, because its answer may be what was lost. The power board counts as
silent after 5 s. An ESP32 that is silent for 120 s is an alarm in the state, until its next packet.

The loader of the power board has [packets of its own](https://github.com/fuchskurt/OpenHAF/blob/main/devices/coffee/ecam452/docs/update.md), see
`components/ecam452/installer.h`. It listens for 500 ms after a restart, and for 4 s after the supply came on.

## State

| byte   | meaning                                                                   |
| ------ | ------------------------------------------------------------------------- |
| 0      | accessory                                                                 |
| 1      | `0x01` water spout, `0x02` brew unit pressed, `0x04` brew unit not home, `0x08` grounds container missing, `0x10` tank missing, `0x40` water low, `0x80` tank full |
| 2, 3   | state and sub-state, see below                                            |
| 4      | progress in %                                                             |
| 5      | alarms 1: `0x01` water empty, `0x02` grounds full, `0x04` descale, `0x08` filter used up, `0x10` ground too fine, `0x20` no beans, `0x40` service, `0x80` boiler or its sensor |
| 6      | alarms 2: `0x01` too much coffee, `0x02` brew unit fault, `0x10` no water flow, `0x20` tank missing, `0x40` milk carafe needs cleaning |
| 7      | alarms 3: `0x01` tank not full (usual), `0x08` brew unit missing, `0x10` a drink waits for beans |
| 8      | alarms 4: `0x04` radio module, `0x20` settings memory                     |
| 9      | fault code, else the last one                                             |
| 10     | loads: `0x01` motor up, `0x02` motor home, `0x04` heater, `0x08` pump, `0x10` grinder, `0x40` boiler valve, `0x80` outlet valve |
| 11     | `0x80` auxiliary supply                                                   |
| 12-15  | number that differs after a change of a parameter. The component then reads them again |
| 16     | power of the heater in %, full power is V² / 37.8 ohms                    |
| 17     | mains frequency in Hz, 0 without mains                                    |
| 18     | flow in 0.1 ml/s, only while the boiler heats the water                   |
| 19, 20 | thickness of the last puck and the wanted one, in encoder edges           |
| 21-24  | temperature and target of the boiler in 0.1 degrees C, target 0 for none  |
| 25-26  | mains voltage in V                                                        |
| 27-28  | position of the brew unit in encoder edges above home, about 485 at the top |
| 29-30  | water of the current or last pump job in ml                               |
| 31-32  | water above the low mark in ml                                            |
| 33-34  | seconds until auto-off                                                    |
| 35     | what the program waits for: 0 nothing, 1 a confirmation, 2 fresh water in the tank, 3 an empty tank, 4 an empty cup, 5 no cup, 6 a full tank and an empty grounds container, 7 coffee, 8 a look at the brew unit behind the tank, 9 tank, grounds container or accessory in its place. Absent in older firmware |

| state  | meaning                                | state  | meaning                      |
| ------ | -------------------------------------- | ------ | ---------------------------- |
| `0x00` | standby                                | `0x0c` | cleaning of the milk carafe  |
| `0x01` | turning on, heating                    | `0x0e` | first filling, new filter    |
| `0x02` | turning off                            | `0x0f` | emptying                     |
| `0x04` | descaling                              | `0x1c` | cold rinse before a drink    |
| `0x05` | steam                                  | `0x1d` | hot rinse before a drink     |
| `0x06` | brew unit blocked                      | `0x1e` | brew unit missing            |
| `0x07` | ready, or coffee                       | `0x1f` | care of the brew unit        |
| `0x08` | rinsing                                | `0x32` | factory reset                |
| `0x0a` / `0x0b` | milk / hot water              |        |                              |

- Standby is always `state=0x00`. The sub-state is 1 for the first 10 s, 2 afterwards, and 3 to 5
  while the tank or container is out, or the machine wakes up.
- The ready machine is `state=0x07 sub=0x00 prog=0`.
- Progress is only meaningful while a drink is dispensing.

Accessory: `0x00` none, `0x01` water spout, `0x02` hot milk carafe, `0x04`
hot carafe in cleaning position, `0x05` not recognised, `0x06` cold milk carafe, `0x07` cold carafe
in cleaning position.

Fault codes: `01` brew unit missing, `02` blocked, `07` too far, `08` too long, `09` its switches, `0b`
stopped, `0c` too many tries, `15` and `16` no water flow, `17` tank empty, `29` boiler sensor, `2a`
boiler does not heat as expected.

Cause of the reset: `0x01` low power, `0x02` window watchdog, `0x04` watchdog, `0x08` software, `0x10` power on, `0x20` reset pin,
`0x40` option bytes.

## Parameters

Requests `04` and `05` have these external numbers.

| number   | name            | encoding                                 |
| -------- | --------------- | ---------------------------------------- |
| `0x002d` | radio_conf      | bit 0 WLAN on, bit 1 remote control; do not modify |
| `0x0032` | water hardness  | 0-3 = level 1-4                          |
| `0x003d` | temperature     | 0 low, 1 medium, 2 high                  |
| `0x003e` | auto-off        | 0 = 15 min, 1 = 30 min, 2 = 1 h, 3 = 3 h |
| `0x003f` | user_conf       | bit 4 energy saving, bit 2 beep, bit 7 water filter |
| `0x00d2` | PIN             | plain decimal (`0x000004d2` = 1234)      |

| number   | values                                                                   |
| -------- | ----------------------------------------------------------------------- |
| `0x0028` | 0: grounds container in %; 1: portions that still fit                   |
| `0x002a` | 0: descale level in %; 1: filter level in %                             |
| `0x0064` | 0: limescale counter; 1: grounds counter, full at 562                   |
| `0x0069` | 0: descale cycles; 1: all water in pulses                               |
| `0x006c` | 0: filter replacements; 1: pulses through the filter, used up at 100000 |
| `0x006f` | dH, mirrors the water-hardness setting                                  |
| `0x0072` | 0: rinses                                                               |
| `0x0073` | 0: cleanings of the milk carafe                                         |
| `0x0074` | 0: drinks since the descaling became due                                |
| `0x0075` | 0: cleanings of the brew unit                                           |
| `0x00cd` | serial number, 19 ASCII bytes                                           |
| `0x01ae` | since the last cleaning of the brew unit, 0: hot coffees; 1: cold ones  |
| `0x0bb8` | 0: all coffees without milk; 1: with milk; 2: hot water; 3: milk; 4: black coffees; 5: espresso; 6: coffee; 7: long coffee; 8: doppio più; 9: americano |
| `0x0bc2` | 0: cappuccino; 1: latte macchiato; 2: caffelatte; 3: flat white; 4: espresso macchiato; 5: hot milk; 6: cappuccino doppio più |
| `0x0bca` | 1: hot water                                                            |
| `0x0bd1` | 0: tea                                                                  |
| `0x0be7` | 0: drinks to go                                                         |
| `0x59da` | pulses, 2: coffee without milk and its water; 3: coffee of drinks with milk; 4: steam |
| `0xa7f8` | 0: iced coffees                                                         |
| `0xa802` | 0: cups with user profile 1; 1: with the others                         |
| `0xfa00` | 0: energy of the boiler in Wh; 1: ground coffee in 0.1 g; 2: minutes on; 3: times switched on; 4: water for rinses in pulses; 5: cold brews |

A pulse of the flow meter is 8/17 ml with the pump at full power, and 1/9 ml of water with steam.
The machine shows its total with a mean of 0.4 ml.

## Drinks

Request `08` starts a drink with action 8, which refuses one without enough water or without room for its grounds, and stops the running
drink with action 5. `components/ecam452/drinks.h` has the function code and the recipe of each drink. They start only while the machine is ready
(`state=0x07 sub=0x00 prog=0`). A machine in standby is turned on with request `03` first.

A recipe is a list of `[number][value]`. The values of 1, 9 and 15 have two bytes, the high one first, all others have one byte. A number
may come once.

| number | meaning                                                          | limits          |
| ------ | ---------------------------------------------------------------- | --------------- |
| 1      | coffee of each brewing in ml                                     | up to 1000      |
| 2      | intensity, only for the counters                                 | up to 6         |
| 8      | double, only for the counters                                    | 0, 1            |
| 9      | milk in 0.1 s                                                    | 0, 30-1800      |
| 12     | coffee before the milk                                           | 0, 1            |
| 13     | temperature of the tea: 78, 86, 91 and 96 degrees C              | up to 3         |
| 15     | water in ml                                                      | up to 1000      |
| 29     | user profile, only for the counters                              |                 |
| 30     | number of brewings                                               | up to 6         |
| 31     | temperatures of its own, 3 for cold brew                         | up to 3         |
| 32     | drink to go, only for the counters                               |                 |
| 34     | dose of each brewing in 0.1 g, 0 or absent for ground coffee     | up to 140       |
| 39     | rinse of the brew unit before the drink, if its temperature needs it | 0, 1        |

| error  | meaning                                          |
| ------ | ------------------------------------------------ |
| `0x01` | a value is not valid                             |
| `0x02` | the tank may not have enough water               |
| `0x04` | no room for the grounds                          |
| `0x10` | more water than a full tank has. The drink starts |

| codes         | drinks                                                                                                 |
| ------------- | ------------------------------------------------------------------------------------------------------ |
| `03` to `0a`  | `03` espresso, `05` coffee, `06` long coffee, `07` doppio più, `0a` 2x espresso                        |
| `0e` to `16`  | `0e` cappuccino, `0f` latte macchiato, `10` caffelatte, `11` flat white, `12` espresso macchiato, `13` hot milk, `14` cappuccino doppio più, `15` cappuccino reverse, `16` cortado |
| `19` to `22`  | iced drinks. The code only chooses the counter                                                         |
| `25` to `2e`  | `25` hot water, `29` americano, `2b` tea, `2c` coffee pot, `2e` brew over ice                          |
| `32` to `36`  | cold brew: `32` coffee, `33` pot, `34` espresso, `35` latte, `36` cappuccino                           |

The intensities 1 to 5 of `drinks.h` have doses of 7.5, 8.5, 9.5, 10.5 and 11.4 g, 2x espresso and the two doppio più 14 g. A drink with milk needs
the milk carafe, a hot one `0x02` and a cold one `0x06`. Hot water and tea need the water spout `0x01`. All others work with any
accessory: the water of an americano comes through the brew unit.

## Display board

The content of request `07` is a message for the loader of the display board or for its firmware, which begins with `f5`. The
[documentation of the firmware](https://github.com/fuchskurt/OpenHAF/blob/main/devices/coffee/ecam452/docs/display-update.md) has all
messages, and `components/ecam452/display_installer.h` uses them:

- While no installation runs, `f5 01` asks for the version every 30 s. It keeps a loader for 10 s, so `f5 06` follows at once if the loader has a
  firmware.
- An installation asks with `f5 01`, restarts the firmware with `f5 02` if it runs, and repeats `f5 01` until the loader answers. Then come
  `f5 03` until the flash is erased, `f5 04` for each 160 bytes, `f5 05` until the firmware is checked and `f5 06`. It ends when the new
  version still answers 10 s after its first answer.
- Each try of a request has a new tag, and the answers to the last eight tries of the current request count. All requests can be repeated.
- If the display restarts in the middle, the installation begins anew, at most three times.
- If the display does not answer for 15 s or does not restart, the installation is stored. `f5 01` then follows after the next start of the ESP32
  without a wait for the standby, because the loader listens for 500 ms.

The factory firmware of the display had operations of its own for recipes, user profiles, favourites and BeanAdapt. Nothing sends them any more.

While WLAN is disabled in the settings of the machine, the power board drives the EN-Pin (J1A pin 7) high. The port stays open for updates, but
power and command are refused.
