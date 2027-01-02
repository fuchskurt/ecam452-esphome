# Protocols of the ESP32

The ESP32-C6 in the De'Longhi Eletta Explore ECAM450/ECAM452 talks to [OpenHAF](https://github.com/fuchskurt/OpenHAF/tree/main/devices/coffee/ecam452)
on the power board over UART, and to the display board through the power board. Firmware and pictures come from a [release](#releases) on a web
server.

The power board stores the recipes, profiles, beans, favourites and settings. The display board and the ESP32 are two equal clients.
[protocol.md](https://github.com/fuchskurt/OpenHAF/blob/main/devices/coffee/ecam452/docs/protocol.md) of the firmware has all numbers, limits and
drinks. This page describes what the component uses.

## Packets

```
00 <kind> <tag> <content> <CRC-32> 00
```

The body between the zeros is COBS-encoded. The CRC-32/MPEG-2 covers kind, tag and content. A content has at most 180 bytes, numbers are
little-endian. Implementation: `components/ecam452/packet.h`.

## Connection

The firmware uses 2000000 baud, 8N1. The bootloader of the power board and firmware with older messages use 500000 baud. Implementation:
`components/ecam452/link.h`.

- **Search:** after the start, and after 5 s without a packet, a Hello is sent at both rates in turn, 60 ms each, starting with 2000000 baud. Every 7 s
  the bootloader is queried at 500000 baud instead, as it only answers its own packets, and only after a pause of 30 ms. The first valid
  packet is answered with a Hello at once, as the bootloader of the display board only listens for 500 ms after the start.
- **Versions:** the answer to Hello has the same layout in all versions. This component supports version 1 of the messages. Firmware with another
  version only gets Hello and Restart.
- **Requests:** they are sent one after the other. Without an answer within 200 ms a request is repeated with the same tag, up to five times. The
  power board executes each tag once, so a repeated Brew makes one drink.
- **Restart of the power board:** a state with the tag 0 requests a Hello, after which all values are sent again.
- **Bootloader:** it has [packets of its own](https://github.com/fuchskurt/OpenHAF/blob/main/devices/coffee/ecam452/docs/update.md), see
  `components/ecam452/installer.h`. It listens for 500 ms after a restart and for 4 s after power-up. An update sends the Restart at the
  rate of the firmware and everything for the bootloader at 500000 baud. Then the search starts again.

## Requests

An answer has the tag of its request and the kind plus `80`. Its first byte is the outcome, except for Hello.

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

After a refused Set, a Hello requests all values again.

- **Key:** byte 0 has the number of the drink, 1 to 50, and the profile in bits 6 and 7. Byte 1 has the size: 0 small, 1 medium, 2 large.
- **Recipe:** the key, with the strength in bits 2 to 4 and the kind of the tea in bits 5 to 7 of byte 1. Byte 2 is the coffee of each brewing in
  ml. Byte 3 is the milk in steps of 0.5 s, or the water in steps of 5 ml.

The recipe that the entities show is requested when the drink, the size, the profile or the stored recipe changes.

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
| 43     | how often the hopper was refilled at the display, wrapping. Beans Left is reset when it increases |

The full power of the boiler is V² / 37.8 ohms.

## Changed values

Kind `42` has records `[first number 2][count 1][values 4 each]`. The power board sends all values after a Hello, and each changed one by itself.
The component acknowledges each message with the kind `c2`, the same tag and no content, otherwise it is repeated after 200 ms. A message
without a record is a keep-alive.

| number            | values                                                                               |
| ----------------- | ------------------------------------------------------------------------------------ |
| 5, 16, 17         | water hardness, temperature of the coffee, auto-off                                  |
| 18                | switches: bit 2 tones, bit 4 energy saving, bit 7 a water filter in the tank. A Set has only these bits |
| 27                | radio module: bit 0 on, bit 1 remote control                                         |
| 9000              | a byte each: active profile, active beans from 1 on or 0, brightness of the display in %, display: bit 0 English, bit 1 soft tones, bit 2 free, bits 3 and 4 time until it is dark, bits 5 to 7 brightness in the standby |
| 9001-9047         | changed recipes, 0 for a free place                                                  |
| 9048 + 6 × profile | name (4 values, UTF-8), favourites (2 values, a bit for each drink)                 |
| 9072 + 6 × place  | name of the beans (4 values), then a byte each: dial of the grinder, temperature + 1, strength: 1 stronger, 2 weaker, roast: 1 light, 2 medium, 3 dark. The last value is the good cup: time in 0.1 s (2), thickness (1), 0 |

While a Set is pending, its values are not taken from the power board, as they may be outdated. Bytes that an entity does not change are kept.

Counters have lower numbers, see `publish_value_()` in `ecam452.cpp`.

## Display board

The content of request `07` is a message for the display board. Messages for its bootloader and for updates start with `f5`, see its
[documentation](https://github.com/fuchskurt/OpenHAF/blob/main/devices/coffee/ecam452/docs/display/update.md) and
`components/ecam452/display_installer.h`:

- `f5 01` requests the version after a Hello and when byte 13 of the state changes. It keeps the bootloader active for 10 s, so `f5 06` follows at once
  if the bootloader has a firmware.
- An installation sends `f5 01`, restarts a running firmware with `f5 02`, and repeats `f5 01` until the bootloader answers. Then follow `f5 03` until the
  flash is erased, `f5 04` for each 160 bytes, `f5 05` until the firmware is verified and `f5 06`. It is complete when the new version still
  answers 10 s after its first answer.
- Each try of a request has a new tag, and answers to the last eight tries of the current request are accepted. All requests can be repeated.
- If the display restarts during an installation, the installation starts over, up to three times.
- If the display does not answer for 15 s or does not restart, the installation is stored. `f5 01` then follows after the next start of the ESP32
  without waiting for the standby, as the bootloader listens for 500 ms.

Messages for the firmware start with `f6`, see its
[documentation](https://github.com/fuchskurt/OpenHAF/blob/main/devices/coffee/ecam452/docs/display/module.md). `components/ecam452/display_talk.h` sends them
only while no `f5` request is pending:

- `f6 01` polls for a press every 2 s, and every 0.2 s while the tiles are shown. Each press number is handled once.
- `f6 02` has the content of a tile, and `f6 03` the versions and updates, each after a change and after a restart of the display.
- An `f6 03` announces the update of a board before its restart. The update starts with the answer, or after 1 s.
- `f6 04` to `f6 07` install the [pictures](https://github.com/fuchskurt/OpenHAF/blob/main/devices/coffee/ecam452/docs/display/pictures.md), see
  `components/ecam452/picture_installer.h`. Only sectors with a different checksum are downloaded. If one differs, the first sector of the index is
  written again as the last one.
- After three requests without an answer the next one follows after 60 s, or after 5 s if the display has answered before.

While remote control is set to `kein Modul` at the display, the power board drives the EN-Pin (J1A pin 7) high. The UART stays active for updates.

## Releases

`firmware.json` describes the latest release:

```json
{
  "format": 1,
  "version": "0.5.0",
  "protocol": 1,
  "release": "https://github.com/fuchskurt/OpenHAF/releases/tag/ecam452-v0.5.0",
  "files": {
    "power": { "url": "0.5.0/power.update", "size": 120736, "sha256": "..." },
    "display": { "url": "0.5.0/display.update", "size": 95136, "sha256": "..." },
    "pictures": { "url": "0.5.0/pictures.update", "size": 6926820, "sha256": "..." }
  }
}
```

- `format` is the version of this file, and `protocol` that of the [messages](#connection). A release with other numbers is not offered.
- `url` is absolute or relative to `firmware.json`. The version in the path keeps a download consistent while a new release is published.
- All files have the same `version`. `firmware.json` has up to 4096 bytes.
- The server has to support `Range` for the pictures and for interrupted downloads. HTTPS certificates are verified.

### Update sequence

`components/ecam452/updater.h` installs the parts that do not have the version of the release:

1. Read `firmware.json`.
2. Download the firmware of the power board and the display into the flash of the ESP32, and verify the size, the SHA-256 and the checksum in the file.
3. Wait for the standby. Install the power board, then the display. Each new version has to answer before the next step.
4. Stream the pictures to the display. The sectors have checksums of their own, so their SHA-256 is not used.

Failed downloads continue with the missing bytes after 5 s. After five failures in a row, or a wrong checksum, the update starts over at step 1 after a
minute, up to five tries. A new connection is only opened while the machine is ready, in standby or not connected, as it can block the ESP32 for
several seconds. The server name is resolved in the background. Without a network the update waits and uses up no tries. The pending update is stored and resumed after a restart of the ESP32, up to five times.

### Firmware in the flash of the ESP32

The files are in the last 256 KiB of the inactive OTA partition:

| Offset  | Size    | Contents                       |
| ------- | ------- | ------------------------------ |
| 0       | 4 KiB   | Record of the power board file |
| 0x1000  | 124 KiB | File for the power board       |
| 0x21000 | 4 KiB   | Record of the display file     |
| 0x22000 | 96 KiB  | File for the display           |

A record has `ECST`, the board (1 power board, 2 display), three zeros, version and length (4 bytes each), the SHA-256 of the file and the CRC-32 of
these 48 bytes. It is erased before the file changes and written after the file was verified, so a partial file has no record. Both checksums are
verified again before each installation.

The files survive a restart and are installed without a network, as the bootloaders only listen briefly after power-up. While the files are
written or installed, the update lock of ESPHome refuses an OTA update of the ESP32. While the update waits for the user the lock is
released. Files that an OTA update has overwritten are downloaded again.

A board without a firmware gets the stored file at once. Without one the file is downloaded. After a damaged or incomplete download, or if the
release cannot be installed, the next attempt follows after 10 minutes.
