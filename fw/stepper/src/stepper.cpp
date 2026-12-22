// atomichron "stepper" — a two-handed mechanical clock on a Photon 2.
// First unit: florence_fisher.
//
// One 28BYJ-48 geared stepper drives both hands through printed gears
// (mech/gears): motor 64T -> minute pinion 15T, then 15:45 and 12:48 down
// to the hour wheel. The numbers that fall out of that:
//
//   4096 motor steps per motor turn x 15/64 = 960 steps per minute-hand turn
//   = exactly 16 steps per minute, and 11520 steps per 12 hours.
//
// This build is for an always-powered clock (USB supply). It stays awake
// and cloud-connected, so it can be flashed and commanded at any time;
// nothing here sleeps. A battery version would need a different shape.
//
// Wiring:
//   ULN2003 driver +   -> VUSB        driver IN1 -> D2    IN3 -> D4
//   ULN2003 driver -   -> GND         driver IN2 -> D3    IN4 -> D5
// Hall home sensor (TI DRV5055, analog): output -> A0, ground -> A1,
// supply -> A2. Three buttons on a resistor ladder: sense -> A5,
// ground -> S4, supply -> S3 (see "buttons"). The board's own GND and 3V3
// pins are taken by the motor wiring, so A1/S4 are driven low and A2/S3
// high to stand in for them. Fine for the ladder (0.2 mA). The sensor
// draws several mA through pins that are not stiff supplies, so its rest
// level sits a little off true mid-rail; calibration measures it as found.
// The sensor is always powered on this USB-supplied clock. A magnet in
// the underside of the intermediate wheel passes over it once per turn of
// that wheel, which is once every 3 hours of hand travel (2880 steps).
// See "hall sensor" below for calibration and homing.
//
// --- How it knows where the hands are --------------------------------
// It doesn't sense them (yet). The firmware keeps a count: where the
// mechanism is, in steps, within the 12-hour cycle, with 0 = both hands
// at 12:00. That count is only as good as its starting point, so:
//
//   - Tell it once where the hands are pointing:
//         particle call florence_fisher hands 10:15
//     Until then it does not move, rather than drive from a guess.
//   - After every move it saves the count to EEPROM, so a restart or a
//     power cut resumes from where the hands actually stopped and the
//     clock then runs itself forward (or back) to the right time.
//
// The Hall sensor will replace the manual step: the clock will find the
// hands itself and check them as it runs. Until it is fitted, the hands
// being moved by hand, or the motor being stalled, makes the clock wrong
// with no way for it to notice.
//
// --- Slack in the gear train ------------------------------------------
// Printed gears on slightly undersized spindles have some play. Two
// consequences, handled differently:
//
//   - REVERSING. Changing direction first takes up the slack, so the hands
//     would land short. Normal running is always forward, so this only
//     matters for backward corrections (autumn clock change, or the clock
//     found itself ahead). Those overshoot by backlash_steps and come back
//     forward, so every move FINISHES in the forward direction and the
//     slack always ends up on the same side.
//   - GRAVITY. An unbalanced minute hand falls forward through the slack
//     just after 12 and hangs back after 6. Firmware cannot see that. The
//     fix is mechanical: a counterbalanced hand and a little friction on
//     the arbor. Noted here because it will look like a firmware bug.
//
// Cloud functions:
//   hands "HH:MM"   the hands point here now (sets the count; nothing moves)
//   jog   "N"       move N steps WITHOUT changing the count: for nudging a
//                   hand onto its mark before calling hands. Negative = back.
//   hold  "1|0"     1 = stop following the time (for working on the clock)
//   hallreset ""    forget the sensor's recorded minimum and maximum
//   calibrate ""    sweep the magnet past the sensor, learn what it looks
//                   like and where it sits, and save that (set hands first)
//   home ""         sweep, find the magnet, and correct the count from it
// Cloud variables: status, hall, hallcal, buttons

#include "Particle.h"
#include <time.h>

#if __has_include("creds.h")
#include "creds.h"
#include "Stra2us.h"
#define HAVE_STRA2US 1
#endif

SYSTEM_THREAD(ENABLED);
SerialLogHandler logHandler(LOG_LEVEL_INFO);

// ------------------------------------------------------------- mechanism --

static const pin_t MOTOR_PINS[4] = { D2, D3, D4, D5 };
static const pin_t HALL_PIN = A0, HALL_GND_PIN = A1, HALL_PWR_PIN = A2;
static const pin_t BTN_PIN = A5, BTN_GND_PIN = S4, BTN_PWR_PIN = S3;

// Half-step sequence for the 28BYJ-48 (IN1..IN4).
static const uint8_t SEQ[8] = {
    0b1000, 0b1100, 0b0100, 0b0110, 0b0010, 0b0011, 0b0001, 0b1001,
};

// -1: on this clock a "positive" walk through SEQ ran the hands backwards
// (motor behind the base plate, one gear pair to the minute hand). Bench
// result, 2026-12-21. Positive steps mean hands forward everywhere below.
static const int DIRECTION = -1;

static const long STEPS_PER_MINUTE = 16;
static const long CYCLE_STEPS = STEPS_PER_MINUTE * 60 * 12;     // 11520 = 12 hours

// -------------------------------------------------------------- settings --

// Live-tunable from Stra2us (atomichron.s2s.yaml); the values here are the
// fallbacks. timezone and DST use the same keys and meanings as the
// e-paper clocks.
static const float TZ_STD_HOURS_DEFAULT = -5.0f;
static const int   DST_RULE_DEFAULT     = 1;
static float g_tzStdHours = TZ_STD_HOURS_DEFAULT;
static int   g_dstRule    = DST_RULE_DEFAULT;

static long g_syncIntervalS = 6 * 3600;     // sync_interval_s: settings + status line
static long g_stepUs        = 2000;         // step_interval_us: time per motor step
static long g_backlashSteps = 64;           // backlash_steps: overshoot on backward moves

struct Tunable { const char* key; long* value; long def; long lo; long hi; };
static const Tunable TUNABLES[] = {
    { "sync_interval_s",  &g_syncIntervalS, 6 * 3600, 600, 86400 },
    // Below about 800 us the motor stalls rather than steps.
    { "step_interval_us", &g_stepUs,        2000,     800, 20000 },
    // 64 steps is 4 minutes of minute-hand travel: comfortably more than
    // the slack in the first printed train. 0 disables the overshoot.
    { "backlash_steps",   &g_backlashSteps, 64,       0,   480 },
};

// ----------------------------------------------------------------- state --

// The count. g_pos is where the mechanism is, in steps, unbounded; its
// value modulo CYCLE_STEPS is the position within the 12-hour cycle.
static long g_pos = 0;
static bool g_known = false;        // false until `hands` or a valid EEPROM record
static bool g_hold = false;
static bool g_adjust = false;       // hands being set with the buttons; see "buttons"

// A move is up to two legs: an optional overshoot, then the final target.
static long g_legTarget = 0;
static long g_finalTarget = 0;
static bool g_energized = false;
static unsigned long g_lastStepUs = 0;
static bool g_saveDue = false;

static unsigned long g_moves = 0;
static long g_lastMoveSteps = 0;
static time_t g_lastSync = 0;
static bool g_bootSynced = false;
static char g_s2Status[64] = "off";
static String g_status = "booting";

// The saved count. A magic value marks the record valid; the check is the
// position inverted, so a half-written or blank record is rejected rather
// than trusted.
struct Saved { uint32_t magic; int32_t pos; int32_t check; };
static const uint32_t SAVED_MAGIC = 0xC10C4A2Du;
static const int SAVED_ADDR = 16;   // clear of fisher's record at 0, in case a board is reused

static long wrap(long steps) {      // into 0 .. CYCLE_STEPS-1
    long m = steps % CYCLE_STEPS;
    return m < 0 ? m + CYCLE_STEPS : m;
}

static void savePos() {
    Saved s = { SAVED_MAGIC, (int32_t)wrap(g_pos), ~(int32_t)wrap(g_pos) };
    EEPROM.put(SAVED_ADDR, s);
}

static bool loadPos() {
    Saved s;
    EEPROM.get(SAVED_ADDR, s);
    if (s.magic != SAVED_MAGIC || s.check != ~s.pos) return false;
    if (s.pos < 0 || s.pos >= CYCLE_STEPS) return false;
    g_pos = s.pos;
    return true;
}

// ----------------------------------------------------------------- motor --

// Which of MOTOR_PINS carries IN1..IN4. Changed with the `order` function
// to find the right arrangement when the driver's leads may have been
// plugged in a different order, without touching the wiring. Not saved:
// once the working order is known it belongs in MOTOR_PINS.
static uint8_t g_motorOrder[4] = { 0, 1, 2, 3 };

static void coils(uint8_t bits) {
    for (int i = 0; i < 4; i++) digitalWrite(MOTOR_PINS[g_motorOrder[i]], (bits >> (3 - i)) & 1);
}

// The gearbox holds position unpowered, and a coil left on draws 100+ mA
// and warms the motor for nothing. Coils go dark as soon as a move ends.
static void coilsOff() {
    coils(0);
    g_energized = false;
}

static bool moving() { return g_pos != g_finalTarget; }

// Plan a move of `delta` steps from where we are. A backward move goes
// past its target by backlash_steps and returns, so that it finishes going
// forward like every other move (see the header on slack).
static void planMove(long delta) {
    if (delta == 0) return;
    g_finalTarget = g_pos + delta;
    g_legTarget = (delta < 0) ? g_finalTarget - g_backlashSteps : g_finalTarget;
    g_lastMoveSteps = delta;
    g_moves++;
}

static void sweepSample();      // hall sensor section, further down
static void passSample(bool forward);

// One step at a time from loop(), so cloud functions and the network stay
// responsive during a long catch-up.
static void serviceMotor() {
    if (g_pos == g_legTarget) {
        if (g_legTarget != g_finalTarget) {
            g_legTarget = g_finalTarget;        // overshoot done; come back
        } else {
            if (g_energized && micros() - g_lastStepUs >= 5000) {
                coilsOff();                     // 5 ms for the rotor to settle
                if (g_saveDue) { savePos(); g_saveDue = false; }
            }
            return;
        }
    }
    unsigned long now = micros();
    if (g_energized && now - g_lastStepUs < (unsigned long)g_stepUs) return;
    // During a sweep, read the sensor at each position just before leaving
    // it, i.e. after the rotor has had a full step time to settle there.
    sweepSample();
    passSample(g_legTarget > g_pos);
    g_pos += (g_legTarget > g_pos) ? 1 : -1;
    long phase = DIRECTION * g_pos;
    coils(SEQ[((phase % 8) + 8) % 8]);
    g_energized = true;
    g_lastStepUs = now;
    g_saveDue = true;
}

// ------------------------------------------------------------ hall sensor --
//
// Nothing about the magnet is assumed. Bench experience (2026-12-21): the
// signal is far smaller than the datasheet arithmetic suggested (this
// magnet pressed directly on the sensor moves the output only about
// +/-0.55 V, and about 0.1 V at a 4 mm gap); which way it moves depends on
// which face of the magnet ended up outward, and that is hard to control
// when fitting one; and its position relative to the hands depends on how
// the gears happened to mesh. So every clock is CALIBRATED once, and the
// result is kept in EEPROM:
//
//   rest    the sensor's reading with no magnet near
//   sign    +1 or -1: whether this magnet raises or lowers the reading
//   amp     how far it moves at the closest point, in ADC counts
//   phase   the step count, modulo 2880, at which the magnet is centred
//
// `calibrate` learns all four by sweeping the wheel two full turns with
// the count already trusted (hands set). The magnet's centre is taken as
// the midpoint between where the signal rises through half its height and
// where it falls back through it, which uses the whole peak rather than a
// single noisy top sample, and works the same whether the peak is sharp,
// broad or flat-topped. Seeing the magnet twice, 2880 steps apart, is the
// built-in check that the result is real.
//
// `home` does the reverse: sweep, find the centre, compare with `phase`,
// and correct the count by the difference. The magnet comes round four
// times per 12 hours, so homing fixes the minute hand exactly but cannot
// tell which of four 3-hour slots it is in; the saved count (or `hands`)
// settles that, and homing assumes the count is within 90 minutes.
//
// All sweeps run forward, the same direction as normal running, so the
// slack in the gears is on the same side in calibration, homing and use.

static int g_hallNow = 0, g_hallMin = 4095, g_hallMax = 0;
static long g_hallMinPos = 0, g_hallMaxPos = 0;     // step count where each was seen
static String g_hall = "no reading yet";
static String g_hallCal = "not calibrated";

static const long WHEEL_STEPS = 2880;               // one turn of the intermediate wheel
// A peak smaller than this many counts is not trusted. Noise on an
// averaged reading is a few counts; the weakest usable bench signal so far
// was about 130.
static const int HALL_MIN_AMP = 40;

struct HallCal { uint32_t magic; int16_t rest; int16_t amp; int16_t sign; int16_t phase; int16_t width; int16_t check; };
static const uint32_t HALLCAL_MAGIC = 0x4A11CA1Bu;
static const int HALLCAL_ADDR = 40;
static HallCal g_cal = { 0, 0, 0, 0, 0, 0, 0 };
static bool g_calValid = false;
static long g_lastHomeErr = 0;                      // steps the last `home` corrected by

static int16_t calCheck(const HallCal& c) {
    return (int16_t)~(c.rest ^ c.amp ^ c.sign ^ c.phase ^ c.width);
}

static int readHall() {
    // Average of four: single ADC reads on the Photon 2 are a few counts noisy.
    return (analogRead(HALL_PIN) + analogRead(HALL_PIN) + analogRead(HALL_PIN) + analogRead(HALL_PIN)) / 4;
}

static void sampleHall() {
    int v = readHall();
    g_hallNow = v;
    if (v < g_hallMin) { g_hallMin = v; g_hallMinPos = g_pos; }
    if (v > g_hallMax) { g_hallMax = v; g_hallMaxPos = g_pos; }
}

static int fnHallReset(String) {
    g_hallMin = 4095;
    g_hallMax = 0;
    return 0;
}

// A sweep: the motor runs forward and one reading is stored per step.
// Two wheel turns is the longest (calibration); 11.5 KB of the Photon 2's
// RAM, static so it is not on the stack.
enum SweepMode { SWEEP_NONE, SWEEP_CALIBRATE, SWEEP_HOME };
static const long SWEEP_MAX = 2 * WHEEL_STEPS;
static int16_t g_sweep[SWEEP_MAX];
static SweepMode g_sweepMode = SWEEP_NONE;
static long g_sweepStart = 0, g_sweepLen = 0, g_sweepGot = 0;

static bool startSweep(SweepMode mode, long len) {
    if (g_sweepMode != SWEEP_NONE || moving()) return false;
    g_sweepMode = mode;
    g_sweepStart = g_pos;
    g_sweepLen = len;
    g_sweepGot = 0;
    planMove(len);
    return true;
}

// Called by the motor code just before each step of a sweep.
static void sweepSample() {
    if (g_sweepMode == SWEEP_NONE) return;
    long i = g_pos - g_sweepStart;
    if (i >= 0 && i < g_sweepLen && i < SWEEP_MAX) {
        g_sweep[i] = (int16_t)readHall();
        if (i + 1 > g_sweepGot) g_sweepGot = i + 1;
    }
}

// The reading with no magnet near: the most common value in the sweep.
// (A plain average would be dragged toward the peak.)
static int sweepRest() {
    static uint16_t bins[512];
    memset(bins, 0, sizeof(bins));
    for (long i = 0; i < g_sweepGot; i++) bins[(g_sweep[i] >> 3) & 511]++;
    int best = 0;
    for (int b = 1; b < 512; b++) if (bins[b] > bins[best]) best = b;
    return best * 8 + 4;
}

// Find complete peaks in the sweep: each is a stretch where the signal,
// taken in the magnet's direction, stays above half its height. Returns
// how many were found; their centres (as offsets into the sweep) and
// widths go in the arrays. A peak already under way at the first sample
// is skipped, because its start was not seen.
static int sweepPeaks(int rest, int sign, int amp, long* centres, long* widths, int maxPeaks) {
    int half = amp / 2;
    int n = 0;
    bool above = (sign * (g_sweep[0] - rest)) > half;
    bool skipping = above;
    long rise = -1;
    for (long i = 1; i < g_sweepGot && n < maxPeaks; i++) {
        bool a = (sign * (g_sweep[i] - rest)) > half;
        if (a && !above) rise = i;
        if (!a && above) {
            if (!skipping && rise >= 0) {
                centres[n] = (rise + i) / 2;
                widths[n] = i - rise;
                n++;
            }
            skipping = false;
            rise = -1;
        }
        above = a;
    }
    return n;
}

static long wrapWheel(long steps) {
    long m = steps % WHEEL_STEPS;
    return m < 0 ? m + WHEEL_STEPS : m;
}

// ----------------------------------------------------- automatic homing --
//
// Two things happen without being asked, once a calibration is stored:
//
//   At startup the clock runs one `home` sweep before it follows the time.
//   The saved count is normally exact, so this is a check that the hands
//   were not moved while the power was off.
//
//   While running, the magnet goes past the sensor by itself every three
//   hours. Each forward step reads the sensor, and when a whole peak has
//   gone by its centre is compared with the calibration, exactly as a
//   sweep would, but with no extra motion of the hands.
//
// Neither corrects a small error. Bench, 2026-12-21, no hands and nothing
// loading the train: six sweeps in a row disagreed by up to 22 steps, and
// the cause was the wheel itself settling anywhere within the slack of
// the gears (the sensor is steady to 3 counts at rest). Chasing that
// would add error, not remove it. So a reading within HOME_DEADBAND steps
// of the calibration is taken as "in place" and only a larger one, a real
// slip or a moved hand, changes the count. The manual `home` command
// always applies what it finds.
//
// A jog deliberately puts the hands somewhere the count does not say, so
// the next pass will undo it: jog is for lining up before `hands` and
// `calibrate`, in that order, not for a lasting offset.
static const long HOME_DEADBAND = 32;               // 2 minutes on the dial
static bool g_sweepAuto = false;                    // the sweep under way was not asked for
static bool g_bootHomed = false;
static bool g_passArmed = false;                    // seen below half height since the last reset
static bool g_passIn = false;                       // inside a peak whose start was seen
static long g_passRise = 0;
static long g_lastPassErr = 0;
static unsigned long g_passes = 0, g_autoFixes = 0;

static void passReset() { g_passArmed = false; g_passIn = false; }

static void shiftCount(long err) {
    g_pos -= err;
    g_legTarget -= err;
    g_finalTarget -= err;
    g_saveDue = true;
}

// Called by the motor code just before every step.
static void passSample(bool forward) {
    // Only forward running at a trusted count is comparable with the
    // calibration; anything else starts the watch again from scratch.
    if (!g_calValid || !g_known || !forward || g_adjust || g_sweepMode != SWEEP_NONE) { passReset(); return; }
    bool above = g_cal.sign * (readHall() - g_cal.rest) > g_cal.amp / 2;
    if (above) {
        if (g_passArmed && !g_passIn) { g_passIn = true; g_passRise = g_pos; }
        return;
    }
    g_passArmed = true;
    if (!g_passIn) return;
    g_passIn = false;
    // A peak far from the calibrated width is not the magnet going by
    // cleanly (a jog reversed in the middle of it, a glitch): ignore it.
    long width = g_pos - g_passRise;
    if (width < g_cal.width / 2 || width > g_cal.width * 2) return;
    long err = wrapWheel((g_passRise + g_pos) / 2 - g_cal.phase);
    if (err > WHEEL_STEPS / 2) err -= WHEEL_STEPS;
    g_passes++;
    g_lastPassErr = err;
    if (labs(err) > HOME_DEADBAND) {
        shiftCount(err);
        g_lastHomeErr = err;
        g_autoFixes++;
    }
    g_hallCal = String::format("pass %lu: magnet %+ld steps from calibration, %s; peak width %ld",
                               g_passes, err, labs(err) > HOME_DEADBAND ? "count corrected" : "in place", width);
}

static void finishSweep() {
    SweepMode mode = g_sweepMode;
    g_sweepMode = SWEEP_NONE;
    bool wasAuto = g_sweepAuto;
    g_sweepAuto = false;
    if (g_sweepGot < g_sweepLen) {
        g_hallCal = String::format("sweep incomplete (%ld of %ld samples)", g_sweepGot, g_sweepLen);
        return;
    }

    int rest = sweepRest();
    int lo = 4095, hi = 0;
    for (long i = 0; i < g_sweepGot; i++) { if (g_sweep[i] < lo) lo = g_sweep[i]; if (g_sweep[i] > hi) hi = g_sweep[i]; }

    if (mode == SWEEP_CALIBRATE) {
        // Whichever way the reading moved furthest from rest is the magnet.
        int sign = (hi - rest >= rest - lo) ? +1 : -1;
        int amp = (sign > 0) ? hi - rest : rest - lo;
        if (amp < HALL_MIN_AMP) {
            g_hallCal = String::format("FAILED: no magnet seen (rest %d, range %d..%d, need a swing of %d)",
                                       rest, lo, hi, HALL_MIN_AMP);
            return;
        }
        long c[4], w[4];
        int n = sweepPeaks(rest, sign, amp, c, w, 4);
        if (n < 1) {
            g_hallCal = String::format("FAILED: swing of %d seen but no complete peak (rest %d)", amp, rest);
            return;
        }
        g_cal.magic = HALLCAL_MAGIC;
        g_cal.rest = (int16_t)rest;
        g_cal.amp = (int16_t)amp;
        g_cal.sign = (int16_t)sign;
        g_cal.phase = (int16_t)wrapWheel(g_sweepStart + c[0]);
        g_cal.width = (int16_t)w[0];
        g_cal.check = calCheck(g_cal);
        EEPROM.put(HALLCAL_ADDR, g_cal);
        g_calValid = true;
        // Two peaks should be exactly one wheel turn apart. How far they
        // are from that is the measurement's repeatability.
        if (n >= 2) {
            g_hallCal = String::format(
                "calibrated: rest=%d amp=%d (%s) phase=%d width=%ld; second pass %+ld steps from expected",
                rest, amp, sign > 0 ? "rises" : "falls", (int)g_cal.phase, w[0], (c[1] - c[0]) - WHEEL_STEPS);
        } else {
            g_hallCal = String::format(
                "calibrated: rest=%d amp=%d (%s) phase=%d width=%ld; only one pass seen, repeatability unknown",
                rest, amp, sign > 0 ? "rises" : "falls", (int)g_cal.phase, w[0]);
        }
        return;
    }

    // SWEEP_HOME: use the stored description of the magnet.
    long c[2], w[2];
    int n = sweepPeaks(g_cal.rest, g_cal.sign, g_cal.amp, c, w, 2);
    if (n < 1) {
        g_hallCal = String::format("home FAILED: magnet not found (range %d..%d, expected swing %d %s from %d)",
                                   lo, hi, (int)g_cal.amp, g_cal.sign > 0 ? "up" : "down", (int)g_cal.rest);
        return;
    }
    // Where the count says the magnet was centred, against where it should
    // be. The difference, folded into +/- half a wheel turn, is how far
    // the count is out.
    long err = wrapWheel(g_sweepStart + c[0] - g_cal.phase);
    if (err > WHEEL_STEPS / 2) err -= WHEEL_STEPS;
    if (wasAuto && labs(err) <= HOME_DEADBAND) {
        g_hallCal = String::format("startup check: magnet %+ld steps from calibration, in place; peak width %ld",
                                   err, w[0]);
        return;
    }
    shiftCount(err);
    g_lastHomeErr = err;
    g_known = true;
    g_hallCal = String::format("homed: count corrected by %+ld steps (%+.1f min on the dial); peak width %ld",
                               -err, -err / 16.0, w[0]);
}

static void loadCal() {
    HallCal c;
    EEPROM.get(HALLCAL_ADDR, c);
    if (c.magic == HALLCAL_MAGIC && c.check == calCheck(c) && (c.sign == 1 || c.sign == -1) &&
        c.amp >= HALL_MIN_AMP && c.phase >= 0 && c.phase < WHEEL_STEPS) {
        g_cal = c;
        g_calValid = true;
        g_hallCal = String::format("stored: rest=%d amp=%d (%s) phase=%d width=%d",
                                   (int)c.rest, (int)c.amp, c.sign > 0 ? "rises" : "falls", (int)c.phase, (int)c.width);
    }
}

// ------------------------------------------------------------------ time --

// US daylight-saving rule, by hand with gmtime_r; identical to the e-paper
// clocks' localOffset().
static long localOffset(time_t utc) {
    long stdSecs = lroundf(g_tzStdHours * 3600.0f);
    if (g_dstRule != 1) return stdSecs;
    time_t stdLocal = utc + stdSecs;
    struct tm t;
    gmtime_r(&stdLocal, &t);
    int month = t.tm_mon + 1, day = t.tm_mday, hour = t.tm_hour;
    int wdayOfFirst = ((t.tm_wday - (day - 1)) % 7 + 7) % 7;
    int firstSunday = 1 + (7 - wdayOfFirst) % 7;

    bool dst;
    if (month < 3 || month > 11)        dst = false;
    else if (month > 3 && month < 11)   dst = true;
    else if (month == 3) {
        int secondSunday = firstSunday + 7;
        dst = day > secondSunday || (day == secondSunday && hour >= 2);
    } else {
        dst = day < firstSunday || (day == firstSunday && hour < 1);
    }
    return stdSecs + (dst ? 3600L : 0L);
}

// Where the hands should be right now, in steps within the 12-hour cycle.
// Whole minutes only: the minute hand moves once a minute, 16 steps.
static long targetSteps() {
    time_t now = Time.now();
    long localSec = (long)((now + localOffset(now)) % 43200L);
    if (localSec < 0) localSec += 43200L;
    return (localSec / 60) * STEPS_PER_MINUTE;
}

// Bring the hands to the current time by the shorter way round. In normal
// running that is +16 steps. After a power cut or a clock change it can be
// up to six hours either way; the motor reverses, so "behind by eleven
// hours" is one hour back, not eleven forward.
static void followTime() {
    if (!g_known || g_hold || g_adjust || moving() || !Time.isValid()) return;
    if (g_sweepMode != SWEEP_NONE) return;
    long delta = targetSteps() - wrap(g_pos);
    if (delta > CYCLE_STEPS / 2)  delta -= CYCLE_STEPS;
    if (delta < -CYCLE_STEPS / 2) delta += CYCLE_STEPS;
    if (delta != 0) planMove(delta);
}

// --------------------------------------------------------------- stra2us --

#ifdef HAVE_STRA2US
// Seven days, the server maximum; see fisher for why.
static const uint32_t HEARTBEAT_TTL_S = 604800;

static Stra2us g_s2(STRA2US_HOST, STRA2US_PORT, STRA2US_CLIENT_ID,
                    STRA2US_SECRET_HEX, STRA2US_APP, DEVICE_NAME);

// Read the settings, then publish a status line. A failed read leaves the
// current value alone and stops the pass (each failure costs a multi-
// second timeout); only a definite "not set" returns to the default.
// These calls block for a few seconds in total, so this runs only when
// the motor is idle.
static void s2Sync() {
    bool ok = true;
    double v;
    Stra2us::Result r;

    r = g_s2.getNumber("timezone_offset_hours", v);
    if (r == Stra2us::FOUND) { if (v >= -12.0 && v <= 14.0) g_tzStdHours = (float)v; }
    else if (r == Stra2us::NOT_SET) g_tzStdHours = TZ_STD_HOURS_DEFAULT;
    else ok = false;

    if (ok) {
        r = g_s2.getNumber("dst_enabled", v);
        if (r == Stra2us::FOUND) g_dstRule = ((int)v == 1) ? 1 : 0;
        else if (r == Stra2us::NOT_SET) g_dstRule = DST_RULE_DEFAULT;
        else ok = false;
    }

    for (size_t k = 0; ok && k < sizeof(TUNABLES) / sizeof(TUNABLES[0]); k++) {
        const Tunable& t = TUNABLES[k];
        r = g_s2.getNumber(t.key, v);
        if (r == Stra2us::FOUND) {
            long n = lround(v);
            if (n >= t.lo && n <= t.hi) *t.value = n;
        } else if (r == Stra2us::NOT_SET) {
            *t.value = t.def;
        } else {
            ok = false;
        }
    }
    char readErr[48];
    strlcpy(readErr, g_s2.lastError(), sizeof(readErr));

    long p = wrap(g_pos);
    char hb[480];
    snprintf(hb, sizeof(hb),
        "up=%lu wall=%lu fw=stepper rssi=%d tz=%.2f dst=%d cfg=%s "
        "known=%d hold=%d hands=%02ld:%02ld pos=%ld moves=%lu last_move=%ld "
        "sync_s=%ld step_us=%ld backlash=%ld hall=%d hall_amp=%d home_err=%ld "
        "passes=%lu pass_err=%ld auto_fixes=%lu",
        (unsigned long)System.uptime(), (unsigned long)Time.now(), (int)WiFi.RSSI(),
        localOffset(Time.now()) / 3600.0f, g_dstRule, ok ? "ok" : "stale",
        (int)g_known, (int)g_hold, (p / 960 == 0) ? 12L : p / 960, (p % 960) / 16, p,
        g_moves, g_lastMoveSteps, g_syncIntervalS, g_stepUs, g_backlashSteps,
        g_hallNow, g_calValid ? (int)g_cal.amp : 0, g_lastHomeErr,
        g_passes, g_lastPassErr, g_autoFixes);
    int st = g_s2.publish(STRA2US_APP "/public/heartbeep", hb, HEARTBEAT_TTL_S);

    if (!ok)            snprintf(g_s2Status, sizeof(g_s2Status), "read:%s", readErr);
    else if (st != 200) snprintf(g_s2Status, sizeof(g_s2Status), "pub:%s", g_s2.lastError());
    else                strlcpy(g_s2Status, "ok", sizeof(g_s2Status));
    for (char* c = g_s2Status; *c; c++) if (*c == ' ') *c = '_';
    Log.info("stra2us: %s tz=%.2f dst=%d", g_s2Status, g_tzStdHours, g_dstRule);
}
#else
static void s2Sync() {}
#endif

// --------------------------------------------------------------- buttons --
//
// Three buttons share one analog pin: 10 k from the supply pin to the
// sense pin, and each button pulls the sense pin to the ground pin through
// its own resistor (back 4.7 k, forward 15 k, set 47 k). The reading as a
// fraction of full scale is R/(R+10k): about 0.32, 0.60 and 0.82, and 1.0
// with nothing pressed; the thresholds are the midpoints. Measured on
// florence, 2026-12-22: 1.04, 1.97, 2.70 and 3.27 V.
//
// They are how the clock is set with no phone or computer:
//
//   back / forward   tap: the hands move one minute. Hold: a minute every
//                    quarter second, then after 2.5 s a continuous run.
//   set, held 2 s    "the hands are at 12:00 now". The count is set, the
//                    magnet is calibrated from there (two wheel turns),
//                    and the clock then goes to the time by itself.
//
// Touching back or forward stops the clock following the time, so the
// hands stay where they are put. It follows again after `set`, or after
// ADJUST_TIMEOUT_MS with no button touched; in that case nothing was
// learned, the count is as it was, and the next magnet pass will find the
// hands out of place and put them back.
//
// 12:00 rather than "whatever the time is" because both hands on the same
// mark is unmistakable, and it also settles which of the four 3-hour
// slots the hands are in, which the magnet alone cannot.
//
// The moves are jogs (the count does not change): the same trick as the
// `jog` function, shifting the count away from a fixed target. Shifts are
// whole minutes, 16 steps, a multiple of the 8-step coil sequence, so the
// coil phase is undisturbed even when a move is extended while running.
enum Btn { BTN_NONE, BTN_SET, BTN_FWD, BTN_BACK, BTN_BAD };
static const unsigned long ADJUST_TIMEOUT_MS = 180000;
static const unsigned long SET_HOLD_MS = 2000, REPEAT_AFTER_MS = 400, REPEAT_EVERY_MS = 250, RUN_AFTER_MS = 2500;
static unsigned long g_adjustMs = 0;
static int g_btnRaw = 4095;
static Btn g_btn = BTN_NONE;
static String g_buttons = "no reading yet";

static Btn decodeBtn(int raw) {
    if (raw > 3736) return BTN_NONE;
    if (raw > 2917) return BTN_SET;
    if (raw > 1883) return BTN_FWD;
    if (raw > 650)  return BTN_BACK;
    return BTN_BAD;             // lower than any button: a short, or two pressed at once
}
static const char* btnName(Btn b) {
    static const char* const N[] = { "none", "set", "forward", "back", "SHORT? (below any button)" };
    return N[b];
}
static int readButtons() {
    return (analogRead(BTN_PIN) + analogRead(BTN_PIN) + analogRead(BTN_PIN) + analogRead(BTN_PIN)) / 4;
}

// Ask for one more minute of travel in direction dir (+1 / -1). Returns
// false if it cannot be added to what the motor is doing right now.
static bool nudge(int dir) {
    long n = dir * STEPS_PER_MINUTE;
    if (!moving()) {
        long believed = g_pos;
        planMove(n);
        g_pos = believed - n;
        g_legTarget -= n;
        g_finalTarget -= n;
        return true;
    }
    // Already moving: lengthen the current leg, if it is going our way.
    // A backward move's second leg runs forward to take up slack and must
    // not be mistaken for a forward request's, nor extended backward.
    bool overshootLeg = g_legTarget != g_finalTarget;
    int running = (g_legTarget > g_pos) ? 1 : (g_legTarget < g_pos) ? -1 : 0;
    if (running != dir) return false;
    if (dir < 0 && !overshootLeg) return false;
    if (dir > 0 && g_lastMoveSteps < 0) return false;
    g_pos -= n;
    return true;
}

static void setAtTwelve() {
    g_pos = 0;
    g_legTarget = g_finalTarget = 0;
    g_known = true;
    savePos();
    g_adjust = false;
    g_bootHomed = true;         // the calibration sweep is the check
    passReset();
    startSweep(SWEEP_CALIBRATE, 2 * WHEEL_STEPS);
}

static void serviceButtons() {
    static unsigned long lastMs = 0, pressMs = 0, lastRepMs = 0;
    static Btn cand = BTN_NONE;
    static int same = 0;
    static bool setDone = false;
    unsigned long now = millis();
    if (now - lastMs < 10) return;
    lastMs = now;

    // Debounce: a reading counts once it has decoded the same way three
    // times running (30 ms). A press was seen to bounce to "none" for an
    // instant on the bench, and a finger arriving sweeps through the
    // other buttons' voltages on the way.
    g_btnRaw = readButtons();
    Btn b = decodeBtn(g_btnRaw);
    if (b == cand) { if (same < 100) same++; } else { cand = b; same = 1; }
    bool pressed = false;
    if (same == 3 && cand != g_btn) {
        g_btn = cand;
        pressMs = lastRepMs = now;
        setDone = false;
        pressed = true;
    }

    if (g_adjust && g_btn == BTN_NONE && now - g_adjustMs > ADJUST_TIMEOUT_MS) g_adjust = false;
    if (g_sweepMode != SWEEP_NONE) return;      // a sweep owns the motor

    unsigned long held = now - pressMs;
    if (g_btn == BTN_FWD || g_btn == BTN_BACK) {
        int dir = (g_btn == BTN_FWD) ? 1 : -1;
        g_adjust = true;
        g_adjustMs = now;
        if (pressed) {
            nudge(dir);
        } else if (held >= RUN_AFTER_MS) {
            // Keep the motor fed: top up whenever less than a minute of
            // travel is left on the current leg.
            if (!moving() || labs(g_legTarget - g_pos) < STEPS_PER_MINUTE) nudge(dir);
        } else if (held >= REPEAT_AFTER_MS && now - lastRepMs >= REPEAT_EVERY_MS && !moving()) {
            lastRepMs = now;
            nudge(dir);
        }
    } else if (g_btn == BTN_SET && !setDone && held >= SET_HOLD_MS && !moving()) {
        setDone = true;
        setAtTwelve();
    }
}

// ------------------------------------------------------- cloud functions --

// "The hands point at HH:MM right now." Sets the count and nothing else;
// the clock then runs itself to the correct time. Accepts 0-23 for the
// hour, since 13:05 and 1:05 are the same place on the dial.
static int fnHands(String arg) {
    int hh, mm;
    if (sscanf(arg.c_str(), "%d:%d", &hh, &mm) != 2) return -1;
    if (hh < 0 || hh > 23 || mm < 0 || mm > 59) return -2;
    if (moving()) return -3;
    g_pos = ((hh % 12) * 60L + mm) * STEPS_PER_MINUTE;
    g_legTarget = g_finalTarget = g_pos;
    g_known = true;
    savePos();
    return (int)g_pos;
}

// Move the hands without changing what the clock believes: for lining a
// hand up on its mark before `hands`. Goes through planMove so a backward
// jog takes up the slack the same way a real correction does.
static int fnJog(String arg) {
    long n = arg.toInt();
    if (n == 0 || n < -CYCLE_STEPS || n > CYCLE_STEPS) return -1;
    if (moving()) return -3;
    long believed = g_pos;
    planMove(n);
    // Shift the count back by the same amount, so that when the move ends
    // g_pos reads what it read before.
    g_pos = believed - n;
    g_legTarget -= n;
    g_finalTarget -= n;
    return (int)n;
}

// Learn the magnet. Needs the count to be right first, because what gets
// stored is where the magnet sits relative to the hands: jog the hands
// onto a mark, call `hands`, then call this. Runs the hands forward six
// hours' worth (two wheel turns, about 12 s); the clock then brings them
// back to the time by itself.
static int fnCalibrate(String) {
    if (!g_known) return -4;
    return startSweep(SWEEP_CALIBRATE, 2 * WHEEL_STEPS) ? 0 : -3;
}

// Find the magnet and correct the count from it. One wheel turn plus
// enough extra to be sure of seeing a whole peak.
static int fnHome(String) {
    if (!g_calValid) return -5;
    return startSweep(SWEEP_HOME, WHEEL_STEPS + 600) ? 0 : -3;
}

// "0132" etc: a permutation of the four motor pins.
static int fnOrder(String arg) {
    if (arg.length() != 4 || moving()) return -1;
    uint8_t o[4]; int seen = 0;
    for (int i = 0; i < 4; i++) {
        int d = arg.charAt(i) - '0';
        if (d < 0 || d > 3 || (seen & (1 << d))) return -2;
        seen |= 1 << d;
        o[i] = (uint8_t)d;
    }
    memcpy(g_motorOrder, o, 4);
    return 0;
}

static int fnHold(String arg) {
    g_hold = arg.toInt() != 0;
    return g_hold ? 1 : 0;
}

// ------------------------------------------------------------- lifecycle --

void setup() {
    for (int i = 0; i < 4; i++) pinMode(MOTOR_PINS[i], OUTPUT);
    coilsOff();

    g_known = loadPos();
    g_legTarget = g_finalTarget = g_pos;

    Particle.function("hands", fnHands);
    Particle.function("jog", fnJog);
    Particle.function("hold", fnHold);
    Particle.function("order", fnOrder);
    Particle.function("hallreset", fnHallReset);
    Particle.function("calibrate", fnCalibrate);
    Particle.function("home", fnHome);
    Particle.variable("hall", g_hall);
    Particle.variable("hallcal", g_hallCal);
    loadCal();
    // Stand-in supply rails (see Wiring). Low side first.
    pinMode(HALL_GND_PIN, OUTPUT);  digitalWrite(HALL_GND_PIN, LOW);
    pinMode(HALL_PWR_PIN, OUTPUT);  digitalWrite(HALL_PWR_PIN, HIGH);
    pinMode(BTN_GND_PIN, OUTPUT);   digitalWrite(BTN_GND_PIN, LOW);
    pinMode(BTN_PWR_PIN, OUTPUT);   digitalWrite(BTN_PWR_PIN, HIGH);
    pinMode(HALL_PIN, INPUT);
    pinMode(BTN_PIN, INPUT);
    Particle.variable("buttons", g_buttons);
    Particle.variable("status", g_status);
    Particle.variable("s2", g_s2Status);
}

void loop() {
    serviceMotor();
    serviceButtons();

    // Every 2 ms: at full speed that is about one sample per motor step,
    // fine enough to catch the peak as the magnet goes by.
    static unsigned long lastHall = 0;
    if (micros() - lastHall >= 2000) { lastHall = micros(); sampleHall(); }

    static unsigned long lastSlow = 0;
    if (millis() - lastSlow < 250) return;
    lastSlow = millis();

    // A sweep's motion has ended: work out what it saw before anything else
    // moves the hands.
    if (g_sweepMode != SWEEP_NONE && !moving()) finishSweep();

    // Once per start, before following the time: check the hands against
    // the magnet (see "automatic homing").
    if (!g_bootHomed && g_calValid && g_known && !g_hold && !moving() && g_sweepMode == SWEEP_NONE) {
        g_bootHomed = true;
        g_sweepAuto = startSweep(SWEEP_HOME, WHEEL_STEPS + 600);
    }

    followTime();

    // Settings and status: once at boot when the time is known, then every
    // sync interval, and only while the motor is idle (the calls block).
    // Not while the hands are being set either: buttons would go dead
    // for the seconds the calls take.
    if (!moving() && !g_energized && !g_adjust && Particle.connected() && Time.isValid()) {
        if (!g_bootSynced || Time.now() - g_lastSync >= g_syncIntervalS) {
            g_bootSynced = true;
            g_lastSync = Time.now();
            Particle.syncTime();
            s2Sync();
        }
    }

    g_buttons = String::format("raw=%d (%.2f V) -> %s%s", g_btnRaw, g_btnRaw * 3.3 / 4095.0,
                               btnName(g_btn), g_adjust ? "  [adjusting: clock paused]" : "");

    g_hall = String::format("now=%d (%.2f V)  min=%d at step %ld  max=%d at step %ld  [rest is about 2048 = 1.65 V]",
        g_hallNow, g_hallNow * 3.3 / 4095.0, g_hallMin, g_hallMinPos, g_hallMax, g_hallMaxPos);

    long p = wrap(g_pos);
    time_t now = Time.now();
    time_t local = now + localOffset(now);
    g_status = String::format("%s hands=%02ld:%02ld pos=%ld target=%ld time=%02d:%02d s2=%s%s",
        !g_known ? "NOT SET (call hands HH:MM)" : g_hold ? "hold" : g_adjust ? "adjusting" : moving() ? "moving" : "ok",
        (p / 960 == 0) ? 12L : p / 960, (p % 960) / 16, p,
        Time.isValid() ? targetSteps() : -1L,
        (int)((local % 86400) / 3600), (int)((local % 3600) / 60),
        g_s2Status, Time.isValid() ? "" : " (no time yet)");
}
