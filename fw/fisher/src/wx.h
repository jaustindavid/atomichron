// Reading a clock's `wx` value: the forecast the weather job writes to
// Stra2us. Format and rules: docs/wx-job-spec.md, version 1.
//
// Plain C++ with no Arduino in it, so the same file is compiled into the
// firmware and into the host test (fw/marten/test_wx.cpp). It lives in
// fw/fisher/src with the other files both clock families share; the
// Makefile copies it into the marten sketch.
//
//   1,<collected>,<start>,<temp>:<feels>:<icon>:<rain>,... one per hour
//
// Temperatures are Celsius with at most one decimal; <icon> is an
// OpenWeather code such as 10d; <rain> is a whole percent.
#pragma once
#include <stdint.h>

enum WxStatus {
    WX_OK,
    WX_NONE,     // no value held
    WX_BAD,      // wrong version, or it does not parse
    WX_OLD,      // collected too long ago
    WX_NOHOUR,   // no entry for the hour wanted
};

// The art a clock has. Several OpenWeather codes can share one.
enum WxIcon {
    WXI_NONE,        // unknown code: temperature only
    WXI_SUN,         // 01d clear
    WXI_MOON,        // 01n
    WXI_SUN_CLOUD,   // 02d few clouds
    WXI_MOON_CLOUD,  // 02n
    WXI_CLOUD,       // 03 scattered clouds
    WXI_OVERCAST,    // 04 broken or overcast
    WXI_SHOWERS,     // 09
    WXI_RAIN,        // 10
    WXI_THUNDER,     // 11
    WXI_SNOW,        // 13
    WXI_FOG,         // 50
    WXI_COUNT
};

static inline const char* wxStatusName(WxStatus s) {
    switch (s) {
        case WX_OK:     return "ok";
        case WX_NONE:   return "none";
        case WX_BAD:    return "bad";
        case WX_OLD:    return "old";
        default:        return "nohour";
    }
}

// A whole number, optional leading '-'. Moves p past it.
static inline bool wxInt(const char*& p, int64_t& out) {
    bool neg = (*p == '-');
    if (neg) p++;
    if (*p < '0' || *p > '9') return false;
    int64_t v = 0;
    int digits = 0;
    while (*p >= '0' && *p <= '9') {
        if (++digits > 12) return false;
        v = v * 10 + (*p++ - '0');
    }
    out = neg ? -v : v;
    return true;
}

// A temperature such as "7", "-7.4" or "-0.5", as tenths of a degree.
static inline bool wxTenths(const char*& p, long& out) {
    bool neg = (*p == '-');
    int64_t whole;
    if (!wxInt(p, whole)) return false;      // also takes the sign
    if (whole < 0) whole = -whole;
    long v = (long)whole * 10;
    if (*p == '.') {
        p++;
        if (*p < '0' || *p > '9') return false;
        v += *p++ - '0';
        if (*p >= '0' && *p <= '9') return false;   // one decimal at most
    }
    out = neg ? -v : v;
    return true;
}

// x / d rounded to the nearest whole number, halves away from zero.
static inline long wxRound(long x, long d) {
    return x >= 0 ? (x + d / 2) / d : -((-x + d / 2) / d);
}

static inline WxIcon wxIconFor(char a, char b, char dayNight) {
    bool day = (dayNight == 'd');
    int code = (a - '0') * 10 + (b - '0');
    switch (code) {
        case 1:  return day ? WXI_SUN : WXI_MOON;
        case 2:  return day ? WXI_SUN_CLOUD : WXI_MOON_CLOUD;
        case 3:  return WXI_CLOUD;
        case 4:  return WXI_OVERCAST;
        case 9:  return WXI_SHOWERS;
        case 10: return WXI_RAIN;
        case 11: return WXI_THUNDER;
        case 13: return WXI_SNOW;
        case 50: return WXI_FOG;
        default: return WXI_NONE;
    }
}

// Find what to show.
//   value     the text, or nullptr / "" if none is held
//   now       the true time, UTC seconds: judges the forecast's age
//   at        the time being displayed, UTC seconds: picks the hour, which
//             is the one containing at + leadS
//   feels     true for "feels like", false for the actual temperature
//   celsius   false gives Fahrenheit
// On WX_OK, *temp is whole degrees in the unit asked for (converted first,
// rounded once), *icon the art, *rain the chance of rain in percent.
static inline WxStatus wxLookup(const char* value, int64_t now, int64_t at,
                                long leadS, long maxAgeS, bool feels, bool celsius,
                                int* temp, WxIcon* icon, int* rain) {
    if (!value || !*value) return WX_NONE;
    const char* p = value;
    int64_t version, collected, start;
    if (!wxInt(p, version) || version != 1 || *p++ != ',') return WX_BAD;
    if (!wxInt(p, collected) || *p++ != ',') return WX_BAD;
    if (!wxInt(p, start) || start < 0 || start % 3600 != 0) return WX_BAD;
    if (now - collected > maxAgeS) return WX_OLD;

    int64_t t = at + leadS;
    int64_t hour = t - ((t % 3600) + 3600) % 3600;
    if (hour < start) return WX_NOHOUR;
    int64_t index = (hour - start) / 3600;

    // p is at the comma (or the end) after <start>. Step over `index`
    // entries to the comma in front of the one wanted.
    for (int64_t i = 0; ; i++) {
        if (*p != ',') return *p ? WX_BAD : WX_NOHOUR;
        p++;
        if (i == index) break;
        while (*p && *p != ',') p++;
    }
    if (!*p) return WX_BAD;                  // trailing comma

    long actualT, feelsT;
    int64_t pct;
    if (!wxTenths(p, actualT) || *p++ != ':') return WX_BAD;
    if (!wxTenths(p, feelsT) || *p++ != ':') return WX_BAD;
    char a = p[0], b = a ? p[1] : 0, dn = b ? p[2] : 0;
    if (a < '0' || a > '9' || b < '0' || b > '9' || (dn != 'd' && dn != 'n')) return WX_BAD;
    p += 3;
    if (*p++ != ':') return WX_BAD;
    if (!wxInt(p, pct) || pct < 0 || pct > 100) return WX_BAD;
    if (*p && *p != ',') return WX_BAD;

    long tenthsC = feels ? feelsT : actualT;
    if (tenthsC < -900 || tenthsC > 600) return WX_BAD;
    // F = C * 9/5 + 32. In hundredths of a degree: tenths * 18 + 3200.
    *temp = (int)(celsius ? wxRound(tenthsC, 10) : wxRound(tenthsC * 18 + 3200, 100));
    *icon = wxIconFor(a, b, dn);
    *rain = (int)pct;
    return WX_OK;
}
