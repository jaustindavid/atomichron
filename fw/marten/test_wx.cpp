// Host test for wx.h. From the top of the repository:
//   c++ -std=c++11 -Wall -Wextra -o /tmp/test_wx fw/marten/test_wx.cpp && /tmp/test_wx
#include <stdio.h>
#include <string>
#include "../fisher/src/wx.h"

static int g_fail = 0;
#define CHECK(cond) do { if (!(cond)) { printf("FAIL line %d: %s\n", __LINE__, #cond); g_fail++; } } while (0)

static const int64_t START = 1767222000;   // a whole UTC hour
static const int64_t COLLECTED = START + 3000;

struct Got { WxStatus s; int temp; WxIcon icon; int rain; };

static Got look(const std::string& v, int64_t now, int64_t at, long lead = 1800,
                long maxAge = 43200, bool feels = true, bool celsius = false) {
    Got g = { WX_OK, -999, WXI_NONE, -1 };
    g.s = wxLookup(v.empty() ? nullptr : v.c_str(), now, at, lead, maxAge, feels, celsius,
                   &g.temp, &g.icon, &g.rain);
    return g;
}

static std::string value(int hours = 24) {
    std::string v = "1," + std::to_string(COLLECTED) + "," + std::to_string(START);
    for (int i = 0; i < hours; i++) {
        // hour i: actual i.5 C, feels -i.5 C, alternating icons, rain 4*i %
        v += "," + std::to_string(i) + ".5:-" + std::to_string(i) + ".5:" +
             (i % 2 ? "10n" : "01d") + ":" + std::to_string(4 * i);
    }
    return v;
}

int main() {
    const std::string v = value();
    Got g;

    // Which hour: the one containing at + lead.
    g = look(v, COLLECTED, START + 100, 0);
    CHECK(g.s == WX_OK && g.icon == WXI_SUN && g.rain == 0);
    g = look(v, COLLECTED, START + 1799, 1800);
    CHECK(g.s == WX_OK && g.rain == 0);
    g = look(v, COLLECTED, START + 1800, 1800);
    CHECK(g.s == WX_OK && g.rain == 4 && g.icon == WXI_RAIN);
    g = look(v, COLLECTED, START + 100, 3600);
    CHECK(g.s == WX_OK && g.rain == 4);
    g = look(v, COLLECTED, START + 23 * 3600 + 5, 0);
    CHECK(g.s == WX_OK && g.rain == 92);

    // Units and rounding: convert first, round once.
    g = look(v, COLLECTED, START + 3600 * 3, 0, 43200, false, true);   // 3.5 C
    CHECK(g.temp == 4);
    g = look(v, COLLECTED, START + 3600 * 3, 0, 43200, true, true);    // -3.5 C
    CHECK(g.temp == -4);
    g = look(v, COLLECTED, START + 3600 * 3, 0, 43200, false, false);  // 38.3 F
    CHECK(g.temp == 38);
    g = look(v, COLLECTED, START + 3600 * 3, 0, 43200, true, false);   // 25.7 F
    CHECK(g.temp == 26);
    g = look("1,10,0,-17.8:-40:13n:100", 10, 0, 0);                    // -40 C = -40 F
    CHECK(g.s == WX_OK && g.temp == -40 && g.icon == WXI_SNOW && g.rain == 100);
    g = look("1,10,0,-17.8:-40:13n:100", 10, 0, 0, 43200, false);      // -0.04 F
    CHECK(g.s == WX_OK && g.temp == 0);
    g = look("1,10,0,7:-0.5:04d:0", 10, 0, 0, 43200, true, true);      // halves away from zero
    CHECK(g.s == WX_OK && g.temp == -1 && g.icon == WXI_OVERCAST);
    g = look("1,10,0,37.8:7:99d:0", 10, 0, 0, 43200, false);           // 100.04 F, unknown icon
    CHECK(g.s == WX_OK && g.temp == 100 && g.icon == WXI_NONE);

    // Staleness.
    CHECK(look("", COLLECTED, START).s == WX_NONE);
    CHECK(look(v, COLLECTED + 43200, START).s == WX_OK);
    CHECK(look(v, COLLECTED + 43201, START).s == WX_OLD);
    CHECK(look(v, COLLECTED, START - 1801).s == WX_NOHOUR);            // before the first hour
    CHECK(look(v, COLLECTED, START + 24 * 3600, 0).s == WX_NOHOUR);    // past the last
    CHECK(look(value(3), COLLECTED, START + 3 * 3600, 0).s == WX_NOHOUR);
    CHECK(look("1,10,0", 10, 0, 0).s == WX_NOHOUR);                    // no entries at all

    // Things that must not be shown.
    CHECK(look("2" + v.substr(1), COLLECTED, START).s == WX_BAD);      // other version
    CHECK(look("hello", COLLECTED, START).s == WX_BAD);
    CHECK(look("1,10,1800,7:7:01d:0", 10, 1800, 0).s == WX_BAD);       // start not on the hour
    CHECK(look("1,10,0,7:7:01d:0,", 10, 3600, 0).s == WX_BAD);         // trailing comma
    CHECK(look("1,10,0,7:7:01d", 10, 0, 0).s == WX_BAD);               // field missing
    CHECK(look("1,10,0,7:7:01x:0", 10, 0, 0).s == WX_BAD);
    CHECK(look("1,10,0,7.45:7:01d:0", 10, 0, 0).s == WX_BAD);          // two decimals
    CHECK(look("1,10,0,280.5:280.5:01d:0", 10, 0, 0).s == WX_BAD);     // Kelvin
    CHECK(look("1,10,0,7:7:01d:101", 10, 0, 0).s == WX_BAD);
    CHECK(look("1,10,0,7:7:01d:0x", 10, 0, 0).s == WX_BAD);
    CHECK(look("1,10,0,:7:01d:0", 10, 0, 0).s == WX_BAD);
    // A broken entry elsewhere does not hide a good one.
    CHECK(look("1,10,0,junk,7:7:01d:0", 10, 3600, 0).s == WX_OK);

    printf(g_fail ? "%d FAILED\n" : "all wx checks passed\n", g_fail);
    return g_fail ? 1 : 0;
}
