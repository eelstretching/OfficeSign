# OfficeSign

A wall-mounted LED panel sign driven by a Raspberry Pi Pico 2 W, controlled from a MacBook over
Bluetooth LE.

- `firmware/` is the Pico code. Core 0 runs the LED animations, core 1 runs a BTStack BLE server.
- `laptop_app/` is the Python app on the laptop. It connects to the sign, sends it the time, weather
  and meeting info, and serves a small control page on http://127.0.0.1:8420.
- `PicoLEDs/` is the LED library, pulled in as a git submodule that tracks PicoLEDs `main`.
- `docs/sign-project.md` is the original description of the project.

This moved here from the `office-sign` branch of PicoLEDs (`examples/OfficeSign` and `laptop_app`).

## Getting the code

The submodule has to be fetched too, so clone with `--recursive`:

```sh
git clone --recursive https://github.com/eelstretching/OfficeSign.git
```

If you already cloned without it, run this inside the checkout:

```sh
git submodule update --init
```

## Building the firmware

Needs pico-sdk 2.3.0 (with its tinyusb, cyw43-driver, lwip, btstack and mbedtls submodules) and the
ARM toolchain. The board is fixed to `pico2_w`.

```sh
PICO_SDK_PATH=/path/to/pico-sdk cmake -S . -B build -G Ninja
ninja -C build
```

The output is `build/firmware/OfficeSign.uf2`. The Pico VS Code extension works too: open this folder
and build as usual.

### On the LED processor board

With led-processor-board checked out next to this repo:

```sh
PICO_SDK_PATH=/path/to/pico-sdk cmake -S . -B build-pb -G Ninja \
  -DPICO_BOARD=led_processor_board \
  -DPICO_BOARD_HEADER_DIRS=$PWD/../led-processor-board/firmware/boards
ninja -C build-pb
```

### Panel wiring

Seen from the front, the left half of the sign is on the first output board (outputs 1-8) and the
right half on the second (9-16). Panels go up each column from the bottom left, one column after
another (`kPanelOutput` in `firmware/SignLayout.h`, shared by OfficeSign and SignTest):

```
 4  8 | 12 16    top
 3  7 | 11 15
 2  6 | 10 14
 1  5 |  9 13    bottom
```

Output k is GP k-1 on the processor board and GP k+1 on a Pico 2 W.

### SignTest

`build*/firmware/sign_test/SignTest.uf2` checks the sign's wiring and mapping over USB serial. Type a
command and Enter (`?` for help); it boots into counts.

| Command | Does |
| --- | --- |
| `n` | Counts: the panel on output k lights its first k LEDs (from its pixel 0, the panel's top left, down the first column). Board 1 green, board 2 blue. |
| `p k` | Output k's panel alone, all lit; prints where it should be. |
| `c` | Corners, through the canvas: each panel red at its bottom left, green at its top right. |
| `x` | The whole canvas: white border, red line from bottom left to top right. |
| `o` | All off. |
| `b n` | Brightness 1-255 (starts at 16). |

### StrandTest

`build*/firmware/strand_test/StrandTest.uf2` drives every output through the PicoLEDs parallel
renderer (groups of 8 pins, like the MegaTree) with a pattern that's different on every output, to
catch an output showing another one's data. Outputs are GP0-31 on the processor board (GP2-17 on a
Pico 2 W), 256 pixels each (one 32x8 panel); override with `-DNUM_OUTPUTS=`, `-DSTART_PIN=`,
`-DSTRAND_LEN=` in the target's compile definitions if needed. USB serial, `?` for help:

| Key | Does |
| --- | --- |
| `c` | Colors: output 1 red, 2 green, 3 blue, 4 red, ... (first 8 pixels white on outputs 1, 9, 17, 25). A copy shows as two of a color side by side. |
| `n` | Numbers: output k lights its first k pixels. A copy shows its neighbor's count. |
| `d` | Drips: an independent random drip on every output. Two that move together are a copy. |
| `k` Enter | Output k alone, white. |
| `+` / `-` | Brightness (starts at 16). |
| `p` | Which output is which: GP, renderer group/slot, output board/terminal. |

## The sign's serial console

OfficeSign has USB serial (and the UART). Type a command and Enter; `?` lists them.

| Command | Does |
| --- | --- |
| `S` | Status: mode, brightness, time and where it came from, Bluetooth, core 1, boot reason, frame stats, build commit. |
| `L` | The log, including the lines from before the last reboot. |
| `b [n]` | Brightness 1-255; no `n` shows it. Boots at 4 (the sign faces a desk). |
| `c [0]` | Clock (`c 0`: without the weather). |
| `v` / `d` | Vibe mode / go dark. |
| `g <d\|s\|t\|m\|p\|h>` | Screensaver: drips, snake (plays itself), sideways Tetris (plays itself), melting Dali clock (the time, digits melting into the next, colour drifting slowly), sand clock (HH:MM:SS; old digits drain out the bottom, new ones pour in from the top), hourglass (the same as HH:MM, a slow 4 s pour once a minute; every second the colon's bottom dot drops out and the top one falls into its place). They're in Vibe's mix too. |
| `m <min> <name>` | Meeting mode, serious; `f <min> <name>` for fun. |
| `w <s\|c\|p\|r\|n> <now> <high> <low>` | Weather: sunny, cloudy, partly cloudy, rain, snow (degrees F). |
| `t YYYY-MM-DD HH:MM[:SS]` | Set the clock (local time). Saved in the DS3231 on the processor board, as UTC like every board in the project; the sign converts with US Eastern time and daylight saving (`SIGN_UTC_OFFSET_MINUTES`, `SIGN_US_DST`). |
| `r` | Reboot. It comes back in the same mode and brightness. |

The same commands work from the laptop over Bluetooth (see below).

### WiFi (when it can)

The sign can't count on WiFi at the office, so it's a bonus. List up to three networks in
`firmware/wifi_secrets.cmake` (gitignored; copy `firmware/wifi_secrets.cmake.example`), e.g. home and a
phone hotspot, and rebuild. The sign tries them in order, and if none is there it tries again later
(every 30 s, backing off to 5 minutes), so a hotspot switched on later gets picked up. When it's on:

- NTP sets the clock (and the DS3231) when it joins and every 4 hours.
- The console takes commands over TCP port 4244: `python -m officesign.cmd --host officesign.local
  status` (or `nc officesign.local 4244`). Each reply ends with the prompt `officesign> `.
- It answers to `officesign.local`.

`S` shows the WiFi state. Bluetooth, USB serial and everything else work the same without it. The
radio only does 2.4 GHz: on an iPhone hotspot turn on Settings > Personal Hotspot > Maximize
Compatibility. Without `wifi_secrets.cmake` the build has no WiFi at all (the credentials are baked
in, so build it on your Mac; no WiFi UF2s go in the shared builds folder).

### Screensavers

- **Drips**: colored drops with fading tails fall down every column, each at its own speed.
- **Snake** plays itself on a 64 x 16 grid (2 px cells). It takes the shortest path to the food only
  if it could still reach its tail afterwards; otherwise it chases its tail the long way round until
  a safe path opens up. On the desktop it reached 1022 of 1024 cells in about 2.7 hours of play.
- **Sideways Tetris** plays itself: pieces come in at the left and fall right, in a well 10 cells
  across (3 px cells) and 42 deep. For each piece it tries every rotation and position and scores the
  result (stack height, holes, bumpiness, lines cleared). On the desktop it cleared about 400 lines an
  hour without losing.

`firmware/savers/host_test/` runs all three on a desktop for four simulated hours and prints how the
games did (the build line is at the top of its `test.cpp`).

Both games have a player seam (`Snake::steer`, `SideTetris::input`) for a Bluetooth game controller
later: a player's move takes over from the AI for 30 seconds.

### Keeping itself running

These are the fixes the MegaTree props needed, brought over:

- The radio is powered off for 250 ms and checked before use, and retried, because a warm reboot can
  leave the RM2 wedged.
- Core 1 (Bluetooth) beats a heartbeat while BTStack is working. If it stops for 30 s, core 0 reboots
  the board, at most 5 times in a row (then it leaves the lights running). Core 0 feeds the hardware
  watchdog.
- After any reboot the sign comes back in the mode and brightness it had. After a power cut it starts
  dark, as before.
- The log (`L`) is kept in RAM that survives a reboot, so you can see what led up to one.
- On the processor board the DS3231 has the time at boot, so the clock is right before the laptop
  connects. Every DS3231 transfer has a timeout, and the I2C bus is freed first.
- Core 1 never prints (it pauses core 0 for BTStack's flash writes); it logs, and core 0 prints the
  log between frames.

## Running the laptop app

```sh
cd laptop_app
python3 -m venv .venv && .venv/bin/pip install -r requirements.txt
.venv/bin/python -m officesign.main
```

Needs Python 3.10 or newer.

The app resends the time every hour (which also picks up daylight saving) and the weather every 30
minutes.

### Commands from the laptop

`python -m officesign.cmd` runs the sign's console commands over Bluetooth and prints what the sign
prints back:

```sh
.venv/bin/python -m officesign.cmd status
.venv/bin/python -m officesign.cmd brightness 8
.venv/bin/python -m officesign.cmd meeting 30 Bob --fun
.venv/bin/python -m officesign.cmd time          # set the sign's clock from the laptop's
.venv/bin/python -m officesign.cmd screensaver tetris
.venv/bin/python -m officesign.cmd send w s 34 40 28
```

The sign takes one Bluetooth connection. If the app is running, the command goes through it (POST
`/api/command`); if not, `cmd` connects to the sign itself for the one command. Firmware updates stay
on USB (`picotool load -f -x`): no WiFi needed at the office.

## Picking up newer PicoLEDs changes

The submodule is pinned to a specific PicoLEDs commit. To move it to the latest PicoLEDs `main`:

```sh
git submodule update --remote PicoLEDs
git add PicoLEDs
git commit -m "Update PicoLEDs"
git push
```

`git status` shows `modified: PicoLEDs (new commits)` when the pinned commit differs from what is
checked out. Running `git submodule update` (without `--remote`) puts it back to the pinned one.
