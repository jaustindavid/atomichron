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
// Hall home sensor (TI DRV5055, analog): supply -> 3V3, ground -> GND,
// output -> A0. Always powered on this USB-supplied clock. At the moment
// the firmware only REPORTS it (see "hall" below); homing comes next.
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
// Cloud variables: status, hall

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
static const pin_t HALL_PIN = A0;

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

static void coils(uint8_t bits) {
    for (int i = 0; i < 4; i++) digitalWrite(MOTOR_PINS[i], (bits >> (3 - i)) & 1);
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
    g_pos += (g_legTarget > g_pos) ? 1 : -1;
    long phase = DIRECTION * g_pos;
    coils(SEQ[((phase % 8) + 8) % 8]);
    g_energized = true;
    g_lastStepUs = now;
    g_saveDue = true;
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
    if (!g_known || g_hold || moving() || !Time.isValid()) return;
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
    char hb[400];
    snprintf(hb, sizeof(hb),
        "up=%lu wall=%lu fw=stepper rssi=%d tz=%.2f dst=%d cfg=%s "
        "known=%d hold=%d hands=%02ld:%02ld pos=%ld moves=%lu last_move=%ld "
        "sync_s=%ld step_us=%ld backlash=%ld",
        (unsigned long)System.uptime(), (unsigned long)Time.now(), (int)WiFi.RSSI(),
        localOffset(Time.now()) / 3600.0f, g_dstRule, ok ? "ok" : "stale",
        (int)g_known, (int)g_hold, (p / 960 == 0) ? 12L : p / 960, (p % 960) / 16, p,
        g_moves, g_lastMoveSteps, g_syncIntervalS, g_stepUs, g_backlashSteps);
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

// ------------------------------------------------------------ hall sensor --

// The DRV5055 is an analog sensor: its output rests at half the supply
// (about 2048 counts of 4095 here) and swings up or down as a magnet
// approaches, depending on the pole. For now this only watches it, so the
// wiring and the magnet gap can be checked before any homing logic is
// built on top: the current reading, and the lowest and highest seen
// since the last hallreset. The extremes are what show a magnet passing —
// a single reading taken by hand would almost always miss the peak.
static int g_hallNow = 0, g_hallMin = 4095, g_hallMax = 0;
static long g_hallMinPos = 0, g_hallMaxPos = 0;     // step count where each was seen
static String g_hall = "no reading yet";

static void sampleHall() {
    // Average of four: single ADC reads on the Photon 2 are a few counts noisy.
    int v = (analogRead(HALL_PIN) + analogRead(HALL_PIN) + analogRead(HALL_PIN) + analogRead(HALL_PIN)) / 4;
    g_hallNow = v;
    if (v < g_hallMin) { g_hallMin = v; g_hallMinPos = g_pos; }
    if (v > g_hallMax) { g_hallMax = v; g_hallMaxPos = g_pos; }
}

static int fnHallReset(String) {
    g_hallMin = 4095;
    g_hallMax = 0;
    return 0;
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
    Particle.function("hallreset", fnHallReset);
    Particle.variable("hall", g_hall);
    pinMode(HALL_PIN, INPUT);
    Particle.variable("status", g_status);
    Particle.variable("s2", g_s2Status);
}

void loop() {
    serviceMotor();

    // Every 2 ms: at full speed that is about one sample per motor step,
    // fine enough to catch the peak as the magnet goes by.
    static unsigned long lastHall = 0;
    if (micros() - lastHall >= 2000) { lastHall = micros(); sampleHall(); }

    static unsigned long lastSlow = 0;
    if (millis() - lastSlow < 250) return;
    lastSlow = millis();

    followTime();

    // Settings and status: once at boot when the time is known, then every
    // sync interval, and only while the motor is idle (the calls block).
    if (!moving() && !g_energized && Particle.connected() && Time.isValid()) {
        if (!g_bootSynced || Time.now() - g_lastSync >= g_syncIntervalS) {
            g_bootSynced = true;
            g_lastSync = Time.now();
            Particle.syncTime();
            s2Sync();
        }
    }

    g_hall = String::format("now=%d (%.2f V)  min=%d at step %ld  max=%d at step %ld  [rest is about 2048 = 1.65 V]",
        g_hallNow, g_hallNow * 3.3 / 4095.0, g_hallMin, g_hallMinPos, g_hallMax, g_hallMaxPos);

    long p = wrap(g_pos);
    time_t now = Time.now();
    time_t local = now + localOffset(now);
    g_status = String::format("%s hands=%02ld:%02ld pos=%ld target=%ld time=%02d:%02d s2=%s%s",
        !g_known ? "NOT SET (call hands HH:MM)" : g_hold ? "hold" : moving() ? "moving" : "ok",
        (p / 960 == 0) ? 12L : p / 960, (p % 960) / 16, p,
        Time.isValid() ? targetSteps() : -1L,
        (int)((local % 86400) / 3600), (int)((local % 3600) / 60),
        g_s2Status, Time.isValid() ? "" : " (no time yet)");
}
