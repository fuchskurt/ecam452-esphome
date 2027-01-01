# Protocol between the ESP32 and the power board

De'Longhi Eletta Explore ECAM450/ECAM452 with [our own firmware](https://github.com/fuchskurt/OpenHAF/tree/main/devices/coffee/ecam452) on the power board (STM32)
and on the display board, and an ESP32-C6 in place of the factory WiFi module. The factory firmware does not know this protocol.

The power board is the centre: it has the recipes, profiles, beans, favourites and settings. Display board and ESP32 are two equal clients.
[protocol.md](https://github.com/fuchskurt/OpenHAF/blob/main/devices/coffee/ecam452/docs/protocol.md) of the firmware has all numbers, limits and
drinks. This page has what the component uses of it.

## Packets

```
00 <kind> <tag> <content> <CRC-32> 00
```

The body between the zeros has none itself: a code byte in front of it and in the place of each zero tells the distance to the next one, or to
the end (COBS). The CRC-32/MPEG-2 covers kind, tag and content. A content has at most 180 bytes, numbers are little endian.
`components/ecam452/packet.h` has both directions.

## Connection

The firmware has 2000000 baud, 8N1. The loader of the power board and a firmware with older messages have 500000 baud.

- **Search:** after the start, and after 5 s without a packet, a Hello goes out at both rates in turn, 60 ms each, 2000000 baud first. Every 7 s the
  loader is asked instead at 500000 baud, as one without a firmware answers only its own packets, and only after a pause of 30 ms. The first
  packet that is understood gets a Hello at once, because the loader of the display board listens only for 500 ms after the start.
- **Versions:** the answer to Hello has the same layout in all versions. This component has version 1 of the messages. A firmware with another one
  gets only Hello, Restart and the updates of the display board.
- **Requests:** one goes after the other. Without an answer for 200 ms it is repeated with the same tag, at most five times. The power board does
  it once for its tag, so a repeated Brew makes one drink.
- **Restart of the power board:** a state with the tag 0 asks for a Hello. All values come again after it.
- **Loader:** it has [packets of its own](https://github.com/fuchskurt/OpenHAF/blob/main/devices/coffee/ecam452/docs/update.md), see
  `components/ecam452/installer.h`. It listens for 500 ms after a restart, and for 4 s after the supply came on. An update sends the Restart at the
  rate of the firmware and everything for the loader at 500000 baud. Then the search begins again.

`components/ecam452/link.h` has all of it but the update.

## Requests

An answer has the tag of its request and the kind plus `80`. Its first byte is the outcome, but that of Hello.

| kind | request | content                                                                        | answer                                   |
| ---- | ------- | ------------------------------------------------------------------------------ | ---------------------------------------- |
| `01` | Hello   |                                                                                | `[version 1][firmware 3][cause of the reset]` |
| `02` | Restart | `b0 07`                                                                        | `[outcome]`, then the loader runs        |
| `03` | Run     | `6a` on, `6b` off, `6d` rinse, `6e` cleaning of the milk, `6f` descaling, `71` new filter, `74` emptying, `79` removal of the brew unit | `[outcome]` |
| `04` | Act     | 1 confirm, 2 more, 3 stop                                                      | `[outcome]`                              |
| `05` | Set     | `[first number 2][values 4 each]`                                              | `[outcome]`                              |
| `06` | Beans   | 1 while few are left, else 0. After each Hello and each change                 | `[outcome]`                              |
| `07` | Display | for the display board                                                          | `[outcome][its answer]`                  |
| `08` | Brew    | `[key 2]` for the recipe of the power board, or `[recipe 4]`                   | `[outcome]`                              |
| `09` | Recipe  | `[key 2]`                                                                      | `[outcome][recipe 4]`                    |
| `0a` | Keep    | `[recipe 4]` stores it, `[key 2]` goes back to that of the firmware            | `[outcome]`                              |

| outcome | meaning                                 | outcome | meaning                              |
| ------- | --------------------------------------- | ------- | ------------------------------------ |
| 0       | done                                    | 5       | no room for another changed recipe   |
| 1       | not allowed: no remote control, or for a Restart not in standby or unstored settings | 6 | the machine is not ready |
| 2       | another `07` waits for the display board | 7      | another accessory is needed          |
| 3       | the display board did not answer in 1 s | 8       | the tank may not have enough water   |
| 4       | a value is not valid                    | 9       | no room in the grounds container     |
| 10      | the ready machine had a fault, which is acknowledged now: the next request can start | | |

After a refused Set a Hello brings all values again, so that the entities show those of the power board.

- **Key:** byte 0 has the number of the drink, 1 to 50, and the profile in bits 6 and 7. Byte 1 has the size: 0 small, 1 medium, 2 large.
- **Recipe:** the key, with the strength in bits 2 to 4 and the temperature of the tea in bits 5 and 6 of byte 1. Byte 2 is the coffee of each brewing in
  ml. Byte 3 is the milk in steps of 0.5 s, or the water in steps of 5 ml.

The recipe that the entities show is asked for when the drink, the size or the profile changes, and when its changed recipe does.

## State

Kind `40` comes within 0.1 s after a change of its first 14 bytes, and at least once per second. Its tag is 1 after a Hello since the start of the
power board, else 0.

| byte   | meaning                                                                                     |
| ------ | ------------------------------------------------------------------------------------------- |
| 0      | function: `00` waits for the mains, `01` drink, `67` ready, `69` standby, `6c` first filling, `70` brew unit blocked, `72` factory reset, `73` brew unit missing, `75` no water, and those of Run |
| 1      | number of the running drink, else 0                                                         |
| 2      | step: 0 none, 1 heating, 2 grinding, 3 brew unit, 4 pre-infusion, 5 coffee, 6 milk, 7 water, 8 rinse, 9 descaling, 10 drying, 11 dripping, 12 waits for the user, 13 more is possible, 14 storing |
| 3      | progress in %                                                                               |
| 4      | question: 0 nothing, 1 confirmation, 2 fresh water, 3 empty tank, 4 empty cup, 5 no cup, 6 full tank and empty grounds container, 7 coffee, 8 brew unit, 9 parts in their places, 10 end of the program |
| 5      | accessory: 0 none, 1 water spout, 2 hot milk, 4 hot milk in cleaning position, 5 not recognised, 6 cold milk, 7 cold milk in cleaning position |
| 6      | `01` tank in place, `02` grounds container in place, `04` water low, `08` tank full, `10` brew unit home, `20` brew unit pressed |
| 7      | fault that is present, else 0. The value 60 has the last one                                |
| 8-11   | alarms, see `ecam452_protocol.h`                                                            |
| 12     | loads: `01` motor up, `02` motor home, `04` boiler, `08` pump, `10` grinder, `20` auxiliary supply, `40` boiler valve, `80` outlet valve |
| 13     | display board: 0 silent, 1 loader, 2 firmware                                               |
| 14-18  | power of the boiler in %, mains frequency in Hz, flow in 0.1 ml/s, last and expected thickness of the coffee in encoder edges |
| 19-22  | temperature and target of the boiler in 0.1 degrees C                                       |
| 23-32  | mains voltage in V, position of the brew unit, water of the pump job in ml, water above the low mark in ml, seconds until auto-off |
| 33-38  | coffee in ml, milk in 0.1 s and water in ml of this drink                                   |
| 39-42  | damaged messages of the display board and of this module                                    |
| 43     | how often the hopper was filled up at the display, wrapping. Beans Left begins anew when it grows |

The full power of the boiler is V² / 37.8 ohms.

## Changed values

Kind `42` has records `[first number 2][count 1][values 4 each]`. The power board sends all values after a Hello, and each changed one by itself.
The component acknowledges each message with the kind `c2`, the same tag and no content, else it comes again after 200 ms. A message
without a record only asks for a sign of life. Nothing is read by a timer.

| number            | values                                                                               |
| ----------------- | ------------------------------------------------------------------------------------ |
| 5, 16, 17         | water hardness, temperature of the coffee, auto-off                                  |
| 18                | switches: bit 2 tones, bit 4 energy saving, bit 7 a water filter in the tank. A Set has only these bits |
| 27                | radio module: bit 0 on, bit 1 remote control                                         |
| 9000              | a byte each: active profile, active beans from 1 on or 0, brightness of the display in %, display: bit 0 English, bit 1 soft tones, bit 2 60 Hz (only read here), bits 3 and 4 time until it is dark, bits 5 to 7 brightness in the standby |
| 9001-9047         | changed recipes, 0 for a free place                                                  |
| 9048 + 6 × profile | name (4 values, UTF-8), favourites (2 values, a bit for each drink)                 |
| 9072 + 6 × place  | name of the beans (4 values), then a byte each: dial of the grinder, temperature + 1, strength: 1 stronger, 2 weaker, roast: 1 light, 2 medium, 3 dark. The last value is the good cup: time in 0.1 s (2), thickness (1), 0 |

A value that a Set on its way changes is not taken from the power board, as it may be the one before. All bytes that an entity does not change
are kept.

Counters have lower numbers, see `publish_value_()` in `ecam452.cpp`.

## Display board

The content of request `07` is a message for the loader of the display board or for its firmware, which begins with `f5`. The
[documentation of the firmware](https://github.com/fuchskurt/OpenHAF/blob/main/devices/coffee/ecam452/docs/display-update.md) has all
messages, and `components/ecam452/display_installer.h` uses them:

- `f5 01` asks for the version after a Hello, and when byte 13 of the state changes. It keeps a loader for 10 s, so `f5 06` follows at once if the
  loader has a firmware.
- An installation asks with `f5 01`, restarts the firmware with `f5 02` if it runs, and repeats `f5 01` until the loader answers. Then come
  `f5 03` until the flash is erased, `f5 04` for each 160 bytes, `f5 05` until the firmware is checked and `f5 06`. It ends when the new
  version still answers 10 s after its first answer.
- Each try of a request has a new tag, and the answers to the last eight tries of the current request count. All requests can be repeated.
- If the display restarts in the middle, the installation begins anew, at most three times.
- If the display does not answer for 15 s or does not restart, the installation is stored. `f5 01` then follows after the next start of the ESP32
  without a wait for the standby, because the loader listens for 500 ms.

Contents that begin with `f6` are for its firmware, see its
[documentation](https://github.com/fuchskurt/OpenHAF/blob/main/devices/coffee/ecam452/docs/display-module.md). `components/ecam452/display_talk.h` sends them only
while nothing with `f5` is asked:

- `f6 01` looks for a press every 2 s, and every 0.2 s while the tiles are shown. A press is done once for its number.
- `f6 02` has the content of a tile, and `f6 03` the versions and updates, each after a change and after a restart of the display.
- Before the restart for an update of a board an `f6 03` announces it. The update begins with its answer, or after 1 s.
- `f6 04` to `f6 07` install the [pictures](https://github.com/fuchskurt/OpenHAF/blob/main/devices/coffee/ecam452/docs/display-pictures.md), see
  `components/ecam452/picture_installer.h`. Only sectors with another check value are fetched. If one differs, the first sector of the index comes again as
  the last one.
- Without an answer to three requests the next one follows after 60 s, or after 5 s if the display has answered before.

While remote control is set to `kein Modul` at the display, the power board drives the EN-Pin (J1A pin 7) high. The port stays open for updates.
