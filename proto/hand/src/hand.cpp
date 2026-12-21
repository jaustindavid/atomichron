// atomichron — hand-stepper prototype (Photon 2, USB powered).
//
// Purpose: find out whether a 28BYJ-48 geared stepper on its ULN2003 driver
// board can carry the clock's big balanced 24-hour hand: does it move
// cleanly, does it hold with the coils off, and how many steps make one
// real revolution. No timekeeping and no homing sensor yet — "clock" mode
// only moves the hand at the right RATE, from wherever it happens to be.
//
// Wiring (all on the VUSB side of the Photon 2):
//   driver +   -> VUSB  (USB 5 V; NOT 3V3 — the motor draws 100-200 mA)
//   driver -   -> GND
//   driver IN1 -> D2
//   driver IN2 -> D3
//   driver IN3 -> D4
//   driver IN4 -> D5
// Leave the driver board's power jumper fitted.
//
// Cloud functions (particle call <device> <name> <arg>):
//   go    "N"     move N steps; negative reverses
//   turn  "N"     move N whole revolutions (uses the calibrated steps/rev)
//   clock "R"     run as a 24 h hand at R x real time; "1" = real time,
//                 "60" = one dial-hour per minute, "0" = stop
//   cal   "S"     set steps per revolution, decimals allowed
//   speed "US"    microseconds per step (smaller = faster)
//   stop  ""      halt wherever it is
// Cloud variables: pos (steps since boot), vbat (battery volts).

#include "Particle.h"

SYSTEM_THREAD(ENABLED);
SerialLogHandler logHandler(LOG_LEVEL_INFO);

static const pin_t PINS[4] = { D2, D3, D4, D5 };

// Half-step sequence for the 28BYJ-48 (IN1..IN4). Half-stepping is the
// mode the "5.625 deg / 64" figure on the datasheet describes.
static const uint8_t SEQ[8] = {
    0b1000, 0b1100, 0b0100, 0b0110, 0b0010, 0b0011, 0b0001, 0b1001,
};

// The datasheet's 1/64 gearbox gives 4096 half-steps per turn. Many
// 28BYJ-48s are really ~63.68:1 (~4075.8 steps), which for a hand that
// turns continuously would be about 7 dial-minutes a day of error. The
// motors in this kit are the true 64:1 kind: on 2026-12-19 a ten-turn
// test landed ~18 degrees short at 4075.8 and dead on at 4096. Motors
// from another batch may differ, so this stays tunable (cloud function
// "cal") until a home sensor lets the firmware measure it.
static double g_stepsPerRev = 4096.0;

// Which way a positive step turns the shaft. Set to -1 on 2026-12-21: on
// the geared clock (florence_fisher), with the motor mounted behind the
// base plate and driving the minute hand through one gear pair, positive
// steps ran the hands backwards. Flipping it here walks the coil sequence
// in the other order, which is the same as swapping the motor's wires.
// Positive steps now mean "hands move forward" on that clock.
static const int DIRECTION = -1;

static long g_pos = 0;          // where the motor is, in steps since boot
static long g_target = 0;       // where it should be
static int  g_posVar = 0;       // mirror of g_pos for the cloud variable
static unsigned long g_stepUs = 2000;
static unsigned long g_lastStepUs = 0;
static bool g_energized = false;

// Clock mode: target = clockBase + minutes * stepsPerRev / 1440, where
// "minutes" advances at g_rate dial-minutes per real minute.
static int  g_rate = 0;
static long g_clockBase = 0;
static unsigned long g_clockStartMs = 0;

static void coils(uint8_t bits) {
    for (int i = 0; i < 4; i++) digitalWrite(PINS[i], (bits >> (3 - i)) & 1);
}

// The gearbox holds position unpowered. Leaving a coil energized draws
// 100+ mA continuously, which on the battery build would flatten the pack
// in days — so the coils go dark the moment a move ends.
static void coilsOff() {
    coils(0);
    g_energized = false;
}

static void stopClock() { g_rate = 0; }

static int fnGo(String arg) {
    stopClock();
    g_target = g_pos + arg.toInt();
    return 0;
}

static int fnTurn(String arg) {
    stopClock();
    g_target = g_pos + lround(arg.toFloat() * g_stepsPerRev);
    return 0;
}

static int fnClock(String arg) {
    int r = arg.toInt();
    if (r < 0 || r > 1440) return -1;
    g_rate = r;
    g_clockBase = g_pos;
    g_target = g_pos;
    g_clockStartMs = millis();
    return r;
}

static int fnCal(String arg) {
    double s = arg.toFloat();
    if (s < 1000 || s > 10000) return -1;
    g_stepsPerRev = s;
    return (int)lround(s);
}

static int fnSpeed(String arg) {
    long us = arg.toInt();
    if (us < 700 || us > 100000) return -1;   // below ~700 us it just stalls
    g_stepUs = us;
    return (int)us;
}

// The Photon 2 wires LI+ to an internal ADC channel (A6, "VBAT_MEAS")
// scaled so 0-4095 spans 0-5 V; the 819.2 divisor is from Particle's
// Photon 2 datasheet. Averaged because single ADC reads are noisy, and
// read while the motor is idle or moving alike — a dip during a move is
// itself useful information about how hard the motor loads the pack.
static double readVbat() {
    long sum = 0;
    for (int i = 0; i < 16; i++) sum += analogRead(A6);
    return (sum / 16.0) / 819.2;
}

static int fnStop(String) {
    stopClock();
    g_target = g_pos;
    return 0;
}

void setup() {
    for (int i = 0; i < 4; i++) pinMode(PINS[i], OUTPUT);
    coilsOff();

    Particle.function("go", fnGo);
    Particle.function("turn", fnTurn);
    Particle.function("clock", fnClock);
    Particle.function("cal", fnCal);
    Particle.function("speed", fnSpeed);
    Particle.function("stop", fnStop);
    Particle.variable("pos", g_posVar);
    Particle.variable("vbat", readVbat);
}

void loop() {
    if (g_rate > 0) {
        // Whole dial-minutes elapsed, so the hand moves in one small hop
        // per dial-minute the way the real clock will, not continuously.
        double realMin = (millis() - g_clockStartMs) / 60000.0;
        long dialMin = (long)(realMin * g_rate);
        g_target = g_clockBase + lround(dialMin * g_stepsPerRev / 1440.0);
    }

    if (g_pos != g_target) {
        unsigned long now = micros();
        if (!g_energized || now - g_lastStepUs >= g_stepUs) {
            g_pos += (g_target > g_pos) ? 1 : -1;
            coils(SEQ[(((DIRECTION * g_pos) % 8) + 8) % 8]);
            g_energized = true;
            g_lastStepUs = now;
            g_posVar = (int)g_pos;
        }
    } else if (g_energized && micros() - g_lastStepUs >= 5000) {
        coilsOff();     // 5 ms for the rotor to settle on the last step
    }
}
