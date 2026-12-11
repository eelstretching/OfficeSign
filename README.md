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

## Running the laptop app

```sh
cd laptop_app
python3 -m venv .venv && .venv/bin/pip install -r requirements.txt
.venv/bin/python -m officesign.main
```

Needs Python 3.10 or newer.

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
