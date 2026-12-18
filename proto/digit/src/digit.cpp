// atomichron — single-digit e-paper prototype (Photon 2, USB powered).
//
// Purpose: paint one big seven-segment digit on a Waveshare 2.9" module
// (296x128, SSD1680 "V2" panel) held in portrait, so we can eyeball digit
// proportions on the real glass. No timekeeping, no battery work, and only
// FULL refreshes (the flashing kind) — partial refresh comes later.
//
// The panel driver is hand-rolled rather than pulled from GxEPD2: the two
// GxEPD2 ports in the Particle library registry are old, and the clock will
// eventually want tight control over windowed partial updates anyway. The
// refresh uses the waveform stored in the panel (update mode 0xF7), so no
// lookup table is sent from here.
//
// Wiring (all on the 3V3/GND side of the Photon 2):
//   module VCC  -> 3V3
//   module GND  -> GND
//   module DIN  -> MO  (S0, SPI MOSI)
//   module CLK  -> SCK (S2, SPI SCK)
//   module CS   -> S3
//   module DC   -> S4
//   module RST  -> A5
//   module BUSY -> A2
//
// Cloud functions (call with `particle call badger_seal <name> <arg>`):
//   show  "0".."9"  pin one digit        | "cycle"  step 0..9 every 8 s
//   style "thick,marginX,marginY"        e.g. "20,8,24" (pixels)
//   flip  ""                             rotate the image 180 degrees
// Cloud variable: status (last paint result).

#include "Particle.h"

SYSTEM_THREAD(ENABLED);
SerialLogHandler logHandler(LOG_LEVEL_INFO);

static const pin_t PIN_CS   = S3;
static const pin_t PIN_DC   = S4;
static const pin_t PIN_RST  = A5;
static const pin_t PIN_BUSY = A2;

// Native panel geometry: 128 source lines (x, short side) by 296 gate
// lines (y, long side). Portrait is the panel's natural orientation, which
// is what a single tall digit wants — no rotation math needed.
static const int W = 128;
static const int H = 296;
static const int ROW_BYTES = W / 8;
static uint8_t fb[ROW_BYTES * H];   // 4736 bytes; bit set = white

static int  g_digit  = 8;
static bool g_cycle  = true;
static bool g_flip   = false;
static int  g_thick  = 20;   // segment thickness
static int  g_mx     = 8;    // left/right margin
static int  g_my     = 24;   // top/bottom margin
static bool g_dirty  = true;
static unsigned long g_lastPaint = 0;
static String g_status = "booting";

// ---------------------------------------------------------------- panel --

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

// BUSY is active HIGH on the SSD1680. Returns how long we waited, or -1 on
// timeout. BUSY has a pull-down, so an unconnected panel reads "idle"
// immediately — the caller uses a suspiciously short wait to spot that.
static long waitIdle(unsigned long timeoutMs) {
    unsigned long start = millis();
    while (digitalRead(PIN_BUSY) == HIGH) {
        if (millis() - start > timeoutMs) return -1;
        delay(5);
    }
    return (long)(millis() - start);
}

static void panelInit() {
    // Hardware reset also wakes the controller from deep sleep, which is
    // why this runs before every paint rather than once at boot.
    digitalWrite(PIN_RST, HIGH); delay(20);
    digitalWrite(PIN_RST, LOW);  delay(5);
    digitalWrite(PIN_RST, HIGH); delay(20);
    waitIdle(2000);

    cmd(0x12);                  // software reset
    delay(10);
    waitIdle(2000);

    cmd(0x01);                  // driver output: 296 gate lines
    data((H - 1) & 0xFF); data((H - 1) >> 8); data(0x00);
    cmd(0x11); data(0x03);      // data entry: x increasing, y increasing
    cmd(0x44);                  // RAM x window, in bytes
    data(0x00); data(ROW_BYTES - 1);
    cmd(0x45);                  // RAM y window
    data(0x00); data(0x00); data((H - 1) & 0xFF); data((H - 1) >> 8);
    cmd(0x3C); data(0x05);      // border waveform
    cmd(0x21); data(0x00); data(0x80);  // display update control 1
    cmd(0x18); data(0x80);      // use the built-in temperature sensor
    cmd(0x4E); data(0x00);      // RAM x pointer
    cmd(0x4F); data(0x00); data(0x00);  // RAM y pointer
    waitIdle(2000);
}

static void panelWriteRam(uint8_t ramCmd) {
    cmd(ramCmd);
    digitalWrite(PIN_DC, HIGH);
    digitalWrite(PIN_CS, LOW);
    if (!g_flip) {
        for (size_t i = 0; i < sizeof(fb); i++) SPI.transfer(fb[i]);
    } else {
        // 180 degree rotation = send bytes last-to-first, each bit-reversed.
        for (size_t i = sizeof(fb); i-- > 0;) {
            uint8_t b = fb[i];
            b = (b & 0xF0) >> 4 | (b & 0x0F) << 4;
            b = (b & 0xCC) >> 2 | (b & 0x33) << 2;
            b = (b & 0xAA) >> 1 | (b & 0x55) << 1;
            SPI.transfer(b);
        }
    }
    digitalWrite(PIN_CS, HIGH);
}

// Full refresh, then put the panel into deep sleep. Leaving the panel's
// drive voltages up between updates is the classic way to shorten an
// e-paper's life, so every paint ends asleep.
static void panelPaint() {
    panelInit();
    panelWriteRam(0x24);        // new image
    panelWriteRam(0x26);        // "previous" image, kept in step for later
                                // partial-refresh work
    cmd(0x22); data(0xF7);      // full update with the stored waveform
    cmd(0x20);                  // go
    delay(10);
    long took = waitIdle(15000);
    cmd(0x10); data(0x01);      // deep sleep

    if (took < 0) {
        g_status = "BUSY stuck high: check BUSY/RST wiring";
    } else if (took < 200) {
        // A real full refresh takes a second or more.
        g_status = String::format(
            "refresh ended in %ld ms: panel not responding, check wiring", took);
    } else {
        g_status = String::format("ok: digit %d, refresh %ld ms", g_digit, took);
    }
    Log.info("%s", g_status.c_str());
}

// -------------------------------------------------------------- drawing --

static inline void px(int x, int y) {       // set one pixel black
    if (x < 0 || x >= W || y < 0 || y >= H) return;
    fb[y * ROW_BYTES + x / 8] &= ~(0x80 >> (x & 7));
}

// Segments are elongated hexagons (pointed ends), the classic seven-segment
// look; plain rectangles leave ugly notched corners at this size.
static void hseg(int x0, int x1, int yc, int half) {
    for (int dy = -half; dy <= half; dy++) {
        int inset = abs(dy);
        for (int x = x0 + inset; x <= x1 - inset; x++) px(x, yc + dy);
    }
}

static void vseg(int xc, int y0, int y1, int half) {
    for (int dx = -half; dx <= half; dx++) {
        int inset = abs(dx);
        for (int y = y0 + inset; y <= y1 - inset; y++) px(xc + dx, y);
    }
}

static void drawDigit(int d) {
    //                         a     b     c     d     e     f     g
    static const uint8_t SEG[10] = {
        0b1111110, 0b0110000, 0b1101101, 0b1111001, 0b0110011,
        0b1011011, 0b1011111, 0b1110000, 0b1111111, 0b1111011,
    };
    memset(fb, 0xFF, sizeof(fb));

    const int half = g_thick / 2;
    const int gap  = 2;                     // air between adjacent segments
    const int xl = g_mx + half,      xr = W - 1 - g_mx - half;
    const int yt = g_my + half,      yb = H - 1 - g_my - half;
    const int ym = (yt + yb) / 2;
    const uint8_t s = SEG[d % 10];

    if (s & 0b1000000) hseg(xl + gap, xr - gap, yt, half);   // a  top
    if (s & 0b0100000) vseg(xr, yt + gap, ym - gap, half);   // b  upper right
    if (s & 0b0010000) vseg(xr, ym + gap, yb - gap, half);   // c  lower right
    if (s & 0b0001000) hseg(xl + gap, xr - gap, yb, half);   // d  bottom
    if (s & 0b0000100) vseg(xl, ym + gap, yb - gap, half);   // e  lower left
    if (s & 0b0000010) vseg(xl, yt + gap, ym - gap, half);   // f  upper left
    if (s & 0b0000001) hseg(xl + gap, xr - gap, ym, half);   // g  middle
}

// ------------------------------------------------------ cloud functions --

static int fnShow(String arg) {
    arg.trim();
    if (arg.equalsIgnoreCase("cycle")) { g_cycle = true; return 0; }
    if (arg.length() == 1 && isDigit(arg.charAt(0))) {
        g_digit = arg.charAt(0) - '0';
        g_cycle = false;
        g_dirty = true;
        return g_digit;
    }
    return -1;
}

static int fnStyle(String arg) {
    int t, mx, my;
    if (sscanf(arg.c_str(), "%d,%d,%d", &t, &mx, &my) != 3) return -1;
    if (t < 2 || t > 60 || mx < 0 || mx > 50 || my < 0 || my > 120) return -2;
    g_thick = t; g_mx = mx; g_my = my;
    g_dirty = true;
    return 0;
}

static int fnFlip(String) {
    g_flip = !g_flip;
    g_dirty = true;
    return g_flip ? 1 : 0;
}

// ------------------------------------------------------------ lifecycle --

void setup() {
    pinMode(PIN_CS, OUTPUT);   digitalWrite(PIN_CS, HIGH);
    pinMode(PIN_DC, OUTPUT);   digitalWrite(PIN_DC, HIGH);
    pinMode(PIN_RST, OUTPUT);  digitalWrite(PIN_RST, HIGH);
    pinMode(PIN_BUSY, INPUT_PULLDOWN);

    SPI.begin();
    SPI.setBitOrder(MSBFIRST);
    SPI.setDataMode(SPI_MODE0);
    SPI.setClockSpeed(2, MHZ);  // conservative: jumper wires, level shifter

    Particle.function("show", fnShow);
    Particle.function("style", fnStyle);
    Particle.function("flip", fnFlip);
    Particle.variable("status", g_status);
}

void loop() {
    if (g_cycle && !g_dirty && millis() - g_lastPaint >= 8000) {
        g_digit = (g_digit + 1) % 10;
        g_dirty = true;
    }
    if (g_dirty) {
        g_dirty = false;
        drawDigit(g_digit);
        panelPaint();
        g_lastPaint = millis();
    }
}
