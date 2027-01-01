// atomichron "fisher" — battery e-paper clock on a Photon 2.
//
// One Waveshare 2.9" module (296x128, SSD1680 "V2" panel) in landscape,
// showing HH:MM, with a strip under it for the day, the date and the
// forecast for the coming hour (see drawStrip). Deliberately the simplest thing that can work: one board,
// one panel, no second microcontroller.
//
// Wiring (same as proto/digit, all on the 3V3/GND side of the Photon 2):
//   module VCC  -> 3V3        module CS   -> S3
//   module GND  -> GND        module DC   -> S4
//   module DIN  -> MO  (S0)   module RST  -> A5
//   module CLK  -> SCK (S2)   module BUSY -> A2
//
// --- The 90-second schedule ------------------------------------------
// The display is redrawn every 90 s, not every 60: a third fewer wakes
// and a third less wear on the panel. Each redraw shows the time 60 s
// AHEAD of the moment it is drawn. With the redraws on a fixed grid this
// makes the shown minute always either correct or one minute fast, never
// behind. The price is that one minute in three is never shown at all.
// The redraw offset picks WHICH minutes are skipped: at 30, redraws land at
// hh:mm:30 and hh:mm:00 alternately and the shown minutes are those with
// (minute % 3) of 0 or 1 — so :00, :15, :30 and :45 all appear. At
// offset 0 the clock would never show a round hour, which is why the
// grid is offset.
//
// The grid is anchored to real time (redraws happen when the Unix time
// minus the offset is a multiple of the period), not to when the clock
// booted, so the pattern is the same every hour and after every restart:
//   12:57:30 draws 12:58     held until 12:59:00   (30 s fast, then right)
//   12:59:00 draws 13:00     held until 13:00:30   (60 s fast, then right)
//   13:00:30 draws 13:01     held until 13:02:00   (30 s fast, then right)
//   13:02:00 draws 13:03     ... and 13:02 is never shown.
// So at 13:00:00 exactly the display reads 13:00, and has for a minute.
//
// --- Power ------------------------------------------------------------
// Between redraws the Photon is in ULTRA_LOW_POWER sleep with Wi-Fi off.
// ULP (not HIBERNATE) because it resumes where it left off with RAM
// intact; HIBERNATE draws less while asleep but every wake is a full
// Device OS boot, which costs far more than it saves at one wake per
// 90 s. Wi-Fi comes up only every sync interval to correct the RTC and
// publish a status line (battery volts, measured RTC drift).
//
// --- Reflashing a sleeping clock --------------------------------------
// Asleep, the board is unreachable. Press RESET: for the first
// two minutes (boot_awake_s) after any boot it stays awake and cloud-connected, so
// `particle flash felix_fisher ...` works in that window.
//
// --- Never wrong-but-plausible ----------------------------------------
// If the time has never synced or the last sync is too old to trust, the
// panel shows --:-- instead of digits. If the battery is nearly flat it
// shows "bAtt" and the clock stops until it is charged and RESET.

#include "Particle.h"
#include <time.h>
#include "face29.h"     // letters and weather pictures for the strip
#include "wx.h"         // reading the forecast (docs/wx-job-spec.md)

// creds.h is one clock's device header (devices/<device>.h), copied in by
// the Makefile. It carries the Stra2us secret and is never committed. A
// build without it still works: the clock just uses its compiled-in
// timezone and reports only to Particle.
#if __has_include("creds.h")
#include "creds.h"
#include "Stra2us.h"
#define HAVE_STRA2US 1
#endif

SYSTEM_MODE(SEMI_AUTOMATIC);
SYSTEM_THREAD(ENABLED);
SerialLogHandler logHandler(LOG_LEVEL_INFO);

// ------------------------------------------------------------ settings --

// Timezone. These compiled-in values are the fallback, used until
// Stra2us has answered and whenever a key is unset there. The live values
// come from the Stra2us keys `timezone_offset_hours` (standard-time
// offset from UTC) and `dst_enabled` (0 = none, 1 = US rule), named and
// defined exactly as in critterchron. -5 / US rule = US Eastern.
static const float TZ_STD_HOURS_DEFAULT = -5.0f;
static const int   DST_RULE_DEFAULT     = 1;
static float g_tzStdHours = TZ_STD_HOURS_DEFAULT;
static int   g_dstRule    = DST_RULE_DEFAULT;

// Live-tunable settings. Each has a Stra2us key of the same meaning (see
// atomichron.s2s.yaml); the value here is the fallback used until Stra2us
// answers and whenever the key is unset. They are re-read at every sync,
// so a change lands within one sync interval, or at once on RESET.
static long g_redrawPeriodS = 90;       // redraw_period_s
static long g_redrawOffsetS = 30;       // redraw_offset_s: see header, keeps :00/:15/:30/:45
static long g_timeAdvanceS  = 60;       // time_advance_s: shown time runs this far ahead
static long g_syncIntervalS = 6 * 3600; // sync_interval_s
static long g_syncStaleS    = 3 * 86400;// sync_stale_s: older than this, show --:--
// sync_retry_s: after a failed sync, wait this long before trying again.
// Without it a clock that has lost its Wi-Fi would spend 45 s with the
// radio on at every 90 s wake and flatten the pack in a few days.
static long g_syncRetryS    = 30 * 60;
static long g_bootAwakeS    = 120;      // boot_awake_s: reflash window after a boot
// display_rotation: 0 or 1 (turned 180 degrees). Which way up landscape
// is depends on how the module is mounted.
static long g_rotation      = 0;
// full_refresh_s: how often the flashing full refresh runs; see show().
static long g_fullRefreshS  = 3600;
// The forecast strip; same keys and meanings as the 7.5" marten clock.
// wx_lead_s: show the forecast for the hour containing (shown time + this).
// wx_max_age_s: a forecast collected longer ago than this is not shown.
// wx_feels_like: 1 shows the feels-like temperature, 0 the air temperature
// (this face has no room for the "Feels like" label the 7.5" one prints).
// temp_unit: 0 Fahrenheit, 1 Celsius.
static long g_wxLeadS       = 1800;
static long g_wxMaxAgeS     = 43200;
static long g_wxFeels       = 1;
static long g_tempUnit      = 0;

// The limits are a safety net, not policy: they keep a typo on the server
// from doing something hard to recover from. In particular boot_awake_s
// cannot go below 30, because that window is the only way to reflash a
// battery clock, and sync_interval_s cannot exceed a day, because a clock
// only hears about its next setting change at its next sync. A value
// outside its limits is ignored and the current one kept.
struct Tunable { const char* key; long* value; long def; long lo; long hi; };
static const Tunable TUNABLES[] = {
    { "redraw_period_s",  &g_redrawPeriodS, 90,        30,   3600 },
    { "redraw_offset_s",  &g_redrawOffsetS, 30,        0,    3599 },
    { "time_advance_s",   &g_timeAdvanceS,  60,        0,    600 },
    { "sync_interval_s",  &g_syncIntervalS, 6 * 3600,  600,  86400 },
    { "sync_stale_s",     &g_syncStaleS,    3 * 86400, 3600, 30 * 86400 },
    { "sync_retry_s",     &g_syncRetryS,    30 * 60,   60,   6 * 3600 },
    { "boot_awake_s",     &g_bootAwakeS,    120,       30,   3600 },
    { "display_rotation", &g_rotation,      0,         0,    1 },
    { "full_refresh_s",   &g_fullRefreshS,  3600,      300,  86400 },
    { "wx_lead_s",        &g_wxLeadS,       1800,      0,    21600 },
    { "wx_max_age_s",     &g_wxMaxAgeS,     43200,     3600, 172800 },
    { "wx_feels_like",    &g_wxFeels,       1,         0,    1 },
    { "temp_unit",        &g_tempUnit,      0,         0,    1 },
};
// How long the battery readout stays up after a boot before the time (or
// --:--) replaces it.
static const unsigned long BOOT_VOLTS_MS = 8000;
// Battery shutdown. At or below VBAT_STOP on two redraws in a row the
// clock shows "bAtt" and hibernates until RESET is pressed; it then only
// resumes if the pack reads VBAT_RESUME or more.
//  - 3.50 V stop: the Photon 2's battery input is only specified down to
//    3.6 V, and the real danger is Wi-Fi — its current spikes on a weak
//    pack cause a brownout restart, every restart holds the radio on for
//    the boot-awake window, and that loop finishes the battery off. Roughly 10%
//    of a lithium-ion cell is left at 3.5 V, and leaving it there is
//    kind to the cell.
//  - 3.90 V resume: a resting cell creeps back up on its own, so without
//    a wide gap a flat clock would come back to life on RESET and die
//    again minutes later.
// There is deliberately no timed wake to re-check the battery: charging
// it and pressing RESET is the whole procedure.
static const float VBAT_STOP     = 3.50f;
static const float VBAT_RESUME   = 3.90f;
// "Stopped for low battery" has to survive hibernate, which wipes RAM,
// so it lives in emulated EEPROM. Written only on entering and leaving
// the stopped state — a handful of writes over the clock's life.
static const int      LATCH_ADDR  = 0;
static const uint32_t LATCH_MAGIC = 0xBA77DEADu;

static const pin_t PIN_CS   = S3;
static const pin_t PIN_DC   = S4;
static const pin_t PIN_RST  = A5;
static const pin_t PIN_BUSY = A2;

// --------------------------------------------------------------- panel --

// Native panel geometry is portrait: 128 source lines (x) by 296 gate
// lines (y). Landscape is done in px() by rotating coordinates.
static const int PW = 128, PH = 296;
static const int ROW_BYTES = PW / 8;
static uint8_t fb[ROW_BYTES * PH];          // bit set = white

// Partial-refresh waveform for this panel, from Waveshare's open-source
// driver (epd2in9_V2.cpp, MIT-style licence, (c) Waveshare 2020). Only
// the first 153 bytes are sent, exactly as their driver does. The stock
// table is used unmodified on purpose: hand-tuned "faster" waveforms can
// leave a net DC voltage on the pixels and age the panel.
static const uint8_t LUT_PARTIAL[153] = {
    0x00,0x40,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
    0x80,0x80,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
    0x40,0x40,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
    0x00,0x80,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
    0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
    0x0A,0x00,0x00,0x00,0x00,0x00,0x02,
    0x01,0x00,0x00,0x00,0x00,0x00,0x00,
    0x01,0x00,0x00,0x00,0x00,0x00,0x00,
    0x00,0x00,0x00,0x00,0x00,0x00,0x00,
    0x00,0x00,0x00,0x00,0x00,0x00,0x00,
    0x00,0x00,0x00,0x00,0x00,0x00,0x00,
    0x00,0x00,0x00,0x00,0x00,0x00,0x00,
    0x00,0x00,0x00,0x00,0x00,0x00,0x00,
    0x00,0x00,0x00,0x00,0x00,0x00,0x00,
    0x00,0x00,0x00,0x00,0x00,0x00,0x00,
    0x00,0x00,0x00,0x00,0x00,0x00,0x00,
    0x00,0x00,0x00,0x00,0x00,0x00,0x00,
    0x22,0x22,0x22,0x22,0x22,0x22,0x00,0x00,0x00,
};

static void cmd(uint8_t c) {
    digitalWrite(PIN_DC, LOW);
    digitalWrite(PIN_CS, LOW);
    SPI.transfer(c);
    digitalWrite(PIN_CS, HIGH);
}

static void data(uint8_t d) {
    digitalWrite(PIN_DC, HIGH);
    digitalWrite(PIN_CS, LOW);
    SPI.transfer(d);
    digitalWrite(PIN_CS, HIGH);
}

// BUSY is active HIGH. Returns ms waited, or -1 on timeout.
static long waitIdle(unsigned long timeoutMs) {
    unsigned long start = millis();
    while (digitalRead(PIN_BUSY) == HIGH) {
        if (millis() - start > timeoutMs) return -1;
        delay(2);
    }
    return (long)(millis() - start);
}

static void setWindowFull() {
    cmd(0x44); data(0x00); data(ROW_BYTES - 1);
    cmd(0x45); data(0x00); data(0x00); data((PH - 1) & 0xFF); data((PH - 1) >> 8);
    cmd(0x4E); data(0x00);
    cmd(0x4F); data(0x00); data(0x00);
    waitIdle(1000);
}

static void writeRam(uint8_t ramCmd) {
    cmd(ramCmd);
    digitalWrite(PIN_DC, HIGH);
    digitalWrite(PIN_CS, LOW);
    for (size_t i = 0; i < sizeof(fb); i++) SPI.transfer(fb[i]);
    digitalWrite(PIN_CS, HIGH);
}

// Every update ends by putting the panel into deep sleep (mode 1, which
// keeps its image RAM). Leaving the drive voltages up between updates is
// the classic way to shorten an e-paper's life.
static void panelSleep() {
    cmd(0x10); data(0x01);
}

// Full refresh: the slow, flashing kind, using the waveform stored in the
// panel. Clears ghosting and lays down the base image that partial
// refreshes are measured against. Same sequence as proto/digit, which is
// proven on this module.
static long panelFull() {
    digitalWrite(PIN_RST, HIGH); delay(20);
    digitalWrite(PIN_RST, LOW);  delay(5);
    digitalWrite(PIN_RST, HIGH); delay(20);
    waitIdle(2000);
    cmd(0x12); delay(10); waitIdle(2000);           // software reset

    cmd(0x01); data((PH - 1) & 0xFF); data((PH - 1) >> 8); data(0x00);
    cmd(0x11); data(0x03);
    cmd(0x3C); data(0x05);
    cmd(0x21); data(0x00); data(0x80);
    cmd(0x18); data(0x80);
    setWindowFull();

    writeRam(0x24);
    writeRam(0x26);
    cmd(0x22); data(0xF7);
    cmd(0x20);
    delay(10);
    long took = waitIdle(15000);
    panelSleep();
    return took;
}

// Partial refresh: no flash, a fraction of a second. Follows Waveshare's
// SetFrameMemory_Partial / DisplayFrame_Partial step for step, including
// writing only the "new" RAM — the 0x37 option turns on the controller's
// ping-pong mode, in which it keeps the previous image itself. The short
// reset pulse is what wakes the controller from deep sleep.
static long panelPartial() {
    digitalWrite(PIN_RST, LOW);  delay(2);
    digitalWrite(PIN_RST, HIGH); delay(2);
    waitIdle(2000);

    cmd(0x32);
    for (size_t i = 0; i < sizeof(LUT_PARTIAL); i++) data(LUT_PARTIAL[i]);
    waitIdle(1000);

    cmd(0x37);
    data(0x00); data(0x00); data(0x00); data(0x00); data(0x00);
    data(0x40); data(0x00); data(0x00); data(0x00); data(0x00);
    cmd(0x3C); data(0x80);
    cmd(0x22); data(0xC0);
    cmd(0x20);
    waitIdle(2000);

    setWindowFull();
    writeRam(0x24);
    cmd(0x22); data(0x0F);
    cmd(0x20);
    delay(5);
    long took = waitIdle(5000);
    panelSleep();
    return took;
}

// ------------------------------------------------------------- drawing --

static const int LW = 296, LH = 128;        // landscape canvas

static inline void px(int lx, int ly) {     // set one landscape pixel black
    if (lx < 0 || lx >= LW || ly < 0 || ly >= LH) return;
    int x, y;
    if (g_rotation == 0) { x = PW - 1 - ly; y = lx; }
    else             { x = ly;          y = PH - 1 - lx; }
    fb[y * ROW_BYTES + x / 8] &= ~(0x80 >> (x & 7));
}

// Segments are elongated hexagons, the classic seven-segment look.
static void hseg(int x0, int x1, int yc, int half) {
    for (int dy = -half; dy <= half; dy++)
        for (int x = x0 + abs(dy); x <= x1 - abs(dy); x++) px(x, yc + dy);
}

static void vseg(int xc, int y0, int y1, int half) {
    for (int dx = -half; dx <= half; dx++)
        for (int y = y0 + abs(dx); y <= y1 - abs(dx); y++) px(xc + dx, y);
}

// Layout on the 296x128 canvas with NO margin: four 65-wide digits that
// run to the edge of the active area, 6 px between the digits of a pair
// and a 24-wide colon channel in the middle. The module has a wide white
// physical border around the glass, which does the job a margin would.
// (Earlier cuts: 56x104 with 8-12 px margins, then 64x122 with 2-3 px,
// then 65x128 filling the glass.)
//
// The digits stop at 98 px so the bottom 28 px can carry the strip. They
// gave up height and not width on purpose: a column at the side would
// have made every digit narrower.
//
// The time itself is no longer drawn from these segments but set in Hack
// Bold (drawDigit, below), one digit per 65 px cell at the same DIGIT_X.
// Real numerals are easier to tell apart than segment shapes: the 1 sits
// in the middle of its cell, 4 and 7 have diagonals, 0 carries a mark.
// The digits are as large as their ink fits the cell, about 92 px tall
// with an 18 px stroke, each centred in its cell (gen_face29.py). That
// leaves only about 8 px between the digits of a pair; if that reads as
// crowded, TIME_SIDE in the generator trades size for air. Narrower
// display faces (Oswald, Barlow Semi Condensed) and other legibility
// faces (B612, Atkinson Hyperlegible) were tried; Hack was chosen for its
// shapes. The segments remain
// for what has no numeral: the --:-- dashes, "bAtt" and the boot readout.
static const int DIGIT_W = 65, DIGIT_H = 98, DIGIT_T = 16;
static const int DIGIT_Y = 0;
static const int DIGIT_X[4] = { 0, 71, 160, 231 };
static const int COLON_X = 148, COLON_DY = 20;

//                                 a b c d e f g  (bit 6 .. bit 0)
static const uint8_t SEG[10] = {
    0b1111110, 0b0110000, 0b1101101, 0b1111001, 0b0110011,
    0b1011011, 0b1011111, 0b1110000, 0b1111111, 0b1111011,
};
static const uint8_t SEG_DASH = 0b0000001;
// "bAtt" — the closest seven segments get to BATT.
static const uint8_t SEG_BATT[4] = { 0b0011111, 0b1110111, 0b0001111, 0b0001111 };

static void drawGlyph(int slot, uint8_t s) {
    const int half = DIGIT_T / 2, gap = 2;
    const int xl = DIGIT_X[slot] + half, xr = DIGIT_X[slot] + DIGIT_W - 1 - half;
    const int yt = DIGIT_Y + half,       yb = DIGIT_Y + DIGIT_H - 1 - half;
    const int ym = (yt + yb) / 2;
    if (s & 0b1000000) hseg(xl + gap, xr - gap, yt, half);
    if (s & 0b0100000) vseg(xr, yt + gap, ym - gap, half);
    if (s & 0b0010000) vseg(xr, ym + gap, yb - gap, half);
    if (s & 0b0001000) hseg(xl + gap, xr - gap, yb, half);
    if (s & 0b0000100) vseg(xl, ym + gap, yb - gap, half);
    if (s & 0b0000010) vseg(xl, yt + gap, ym - gap, half);
    if (s & 0b0000001) hseg(xl + gap, xr - gap, ym, half);
}

static void drawColon() {
    for (int k = -1; k <= 1; k += 2) {
        int cy = DIGIT_Y + DIGIT_H / 2 + k * COLON_DY;
        for (int dy = -6; dy <= 6; dy++)
            for (int dx = -6; dx <= 6; dx++) px(COLON_X + dx, cy + dy);
    }
}

// Battery readout shown at boot: "b3.96". The leading b and the single
// low dot (not a colon) are there so it cannot be mistaken for a time.
static void drawVolts(float v) {
    int cv = (int)(v * 100.0f + 0.5f);
    if (cv < 0) cv = 0;
    if (cv > 999) cv = 999;
    memset(fb, 0xFF, sizeof(fb));
    drawGlyph(0, SEG_BATT[0]);
    drawGlyph(1, SEG[cv / 100]);
    drawGlyph(2, SEG[(cv / 10) % 10]);
    drawGlyph(3, SEG[cv % 10]);
    for (int dy = -6; dy <= 6; dy++)
        for (int dx = -6; dx <= 6; dx++) px(COLON_X + dx, DIGIT_Y + DIGIT_H - 9 + dy);
}

// ---- the strip under the time ----

static const Glyph29* findGlyph(const Font29& f, char c) {
    for (int i = 0; i < f.count; i++) if (f.glyphs[i].c == c) return &f.glyphs[i];
    return nullptr;
}

static int textWidth(const Font29& f, const char* s) {
    int w = 0;
    for (; *s; s++) { const Glyph29* g = findGlyph(f, *s); if (g) w += g->adv; }
    return w;
}

// Left edge at x, letters standing on `baseline`. Characters the font
// does not have are skipped.
static void drawText(const Font29& f, int x, int baseline, const char* s) {
    for (; *s; s++) {
        const Glyph29* g = findGlyph(f, *s);
        if (!g) continue;
        const uint8_t* row = f.bits + g->at;
        const int rowBytes = (g->w + 7) / 8;
        for (int y = 0; y < g->h; y++, row += rowBytes)
            for (int gx = 0; gx < g->w; gx++)
                if (row[gx / 8] & (0x80 >> (gx & 7)))
                    px(x + g->xoff + gx, baseline + g->yoff + y);
        x += g->adv;
    }
}

static void drawIcon(int id, int x, int y) {
    if (id <= 0 || id >= (int)(sizeof(ICON29) / sizeof(ICON29[0]))) return;
    const uint8_t* row = ICON29[id];
    for (int iy = 0; iy < ICON29_SIZE; iy++, row += ICON29_ROW_BYTES)
        for (int ix = 0; ix < ICON29_SIZE; ix++)
            if (row[ix / 8] & (0x80 >> (ix & 7))) px(x + ix, y + iy);
}

// What the strip says about the weather is carried as one number, packed
// the way the 7.5" marten face packs it, so that anything that changes
// the picture changes the number:
//   bit 0      1 = the number is the feels-like temperature (not drawn here)
//   bit 1      unit letter: 0 = F, 1 = C
//   bits 2-5   WxIcon
//   bits 6+    temperature + 200, or 0 for dashes and no picture
//
// One line: "THU 12-31" from the left edge; from the right edge the unit
// letter, and before it the temperature and degree sign; the picture just
// left of the temperature. `date` is month*1000 + day*10 + weekday
// (0 = Sunday). 0x7F is the font's degree sign. The letters are Hack
// Bold, like the time, at the largest size gen_face29.py finds that fits
// the widest day and date, a picture and a three-character temperature
// with at least 6 px each side of the picture.
static const int STRIP_BASE = 126, STRIP_EDGE = 2, STRIP_ICON_Y = 102, STRIP_ICON_GAP = 6;
static void drawStrip(int date, int wx) {
    static const char* const DOW[7] = { "SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT" };
    char left[12];
    snprintf(left, sizeof(left), "%s %02d-%02d", DOW[date % 10 % 7],
             date / 1000, (date / 10) % 100);
    drawText(FONT29_TEXT, STRIP_EDGE, STRIP_BASE, left);
    int leftEnd = STRIP_EDGE + textWidth(FONT29_TEXT, left);

    bool have = (wx >> 6) != 0;
    char num[8] = "--";
    if (have) snprintf(num, sizeof(num), "%d", (wx >> 6) - 200);
    strlcat(num, "\x7f", sizeof(num));
    const char* unit = ((wx >> 1) & 1) ? "C" : "F";
    int x = LW - STRIP_EDGE - textWidth(FONT29_UNIT, unit);
    drawText(FONT29_UNIT, x, STRIP_BASE, unit);
    x -= textWidth(FONT29_TEXT, num);
    drawText(FONT29_TEXT, x, STRIP_BASE, num);

    // The picture goes only if it clears the date: a four-character
    // temperature (-100) is wide enough to crowd it out, and the number
    // matters more than the picture.
    int iconX = x - STRIP_ICON_GAP - ICON29_SIZE;
    if (have && iconX >= leftEnd + STRIP_ICON_GAP)
        drawIcon((wx >> 2) & 15, iconX, STRIP_ICON_Y);
}

// One digit of the time, in its cell. Each glyph's xoff already centres
// its ink in the cell, so the pen goes at the cell's left edge.
static void drawDigit(int slot, int d) {
    const char s[2] = { (char)('0' + d), '\0' };
    drawText(FONT29_TIME, DIGIT_X[slot], DIGIT_Y + TIME29_BASE, s);
}

// hh < 0 draws --:-- and no strip: with no trusted time there is no
// trusted date, nor any way to pick the forecast's hour.
static void drawTime(int hh, int mm, int date, int wx) {
    memset(fb, 0xFF, sizeof(fb));
    if (hh < 0) {
        for (int i = 0; i < 4; i++) drawGlyph(i, SEG_DASH);
    } else {
        drawDigit(0, hh / 10);
        drawDigit(1, hh % 10);
        drawDigit(2, mm / 10);
        drawDigit(3, mm % 10);
        drawStrip(date, wx);
    }
    drawColon();
}

// ---------------------------------------------------------------- time --

// US daylight-saving rule: starts 02:00 local standard time on the second
// Sunday of March, ends 02:00 local daylight time (= 01:00 standard) on
// the first Sunday of November. Done by hand with gmtime_r so nothing
// depends on Device OS's own zone handling.
static long localOffset(time_t utc) {
    long stdSecs = lroundf(g_tzStdHours * 3600.0f);
    if (g_dstRule != 1) return stdSecs;
    time_t stdLocal = utc + stdSecs;
    struct tm t;
    gmtime_r(&stdLocal, &t);
    int month = t.tm_mon + 1, day = t.tm_mday, hour = t.tm_hour;
    int wdayOfFirst = ((t.tm_wday - (day - 1)) % 7 + 7) % 7;    // 0 = Sunday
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

// --------------------------------------------------------------- state --

static bool   g_timeKnown   = false;
static time_t g_lastSync    = 0;
static time_t g_lastSyncTry = 0;        // when the last attempt STARTED, successful or not
static time_t g_lastSlot    = 0;        // grid slot most recently drawn
static int    g_lastShownMin = -1;      // -2 = dashes on screen
static int    g_lastShownDate = -1;     // as drawStrip's `date`
static int    g_lastShownWx  = -1;      // as drawStrip's `wx`
// The forecast as last read from Stra2us. RAM survives ULP sleep, so a
// failed sync does not blank it; its age and coverage do, in time.
static char   g_wx[512]     = "";
static int    g_wxStatus    = WX_NONE;  // of the last look-up
static bool   g_baseValid   = false;    // a full refresh has laid the base
static long   g_lastFullBucket = -1;    // see show()
static bool   g_online      = true;
static unsigned long g_updates = 0;
static long   g_lastDriftS  = 0;
static long   g_lastRefreshMs = 0;
static int    g_lowCount    = 0;        // consecutive redraws at/below VBAT_STOP
static float  g_bootVbat    = 0;        // resting voltage, read before the radio
// Outcome of the last Stra2us pass, carried in the Particle status line
// so a Stra2us problem is visible through the other channel.
static char   g_s2Status[64] = "off";

// LI+ is wired to an internal ADC channel scaled 0-4095 = 0-5 V (divisor
// from Particle's Photon 2 datasheet). Reads a little low under load.
static float readVbat() {
    long sum = 0;
    for (int i = 0; i < 16; i++) sum += analogRead(A6);
    return (sum / 16.0f) / 819.2f;
}

static void goOffline() {
    if (!g_online) return;
    Particle.disconnect();
    waitFor(Particle.disconnected, 5000);
    WiFi.off();
    g_online = false;
}

// One status line to the owner's Particle account. Particle does not
// store events, so this is only seen by something listening at the time
// (`particle subscribe atomichron/status`); Stra2us will replace it.
// vbat here is read with the radio on, so it sits a little below the
// resting value used for the shutdown decision.
static void publishStatus() {
    Particle.publish("atomichron/status", String::format(
        "vbat=%.2f boot_vbat=%.2f drift_s=%ld updates=%lu refresh_ms=%ld s2=%s",
        readVbat(), g_bootVbat, g_lastDriftS, g_updates, g_lastRefreshMs,
        g_s2Status));
}

// What the strip should say about the weather when the display reads
// `shown` (UTC), packed as drawStrip takes it. Anything short of a
// forecast we are sure is for that hour gives dashes.
static int wxFor(time_t shown) {
    int temp = 0, rain = 0;
    WxIcon icon = WXI_NONE;
    WxStatus st = wxLookup(g_wx, (int64_t)Time.now(), (int64_t)shown,
                           g_wxLeadS, g_wxMaxAgeS, g_wxFeels != 0, g_tempUnit != 0,
                           &temp, &icon, &rain);
    g_wxStatus = st;
    int unit = g_tempUnit ? 2 : 0;
    if (st != WX_OK || temp < -199 || temp > 999) return unit;
    return ((((temp + 200) << 4) | (int)icon) << 2) | unit | (g_wxFeels ? 1 : 0);
}

#ifdef HAVE_STRA2US
// How long Stra2us keeps each status line: seven days, the server's
// maximum. The default is one hour, shorter than the gap between reports,
// so without this there would never be more than one report to look at.
static const uint32_t HEARTBEAT_TTL_S = 604800;

static Stra2us g_s2(STRA2US_HOST, STRA2US_PORT, STRA2US_CLIENT_ID,
                    STRA2US_SECRET_HEX, STRA2US_APP, DEVICE_NAME);

// One Stra2us pass, done while the radio is already up for a time sync:
// read the two timezone values, then publish the status line that Stra2us
// keeps as history. Needs a correct clock (requests are timestamped), so
// it always runs after the Particle time sync.
//
// A failed read leaves the current value alone; only a definite "not set"
// from the server drops back to the compiled-in default. Values survive
// in RAM across ULP sleep and are re-read at every boot.
static void s2Sync() {
    bool ok = true;
    double v;
    Stra2us::Result r;
    long oldRotation = g_rotation;

    // Stop at the first read that gets no trustworthy answer. Each failed
    // read costs a multi-second timeout and there are up to twenty of
    // them; with the server down, pressing on would hold the radio up for
    // a couple of minutes at every sync. Whatever was not read keeps its
    // current value.
    r = g_s2.getNumber("timezone_offset_hours", v);
    if (r == Stra2us::FOUND) {
        if (v >= -12.0 && v <= 14.0) g_tzStdHours = (float)v;
    } else if (r == Stra2us::NOT_SET) {
        g_tzStdHours = TZ_STD_HOURS_DEFAULT;
    } else {
        ok = false;
    }

    if (ok) {
        r = g_s2.getNumber("dst_enabled", v);
        if (r == Stra2us::FOUND) {
            g_dstRule = ((int)v == 1) ? 1 : 0;
        } else if (r == Stra2us::NOT_SET) {
            g_dstRule = DST_RULE_DEFAULT;
        } else {
            ok = false;
        }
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

    // A rotation change must repaint even if the minute has not changed.
    if (g_rotation != oldRotation) {
        g_lastShownMin = -3;
        g_lastSlot = 0;
    }
    char readErr[48];
    strlcpy(readErr, g_s2.lastError(), sizeof(readErr));

    // The forecast. Found: keep it. Definitely not there: drop what we
    // held. No trustworthy answer: keep what we held; its own age decides
    // how long it stays on the glass. Read into a spare buffer so a failed
    // read cannot damage the held copy. It does not count against `ok`:
    // a clock with no weather is still a clock.
    if (ok) {
        static char fresh[sizeof(g_wx)];
        r = g_s2.getOwnText("wx", fresh, sizeof(fresh));
        if (r == Stra2us::FOUND)        memcpy(g_wx, fresh, sizeof(g_wx));
        else if (r == Stra2us::NOT_SET) g_wx[0] = '\0';
        else Log.warn("wx: read failed: %s", g_s2.lastError());
    }
    // For the status line. wx: ok / none / bad / old / nohour, as the face
    // would treat the forecast right now; wx_age: seconds since the job
    // collected it.
    wxFor(Time.now());
    char wxAge[16] = "-";
    {
        const char* c = strchr(g_wx, ',');
        if (c) snprintf(wxAge, sizeof(wxAge), "%ld", (long)(Time.now() - atoll(c + 1)));
    }

    // tz= is the offset in effect right now, DST included, so a wrong
    // setting is visible from the server side.
    // The settings in effect are echoed back (sync / redraw period,
    // offset, advance / rotation / awake) so the server-side view shows
    // what the clock is actually running with, not just what was asked.
    char hb[480];
    snprintf(hb, sizeof(hb),
        "up=%lu wall=%lu fw=fisher vbat=%.2f boot_vbat=%.2f rssi=%d "
        "tz=%.2f dst=%d drift_s=%ld updates=%lu refresh_ms=%ld cfg=%s "
        "sync_s=%ld redraw_s=%ld offset_s=%ld advance_s=%ld rot=%ld awake_s=%ld full_s=%ld "
        "wx=%s wx_age=%s",
        (unsigned long)System.uptime(), (unsigned long)Time.now(),
        readVbat(), g_bootVbat, (int)WiFi.RSSI(),
        localOffset(Time.now()) / 3600.0f, g_dstRule,
        g_lastDriftS, g_updates, g_lastRefreshMs, ok ? "ok" : "stale",
        g_syncIntervalS, g_redrawPeriodS, g_redrawOffsetS, g_timeAdvanceS,
        g_rotation, g_bootAwakeS, g_fullRefreshS,
        wxStatusName((WxStatus)g_wxStatus), wxAge);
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

// Bring Wi-Fi up, let the cloud correct the RTC, report, and go dark
// again. Drift is how far the RTC had wandered since the last sync, in
// whole seconds — the number that says whether six hours between syncs
// is too long, fine, or wastefully short for this board's clock.
static void doSync() {
    time_t before = Time.now();
    unsigned long m0 = millis();
    g_lastSyncTry = before;
    WiFi.on();
    Particle.connect();
    g_online = true;
    if (waitFor(Particle.connected, 45000)) {
        Particle.syncTime();
        waitFor(Particle.syncTimeDone, 15000);
        if (Particle.syncTimeDone()) {
            long expected = (long)before + (long)((millis() - m0) / 1000);
            g_lastDriftS = expected - (long)Time.now();
            g_lastSync = Time.now();
            // Mark the attempt as not-failed explicitly. Comparing the
            // attempt's start time with g_lastSync is not enough: if the
            // sync sets the clock BACK by more than the sync took, the
            // start time would look later than the success.
            g_lastSyncTry = g_lastSync;
            s2Sync();
        }
        publishStatus();
        delay(2000);        // let the publish leave before the radio drops
    }
    goOffline();
}

// `date` and `wx` are what the strip prints, as drawStrip takes them.
static void show(int hh, int mm, long bucket = -1, int date = -1, int wx = -1) {
    int key = (hh < 0) ? -2 : hh * 60 + mm;
    if (key == g_lastShownMin && date == g_lastShownDate && wx == g_lastShownWx) return;
    drawTime(hh, mm, date, wx);
    // Full refresh (the flashing kind) for the first image, for dashes,
    // when leaving dashes or the boot readout, and whenever the shown
    // time has crossed into a new full_refresh_s bucket since the last
    // one — by default, the first update of each hour. Buckets are cut
    // from LOCAL shown time, so 3600 means "on the hour" and 86400 means
    // "at midnight". This replaced "when the minute is :00", which never
    // fired on a schedule that happens to skip :00 and so let ghosting
    // build up without limit.
    bool full = !g_baseValid || hh < 0 || g_lastShownMin < 0 ||
                bucket != g_lastFullBucket;
    if (full && hh >= 0) g_lastFullBucket = bucket;
    g_lastRefreshMs = full ? panelFull() : panelPartial();
    g_baseValid = true;
    g_lastShownMin = key;
    g_lastShownDate = date;
    g_lastShownWx = wx;
    g_updates++;
    Log.info("shown %02d:%02d %s refresh %ld ms", hh, mm,
             full ? "full" : "partial", g_lastRefreshMs);
}

// Show "bAtt" and stop for good. E-paper holds the image with no power,
// so the message stays up while the board sits in HIBERNATE (about a fifth
// of the ULP sleep current). Only RESET brings it back; setup() then
// decides whether the pack has been charged enough to resume.
static void stopForBattery() {
    memset(fb, 0xFF, sizeof(fb));
    for (int i = 0; i < 4; i++) drawGlyph(i, SEG_BATT[i]);
    panelFull();
    goOffline();
    for (;;) {
        // D10 (WKP) is named only so the sleep request has a wake source
        // and cannot be rejected as invalid; with its pull-down and
        // nothing wired to it, it never fires. A button from D10 to 3V3
        // would work as a second way to wake, if one is ever wanted.
        pinMode(D10, INPUT_PULLDOWN);
        SystemSleepConfiguration cfg;
        cfg.mode(SystemSleepMode::HIBERNATE).gpio(D10, RISING);
        System.sleep(cfg);
        delay(1000);        // only reached if the sleep request failed
    }
}

// ----------------------------------------------------------- lifecycle --

void setup() {
    pinMode(PIN_CS, OUTPUT);   digitalWrite(PIN_CS, HIGH);
    pinMode(PIN_DC, OUTPUT);   digitalWrite(PIN_DC, HIGH);
    pinMode(PIN_RST, OUTPUT);  digitalWrite(PIN_RST, HIGH);
    pinMode(PIN_BUSY, INPUT_PULLDOWN);

    SPI.begin();
    SPI.setBitOrder(MSBFIRST);
    SPI.setDataMode(SPI_MODE0);
    SPI.setClockSpeed(2, MHZ);

    // Read the battery before the radio comes up, while it is at rest.
    g_online = false;
    g_bootVbat = readVbat();
    uint32_t latch = 0;
    EEPROM.get(LATCH_ADDR, latch);
    if (latch == LATCH_MAGIC) {
        if (g_bootVbat < VBAT_RESUME) stopForBattery();     // never returns
        latch = 0;
        EEPROM.put(LATCH_ADDR, latch);
    }

    // Readable during the boot-awake window after a RESET:
    //   particle get felix_fisher vbat
    Particle.variable("vbat", [] { return (double)readVbat(); });
    // Outcome of the last Stra2us pass ("ok", "read:<why>", "pub:<why>",
    // or "off" before the first one):  particle get felix_fisher s2
    Particle.variable("s2", g_s2Status);

    Particle.connect();
    g_online = true;

    // Press RESET, read the battery off the glass: no tools needed.
    drawVolts(g_bootVbat);
    g_lastRefreshMs = panelFull();
    g_baseValid = true;
    g_lastShownMin = -3;    // "something other than a time is on screen"
}

void loop() {
    // Leave the battery readout up long enough to be read.
    if (millis() < BOOT_VOLTS_MS) {
        delay(100);
        return;
    }

    if (!g_timeKnown) {
        if (Particle.connected() && Time.isValid()) {
            g_timeKnown = true;
            g_lastSync = Time.now();
            s2Sync();
            publishStatus();
        } else {
            // Still no time: replace the readout with --:-- so a stuck
            // "b3.52" is never left on the wall looking like a clock.
            show(-1, 0);
            delay(200);
            return;
        }
    }

    time_t now = Time.now();
    // Most recent grid instant at or before now.
    // The offset is taken modulo the period so the two can be changed on
    // the server independently without ever producing a nonsense grid.
    long phase = g_redrawOffsetS % g_redrawPeriodS;
    time_t slot = ((now - phase) / g_redrawPeriodS) * g_redrawPeriodS + phase;

    if (slot != g_lastSlot) {
        g_lastSlot = slot;
        // Judge the battery only with the radio off; Wi-Fi drags the
        // reading down and would trip the shutdown early.
        if (!g_online) {
            g_lowCount = (readVbat() <= VBAT_STOP) ? g_lowCount + 1 : 0;
            if (g_lowCount >= 2) {
                uint32_t latch = LATCH_MAGIC;
                EEPROM.put(LATCH_ADDR, latch);
                stopForBattery();                           // never returns
            }
        }
        bool trusted = (now - g_lastSync) < g_syncStaleS;
        if (trusted) {
            time_t shown = slot + g_timeAdvanceS;
            time_t local = shown + localOffset(shown);
            struct tm t;
            gmtime_r(&local, &t);
            show(t.tm_hour, t.tm_min, (long)(local / g_fullRefreshS),
                 (t.tm_mon + 1) * 1000 + t.tm_mday * 10 + t.tm_wday, wxFor(shown));
        } else {
            show(-1, 0);
        }
    }

    // Reflash window after boot: stay awake and connected.
    if (millis() < (unsigned long)g_bootAwakeS * 1000UL) {
        delay(100);
        return;
    }

    if (g_online) goOffline();
    // Due once sync_interval_s has passed since the last SUCCESSFUL sync.
    // The retry delay applies only if an attempt has failed since then
    // (g_lastSyncTry later than g_lastSync). Until 2026-12-21 it was
    // tested unconditionally, which also held off the sync after a
    // successful one and made sync_retry_s a floor on the interval.
    if (Time.now() - g_lastSync >= g_syncIntervalS) {
        bool failedSince = g_lastSyncTry > g_lastSync;
        if (!failedSince || Time.now() - g_lastSyncTry >= g_syncRetryS) doSync();
    }

    long secs = (long)(slot + g_redrawPeriodS) - (long)Time.now();
    if (secs > 1) {
        SystemSleepConfiguration cfg;
        cfg.mode(SystemSleepMode::ULTRA_LOW_POWER)
           .duration((uint32_t)(secs * 1000UL));
        System.sleep(cfg);
    } else if (secs > 0) {
        delay(100);         // too short to be worth a sleep cycle
    }
}
