#!/usr/bin/env python3
"""Make fw/marten/icons75.h: one-bit weather icons for the 7.5" clock face.

One 128 x 128 picture for each WxIcon in wx.h (same order). They are
drawn here from simple shapes at four times the size and reduced, so the
edges come out clean; nothing is copied from an icon set.

Run:  mech/.venv/bin/python fw/marten/gen_icons75.py [preview.png]
"""
import math
import sys
from pathlib import Path

from PIL import Image, ImageDraw

SIZE = 128
UNITS = 112     # the shapes below are laid out on a 112 x 112 grid
SS = 4          # drawn at SS times the size, then reduced
K = SS * SIZE / UNITS
NAMES = ["SUN", "MOON", "SUN_CLOUD", "MOON_CLOUD", "CLOUD", "OVERCAST",
         "SHOWERS", "RAIN", "THUNDER", "SNOW", "FOG",     # WxIcon 1..11
         # Not weather: where the time came from, shown in the weather's
         # place (NetIcon in marten.ino, which must keep this order).
         "WIFI_WARN",   # 12: on a network nobody configured
         "WIFI_OFF",    # 13: the last sync found no network at all
         "WIFI"]        # 14: the usual network, but no Stra2us (time by NTP)


class Pad:
    def __init__(self):
        self.img = Image.new("L", (SIZE * SS, SIZE * SS), 255)
        self.d = ImageDraw.Draw(self.img)

    def circle(self, x, y, r, ink=0):
        self.d.ellipse([(x - r) * K, (y - r) * K, (x + r) * K, (y + r) * K], fill=ink)

    def box(self, x0, y0, x1, y1, ink=0):
        self.d.rectangle([x0 * K, y0 * K, x1 * K, y1 * K], fill=ink)

    def line(self, x0, y0, x1, y1, w, ink=0):
        """A line with round ends."""
        self.d.line([x0 * K, y0 * K, x1 * K, y1 * K], fill=ink, width=int(w * K))
        self.circle(x0, y0, w / 2, ink)
        self.circle(x1, y1, w / 2, ink)

    def arc(self, cx, cy, r, w, a0, a1, ink=0):
        """Part of a ring of radius r and stroke w; angles in degrees,
        clockwise from three o'clock, with round ends."""
        self.d.arc([(cx - r) * K, (cy - r) * K, (cx + r) * K, (cy + r) * K],
                   a0, a1, fill=ink, width=int(w * K))
        for a in (a0, a1):
            m = r - w / 2
            self.circle(cx + m * math.cos(math.radians(a)),
                        cy + m * math.sin(math.radians(a)), w / 2, ink)

    def wifi(self, cx, cy, s=1.0):
        """The usual fan: a dot at (cx, cy) and three arcs above it."""
        self.circle(cx, cy, 8 * s)
        for r in (30, 52, 74):
            self.arc(cx, cy, r * s, 11 * s, 227, 313)

    def poly(self, pts, ink=0):
        self.d.polygon([(x * K, y * K) for x, y in pts], fill=ink)

    def sun(self, cx, cy, r, ray0, ray1, w):
        self.circle(cx, cy, r)
        for k in range(8):
            a = k * math.pi / 4
            self.line(cx + ray0 * math.cos(a), cy + ray0 * math.sin(a),
                      cx + ray1 * math.cos(a), cy + ray1 * math.sin(a), w)

    def moon(self, cx, cy, r):
        self.circle(cx, cy, r)
        self.circle(cx + r * 0.45, cy - r * 0.35, r * 0.9, 255)

    def cloud(self, x, y, s=1.0, grow=0.0, ink=0):
        """A cloud whose flat base runs from about x to x + 84s at height y."""
        for cx, cy, r in ((18, -18, 18), (40, -34, 26), (66, -22, 20), (70, -16, 16)):
            self.circle(x + cx * s, y + cy * s, r * s + grow, ink)
        self.box(x + 18 * s, y - 20 * s - grow, x + 70 * s, y + grow, ink)

    def cloud_over(self, x, y, s=1.0):
        """A cloud with a white margin, so it reads against what is behind."""
        self.cloud(x, y, s, grow=4, ink=255)
        self.cloud(x, y, s)

    def bits(self):
        small = self.img.resize((SIZE, SIZE), Image.LANCZOS)
        px = small.load()
        out = []
        for y in range(SIZE):
            for xb in range(0, SIZE, 8):
                byte = 0
                for bit in range(8):
                    if px[xb + bit, y] < 128:
                        byte |= 0x80 >> bit
                out.append(byte)
        return out, small.point(lambda v: 0 if v < 128 else 255)


def draw(name):
    p = Pad()
    if name == "SUN":
        p.sun(56, 56, 24, 34, 48, 8)
    elif name == "MOON":
        p.moon(50, 58, 40)
    elif name == "SUN_CLOUD":
        p.sun(40, 38, 17, 25, 34, 6)
        p.cloud_over(22, 98, 0.95)
    elif name == "MOON_CLOUD":
        p.moon(40, 40, 28)
        p.cloud_over(22, 98, 0.95)
    elif name == "CLOUD":
        p.cloud(12, 86, 1.05)
    elif name == "OVERCAST":
        p.cloud(40, 62, 0.75)
        p.cloud_over(8, 96, 1.0)
    elif name in ("SHOWERS", "RAIN", "THUNDER", "SNOW"):
        p.cloud(12, 66, 1.05)
        if name == "RAIN":
            for x in (36, 58, 80):
                p.line(x, 78, x - 9, 102, 7)
        elif name == "SHOWERS":
            for x, y in ((34, 80), (56, 80), (78, 80), (45, 98), (67, 98)):
                p.line(x, y, x - 3, y + 8, 7)
        elif name == "THUNDER":
            p.poly([(60, 68), (40, 92), (54, 92), (46, 110), (72, 84), (58, 84), (66, 68)])
        else:
            for x, y in ((34, 82), (58, 82), (82, 82), (46, 100), (70, 100)):
                p.circle(x, y, 5.5)
    elif name == "FOG":
        for y, x0, x1 in ((28, 20, 84), (46, 10, 100), (64, 22, 92), (82, 12, 78)):
            p.line(x0, y, x1, y, 9)
    elif name == "WIFI":
        p.wifi(56, 94)
    elif name == "WIFI_OFF":
        # The fan struck through; the white line under the stroke keeps
        # the two apart at small sizes.
        p.wifi(56, 94)
        p.line(18, 18, 96, 104, 26, 255)
        p.line(18, 18, 96, 104, 10)
    elif name == "WIFI_WARN":
        # The fan with a warning triangle over its lower right corner.
        p.wifi(48, 94)
        p.poly([(76, 38), (34, 112), (118, 112)], 255)
        p.poly([(76, 50), (46, 106), (106, 106)])
        p.line(76, 70, 76, 86, 8, 255)
        p.circle(76, 97, 4.5, 255)
    return p.bits()


def main():
    out = ["// Generated by gen_icons75.py. Do not edit.",
           "// One %d x %d picture per WxIcon (wx.h), in that order; index 0 is" % (SIZE, SIZE),
           "// WXI_NONE and is empty. Rows are packed 8 pixels to a byte, leftmost",
           "// pixel in the top bit; a set bit is ink.",
           "#pragma once",
           "#include <stdint.h>",
           "",
           "static const int ICON75_SIZE = %d;" % SIZE,
           "static const int ICON75_ROW_BYTES = %d;" % (SIZE // 8),
           ""]
    sheet = Image.new("L", (SIZE * len(NAMES) + 8 * (len(NAMES) + 1), SIZE + 16), 255)
    for i, name in enumerate(NAMES):
        bits, small = draw(name)
        sheet.paste(small, (8 + i * (SIZE + 8), 8))
        out.append("static const uint8_t ICON75_%s[] = {" % name)
        for k in range(0, len(bits), 14):
            out.append("    " + ",".join("0x%02X" % b for b in bits[k:k + 14]) + ",")
        out.append("};")
    out.append("")
    out.append("static const uint8_t* const ICON75[] = {")
    out.append("    nullptr,")
    for name in NAMES:
        out.append("    ICON75_%s," % name)
    out.append("};")
    out.append("")
    dest = Path(__file__).parent / "icons75.h"
    dest.write_text("\n".join(out))
    print("wrote %s (%d icons)" % (dest, len(NAMES)))
    if len(sys.argv) > 1:
        sheet.save(sys.argv[1])


if __name__ == "__main__":
    main()
