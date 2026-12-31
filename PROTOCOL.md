# ECAM452 UART protocol

De'Longhi Eletta Explore ECAM450/ECAM452 with the factory AY008ESP1 (ESP32-WROVER)
WiFi module replaced by an ESP32-C6 and our own firmware on the power board. The port has 500000 baud, 8N1. This describes the protocol as implemented by
this firmware.

## Frame format

```
ESP32 to STM32:  0d [len] [prop_hi] [prop_lo] [data...] [crc_hi] [crc_lo]
STM32 to ESP32:  d0 [len] [prop_hi] [prop_lo] [data...] [crc_hi] [crc_lo]
```

`len` counts itself, the 2 prop bytes, the data and the 2 CRC bytes, so a frame is
`len + 1` bytes long.

CRC: CRC16/AUG-CCITT (polynomial `0x1021`, init `0x1D0F`, no reflection, no final
XOR) over the whole frame except the CRC itself.

## Sign-in

These frames end with one byte, the exclusive or of all bytes before it and `0x55`:

```
1. ESP32 to STM32:  c0 0f e4 1f [version 3B] 00 00 [MAC 6B] [xor]
2. STM32 to ESP32:  0c 0b ee 1f [identity of the machine 7B] [xor]
3. ESP32 to STM32:  c0 05 ee 1f 01 60
```

- The STM32 takes step 1 from 1 s after it turned the module on, and wants step 3 within 60 s.
- It stores the MAC address. The meaning of the two bytes before it is unknown.
- A second step 1 counts as a crash of the module: the EN-Pin goes high for 5 s. So the ESP32 does
  not sign in again after a restart of its own.
- If the module is silent for 60 s, the EN-Pin goes high for 5 s, too, and alarm bit 26 of the monitor
  packet stays set until the module signs in.

## Prop codes

| prop              | direction    | meaning                                                  |
| ----------------- | ------------ | -------------------------------------------------------- |
| `75 0f`           | both         | monitor poll / packet (machine state)                    |
| `7a 0f`           | both         | diagnostics poll / packet (measured values, loads)       |
| `84 0f`           | ESP to STM32 | power on / off                                           |
| `83 f0`           | both         | brew (`0x03`) / cancel (`0x02`) / write recipe (`0x00`), answer of the TFT |
| `90 0f` / `95 0f` | both         | settings write / read                                    |
| `95 f0`           | both         | profile-namespace read (`0x03ee` = active TFT user)      |
| `a1 0f`           | both         | telemetry / counters                                     |
| `a4 f0`           | both         | TFT user-profile list (names, icons, active)             |
| `a5 f0`           | ESP to STM32 | create / delete / rename TFT user profile                |
| `a6 f0`           | both         | stored recipe per profile and drink                      |
| `a8 f0`           | STM32 to ESP | per-profile recipe display order                         |
| `a9 f0`           | both         | switch / report active TFT user                          |
| `aa f0`           | STM32 to ESP | custom profile names                                     |
| `ac f0` / `ad f0` | both         | per-profile favourite drinks, read / write               |
| `b9 f0`           | both         | activate / report active BeanAdapt profile               |
| `ba f0` / `bb f0` | both         | BeanAdapt profile read / write                           |
| `e1 0f`           | STM32 to ESP | busy: a request for the TFT was dropped                  |
| `ed f0`           | ESP to STM32 | keep-alive / connection state                            |
| `f5 0f`           | both         | version of our own firmware, and its restart for an update |

The STM32 answers `xx 0f` itself. It passes `xx f0` on to the TFT, one request at a time. While the
TFT has not answered, for at most 500 ms, it drops the next one and answers `e1 0f` instead. This
firmware then sends the request again, up to five times. Reads are paced about 100 ms apart.

## Firmware of the power board (f5 0f)

Without data the STM32 answers `[major] [minor] [patch] 00`. With the data `b0 07` it restarts for an update: the last byte is `01`
if it does, and `02` if the machine is not in standby or still stores its settings. Its loader then listens for 500 ms and takes a
firmware page by page, see `components/ecam452/installer.h`. The loader and the firmware use the same port.

## Power (84 0f)

`[action][param]`: `02 01` on, `01 01` off. The STM32 ignores the request unless `param` is `01`, and
with the start byte `0d` it only acts while remote control is on (bit 1 of `radio_conf`). It answers
with the monitor packet.

## Brewing

- Machine ready (`state=0x07 sub=0x00 prog=0`): send the recipe (`83 f0 [id] 03 ...`). It brews
  immediately.
- Machine in standby: send `84 0f 02 01`, then the recipe once the machine is ready, after heating
  and rinsing.

The last byte before the CRC is `(user profile << 2) | operation`, with the operations 0 reset, 1 save
and 2 prepare. The TFT answers `83 f0 01 [code]`: `00` accepted, `05` too little water for the drink.

To cancel a brew, take its recipe frame, set `byte[5] = 0x02` and recompute the CRC.

## Monitor packet (75 0f)

Data bytes `d[n]` start after the prop:

| byte   | meaning                                                                   |
| ------ | ------------------------------------------------------------------------- |
| `d[0]` | accessory                                                                 |
| `d[1]` | `0x01` water spout, `0x02` brew unit pressed, `0x04` brew unit not home, `0x08` grounds container missing, `0x10` tank missing, `0x40` water low, `0x80` tank full |
| `d[2]` | `0x01` hot milk, `0x02` hot milk in cleaning position, `0x08` cold milk, `0x80` cold milk in cleaning position |
| `d[3]` | alarms 1: `0x01` water empty, `0x02` grounds full, `0x04` descale, `0x08` filter used up, `0x10` ground too fine, `0x20` no beans, `0x40` service, `0x80` boiler or its sensor |
| `d[4]` | alarms 2: `0x01` too much coffee, `0x02` brew unit fault, `0x10` no water flow, `0x20` tank missing, `0x40` milk carafe needs cleaning |
| `d[5]` | state, see below                                                          |
| `d[6]` | sub-state                                                                 |
| `d[7]` | progress in %                                                             |
| `d[8]` | alarms 3: `0x01` tank not full (usual), `0x08` brew unit missing, `0x10` a drink waits for beans |
| `d[9]` | alarms 4: `0x04` radio module, `0x20` settings memory                     |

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
  while the service port is used, the tank or container is out, or the machine wakes up.
- The ready machine is `state=0x07 sub=0x00 prog=0`.
- Progress is only meaningful while a drink is dispensing.

Accessory `d[0]`: `0x00` none, `0x01` water spout, `0x02` hot milk carafe, `0x04`
hot carafe in cleaning position, `0x05` not recognised, `0x06` cold milk carafe, `0x07` cold carafe
in cleaning position.

Required accessory per drink id: hot milk drinks (`0x07`-`0x0d`, `0x0f`, `0x18`,
`0x50`-`0x56`) need `0x02`; iced drinks (`0x32`-`0x39`, `0x64`-`0x6b`) and the
cold brew milk drinks (`0x7b`, `0x7c`, `0x8d`, `0x8e`) need `0x06`; americano,
hot water and tea (`0x06`, `0x10`, `0x16`) need `0x01`; everything else works with
any accessory.

## Diagnostics packet (7a 0f)

Request without data, `0d 05 7a 0f [crc]`. The offsets are those of the whole frame, numbers are
big-endian:

| byte   | meaning                                                                      |
| ------ | ---------------------------------------------------------------------------- |
| 4, 5   | state and sub-state, as in the monitor packet                                |
| 6-8    | inputs                                                                       |
| 9-12   | the four alarm bytes                                                         |
| 13     | fault code, else the last one                                                |
| 14     | loads: `0x01` motor up, `0x02` motor home, `0x04` heater, `0x08` pump, `0x10` grinder, `0x40` boiler valve, `0x80` outlet valve |
| 15     | `0x01` valve 3, `0x80` auxiliary supply                                      |
| 17     | number of the program                                                        |
| 18     | grounds counter / 10, full at 562                                            |
| 19-20  | mains voltage in V                                                           |
| 21-22  | position of the brew unit in encoder edges above home, about 485 at the top  |
| 23-24  | flow meter pulses of the current or last pump job                            |
| 25-26  | the same in ml                                                               |
| 27-28  | water above the low mark in ml                                               |
| 29     | flow in 0.1 ml/s, only while the boiler heats the water                      |
| 36     | cause of the last reset: `0x01` low power, `0x02` window watchdog, `0x04` watchdog, `0x08` software, `0x10` power on, `0x20` reset pin, `0x40` option bytes |
| 41, 42 | temperature and target of the boiler in degrees C, target 0 for none         |
| 45     | power of the heater in tenths, full power is V² / 37.8 ohms                  |
| 46     | mains frequency in Hz, `0xff` without mains                                  |
| 53, 54 | thickness of the last puck and the wanted one, in encoder edges              |
| 55-56  | seconds until auto-off                                                       |
| 57-60  | limescale counter                                                            |

Fault codes: `01` brew unit missing, `02` blocked, `07` too far, `08` too long, `09` its switches, `0b`
stopped, `0c` too many tries, `15` and `16` no water flow, `17` tank empty, `29` boiler sensor, `2a`
boiler does not heat as expected.

## Keep-alive (ed f0)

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
| `0x05` / `0x06` | WLAN-off acknowledgement             |

This firmware sends `0x31` / `0x33` / `0x34` by RSSI (≥ -60 dBm, ≥ -75 dBm, below),
`0x35` without WiFi, `0x32` when Home Assistant is not connected and `0x06` while
WLAN is disabled.

### WLAN disable and re-enable

If either step is not answered, the TFT hangs on a spinner.

1. Disable: the STM32 drives the EN-Pin (J1A pin 7) high and waits for the
   keep-alive to switch to an upper-nibble-0 value (`0x05` or `0x06`).
2. Re-enable: the STM32 sends `90 0f 00 d2 00` and waits for the module to write
   the stored PIN back (`0d 0b 90 0f 00 d2 [PIN 4B] [crc]`). The same frame is also the
   STM32's answer to a PIN write, so replies are limited to one per second. A PIN that was not
   read yet is not sent, it would set the PIN to 0.

## Settings (90 0f write, 95 0f read)

Read request: `[addr 2][01]`. Values are 4-byte big-endian.

| addr     | name            | encoding                                 |
| -------- | --------------- | ---------------------------------------- |
| `0x002d` | radio_conf      | bit 0 WLAN on, bit 1 remote control; do not modify |
| `0x0032` | water hardness  | 0-3 = level 1-4                          |
| `0x003d` | temperature     | 0 low, 1 medium, 2 high                  |
| `0x003e` | auto-off        | 0 = 15 min, 1 = 30 min, 2 = 1 h, 3 = 3 h |
| `0x003f` | user_conf       | bit 4 energy saving, bit 2 beep, bit 7 water filter |
| `0x00d2` | PIN             | plain decimal (`0x000004d2` = 1234)      |
| `0x03ee` | active TFT user | 0-based, read via `95 f0`                |
| `0xec00` | few beans       | write only, 1 while few are left, holds for 120 s; only with our own power board firmware |

## Telemetry (a1 0f)

Request: `[addr 2][word count]`. The reply carries the address followed by uint32
big-endian words.

| addr     | words                                                                   |
| -------- | ----------------------------------------------------------------------- |
| `0x0028` | 0: grounds container in %; 1: portions that still fit                   |
| `0x002a` | 0: descale level in %; 1: filter level in %                             |
| `0x0064` | 0: limescale counter; 1: grounds counter, full at 562                   |
| `0x0069` | 0: descale cycles; 1: all water in pulses                               |
| `0x006c` | 0: filter replacements; 1: pulses through the filter, used up at 100000 |
| `0x006f` | dH, mirrors the water-hardness setting                                  |
| `0x0073` | 0: cleanings of the milk carafe                                         |
| `0x0074` | 0: drinks since the descaling became due                                |
| `0x00cd` | serial number, 19 ASCII bytes                                           |
| `0x0bb8` | 4: coffees without milk of every kind; 5: espresso; 6: coffee           |
| `0x0bc2` | 0: cappuccino; 1: latte macchiato                                       |
| `0x0bca` | 1: hot water                                                            |
| `0x0bd1` | 0: tea                                                                  |
| `0x59da` | pulses, 2: coffee without milk and its water; 3: coffee of drinks with milk; 4: steam |
| `0xa802` | 0: cups with user profile 1                                             |

A pulse of the flow meter is 8/17 ml with the pump at full power, and 1/9 ml of water with steam.
The machine shows its total with a mean of 0.4 ml.

The serial number mostly arrives as a push after a cold boot
(`d0 1b a1 0f 00 cd [19 ASCII] 00 [crc]`); a requested read often returns only one
word. Power-cycle the machine to repopulate it.

`0x0191` holds the STM32's internal descale-countdown inputs (hardness-weighted
accumulators and thresholds); they are not volumes and are not exposed.

## User profiles (a4 f0, a5 f0, a9 f0)

Names are UTF-16BE, 20 bytes (10 characters), zero-padded.

- `a4 f0` request: `[start slot][count]`. The machine also pushes it after a
  create, delete or switch.
- `a4 f0` reply: `[start slot][user count][records]`, one 22-byte record
  `[name 20B][icon][cup]` per slot from the start slot on. The count byte
  is the total number of users, so the record count is `(frame length - 8) / 22`.
  `icon = 0xff` marks an unused placeholder slot.
- `a5 f0` create / rename: `[slot][count][name 20B][00][ff]`. There is no icon or
  colour field. A non-zero byte in the `[00]` position corrupts the record and the
  machine resets the profile to its factory default.
- `a5 f0` delete: `[slot][count][zeros 20B][ff][00]`.
- `a9 f0 [slot]` switches the active user; the machine reports switches the same way.
- `95 f0` at `0x03ee` reads the active user, 0-based (slot = value + 1).

## Recipes (a6 f0 read, 83 f0 write)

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
| `0x1c` | accessory, as in the monitor packet      |             |
| `0x1f` | temperatures of its own, 3 for cold brew | up to 3     |
| `0x26` | strength of a cold brew                  |             |
| `0x27` | rinse before the drink if needed         |             |

Parsing stops at an unknown tag.

## Favourites (ac f0 read, ad f0 write)

`[profile][11 drink ids, 0 = empty]`, the newest first.

## BeanAdapt (b9 f0, ba f0, bb f0)

- `ba f0 [slot]` reads a profile, `bb f0` writes one:
  `[slot][name 40B][B0 grind][B1 temp][B2 aroma][B3 = 0][B4 configured][B5 active]`,
  the grind in half steps (10 = 5.0), the temperature 0 low to 3 very high, the aroma 1-5,
  the name in UTF-16BE (20 characters).
- Rename: write the new name with B0-B2 unchanged and `B4 = 0x01`.
- Delete: write the current name and B0-B2 with `B4 = 0x00`. The machine then
  restores the factory name. So both need a fresh read of the slot first.
- `b9 f0 [slot]` activates a profile. The machine echoes it on connect and after a
  switch made over UART, but a switch on the TFT is only visible in B5, so all 7
  slots are polled. Some machines leave B5 set on several profiles; the active
  profile is the one whose B5 changed from 0 to 1, or the only one with B5 set.
