#!/usr/bin/env python3
"""Make fw/marten/font75.h: one-bit glyphs for the 7.5" clock face.

Everything is Hack Bold (https://github.com/source-foundry/Hack, MIT and
Bitstream Vera licences), the face the 2.9" clocks use: see gen_face29.py
for why, and for where to put Hack-Bold.ttf (fw/marten/fonts/, which is
git-ignored). Until 2027-01 the 7.5" face drew the time in seven-segment
shapes and the band under it in DejaVu Sans Bold.

The time's digits are as large as fit four cells, a colon and AM / PM
across the glass, and are then stretched TIME_STRETCH taller: a drawn 1
needs a full cell where the segment face got by with one stroke, so at
their natural shape the digits came out 73% of the segments' height, and
a 15% stretch wins back half of that without looking stretched. Each
digit is cropped to its ink and centred in its cell. The layout numbers
the firmware needs are worked out here and written into the header, so
the two cannot drift apart.

The band under the time has a size for the day and date, a large one for
the temperature, and small ones for the unit letter and the "Feels like"
label; AM / PM has its own. Only the characters the face uses are
included. The degree sign is stored as character 0x7F so strings stay
plain ASCII.

Run:  mech/.venv/bin/python fw/marten/gen_font75.py
      (needs pillow and matplotlib in that environment)
"""
from pathlib import Path

import matplotlib
from PIL import Image, ImageDraw, ImageFont

# gen_face29.py borrows TTF for nothing now but still imports this module
# for glyph() and DEGREE; it has its own HACK path.
TTF = Path(matplotlib.get_data_path()) / "fonts/ttf/DejaVuSans-Bold.ttf"
HACK = Path(__file__).parent / "fonts/Hack-Bold.ttf"
DEGREE = "\x7f"
ASCII = "".join(chr(c) for c in range(32, 127))
AMPM_SIZE = 70


def c_char(ch):
    """The character as a C literal."""
    if ch == DEGREE:
        return "'\\x7f'"
    return "'\\%s'" % ch if ch in "'\\" else "'%s'" % ch
# The time's layout on the 800 x 480 glass (see the top of this file).
T_LEFT, T_RIGHT, T_TOP, T_AREA_H = 32, 768, 16, 270
T_GAP, T_COLON_W, T_AMPM_GAP = 12, 64, 14
TIME_STRETCH = 1.15
FONTS = [
    # name, pixel size, characters
    ("FONT_SMALL", 77, "0123456789-ADEFHIMNORSTUW"),      # cap height about 56 px
    ("FONT_LARGE", 120, "0123456789-" + DEGREE),          # cap height about 87 px
    ("FONT_UNIT", 50, "FC"),                              # the unit, under the degree sign
    # "Feels like", and a network's name or "NTP" when the band shows
    # where the time came from: any printable ASCII.
    ("FONT_LABEL", 34, ASCII),
    ("FONT_AMPM", AMPM_SIZE, "AMP"),                      # beside the time, 12-hour face
]


def glyph(font, ch):
    real = "\u00b0" if ch == DEGREE else ch
    x0, y0, x1, y1 = font.getbbox(real, anchor="ls")      # relative to the baseline
    w, h = x1 - x0, y1 - y0
    if w == 0 or h == 0:                                  # a space: advance only
        return dict(c=ch, w=0, h=0, xoff=0, yoff=0, adv=round(font.getlength(real)), bits=[])
    img = Image.new("L", (w, h), 0)
    ImageDraw.Draw(img).text((-x0, -y0), real, font=font, fill=255, anchor="ls")
    rows = []
    px = img.load()
    for y in range(h):
        for xb in range(0, w, 8):
            byte = 0
            for bit in range(8):
                if xb + bit < w and px[xb + bit, y] >= 128:
                    byte |= 0x80 >> bit
            rows.append(byte)
    return dict(c=ch, w=w, h=h, xoff=x0, yoff=y0, adv=round(font.getlength(real)), bits=rows)


def ink_box(font, ch):
    """Ink box of one character relative to the pen on the baseline."""
    img = Image.new("L", (1000, 1000), 0)
    ImageDraw.Draw(img).text((300, 700), ch, font=font, fill=255, anchor="ls")
    x0, y0, x1, y1 = img.point(lambda v: 255 if v >= 128 else 0).getbbox()
    return x0 - 300, y0 - 700, x1 - 300, y1 - 700


def time_font():
    """The time's digits and the numbers that place them. Returns the
    glyph list (as glyph() makes them) and a dict of layout constants."""
    ampm = ImageFont.truetype(str(HACK), AMPM_SIZE)
    ampm_w = round(ampm.getlength("AM"))
    best = None
    for size in range(100, 420):
        font = ImageFont.truetype(str(HACK), size)
        boxes = [ink_box(font, d) for d in "0123456789"]
        cell = max(b[2] - b[0] for b in boxes) + 2
        top, bot = min(b[1] for b in boxes), max(b[3] for b in boxes)
        if 4 * cell + 2 * T_GAP + T_COLON_W + T_AMPM_GAP + ampm_w > T_RIGHT - T_LEFT \
                or (bot - top) * TIME_STRETCH > T_AREA_H:
            break
        best = (size, cell, top, bot)
    size, cell, top, bot = best
    font = ImageFont.truetype(str(HACK), size)
    tall = round((bot - top) * TIME_STRETCH)
    glyphs = []
    for ch in "0123456789":
        x0, _, x1, _ = ink_box(font, ch)
        img = Image.new("L", (x1 - x0, bot - top), 0)
        ImageDraw.Draw(img).text((-x0, -top), ch, font=font, fill=255, anchor="ls")
        img = img.resize((img.width, tall), Image.LANCZOS)
        px = img.load()
        rows = []
        for y in range(tall):
            for xb in range(0, img.width, 8):
                byte = 0
                for bit in range(8):
                    if xb + bit < img.width and px[xb + bit, y] >= 128:
                        byte |= 0x80 >> bit
                rows.append(byte)
        # The pen sits at the cell's left edge on the top of the ink, so
        # xoff centres the digit and yoff is zero for every digit.
        glyphs.append(dict(c=ch, w=img.width, h=tall, xoff=(cell - img.width) // 2, yoff=0,
                           adv=cell, bits=rows))
    y0 = T_TOP + (T_AREA_H - tall) // 2
    xs = [T_LEFT, T_LEFT + cell + T_GAP, T_LEFT + 2 * cell + T_GAP + T_COLON_W,
          T_LEFT + 3 * cell + 2 * T_GAP + T_COLON_W]
    cap = -ink_box(ampm, "M")[1]
    layout = {
        "TIME75_X": xs,
        "TIME75_Y": y0,                                   # top of the digits' ink
        "TIME75_COLON_X": T_LEFT + 2 * cell + T_GAP + T_COLON_W // 2,
        "TIME75_COLON_Y": y0 + tall // 2,
        "TIME75_COLON_DY": int(tall * 0.21),
        "TIME75_COLON_HALF": max(10, size // 22),
        "TIME75_AMPM_X": xs[3] + cell + T_AMPM_GAP,
        "TIME75_AM_BASE": y0 + cap,                       # AM level with the digits' tops
        "TIME75_PM_BASE": y0 + round(-top * TIME_STRETCH),  # PM on their baseline
        # In 24-hour time there is no AM / PM; the time moves right by
        # this much to sit centred.
        "TIME75_SHIFT_24": (ampm_w + T_AMPM_GAP) // 2,
    }
    print(f"FONT_TIME: Hack Bold {size} px stretched x{TIME_STRETCH}: {tall} px tall, cell {cell} px")
    return glyphs, layout


def emit(out, name, glyphs):
    bits, table = [], []
    for g in glyphs:
        assert g["w"] < 256 and g["h"] < 256 and g["adv"] < 256 and -128 <= g["xoff"] < 128
        c = c_char(g["c"])
        table.append(f"    {{ {c}, {g['w']}, {g['h']}, {g['adv']}, {g['xoff']}, {g['yoff']}, {len(bits)} }},")
        bits += g["bits"]
    out.append(f"static const uint8_t {name}_BITS[] = {{")
    for i in range(0, len(bits), 20):
        out.append("    " + ",".join(f"0x{b:02X}" for b in bits[i:i + 20]) + ",")
    out.append("};")
    out.append(f"static const Glyph75 {name}_GLYPHS[] = {{")
    out += table
    out.append("};")
    out.append(f"static const Font75 {name} = {{ {name}_GLYPHS, {len(glyphs)}, {name}_BITS }};")
    out.append("")
    return len(bits)


def main():
    if not HACK.exists():
        raise SystemExit("missing %s: see gen_face29.py" % HACK)
    out = ["// Generated by gen_font75.py from Hack Bold (copyright Source Foundry",
           "// Authors and Bitstream Inc., MIT and Bitstream Vera licences). Do not edit.",
           "// Glyph rows are packed 8 pixels to a byte, leftmost pixel in the top bit;",
           "// xoff/yoff place the bitmap's top-left corner relative to the pen on the",
           "// baseline (yoff is negative above it). 0x7F is the degree sign.",
           "#pragma once",
           "#include <stdint.h>",
           "",
           "struct Glyph75 { char c; uint8_t w, h, adv; int8_t xoff; int16_t yoff; uint32_t at; };",
           "struct Font75 { const Glyph75* glyphs; int count; const uint8_t* bits; };",
           ""]
    tglyphs, layout = time_font()
    out.append("// Where the time goes; worked out by gen_font75.py with the digits.")
    for key, val in layout.items():
        if isinstance(val, list):
            out.append("static const int %s[%d] = { %s };" % (key, len(val), ", ".join(map(str, val))))
        else:
            out.append("static const int %s = %d;" % (key, val))
    out.append("")
    emit(out, "FONT_TIME", tglyphs)
    for name, size, chars in FONTS:
        font = ImageFont.truetype(str(HACK), size)
        glyphs = [glyph(font, ch) for ch in chars]
        n = emit(out, name, glyphs)
        print(f"{name}: {len(glyphs)} glyphs, {n} bytes")
    dest = Path(__file__).parent / "font75.h"
    dest.write_text("\n".join(out))
    print(f"wrote {dest}")


if __name__ == "__main__":
    main()
