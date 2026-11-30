# ECAM452 UART protocol

De'Longhi Eletta Explore ECAM450/ECAM452 with the factory AY008ESP1 (ESP32-WROVER)
WiFi module replaced by an ESP32-C6. This describes the protocol as implemented by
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

## Prop codes

| prop              | direction    | meaning                                                  |
| ----------------- | ------------ | -------------------------------------------------------- |
| `75 0f`           | both         | monitor poll / packet (machine state)                    |
| `84 0f`           | ESP to STM32 | power / brew trigger                                     |
| `83 f0`           | both         | brew (`0x03`) / cancel (`0x02`) / write recipe (`0x00`), ready notify |
| `90 0f` / `95 0f` | both         | settings write / read                                    |
| `95 f0`           | both         | profile-namespace read (`0x03ee` = active TFT user)      |
| `a1 0f`           | both         | telemetry / counters                                     |
| `a4 f0`           | both         | TFT user-profile list (names, icons, active)             |
| `a5 f0`           | ESP to STM32 | create / delete / rename TFT user profile                |
| `a6 f0`           | both         | stored recipe per profile and drink                      |
| `a8 f0`           | STM32 to ESP | per-profile recipe display order                         |
| `a9 f0`           | both         | switch / report active TFT user                          |
| `aa f0`           | STM32 to ESP | custom profile names                                     |
| `ac f0`           | both         | per-profile favourite drinks                             |
| `b9 f0`           | both         | activate / report active BeanAdapt profile               |
| `ba f0` / `bb f0` | both         | BeanAdapt profile read / write                           |
| `e1 0f`           | STM32 to ESP | profile changed                                          |
| `ed f0`           | ESP to STM32 | keep-alive / connection state                            |

The STM32 drops requests sent back to back, so reads are paced about 100 ms apart.

## Power (84 0f)

`[action][param]`: `02 01` on, `01 01` off, `03 02` wake / brew trigger.

## Brewing

The `84 0f 03 02` trigger starts the machine's default drink (coffee), and a recipe
sent afterwards does not override it. So:

- Machine warm and ready (`op=0x07 sub=0x00 prog=0`): send only the recipe
  (`83 f0 [id] 03 ...`). It brews immediately.
- Machine cold or in standby: send the trigger, then the recipe once the STM32
  sends its spontaneous ready frame (`d0 07 83 f0 01 00 64 d9`, about 11 s later
  while the boiler heats), or after a 12 s fallback.

To cancel a brew, take its recipe frame, set `byte[5] = 0x02` and recompute the CRC.

## Monitor packet (75 0f)

Data bytes `d[n]` start after the prop:

| byte   | meaning                                                                   |
| ------ | ------------------------------------------------------------------------- |
| `d[0]` | accessory                                                                 |
| `d[1]` | `0x08` grounds alert, `0x10` tank missing, `0x40` water warning, `0x80` water above mark |
| `d[2]` | latte mode                                                                |
| `d[3]` | `0x01` water empty, `0x02` grounds container full                         |
| `d[4]` | `0x40` milk carafe needs cleaning                                         |
| `d[5]` | operation: `0x00` standby, `0x01` heating, `0x07` coffee, `0x09` rinsing, `0x0a` milk, `0x0b` water |
| `d[6]` | sub-state                                                                 |
| `d[7]` | progress in %                                                             |
| `d[8]` | `0x01` water below mark                                                   |

- Standby (cold or auto-off) is `op=0x00 sub=0x02 prog=100`.
- Warm idle is `op=0x07 sub=0x00 prog=0`, indistinguishable from ready to brew.
- Progress is only meaningful while a drink is dispensing.

Accessory `d[0]`: `0x00` none, `0x01` water spout, `0x02` hot milk carafe, `0x04`
hot carafe in cleaning position, `0x06` cold milk carafe, `0x07` cold carafe in
cleaning position.

Required accessory per drink id: hot milk drinks (`0x07`-`0x0d`, `0x0f`, `0x18`,
`0x50`-`0x56`) need `0x02`; iced drinks (`0x32`-`0x39`, `0x64`-`0x6b`) and the
bean-to-cup milk drinks (`0x7b`, `0x7c`, `0x8d`, `0x8e`) need `0x06`; americano,
hot water and tea (`0x06`, `0x10`, `0x16`) need `0x01`; everything else works with
any accessory.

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
| `0x36` | one red bar (upstream unreachable)            |
| `0x05` / `0x06` | WLAN-off acknowledgement             |

This firmware sends `0x31` / `0x33` / `0x34` by RSSI (≥ -60 dBm, ≥ -75 dBm, below),
`0x35` without WiFi, `0x32` when Home Assistant is not connected and `0x06` while
WLAN is disabled.

### WLAN disable and re-enable

If either step is not answered, the TFT hangs on a spinner.

1. Disable: the STM32 drives the EN-Pin (J1A pin 7) high and waits for the
   keep-alive to switch to an upper-nibble-0 value (`0x05` or `0x06`).
2. Re-enable: the STM32 sends `90 0f 00 d2 00` and waits for the module to write
   the stored PIN back (`0d 0b 90 0f 00 d2 [PIN 4B] [crc]`).

## Settings (90 0f write, 95 0f read)

Read request: `[addr 2][01]`. Values are 4-byte big-endian.

| addr     | name            | encoding                                 |
| -------- | --------------- | ---------------------------------------- |
| `0x002d` | radio_conf      | do not modify                            |
| `0x0032` | water hardness  | 0-3 = level 1-4                          |
| `0x003d` | temperature     | 0 low, 1 medium, 2 high                  |
| `0x003e` | auto-off        | 0 = 15 min, 1 = 30 min, 2 = 1 h, 3 = 3 h |
| `0x003f` | user_conf       | bit 4 energy saving, bit 2 beep          |
| `0x00d2` | PIN             | plain decimal (`0x000004d2` = 1234)      |
| `0x03ee` | active TFT user | 0-based, read via `95 f0`                |

## Telemetry (a1 0f)

Request: `[addr 2][word count]`. The reply carries the address followed by uint32
big-endian words.

| addr     | words                                                                   |
| -------- | ----------------------------------------------------------------------- |
| `0x0028` | 0: grinder activations since the grounds bin was emptied (~7-8 per brew, full at ~105) |
| `0x002a` | 0: descale level in %                                                   |
| `0x0064` | 0: on-time in s; 1: grounds bin counter (~45-50 per brew, full at ~452)  |
| `0x0069` | 0: descale cycles; 1: total water in half-millilitres                    |
| `0x006c` | 0: filter replacements; 1: ml through the current filter (÷1000 ≈ fill % of the 100 l cartridge) |
| `0x006f` | dH, mirrors the water-hardness setting                                  |
| `0x0074` | 0: drinks since the last descale                                        |
| `0x00cd` | serial number, 19 ASCII bytes                                           |
| `0x0bb8` | 4: espresso; 6: coffee                                                  |
| `0x0bc2` | 0: cappuccino; 1: latte macchiato                                       |
| `0x0bca` | 1: hot water                                                            |
| `0x0bd1` | 0: tea                                                                  |
| `0x59da` | 2: beverage water (ml); 3: bean-to-cup coffee water (ml); 4: milk frothing time (unit unconfirmed) |
| `0xa802` | 0: pump operations                                                      |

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
  `[name 20B][icon][active flag]` per slot from the start slot on. The count byte
  is the total number of users, so the record count is `(frame length - 8) / 22`.
  `icon = 0xff` marks an unused placeholder slot.
- `a5 f0` create / rename: `[slot][count][name 20B][00][ff]`. There is no icon or
  colour field. A non-zero byte in the `[00]` position corrupts the record and the
  machine resets the profile to its factory default.
- `a5 f0` delete: `[slot][count][zeros 20B][ff][00]`.
- `a9 f0 [slot]` switches the active user; the machine reports switches the same way.
- `95 f0` at `0x03ee` reads the active user, 0-based (slot = value + 1).

## Recipes (a6 f0 read, 83 f0 write)

Read request: `[profile][drink]`. Reply: `[profile][drink][TLV body]` with
`[tag][value]` items. Value lengths per tag:

- 2 bytes: `0x01` (volume in ml), `0x09`, `0x0f`, `0x27`
- 1 byte: `0x02` (intensity 1-5), `0x08`, `0x0b`, `0x0c`, `0x0d`, `0x19`, `0x1b`, `0x1c`

Parsing stops at an unknown tag.

## Favourites (ac f0)

`[profile][drink ids, 0 = empty]`, 12 bytes wide, at most 11 ids. Writes use the
same layout.

## BeanAdapt (b9 f0, ba f0, bb f0)

- `ba f0 [slot]` reads a profile, `bb f0` writes one:
  `[slot][name 40B][B0 roast][B1 temp][B2 grind][B3 = 0][B4 configured][B5 active]`,
  the name in UTF-16BE (20 characters).
- Rename: write the new name with B0-B2 unchanged and `B4 = 0x01`.
- Delete: write the current name and B0-B2 with `B4 = 0x00`. The machine then
  restores the factory name. So both need a fresh read of the slot first.
- `b9 f0 [slot]` activates a profile. The machine echoes it on connect and after a
  switch made over UART, but a switch on the TFT is only visible in B5, so all 7
  slots are polled. Some machines leave B5 set on several profiles; the active
  profile is the one whose B5 changed from 0 to 1, or the only one with B5 set.
