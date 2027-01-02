// atomichron "marten" — battery e-paper clock on an ESP32.
// First target: Seeed XIAO ESP32-C6 (monte_marten).
//
// The ESP32 sibling of fw/fisher (Photon 2). Same panel, same HH:MM
// display, same Stra2us settings and status line, same redraw grid — see
// the header of fw/fisher/src/fisher.cpp for the schedule and for why the
// display deliberately runs a little fast. What differs is everything
// around sleep, time and Wi-Fi, which is why this is a separate file and
// not a port by #ifdef.
//
// SHARED CODE. Stra2us.{h,cpp} and the SHA-256/HMAC files are the same
// files fisher uses (the Makefile copies them in from fw/fisher/src). The
// panel driver and the digit drawing below are a straight COPY of fisher's
// and must be kept in step by hand for now; they should move to a shared
// file once this build is proven on hardware.
//
// Wiring (XIAO ESP32-C6, names as printed on the board):
//   module VCC  -> 3V3          module CS   -> D3
//   module GND  -> GND          module DC   -> D4
//   module DIN  -> D10 (MOSI)   module RST  -> D5
//   module CLK  -> D8  (SCK)    module BUSY -> D9
// 7.5" panel on the driver HAT (MARTEN_PANEL 75) only:
//   HAT PWR     -> D0   (switches the panel's supply; held high for now)
// Left free:
//   D0, D1 — once kept for a 32.768 kHz watch crystal, since dropped
//            (see below); D0 is now the HAT's PWR on a 7.5" clock
//   D2     — battery voltage divider, where fitted (MARTEN_VBAT, see below)
//
// --- How an ESP32 clock differs from the Photon one ---------------------
// Deep sleep. Between redraws the chip is in deep sleep at microamps
// (the Photon's lighter sleep costs ~550 uA and is most of its budget).
// The price: every wake is a restart. setup() runs from the top each
// time and ordinary variables are gone, so everything that must survive —
// settings, when we last synced, what is on the glass — lives in RTC
// memory (RTC_DATA_ATTR), which deep sleep preserves and any other reset
// re-initialises. loop() is never reached.
//
// Timekeeping. The system clock keeps running through deep sleep, but it
// is timed by the chip's internal RC oscillator, which is far less
// accurate than a crystal: monte_marten gained 37 s and then 36 s over two
// consecutive six-hour stretches. That error is large but STEADY, so the
// firmware measures its own rate at every sync and corrects for it
// continuously (see "rate compensation" below). The status line reports
// what is left over (drift_ms), the rate measured over the last interval
// (raw_ppm) and the rate being applied (rate_ppm).
//
// Why not a watch crystal on the chip's 32 kHz pins? It was tried
// (2026-12-21, git history: fw/marten/xtal32k.c). The precompiled
// arduino-esp32 libraries are built for the RC oscillator with no runtime
// switch, and making them use a crystal meant intercepting four functions
// inside ESP-IDF's startup code at link time. It worked, but it depended
// on the exact shape of code we do not control. If RC-plus-compensation
// is ever not good enough, the next step is an external RTC chip on I2C
// (RV-3028, DS3231), not that.
//
// Wi-Fi. There is no Particle cloud holding credentials or offering OTA:
// the SSID and password come from the git-ignored device header, time
// comes from NTP, and reflashing is over USB.
//
// Reflashing. A deep-sleeping board drops off USB. After a RESET (or
// power-up) it stays awake for boot_awake_s, during which an upload
// works. Failing that, hold the BOOT button while plugging in.
//
// --- Not done yet --------------------------------------------------------
// Battery sensing is reporting only so far (see "battery" further down);
// there is no low-battery shutdown yet. Background:
// The XIAO has no battery-voltage input, so there is no
// "bAtt" shutdown and no boot readout here until the divider is fitted on
// D2 (two 1M resistors, battery+ to GND, midpoint to D2, 0.1 uF from D2
// to GND; reading x2 = volts). Until then the status line omits vbat.

#include <Arduino.h>
#include <SPI.h>
#include <WiFi.h>
#include <time.h>
#include <esp_sleep.h>
#include <esp_sntp.h>
#include <driver/gpio.h>
#include <sys/time.h>

#include "creds.h"
#include "Stra2us.h"

// Which panel is fitted. The device header (creds.h) may say
// `#define MARTEN_PANEL 75`; without it the 2.9" module is assumed.
//   29  Waveshare 2.9" module, 296x128 (SSD1680), as on monte_marten
//   75  Waveshare 7.5" V2 panel, 800x480 (GD7965/UC8179), on the e-Paper
//       Driver HAT. Same eight wires, same pins. HAT switches: Display
//       Config B, Interface Config 0. A HAT with a PWR pin needs it tied
//       to 3V3.
#ifndef MARTEN_PANEL
#define MARTEN_PANEL 29
#endif
#if MARTEN_PANEL == 75
#include "font75.h"     // letters and digits for the band under the time
#include "icons75.h"    // weather pictures
#else
#include "face29.h"     // the 2.9" face's digits, letters and pictures (shared with fisher)
#endif
#include "wx.h"         // reading the forecast (docs/wx-job-spec.md)

// ---------------------------------------------------------------- pins --

// One pin map per supported board. Two rules shaped these:
//  - Never put the panel's BUSY wire on a C3's GPIO9. That is the chip's
//    boot-mode strapping pin; the panel holds BUSY low when idle, and a
//    low GPIO9 at reset drops a C3 into its USB bootloader instead of
//    running. (On the XIAO C3, GPIO9 is the pin labelled D9.)
//  - Stay off the other C3 strapping pins (GPIO2, GPIO8) too. On the
//    Super Mini, GPIO8 is also the blue LED.
#if defined(ARDUINO_XIAO_ESP32C6)
// Seeed XIAO ESP32-C6, as wired on monte_marten.
static const int PIN_CS = D3, PIN_DC = D4, PIN_RST = D5, PIN_BUSY = D9;
static const int PIN_SCK = D8, PIN_MOSI = D10;
#define MARTEN_PIN_PWR D0
#define MARTEN_PIN_VBAT D2
#elif defined(ARDUINO_XIAO_ESP32C3)
// Seeed XIAO ESP32-C3: as the C6, but BUSY on D7.
static const int PIN_CS = D3, PIN_DC = D4, PIN_RST = D5, PIN_BUSY = D7;
static const int PIN_SCK = D8, PIN_MOSI = D10;
#elif defined(ARDUINO_NOLOGO_ESP32C3_SUPER_MINI)
// ESP32-C3 "Super Mini". GPIO numbers, as printed on the board:
//   module DIN -> 6    module CLK -> 4    module CS   -> 7
//   module DC  -> 5    module RST -> 10   module BUSY -> 3
static const int PIN_CS = 7, PIN_DC = 5, PIN_RST = 10, PIN_BUSY = 3;
static const int PIN_SCK = 4, PIN_MOSI = 6;
#else
#error "marten: no pin map for this board; add one above"
#endif

// Panel power, in two flavours. -1 = not wired.
//
// 7.5": the driver HAT's PWR pin switches the panel's supply. It is driven
// high and held high through deep sleep, which is the same as wiring it
// to 3V3. (Cutting it during sleep has not been tried there.)
//
// 2.9", only with `#define MARTEN_PANEL_PWR 1` in the device header: the
// module's VCC wire goes to this pin INSTEAD of 3V3, and the pin is the
// module's whole supply. The module has no power pin of its own, and its
// regulator and level shifter were measured on monte (2027-01-01) at
// about 0.1 mA all the time, several times what the XIAO itself draws
// asleep. So the pin is high only while the panel is being driven (about
// 14 mA in a refresh, within what a pin at full drive strength supplies)
// and low the rest of the time, with every line to the module low too so
// nothing feeds it through its inputs. The price is that the panel wakes
// with its image memory empty; see panelPartialOld().
#if defined(MARTEN_PIN_PWR) && (MARTEN_PANEL == 75 || defined(MARTEN_PANEL_PWR))
static const int PIN_PWR = MARTEN_PIN_PWR;
#else
static const int PIN_PWR = -1;
#endif
// True when the panel is unpowered between updates (the 2.9" flavour).
static const bool PANEL_SWITCHED = (MARTEN_PANEL == 29) && (PIN_PWR >= 0);
// True when a quick refresh must first be told what is on the glass.
static const bool PANEL_NEEDS_OLD = (MARTEN_PANEL == 75) || PANEL_SWITCHED;

// --------------------------------------------- state that survives sleep --

// Live-tunable settings; same keys, defaults and limits as fisher (see
// atomichron.s2s.yaml). Held in RTC memory so a value read from Stra2us
// at one sync is still in force on every wake until the next.
static const float TZ_STD_HOURS_DEFAULT = -5.0f;
static const int   DST_RULE_DEFAULT     = 1;
RTC_DATA_ATTR static float g_tzStdHours = TZ_STD_HOURS_DEFAULT;
RTC_DATA_ATTR static long  g_dstRule    = DST_RULE_DEFAULT;

RTC_DATA_ATTR static long g_redrawPeriodS = 90;
RTC_DATA_ATTR static long g_redrawOffsetS = 30;
RTC_DATA_ATTR static long g_timeAdvanceS  = 60;
RTC_DATA_ATTR static long g_syncIntervalS = 6 * 3600;
RTC_DATA_ATTR static long g_syncStaleS    = 3 * 86400;
RTC_DATA_ATTR static long g_syncRetryS    = 30 * 60;
RTC_DATA_ATTR static long g_bootAwakeS    = 120;
RTC_DATA_ATTR static long g_rotation      = 0;
RTC_DATA_ATTR static long g_fullRefreshS  = 3600;
#if MARTEN_PANEL == 75
// hour_format: 24, or 12 for a 12-hour face with AM / PM (7.5" only so
// far; see drawTimeHack). Anything but 12 means 24.
RTC_DATA_ATTR static long g_hourFormat    = 24;
#endif

// Weather (docs/wx-job-spec.md). Both faces show it; only the 7.5" one
// has room to say "Feels like" over the number.
RTC_DATA_ATTR static long g_wxLeadS    = 1800;    // show the hour containing now + this
RTC_DATA_ATTR static long g_wxMaxAgeS  = 43200;   // oldest forecast worth showing
RTC_DATA_ATTR static long g_wxFeels    = 1;       // 1 = "feels like", 0 = actual
RTC_DATA_ATTR static long g_tempUnit   = 0;       // 0 = Fahrenheit, 1 = Celsius

// Wobbly time (borrowed from critterchron's WobblyTimeSource): the time
// on the glass drifts about the true time, always between these two
// offsets in seconds (either may be negative). Both 0, the default, is
// off. See wobbleStep().
RTC_DATA_ATTR static long g_wobbleMinS = 0;
RTC_DATA_ATTR static long g_wobbleMaxS = 0;

// Whether a sync that cannot get the time over the configured network may
// borrow an open one (see syncOpen). Off unless the device header says
// `#define MARTEN_OPEN_WIFI 1` or the open_wifi key is set: the header's
// value is what a clock that has never reached Stra2us goes by.
#ifndef MARTEN_OPEN_WIFI
#define MARTEN_OPEN_WIFI 0
#endif
RTC_DATA_ATTR static long g_openWifi = MARTEN_OPEN_WIFI;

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
#if MARTEN_PANEL == 75
    { "hour_format",      &g_hourFormat,    24,        12,   24 },
#endif
    { "wx_lead_s",        &g_wxLeadS,       1800,      0,    21600 },
    { "wx_max_age_s",     &g_wxMaxAgeS,     43200,     3600, 172800 },
    { "wx_feels_like",    &g_wxFeels,       1,         0,    1 },
    { "temp_unit",        &g_tempUnit,      0,         0,    1 },
    { "wobble_min_seconds", &g_wobbleMinS,  0,         -3600, 3600 },
    { "wobble_max_seconds", &g_wobbleMaxS,  0,         -3600, 3600 },
    { "open_wifi",        &g_openWifi,      MARTEN_OPEN_WIFI, 0, 1 },
};

RTC_DATA_ATTR static int64_t  g_lastSync     = 0;
RTC_DATA_ATTR static int64_t  g_lastSyncTry  = 0;
RTC_DATA_ATTR static int64_t  g_lastSlot     = 0;
RTC_DATA_ATTR static int      g_lastShownMin = -1;   // -2 = dashes on screen
// The date on the glass, packed month*1000 + day*10 +
// weekday (0 = Sunday); -1 = none or dashes.
RTC_DATA_ATTR static int      g_lastShownDate = -1;
// The weather on the glass, packed so that anything that
// changes the picture changes the number:
//   bit 0      1 = the "Feels like" label is shown
//   bit 1      unit letter: 0 = F, 1 = C
//   bits 2-5   WxIcon
//   bits 6+    temperature + 200, or 0 for dashes and no picture
// WX_BLANK (negative) is dashes with no unit letter either, used when even
// the time is unknown.
static const int WX_BLANK = -1;
// Other negative values put "where the time came from" in the weather's
// place, for a clock with no forecast to show (see faceWx):
//   SRC_NOLINK         the last sync failed: the Wi-Fi picture struck out
//   SRC_NTP            the usual network, but the time is NTP's, not
//                      Stra2us's: the Wi-Fi picture and "NTP"
//   SRC_OPEN and below a borrowed open network: the Wi-Fi picture with a
//                      warning triangle, and the network's name. A hash of
//                      the name is folded in so a different network is a
//                      different picture.
// With a forecast on the glass a borrowed network still shows: the
// warning picture takes the weather picture's place (its WxIcon field
// holds NETI_WARN). So an unplanned network is never silent.
static const int SRC_NOLINK = -2, SRC_NTP = -3, SRC_OPEN = -4;
// Pictures after the weather ones in ICON29 / ICON75; gen_icons75.py's
// NAMES is the order.
enum NetIcon { NETI_WARN = 12, NETI_OFF = 13, NETI_WIFI = 14 };
RTC_DATA_ATTR static int      g_lastShownWx  = WX_BLANK;
// The forecast as last read from Stra2us, kept through sleep so that a
// failed sync does not blank it; its age and coverage do, in time.
RTC_DATA_ATTR static char     g_wx[512]      = "";
RTC_DATA_ATTR static int      g_wxStatus     = WX_NONE;   // of the last look-up
RTC_DATA_ATTR static bool     g_baseValid    = false;
RTC_DATA_ATTR static long     g_lastFullBucket = -1;  // see show()
RTC_DATA_ATTR static uint32_t g_updates      = 0;
RTC_DATA_ATTR static uint32_t g_wakes        = 0;
RTC_DATA_ATTR static long     g_lastDriftS   = 0;
RTC_DATA_ATTR static long     g_lastRefreshMs = 0;
RTC_DATA_ATTR static long     g_lastNapMs    = 0;    // of that, spent in light sleep
RTC_DATA_ATTR static long     g_lastSyncMs   = 0;    // radio-on time of the last sync

// Rate compensation (see the section of that name further down).
RTC_DATA_ATTR static float    g_ratePpm      = 0;    // learned: +ve = our clock runs fast
RTC_DATA_ATTR static bool     g_rateValid    = false;
RTC_DATA_ATTR static float    g_rawPpm       = 0;    // rate measured over the last interval
RTC_DATA_ATTR static long     g_lastDriftMs  = 0;    // error left AFTER compensation
RTC_DATA_ATTR static int64_t  g_corrBaseUs   = 0;    // system time when last corrected
RTC_DATA_ATTR static long     g_lastIntervalS = 0;   // length of the interval just measured
// The copy of the rate held in Stra2us, which is what survives a reset.
RTC_DATA_ATTR static float    g_storedPpm    = 0;
RTC_DATA_ATTR static bool     g_storedValid  = false;
RTC_DATA_ATTR static bool     g_rateFromHint = false; // still running on the stored value
// Where the last time fix came from, for the status line: "s2" (Stra2us),
// "ntp", or "none"; and the network round trip of the sample that was used
// (-1 when unknown, as with NTP).
RTC_DATA_ATTR static char     g_timeSrc[6]   = "none";
RTC_DATA_ATTR static long     g_timeRttMs    = -1;
RTC_DATA_ATTR static char     g_s2Status[64] = "off";
// The network the last successful sync used: whether it was a borrowed
// open one, and if so its name. g_shownNet is the name as it stands on
// the glass, which a quick refresh needs in order to redraw the old image.
RTC_DATA_ATTR static bool     g_netOpen      = false;
RTC_DATA_ATTR static char     g_netName[33]  = "";
RTC_DATA_ATTR static char     g_shownNet[33] = "";
static const char*            g_drawNet      = g_netName;   // which of the two drawFace prints
// Failed syncs in a row, which stretches the wait before the next try
// (retryDelay), and where in the list of open networks the next try
// starts (syncOpen).
RTC_DATA_ATTR static int      g_syncFails    = 0;
RTC_DATA_ATTR static int      g_openNext     = 0;
// Wobbly time: the offset now, the one it is heading for, and the slot
// it was last moved at.
RTC_DATA_ATTR static float    g_wobOffset    = 0;
RTC_DATA_ATTR static float    g_wobTarget    = 0;
RTC_DATA_ATTR static int64_t  g_wobLast      = 0;
RTC_DATA_ATTR static bool     g_wobOn        = false;

// Anything after 2023 means the clock has been set at least once.
static bool timeValid() { return time(nullptr) > 1700000000; }

// --------------------------------------------------------------- panel --
// Two drivers behind the same three calls:
//   panelFull()        show fb with a full (flashing) refresh
//   panelPartialOld()  where PANEL_NEEDS_OLD: fb holds what is on the glass now
//   panelPartial()     show fb with a quick refresh of what changed
// Each leaves the panel in its deep sleep.

#if MARTEN_PANEL == 29
static const int PW = 128, PH = 296;
static const int BUSY_WHEN = HIGH;          // BUSY pin level while working
#elif MARTEN_PANEL == 75
static const int PW = 800, PH = 480;
static const int BUSY_WHEN = LOW;
#else
#error "marten: MARTEN_PANEL must be 29 or 75"
#endif
static const int ROW_BYTES = PW / 8;
static uint8_t fb[ROW_BYTES * PH];          // bit set = white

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

// Returns ms waited, or -1 on timeout.
static long waitIdle(unsigned long timeoutMs) {
    unsigned long start = millis();
    while (digitalRead(PIN_BUSY) == BUSY_WHEN) {
        if (millis() - start > timeoutMs) return -1;
        delay(2);
    }
    return (long)(millis() - start);
}

// --- Sleeping through the refresh ---------------------------------------
// A refresh takes the panel 1.6 s (quick) to 2.6 s (full), and all the
// processor has to do meanwhile is wait for BUSY. Waiting at full power
// was most of what an update cost, so on battery wakes it light-sleeps
// instead and lets the BUSY pin (or a timeout) wake it.
//
// Not after a cold boot: light sleep takes the USB port down, and the
// cold-boot awake window exists so that an upload can get in. That also
// means a board that misbehaves here can always be reflashed after RESET.
static bool g_canNap = false;               // set in setup()

// The panel's control lines are latched for the duration, as they are for
// deep sleep, in case the chip lets its pins go while it sleeps.
static void napHold(bool on) {
    const int pins[] = { PIN_CS, PIN_RST, PIN_PWR };
    for (int pin : pins) {
        if (pin < 0) continue;
        if (on) gpio_hold_en((gpio_num_t)pin); else gpio_hold_dis((gpio_num_t)pin);
    }
}

// delay(), asleep when allowed.
static void napMs(unsigned long ms) {
    if (!g_canNap) { delay(ms); return; }
    Serial.flush();
    napHold(true);
    esp_sleep_enable_timer_wakeup((uint64_t)ms * 1000ULL);
    if (esp_light_sleep_start() != ESP_OK) delay(ms);
    esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);
    napHold(false);
    g_lastNapMs += (long)ms;
}

// waitIdle(), asleep when allowed. Wakes on the BUSY pin reaching its idle
// level, or at the timeout. Returns ms waited, or -1 on timeout.
static long waitIdleNap(unsigned long timeoutMs) {
    if (!g_canNap) return waitIdle(timeoutMs);
    unsigned long start = millis();
    Serial.flush();
    napHold(true);
    gpio_wakeup_enable((gpio_num_t)PIN_BUSY,
                       BUSY_WHEN == HIGH ? GPIO_INTR_LOW_LEVEL : GPIO_INTR_HIGH_LEVEL);
    esp_sleep_enable_gpio_wakeup();
    while (digitalRead(PIN_BUSY) == BUSY_WHEN) {
        unsigned long used = millis() - start;
        if (used >= timeoutMs) break;
        esp_sleep_enable_timer_wakeup((uint64_t)(timeoutMs - used) * 1000ULL);
        // If the chip declines to sleep, this degrades to the ordinary
        // polling wait rather than spinning.
        if (esp_light_sleep_start() != ESP_OK) delay(2);
    }
    gpio_wakeup_disable((gpio_num_t)PIN_BUSY);
    esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);
    napHold(false);
    long took = (long)(millis() - start);
    g_lastNapMs += took;
    return digitalRead(PIN_BUSY) == BUSY_WHEN ? -1 : took;
}

static void writeRam(uint8_t ramCmd) {
    cmd(ramCmd);
    digitalWrite(PIN_DC, HIGH);
    digitalWrite(PIN_CS, LOW);
    SPI.writeBytes(fb, sizeof(fb));
    digitalWrite(PIN_CS, HIGH);
}

#if MARTEN_PANEL == 29
// COPY of fw/fisher/src/fisher.cpp's panel driver. Keep in step.

// Partial-refresh waveform from Waveshare's open-source driver
// (epd2in9_V2.cpp, MIT-style licence, (c) Waveshare 2020), unmodified.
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

static void setWindowFull() {
    cmd(0x44); data(0x00); data(ROW_BYTES - 1);
    cmd(0x45); data(0x00); data(0x00); data((PH - 1) & 0xFF); data((PH - 1) >> 8);
    cmd(0x4E); data(0x00);
    cmd(0x4F); data(0x00); data(0x00);
    waitIdle(1000);
}

// Deep sleep mode 1: the panel keeps its image RAM, which is what lets a
// partial refresh work after the ESP32 itself has restarted.
static void panelSleep() {
    cmd(0x10); data(0x01);
}

// Switched supply only (PANEL_SWITCHED); otherwise these do nothing.
// Up: supply first, then the lines. Down: every line low first, then the
// supply, so the module is never fed through an input. MOSI is left low
// by clocking out a zero byte with the panel deselected.
static void panelPowerUp() {
    if (!PANEL_SWITCHED) return;
    digitalWrite(PIN_PWR, HIGH);
    delay(10);                              // the module's regulator and capacitors
    digitalWrite(PIN_CS, HIGH);
    digitalWrite(PIN_DC, HIGH);
    digitalWrite(PIN_RST, HIGH);
    delay(2);
}

static void panelPowerDown() {
    if (!PANEL_SWITCHED) return;
    SPI.transfer(0x00);                     // CS is high: nobody is listening
    digitalWrite(PIN_CS, LOW);
    digitalWrite(PIN_DC, LOW);
    digitalWrite(PIN_RST, LOW);
    digitalWrite(PIN_PWR, LOW);
}

// Reset and set up the controller from nothing.
static void panelInit() {
    digitalWrite(PIN_RST, HIGH); delay(20);
    digitalWrite(PIN_RST, LOW);  delay(5);
    digitalWrite(PIN_RST, HIGH); delay(20);
    waitIdle(2000);
    cmd(0x12); delay(10); waitIdle(2000);

    cmd(0x01); data((PH - 1) & 0xFF); data((PH - 1) >> 8); data(0x00);
    cmd(0x11); data(0x03);
    cmd(0x3C); data(0x05);
    cmd(0x21); data(0x00); data(0x80);
    cmd(0x18); data(0x80);
    setWindowFull();
}

static long panelFull() {
    panelPowerUp();
    panelInit();
    writeRam(0x24);
    writeRam(0x26);
    cmd(0x22); data(0xF7);
    cmd(0x20);
    delay(10);
    long took = waitIdleNap(15000);
    panelSleep();
    panelPowerDown();
    return took;
}

// Switched supply only. A quick refresh drives each pixel by comparing
// the new image with the previous one, which the controller normally
// still holds from last time. Having been unpowered it holds nothing, so
// it is set up from scratch and given the previous image (in fb) as its
// "old" memory; panelPartial() then carries on without its usual reset.
// NOT YET PROVEN ON HARDWARE: if quick refreshes come out wrong with the
// switched supply, this sequence is the place to look.
static void panelPartialOld() {
    if (!PANEL_SWITCHED) return;
    panelPowerUp();
    panelInit();
    writeRam(0x26);
}

static long panelPartial() {
    if (!PANEL_SWITCHED) {
        // The short reset pulse is what wakes the controller from its
        // deep sleep. (Switched: panelPartialOld() has just set it up.)
        digitalWrite(PIN_RST, LOW);  delay(2);
        digitalWrite(PIN_RST, HIGH); delay(2);
        waitIdle(2000);
    }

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
    long took = waitIdleNap(5000);
    panelSleep();
    panelPowerDown();
    return took;
}

#else  // MARTEN_PANEL == 75
// Waveshare 7.5" V2. The command sequences follow two published drivers
// for this panel (GxEPD2's GxEPD2_750_T7 and Waveshare's epd7in5_V2);
// the code is our own. NOT YET PROVEN ON HARDWARE.
//
// How it differs from the 2.9" panel:
//  - BUSY is LOW while the panel works.
//  - The controller holds two images, "old" (0x10) and "new" (0x13), and
//    a quick refresh drives only the pixels that differ between them.
//    Its deep sleep loses both, and we deep-sleep it between every update,
//    so a quick refresh must send the old image again first. We do not
//    keep a copy: the old image is simply redrawn from the time last
//    shown (see show()).
//  - A full refresh uses the waveform stored in the panel. A quick one
//    uses the short table below, which leaves unchanged pixels alone.

// Quick-refresh waveforms, registers 0x20..0x25 (VCOM, white>white,
// black>white, white>black, black>black, border). Each is one phase
// group of 6 bytes; the controller wants 42, the rest zero.
static const uint8_t LUT75[6][6] = {
    { 0x00, 0x1E, 0x05, 0x1E, 0x05, 0x01 },
    { 0x00, 0x1E, 0x05, 0x1E, 0x05, 0x01 },
    { 0x5A, 0x1E, 0x05, 0x1E, 0x05, 0x01 },
    { 0x84, 0x1E, 0x05, 0x1E, 0x05, 0x01 },
    { 0x00, 0x1E, 0x05, 0x1E, 0x05, 0x01 },
    { 0x00, 0x1E, 0x05, 0x1E, 0x05, 0x01 },
};

// Wake from deep sleep (only a reset does that) and set what both kinds
// of refresh share.
static void panelStart() {
    digitalWrite(PIN_RST, HIGH); delay(20);
    digitalWrite(PIN_RST, LOW);  delay(4);
    digitalWrite(PIN_RST, HIGH); delay(20);
    cmd(0x01); data(0x07); data(0x07); data(0x3F); data(0x3F);   // drive voltages
    cmd(0x00); data(0x1F);                  // black/white, waveform from the panel
    cmd(0x61); data(0x03); data(0x20); data(0x01); data(0xE0);   // 800 x 480
    cmd(0x15); data(0x00);
    cmd(0x50); data(0x29); data(0x07);      // data polarity: 1 = white
    cmd(0x60); data(0x22);
}

static void panelPowerOn() {
    cmd(0x04);
    delay(20);
    waitIdle(1000);
}

// Power the drivers down, then deep sleep.
static void panelSleep() {
    cmd(0x02);
    delay(5);
    waitIdle(1000);
    cmd(0x07); data(0xA5);
}

static long panelRefresh(unsigned long timeoutMs) {
    cmd(0x12);
    napMs(100);                             // BUSY takes a moment to drop
    long took = waitIdleNap(timeoutMs);
    panelSleep();
    return took < 0 ? took : took + 100;
}

static long panelFull() {
    panelStart();
    panelPowerOn();
    writeRam(0x10);
    writeRam(0x13);
    return panelRefresh(15000);
}

// First half of a quick refresh: fb holds the image now on the glass.
static void panelPartialOld() {
    panelStart();
    cmd(0x00); data(0x3F);                  // waveform from the tables below
    cmd(0x82); data(0x26);                  // VCOM -2.0 V
    cmd(0x50); data(0x39); data(0x07);      // as above, border left floating
    for (int r = 0; r < 6; r++) {
        cmd(0x20 + r);
        for (int i = 0; i < 42; i++) data(i < 6 ? LUT75[r][i] : 0x00);
    }
    panelPowerOn();
    writeRam(0x10);
}

// Second half: fb holds the new image.
static long panelPartial() {
    writeRam(0x13);
    return panelRefresh(8000);
}
#endif  // MARTEN_PANEL

// ------------------------------------------------------------- drawing --
// The 2.9" geometry and face are a COPY of fisher's (fisher.cpp has the
// reasoning: digits 98 px tall over a 28 px strip, the time in Hack Bold,
// segments kept only for the dashes). Keep in step.

#if MARTEN_PANEL == 29
static const int LW = 296, LH = 128;
static const int DIGIT_W = 65, DIGIT_H = 98, DIGIT_T = 16, SEG_GAP = 2;
static const int DIGIT_Y = 0;
static const int DIGIT_X[4] = { 0, 71, 160, 231 };
static const int COLON_X = 148, COLON_DY = 20, COLON_HALF = 6;

static inline void px(int lx, int ly) {
    if (lx < 0 || lx >= LW || ly < 0 || ly >= LH) return;
    int x, y;
    if (g_rotation == 0) { x = PW - 1 - ly; y = lx; }
    else                 { x = ly;          y = PH - 1 - lx; }
    fb[y * ROW_BYTES + x / 8] &= ~(0x80 >> (x & 7));
}
#else
// 7.5": the time across the top, and under a rule a band with the day
// and date on the left and the forecast temperature on the right (see
// drawBand). 40 px (8 mm) clear at each side. The panel is landscape as
// it comes; display_rotation 1 turns it over.
static const int LW = 800, LH = 480;
static const int DIGIT_W = 150, DIGIT_H = 270, DIGIT_T = 36, SEG_GAP = 4;
static const int DIGIT_Y = 16;
static const int DIGIT_X[4] = { 40, 206, 444, 610 };
static const int COLON_X = 400, COLON_DY = 56, COLON_HALF = 13;

static inline void px(int lx, int ly) {
    if (lx < 0 || lx >= LW || ly < 0 || ly >= LH) return;
    int x = lx, y = ly;
    if (g_rotation != 0) { x = PW - 1 - lx; y = PH - 1 - ly; }
    fb[y * ROW_BYTES + x / 8] &= ~(0x80 >> (x & 7));
}
#endif

static void hseg(int x0, int x1, int yc, int half) {
    for (int dy = -half; dy <= half; dy++)
        for (int x = x0 + abs(dy); x <= x1 - abs(dy); x++) px(x, yc + dy);
}

static void vseg(int xc, int y0, int y1, int half) {
    for (int dx = -half; dx <= half; dx++)
        for (int y = y0 + abs(dx); y <= y1 - abs(dx); y++) px(xc + dx, y);
}

static const uint8_t SEG[10] = {
    0b1111110, 0b0110000, 0b1101101, 0b1111001, 0b0110011,
    0b1011011, 0b1011111, 0b1110000, 0b1111111, 0b1111011,
};
static const uint8_t SEG_DASH = 0b0000001;

// A seven-segment glyph whose cell starts at x0.
static void drawGlyphAt(int x0, uint8_t s) {
    const int half = DIGIT_T / 2, gap = SEG_GAP;
    const int xl = x0 + half, xr = x0 + DIGIT_W - 1 - half;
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

static void drawGlyph(int slot, uint8_t s) { drawGlyphAt(DIGIT_X[slot], s); }

static void drawColonAt(int cx) {
    for (int k = -1; k <= 1; k += 2) {
        int cy = DIGIT_Y + DIGIT_H / 2 + k * COLON_DY;
        for (int dy = -COLON_HALF; dy <= COLON_HALF; dy++)
            for (int dx = -COLON_HALF; dx <= COLON_HALF; dx++) px(cx + dx, cy + dy);
    }
}

static void drawColon() { drawColonAt(COLON_X); }

// hh < 0 draws --:--
static void drawTime(int hh, int mm) {
    memset(fb, 0xFF, sizeof(fb));
    if (hh < 0) {
        for (int i = 0; i < 4; i++) drawGlyph(i, SEG_DASH);
    } else {
        drawGlyph(0, SEG[hh / 10]);
        drawGlyph(1, SEG[hh % 10]);
        drawGlyph(2, SEG[mm / 10]);
        drawGlyph(3, SEG[mm % 10]);
    }
    drawColon();
}

#if MARTEN_PANEL == 75
static const Glyph75* findGlyph(const Font75& f, char c) {
    for (int i = 0; i < f.count; i++) if (f.glyphs[i].c == c) return &f.glyphs[i];
    return nullptr;
}

static int textWidth(const Font75& f, const char* s) {
    int w = 0;
    for (; *s; s++) { const Glyph75* g = findGlyph(f, *s); if (g) w += g->adv; }
    return w;
}

// Left edge at x, letters standing on `baseline`. Characters the font
// does not have are skipped.
static void drawText(const Font75& f, int x, int baseline, const char* s) {
    for (; *s; s++) {
        const Glyph75* g = findGlyph(f, *s);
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
    if (id <= 0 || id >= (int)(sizeof(ICON75) / sizeof(ICON75[0]))) return;
    const uint8_t* row = ICON75[id];
    for (int iy = 0; iy < ICON75_SIZE; iy++, row += ICON75_ROW_BYTES)
        for (int ix = 0; ix < ICON75_SIZE; ix++)
            if (row[ix / 8] & (0x80 >> (ix & 7))) px(x + ix, y + iy);
}

// The time on the 7.5" face, in Hack Bold like the 2.9" clocks. The
// digits, their stretch and every position here come from gen_font75.py
// (TIME75_* in font75.h), which explains the sizes. Each digit's glyph is
// a full cell wide with the pen at the top of its ink.
//
// hour_format 12: no leading zero (that cell stays blank for 1 to 9), and
// AM or PM at the right-hand end, AM level with the top of the digits and
// PM with the bottom, LCD fashion. Only the one that applies is drawn.
// Midnight is 12:00 AM and noon 12:00 PM.
// hour_format 24: all four digits, moved right to sit centred, since
// nothing stands in the AM / PM column.
//
// Until 2027-01 this face was seven-segment shapes; the 12-hour version
// of that gave the leading 1 a slot one stroke wide. The segments remain
// for the --:-- dashes (drawTime).
static void drawTimeHack(int hh, int mm) {
    memset(fb, 0xFF, sizeof(fb));
    const bool h12 = (g_hourFormat == 12);
    const int dx = h12 ? 0 : TIME75_SHIFT_24;
    int hour = hh;
    if (h12) hour = (hh % 12) ? (hh % 12) : 12;
    char d[4][2] = { { (char)('0' + hour / 10), 0 }, { (char)('0' + hour % 10), 0 },
                     { (char)('0' + mm / 10), 0 },   { (char)('0' + mm % 10), 0 } };
    for (int i = 0; i < 4; i++) {
        if (i == 0 && h12 && hour < 10) continue;
        drawText(FONT_TIME, TIME75_X[i] + dx, TIME75_Y, d[i]);
    }
    for (int k = -1; k <= 1; k += 2) {
        const int cy = TIME75_COLON_Y + k * TIME75_COLON_DY;
        for (int y = -TIME75_COLON_HALF; y <= TIME75_COLON_HALF; y++)
            for (int x = -TIME75_COLON_HALF; x <= TIME75_COLON_HALF; x++)
                px(TIME75_COLON_X + dx + x, cy + y);
    }
    if (h12) {
        if (hh < 12) drawText(FONT_AMPM, TIME75_AMPM_X, TIME75_AM_BASE, "AM");
        else         drawText(FONT_AMPM, TIME75_AMPM_X, TIME75_PM_BASE, "PM");
    }
}

// The band under the time. Left: day over date. Right: the temperature,
// a degree sign with a small unit letter tucked under its ring, and
// "Feels like" above when that is what the number is. Between them, in
// the middle of whatever room is left, the forecast picture.
// `date` is packed as g_lastShownDate (negative draws dashes) and `wx` as
// g_lastShownWx. 0x7F is the font's degree sign.
static const int BAND_RULE_Y = 312, BAND_LEFT = 40, BAND_RIGHT = 760;
static const int BAND_BASE = 456;       // the date and the temperature stand on this
static const int LABEL_BASE = 348;      // "Feels like"
static const int ICON_Y = 323;          // centres the picture between rule and base
static const int UNIT_DX = 6;           // unit letter starts this far right of the ring's middle
static void drawBand(int date, int wx) {
    for (int y = BAND_RULE_Y; y < BAND_RULE_Y + 2; y++)
        for (int x = BAND_LEFT; x < BAND_RIGHT; x++) px(x, y);

    static const char* const DOW[7] = { "SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT" };
    char day[4] = "---", md[8] = "-----";
    if (date >= 0) {
        strcpy(day, DOW[date % 10 % 7]);
        snprintf(md, sizeof(md), "%02d-%02d", date / 1000, (date / 10) % 100);
    }
    drawText(FONT_SMALL, BAND_LEFT, 384, day);
    drawText(FONT_SMALL, BAND_LEFT, BAND_BASE, md);
    int leftEnd = BAND_LEFT + max(textWidth(FONT_SMALL, day), textWidth(FONT_SMALL, md));

    // No forecast, and something to say about the network instead: the
    // picture against the right margin, and the network's name (or "NTP")
    // to its left, cut short if it would reach the date.
    if (wx <= SRC_NOLINK) {
        int ix = BAND_RIGHT - ICON75_SIZE;
        drawIcon(wx == SRC_NOLINK ? NETI_OFF : wx == SRC_NTP ? NETI_WIFI : NETI_WARN, ix, ICON_Y);
        char name[33] = "";
        if (wx == SRC_NTP) strcpy(name, "NTP");
        else if (wx <= SRC_OPEN) strlcpy(name, g_drawNet, sizeof(name));
        int room = ix - 16 - (leftEnd + 24);
        while (name[0] && textWidth(FONT_LABEL, name) > room) name[strlen(name) - 1] = '\0';
        drawText(FONT_LABEL, ix - 16 - textWidth(FONT_LABEL, name), BAND_BASE, name);
        return;
    }

    bool have = wx >= 0 && (wx >> 6) != 0;
    char num[8] = "--";
    if (have) snprintf(num, sizeof(num), "%d", (wx >> 6) - 200);
    char unit[2] = { (char)(wx < 0 ? '\0' : ((wx >> 1) & 1) ? 'C' : 'F'), '\0' };

    // The temperature block is set against the right margin.
    int numW = textWidth(FONT_LARGE, num);
    int degW = textWidth(FONT_LARGE, "\x7f");
    int unitAt = numW + degW / 2 + UNIT_DX;
    int blockW = max(numW + degW, unitAt + textWidth(FONT_UNIT, unit));
    int x = BAND_RIGHT - blockW;
    drawText(FONT_LARGE, x, BAND_BASE, num);
    drawText(FONT_LARGE, x + numW, BAND_BASE, "\x7f");
    drawText(FONT_UNIT, x + unitAt, BAND_BASE, unit);

    // The label starts over the number, unless that would run it off the
    // right margin (a one-digit temperature is narrower than the words).
    int rightStart = x;
    if (have && (wx & 1)) {
        static const char LABEL[] = "Feels like";
        int lx = min(x, BAND_RIGHT - textWidth(FONT_LABEL, LABEL));
        drawText(FONT_LABEL, lx, LABEL_BASE, LABEL);
        rightStart = lx;
    }
    if (have)
        drawIcon((wx >> 2) & 15, leftEnd + (rightStart - leftEnd - ICON75_SIZE) / 2, ICON_Y);
}

#else
// ---- 2.9": the strip under the time. A copy of fisher's; see the
// comments on drawStrip there. ----

static const Glyph29* findGlyph(const Font29& f, char c) {
    for (int i = 0; i < f.count; i++) if (f.glyphs[i].c == c) return &f.glyphs[i];
    return nullptr;
}

static int textWidth(const Font29& f, const char* s) {
    int w = 0;
    for (; *s; s++) { const Glyph29* g = findGlyph(f, *s); if (g) w += g->adv; }
    return w;
}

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

// One digit of the time, in its cell; each glyph's xoff centres its ink.
static void drawDigit(int slot, int d) {
    const char s[2] = { (char)('0' + d), '\0' };
    drawText(FONT29_TIME, DIGIT_X[slot], DIGIT_Y + TIME29_BASE, s);
}

// "THU 12-31" from the left edge; from the right edge the unit letter,
// before it the temperature and degree sign, and the picture just left
// of that if it clears the date. `date` and `wx` are packed as
// g_lastShownDate and g_lastShownWx; `date` must not be negative.
static const int STRIP_BASE = 126, STRIP_EDGE = 2, STRIP_ICON_Y = 102, STRIP_ICON_GAP = 6;
static void drawStrip(int date, int wx) {
    static const char* const DOW[7] = { "SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT" };
    char left[12];
    snprintf(left, sizeof(left), "%s %02d-%02d", DOW[date % 10 % 7],
             date / 1000, (date / 10) % 100);
    drawText(FONT29_TEXT, STRIP_EDGE, STRIP_BASE, left);
    int leftEnd = STRIP_EDGE + textWidth(FONT29_TEXT, left);

    // No forecast, and something to say about the network instead (see
    // SRC_NOLINK): the network's name or "NTP" from the right edge, cut
    // short to fit, and the picture before it.
    if (wx <= SRC_NOLINK) {
        char name[33] = "";
        if (wx == SRC_NTP) strcpy(name, "NTP");
        else if (wx <= SRC_OPEN) strlcpy(name, g_drawNet, sizeof(name));
        int room = LW - STRIP_EDGE - (leftEnd + 2 * STRIP_ICON_GAP + ICON29_SIZE);
        while (name[0] && textWidth(FONT29_NAME, name) > room) name[strlen(name) - 1] = '\0';
        int nx = LW - STRIP_EDGE - textWidth(FONT29_NAME, name);
        drawText(FONT29_NAME, nx, STRIP_BASE, name);
        drawIcon(wx == SRC_NOLINK ? NETI_OFF : wx == SRC_NTP ? NETI_WIFI : NETI_WARN,
                 nx - (name[0] ? STRIP_ICON_GAP : 0) - ICON29_SIZE, STRIP_ICON_Y);
        return;
    }

    bool have = wx >= 0 && (wx >> 6) != 0;
    char num[8] = "--";
    if (have) snprintf(num, sizeof(num), "%d", (wx >> 6) - 200);
    strlcat(num, "\x7f", sizeof(num));
    const char* unit = (wx >= 0 && ((wx >> 1) & 1)) ? "C" : "F";
    int x = LW - STRIP_EDGE - textWidth(FONT29_UNIT, unit);
    drawText(FONT29_UNIT, x, STRIP_BASE, unit);
    x -= textWidth(FONT29_TEXT, num);
    drawText(FONT29_TEXT, x, STRIP_BASE, num);

    int iconX = x - STRIP_ICON_GAP - ICON29_SIZE;
    if (have && iconX >= leftEnd + STRIP_ICON_GAP)
        drawIcon((wx >> 2) & 15, iconX, STRIP_ICON_Y);
}
#endif

// What the band should say about the weather when the display reads
// `shown` (UTC), packed as g_lastShownWx. Anything short of a forecast we
// are sure is for that hour gives dashes.
static int wxFor(time_t shown) {
    int temp = 0, rain = 0;
    WxIcon icon = WXI_NONE;
    WxStatus st = wxLookup(g_wx, (int64_t)time(nullptr), (int64_t)shown,
                           g_wxLeadS, g_wxMaxAgeS, g_wxFeels != 0, g_tempUnit != 0,
                           &temp, &icon, &rain);
    g_wxStatus = st;
    int unit = g_tempUnit ? 2 : 0;
    if (st != WX_OK || temp < -199 || temp > 999) return unit;
    return ((((temp + 200) << 4) | (int)icon) << 2) | unit | (g_wxFeels ? 1 : 0);
}

// What actually goes in the weather's place: the forecast if there is
// one, and otherwise whatever is worth knowing about how the clock got
// its time (see SRC_NOLINK). A clock that reached Stra2us over its own
// network and simply has no forecast keeps its dashes.
static int faceWx(int wx) {
    bool have = wx >= 0 && (wx >> 6) != 0;
    if (have) {
        if (g_netOpen) wx = (wx & ~(15 << 2)) | (NETI_WARN << 2);
        return wx;
    }
    if (g_lastSyncTry > g_lastSync) return SRC_NOLINK;
    if (g_netOpen) {
        uint32_t h = 2166136261u;
        for (const char* c = g_netName; *c; c++) h = (h ^ (uint8_t)*c) * 16777619u;
        return SRC_OPEN - (int)(h & 0x3FFF);
    }
    if (strcmp(g_timeSrc, "ntp") == 0) return SRC_NTP;
    return wx;
}

// Wobbly time: how many seconds to add to the true time for the redraw
// at `slot`. The idea and the rates are critterchron's WobblyTimeSource:
// pick an offset at random between the two limits, run the shown clock
// 30% fast or 30% slow until it gets there, pick another. The shown time
// never runs backwards (the slow rate is still forwards), and it is only
// the face that moves: syncing, rate compensation and the choice of the
// forecast's hour all stay on true time. The date is worked out from the
// wobbled time, so a clock that reads 00:01 also reads the new day.
//
// A sleeping clock cannot advance a virtual clock continuously as
// critterchron does, so the offset is moved once per redraw by the time
// since the last one. Limits of 0 and 0 (the default) turn it off and
// return the face to true time at the next redraw.
static const float WOBBLE_RATE = 0.3f;      // how far from 1.0 the shown clock runs
static long wobbleStep(time_t slot) {
    long lo = min(g_wobbleMinS, g_wobbleMaxS), hi = max(g_wobbleMinS, g_wobbleMaxS);
    if (lo == 0 && hi == 0) { g_wobOn = false; g_wobOffset = 0; return 0; }
    auto pick = [&]() { g_wobTarget = (float)(lo + (long)(esp_random() % (uint32_t)(hi - lo + 1))); };
    // First use, or the limits have moved and left the offset outside
    // them: start somewhere inside.
    if (!g_wobOn || g_wobOffset < lo - 1 || g_wobOffset > hi + 1) {
        pick();
        g_wobOffset = g_wobTarget;
        pick();
        g_wobLast = (int64_t)slot;
        g_wobOn = true;
        return lround(g_wobOffset);
    }
    float elapsed = (float)((int64_t)slot - g_wobLast);
    if (elapsed < 0) elapsed = 0;
    g_wobLast = (int64_t)slot;
    float gap = g_wobTarget - g_wobOffset;
    float step = elapsed * WOBBLE_RATE;
    if (step >= fabsf(gap)) { g_wobOffset = g_wobTarget; pick(); }
    else g_wobOffset += (gap > 0) ? step : -step;
    return lround(g_wobOffset);
}

// Everything on the glass, from the three values that are remembered
// across sleep: `key` as g_lastShownMin (negative = dashes), `date` as
// g_lastShownDate, `wx` as g_lastShownWx.
static void drawFace(int key, int date, int wx) {
#if MARTEN_PANEL == 75
    // `key` is always minutes on the 24-hour clock; only the drawing
    // differs. Dashes are seven-segment shapes in either format.
    if (key >= 0) drawTimeHack(key / 60, key % 60);
    else drawTime(-1, 0);
    drawBand(date, wx);
#else
    // Dashes are segments and stand alone: with no trusted time there is
    // no trusted date, nor any way to pick the forecast's hour.
    if (key < 0 || date < 0) { drawTime(-1, 0); return; }
    memset(fb, 0xFF, sizeof(fb));
    drawDigit(0, key / 60 / 10);
    drawDigit(1, key / 60 % 10);
    drawDigit(2, key % 60 / 10);
    drawDigit(3, key % 60 % 10);
    drawColon();
    drawStrip(date, wx);
#endif
}

// `date` and `wx` (packed as g_lastShownDate and g_lastShownWx) are what
// the face prints under the time; -1 and WX_BLANK with dashes.
static void show(int hh, int mm, long bucket = -1, int date = -1, int wx = WX_BLANK) {
    int key = (hh < 0) ? -2 : hh * 60 + mm;
    if (key == g_lastShownMin && date == g_lastShownDate && wx == g_lastShownWx) return;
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
    // Where a quick refresh needs the image it is replacing (the 7.5"
    // panel, and a 2.9" whose supply is switched off between updates), it
    // is redrawn from the time and date last shown (never dashes: those
    // always take the full path above).
    if (!full && PANEL_NEEDS_OLD) {
        g_drawNet = g_shownNet;
        drawFace(g_lastShownMin, g_lastShownDate, g_lastShownWx);
        panelPartialOld();
    }
    g_drawNet = g_netName;
    drawFace(key, date, wx);
    strlcpy(g_shownNet, g_netName, sizeof(g_shownNet));
    g_lastNapMs = 0;
    g_lastRefreshMs = full ? panelFull() : panelPartial();
    g_baseValid = true;
    g_lastShownMin = key;
    g_lastShownDate = date;
    g_lastShownWx = wx;
    g_updates++;
    Serial.printf("shown %02d:%02d %s refresh %ld ms\n", hh, mm,
                  full ? "full" : "partial", g_lastRefreshMs);
}

// ------------------------------------------------------------- battery --
// A board with the divider fitted says so in its device header with
// `#define MARTEN_VBAT 1`: two 1M resistors from battery + to GND, the
// midpoint to D2, and 0.1 uF from D2 to GND. Without the define the pin is
// left alone and the status line has no vbat field (a floating pin would
// report nonsense).
//
// The pack is read at the start of each sync, before the radio comes on,
// so the figure is the resting voltage and not one sagging under load.
// It is reported, nothing more: no low-battery shutdown yet.
#if defined(MARTEN_VBAT) && defined(MARTEN_PIN_VBAT)
static const bool HAVE_VBAT = true;
static const int  PIN_VBAT  = MARTEN_PIN_VBAT;
#else
static const bool HAVE_VBAT = false;
static const int  PIN_VBAT  = -1;
#endif
RTC_DATA_ATTR static float g_vbat = 0;

static void readVbat() {
    if (!HAVE_VBAT) return;
    // analogReadMilliVolts applies the chip's factory calibration. The
    // divider halves the pack voltage.
    uint32_t mv = 0;
    const int N = 16;
    for (int i = 0; i < N; i++) mv += analogReadMilliVolts(PIN_VBAT);
    g_vbat = (float)mv / N * 2.0f / 1000.0f;
}

// ---------------------------------------------------------------- time --

// Same rule and same arithmetic as fisher's localOffset().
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

// ------------------------------------------------------------- stra2us --

// How long Stra2us keeps each status line: seven days, the server's
// maximum. The default is one hour, shorter than the gap between reports,
// so without this there would never be more than one report to look at.
static const uint32_t HEARTBEAT_TTL_S = 604800;

static Stra2us g_s2(STRA2US_HOST, STRA2US_PORT, STRA2US_CLIENT_ID,
                    STRA2US_SECRET_HEX, STRA2US_APP, DEVICE_NAME);

// Long-term memory for the learned rate, in the clock's own Stra2us key.
//
// After a reset (no rate yet): read the stored value and start from it, so
// the first six hours after a battery change are corrected too instead of
// running ~37 s fast.
//
// Otherwise: write the rate back when it has moved by RATE_STORE_STEP_PPM
// or more since the stored copy — but only when the interval it was
// measured over was at least RATE_STORE_MIN_S. A short interval gives a
// noisy rate (the network time it is measured against is only good to a
// few tenths of a second), and a noisy value must not become the thing
// the clock trusts after its next reset. In steady state this writes very
// rarely.
static const float RATE_STORE_STEP_PPM = 20.0f;
static const long  RATE_STORE_MIN_S    = 1800;
static void rememberRate() {
    if (!g_rateValid) {
        double v;
        if (g_s2.getOwnNumber("learned_rate_ppm", v) == Stra2us::FOUND &&
            v > -20000.0 && v < 20000.0) {
            g_ratePpm = (float)v;
            g_rateValid = true;
            g_rateFromHint = true;
            g_storedPpm = (float)v;
            g_storedValid = true;
            Serial.printf("rate: starting from stored %.0f ppm\n", g_ratePpm);
        }
        return;
    }
    if (g_lastIntervalS < RATE_STORE_MIN_S) return;
    g_rateFromHint = false;     // a trustworthy measurement has now refined it
    if (g_storedValid && fabsf(g_ratePpm - g_storedPpm) < RATE_STORE_STEP_PPM) return;
    if (g_s2.setOwnNumber("learned_rate_ppm", (double)g_ratePpm) == 200) {
        g_storedPpm = g_ratePpm;
        g_storedValid = true;
        Serial.printf("rate: stored %.0f ppm\n", g_ratePpm);
    }
}

// Same pass as fisher's s2Sync(): read every setting (stopping at the
// first failure so a dead server cannot hold the radio up), then publish
// the status line. A failed read leaves the current value alone; only a
// definite "not set" drops back to the default.
static void s2Sync() {
    bool ok = true;
    double v;
    Stra2us::Result r;
    long oldRotation = g_rotation;
#if MARTEN_PANEL == 75
    long oldHourFormat = g_hourFormat;
#endif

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

    // A change of rotation or of hour format must repaint from scratch
    // even if the minute has not changed: a quick refresh would be told
    // the old picture in the new layout.
    bool relaid = g_rotation != oldRotation;
#if MARTEN_PANEL == 75
    relaid = relaid || g_hourFormat != oldHourFormat;
#endif
    if (relaid) {
        g_lastShownMin = -3;
        g_lastSlot = 0;
    }
    char readErr[48];
    strlcpy(readErr, g_s2.lastError(), sizeof(readErr));
    if (ok) rememberRate();

    // The forecast. Found: keep it. Definitely not there: drop what we
    // held. No trustworthy answer: keep what we held; its own age decides
    // how long it stays on the glass. Read into a spare buffer so a failed
    // read cannot damage the held copy.
    char wxAge[16] = "-";
    if (ok) {
        static char fresh[sizeof(g_wx)];
        r = g_s2.getOwnText("wx", fresh, sizeof(fresh));
        if (r == Stra2us::FOUND)        memcpy(g_wx, fresh, sizeof(g_wx));
        else if (r == Stra2us::NOT_SET) g_wx[0] = '\0';
        else Serial.printf("wx: read failed: %s\n", g_s2.lastError());
    }
    wxFor(time(nullptr));               // for the status line: sets g_wxStatus
    {
        const char* c = strchr(g_wx, ',');
        if (c) snprintf(wxAge, sizeof(wxAge), "%ld", (long)(time(nullptr) - atoll(c + 1)));
    }

    // sync_ms is how long the radio was up for the PREVIOUS sync (this
    // one is not over yet): the number that turns sync_interval_s into
    // a battery cost. wakes counts deep-sleep wakes since the last reset.
    char wxField[48] = "";
    // wx: ok / none / bad / old / nohour, as the face would treat the
    // forecast right now; wx_age: seconds since the job collected it.
    snprintf(wxField, sizeof(wxField), " wx=%s wx_age=%s",
             wxStatusName((WxStatus)g_wxStatus), wxAge);
    char vbatField[16] = "";
    if (HAVE_VBAT) snprintf(vbatField, sizeof(vbatField), " vbat=%.2f", g_vbat);
    // net: "home", or "open:<name>" on a borrowed network (spaces in the
    // name become underscores, to keep the line one field per word).
    // wobble: (min<now<max) seconds, as critterchron prints it; only when on.
    char netField[56] = " net=home";
    if (g_netOpen) {
        snprintf(netField, sizeof(netField), " net=open:%s", g_netName);
        for (char* c = netField + 1; *c; c++) if (*c == ' ') *c = '_';
    }
    char wobField[48] = "";
    if (g_wobOn) snprintf(wobField, sizeof(wobField), " wobble=(%ld<%ld<%ld)s",
                          min(g_wobbleMinS, g_wobbleMaxS), lround(g_wobOffset),
                          max(g_wobbleMinS, g_wobbleMaxS));
    char hb[768];
    snprintf(hb, sizeof(hb),
        "up=%lu wall=%lu fw=marten rssi=%d "
        "tz=%.2f dst=%ld drift_s=%ld updates=%lu refresh_ms=%ld cfg=%s "
        "sync_s=%ld redraw_s=%ld offset_s=%ld advance_s=%ld rot=%ld awake_s=%ld full_s=%ld "
        "wakes=%lu sync_ms=%ld chip=%s drift_ms=%ld raw_ppm=%.0f rate_ppm=%.0f rate_src=%s "
        "time_src=%s rtt_ms=%ld nap_ms=%ld%s%s%s%s",
        (unsigned long)(millis() / 1000), (unsigned long)time(nullptr),
        (int)WiFi.RSSI(),
        localOffset(time(nullptr)) / 3600.0f, g_dstRule,
        g_lastDriftS, (unsigned long)g_updates, g_lastRefreshMs, ok ? "ok" : "stale",
        g_syncIntervalS, g_redrawPeriodS, g_redrawOffsetS, g_timeAdvanceS,
        g_rotation, g_bootAwakeS, g_fullRefreshS, (unsigned long)g_wakes, g_lastSyncMs,
        ESP.getChipModel(), g_lastDriftMs, g_rawPpm, g_rateValid ? g_ratePpm : 0.0f,
        !g_rateValid ? "none" : g_rateFromHint ? "stored" : "measured",
        g_timeSrc, g_timeRttMs, g_lastNapMs, wxField, vbatField, netField, wobField);
    int st = g_s2.publish(STRA2US_APP "/public/heartbeep", hb, HEARTBEAT_TTL_S);

    if (!ok)            snprintf(g_s2Status, sizeof(g_s2Status), "read:%s", readErr);
    else if (st != 200) snprintf(g_s2Status, sizeof(g_s2Status), "pub:%s", g_s2.lastError());
    else                strlcpy(g_s2Status, "ok", sizeof(g_s2Status));
    Serial.printf("stra2us: %s tz=%.2f dst=%ld%s%s\n", g_s2Status, g_tzStdHours, g_dstRule,
                  wxField, vbatField);
}

// --------------------------------------------------- rate compensation --
//
// The RC sleep oscillator makes the clock run at a steady wrong rate. Each
// sync tells us exactly how wrong: the error that built up, divided by the
// time it built up over. We keep a running estimate of that rate
// (g_ratePpm, parts per million, positive = fast) and take it back out a
// little at a time, at every wake, so the error never accumulates.
//
// What a sync then measures is only what compensation failed to remove.
// So the true rate over the interval just ended is the rate we were
// applying PLUS the leftover error per unit time; that is raw_ppm, and the
// estimate moves part of the way toward it each sync (see doSync for how
// far). Part way, not all the way, so one odd reading (a warm afternoon,
// a slow reply from the time source) cannot throw the estimate, while a
// real change is absorbed over a few syncs.
//
// The estimate lives in RTC memory, which survives deep sleep but not a
// reset or a flat battery. So the clock also keeps a copy in Stra2us, as
// its own key learned_rate_ppm, and reads it back at boot as a starting
// point (see rememberRate). This is the board's own measurement of
// itself, not a figure built into the firmware: a brand-new board has
// nothing stored, runs its first interval uncompensated, and the first
// sync after that sets the rate outright.

static int64_t nowUs() {
    struct timeval tv;
    gettimeofday(&tv, nullptr);
    return (int64_t)tv.tv_sec * 1000000LL + tv.tv_usec;
}

static void setUs(int64_t us) {
    struct timeval tv = { (time_t)(us / 1000000LL), (suseconds_t)(us % 1000000LL) };
    settimeofday(&tv, nullptr);
}

// Remove the error that has built up since the last correction. Called at
// every wake and just before a sync measures the clock.
static void applyRate() {
    if (!g_rateValid || g_corrBaseUs == 0 || !timeValid()) return;
    int64_t now = nowUs();
    int64_t elapsed = now - g_corrBaseUs;
    if (elapsed <= 0) return;
    int64_t excess = (int64_t)((double)elapsed * g_ratePpm / 1e6);
    setUs(now - excess);
    g_corrBaseUs = now - excess;
}

// SNTP calls this at the instant it sets the clock. Capturing the moment
// here, rather than noticing afterwards in a polling loop, is what makes
// the drift measurement good to a few milliseconds instead of fifty.
static volatile bool    s_ntpHit = false;
static volatile int64_t s_ntpTrueUs = 0;      // the time NTP set
static volatile int64_t s_ntpAtMicros = 0;    // our monotonic clock at that instant
static void onNtp(struct timeval* tv) {
    s_ntpAtMicros = (int64_t)esp_timer_get_time();
    s_ntpTrueUs = (int64_t)tv->tv_sec * 1000000LL + tv->tv_usec;
    s_ntpHit = true;
}

// ---------------------------------------------------------------- sync --

// Ask Stra2us for the time. Several samples are taken and the one with the
// shortest round trip is kept: a reply that came back quickly cannot have
// been delayed much, so it is the most trustworthy, and the first exchange
// after Wi-Fi comes up is often a slow one. Anything over the limit is
// thrown away. The result is the true time (microseconds since the epoch)
// at the instant given by our own micros() in *atMicros.
static const int  TIME_SAMPLES    = 4;
static const long TIME_RTT_MAX_MS = 300;
static bool timeFromStra2us(int64_t* trueUs, uint32_t* atMicros) {
    long bestRtt = -1;
    for (int k = 0; k < TIME_SAMPLES; k++) {
        int64_t ms; uint32_t at; long rtt;
        if (!g_s2.getTime(ms, at, rtt)) {
            // No point repeating a request the server refuses or does not
            // know (an older server has no /time): go straight to NTP.
            if (k == 0) return false;
            continue;
        }
        if (rtt > TIME_RTT_MAX_MS) continue;
        if (bestRtt < 0 || rtt < bestRtt) {
            bestRtt = rtt;
            *trueUs = ms * 1000LL;
            *atMicros = at;
        }
    }
    if (bestRtt < 0) return false;
    g_timeRttMs = bestRtt;
    return true;
}

// The fallback: the ESP32's built-in SNTP. One reply, with no allowance
// for how long it took to arrive, so it is good to a few tenths of a
// second at best. Used when Stra2us cannot give the time.
static bool timeFromNtp(int64_t* trueUs, uint32_t* atMicros, unsigned long waitMs = 15000) {
    s_ntpHit = false;
    sntp_set_time_sync_notification_cb(onNtp);
    sntp_set_sync_status(SNTP_SYNC_STATUS_RESET);
    configTime(0, 0, "pool.ntp.org", "time.nist.gov");
    unsigned long n0 = millis();
    while (!s_ntpHit && millis() - n0 < waitMs) delay(20);
    if (!s_ntpHit) return false;
    *trueUs = s_ntpTrueUs;
    *atMicros = (uint32_t)s_ntpAtMicros;
    g_timeRttMs = -1;
    return true;
}

// The time over whatever network is joined: Stra2us first, NTP if that
// fails. Sets g_timeSrc. `ntpWaitMs` is how long NTP gets.
static bool getFix(int64_t* trueUs, uint32_t* atMicros, unsigned long ntpWaitMs) {
    if (timeFromStra2us(trueUs, atMicros)) {
        strlcpy(g_timeSrc, "s2", sizeof(g_timeSrc));
        // Stra2us does not set the clock for us (SNTP does): carry the
        // fix forward from the moment it was taken to now.
        setUs(*trueUs + (int64_t)(uint32_t)(micros() - *atMicros));
        return true;
    }
    if (timeFromNtp(trueUs, atMicros, ntpWaitMs)) {
        strlcpy(g_timeSrc, "ntp", sizeof(g_timeSrc));
        return true;
    }
    return false;
}

static bool joinNet(const char* ssid, const char* pass, unsigned long waitMs) {
    WiFi.disconnect();
    if (pass && pass[0]) WiFi.begin(ssid, pass);
    else                 WiFi.begin(ssid);
    unsigned long j0 = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - j0 < waitMs) delay(50);
    return WiFi.status() == WL_CONNECTED;
}

// The fallback when the configured network gives no time (or there is
// none configured): borrow an open network. Only with open_wifi on.
//
// Scan, keep the networks with no security at all, and try up to
// OPEN_TRIES of them, strongest first: join, then ask for the time. One
// that lets us join but gives no time (no connectivity, or a sign-in page
// in the way) is simply passed over; nothing here tries to get through a
// captive portal. The network that worked last time goes to the front.
// Otherwise each call starts where the last one stopped (g_openNext), so
// that among many useless networks successive syncs work through the
// list and do not keep asking the same three.
//
// Trust: Stra2us's replies are signed, NTP's are not, so on a network
// nobody chose the time is only as good as that network. The face says
// so for as long as the clock is running on a borrowed network (faceWx).
//
// Cost: the scan is 2 to 4 s of radio and each try up to OPEN_JOIN_MS
// plus the time requests. retryDelay() keeps a clock that finds nothing
// from repeating this often.
static const int OPEN_TRIES = 3;
static const unsigned long OPEN_JOIN_MS = 8000, OPEN_NTP_MS = 6000;
static bool syncOpen(int64_t* trueUs, uint32_t* atMicros, char* nameOut, size_t nameLen) {
    int n = WiFi.scanNetworks();        // strongest first
    static char cand[12][33];
    int count = 0;
    for (int i = 0; i < n && count < 12; i++) {
        if (WiFi.encryptionType(i) != WIFI_AUTH_OPEN) continue;
        String id = WiFi.SSID(i);
        if (id.length() == 0 || id.length() > 32 || id == WIFI_SSID) continue;
        bool dup = false;               // one entry per name, however many access points
        for (int k = 0; k < count; k++) dup = dup || id == cand[k];
        if (!dup) strlcpy(cand[count++], id.c_str(), sizeof(cand[0]));
    }
    WiFi.scanDelete();
    Serial.printf("open: %d networks seen, %d open\n", n, count);
    if (count == 0) return false;

    int order[OPEN_TRIES], tries = 0, last = -1;
    if (g_netOpen)
        for (int k = 0; k < count; k++)
            if (strcmp(cand[k], g_netName) == 0) last = k;
    if (last >= 0) order[tries++] = last;
    for (int k = 0; k < count && tries < OPEN_TRIES; k++) {
        int c = (g_openNext + k) % count;
        if (c != last) order[tries++] = c;
    }
    g_openNext = (g_openNext + OPEN_TRIES) % count;

    for (int t = 0; t < tries; t++) {
        const char* id = cand[order[t]];
        if (!joinNet(id, nullptr, OPEN_JOIN_MS)) { Serial.printf("open: %s: no join\n", id); continue; }
        if (getFix(trueUs, atMicros, OPEN_NTP_MS)) {
            Serial.printf("open: %s: time from %s\n", id, g_timeSrc);
            strlcpy(nameOut, id, nameLen);
            return true;
        }
        Serial.printf("open: %s: joined, no time\n", id);
    }
    return false;
}

// Radio up, get the time, learn the clock's rate, Stra2us pass, radio
// down.
static void doSync() {
    unsigned long m0 = millis();
    bool hadTime = timeValid();
    readVbat();                 // before the radio loads the pack
    applyRate();
    // Our clock's opinion of the time, tied to micros() so it can be
    // carried forward to the instant the true time is known.
    int64_t localUs = nowUs();
    uint32_t localAtMicros = micros();
    g_lastSyncTry = hadTime ? (int64_t)(localUs / 1000000LL) : 0;

    WiFi.mode(WIFI_STA);
    int64_t trueUs = 0;
    uint32_t atMicros = 0;
    bool got = false, joined = false, open = false;
    char openName[33] = "";
    // An empty WIFI_SSID is allowed: such a clock lives on open networks.
    if (WIFI_SSID[0]) {
        joined = joinNet(WIFI_SSID, WIFI_PASSWORD, 20000);
        if (joined) got = getFix(&trueUs, &atMicros, 15000);
    }
    if (!got && g_openWifi) {
        got = open = syncOpen(&trueUs, &atMicros, openName, sizeof(openName));
        joined = joined || got;
    }

    {
        if (got) {
            if (hadTime && g_lastSync > 0) {
                // What our clock read at the instant of the fix, against
                // what it should have read.
                int64_t ours = localUs + (int64_t)(uint32_t)(atMicros - localAtMicros);
                int64_t errUs = ours - trueUs;                  // +ve = we were ahead
                double intervalS = (double)(trueUs / 1000000LL - g_lastSync);
                g_lastIntervalS = (long)intervalS;
                g_lastDriftMs = (long)(errUs / 1000);
                g_lastDriftS = (long)((errUs + (errUs >= 0 ? 500000 : -500000)) / 1000000LL);
                // Only learn from a sane measurement: at least ten minutes
                // of running, and an implied rate an RC oscillator could
                // actually have. Anything else is a glitch (a reset clock,
                // a wild reply) and must not poison the estimate.
                if (intervalS >= 600) {
                    float residualPpm = (float)((double)errUs / intervalS);
                    float raw = (g_rateValid ? g_ratePpm : 0.0f) + residualPpm;
                    if (raw > -20000.0f && raw < 20000.0f) {
                        // How far to move toward this reading depends on how
                        // long it was measured over. The time reference has a
                        // roughly fixed error, so a short interval gives a
                        // noisy rate: half-way for four hours or more, less
                        // in proportion below that, never under a tenth.
                        // (With a flat one-half, ten-minute readings dragged
                        // the estimate around by hundreds of ppm on the bench,
                        // 2026-12-21.)
                        float gain = (float)(intervalS / 14400.0);
                        if (gain > 0.5f) gain = 0.5f;
                        if (gain < 0.1f) gain = 0.1f;
                        g_rawPpm = raw;
                        g_ratePpm = g_rateValid ? g_ratePpm + gain * residualPpm : raw;
                        g_rateValid = true;
                    }
                }
            }
            g_lastSync = (int64_t)(trueUs / 1000000LL);
            g_lastSyncTry = g_lastSync;
            g_corrBaseUs = nowUs();
            g_syncFails = 0;
            g_netOpen = open;
            strlcpy(g_netName, openName, sizeof(g_netName));
            s2Sync();
        } else if (joined) {
            strlcpy(g_s2Status, "no_time", sizeof(g_s2Status));
            Serial.println("sync: no time from Stra2us or NTP");
        } else {
            strlcpy(g_s2Status, "no_wifi", sizeof(g_s2Status));
            Serial.println("sync: Wi-Fi did not connect");
        }
        if (!got && g_syncFails < 30) g_syncFails++;
    }

    WiFi.disconnect(true);
    WiFi.mode(WIFI_OFF);
    g_lastSyncMs = (long)(millis() - m0);
    Serial.printf("sync took %ld ms; time from %s (rtt %ld ms); drift %ld ms, raw %.0f ppm, applying %.0f ppm\n",
                  g_lastSyncMs, g_timeSrc, g_timeRttMs, g_lastDriftMs, g_rawPpm, g_rateValid ? g_ratePpm : 0.0f);
}

// A sync is due once sync_interval_s has passed since the last SUCCESSFUL
// one. The retry delay applies only when an attempt has failed since then
// (g_lastSyncTry is later than g_lastSync): it stops a clock that has lost
// its Wi-Fi from trying on every wake.
//
// Until 2026-12-21 the retry delay was tested unconditionally, so it also
// held off the sync after a successful one, and a clock could never sync
// more often than sync_retry_s (30 minutes by default) whatever
// sync_interval_s said. It went unnoticed at the six-hour default and
// showed up as "missing" status lines with the interval set to ten
// minutes.
//
// The retry delay doubles with each failure in a row, from sync_retry_s
// up to a day: 30 min, 1 h, 2 h ... 24 h at the defaults. A failed sync
// is the dearest thing this clock does (20 s of radio waiting for its
// own network, and with open_wifi a scan and several joins on top), and
// a clock carried somewhere with no usable network would otherwise spend
// its battery asking. The cost is that after a long outage the clock can
// take up to a day to notice the network is back; it keeps good time on
// its own meanwhile, and a RESET asks at once.
static long retryDelay() {
    long d = g_syncRetryS;
    for (int k = 1; k < g_syncFails && d < 86400; k++) d *= 2;
    return min(d, 86400L);
}

static bool syncDue() {
    int64_t now = (int64_t)time(nullptr);
    if (now - g_lastSync < g_syncIntervalS) return false;
    bool failedSince = g_lastSyncTry > g_lastSync;
    return !failedSince || now - g_lastSyncTry >= retryDelay();
}

// --------------------------------------------------------------- sleep --

// Deep sleep until `secs` from now. Never returns: the next thing that
// runs is setup(), from the top.
//
// CS and RST are latched high first. In deep sleep the GPIOs stop being
// driven, and a floating CS or RST next to a clock line is an invitation
// for the panel's controller to see garbage or a reset. The hold keeps
// them where they are; setup() releases it.
//
// With a switched panel supply the three are latched LOW instead: the
// panel is unpowered, and a high line would feed it through its inputs.
static void sleepFor(long secs) {
    if (secs < 1) secs = 1;
    const int level = PANEL_SWITCHED ? LOW : HIGH;
    digitalWrite(PIN_CS, level);
    digitalWrite(PIN_RST, level);
    gpio_hold_en((gpio_num_t)PIN_CS);
    gpio_hold_en((gpio_num_t)PIN_RST);
    if (PIN_PWR >= 0) {
        digitalWrite(PIN_PWR, level);
        gpio_hold_en((gpio_num_t)PIN_PWR);
    }
    Serial.flush();
#if !SOC_GPIO_SUPPORT_HOLD_SINGLE_IO_IN_DSLP
    // Chips such as the C3 only honour per-pin holds in deep sleep once
    // this master switch is on; the C6 holds each pin on its own.
    gpio_deep_sleep_hold_en();
#endif
    esp_sleep_enable_timer_wakeup((uint64_t)secs * 1000000ULL);
    esp_deep_sleep_start();
}

// ----------------------------------------------------------- lifecycle --

// ------------------------------------------------------ time diagnostic --
// Built only with `make marten DIAG=1`. Compares the two time sources
// against the one thing here that is steadier than either: the chip's main
// crystal, which runs whenever it is awake and is good to about 10 ppm.
// Every round takes a fix from Stra2us and one from SNTP and prints each
// as an offset from our own monotonic clock, relative to the first
// Stra2us fix. A perfect source would print the same number every round
// (bar the crystal's own drift, under a millisecond a minute); the
// scatter from round to round is that source's jitter, and the gap
// between the two columns is how far they disagree. The clock never
// sleeps or draws in this mode. Not for a clock that is meant to run.
#ifdef MARTEN_TIME_DIAG
static const int  DIAG_ROUNDS  = 24;
static const long DIAG_EVERY_S = 15;
static void timeDiag() {
    unsigned long m0 = millis();
    WiFi.mode(WIFI_STA);
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
    while (WiFi.status() != WL_CONNECTED && millis() - m0 < 20000) delay(50);
    delay(4000);                    // let a serial reader attach
    Serial.printf("diag: wifi %s rssi %d\n",
                  WiFi.status() == WL_CONNECTED ? "up" : "DOWN", (int)WiFi.RSSI());
    bool haveBase = false;
    int64_t base = 0;
    for (int n = 0; n < DIAG_ROUNDS; n++) {
        int64_t t = 0; uint32_t at = 0;
        g_timeRttMs = -1;
        bool s2ok = timeFromStra2us(&t, &at);
        long rtt = g_timeRttMs;
        // Widen the 32-bit micros() stamp to the 64-bit monotonic clock.
        int64_t mono = esp_timer_get_time();
        int64_t s2Off = t - (mono - (int64_t)(uint32_t)((uint32_t)mono - at));
        if (s2ok && !haveBase) { base = s2Off; haveBase = true; }

        int64_t nt = 0; uint32_t nat = 0;
        bool ntpok = timeFromNtp(&nt, &nat);
        int64_t ntpOff = s_ntpTrueUs - s_ntpAtMicros;

        Serial.printf("diag %2d ", n);
        if (s2ok)  Serial.printf("s2_ms=%.1f rtt=%ld ", (double)(s2Off - base) / 1000.0, rtt);
        else       Serial.printf("s2=FAIL ");
        if (ntpok && haveBase) Serial.printf("ntp_ms=%.1f\n", (double)(ntpOff - base) / 1000.0);
        else                   Serial.printf("ntp=FAIL\n");
        delay(DIAG_EVERY_S * 1000UL);
    }
    Serial.println("diag: done");
    for (;;) delay(1000);
}
#endif

void setup() {
    // A timer wake is the normal once-per-redraw restart. Anything else
    // (power-up, RESET, a crash) is a cold boot: RTC memory has just been
    // re-initialised, so there is no time, no settings and no known image.
    bool cold = esp_sleep_get_wakeup_cause() != ESP_SLEEP_WAKEUP_TIMER;
    g_canNap = !cold;       // see "Sleeping through the refresh"
    if (!cold) g_wakes++;

    Serial.begin(115200);
    // With no USB host attached, writes to the USB serial port would
    // otherwise wait for one; on battery that wastes time on every wake.
    Serial.setTxTimeoutMs(0);

#ifdef MARTEN_TIME_DIAG
    timeDiag();
#endif

    gpio_hold_dis((gpio_num_t)PIN_CS);
    gpio_hold_dis((gpio_num_t)PIN_RST);
    // A switched panel supply starts (and mostly stays) off, with the
    // panel's lines low; panelPowerUp() raises them when it is needed.
    const int idle = PANEL_SWITCHED ? LOW : HIGH;
    if (PIN_PWR >= 0) {
        gpio_hold_dis((gpio_num_t)PIN_PWR);
        pinMode(PIN_PWR, OUTPUT);
        digitalWrite(PIN_PWR, idle);
        // As the panel's whole supply the pin needs all the drive it has.
        if (PANEL_SWITCHED) gpio_set_drive_capability((gpio_num_t)PIN_PWR, GPIO_DRIVE_CAP_3);
        else if (cold) delay(20);           // the panel's supply has only just come up
    }
    pinMode(PIN_CS, OUTPUT);   digitalWrite(PIN_CS, idle);
    pinMode(PIN_DC, OUTPUT);   digitalWrite(PIN_DC, idle);
    pinMode(PIN_RST, OUTPUT);  digitalWrite(PIN_RST, idle);
    // Pulled towards "idle", so a board with no panel fitted does not sit
    // out every timeout.
    pinMode(PIN_BUSY, BUSY_WHEN == HIGH ? INPUT_PULLDOWN : INPUT_PULLUP);
    SPI.begin(PIN_SCK, -1, PIN_MOSI, -1);
    // The 7.5" sends 48 kB per image, up to three per update.
    SPI.setFrequency(MARTEN_PANEL == 75 ? 4000000 : 2000000);

    if (cold) {
        Serial.printf("atomichron marten: cold boot on %s\n", ESP.getChipModel());
        if (HAVE_VBAT) { readVbat(); Serial.printf("vbat %.3f V\n", g_vbat); }
        show(-1, 0);            // --:-- until the time is known
    }

    // Take out whatever the sleep clock gained or lost since the last wake,
    // before anything reads the time.
    applyRate();

    if (!timeValid() || syncDue()) doSync();

    // No time at all (first boot with no Wi-Fi): dashes stay up, and we
    // come back to try again after the retry interval. The awake window
    // is honoured first so a mis-typed Wi-Fi password can still be fixed
    // by reflashing.
    //
    // During that window the clock keeps trying, every BOOT_RETRY_MS:
    // someone has just powered it up and is probably standing there, and
    // a network that was slow to answer (or an open one further down the
    // list) may do on the next go. After the window it drops to the
    // ordinary retry pace, starting from the shortest delay.
    if (!timeValid()) {
        show(-1, 0);
        static const unsigned long BOOT_RETRY_MS = 20000;
        unsigned long next = millis() + BOOT_RETRY_MS;
        while (cold && !timeValid() && millis() < (unsigned long)g_bootAwakeS * 1000UL) {
            delay(200);
            if ((long)(millis() - next) >= 0) {
                doSync();
                next = millis() + BOOT_RETRY_MS;
            }
        }
        if (!timeValid()) {
            g_syncFails = 1;
            sleepFor(retryDelay());
        }
    }

    for (;;) {
        time_t now = time(nullptr);
        long phase = g_redrawOffsetS % g_redrawPeriodS;
        time_t slot = ((now - phase) / g_redrawPeriodS) * g_redrawPeriodS + phase;

        if ((int64_t)slot != g_lastSlot) {
            g_lastSlot = (int64_t)slot;
            bool trusted = ((int64_t)now - g_lastSync) < g_syncStaleS;
            if (trusted) {
                // `real` is the true time this redraw stands for; `shown`
                // adds the wobble, if any. The date comes from `shown`,
                // the forecast's hour from `real`.
                time_t real = slot + g_timeAdvanceS;
                time_t shown = real + wobbleStep(slot);
                time_t local = shown + localOffset(shown);
                struct tm t;
                gmtime_r(&local, &t);
                int wx = faceWx(wxFor(real));
                show(t.tm_hour, t.tm_min, (long)(local / g_fullRefreshS),
                     (t.tm_mon + 1) * 1000 + t.tm_mday * 10 + t.tm_wday, wx);
            } else {
                show(-1, 0);
            }
        }

        // Reflash window after a cold boot: stay awake, USB stays up.
        if (cold && millis() < (unsigned long)g_bootAwakeS * 1000UL) {
            delay(200);
            continue;
        }

        if (syncDue()) doSync();

        // The RC-timed sleep can end a second or so early. Then the slot
        // has not changed yet; a short wait is cheaper than another full
        // sleep-and-restart cycle.
        long secs = (long)(slot + g_redrawPeriodS) - (long)time(nullptr);
        if (secs > 2) sleepFor(secs);
        delay(100);
    }
}

void loop() {}
