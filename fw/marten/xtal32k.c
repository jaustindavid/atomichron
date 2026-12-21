// Make the ESP32 keep time in sleep from an external 32.768 kHz watch
// crystal instead of its internal RC oscillator.
//
// Only built into clocks whose device header defines HAVE_XTAL32K (the
// crystal goes across D0/D1 on a XIAO ESP32-C6, with ~18 pF from each leg
// to ground). The Makefile adds the matching linker flag for those clocks.
//
// WHY THIS IS DONE BY INTERCEPTING A FUNCTION. Which oscillator drives the
// sleep clock ("RTC slow clock") is a build-time choice in ESP-IDF, and the
// precompiled libraries arduino-esp32 ships are built for the internal RC.
// There is no runtime switch. Changing the source from our own code after
// startup does not work either: on every wake from deep sleep the startup
// code re-selects the RC oscillator, measures ITS period, and then works
// out how long the chip slept by multiplying the sleep timer's tick count
// by that period — but the ticks were counted at the crystal's rate, about
// four times slower, so the clock would come back wrong by a factor of
// four on every wake.
//
// The only correct place to make the change is therefore inside startup
// itself, before it calibrates. The linker's --wrap option lets us do that
// without rebuilding the libraries: every call to rtc_clk_slow_src_set()
// is routed here first. When startup asks for the RC oscillator, we start
// the crystal, check that it is really oscillating at the right frequency,
// and if so select the crystal instead. Startup then calibrates whatever
// is selected, so all of ESP-IDF's own timekeeping (sleep durations, time
// across deep sleep) is correct with no further changes.
//
// THREE MORE interceptions are needed, all because startup still believes
// it selected the RC oscillator. Right after selecting, select_rtc_slow_clk
// (ESP-IDF esp_system/port/soc/esp32c6/clk.c) does this:
//
//     rtc_clk_32k_enable(false);          // 1. switch off the "unused" crystal
//     rtc_clk_32k_disable_external();     // 2. and its external-clock mode
//     rtc_clk_rc32k_enable(false);
//     <inline write to the PMU clock-power register>   // 3.
//     cal_val = rtc_clk_cal(RTC_CAL_RTC_MUX, ...);
//   } while (cal_val == 0);
//
// Calls 1 and 2 are refused while the crystal is the selected clock. Step
// 3 is the nasty one: IDF 5.5.4 writes the register that powers the 32 kHz
// oscillators in one go, computed from the source it ASKED for, which
// clears the crystal's power bit. It is inlined, so there is no function
// to intercept — but the very next thing called is rtc_clk_cal(), which
// can be. Our rtc_clk_cal() switches the crystal straight back on before
// measuring. The crystal is unpowered for a few microseconds, too short
// for it to stop.
//
// Without all of this the loop above never gets a reading and the chip
// hangs silently before setup(): no serial output at all, while the same
// switch done after startup works perfectly. It took an ordered trace of
// every intercepted call, plus a disassembly of the shipped library, to
// find step 3 (2026-12-21); the source for IDF 5.5.1 does not have it.
//
// This depends on the exact shape of that one ESP-IDF function, as built
// into arduino-esp32 3.3.8 (IDF 5.5.4). After a core update, if a crystal
// clock stops booting or reports clk=rc, disassemble select_rtc_slow_clk
// in libesp_system.a again before anything else.
//
// LOAD CAPACITORS MATTER MORE THAN IT SEEMS. ESP-IDF's calibration rejects
// a 32 kHz clock that is more than 0.05% (500 ppm) off nominal, and
// startup then loops retrying. A 12.5 pF crystal with no load capacitors
// measured about 250 ppm fast here: inside the window, but using half of
// it. Fit the capacitors.
//
// If the crystal is absent or will not start, the request goes through
// untouched and the clock runs on the RC oscillator exactly as before.
// marten reports which one is in use as clk= in its status line.
//
// The interceptions are wired up by the Makefile, which passes a
// -Wl,--wrap=<name> linker flag for each of the four functions.
//
// The proper fix is to build with CONFIG_RTC_CLK_SRC_EXT_CRYS, which needs
// ESP-IDF (or custom-built Arduino libraries). If marten ever moves to
// ESP-IDF, delete this file and set that option.

#include "creds.h"

#ifdef HAVE_XTAL32K

#include <stdint.h>
#include "soc/rtc.h"
#include "esp_rom_sys.h"
#include "esp_attr.h"

void __real_rtc_clk_slow_src_set(soc_rtc_slow_clk_src_t src);
void __real_rtc_clk_32k_enable(bool en);
void __real_rtc_clk_32k_disable_external(void);
uint32_t __real_rtc_clk_cal(rtc_cal_sel_t cal_clk, uint32_t slowclk_cycles);

// rtc_clk_cal() returns the measured period in microseconds as a fixed-
// point number with RTC_CLK_CAL_FRACT fractional bits, or 0 if the clock
// under test never ticked. A 32.768 kHz crystal has a period of 1e6/32768
// microseconds; anything more than 1% off that is not our crystal.
#define XTAL_PERIOD_Q   ((uint32_t)((1000000ULL << RTC_CLK_CAL_FRACT) / 32768ULL))
#define XTAL_TOLERANCE  (XTAL_PERIOD_Q / 100)

// 0 = not tried yet, 1 = running and selected, -1 = tried and failed.
// Ordinary static storage: it is re-initialised on every boot, including
// wakes from deep sleep, which is what we want — the check is repeated
// each time. On a wake the crystal is still running (it stays powered
// through sleep) so the check passes on the first try, in a few ms.
static int s_state = 0;

// Kept out of line so it stays in flash; only ever called during startup.
static __attribute__((noinline)) int xtalLooksRight(void) {
    uint32_t cal = rtc_clk_cal(RTC_CAL_32K_XTAL, 256);
    if (cal == 0) return 0;
    uint32_t diff = cal > XTAL_PERIOD_Q ? cal - XTAL_PERIOD_Q : XTAL_PERIOD_Q - cal;
    return diff <= XTAL_TOLERANCE;
}

// IRAM, like the function it stands in front of: ESP-IDF may call
// rtc_clk_slow_src_set() from sleep code while the flash cache is off, and
// code in flash cannot run then. After startup this only reads s_state and
// passes the call on, so nothing it touches lives in flash.
void IRAM_ATTR __wrap_rtc_clk_slow_src_set(soc_rtc_slow_clk_src_t src) {
    if (src == SOC_RTC_SLOW_CLK_SRC_RC_SLOW) {
        if (s_state == 0) {
            s_state = -1;
            rtc_clk_32k_enable(true);
            // A watch crystal can take the best part of a second to build
            // up from cold. Allow about two seconds on a cold boot; this
            // only costs time once, at power-up.
            for (int i = 0; i < 20; i++) {
                if (xtalLooksRight()) { s_state = 1; break; }
                esp_rom_delay_us(100000);
            }
            if (s_state < 0) rtc_clk_32k_enable(false);
        }
        if (s_state > 0) src = SOC_RTC_SLOW_CLK_SRC_XTAL32K;
    }
    __real_rtc_clk_slow_src_set(src);
}

// Refuse to switch the crystal off while it is the selected sleep clock;
// see the header comment for why startup tries to. IRAM for the same
// reason as above. Our own "give up" call in the function above passes
// through, because s_state is negative by then.
void IRAM_ATTR __wrap_rtc_clk_32k_enable(bool en) {
    if (!en && s_state > 0) return;
    __real_rtc_clk_32k_enable(en);
}

void IRAM_ATTR __wrap_rtc_clk_32k_disable_external(void) {
    if (s_state > 0) return;
    __real_rtc_clk_32k_disable_external();
}

// Step 3 above: put the crystal's power back before any measurement, in
// case startup's inline register write has just removed it.
uint32_t IRAM_ATTR __wrap_rtc_clk_cal(rtc_cal_sel_t cal_clk, uint32_t slowclk_cycles) {
    if (s_state > 0 && !rtc_clk_32k_enabled()) __real_rtc_clk_32k_enable(true);
    return __real_rtc_clk_cal(cal_clk, slowclk_cycles);
}

#endif  // HAVE_XTAL32K
