#!/usr/bin/env python3
"""Make fw/fisher/src/face29.h: the time's digits, and the letters and
weather pictures for the strip under them, on the 2.9" (296 x 128) face.

The time is set in Hack Bold (https://github.com/source-foundry/Hack,
MIT and Bitstream Vera licences), chosen over seven-segment shapes and
over narrower display faces for its open, unmistakable numerals: a 1
with a foot and a flag, a 0 with a mark inside. It is as large as its
ink fits a 65 x 98 px digit cell, about 92 px tall. (The first cut fitted
the font's advance width, blank side bearings included, and came out at
80 px.) Each digit is cropped to its ink and centred in the cell, so the
digits are not on the font's own spacing. The font file is not kept in
this repository; put Hack-Bold.ttf in fw/marten/fonts/ (git-ignored):
  https://github.com/source-foundry/Hack/raw/master/build/ttf/Hack-Bold.ttf

The strip is in Hack Bold too, so the face has one typeface: one text
size for the day, date and temperature and a smaller one for the unit
letter, both on the font's own spacing, at the largest size whose widest
line fits (strip_sizes). With them, a 24 x 24 picture for each WxIcon in
wx.h, drawn by the 7.5" generator at this size. (The strip was first set
in DejaVu Sans Bold at 28 px, like the 7.5" face.)

The header is written to fw/fisher/src because the Photon build only
sees that folder; this script stays here with the other generators.

Run:  mech/.venv/bin/python fw/marten/gen_face29.py [preview.png]
"""
import sys
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

import gen_font75 as gf
import gen_icons75 as gi

ICON = 24
HACK = Path(__file__).parent / "fonts/Hack-Bold.ttf"
TIME_CELL_W, TIME_CELL_H = 65, 98   # fisher.cpp's DIGIT_W and DIGIT_H
TIME_SIDE = 1                       # clear pixels kept each side of the widest digit
TEXT_CHARS = "0123456789-ADEFHIMNORSTUW " + gf.DEGREE
NAME_SIZE = 16                      # the network's name: small, but any ASCII
UNIT_SCALE = 0.57                   # unit letter's size as a share of the text's
# The strip's layout, repeated from fisher.cpp so that a font change that
# no longer fits is caught here and not on the glass.
LW, EDGE, ICON_GAP = 296, 2, 6
STRIP_ASCENT = 26                   # baseline 126, and stay clear of the digits above


def strip_sizes():
    """Largest text size whose widest strip fits: the widest day and date,
    a picture, and a three-character temperature (102 or -18) with its
    degree sign and unit letter, with a gap each side of the picture.
    A four-character temperature (-100) is not worth shrinking the text
    for: fisher.cpp leaves the picture out when it will not fit."""
    days = ["SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT"]
    best = None
    for size in range(16, 60):
        text = ImageFont.truetype(str(HACK), size)
        unit = ImageFont.truetype(str(HACK), round(size * UNIT_SCALE))

        def adv(font, s):
            return sum(round(font.getlength("\u00b0" if c == gf.DEGREE else c)) for c in s)
        digit = max(adv(text, c) for c in "0123456789")
        left = max(adv(text, d + " -") for d in days) + 4 * digit
        temp = 3 * digit + adv(text, gf.DEGREE) + max(adv(unit, c) for c in "FC")
        spare = LW - 2 * EDGE - left - temp - ICON - 2 * ICON_GAP
        ascent = max(-text.getbbox("\u00b0" if c == gf.DEGREE else c, anchor="ls")[1]
                     for c in TEXT_CHARS if c != " ")
        if spare < 0 or ascent > STRIP_ASCENT:
            break
        best = (size, round(size * UNIT_SCALE), left, temp, spare, ascent)
    size, usize, left, temp, spare, ascent = best
    print(f"strip: Hack Bold {size} px (unit {usize} px), {ascent} px above the baseline; "
          f"widest: date {left} + picture {ICON} + temperature {temp}, {spare} px spare")
    return size, usize


def icon_bits(name):
    # gen_icons75 draws at whatever size its module globals say.
    gi.SIZE = ICON
    gi.K = gi.SS * ICON / gi.UNITS
    return gi.draw(name)


def ink_glyph(font, ch):
    """One digit cropped to its ink, as gen_font75.glyph returns it but
    with xoff/yoff/w/h describing the ink box relative to the pen."""
    ox, oy = 200, 400
    img = Image.new("L", (600, 600), 0)
    ImageDraw.Draw(img).text((ox, oy), ch, font=font, fill=255, anchor="ls")
    img = img.point(lambda v: 255 if v >= 128 else 0)
    x0, y0, x1, y1 = img.getbbox()
    px = img.load()
    rows = []
    for y in range(y0, y1):
        for xb in range(x0, x1, 8):
            byte = 0
            for bit in range(8):
                if xb + bit < x1 and px[xb + bit, y]:
                    byte |= 0x80 >> bit
            rows.append(byte)
    return dict(c=ch, w=x1 - x0, h=y1 - y0, xoff=x0 - ox, yoff=y0 - oy, adv=0, bits=rows)


def time_glyphs():
    """The digits at the largest size whose ink fits the cell. Each comes
    back with xoff centring it in the cell and yoff relative to a common
    baseline; also returns that baseline's distance below the cell's top."""
    best = None
    for size in range(60, 260):
        font = ImageFont.truetype(str(HACK), size)
        glyphs = [ink_glyph(font, ch) for ch in "0123456789"]
        top = min(g["yoff"] for g in glyphs)
        bottom = max(g["yoff"] + g["h"] for g in glyphs)
        if bottom - top > TIME_CELL_H or \
                max(g["w"] for g in glyphs) > TIME_CELL_W - 2 * TIME_SIDE:
            break
        best = (size, glyphs, top, bottom)
    size, glyphs, top, bottom = best
    for g in glyphs:
        g["xoff"] = (TIME_CELL_W - g["w"]) // 2
        g["adv"] = TIME_CELL_W
    base = (TIME_CELL_H - (bottom - top)) // 2 - top
    print(f"time digits: Hack Bold {size} px, {-top} px above the baseline, "
          f"widest {max(g['w'] for g in glyphs)} px, baseline at {base}")
    return glyphs, base


def main():
    if not HACK.exists():
        sys.exit("missing %s: see the top of this script" % HACK)
    out = ["// Generated by gen_face29.py (fw/marten). Do not edit.",
           "// The time's digits and the strip's letters (Hack Bold, copyright Source",
           "// Foundry Authors and Bitstream Inc., MIT and Bitstream Vera licences),",
           "// and the weather pictures for the strip under the time on the 2.9\"",
           "// face. Rows are packed 8 pixels to a byte, leftmost",
           "// pixel in the top bit; a set bit is ink. Glyph xoff/yoff place the",
           "// bitmap's top-left corner relative to the pen on the baseline (yoff is",
           "// negative above it). 0x7F is the degree sign.",
           "#pragma once",
           "#include <stdint.h>",
           "",
           "struct Glyph29 { char c; uint8_t w, h, adv; int8_t xoff; int8_t yoff; uint16_t at; };",
           "struct Font29 { const Glyph29* glyphs; int count; const uint8_t* bits; };",
           ""]
    adv = {}
    tglyphs, tbase = time_glyphs()
    out += ["// Baseline of the time's digits, measured down from the top of the",
            "// digit cell. Each digit's xoff centres its ink in a %d px cell." % TIME_CELL_W,
            "static const int TIME29_BASE = %d;" % tbase]
    text_size, unit_size = strip_sizes()
    for name, size, chars in [("FONT29_TIME", None, "0123456789"),
                              ("FONT29_TEXT", text_size, TEXT_CHARS),
                              ("FONT29_UNIT", unit_size, "FC"),
                              # A network's name or "NTP", when the strip
                              # shows where the time came from (marten).
                              ("FONT29_NAME", NAME_SIZE, gf.ASCII)]:
        if size is None:
            glyphs = tglyphs
        else:
            glyphs = [gf.glyph(ImageFont.truetype(str(HACK), size), ch) for ch in chars]
        bits, table = [], []
        for g in glyphs:
            assert g["w"] < 256 and g["h"] < 256 and g["adv"] < 256
            assert -128 <= g["xoff"] < 128 and -128 <= g["yoff"] < 128
            c = gf.c_char(g["c"])
            table.append(f"    {{ {c}, {g['w']}, {g['h']}, {g['adv']}, {g['xoff']}, {g['yoff']}, {len(bits)} }},")
            bits += g["bits"]
            adv[(name, g["c"])] = g["adv"]
        assert len(bits) < 65536
        out.append(f"static const uint8_t {name}_BITS[] = {{")
        for i in range(0, len(bits), 20):
            out.append("    " + ",".join(f"0x{b:02X}" for b in bits[i:i + 20]) + ",")
        out.append("};")
        out.append(f"static const Glyph29 {name}_GLYPHS[] = {{")
        out += table
        out.append("};")
        out.append(f"static const Font29 {name} = {{ {name}_GLYPHS, {len(glyphs)}, {name}_BITS }};")
        out.append("")
        print(f"{name}: {len(glyphs)} glyphs, {len(bits)} bytes")

    out += ["static const int ICON29_SIZE = %d;" % ICON,
            "static const int ICON29_ROW_BYTES = %d;" % (ICON // 8), ""]
    sheet = Image.new("L", ((ICON + 4) * len(gi.NAMES) + 4, ICON + 8), 255)
    for i, name in enumerate(gi.NAMES):
        bits, small = icon_bits(name)
        sheet.paste(small, (4 + i * (ICON + 4), 4))
        out.append("static const uint8_t ICON29_%s[] = {" % name)
        for k in range(0, len(bits), 15):
            out.append("    " + ",".join("0x%02X" % b for b in bits[k:k + 15]) + ",")
        out.append("};")
    out += ["", "// Indexed by WxIcon; 0 is WXI_NONE and is empty.",
            "static const uint8_t* const ICON29[] = {", "    nullptr,"]
    out += ["    ICON29_%s," % name for name in gi.NAMES]
    out += ["};", ""]

    # The same check as strip_sizes, on the glyph tables actually written.
    def width(font, s):
        return sum(adv[(font, c)] for c in s)
    days = ["SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT"]
    digit = max(adv[("FONT29_TEXT", c)] for c in "0123456789")
    left = max(width("FONT29_TEXT", d + " -") for d in days) + 4 * digit
    temp = 3 * digit + adv[("FONT29_TEXT", gf.DEGREE)] \
        + max(adv[("FONT29_UNIT", c)] for c in "FC")
    spare = LW - 2 * EDGE - left - temp - ICON - 2 * ICON_GAP
    print(f"widest strip: date {left} + picture {ICON} + temperature {temp}, {spare} px spare")
    assert spare >= 0, "the strip no longer fits"

    dest = Path(__file__).parent.parent / "fisher/src/face29.h"
    dest.write_text("\n".join(out))
    print(f"wrote {dest}")
    if len(sys.argv) > 1:
        sheet.save(sys.argv[1])


if __name__ == "__main__":
    main()
