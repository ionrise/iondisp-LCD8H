# iondisp: open firmware for the Kunteng KT-LCD8H

## 1.7 for Lishui Hall 1.8 and 1.9

[Application update](firmware/1.7/lcd8h.bin) · [Full SWD image including loader](firmware/1.7/lcd8h_full.bin) · [SHA256](firmware/1.7/SHA256SUMS)

Checked in the offline simulations only, not yet on a display. The phase current and trip ranges follow the controller:

| Controller | Phase current | Phase trip | Limit shown |
|---|---|---|---|
| Lishui Hall 1.8 and older | up to 37.0 A | up to 37.58 A | drive current limit 30 A |
| Lishui Hall 1.9 (in development) | up to 50.0 A | up to 74.97 A | separate limits at low and at high speed |

The controller's own trip stays the ceiling. 1.9 always shows the trip in use instead of "Default".

Flash over SWD with an ST-Link. The display needs its normal supply; run the command and hold POWER until it says DONE:

```powershell
pip install pyocd
python tools/swd_flash.py 60 firmware/1.7/lcd8h_full.bin
```

Or over the display cable with a USB-UART adapter (controller unplugged, display on its own supply): `python tools/uart_flash.py COM5 firmware/1.7/lcd8h.bin`.
Neither erases the settings, the controller profile or the odometer. Afterwards remove all power including the ST-Link
and switch on again. Going back: the same commands with the files from `firmware/1.6-trip`.

Build with **make -B all FW_VER=1.7**, test with **make sim sim-kt sim-19 uisim**.

## 1.6-trip for Lishui Hall 1.8

[Application update](firmware/1.6-trip/lcd8h.bin) · [Full SWD image including loader](firmware/1.6-trip/lcd8h_full.bin) · [Matching Lishui branch](https://github.com/ionrise/EBiCS-ClaudesFork/tree/bench/dpwmmin-95)

Build with **make -B all FW_VER=1.6-trip**. Run **make sim sim-kt uisim** offline.
Use the application for an existing compatible loader. The full image also replaces the loader. On the M4 board remove all power including ST-Link after programming and check the version after restarting.

The Basic and Advanced groups have English and Czech labels. The drive page separates the profile request, drive cap and phase trip. The trip editor uses the owner ceiling and the tested Hall limit. A rejected range reloads the entire active block. Motor actions require fresh telemetry. The UI waits up to 6.5 seconds on startup and 4 seconds for a stationary settings transfer. A telemetry timeout still invalidates the link after 700 ms.


Custom firmware for the Kunteng **KT-LCD8H** colour display (ST7796 TFT, landscape 480×320). Two board revisions are
supported: `KT-LCD8H ... 2021-4-9` with a **MindMotion MM32F103RBT6**, and the newer one with an **Artery AT32F415**
(144 MHz).

> **Status (2026-12-15): in use on a bike with an EBiCS controller over IONRISE.** Graphical UI with five screens,
> Basic/Advanced menu, two-way settings sync with the controller, motor detect, UART bootloader for updates over the
> controller cable. The KT and Bafang (serial) protocols are implemented but not yet tried with a real KT or Bafang
> controller.
>
> Sister project for the Bafang DPC18 (CAN, STM32F205 and NXP i.MX RT boards):
> [ionrise/iondisp-dpc18](https://github.com/ionrise/iondisp-dpc18).

## Controller protocols

Set in the menu (Advanced > Controller > Protocol). All run over the display's controller cable (UART).

| Setting | Protocol | Status |
|---|---|---|
| **IONRISE** | IONRISE ([protocol/IONRISE_PROTOCOL.md](protocol/IONRISE_PROTOCOL.md)), for EBiCS controllers: live data, settings sync both ways, controller profile, motor detect | in use |
| **KT** | Kunteng, 9600 8N1: 13-byte frames to the controller every 100 ms, 12-byte replies | not tried with a KT controller |
| **BAFANG** | Bafang serial display protocol (BBS02 / BBSHD, as in bbs-fw), 1200 baud: speed, current, status / errors; assist, walk, light, speed limit | not tried with a Bafang controller |
| **AUTO** (default) | IONRISE; falls back to KT when no IONRISE controller answers within 3 s | |

## Prior art (checked Nov 2026)

There is **no existing open firmware for the LCD8H**:

- [OpenSource-EBike-firmware Color_LCD wiki: KT-LCD8H](https://github.com/OpenSource-EBike-firmware/Color_LCD/wiki/Kunteng-KT-LCD8H):
  photos of an *older* revision (STM32F103RCT6, 256 KB). The project chose the
  Bafang 850C/860C instead and never ported the LCD8H. The repo is archived.
- [consp/lcd8-re](https://github.com/consp/lcd8-re): an LVGL GUI for a *custom* display PCB (AT32/STM32H7)
  with VESC. Not Kunteng hardware.
- [romelec/KT_LCD8_override](https://github.com/romelec/KT_LCD8_override): an Arduino MITM between an LCD8 and a KT controller.
  It doesn't replace the firmware but has protocol notes.
- The KT protocol is documented by the KT-LCD3 OSF / stancecoke BMSBattery_S_controllers / EBiCS
  `display_kunteng.c` code.

## Board analysis (from photo)

| Part | Marking | Function |
|---|---|---|
| MCU | MindMotion **MM32F103RBT6** (LQFP64) | Cortex-M3, 128 KB flash, 20 KB RAM. STM32F103-like, but **UART/ADC registers differ** |
| Buck regulator | XLSEMI **XL7015E1** (TO-252-5) | battery (up to 80 V) → ~5 V; with 68 µH inductor ("680") and SS510-type Schottky |
| LDO | **CJT1117B-3.3** (SOT-223) | 5 V → 3.3 V for MCU + TFT |
| Electrolytic | 10 µF 63 V | buck input filter |
| 2nd inductor + "LEDK1-6" | | TFT backlight (6 LEDs) driver; the MCU switches/PWMs it |
| SOT-23 "C1815" | NPN transistors | level shifting / power-on / power-lock switching |
| TO-92 on long legs at "3(b)" | — | **looks like a repair bodge** replacing an SOT-23 transistor, probably in the power-switch path. Check it if power-on is flaky |
| FPC connector (~40-pin) | | TFT panel with 8080 parallel bus (no FSMC on this MCU, so it's GPIO bit-banged) |
| Top wires red/black/yellow/green/blue | | 5-wire controller cable: V+, GND, TX, RX, power-lock (blue) |
| Bottom-left wires | | external button pad (power / up / down) |
| Marked "+5V" / "DM" pads | | likely USB charge output (D−) |

## Before flashing: back up the stock firmware

SWD is on PA13 (SWDIO, LQFP pin 46) and PA14 (SWCLK, pin 49), with NRST on pin 7.
Look for the J1 test pads. Use a 3.3 V adapter and power the board from a bench supply.

**ST-Link Utility and CubeProgrammer refuse non-ST chips.** Use pyOCD with the MindMotion pack:

```powershell
pip install pyocd
pyocd pack install mm32f103rbt
pyocd cmd -t mm32f103rbt -c "savemem 0x08000000 131072 stock_lcd8h.bin"
```

If the target name differs, list the available ones with `pyocd pack find mm32f103`.

Or use OpenOCD with `tools/openocd-mm32f103-stlink.cfg`:
`openocd -f tools/openocd-mm32f103-stlink.cfg -c "init; reset halt; dump_image stock_lcd8h.bin 0x08000000 0x20000; exit"`

If the read fails, or the dump is all `00`/`FF`, **readout protection is on**.
Removing it mass-erases the chip and **destroys the stock firmware for good**.
Decide whether you accept that before going further.

## Finding the pin map

You have two ways to get it:

1. **From the stock dump (best).** Load it in Ghidra (ARM Cortex, little-endian, base 0x08000000)
   with the MM32F103 SVD. Find writes to the GPIOx_CRL/CRH/BSRR/ODR registers and to UART1 (0x40013800)
   or UART2 (0x40004400). The TFT init sequence shows up as a long run of command/data writes.
   It also gives you the panel's real init sequence.
2. **With a multimeter (continuity).** Buzz each FPC pin to MCU pins. The panel datasheet,
   found from the marking on the back of the TFT, names the pins: D0–D7/D15, CS, RS/DC, WR, RD, RESET, LEDK/LEDA.
   Then buzz the button pad wires, the controller TX/RX, and the battery divider (into an ADC pin, PA0–PA7/PC0–PC5).
   For the power-hold pin, follow the base of the C1815 that drives the XL7015 EN / power switch.

Then fill in `src/board.h` and build with `EXTRA_CFLAGS=-DBOARD_PINS_VERIFIED`.

**Bring-up tip:** with the debugger attached, read `g_lcd_id` after `lcd_init()`.
`0x009341` means ILI9341, `0x009488` means ILI9488, and `0x04xxxxxx` is the MIPI ID (ST7789 = `0x0485..52`).

## Build

You need the [Arm GNU Toolchain](https://developer.arm.com/downloads/-/arm-gnu-toolchain-downloads) (`arm-none-eabi-gcc`) and `make`:

```powershell
make EXTRA_CFLAGS=-DBOARD_PINS_VERIFIED
```

```powershell
make flash
```

`make` builds two images:

- `build/lcd8h_full.bin`: the bootloader and the application. Install it once over SWD (`make flash` or
  `python tools/swd_flash.py`).
- `build/lcd8h.bin`: the application alone, with a CRC trailer. Use it for updates over the cable.

## Firmware update over the cable (UART bootloader)

The first 8 KB of flash hold a bootloader (`boot/boot.c`); the application starts at `0x08002000`.
The layout and protocol are in `src/bootshare.h`. The bootloader starts the application only when its CRC-32
matches, so an interrupted update simply leaves the display in update mode. It never writes below the
application or into the data pages, so the settings, odometer and error log survive an update.

**Adapter:** a USB-UART ("USB-TTL") stick with 3.3/5 V logic, preferably **CP2102 or CP2102N** (its pins
tolerate 5 V), or a CH340 or FT232RL board with the jumper set to 5 V. Any of these does 115200 baud.

| Display cable | Adapter |
|---|---|
| GND | GND |
| TX (display to controller) | RX |
| RX (controller to display) | TX |
| V+ | not the adapter: battery or bench supply, display's rated voltage |

Disconnect the controller while flashing, because its TX would fight the adapter on the display's RX.
If the adapter gets no answers at all, add a 4.7–10 kΩ pull-up from its RX to its VCC: the display drives its
TX through a transistor and may rely on the controller's pull-up.

```powershell
python tools/uart_flash.py COM5
```

(or `make uflash PORT=COM5`). The tool asks the running firmware to reboot into the bootloader, at 9600 and at
1200 baud for Bafang mode. It switches to 115200 (falls back step by step to 19200, or use `--baud`), erases,
writes, checks the CRC and restarts the display. If the firmware doesn't react (old firmware, or a broken
one): switch the display off, **hold UP and press POWER**. The screen then shows FIRMWARE UPDATE. In update
mode POWER held for 2 s switches off. With a valid application it returns to it after 2 minutes without a PC.

On the AT32 board the CPU runs from a copy of the flash made at power-up. After an update the display
switches off: switch it on again to start the new firmware. That is also when the bootloader checks the CRC.

## Features (display)

- **Five screens** (POWER click): riding, live power, trip statistics, battery, motor (the motor screen only when the
  controller reports motor data)
- Anti-aliased Roboto text in 4 sizes, Czech and English (Basic > Display and language)
- Trip statistics: distance, ride time, average / maximum speed, energy (Wh), consumption (Wh/km); ride summary at switch-off
- Battery state of charge: start value from the resting voltage (Li-ion curve), then coulomb counting with the
  controller's current; cell count taken from the controller's full-charge voltage; range = remaining energy /
  consumption, "--" until 300 m have been ridden
- Night mode (backlight dimmed while the light is on), error log (newest 16, with odometer); a fault shows once, in red
  on the bottom line
- **IONRISE boot logo** with backlight fade-in
- Buttons: UP / DOWN = assist 0..PAS LEVELS (3..9), UP hold = light, DOWN hold = walk assist, POWER click = next screen,
  POWER hold = off on release. UP + DOWN held in the first 7 s = menu, later = INFO page (firmware, chip, controller,
  link, errors)
- Basic groups display, wheel, battery, drive, assistance and trip settings. Advanced groups controller
  settings, identification, calibration, motor control and error history. Live data stays on ride screen 5.
  Use UP or DOWN to select, POWER to open or confirm, and Back to return. Hold POWER to save and exit.
  During identification, DOWN requests a stop on supported controllers. Wait for the result before exiting.
- **Flash wear-levelling:** settings page rewritten only when a setting changes; odometer in a 128-entry
  append-only journal (one page erase per 128 saves)
- **Independent watchdog** (~2 s; frozen while a debugger halts the core). A crash reboots the display,
  which re-latches its own power.
- SWD stays available at all times, so no boot delay is needed
- `make uisim` renders every screen on the PC (build/ui_*.png); `make sim` / `make sim-kt` test the protocol code on the PC

The logo is generated with `python tools/mklogo.py assets/ionrise-logo-white.png 400 > src/logo_data.h`.

## Things to check on real hardware (marked VERIFY in code)

- `KT_TX_CRC_XOR` (default 2): it must match what your KT controller expects.
  If you run EBiCS in KT mode, compare it with `display_kunteng.c`.
- KT: meaning of controller byte B7 (flags) and the B9 temperature offset.
- Bafang serial: the whole protocol, against a real BBS controller.

## Preparing a new (stock) LCD8H

1. Wire SWDIO (pin 46 / PA13), SWCLK (pin 49 / PA14) and GND to the ST-Link; power the display, hold POWER.
2. `python tools/catch_halt.py 60` and power-cycle the display a few times while it runs: it catches the chip in
   the short window after power-up (the stock firmware turns SWD off), halts it, clears the MindMotion
   protection page, writes the factory option bytes back (RDP A5) and mass-erases the flash.
3. Power-cycle once (the cleared protection only takes effect then), keep POWER held, run `make flash`.
4. If the chip ever shows read protection (OBR bit 1 set, reads return 0, CPU lockup with a debugger):
   `python tools/restore_options.py`, power-cycle, `make flash`.

**Never chip-erase with the MindMotion flash algorithm** (pyOCD `erase`): on some chips it also erases the option
bytes, which turns read protection on at the next reset. `tools/pyocd_flash.txt` only erases the pages it writes,
which also keeps the settings, odometer and error log.

## Flashing notes (learned on real hardware, 2026-11-23)

- **Use pyOCD with MindMotion's pack (`mm32f103rbt`).** OpenOCD's `stm32f1x` driver rejects the chip,
  because its DBGMCU ID register reads 0. Raw register-level programming through an ST-Link didn't work either.
- **The stock firmware had MindMotion code protection on.** The word `0x7F80` at `0x1FFE0000` scrambles
  flash reads while a debugger is attached, and the stock firmware disables SWD shortly after boot.
  Clearing it (option-erase of the page at `0x1FFE0000`) only took effect **after a power-cycle**.
  Only after that did programming verify.
- **Don't write `AFIO->MAPR` SWJ_CFG = 0b010 on this chip.** On STM32 that means "JTAG off, SWD on",
  but on the MM32 it locked out SWD. `board_init()` now waits about 3 s before touching any pins,
  so a debugger can always attach after power-up. There's no NRST wire on this board.
- **`make flash` works while the display runs, no button needed** (`tools/pyocd_flash.txt`): it halts the CPU
  without a reset (a reset would release the power latch PA4 and switch the display off), stretches the
  watchdog to ~26 s over SWD, switches the clock back to the 8 MHz internal oscillator (MindMotion's flash
  algorithm fails at 72 MHz), erases, programs, verifies and only then resets.
- Flash with `make flash`, then `python -m pyocd cmd -t mm32f103rbt -c "compare 0x08000000 build/lcd8h_full.bin"` to verify.

First run, with placeholder pins: the firmware boots, SysTick runs at exactly 1 ms (so F_CPU = 8 MHz is right),
settings load, UART1 is configured, and SWD stays alive. `g_lcd_id` reads `0xD3D3D3`, meaning the LCD data
bus isn't on PB0–PB7. No KT frames were received yet, so the pins are still to be traced.

## Pin map found by SWD probing (2026-11-23)

| Function | Pin | How it was found |
|---|---|---|
| TFT controller | **ST7796** (ID4 `0x7796`), 320×480 | read via `0xD3` over the probed bus |
| TFT data D0–D15 | **PB0–PB15** (16-bit 8080) | panel drives all PB lines when CS+RD are low |
| TFT RD / WR / DC / CS | **PC8 / PC9 / PC10 / PC11** | only combination that returns a valid ID; sleep-out changes status 0x08→0x98 |
| TFT reset | none on the MCU (RC reset) | no candidate pin resets the panel |
| Backlight | **PA7** = brightness PWM (TIM3_CH2, 1 kHz) + **PA8** = driver supply on/off (RC delayed, no PWM) | blink and dimming tests on the display |
| Keypad lines | PC0, PC1, PC2, PC6, PC7 (external pull-ups) | pull test; which button is which is still unknown, shown live on screen as `KEYS ...` |
| Controller TX | PA9 (likely), drives a transistor base | sits at ~0.6 V |
| USB 5 V output | not switched by the MCU: stays on whenever the display is on | every free pin driven high and low while a phone charged (2026-11-24) |
| Battery sense | **PA5** / ADC ch5, divider ≈31.4:1 (2001 counts at 50.6 V, `vbat_cal` = 103550) | settled ADC read; only PA0–PA7 have ADC on this chip (vendor SVD) |
| Power latch | **PA4** (active high) | board stays on only while PA4 is high |

JTAG must be disabled (`AFIO_MAPR` SWJ_CFG = 0b010) to use PB3/PB4. SWD keeps working with that setting on this chip.
The probing scripts are in `tools/` (`pinscan.tcl`, `rdscan.tcl`, `wrscan.tcl`, `idfull.tcl`, `rstscan.tcl`).

## LCD8H 1.3 field weakening

Advanced > Field weakening. Controller 1.6 supports 30,000 electrical RPM, 12 A weakening, 10 A battery, ramp and voltage threshold. 1.5 fixes the battery limit at 10 A. On 1.4 weakening remains unavailable. Starred changes require controller restart.

## LCD8H 1.4-sync

Explicit local save can re-enable field weakening on a supporting controller. A stale imported profile cannot turn it on from zero. The display checks the controller after reboot and reports rejected or adjusted settings. On Lishui 1.7, cancelling identification with DOWN requires a controller restart. Check for faults before restarting.
