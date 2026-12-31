# Protocol between the ESP32 and the power board

De'Longhi Eletta Explore ECAM450/ECAM452 with [our own firmware](https://github.com/fuchskurt/OpenHAF/tree/main/devices/coffee/ecam452) on the power board (STM32)
and an ESP32-C6 in place of the factory WiFi module. The display (TFT) has its factory firmware. The factory firmware of the power board
does not know this protocol.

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
| `01` | hello   |                                     | `[version of the messages, 1][firmware 3][cause of the reset]`         |
| `02` | restart | `b0 07`                             | `[outcome]`, then the loader takes an update                           |
| `03` | power   | `00` off, `01` on                   | `[outcome]`                                                            |
| `04` | read    | `[number 2][count 1-40]`            | `[number 2][values 4 each]`                                            |
| `05` | write   | `[number 2][value 4]`               | `[number 2][outcome]`                                                  |
| `06` | beans   | `01` while few are left, else `00`  | `[outcome]`, holds for 120 s                                           |
| `07` | display | `[operation][data]`                 | `[outcome][operation][data of the TFT]`                                |

| outcome | meaning                                                                          |
| ------- | -------------------------------------------------------------------------------- |
| 0       | done                                                                             |
| 1       | refused. Power needs remote control in the settings of the machine, a restart the standby and stored settings |
| 2       | busy, another request waits for the TFT                                          |
| 3       | the TFT did not answer within 500 ms                                             |

The power board sends two messages by itself, with the tag 0:

| kind | message | content                                                                                  |
| ---- | ------- | ---------------------------------------------------------------------------------------- |
| `40` | state   | see below, within 0.1 s after a change and at least once per second                      |
| `41` | notice  | `[operation][subcode][data]`, what the TFT sends without a request                       |

This component sends one request after the other and waits for each answer. What the user presses goes first, and what the power board knows itself
goes before requests for the TFT.
A request is sent up to five times, but a drink only again after "busy", because its answer may be what was lost. The power board counts as
silent after 5 s. An ESP32 that is silent for 120 s is an alarm on the display, until its next packet.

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

Required accessory per drink id: hot milk drinks (`0x07`-`0x0d`, `0x0f`, `0x18`,
`0x50`-`0x56`) need `0x02`; iced drinks (`0x32`-`0x39`, `0x64`-`0x6b`) and the
cold brew milk drinks (`0x7b`, `0x7c`, `0x8d`, `0x8e`) need `0x06`; americano,
hot water and tea (`0x06`, `0x10`, `0x16`) need `0x01`; everything else works with
any accessory.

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

## Operations of the TFT

Request `07` passes an operation on to the TFT, whose numbers are big endian. The answers have the same operation.

### Brewing (83)

- Machine ready (`state=0x07 sub=0x00 prog=0`): send the recipe `[drink] 03 [tags] [last]`. It brews immediately.
- Machine in standby: turn it on with request `03`, then send the recipe once the machine is ready, after heating and rinsing.

The last byte is `(user profile << 2) | operation`, with the operations 0 reset, 1 save and 2 prepare. The TFT answers `01 [code]`:
`00` accepted, `05` too little water for the drink. To cancel a brew, send its recipe with `02` instead of `03`.

### Keep-alive (ed)

One byte, sent every 5 s. The upper nibble drives the TFT's WiFi icon, the lower
nibble the cloud icon:

| value  | TFT shows                                     |
| ------ | --------------------------------------------- |
| `0x30` | WiFi icon hidden                              |
| `0x31` | full WiFi bars                                |
| `0x32` | cloud icon grey (WiFi up, cloud/API down)     |
| `0x33` | three of four bars                            |
| `0x34` | one bar                                       |
| `0x35` | grey WiFi icon (not connected)                |
| `0x36` | red bars (upstream unreachable)               |

This firmware sends `0x31` / `0x33` / `0x34` by RSSI (≥ -60 dBm, ≥ -75 dBm, below),
`0x35` without WiFi and `0x32` when Home Assistant is not connected. The TFT does not answer it.

While WLAN is disabled in the settings of the machine, the power board drives the EN-Pin (J1A pin 7) high and closes the port.

### User profiles (a4, a5, a9)

Names are UTF-16BE, 20 bytes (10 characters), zero-padded.

- `a4` request: `[start slot][count]`. The machine also pushes it after a
  create, delete or switch.
- `a4` reply: `[start slot][user count][records]`, one 22-byte record
  `[name 20B][icon][cup]` per slot from the start slot on. The count byte
  is the total number of users, so the record count is `(length - 2) / 22`.
  `icon = 0xff` marks an unused placeholder slot.
- `a5` create / rename: `[slot][count][name 20B][00][ff]`. There is no icon or
  colour field. A non-zero byte in the `[00]` position corrupts the record and the
  machine resets the profile to its factory default.
- `a5` delete: `[slot][count][zeros 20B][ff][00]`.
- `a9 [slot]` switches the active user; the machine reports switches the same way.
- `95 [03 ee][01]` reads the active user as `[03 ee][value 4]`, 0-based (slot = value + 1).

### Recipes (a6 read, 83 write)

A change sends the whole stored recipe back with the new values, without tag `0x27`, followed by
`27 00` and the last byte described under Brewing. A milk drink without its milk or accessory stops
halfway.

Read request: `[profile][drink]`. Reply: `[profile][drink][TLV body]` with
`[tag][value]` items. Value lengths per tag:

- 2 bytes: `0x01`, `0x09`, `0x0f`
- 1 byte: all others from `0x00` to `0x27`

| tag    | meaning                                  | limits      |
| ------ | ---------------------------------------- | ----------- |
| `0x01` | coffee in ml                             | up to 1000  |
| `0x02` | intensity                                | up to 6     |
| `0x08` | double                                   | 0, 1        |
| `0x09` | milk in 0.1 s                            | 0, 30-1800  |
| `0x0b` | froth                                    | up to 100   |
| `0x0c` | coffee before the milk                   | 0, 1        |
| `0x0d` | tea temperature                          | up to 3     |
| `0x0f` | water in ml                              | up to 1000  |
| `0x19` | visible in the menu                      |             |
| `0x1b` | cup size                                 |             |
| `0x1c` | accessory, as in the state      |             |
| `0x1f` | temperatures of its own, 3 for cold brew | up to 3     |
| `0x26` | strength of a cold brew                  |             |
| `0x27` | rinse before the drink if needed         |             |

Parsing stops at an unknown tag.

### Favourites (ac read, ad write)

`[profile][11 drink ids, 0 = empty]`, the newest first.

### BeanAdapt (b9, ba, bb)

- `ba [slot]` reads a profile, `bb` writes one:
  `[slot][name 40B][B0 grind][B1 temp][B2 aroma][B3 = 0][B4 configured][B5 active]`,
  the grind in half steps (10 = 5.0), the temperature 0 low to 3 very high, the aroma 1-5,
  the name in UTF-16BE (20 characters).
- Rename: write the new name with B0-B2 unchanged and `B4 = 0x01`.
- Delete: write the current name and B0-B2 with `B4 = 0x00`. The machine then
  restores the factory name. So both need a fresh read of the slot first.
- `b9 [slot]` activates a profile. The machine echoes it on connect and after a
  switch made over UART, but a switch on the TFT is only visible in B5, so all 7
  slots are polled. Some machines leave B5 set on several profiles; the active
  profile is the one whose B5 changed from 0 to 1, or the only one with B5 set.
