# Pico logic analyzer with PC and CYD front ends

Build guide for a Raspberry Pi Pico (RP2040) logic analyzer that works with
**PulseView on Fedora** over USB and, independently, with a **CYD**
(ESP32-2432S028R "Cheap Yellow Display") as a stand-alone touch-screen viewer.

The firmware is this fork of [sigrok-pico](https://github.com/pico-coder/sigrok-pico)
(branch `CYD`). It is the upstream baseline firmware plus a second host port on
UART0 (GP0/GP1). Both hosts speak the same sigrok-pico protocol; the one that
talks to an idle Pico gets it.

```mermaid
flowchart LR
  T[Circuit under test] -->|D2-D22, A0-A2| P[Pico<br/>sigrok-pico firmware]
  P <-->|USB CDC| PC[Fedora<br/>PulseView / sigrok-cli]
  P <-->|UART 2 Mbaud<br/>GP0/GP1 to CN1| C[CYD<br/>ESP-IDF app]
```

Contents

1. [Parts](#1-parts)
2. [Electrical rules](#2-electrical-rules)
3. [Build the analyzer board](#3-build-the-analyzer-board)
4. [Fedora software and build tools](#4-fedora-software-and-build-tools)
5. [Build and flash the Pico firmware](#5-build-and-flash-the-pico-firmware)
6. [Use it with PulseView](#6-use-it-with-pulseview)
7. [Connect the CYD](#7-connect-the-cyd)
8. [Build and flash the CYD app](#8-build-and-flash-the-cyd-app)
9. [Use the CYD app](#9-use-the-cyd-app)
10. [Limits](#10-limits)
11. [Troubleshooting](#11-troubleshooting)
12. [What this fork changes](#12-what-this-fork-changes)

---

## 1. Parts

| Part | Qty | Notes |
|---|---:|---|
| Raspberry Pi Pico or Pico H (RP2040) | 1 | Not Pico 2 |
| Perfboard, 20 rows (A-T) x 14 columns, isolated pads | 1 | Layout in section 3 |
| 1 kΩ resistor, 1/4 W | 31 | 24 series + 5 divider + 2 CYD link |
| Male headers 20-pin | 2 | If the Pico has none |
| 3-pin male header | 1 | CYD connection (A1/B1/C1) |
| Micro-USB **data** cable | 1 | |
| Probe leads / grabbers | as needed | Label them |
| CYD, ESP32-2432S028R | 1 | Optional |
| JST 1.25 mm 4-pin to Dupont cable | 1 | Usually shipped with the CYD |
| Second USB power source | 1 | For stand-alone CYD use (section 7.3) |
| Multimeter | 1 | For the checks below |

## 2. Electrical rules

The RP2040 is **not 5 V tolerant**. Absolute maximum at any GPIO/ADC pin is
3.3 V + 0.5 V = 3.8 V. Logic thresholds at the pin: high ≥ 2.0 V, low ≤ 0.8 V.

![Input circuits](inputs.svg)

| Inputs | Circuit | Signal range at probe | Logic thresholds at probe | Load on target |
|---|---|---|---|---|
| D6-D22, A0, A1 | 1 kΩ series | 0-3.3 V | high ≥ 2.0 V, low ≤ 0.8 V | none (CMOS input) |
| D2-D5 | 1 kΩ series + 1 kΩ to GND | 0-5 V (≤ 6.6 V) | high ≥ 4.0 V, low ≤ 1.6 V | 2 kΩ to GND |
| A2 | 1 kΩ series + 1 kΩ to AGND | 0-6.6 V | - | 2 kΩ to GND |

Consequences:

- **5 V channels (D2-D5) only work with push-pull outputs.** A pulled-up or
  open-drain line (I2C, 1-Wire, reset lines with a 4.7-10 kΩ pull-up) is
  pulled down by the 2 kΩ: a 4.7 kΩ pull-up to 5 V only reaches 1.5 V. The
  analyzer then reads low and the target bus stops working.
- **3.3 V signals on D2-D5 read as random**: 3.3 V / 2 = 1.65 V is between the
  thresholds. Use D6 and up for 3.3 V.
- Old TTL outputs (74LS, high level guaranteed only to 2.7 V) do not reach
  the 4.0 V threshold. 5 V CMOS outputs do.
- **Channels are enabled contiguously from D2.** Capturing a 3.3 V signal on D6
  also captures D2-D5 (they read low through their 1 kΩ to ground). That costs
  speed: 1-4 digital channels use the fastest (RLE) mode, 5 or more do not.
- A2 reads half the input. The firmware reports A2's scale doubled, so
  PulseView and the CYD both display the **input** voltage, 0-6.53 V full
  scale, about 51 mV per step. (Configured with `A2_DIV`, section 5.)
- Analog values are 7-bit (128 steps). This is not a calibrated oscilloscope.
- **Common ground**: connect the target ground to Pico GND (or AGND for A2).
  USB ties Pico ground to the computer. Nothing is isolated: no mains,
  mains-referenced circuits, negative voltages or RS-232.
- Power the Pico before the target drives its inputs. A powered 5 V target on an
  unpowered Pico pushes about 2 mA per channel into the pin's protection diode.

## 3. Build the analyzer board

Layout reference: [perfboard-layout.png](perfboard-layout.png) (component
side, USB at the top, rows A-T = Pico pins 1-20 on the left and 40-21 on the
right; the left header sits in column 4, the right header in column 11).

> The drawing shows the 3.3 V-only version: its "0-3.3 V ONLY" banner and the
> note that the resistors do not convert 5 V describe that version. Add the
> five divider resistors and the CYD header described below.

### 3.1 Series resistors (as in the drawing)

Every probe pad connects to its Pico pin through its own 1 kΩ:

| Channel | Pico pin | Resistor | | Channel | Pico pin | Resistor |
|---|---|---|---|---|---|---|
| D2 (5 V) | GP2, 4 | D1-D4 | | D16 | GP16, 21 | T11-T14 |
| D3 (5 V) | GP3, 5 | E1-E4 | | D17 | GP17, 22 | S11-S14 |
| D4 (5 V) | GP4, 6 | F1-F4 | | D18 | GP18, 24 | Q11-Q14 |
| D5 (5 V) | GP5, 7 | G1-G4 | | D19 | GP19, 25 | P11-P14 |
| D6 | GP6, 9 | I1-I4 | | D20 | GP20, 26 | O11-O14 |
| D7 | GP7, 10 | J1-J4 | | D21 | GP21, 27 | N11-N14 |
| D8 | GP8, 11 | K1-K4 | | D22 | GP22, 29 | L11-L14 |
| D9 | GP9, 12 | L1-L4 | | A0 | GP26, 31 | J11-J14 |
| D10 | GP10, 14 | N1-N4 | | A1 | GP27, 32 | I11-I14 |
| D11 | GP11, 15 | O1-O4 | | A2 (5 V) | GP28, 34 | G11-G14 |
| D12 | GP12, 16 | P1-P4 | | | | |
| D13 | GP13, 17 | Q1-Q4 | | Ground | | |
| D14 | GP14, 19 | S1-S4 | | GND lead | GND, 3 | wire C1-C4 |
| D15 | GP15, 20 | T1-T4 | | AGND lead | AGND, 33 | wire H14-H11 |

Probe pads are column 1 (left) and column 14 (right). Wires run on the
underside; resistors on the component side. Keep columns 5-10 clear: they are
under the Pico. If a header hole is too tight for a resistor lead, end the
resistor in column 3 (or 12) and bridge 3-4 (12-11).

### 3.2 5 V dividers on D2-D5 and A2

Add a 1 kΩ from the **Pico side** of each of these series resistors to ground:

| Channel | Divider resistor from | To |
|---|---|---|
| D2, D3, D4, D5 | the GP2-GP5 pin (rows D-G, column 4 side) | GND (C4, pin 3, or H4, pin 8) |
| A2 | the GP28 pin (G11 side) | AGND (H11, pin 33) |

Route them on the underside with insulated wire to the nearest ground pad.
Mark D2-D5 and A2 as **5 V** on the probe labels and every other lead as
**3.3 V ONLY**.

### 3.3 CYD link (rows A-C, column 1)

GP0 (pin 1, A4) and GP1 (pin 2, B4) are unused by the probe harness. Fit them
like probe channels, plus a 3-pin header in column 1:

| Part | Position | Purpose |
|---|---|---|
| 1 kΩ | A1-A4 | Pico TX (GP0) to CYD RX |
| 1 kΩ | B1-B4 | CYD TX to Pico RX (GP1) |
| 3-pin male header | A1, B1, C1 | TX, RX, GND (C1 is already GND via C1-C4) |

The 1 kΩ resistors limit current if one board is powered and the other is not,
or if the cable is plugged in wrongly. At 2 Mbaud they cost nothing (time
constant about 10 ns against a 500 ns bit).

### 3.4 Checks before power-up

With USB disconnected, measure with the multimeter:

| Measure between | Expect |
|---|---|
| D6-D22, A0, A1 probe pad and its Pico pin | 1.0 kΩ |
| D2-D5, A2 probe pad and its Pico pin | 1.0 kΩ |
| D2-D5, A2 probe pad and GND | 2.0 kΩ |
| D2-D5, A2 Pico pin and GND | 1.0 kΩ |
| D6-D22, A0, A1 probe pad and GND | open (no low reading) |
| A1 (header) and GP0, B1 and GP1 | 1.0 kΩ |
| C1 and GND | 0 Ω |
| Neighbouring probe pads | open |
| 3V3 OUT (pin 36) or VBUS (pin 40) and GND | not a short |

A meter's ohms range can partly forward-bias the RP2040's protection diodes,
so readings that involve the Pico pins may be a little lower than listed.
What matters is that no reading is near 0 Ω where kΩ is expected.

## 4. Fedora software and build tools

Everything below runs from the repository root as your normal user.
`make help` lists all targets.

```bash
make deps        # dnf: cmake, ninja, ARM GCC, ESP-IDF prerequisites (sudo)
make pulseview   # PulseView + sigrok-cli nightly AppImages in ~/.local
make test        # host test of the CYD's protocol decoder
```

`make deps` installs `git cmake ninja-build python3 gcc gcc-c++ make
arm-none-eabi-gcc-cs arm-none-eabi-gcc-cs-c++ arm-none-eabi-newlib flex bison
gperf ccache dfu-util libusb1`.

Downloaded SDKs live in `~/.cache/sigrok-pico-cyd/` (pico-sdk, picotool,
ESP-IDF); ESP-IDF's toolchain goes to `~/.espressif/`. Delete those
directories to remove them.

`make pulseview` installs per-user AppImages, not Fedora's older `pulseview`
package (which predates sigrok-pico support). Start PulseView with
`~/.local/bin/pico-pulseview`. If FUSE cannot mount the AppImage:
`APPIMAGE_EXTRACT_AND_RUN=1 ~/.local/bin/pico-pulseview`.

## 5. Build and flash the Pico firmware

```bash
make pico
```

The first run clones pico-sdk 2.1.0 (with TinyUSB) and builds picotool; later
runs only compile. Result: `out/sigrok-pico-cyd.uf2` (validated as an RP2040
UF2; its SHA-256 is printed).

Build options (environment variables):

| Variable | Default | Meaning |
|---|---|---|
| `HOST_UART` | `ON` | UART host port on GP0/GP1; `OFF` gives upstream behaviour |
| `HOST_UART_BAUD` | `2000000` | Must match the CYD app (`make cyd-menuconfig`) |
| `A0_DIV`, `A1_DIV`, `A2_DIV` | `100`, `100`, `200` | Analog input divider ratio x100 |

Example: `HOST_UART_BAUD=3000000 make pico`.

Flash:

1. Unplug the Pico; disconnect the target circuit.
2. Hold BOOTSEL, plug in USB, release. The `RPI-RP2` drive appears; open it in
   Files so it is mounted.
3. `make pico-flash` (or `make pico-flash PICO_MOUNT=/run/media/$USER/RPI-RP2`
   if mounted elsewhere; `lsblk -o NAME,LABEL,MOUNTPOINTS` shows it).

The script refuses anything that is not an RP2040 in BOOTSEL mode. The drive
disappears when the Pico reboots into the analyzer; the LED blinks "P" in Morse
code (short, long, long, short).

## 6. Use it with PulseView

1. Find the Pico's serial port: `ls -l /dev/serial/by-id/` (a
   `usb-Raspberry_Pi_...` entry pointing to `ttyACMx`).
2. Grant your desktop session access (once):
   `make serial-access PICO_PORT=/dev/ttyACM0`, then unplug and replug.
   This installs a udev rule for Raspberry Pi USB serial devices only.
3. Check: `make diagnose PICO_PORT=/dev/ttyACM0` (hashes, Pico driver,
   device scan).
4. `~/.local/bin/pico-pulseview` → Connect to Device → driver "RaspberryPI
   PICO" → serial port → Scan → select.
5. Enable channels contiguously from D2. Start with D2 alone, 100 kS/s,
   10 000 samples, no trigger.

Command-line capture (D2-D5, 1 MS/s, 20 000 samples):
`bash fedora/capture-example.sh /dev/ttyACM0 test.sr`.

Sample rate and channels: see section 10.

## 7. Connect the CYD

### 7.1 Connector

The CYD has three 4-pin JST 1.25 mm connectors. Use **CN1**:

| CN1 pin | Function | Connect to |
|---|---|---|
| GND | ground | Pico GND: header C1 |
| IO22 | CYD UART RX | Pico TX: header A1 (GP0 via 1 kΩ) |
| IO27 | CYD UART TX | Pico RX: header B1 (GP1 via 1 kΩ) |
| 3.3V | CYD 3.3 V | **nothing** |

The pin order differs between CYD batches and cables: read the silkscreen next
to CN1 and check with the multimeter (CYD powered: 3.3 V between the 3.3V and
GND pins). Never join the two boards' 3.3 V supplies.

![CYD wiring](cyd-wiring.svg)

### 7.2 Without soldering

With the header from section 3.3 the cable plugs straight on: its Dupont ends
go onto A1 (TX), B1 (RX) and C1 (GND). The fourth lead (3.3V) stays loose;
cover it with tape or heat-shrink.

Temporary alternative without touching the perfboard: put the two 1 kΩ
resistors on a small breadboard and use female-male jumpers to Pico pins 1
(GP0), 2 (GP1) and 3 (GND), if those header pins are reachable.

### 7.3 Power

Each board needs its own supply:

- **With the PC**: the Pico is powered by its USB cable to the PC. The CYD
  can stay connected; power it from any USB port or charger.
- **Stand-alone**: power the Pico's USB from a phone charger or power bank,
  and the CYD from another port. A two-port charger is the simplest. The
  firmware runs the same with no computer attached.

Single-supply option (needs a second JST cable): CYD connector **P1** has `VIN`
(5 V when the CYD is USB-powered) and GND. Connect `VIN` → Schottky diode
(1N5817, anode at VIN) → Pico **VSYS** (pin 39). The diode stops the Pico's USB
5 V from feeding back into the CYD when both are plugged in. Leave P1's TX/RX
(the CYD's console UART) unconnected. Measure VIN first: it should be 4.6-5.1 V.

### 7.4 Using both hosts

The Pico serves one host at a time. A host takes over only when the Pico is
idle and the other host has been silent for one second. A PulseView capture is
never disturbed by the CYD, and vice versa; a host that tries during the other
host's capture gets no answer (PulseView: "scan failed"; CYD: "No Pico"). Try
again when the other is done.

## 8. Build and flash the CYD app

Serial access to the CYD (CH340 USB serial, usually `/dev/ttyUSB0`; some
boards have a CH9102 that shows as `/dev/ttyACM*`):

```bash
ls -l /dev/serial/by-id/          # find the CYD port
sudo usermod -aG dialout "$USER"  # once; log out and back in
```

Build and flash:

```bash
make cyd                               # first run fetches ESP-IDF v5.5.6 (~1-2 GB)
make cyd-flash CYD_PORT=/dev/ttyUSB0
make cyd-monitor CYD_PORT=/dev/ttyUSB0 # optional log output; exit with Ctrl+]
```

If flashing does not start, hold the CYD's BOOT button, press and release RST,
release BOOT, and repeat `make cyd-flash`.

Settings (`make cyd-menuconfig` → "CYD Pico analyzer"), then `make cyd`:

| Option | Default | When to change |
|---|---|---|
| UART baud rate | 2000000 | Only together with `HOST_UART_BAUD` of the firmware |
| TX / RX GPIO | 27 / 22 | Using another connector |
| Display controller | ILI9341 | Two-USB "CYD2USB" boards: ST7789 |
| MADCTL | 0x28 | Image mirrored/upside down (try 0xE8, 0x48, 0x88) or red/blue swapped (toggle 0x08) |
| Invert colours | off (ILI9341) | Colours look negative |
| Display SPI clock | 40 MHz | Corrupted image: lower it |
| 5 V digital mask | 0xF | Label colour of divided digital inputs (bit 0 = D2) |

## 9. Use the CYD app

### Start-up

The splash screen says "Hold the screen now to calibrate touch" for 1.5 s.
Calibration runs automatically the first time: press and hold each of the
three crosses (top left, top right, bottom left). It is stored in flash.
Hold the screen during start-up, or use CH → "Calibrate touch", to redo it.

The app then identifies the Pico. The status line shows "Pico ready: 21
digital, 3 analog" or "No Pico: check wiring, power, firmware".

### Main screen

```
+----------------------------------------------------+
| 1MS/s 20k D2-9 A2                            READY |  settings / state
| A 1.234ms B 2.345ms d 1.111ms 900.090Hz            |  cursors or message
+----+-----------------------------------------------+
| D2 | ‾‾‾|___|‾‾‾|___|‾‾‾                           |
| D3 | ___|‾‾‾‾‾‾‾|_______                           |  traces
| A2 | /\/\/\/\/\                                    |
+----+-----------------------------------------------+
| RUN | RATE | LEN | CH |  -  |  +  | FIT           |  buttons
+----------------------------------------------------+
```

| Action | Effect |
|---|---|
| RUN / STOP | Start a capture with the current settings / stop it early |
| RATE | Sample rate; rates the analog setup cannot do are greyed out |
| LEN | Samples per capture; sizes beyond memory are greyed out |
| CH | Number of digital channels (D2-Dn), A0/A1/A2 on/off, touch calibration |
| `-` / `+` / FIT | Zoom out / in (about cursor A if visible) / whole capture |
| Drag sideways | Pan in time |
| Drag up/down | Scroll channels (when they do not all fit) |
| Tap trace area | Cursor A, then cursor B; the second line shows times, Δt and 1/Δt |
| Hold trace area | Clear cursors |

With only cursor A set, the second line shows the digital value at A
(hex, bit 0 = D2); analog lanes show their voltage at A in the label column.
Orange labels mark inputs with a 5 V divider. The RGB LED is blue during a
capture and red after an error.

Settings are stored in flash and survive power cycles.

## 10. Limits

| | PulseView (USB) | CYD (UART 2 Mbaud) |
|---|---|---|
| Link throughput | about 1 MB/s | about 200 kB/s |
| Max sample rate | 120 MS/s (1-4 digital channels) | same |
| Samples per capture | millions (streamed) | up to 200 k; analog about 96 k / channel count |
| Digital storage | unlimited | about 12 000 signal changes (runs) |
| Protocol decoders, triggers | yes | no |

- **Captures that fit in the Pico's 220 kB buffer run at the full sample
  rate on both hosts.** The buffer is shared by the enabled channels: 1-4
  digital channels take 4 bits per sample, 5-8 take 1 byte, 9-16 take 2 bytes,
  17-21 take 4 bytes, and each analog channel 1 byte. Longer captures stream
  while sampling and abort with an overflow if the link cannot keep up; the CYD
  reaches that point at lower rates than USB.
- Analog: one channel up to 400 kS/s (500 kS/s hits the firmware's ADC divisor
  limit), two up to 200 kS/s, three up to 160 kS/s. Mixed digital and analog
  rates must divide 24 MHz. The CYD only offers valid rates.
- The firmware rounds sample counts up to a multiple of 4 (minimum 16).
- The CYD keeps digital data as runs of unchanged values. Busy signals over long
  captures can fill this; the capture then stops early with "Memory full".

## 11. Troubleshooting

| Symptom | Cause / action |
|---|---|
| No RPI-RP2 drive | Hold BOOTSEL while plugging in; use a data cable |
| `make pico` fails fetching picotool | Needs internet on first build; or install picotool 2.1.0 and rerun |
| PulseView: no Pico driver | Use `~/.local/bin/pico-pulseview`, not Fedora's `pulseview` |
| PulseView: permission denied | `make serial-access PICO_PORT=...`, replug |
| PulseView scan fails right after CYD use | Wait 1 s (host switch), scan again |
| CYD: "No Pico" | Pico powered? TX/RX crossed (A1→IO22, B1→IO27)? GND connected? Pico flashed with this firmware (not upstream UF2)? Same baud on both? |
| CYD: "Pico rejected 'R...'" | Rate not accepted; pick another |
| CYD: "Pico overflow" | Capture too large for the buffer at this rate: fewer samples, lower rate, or fewer channels |
| CYD: "BYTES LOST" | UART errors: shorter or better cable; lower baud on both sides |
| CYD: "Memory full after N samples" | Signal changes too often for the capture length: fewer samples or a lower rate |
| CYD: white, mirrored or negative image | Display controller / MADCTL / invert in `make cyd-menuconfig` |
| CYD: touch is offset | Calibrate (CH → Calibrate touch, or hold the screen at start-up) |
| D2-D5 always low on an I2C bus | Expected: the dividers load pulled-up lines (section 2) |
| D2-D5 random on 3.3 V logic | Expected: use D6 and up for 3.3 V signals |
| Analog A2 shows half the voltage | Firmware built with `A2_DIV=100`; rebuild with the default |

## 12. What this fork changes

Firmware (`pico_sdk_sigrok/`):

- `host_link.c/h` (new): host transport. USB CDC as before, plus UART0 on
  GP0/GP1 when built with `SIGROK_HOST_UART=ON`. Characters with UART errors
  (unpowered or unplugged CYD) are ignored; RX has a pull-up.
- The debug UART output on GP0 is disabled when the UART host port is on.
- `SIGROK_PICO_MODE` (CMake) selects the channel mode; this fork builds baseline
  (21 digital + 3 analog). Upstream's header default is the 32-channel mode.
- `SIGROK_Ax_DIV_X100`: analog input divider, reported via the analog scale.
- Fixed upstream no-op statements `state == IDLE;` (should be assignments) in
  `reset()` and in the '+' handling of the ABORTED and STARTED states. A `*`
  from the host now really resets a running capture.

CYD app (`cyd_app/`, ESP-IDF 5.5): `link.c` speaks the protocol (identify,
channel/rate/limit commands, `F` fixed-sample capture, `+` stop), `srdecode.c`
decodes the stream (both RLE formats, analog slices, end byte count),
`capture.c` stores it, `ui.c` draws it with `lcd.c` (ILI9341/ST7789 via
esp_lcd, two 20-line DMA strips) and `touch.c` (XPT2046). The decoder is
tested on the PC against ports of the firmware's encoders: `make test`.

Font: X11 misc-fixed 6x10 (public domain), converted with `tools/bdf2c.py`.
