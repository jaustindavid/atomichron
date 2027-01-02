// Template for a per-device header. Copy to devices/<device>.h (which git
// ignores) and fill in the real values; never put real values in this file.
//
// The build copies the chosen device's header to fw/<board>/src/creds.h,
// which is also ignored. Headers live out here, not inside fw/, so that a
// cloud compile of one clock does not upload every other clock's secret.
#pragma once

// Canonical device id: the Particle device name, and the Stra2us client id
// the device was provisioned under.
#define DEVICE_NAME          "device_name"
#define STRA2US_CLIENT_ID    DEVICE_NAME

// 64 hex characters, shown once when the device is provisioned in the
// Stra2us admin page ("Provision Device for App", app = atomichron).
#define STRA2US_SECRET_HEX   "0000000000000000000000000000000000000000000000000000000000000000"

// Device-facing Stra2us endpoint (plain HTTP; requests and replies are
// HMAC-signed). Production and staging are separate servers, and a device
// identity exists on only one of them.
#define STRA2US_HOST         "stra2us.example.com"
#define STRA2US_PORT         8153
#define STRA2US_APP          "atomichron"

// ESP32 (marten) clocks only: Wi-Fi credentials. Particle (fisher) clocks
// keep theirs in the Particle cloud and ignore these.
#define WIFI_SSID            "wifi-name"
#define WIFI_PASSWORD        "wifi-password"

// ESP32 (marten) clocks only: which board this is, as an arduino-esp32
// board id. Leave it out for a XIAO ESP32-C6. Supported so far:
//   XIAO_ESP32C3                  Seeed XIAO ESP32-C3
//   nologo_esp32c3_super_mini     ESP32-C3 "Super Mini"
// Each has its own pin map in fw/marten/marten.ino.
// #define MARTEN_BOARD XIAO_ESP32C3

// ESP32 (marten) clocks only: which display is fitted. 29 (the default) is
// the Waveshare 2.9" module; 75 is the 7.5" V2 panel on the driver HAT.
// #define MARTEN_PANEL 75

// ESP32 (marten) clocks with the 2.9" module only: the module's VCC wire
// goes to D0 instead of 3V3, so the firmware can cut the module's power
// between updates (it draws about 0.1 mA otherwise). XIAO ESP32-C6 only.
// #define MARTEN_PANEL_PWR 1

// ESP32 (marten) clocks only: when the network above gives no time, scan
// for open (no password) networks and borrow one. The face marks it. This
// is the value a clock uses until it has reached Stra2us, where the
// open_wifi key takes over. WIFI_SSID may be "" for a clock that is to
// live on open networks alone.
// #define MARTEN_OPEN_WIFI 1

// ESP32 (marten) clocks only: the battery divider is fitted on D2 (two 1M
// resistors and 0.1 uF; see fw/marten/marten.ino), so report vbat.
// #define MARTEN_VBAT 1
