```text
                                                      @_
                                                     _@@
                                                    J@@`@_
                                                   @ @@@@@
                                                _ @@@@@@@@_@
                                                @@ @@@@@@@@@@
                               _@@@@@@@@@@_     @@@@@@ @@@@#     _j@@@@7@@@@_
                             @@[          ]@@    @@@T   7@@@   j@[           7@_
                           @@`               @@  7@@@@_@@@@[ _@[               7@
                          @@    *#@@@@@@@@@@_ @@   7@@@@@`   @` _@@@@@@@@@@*-   @@
                          @@   j@@@@@@@@@@@@@@@@     /@     J@@@@@@@@@@@@@@@@_   }
                          @@ @@@@@@@@@@{@@@@@@@@@@@777777@@@@@@@@@@@@`@_@`@"@@@_ @
                          J@@@]_@@@@@@@@@@CJ@@#`             7@@@7@@@@@@@@@@@@@@@@
                           @@}@@@`      7@@@[     __     __     @@@@[      7@@@@@
                           @@U@@         J@` @@@@@@[     7@@@@@@ @@         @@@@@
                           /@@{@@__     _@`   @@@@_       _@@@@   @@_     _@@@C@@
                             @@7@@]7777[@@   @@[ @@@     @@@`/@@  @@]7777[_@@_@[
                              @@@@@     J@_@_                   _@@@      @@@@
                           j@@@@@@       7@@@@@@@____   ___@@@@@@@@       @@@@@@@
                           @@@@@#         7@@@@@@_@]@[@]@]@@@@@@@@         7@@@@@
                                          _@@@@@@@@@@@@@@@@@@@@@@_
                                        @@@@x _@@@@@@@@@@@@@@@  @@@@u
                                       @@@@x  @@_   `[[[`  _@@@ >@@@@_
                                      7@@@     @C @@@  _@@C @`    _@@@"
                                     J@@@@C_       @_@@@@@      , @@@@@
                                     #[@@@@[     _@@@  J@@@     /l_@@/7L
                                      @@@@@_    7777@@7@7777"   _7@@@@
                                      7`@@@@_@       @@C      J@X@@@ 7
                                        7@@@@@j@      #     @_j@@@@@
                                          @`@@@@/@@       @ @@@@C@@
                                            J@U@@@@@    @@@@@@@@
                                             ` @@@}@@  J@}@@@`
                                                 @@@@@ L@@@@
                                                  "@@@@@@ [
                                                     @@@
                                                     J@
```

# sigil-scope

An ESP32-S3 that wardrives **LTE cell towers**, and only cell towers, and logs them to an SD card,
to Rune over Bluetooth (through Rune Link), or both. You pick which. It even tells you what each
choice costs, which is more than most firmware will admit to.

The scanner is [NoModem](https://github.com/jonathanmuller/NoModem)'s receive-only one, which turns
the S3's own Wi-Fi radio into a software-defined LTE receiver. No modem chip, no SIM. One board, one
job: it doesn't scan Wi-Fi, Bluetooth or Sub-GHz. Give those to your other Sigil boards; Rune tells the
two kinds apart (a cell scanner shows up as **Scope-XXXX**, tagged CELLS).

**Receive only.** NoModem's link check (`no_tx.cmake`) fails the build if any LTE transmit code
ends up in the image. The only thing that ever transmits is Bluetooth, to talk to Rune. Receiving broadcast LTE system
information is legal in most places. Check yours anyway: the board can't do that for you.

## Hardware

| Board | Notes |
|---|---|
| `xiao-esp32s3` / `xiao-esp32s3-sense`: Seeed XIAO ESP32S3 | NoModem's own reports were made on XIAOs. Its U.FL connector is the scanner's antenna |
| `esp32s3`: any ESP32-S3 with PSRAM | pins in `idf.py menuconfig` > sigil-scope > Pins |
| `lilygo-t-deck-plus` | GPS and SD built in. Its SX1262 and screen stay off: cell towers only |
| `lilygo-t-watch-ultra` | the same. It's a watch. It wardrives. Let that sink in |

All of them need a GPS for positions (the T-Deck Plus and T-Watch Ultra have one built in) and,
for the `sd` and `both` modes, an SD card. The screens on the T-Deck and the watch stay dark for
now.

An antenna connector on the S3 (a WROOM-1U module) and a wideband antenna help the cell scanner a lot.

### Wiring the XIAO ESP32S3

| Signal | XIAO pin | GPIO |
|---|---|---|
| SD card SPI SCK / MISO / MOSI | D8 / D9 / D10 | 7 / 8 / 9 |
| SD card CS (`xiao-esp32s3`, a microSD breakout) | D2 | 3 |
| SD card CS (`xiao-esp32s3-sense`, the Sense board's slot) | - | 21 |
| GPS TX → XIAO RX / XIAO TX → GPS RX (9600 baud) | D7 / D6 | 44 / 43 |

Swap the little 2.4 GHz antenna on the U.FL for a wideband 1.7-2.7 GHz one: it is what the scanner
hears through. The XIAO gets warm while scanning. That matters for its crystal (see "The crystal"
below), so don't wrap it in foam.

### Wiring another S3

The defaults suit an ESP32-S3-DevKitC-1 (N8R8): SD card on SPI 12 / 11 / 13 (SCLK / MOSI / MISO)
with CS 14, GPS on 18 (ESP RX) / 17 (ESP TX) at 9600. Change them under `idf.py menuconfig` >
sigil-scope > Pins.

## Logging: pick one

Type `log` on the board to see the choices with their trade-offs, and `log <mode>` to pick one.
The choice is kept across power cycles. Switching between a mode with Bluetooth and a mode
without restarts the board, because Bluetooth is only started at power-on when it's needed.
USB serial gets every line in every mode while a cable is plugged in.

| `log ...` | Where finds go | Pros | Cons |
|---|---|---|---|
| `both` (default) | SD card + Bluetooth to Rune Link | Nothing is lost when Rune is out of range or closed. Rune shows cells live on its map. The card keeps a WiGLE CSV of them | Needs a card. Bluetooth pauses during each cell-scan chunk, and finds wait in a queue. Uses the most RAM and power. A cell sweep takes a little longer |
| `sd` | SD card only | Fastest cell scanning: Bluetooth is never started, so the radio and RAM belong to the scanner. Lowest power. Works with no computer or phone at all | No live view. You copy the files off the card afterwards. Positions come only from the board's own GPS. A full or pulled card stops the log |
| `ble` | Bluetooth to Rune Link only | No card needed. Rune shows cells live and writes its own cell CSV (Documents/Rune/cells) | Anything found while Rune is out of range or closed is lost once the 64-line queue fills. Bluetooth pauses during each cell-scan chunk. Rune doesn't save cell lines to a file yet |
| `usb` | USB serial only | The simplest: no pairing, no card, full scan speed. Any terminal, or Rune over USB, reads the lines | The board is tied to a computer by its cable, and the computer does all the logging |

The default for a fresh board can also be set at build time: `idf.py menuconfig` > sigil-scope >
Logging at first boot.

### Why Bluetooth pauses

The S3 has one radio. The cell scanner drives it directly, so Bluetooth has to go quiet while
a chunk of the sweep runs (`cells chunk`, 8 s by default). It does this one of two ways
(`cells share hold|drop`):

- **hold** (default): the link stays up. The board asks Rune Link for a 1 s connection interval
  with a peripheral latency of 14, which lets it skip up to 15 s of connection events. After the
  chunk it asks for the fast interval back and sends whatever queued up. That's why a chunk is at
  most 10 s in this mode.
- **drop**: the board closes the link and stops advertising, and Rune Link dials it again when it
  reappears. It's slower, but works with centrals that refuse the slow interval. The board falls
  back to this by itself when a hold is refused.

After each chunk Bluetooth gets a window, and the window ends as soon as the queue has gone out
(at most `cells window` seconds, 6 by default). With nobody connected it's 1 s of advertising, so
Rune Link can find the board.

### Pairing with Rune

The board advertises as `Scope-XXXX` with the same Bluetooth service as sigil-sense, so Rune and
Rune Link find it like any Sigil board. Rune then reads its firmware and shows it as a cell scanner:
named Scope-XXXX, tagged CELLS, with the region picker and cell counts instead of Wi-Fi/Bluetooth
controls. It has no screen, so it pairs without a code, and
only in the first 2 minutes after power-on. After that only centrals that already paired get in.
`unpair` forgets them all.

## Sweep speed

A full sweep of every band takes about 7 minutes, and twice that before the crystal is known.
That's too slow to catch each tower you drive past, so most passes aren't full sweeps:

- **Track passes.** After a full sweep, the next `cells track` passes (10 by default) visit only
  the carriers where cells were found, one raster point each. A pass over a dozen carriers takes
  seconds, not minutes. Operators reuse the same carriers across a whole region, so new towers on
  the road turn up in these passes. Then comes a full sweep again, for carriers that are new. The
  carrier list survives a reboot, so a drive starts with fast passes. `cells track 0` means full
  sweeps only.
- **No decoding twice.** Reading a cell's MIB and SIB1 costs far more than finding it. A cell
  (carrier + PCI) decoded in the last 5 minutes within 1.5 km isn't decoded again. Its details are
  reused. PCIs repeat every few km, which is why the copy is only trusted nearby.
- **Region.** Only the bands operators use where you are get swept (`region` lists them):
  - `region auto` (the default): every band in reach until a cell's SIB1 gives its country code (MCC).
    Then it sweeps that region's bands only, and drops the rest even mid-sweep. Regions met on one
    boot add up, so near a border both countries are swept. The last region is remembered for the
    next boot. If a whole sweep of it hears nothing (you flew somewhere else), it goes back to every band.
  - `region us` / `ca` / `latam` / `eu` / `mea` / `apac`: one region, never switched. The US sweeps
    bands 2, 25, 66, 30 and 70: 190 MHz instead of 300.
  - `region all`: every band, always. `cells bands 2,66` is an exact list.
  - **From Rune:** connected over Bluetooth or USB, the board's card in Rune's Map tab shows its region
    (Auto, each preset, All bands), what it's sweeping and the region it found. Pick one and it's saved
    on the board.
- **`log sd` or `log usb`** scan without any Bluetooth windows at all.

## RAM

The S3 keeps 192 KB of its internal RAM for the radio's sample banks, which leaves little for
everything else. sigil-scope puts the cell scanner's 64 KB of buffers into one of the radio's
DAC (transmit) banks, which a receive-only build never plays from. It also puts the Bluetooth host,
the line queue, the cell tables and four task stacks in PSRAM, and runs the Bluetooth controller
from flash. The result is about 138 KB of free internal heap at start, about 50 KB more room than
NoModem's own scanner leaves. The `stat` line reports `heap` (internal) and `psram`. A board
without PSRAM still runs, with less room and no 15/20 MHz SIB1.

## The crystal

The radio's frequency comes from the board's 40 MHz crystal, and every board's is a few ppm off:
the XIAOs in NoModem's reports were at -15 and +7.9 ppm. Until the scanner knows the value it
searches ±53.7 kHz around each point, which is slow, and a crystal more than about 19 ppm off
puts the higher bands outside even that (NoModem issue #20: -21.9 ppm, no band 7 cells). Upstream,
only a decoded MIB ever stored the value, so a board that only heard weak cells never got one.

sigil-scope handles it like this (`xtal` shows the state):

- **none**: the wide search. Sweeps run lowest frequency first, where a ppm is the fewest Hz.
- **estimated**: two cells without a MIB whose PSS offsets agree within 1.5 ppm give an estimate.
  The search narrows to ±24 kHz.
- **measured**: from MIBs, ±15 kHz. Every MIB while driving keeps measuring it (the median of the
  last 8), so a board warming up in a hot car doesn't walk out of the narrow search. It's stored
  when it moves by more than 1 ppm.
- A full sweep that finds nothing after one that found cells widens the search again.

When nothing works (weak cells only, a crystal far off), measure it by hand: `lock <MHz>` on any cell
prints its offset, then `xtal set <ppb>` with ppb = -offset in Hz × 1000 / MHz. For example, +46.9 kHz at 2137.5 MHz
is `xtal set -21941`.

## Get it

The easy way: the **[Sigil web flasher](https://baph0mau5.github.io/sigil-flasher/)** (Chrome or Edge).
Plug the board in, pick **Sigil Scope**, pick your board. Nothing to install.

Or download from [Releases](../../releases/latest): one `sigil-scope-<board>-merged.bin` per board,
flashed with `esptool.py --chip esp32s3 write-flash 0x0 sigil-scope-<board>-merged.bin`.

## Build

You need ESP-IDF **6.1.1**, NoModem's version. It sits next to the 5.5.6 the other Sigil
firmware uses.

```sh
. ~/esp/esp-idf-v6.1.1/export.sh
./build.sh xiao-esp32s3            # or xiao-esp32s3-sense, esp32s3, lilygo-t-deck-plus,
                                   #    lilygo-t-watch-ultra, all
```

## Flash

```sh
./flash.sh xiao-esp32s3 /dev/ttyACM0
```

The port can also be the board's MAC address, or a name you give it in `tools/boards.txt` (one
`name MAC` per line; the file stays out of git). `/dev/ttyACM` numbers change as boards are plugged in
and out, so a name always reaches the right board: `./flash.sh xiao-esp32s3 xiao`.
`tools/console.py xiao status` talks to it the same way.

It asks the chip what it is and backs up the whole flash first, to `SIGIL_SCOPE_BACKUPS` or
`~/Documents/Rune/firmware/backups`. Close Rune first: it holds the port. Use the S3's native USB
port (often marked "USB").

## Use

Open the serial port (`idf.py -p /dev/ttyACM0 monitor`, or any terminal) and type:

```
log            # where do finds go? (with the pros and cons)
log both       # pick one
selftest       # the cell scanner checks itself on synthetic cells (no antenna needed)
lte 2          # one cell scan of a band, printed as a table (pick one your country uses); it
               # measures the crystal too: run it by a window before the first drive
xtal           # none / estimated / measured
scan           # start the wardrive (new log files every start)
status         # one status line
stop           # stop it
```

The same commands work over Bluetooth from Rune. `help` lists the rest: the region (`region us`) or
exact bands (`cells bands 2,66`), the chunk time, track passes,
dwell time, detection threshold, `autostart on` to start at power-on, and NoModem's signal meter
(`lock <MHz>`) and 5G NR search (`nr`).

The first cell scan on a new board takes about twice as long. It searches a wider offset until a
tower has measured the board's crystal. After that the value is kept (see "The crystal").

## What it writes

### Lines (serial and Bluetooth)

Every line is `@SIGIL <json>` on serial, and the bare JSON on Bluetooth.

```
{"t":"cell","rat":"lte","mhz":2140.0,"band":1,"earfcn":300,"pci":37,"duplex":"FDD","prb":50,"sig":-47.8,"snr":9.6,"mcc":1,"mnc":1,"mncd":2,"tac":4321,"ci":26113,"enb":102,"barred":false,"lat":36.1,"lon":-115.1,"alt":610.0}
{"t":"stat","run":true,"log":"both","bt_link":"connected","q":0,"gps":3,"cells":41,"sweep_s":412,"sd":true,...}
```

`cell` lines show up in the board's event log in Rune. Rune doesn't map them or save them
yet; until it does, the SD card is where cells live.

`sig` is the scanner's relative level in dB, **not dBm**. It is consistent from one reading to the
next on the same board, which is what mapping needs, but don't compare it with a phone's numbers.

### Files (SD card, `/scope`)

Each `scan` opens a new numbered set:

- `NNNN_cells.csv`: WiGLE CSV (WigleWifi-1.6), one LTE row per cell that gave its operator, area
  code and cell id with a GPS fix. It uploads to wigle.net as is. RSSI holds the relative level.
- `NNNN_cellsall.csv`: every cell heard, including ones with no SIB1 or no fix.
- The last column of `cellsall`, `up_s`, is seconds since power-on. Without a GPS there is
  no clock, so note the time you powered the board, and the rows line up against another track (your
  phone's location history) afterwards. `cell` lines carry it as `"up"`.

### Privacy

Cell rows carry public broadcast identities (operator, area code, cell id), which together say where
you were. Strip them before you post a log.

## Limits, honestly

- **Cells**: LTE FDD bands between 1840 and 2780 MHz (1, 2, 3 above 1840, 4/66, 7, 23, 25, 30, 65,
  70). Bands 5, 8, 12, 13, 20, 28 and 71 are below the radio's reach, and 42/43/48/n78 are above it.
  Operator, area code and cell id come from SIB1, which the scanner reads on 10, 15 and 20 MHz
  cells with 2 or 4 ports (15/20 MHz need PSRAM). TDD cells are found but not read. A full sweep takes
  about 7 minutes; track passes in between take seconds (see "Sweep speed").
- **5G NR**: `nr` searches by hand. It isn't part of the drive yet.
- **Tested on a XIAO ESP32S3 Sense**, overnight on a bench and on real drives through desert towns and
  mountain roads: T-Mobile, AT&T and Verizon cells decoded, the region found on
  the road, and Rune up the whole way. The other boards build and share the code, but haven't been on
  a drive yet. The scanner needs a tower within a few km; indoors, behind coated glass, it may hear
  nothing at all.

## Credits and licences

sigil-scope is **AGPL-3.0-or-later** (LICENSE), because it is built on NoModem.

- [NoModem](https://github.com/jonathanmuller/NoModem) by jonathanmuller (AGPL-3.0): the
  cell scanner, vendored unchanged in `third_party/nomodem` (pinned commit in `UPSTREAM.txt`).
  `components/cellscan` is its `apps/cell_scan/main`, with three hooks added to `scan.c` (stop and
  resume, the decode cache, the PSS references rebuilt after a span capture). It brings
  [esp-sdr](https://github.com/ESPARGOS/esp-sdr) (GPL-3.0-or-later), parts of
  [srsRAN](https://github.com/srsran/srsRAN_4G) (AGPL-3.0) and esp-dsp (Apache-2.0); see
  `third_party/nomodem/third_party`.
- [ESPsoup](https://github.com/pit711/ESPsoup) by pit711: read for what the Wi-Fi-radio approach
  can and can't receive. No code from it is used. ESPsoup targets the ESP32-C5, and its app has no
  licence yet.
- sigil-sense (MIT): `ble_ctl.c`, `nmea.c` and `sigil_proto.c` come from it, so the board speaks
  Rune's protocol.
