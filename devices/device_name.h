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

// ESP32 (marten) clocks only: uncomment if a 32.768 kHz watch crystal is
// fitted across D0/D1. The firmware then keeps time in sleep from the
// crystal instead of the chip's much less accurate internal oscillator,
// and falls back by itself if the crystal does not start.
// #define HAVE_XTAL32K 1
