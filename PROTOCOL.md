# ECAM452 UART protocol notes

De'Longhi Eletta Explore ECAM450/ECAM452, with the factory AY008ESP1 (ESP32-WROVER)
WiFi module replaced by an ESP32-C6. This document describes the protocol as it is
implemented in this firmware.

## Frame format

```
ESP32 to STM32:  0d [len] [prop_hi] [prop_lo] [data...] [crc_hi] [crc_lo]
STM32 to ESP32:  d0 [len] [prop_hi] [prop_lo] [data...] [crc_hi] [crc_lo]
```

`len` counts the len byte itself, the 2 prop bytes, the N data bytes and the 2 CRC
bytes. The start byte is not counted, so the total frame length is `len + 1`. The
RX parser completes a frame when `received == buf[1] + 1`. Waiting for one more
byte makes every frame fail its CRC, because the parser then swallows the next
start byte.

### CRC

CRC16/AUG-CCITT: polynomial `0x1021`, init `0x1D0F`, no input or output reflection,
no final XOR. It covers the whole frame except the trailing 2 CRC bytes.

## Prop codes

| prop              | direction    | meaning                                                  |
| ----------------- | ------------ | -------------------------------------------------------- |
| `75 0f`           | STM32 to ESP | monitor packet (machine state)                           |
| `84 0f`           | ESP to STM32 | power / brew trigger                                     |
| `83 f0`           | both         | brew recipe (`0x03`) / write recipe (`0x00`) / ready-ACK |
| `90 0f` / `95 0f` | both         | settings write / read                                    |
| `95 f0`           | both         | profile-namespace read (e.g. `0x03ee` = active TFT user) |
| `a1 0f`           | STM32 to ESP | telemetry / counters                                     |
| `a4 f0`           | STM32 to ESP | TFT user-profile list (names, icons, active)             |
| `a5 f0`           | ESP to STM32 | create / delete / rename TFT user profile                |
| `a6 f0`           | both         | stored recipe read/write per profile and drink           |
| `a8 f0`           | STM32 to ESP | per-profile recipe display order                         |
| `a9 f0`           | both         | switch / report active TFT user                          |
| `aa f0`           | STM32 to ESP | custom profile names                                     |
| `ac f0`           | both         | per-profile favourite drinks                             |
| `ba f0` / `bb f0` | both         | BeanAdapt profile read / write                           |
| `b9 f0`           | ESP to STM32 | activate BeanAdapt profile                               |
| `ed f0`           | ESP to STM32 | keep-alive / connection state                            |

## Brewing

The `84 0f 03 02 56 40` trigger makes the machine start its default drink, which
is coffee. A recipe sent immediately after does not override it. So the sequence
depends on whether the machine is already warm:

- Machine ready and warm (`op=0x07 sub=0x00 prog=0`): send the recipe only
  (`83 f0 [id] 03 ...`). No trigger. The chosen drink brews with no delay.
- Machine cold or in standby: send the trigger to wake it, then send the recipe
  only after the STM32's spontaneous `d0 07 83 f0 01 00 64 d9` ready frame (about
  11 seconds later), or after a roughly 12 second fallback. The wait is the boiler
  heating up.

This is why, before the fix, coffee appeared to work (it is the default) while
espresso did not, and why every brew had a 12 second delay.

To cancel a brew, copy the recipe frame, set `byte[5] = 0x02` and recompute the
CRC.

## Monitor packet (75 0f)

State versus progress:

- `standby` means only the cold or auto-off hold: `op=0x00 sub=0x02 prog=100`.
- Warm idle is `op=0x07 sub=0x00 prog=0`, reported as `idle`. A warm idle machine
  is indistinguishable from ready to brew, so it is treated as idle, not standby.
- The progress byte `d[7]` reads 100 while idle or in standby. It is only surfaced
  while a drink is actually dispensing, otherwise it is reported as 0.

Accessory byte `d[0]`: `0x00` none, `0x01` water spout / dispenser, `0x02` hot milk
carafe, `0x04` hot carafe in cleaning position, `0x06` cold milk carafe, `0x07`
cold carafe in cleaning position.

Accessory gating, so a drink is refused unless the matching accessory is on the
port: hot milk drinks (`0x07`-`0x0d`, `0x0f`, `0x18`, `0x50`-`0x56`) need `0x02`;
iced drinks (`0x32`-`0x39`, `0x64`-`0x6b`) and the carafe milk drinks (`0x7b`,
`0x7c`, `0x8d`, `0x8e`) need `0x06`; dispenser drinks (`0x06`, `0x10`, `0x16`) need
`0x01`; everything else works with any accessory.

## Keep-alive (ed f0)

The keep-alive byte drives two TFT icons. The upper nibble is the WiFi / network
state and the lower nibble is the cloud / API state. Sweeping the value live gives:

| value           | TFT shows                                                 |
| --------------- | --------------------------------------------------------- |
| `0x30`          | WiFi icon hidden (also the WLAN-disabled look)            |
| `0x31`          | full WiFi bars, white                                     |
| `0x32`          | cloud icon grey (on WiFi, not connected to the cloud/API) |
| `0x33`          | three of four bars                                        |
| `0x34`          | one bar                                                   |
| `0x35`          | grey WiFi icon (not connected)                            |
| `0x36`          | one red bar (cannot reach the upstream servers)           |
| `0x05` / `0x06` | WiFi enabled, not connected (WLAN-off acknowledgement)    |

This firmware maps the ESP RSSI to the bars (`0x31` at -60 dBm or better, `0x33` at
-75 or better, otherwise `0x34`), shows `0x32` (cloud grey) when the Home Assistant
API is down, and sends `0x06` to acknowledge a TFT WLAN-off.

### WLAN disable and re-enable handshake

Disabling WLAN on the TFT is a two-part handshake. If the module does not complete
it, the machine hangs on a spinning wait:

1. Acknowledge the disable. The STM32 drives the EN-Pin line (J1A pin 7 / GPIO14)
   high and waits for the keep-alive to switch to an upper-nibble-0 value (captured
   as `0x05` or `0x06`, e.g. `0d06edf006664a`). If the module keeps sending `0x31`,
   the disable is never acknowledged and the TFT spins. The module then reboots
   (about a 16 second keep-alive gap) and resumes with `0x00`.
2. Echo the PIN on re-enable. The STM32 sends a `90 0f 00 d2 00` query (the PIN at
   `0x00d2`) and waits for the module to write the stored PIN back
   (`0d 0b 90 0f 00 d2 [4-byte PIN] crc`). Without the echo it hangs.

This firmware sends `0x06` while GPIO14 is high and echoes the PIN (read from the
machine on connect) in response to the `90 0f 0x00d2` query, rate-limited so it
cannot loop.

## Settings (90 0f write, 95 0f read)

Values are 4-byte big-endian. Confirmed addresses:

| addr     | name            | value seen      | encoding                      |
| -------- | --------------- | --------------- | ----------------------------- |
| `0x002d` | radio_conf      | 3               | do not modify                 |
| `0x0032` | water hardness  | 2               | 0-3 = level 1-4               |
| `0x003d` | temperature     | 2               | 0 low / 1 medium / 2 high     |
| `0x003e` | auto-off        | 0               | 0=15m 1=30m 2=1h 3=3h         |
| `0x003f` | user_conf       | `0x9d`          | bit 4 energy-save, bit 2 beep |
| `0x00d2` | PIN             | (your WiFi PIN) | plain decimal, writable       |
| `0x03ee` | active TFT user | 0               | read via `95 f0`              |

The PIN is stored as the literal decimal value at `0x00d2` (for example
`0x000004d2` = 1234) and is writable with a normal `90 0f` write.

## Telemetry (a1 0f)

Data is one or more uint32 big-endian words.

### Serial, addr 0x00cd

The serial arrives as 19 ASCII bytes (note the leading digit, which makes it 19
rather than 18), delivered as a cold-boot push (`d0 1b a1 0f 00 cd [19 ASCII] 00
[crc]`, `len=20`). A requested read of `0x00cd` tends to return only one word
(`len=4`), so
the value comes mainly from the machine's spontaneous push. Power-cycle the machine
to repopulate it.

### Grounds container, addr 0x0028 (count) and 0x0064 word 1 (water)

`0x0028` is the grinder-activation count for the grounds bin. It rises by about 7-8
per brew, resets to 0 when the bin is emptied, and reaches full at about 105, so the
fill percentage is `0x0028 * 100 / 105`.

`0x0064` word 1 is the water collected in the grounds bin: about 45-50 per brew,
reset together with the bin. Rinse-cycle water goes to the drip tray and is not
counted. The exact unit is unconfirmed; the bin was observed to need emptying at
a reading of about 452, so the firmware exposes it as a fill percentage
`word1 * 100 / 452`.

### Filter, addr 0x006c

Word 0 is the total number of filter resets; word 1 is the millilitres through the
current filter. The filter percentage is not a direct value: it is roughly
`word1 / 1000` for the 100 L cartridge.

### Other confirmed blocks

`0x002a` descale percentage and dH; `0x0064` word 0 on-time in seconds; `0x0069`
descale count and total water (word 1 is in half-millilitres, so halve it);
`0x006f` dH (a static mirror of the water-hardness setting, so not exposed);
`0x0bb8`/`0x0bc2`/`0x0bca`/`0x0bd1` lifetime drink counters;
`0xa802` pump operations.

### 0x59da, grounds plus per-beverage water (d740_water_qty_bev)

Eight words. Word 0 is the grinder-activation count (the grounds percentage, see
above). Word 2 is `b_water_qty` (total beverage water), word 3 is
`bw_coff_water_qty` (bean-to-cup coffee water) and word 4 is `bw_milk_time_qty`
(milk frothing). Words 2 and 3 are consistent with millilitres (word 2 stays
below the lifetime total at `0x0069`, with the difference matching rinse water).
Word 4 is a cumulative frothing time whose unit is unconfirmed (plausibly tenths
of a second).

### 0x0191, descale and water-circuit service params (d580 / d581)

Seven words. These are the STM32's internal descale-countdown inputs rather than
user-facing volumes, so the firmware does not expose them (documented here for
reference):

- Word 1 `water_heater_calc_abs_qty`: a hardness-weighted accumulator. It reads
  far above the lifetime water total, so it is not a literal volume.
- Word 3 `water_misuse_calc_abs_qty`: a fixed threshold, always `0x2FAE` = 12206;
  it never changes, so it is not a counter.
- Word 5 `last_4_water_calc_qty` and word 6 `last_4_calc_threshold`: the descale
  countdown pair; the count reaching the threshold means a descale is due.

## Profiles and names

Profile names change when the user renames them, so they are always read from the
machine, never assumed.

- BeanAdapt, `ba f0` (read) and `bb f0` (write):
  `[idx][name 40B][B0 roast][B1 temp][B2 grind][B3=0][B4 configured][B5 active]`,
  the name in UTF-16BE (40 bytes = two 20-byte slots).
  - Rename: `bb f0` with the existing name replaced and B0-B2 preserved, `B4=0x01`.
  - Delete: `bb f0` with the name and B0-B2 kept but `B4=0x00` (un-configure). The
    STM32 then restores the factory default name on its own. Sending 45 zero bytes
    does not delete; the app keeps the flags and only clears B4. Read the current
    name and flags first, then write them back with `B4=0`.
- TFT users, `a4 f0` (list) and `a5 f0` (create/delete/rename):
  - `a5 f0` create or rename: `[slot][count][name 20B][0x00][0xff]`. There is no
    icon or colour field on the wire (the app carries those out of band), so a UART
    rename changes only the name. A non-zero byte in the `[0x00]` slot corrupts the
    record and the STM32 reverts the profile to its factory default.
  - `a5 f0` delete: `[slot][count][zeros 20B][0xff][0x00]`.
  - `a4 f0` responses are variable length: a single-record update (one 22-byte
    record for slot `f[4]`) or a full list (N records for slots 1..N, with `f[4]`
    the active slot). The count byte `f[5]` is the total user count, not the record
    count, so derive the record count from the frame length as `(len-8)/22`. Each
    record is `[name 20B][icon][active-flag]`; `icon=0xff` means factory or no
    custom icon.
  - The factory module polls `a4 f0` with `[slot][count]` to read the names, so
    this firmware does the same on connection to populate the dropdown. The machine
    otherwise only broadcasts `a4 f0` after a create, delete or switch. The active
    user is pushed via `a9 f0`.
- Recipes, `a6 f0` (read) and `83 f0` (write): a read request is
  `[profile][drink]`; the response is `[profile][drink][TLV body]`. The body is a
  sequence of `[tag][value]` items with per-tag value lengths (validated across 220
  captured recipes): 2-byte tags `0x01` (volume in ml), `0x09`, `0x0f`, `0x27`;
  1-byte tags `0x02` (intensity 1-5), `0x08`, `0x0b`, `0x0c`, `0x0d`, `0x19`,
  `0x1b`, `0x1c`. This firmware parses volume (`0x01`) and intensity (`0x02`) to
  populate the recipe controls.
- The active BeanAdapt index comes from the `ba f0` B5 active flag (B5=0x01 marks
  the active profile). It is not `95 f0 0x03ee`. Two caveats:
  - The machine echoes `b9 f0 [idx]` on connect and when the module switches the
    profile, but a switch made on the TFT is not pushed; it only shows up in B5 on
    the next `ba f0` read, so the firmware sweeps all 7 profiles periodically.
  - Some machines leave B5 set on several profiles at once, so a single B5=1 read
    cannot be trusted on its own (acting on each one made the dropdown cycle). The
    firmware follows a B5 0-to-1 transition, or an unambiguous single set flag
    across a full sweep.
- `95 f0 0x03ee` is the active TFT user index, 0-based (user slot = value + 1).
  Switching to user slots 4/3/2/1 reads back 3/2/1/0. This was previously misread
  as the BeanAdapt index, which kept resetting the BeanAdapt dropdown to "standard".
- Favourites, `ac f0`: `[profile][up to 11 drink ids, 0 = empty]`. The id field
  is 12 bytes wide on the wire; a write uses the same layout as the read
  response (this firmware exposes it as the `write_favorites` lambda call).
