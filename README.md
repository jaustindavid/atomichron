# atomichron

A Wi-Fi-synced clock that replaces two "atomic" radio clocks which lost
their sync and kept ticking as if nothing were wrong. Spun out of the
critterchron sandbox on 2026-12-18; it shares no code with critterchron,
though it can report to the same Stra2us service.

Everything below is design intent from the kickoff conversation. Nothing
has been built or measured yet. Current, battery-life and lifetime
figures are estimates from memory and rough arithmetic.

## Goals

- Parts cost under $100 per clock.
- More than a year between charges, on USB-chargeable cells (no pouch
  cells).
- Display changes once a minute, accurate to within 60 seconds.
- Time, timezone and DST come from the network. No user interface.
- **Never wrong-but-plausible.** If it can't trust its time, it stops or
  blanks; it does not keep ticking.

## Two builds

### A. Mechanical hands (ATtiny85 + Photon 2)

A stock quartz movement with its PCB removed. An ATtiny85 on a 32.768 kHz
watch crystal drives the coil directly from two pins (alternating
polarity, about 30 ms per step, series resistor sized on the bench). A
Photon 2 hibernates and sends one pulse a day on a single wire.

How the sync works:

- The tiny counts steps since the last pulse, modulo 43,200 (one trip
  round a 12-hour dial). It never knows the time of day.
- The Photon pulses at the same local wall-clock time every day (03:00).
  The rising edge means "your count should be zero now".
- Behind: the tiny fires extra steps quickly. Ahead: it skips ticks. The
  movement cannot run backwards.
- DST falls out for free: a 23-hour day looks like an early pulse (jump
  3,600 steps), a 25-hour day looks like a late one (hold an hour).
- First pulse after power-up is adopted as the reference with no
  correction, because the count is meaningless until then.
- The user sets the hands once with the movement's own knob.

Pulse protocol (one wire, 100 kΩ pull-down, timing taken from the rising
edge, anything outside the windows ignored as a glitch):

| Meaning | Length | Accept window |
|---|---|---|
| Sync | 100 ms | 70–130 ms |
| Halt (battery low) | 300 ms | 250–350 ms |
| Start (battery recovered) | 500 ms | 450–550 ms |

Failure behavior:

- **Battery low:** Photon sends halt. The tiny stops the hands and
  discards its count. No automatic catch-up after charging; the user sets
  the hands again, as with any battery change.
- **After charging:** while halted, the Photon wakes hourly and sends
  start once the voltage recovers. A power switch does the same thing.
- **No sync for about 30 days:** the tiny stops the hands. Crystal drift
  is about 2 s/day, so that is roughly the 60-second budget.
- **Slipped hands:** not detected in the base build. Optional fix is one
  Hall sensor read by the Photon at 03:00 (minute hand should be at 12).

ATtiny85 pin plan (the whole chip runs from the watch crystal; Timer0
gives an exact 128 Hz tick):

| Pin | Use |
|---|---|
| 1 | reset, unconnected |
| 2, 3 | crystal (load caps to ground only if it won't start without) |
| 4 | ground |
| 5 | coil A, via series resistor |
| 6 | coil B |
| 7 | sync in from Photon, 100 kΩ to ground |
| 8 | 3.3 V from the Photon's 3V3 pin, 0.1 µF to ground |

Pull the chip from its socket to program it; the coil sits on the
programming pins. Once fused for the crystal, ISP must run very slowly.

Power: battery pack → TP4056 board with protection (B+/B−) → OUT+/OUT− →
Photon 2 battery input → 3V3 pin → ATtiny. Charge through the TP4056's
USB-C port. Pack on hand: PKCELL ICR18650 6600 mAh 1S3P.

Estimated draw: about 3,000–3,500 mAh/yr (coil ~1,300, Photon hibernate
~900, self-discharge and the rest).

### B. E-paper digits

One small e-paper panel per digit, portrait, colon printed on the
faceplate. Only the minutes-ones digit updates every minute.

- Parts on hand: Waveshare 2.9" modules, rev 2.1, 296×128 (active area
  about 67 × 29 mm), 4-wire SPI. Also some 2.7" HATs, usable for hours
  only if they are the older panel without partial refresh.
- Wiring: MOSI, SCK, DC and RST shared; one CS and one BUSY per panel.
  Two digits = 8 GPIOs, four = 12.
- Library: GxEPD2 (supports Particle and ESP32).
- Panel care: partial refresh for minute ticks, full refresh rarely
  (hourly at most), sleep or power off the panel after every update,
  redraw only changed segments, stock waveform, out of direct sun. Make
  the ones digit easy to swap; it is the wear item.
- Deployment chip: the Photon 2 is fine for prototyping but drains the
  pack in under a year when waking every minute. An ESP32-C6 is the
  likely final choice.
- Measure the module's standby current; switch its power from a GPIO if
  the breakout leaks.

## Device naming

Clocks are named `<name>_<animal>`, alliterative, like the critterchron
raccoons and tanuki. The animal says what the clock is built on:

- **fisher** — Photon-based (first: `felix_fisher`)
- **marten** — ESP-based

## Firmware in this repo

- `fw/fisher/` — battery e-paper clock on a Photon 2: one 2.9" panel in
  landscape showing HH:MM, redrawn every 90 s and running up to a minute
  fast by design. The header comment explains the schedule.
- `fw/marten/` — the same clock on an ESP32 (first target: Seeed XIAO
  ESP32-C6; the XIAO ESP32-C3 also builds, selected by `MARTEN_BOARD`
  in the device header). Deep sleep between redraws, NTP for time, a
  self-tuning correction for the sleep oscillator's drift, Wi-Fi
  credentials from the device header, flashing over USB. Shares fisher's Stra2us and
  crypto sources; its panel and drawing code is still a hand-kept copy.
  No battery sensing until a voltage divider is fitted.
  Without Stra2us it is still a clock (time by NTP, no weather), and the
  strip then shows a Wi-Fi mark in the weather's place. Two options, both
  off by default: `open_wifi` lets a clock that cannot get the time over
  its own network borrow an open one (the face marks it), and
  `wobble_min_seconds` / `wobble_max_seconds` let the shown time drift
  about the true time, as critterchron's clocks do.
- `fw/stepper/` — the two-handed mechanical clock on a Photon 2
  (florence_fisher): one geared stepper drives both hands at 16 steps a
  minute through the printed gear train. Always powered, always online.
  It keeps a count of where the hands are, saved across restarts; until
  the Hall home sensor is fitted it has to be told once with
  `particle call <device> hands HH:MM`. Build with
  `make ota-stepper DEVICE=florence_fisher`.
- `proto/coil/` — ATtiny85 test for a quartz movement's coil: a button
  steps through pulse lengths and step rates, one full turn of the
  minute hand (3,600 steps) at a time, to find what the movement needs. Runs on the chip's factory clock, so it
  burns in the programmer socket with no fuse changes. `make flash` in
  that folder (needs `arduino-cli core install arduino:avr`).
- `proto/digit/` — one big digit on one panel, for judging proportions.
- `proto/hand/` — 28BYJ-48 stepper test for the 24-hour hand, with a
  battery-voltage reading.

Build and flash a fisher clock with the Makefile:

    make flash DEVICE=felix_fisher     # compile + flash over USB
    make ota   DEVICE=felix_fisher     # compile + flash over Wi-Fi

    make flash-marten DEVICE=monte_marten PORT=/dev/cu.usbmodemXXXX

A sleeping clock cannot be flashed: press RESET and flash within two
minutes. The prototypes build directly, e.g.
`particle compile p2 proto/hand --saveTo hand.bin`.

## Bench results

- **28BYJ-48 stepper (2026-12-19).** Cannot be stalled by hand at 5 V or
  straight from a lithium cell (about 3.8 V through the ULN2003 board),
  holds firmly with the coils off, and is inaudible at a few steps a
  minute. This kit's motors are true 64:1: 4096 steps per turn.
- **Quartz movement coil (2026-12-21).** Coil measures 207 ohms. Driven
  from 3.3 V by `proto/coil` at 16 steps a second: with a 200 ohm series
  resistor it passes a full minute-hand turn at 32 ms pulses and fails at
  24 ms; with 350 ohms it fails even at 32 ms. So this movement has
  little margin: it wants roughly its original current (about 7 mA) and
  its full pulse length, and 16 steps a second is near its limit. The
  test never ran at the clock's real one step a second, so the minimum
  pulse at that rate is still unknown; at 32 ms it would cost roughly
  2,000 mAh a year in coil current alone.
- **Fisher on battery (2026-12-20).** After six hours asleep the Photon
  2's clock was 1 s out. A partial refresh of the 2.9" panel takes about
  0.8 s and a full one about 4 s.
- **Marten sleep clock (2026-12-21).** On its internal oscillator
  monte_marten gained 37 s and then 36 s over two consecutive six-hour
  stretches: about 0.17% fast, and steady. The firmware now learns that
  rate at each sync and corrects for it; how much error is left is not
  yet measured. A 32.768 kHz crystal on the XIAO ESP32-C6's D0/D1 was
  also made to work (it oscillates without load capacitors, about 250 ppm
  fast, and the clock slept, woke and kept time on it), but only by
  intercepting ESP-IDF's startup code at link time. That was removed as
  too fragile; it is in git history as `fw/marten/xtal32k.c`. An
  external RTC chip is the fallback if compensation is not enough.
- **Marten (2026-12-21).** A full sync (Wi-Fi, NTP, eleven Stra2us reads,
  one publish) takes about 5 s on the XIAO ESP32-C6.

## Mechanical parts

- `mech/gears/gears.py` — generates the gear train for the stepper clock
  as DXF outlines (for Onshape) plus an assembly drawing: one 28BYJ-48
  driving a minute hand at exactly 16 steps a minute and an hour hand at
  12:1, on concentric shafts. Tooth size, backlash, bore fit and a
  24-hour variant are options; run it with `--help`. Output goes to
  `mech/gears/out/`, which is not committed.

## Stra2us

Clocks read their timezone from Stra2us and report a status line to it,
under the app `atomichron`. See `atomichron.s2s.yaml` (the catalog) and
`fw/fisher/src/Stra2us.h` (a slim client written for this project).

- Keys: `timezone_offset_hours` (standard-time offset) and `dst_enabled`
  (0 = none, 1 = US rule), same names and meanings as critterchron.
- Status goes to `atomichron/public/heartbeep` at boot and at each
  six-hourly time sync.
- Each clock has a device header in `devices/` holding its client id,
  shared secret and the service host. Those files are git-ignored; only
  `devices/device_name.h`, a placeholder template, is tracked. **This
  repo is public: never commit a real secret or host.**
- New clock: provision it in the Stra2us admin page (app `atomichron`,
  client id = device name), copy the template to `devices/<name>.h`, and
  paste the secret in.
- Set values with `stra2us set` (run from this directory), not
  `stra2us put`, which stores numbers as text:

      stra2us catalog publish
      stra2us set app timezone_offset_hours -5.0
      stra2us set app dst_enabled 1

## First prototype

Two 2.9" panels driven from a Photon 2, to prove the display code:
partial refresh, digit rendering, and per-panel chip select.

## Bill of materials (mechanical build)

Prices not yet sourced.

| Part | Spec | Qty | Notes |
|---|---|---|---|
| Wi-Fi board | Particle Photon 2 | 1 | on hand |
| Timekeeper | ATtiny85, DIP-8 | 1 | probably on hand |
| Socket | DIP-8 | 1 | |
| Crystal | 32.768 kHz, 12.5 pF, ±20 ppm, through-hole | 3 | spares |
| Load capacitors | 18 pF C0G | 4 | may not be needed |
| Decoupling capacitor | 0.1 µF ceramic | 1 | |
| Coil resistor | assortment covering 100–470 Ω | 1 kit | value set on the bench |
| Pull-down | 100 kΩ | 1 | sync line |
| Movement | quartz, step/ticking type, hour and minute hands | 2–3 | not continuous sweep |
| Battery | 1S 18650 pack, 6,000+ mAh | 1 | on hand |
| Charger | TP4056 USB-C with DW01A protection | 1 | with CC resistors |
| Power switch | small slide switch | 1 | restarts the tiny |
| Misc | perfboard, wire, 2×3 header | — | |

## Open questions

- Coil resistance, minimum reliable pulse width and maximum fast-step
  rate for the chosen movement.
- Whether the crystal starts without external load capacitors.
- Photon 2 battery-voltage sensing: built in, or add a divider.
- Battery pack polarity and whether it has its own protection board.
- Tick style for the mechanical build: one step a second, or a 60-step
  burst once a minute.
- Real sleep currents for everything.
