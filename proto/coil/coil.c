// atomichron — quartz-movement coil test (ATtiny85, built-in clock).
//
// Purpose: find out what the movement's coil needs before any real
// firmware is written — how short a drive pulse still steps it reliably,
// and how fast it can be stepped when catching up. Those two numbers set
// the clock's battery budget and its fast-forward speed.
//
// This runs on the ATtiny's factory clock (internal 8 MHz divided to
// 1 MHz), with NO fuse changes and NO crystal, so the chip still programs
// in the Tiny AVR Programmer's socket exactly as it always has. Timing
// here is only good to about 10%, which does not matter for this test.
// The watch crystal comes in the next step.
//
// Wiring (ATtiny85 DIP pin numbers):
//   pin 8 (VCC) -> 3.3 V          pin 4 (GND) -> ground
//   pin 5 (PB0) -> series resistor -> one coil lead
//   pin 6 (PB1) -> the other coil lead
//   pin 7 (PB2) -> push button to ground (or just touch a wire to ground)
//   0.1 uF across pins 8 and 4
// Series resistor: about 1.2 x the coil's measured resistance gives, from
// 3.3 V, the same current the coil got from its original 1.5 V cell.
//
// How to use it. Put a small tape flag on the movement's centre seconds
// pin so single steps are visible. Every test fires exactly 60 steps,
// which is one full turn of that pin: IF NO STEP WAS MISSED, THE FLAG ENDS
// EXACTLY WHERE IT STARTED. Each button press runs the next test in the
// table below; after the last it wraps round to the first.
//
//   press   steps/s   pulse    what it tells you
//     1        4      32 ms    baseline: should always pass
//     2        4      24 ms
//     3        4      16 ms
//     4        4      12 ms    pulse-length sweep: the shortest that
//     5        4       8 ms    still passes sets the running cost
//     6        4       6 ms
//     7        4       4 ms
//     8        8      16 ms
//     9       16      16 ms
//    10       24      16 ms    rate sweep: the fastest that still
//    11       32      15 ms    passes sets the catch-up speed
//    12       48      10 ms
//    13       64       7 ms
//
// The coil is driven the way the final clock will drive it: both pins
// idle low (no current), and each step raises one pin for the pulse
// length, alternating which pin, because the motor only advances on
// alternating polarity.

#define F_CPU 1000000UL

#include <avr/io.h>
#include <util/delay.h>

#define COIL_A  PB0
#define COIL_B  PB1
#define BUTTON  PB2

struct Test { uint8_t rateHz; uint8_t pulseMs; };

static const struct Test TESTS[] = {
    {  4, 32 }, {  4, 24 }, {  4, 16 }, {  4, 12 }, {  4,  8 }, {  4,  6 }, {  4,  4 },
    {  8, 16 }, { 16, 16 }, { 24, 16 }, { 32, 15 }, { 48, 10 }, { 64,  7 },
};
#define TEST_COUNT (sizeof(TESTS) / sizeof(TESTS[0]))

// _delay_ms() needs a compile-time constant, so variable waits are built
// from 1 ms pieces. The loop overhead makes these run slightly long; fine
// for a test whose clock is only 10% accurate anyway.
static void waitMs(uint16_t ms) {
    while (ms--) _delay_ms(1);
}

// Which way the next pulse goes. Kept across tests on purpose: the motor
// needs strict alternation, and restarting the pattern at each test would
// make the first step of every run a repeat of the previous polarity,
// which the rotor ignores — a false "missed step".
static uint8_t polarity = 0;

static void step(uint8_t pulseMs) {
    uint8_t pin = polarity ? COIL_B : COIL_A;
    polarity ^= 1;
    PORTB |= (1 << pin);
    waitMs(pulseMs);
    PORTB &= ~(1 << pin);
}

static void runTest(const struct Test* t) {
    uint16_t periodMs = 1000 / t->rateHz;
    for (uint8_t i = 0; i < 60; i++) {
        step(t->pulseMs);
        waitMs(periodMs - t->pulseMs);
    }
}

static uint8_t buttonDown(void) {
    return (PINB & (1 << BUTTON)) == 0;
}

int main(void) {
    DDRB  = (1 << COIL_A) | (1 << COIL_B);     // coil pins out, low
    PORTB = (1 << BUTTON);                     // pull-up on the button

    uint8_t next = 0;
    for (;;) {
        if (buttonDown()) {
            _delay_ms(30);                     // debounce
            if (!buttonDown()) continue;
            while (buttonDown()) _delay_ms(10);    // run on release
            _delay_ms(300);                    // let the hand settle from the press
            runTest(&TESTS[next]);
            next = (next + 1) % TEST_COUNT;
        }
        _delay_ms(5);
    }
}
