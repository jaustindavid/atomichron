#!/usr/bin/env python3
"""atomichron carrier board for a Photon 2: generator.

Run with KiCad's own Python, which provides the pcbnew module:

    /Applications/KiCad/KiCad.app/Contents/Frameworks/Python.framework/Versions/3.9/bin/python3 \
        pcb/carrier/gen_board.py [out_dir]

Writes carrier.kicad_pcb. Nothing here is drawn by hand: parts are placed
from the table in PARTS, connected per NETS, and the traces are found by
the small grid router at the bottom. Change a position or a pin
assignment, run it again, and run KiCad's design-rule check on the result
(see the Makefile-less recipe in README.md in this folder).

What is on the board
  A1        Photon 2 on two rows of female header (Adafruit Feather layout)
  U1..U3    ULN2003A in 16-pin DIP sockets, one per 28BYJ-48 stepper
  J_M1..3   5-pin JST-XH: the motor's own plug goes straight in
  J_H1..3   3-pin JST-XH for Hall sensors: 3V3, GND, signal (the DRV5055's
            own leg order, so a straight three-wire lead works)
  SW1..3    right-angle tactile switches on one edge, on a resistor ladder
            read by one analog pin (R1 pull-up, R2..R4 one per switch)
  J_I2C     4-pin JST-XH: 3V3, GND, SDA (D0), SCL (D1). D0/D1 are also
            analog inputs on the Photon 2, so this doubles as two spares.
  J_PWR     2-pin JST-XH: 5 V in for the motors (and the Photon via JP1)
  JP1       jumper joining the board's 5 V rail to the Photon's VUSB.
            Fitted + nothing on J_PWR: the Photon's USB powers the motors.
            Fitted + 5 V on J_PWR: that supply powers the Photon too
            (do not also plug in USB). Removed: the two are separate.
  C1        bulk capacitor on the 5 V rail
  H1..H4    3.2 mm mounting holes in the corners

Pins that must NOT drive a ULN2003 input, and so are left unused: TX and
D7. Both are read by the Photon 2 at power-up (TX low = flash download
mode, D7 low = MCU test mode; Particle's Photon 2 datasheet, "boot mode
pins"), and a ULN2003 input pulls its pin toward ground.
"""
import heapq
import math
import os
import sys

import pcbnew

MM = pcbnew.FromMM
FPLIB = "/Applications/KiCad/KiCad.app/Contents/SharedSupport/footprints"

G = 1.27                    # routing grid, mm. Every 2.54 mm part sits on it.
W, H = 66 * G, 45 * G       # 83.82 x 57.15 mm
HOLE_IN = 3 * G             # mounting hole centres, in from both edges (3.81 mm)
CORNER_R = HOLE_IN          # corner fillet, concentric with its mounting hole
CLEAR = 0.2                 # copper-to-copper clearance the router keeps, mm
VIA_D, VIA_DRILL = 0.8, 0.4

# Photon 2 pin names on the Feather footprint's pad numbers. Pad 1 is at
# the USB end of the 16-pin row; pad 28 (LI+) is at the USB end of the
# 12-pin row. Order from Particle's datasheet pin table; physical layout
# is the Feather's. CHECK against a real Photon 2 before ordering boards.
PHOTON = {
    1: "RST", 2: "3V3", 3: "MODE", 4: "GND", 5: "A0", 6: "A1", 7: "A2", 8: "A5",
    9: "S4", 10: "S3", 11: "SCK", 12: "MOSI", 13: "MISO", 14: "RX", 15: "TX", 16: "NC",
    17: "D0", 18: "D1", 19: "D2", 20: "D3", 21: "D4", 22: "D5", 23: "D6", 24: "D7",
    25: "D10", 26: "VUSB", 27: "EN", 28: "LI+",
}
UNUSED = {"RST", "MODE", "TX", "NC", "D7", "EN", "LI+"}

MOTORS = {                  # ULN2003 inputs IN1..IN4, in firmware order
    1: ["D2", "D3", "D4", "D5"],
    2: ["D6", "D10", "S4", "S3"],
    3: ["SCK", "MOSI", "MISO", "RX"],
}
HALLS = {1: "A0", 2: "A1", 3: "A2"}
BUTTON_PIN = "A5"
# Top to bottom along the edge. Values are the ladder resistor for each.
BUTTONS = [("BACK", "4k7"), ("FWD", "15k"), ("SET", "47k")]

# ref: (library, footprint, value, pin-1 position, and one more pad's
# position to fix the rotation)
XH = "Connector_JST"
def xh(n): return "JST_XH_B%dB-XH-A_1x%02d_P2.50mm_Vertical" % (n, n)
SWITCH_FP = "SW_Tactile_SPST_Angled_PTS645Vx83-2LFS"   # PLACEHOLDER: confirm against the real part

# Layout, left to right: motor 3's plug and driver with the Hall headers
# above them and power below; the Photon 2; drivers 2 and 1 stacked, each
# with its motor plug right beside its outputs; then the ladder resistors
# standing parallel to the buttons on the right edge, R1 at the foot of
# the same column. The bulk capacitor and the VUSB jumper are beside the
# 5 V input.
PX, PY = 21 * G, 6 * G      # Photon pad 1
PARTS = {
    "A1":   ("@spare", "Photon2_Feather", "Photon 2", (PX, PY), (16, (PX, PY + 30 * G))),
    "U3":   ("Package_DIP", "DIP-16_W7.62mm_Socket", "ULN2003A", (17 * G, 34 * G), (8, (17 * G, 20 * G))),
    "J_M3": (XH, xh(5), "MOTOR 3", (5 * G, 34 * G), (5, (5 * G, 34 * G - 10))),
    "U2":   ("Package_DIP", "DIP-16_W7.62mm_Socket", "ULN2003A", (41 * G, 4 * G), (8, (41 * G, 18 * G))),
    "J_M2": (XH, xh(5), "MOTOR 2", (52 * G, 5 * G), (5, (52 * G, 5 * G + 10))),
    "U1":   ("Package_DIP", "DIP-16_W7.62mm_Socket", "ULN2003A", (41 * G, 23 * G), (8, (41 * G, 37 * G))),
    "J_M1": (XH, xh(5), "MOTOR 1", (52 * G, 24 * G), (5, (52 * G, 24 * G + 10))),
    "J_H1": (XH, xh(3), "HALL 1", (9 * G, 3 * G), (3, (9 * G + 5, 3 * G))),
    "J_H2": (XH, xh(3), "HALL 2", (9 * G, 9 * G), (3, (9 * G + 5, 9 * G))),
    "J_H3": (XH, xh(3), "HALL 3", (9 * G, 15 * G), (3, (9 * G + 5, 15 * G))),
    "J_I2C": (XH, xh(4), "I2C", (41 * G, 41 * G), (4, (41 * G + 7.5, 41 * G))),
    "J_PWR": (XH, xh(2), "5V IN", (15 * G, 41 * G), (2, (15 * G + 2.5, 41 * G))),
    "JP1":  ("Connector_PinHeader_2.54mm", "PinHeader_1x02_P2.54mm_Vertical", "5V-VUSB", (22 * G, 43 * G), (2, (24 * G, 43 * G))),
    "C1":   ("Capacitor_THT", "CP_Radial_D6.3mm_P2.50mm", "220u", (8 * G, 41 * G), (2, (8 * G + 2.5, 41 * G))),
    # A spare pad for every Photon pin, one hole inboard of its header
    # pin. Hidden under the Photon, reachable from the back of the board
    # or with the Photon lifted out: somewhere to tack a wire if a pin
    # needs re-routing, and the only access to the pins this board does
    # not otherwise use (RST, MODE, TX, D7, EN, LI+). Not meant to be
    # fitted with headers.
    "J_L":  ("@spare", "Spare_1x16", "", (PX + 2 * G, PY), (16, (PX + 2 * G, PY + 30 * G))),
    "J_R":  ("@spare", "Spare_1x12", "", (PX + 14 * G, PY + 8 * G), (12, (PX + 14 * G, PY + 30 * G))),
    "H1":   ("MountingHole", "MountingHole_3.2mm_M3", "", (HOLE_IN, HOLE_IN), None),
    "H2":   ("MountingHole", "MountingHole_3.2mm_M3", "", (W - HOLE_IN, HOLE_IN), None),
    "H3":   ("MountingHole", "MountingHole_3.2mm_M3", "", (HOLE_IN, H - HOLE_IN), None),
    "H4":   ("MountingHole", "MountingHole_3.2mm_M3", "", (W - HOLE_IN, H - HOLE_IN), None),
}
SW_X = W - 3 * G                    # the switches' pin row; plungers point off the right edge
SW_Y0, SW_PITCH = 8 * G, 12 * G     # first switch, and the even spacing between them (15.24 mm)
R_X = 57 * G
for k, (name, val) in enumerate(BUTTONS):
    y = SW_Y0 + k * SW_PITCH
    PARTS["SW%d" % (k + 1)] = ("Button_Switch_THT", SWITCH_FP, name, (SW_X, y), (2, (SW_X, y + 4.5)))
# The four ladder resistors, end to end down one column: R2..R4 in button
# order, then the pull-up R1.
R_Y0, R_PITCH = 3 * G, 10 * G
for k, val in enumerate([v for _, v in BUTTONS] + ["10k"]):
    ref = "R%d" % (k + 2) if k < len(BUTTONS) else "R1"
    y = R_Y0 + k * R_PITCH
    PARTS[ref] = ("Resistor_THT", "R_Axial_DIN0207_L6.3mm_D2.5mm_P10.16mm_Horizontal", val, (R_X, y), (2, (R_X, y + 8 * G)))

# net -> [(ref, pad)], and the trace width for each power net
WIDTH = {"GND": 0.6, "+5V": 0.8, "VUSB": 0.8, "3V3": 0.5}
SIGNAL_W = 0.4
NETS = {}
def net(name, *pins): NETS.setdefault(name, []).extend(pins)

for pad, name in PHOTON.items():
    net(name, ("A1", pad), ("J_L", pad) if pad <= 16 else ("J_R", 29 - pad))
for m, pins in MOTORS.items():
    u, j = "U%d" % m, "J_M%d" % m
    for k, p in enumerate(pins):
        net(p, (u, 1 + k))                              # IN1..IN4
        net("M%d_%d" % (m, k + 1), (u, 16 - k), (j, 1 + k))  # OUT1..OUT4 -> motor plug pins 1..4
    net("GND", (u, 8))
    net("+5V", (u, 9), (j, 5))                          # COM (clamp diodes) and the motor's red lead
for h, p in HALLS.items():
    j = "J_H%d" % h
    net("3V3", (j, 1)); net("GND", (j, 2)); net(p, (j, 3))
net("3V3", ("J_I2C", 1), ("R1", 1)); net("GND", ("J_I2C", 2))
net("D0", ("J_I2C", 3)); net("D1", ("J_I2C", 4))
net(BUTTON_PIN, ("R1", 2))
for k in range(len(BUTTONS)):
    sw, r = "SW%d" % (k + 1), "R%d" % (k + 2)
    net(BUTTON_PIN, (r, 1)); net("BTN%d" % (k + 1), (r, 2), (sw, 2)); net("GND", (sw, 1))
net("+5V", ("J_PWR", 1), ("JP1", 1), ("C1", 1)); net("GND", ("J_PWR", 2), ("C1", 2))
net("VUSB", ("JP1", 2))

# Silkscreen. The footprints' own reference and value texts are hidden
# (they land on top of each other on a board this tight) and everything
# is labelled from here instead: text, x, y, size, angle.
LABELS = [
    ("atomichron carrier r1", 27.6 * G, 23 * G, 1.0, 90),
    ("USB", 29 * G, 2.2 * G, 1.0, 0),
    ("PHOTON 2", 30.2 * G, 23 * G, 1.2, 90),
    ("C1 220u", 9 * G, 37.5 * G, 0.8, 0),
    ("M1", 52 * G, 35.6 * G, 1.0, 0), ("M2", 52 * G, 1.5 * G, 1.0, 0), ("M3", 5 * G, 22 * G, 1.0, 0),
    ("U1 ULN2003", 44 * G, 30 * G, 0.9, 90), ("U2 ULN2003", 44 * G, 11 * G, 0.9, 90), ("U3 ULN2003", 14 * G, 27 * G, 0.9, 90),
    ("H1", 18.4 * G, 3 * G, 0.9, 90), ("H2", 18.4 * G, 9 * G, 0.9, 90), ("H3", 18.4 * G, 15 * G, 0.9, 90),
    ("1:3V3 2:GND 3:SIG", 3.4 * G, 12 * G, 0.8, 90),
    ("5V IN  + -", 15.6 * G, 37.5 * G, 0.8, 0),
    ("JP1 5V=USB", 30 * G, 43 * G, 0.8, 0),
    ("I2C", 52 * G, 40 * G, 1.0, 0), ("3V G SDA SCL", 52.4 * G, 42.2 * G, 0.8, 0),
]
# Pin names beside the spare pads, on both faces of the board.
PIN_LABELS = []
for pad, name in PHOTON.items():
    y = PY + (pad - 1) * 2 * G if pad <= 16 else PY + (16 - (pad - 16)) * 2 * G + 0 * G
    if pad > 16: y = PY + 30 * G - (pad - 17) * 2 * G
    x = PX + 2 * G + 1.3 if pad <= 16 else PX + 14 * G - 1.3
    PIN_LABELS.append((name, x, y, "left" if pad <= 16 else "right"))
for k, (name, val) in enumerate(BUTTONS):
    y = SW_Y0 + k * SW_PITCH
    LABELS.append((name, 58.8 * G, y + 1.8 * G, 0.8, 90))
for ref, part in list(PARTS.items()):
    if ref[0] == "R": LABELS.append(("%s %s" % (ref, part[2]), R_X, part[3][1] + 4 * G, 0.8, 90))


# ------------------------------------------------------------------ build --

def P(x, y): return pcbnew.VECTOR2I(MM(x), MM(y))
def xy(v): return (pcbnew.ToMM(v.x), pcbnew.ToMM(v.y))

out_dir = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(os.path.abspath(__file__)), "out")
os.makedirs(out_dir, exist_ok=True)

# The spare-pad rows are a footprint of our own, written here: a line of
# bare plated holes on 2.54 mm centres, with no outline and no courtyard
# (a stock pin-header footprint has both, and its courtyard would
# collide with the Photon's, inside which these sit on purpose).
SPARE_LIB = os.path.join(out_dir, "spare.pretty")
os.makedirs(SPARE_LIB, exist_ok=True)
for n in (12, 16):
    pads = "\n".join('  (pad "%d" thru_hole circle (at 0 %.2f) (size 1.6 1.6) (drill 0.9) (layers "*.Cu" "*.Mask"))'
                     % (k + 1, k * 2.54) for k in range(n))
    with open(os.path.join(SPARE_LIB, "Spare_1x%d.kicad_mod" % n), "w") as f:
        f.write('(footprint "Spare_1x%d" (version 20240108) (generator "atomichron") (layer "F.Cu")\n'
                '  (attr through_hole exclude_from_pos_files exclude_from_bom)\n%s\n)\n' % (n, pads))

# And the Photon's footprint is KiCad's Adafruit_Feather with its courtyard
# taken off, so the spare pads inside it are not reported as a collision.
def strip_courtyard(text):
    out, depth, start, i = [], 0, None, 0
    body_from = text.index("\n") + 1
    keep = [text[:body_from]]
    for i in range(body_from, len(text)):
        c = text[i]
        if c == "(":
            if depth == 0: start = i
            depth += 1
        elif c == ")":
            depth -= 1
            if depth == 0:
                item = text[start:i + 1]
                if "CrtYd" not in item: keep.append("\t" + item + "\n")
            if depth < 0: break
    return "".join(keep) + ")\n"
src = open(os.path.join(FPLIB, "Module.pretty", "Adafruit_Feather.kicad_mod")).read()
with open(os.path.join(SPARE_LIB, "Photon2_Feather.kicad_mod"), "w") as f:
    f.write(strip_courtyard(src).replace('"Adafruit_Feather"', '"Photon2_Feather"', 1))

board = pcbnew.BOARD()
fps = {}
for ref, (lib, name, value, pos, fix) in PARTS.items():
    fp = pcbnew.FootprintLoad(SPARE_LIB if lib == "@spare" else os.path.join(FPLIB, lib + ".pretty"), name)
    fp.SetReference(ref)
    fp.SetValue(value)
    board.Add(fp)
    fp.SetPosition(P(*pos))
    if fix:
        padno, want = fix
        ok = False
        for ang in (0, 90, 180, 270):
            fp.SetOrientationDegrees(ang)
            got = xy(fp.FindPadByNumber(str(padno)).GetPosition())
            if math.hypot(got[0] - want[0], got[1] - want[1]) < 0.05:
                ok = True
                break
        if not ok: sys.exit("no rotation of %s puts pad %s at %s" % (ref, padno, want))
    fp.Reference().SetVisible(False)
    fp.Value().SetVisible(False)
    fps[ref] = fp

netinfo = {}
for name in NETS:
    ni = pcbnew.NETINFO_ITEM(board, name)
    board.Add(ni)
    netinfo[name] = ni
padnet = {}
for name, pins in NETS.items():
    for ref, padno in pins:
        pad = fps[ref].FindPadByNumber(str(padno))
        if (ref, padno) in padnet: sys.exit("%s pad %s is in two nets" % (ref, padno))
        pad.SetNet(netinfo[name])
        padnet[(ref, padno)] = name

# Outline: a rectangle with each corner rounded about its mounting hole.
def edge_line(a, b):
    e = pcbnew.PCB_SHAPE(board)
    e.SetShape(pcbnew.SHAPE_T_SEGMENT); e.SetStart(P(*a)); e.SetEnd(P(*b))
    e.SetLayer(pcbnew.Edge_Cuts); e.SetWidth(MM(0.1)); board.Add(e)
def edge_arc(cx, cy, a0):
    e = pcbnew.PCB_SHAPE(board)
    e.SetShape(pcbnew.SHAPE_T_ARC)
    pt = lambda deg: P(cx + CORNER_R * math.cos(math.radians(deg)), cy + CORNER_R * math.sin(math.radians(deg)))
    e.SetArcGeometry(pt(a0), pt(a0 + 45), pt(a0 + 90))
    e.SetLayer(pcbnew.Edge_Cuts); e.SetWidth(MM(0.1)); board.Add(e)
R = CORNER_R
edge_line((R, 0), (W - R, 0)); edge_line((W, R), (W, H - R))
edge_line((W - R, H), (R, H)); edge_line((0, H - R), (0, R))
edge_arc(R, R, 180); edge_arc(W - R, R, 270); edge_arc(W - R, H - R, 0); edge_arc(R, H - R, 90)

for text, x, y, size, angle in LABELS:
    t = pcbnew.PCB_TEXT(board)
    t.SetText(text); t.SetPosition(P(x, y)); t.SetLayer(pcbnew.F_SilkS)
    t.SetTextSize(pcbnew.VECTOR2I(MM(size), MM(size))); t.SetTextThickness(MM(size * 0.15))
    if angle: t.SetTextAngle(pcbnew.EDA_ANGLE(angle, pcbnew.DEGREES_T))
    board.Add(t)
for text, x, y, side in PIN_LABELS:
    for layer in (pcbnew.F_SilkS, pcbnew.B_SilkS):
        t = pcbnew.PCB_TEXT(board)
        t.SetText(text); t.SetPosition(P(x, y)); t.SetLayer(layer)
        t.SetTextSize(pcbnew.VECTOR2I(MM(0.8), MM(0.8))); t.SetTextThickness(MM(0.12))
        back = layer == pcbnew.B_SilkS
        if back: t.SetMirrored(True)
        # Text grows away from its pad: on the back face left and right swap.
        grow_right = (side == "left")
        t.SetHorizJustify(pcbnew.GR_TEXT_H_ALIGN_LEFT if grow_right != back else pcbnew.GR_TEXT_H_ALIGN_RIGHT)
        board.Add(t)


# ----------------------------------------------------------------- router --
#
# A plain grid router. Nodes sit on the 1.27 mm grid on two layers; a
# trace runs node to node, straight up/down/left/right, and may change
# layer through a via. A node (or the stretch between two nodes) is
# closed to a net when it comes too close to another net's pad or hole,
# or is already used by another net. Each net is grown from one pad by
# shortest path to the rest. Through-hole pads reach both layers, so a
# net's own pads are free layer changes.

NX, NY = int(round(W / G)) + 1, int(round(H / G)) + 1

# Every pad as a rectangle (x0, y0, x1, y1, net-or-None).
rects = []
for fp in board.GetFootprints():
    for pad in fp.Pads():
        bb = pad.GetBoundingBox()
        x0, y0, x1, y1 = (pcbnew.ToMM(v) for v in (bb.GetLeft(), bb.GetTop(), bb.GetRight(), bb.GetBottom()))
        n = pad.GetNetname() or None
        grow = 0.3 if (pad.GetNumber() == "" ) else 0.0    # extra room round bare holes
        rects.append((x0 - grow, y0 - grow, x1 + grow, y1 + grow, n))

def rect_dist(r, x, y):
    dx = max(r[0] - x, 0, x - r[2]); dy = max(r[1] - y, 0, y - r[3])
    return math.hypot(dx, dy)

# For each node, the pads near enough to matter.
near = {}
for r in rects:
    for i in range(max(0, int((r[0] - 2) / G)), min(NX, int((r[2] + 2) / G) + 2)):
        for j in range(max(0, int((r[1] - 2) / G)), min(NY, int((r[3] + 2) / G) + 2)):
            d = rect_dist(r, i * G, j * G)
            if d < 1.6: near.setdefault((i, j), []).append((d, r))

def point_ok(x, y, netname, half):
    i, j = int(round(x / G)), int(round(y / G))
    for di in (-1, 0, 1):
        for dj in (-1, 0, 1):
            for _, r in near.get((i + di, j + dj), ()):
                if r[4] != netname and rect_dist(r, x, y) < half + CLEAR: return False
    return True

def node_ok(i, j, netname, half):
    if i < 1 or j < 1 or i > NX - 2 or j > NY - 2: return False     # keep off the board edge
    x, y = i * G, j * G
    cx, cy = min(max(x, CORNER_R), W - CORNER_R), min(max(y, CORNER_R), H - CORNER_R)
    if math.hypot(x - cx, y - cy) > CORNER_R - 1.0: return False     # and off the rounded corners
    return point_ok(i * G, j * G, netname, half)

def seg_ok(a, b, netname, half):
    return all(point_ok(a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t, netname, half)
               for t in (0.25, 0.5, 0.75))

used = {}       # (i, j, layer) -> net
tracks = []     # (net, layer, (x, y), (x, y), width)
vias = []       # (net, (x, y))

def pad_nodes(ref, padno, netname, half):
    """Grid nodes from which this pad can be entered, with the pad centre."""
    c = xy(fps[ref].FindPadByNumber(str(padno)).GetPosition())
    i0, j0 = int(round(c[0] / G)), int(round(c[1] / G))
    out = []
    for i in range(i0 - 1, i0 + 2):
        for j in range(j0 - 1, j0 + 2):
            d = math.hypot(i * G - c[0], j * G - c[1])
            if d < 1.0 and node_ok(i, j, netname, half) and seg_ok(c, (i * G, j * G), netname, half):
                out.append((d, i, j))
    out.sort()
    return c, [(i, j) for _, i, j in out[:1]] if out and out[0][0] < 0.01 else [(i, j) for _, i, j in out]

def free(i, j, l, netname): return used.get((i, j, l), netname) == netname

def route_net(netname, pins, width):
    half = width / 2
    entry = {}                      # (i, j) -> pad centre, for the stub
    groups = []
    for ref, padno in pins:
        c, nodes = pad_nodes(ref, padno, netname, max(half, VIA_D / 2 if False else half))
        if not nodes: return "no way out of %s pad %s" % (ref, padno)
        for n in nodes: entry[n] = c
        groups.append((ref, padno, c, nodes))
    # Tree so far: the first pad's nodes, on both layers.
    tree = set()
    def claim_pad(c, nodes, chosen):
        if math.hypot(chosen[0] * G - c[0], chosen[1] * G - c[1]) > 0.01:
            tracks.append((netname, 0, c, (chosen[0] * G, chosen[1] * G), width))
        for l in (0, 1):
            tree.add((chosen[0], chosen[1], l)); used[(chosen[0], chosen[1], l)] = netname
    first = groups[0]
    claim_pad(first[2], first[3], first[3][0])
    todo = groups[1:]
    while todo:
        # nearest remaining pad first
        todo.sort(key=lambda g: min(abs(g[3][0][0] - t[0]) + abs(g[3][0][1] - t[1]) for t in tree))
        ref, padno, c, nodes = todo.pop(0)
        goals = {}
        for n in nodes:
            for l in (0, 1):
                if free(n[0], n[1], l, netname): goals[(n[0], n[1], l)] = n
        if not goals: return "pad %s.%s is boxed in" % (ref, padno)
        gx = sum(n[0] for n in nodes) / len(nodes); gy = sum(n[1] for n in nodes) / len(nodes)
        dist, prev, heap = {}, {}, []
        for t in tree:
            dist[t] = 0
            heapq.heappush(heap, (abs(t[0] - gx) + abs(t[1] - gy), 0, t))
        found = None
        while heap:
            _, d, s = heapq.heappop(heap)
            if d > dist.get(s, 1e9): continue
            if s in goals: found = s; break
            i, j, l = s
            moves = []
            for di, dj in ((1, 0), (-1, 0), (0, 1), (0, -1)):
                # each layer has a preferred direction, which keeps the
                # two from blocking each other
                cost = 1.0 if (l == 0) == (dj == 0) else 1.6
                moves.append((i + di, j + dj, l, cost))
            moves.append((i, j, 1 - l, 0.0 if (i, j) in entry and s in tree else 6.0))
            for ni, nj, nl, cost in moves:
                t = (ni, nj, nl)
                if not free(ni, nj, nl, netname): continue
                if nl != l:
                    if cost and not (free(i, j, 1 - l, netname) and node_ok(i, j, netname, VIA_D / 2)): continue
                else:
                    if not node_ok(ni, nj, netname, half): continue
                    if not seg_ok((i * G, j * G), (ni * G, nj * G), netname, half): continue
                nd = d + cost
                if nd < dist.get(t, 1e9):
                    dist[t] = nd; prev[t] = s
                    heapq.heappush(heap, (nd + abs(ni - gx) + abs(nj - gy), nd, t))
        if not found: return "no path to %s pad %s" % (ref, padno)
        claim_pad(c, nodes, goals[found])
        s = found
        while s not in tree or s == found:
            p = prev.get(s)
            if p is None: break
            if p[2] != s[2]:
                if not ((p[0], p[1]) in entry and p in tree): vias.append((netname, (p[0] * G, p[1] * G)))
                used[(p[0], p[1], 0)] = used[(p[0], p[1], 1)] = netname
            else:
                tracks.append((netname, s[2], (p[0] * G, p[1] * G), (s[0] * G, s[1] * G), width))
            tree.add(s); used[s] = netname
            s = p
    return None

def span(pins):
    pts = [xy(fps[r].FindPadByNumber(str(p)).GetPosition()) for r, p in pins]
    return (max(p[0] for p in pts) - min(p[0] for p in pts)) + (max(p[1] for p in pts) - min(p[1] for p in pts))

order = sorted((n for n in NETS if n not in WIDTH and len(NETS[n]) > 1), key=lambda n: span(NETS[n]))
order += ["VUSB", "+5V", "3V3", "GND"]
failed = []
for name in order:
    err = route_net(name, NETS[name], WIDTH.get(name, SIGNAL_W))
    if err: failed.append("%s: %s" % (name, err))

LAYER = {0: pcbnew.F_Cu, 1: pcbnew.B_Cu}
for name, l, a, b, w in tracks:
    t = pcbnew.PCB_TRACK(board)
    t.SetStart(P(*a)); t.SetEnd(P(*b)); t.SetWidth(MM(w)); t.SetLayer(LAYER[l]); t.SetNet(netinfo[name])
    board.Add(t)
    if l == 0 and (abs(a[0] / G - round(a[0] / G)) > 0.01 or abs(a[1] / G - round(a[1] / G)) > 0.01):
        t2 = pcbnew.PCB_TRACK(board)      # a stub off a through-hole pad: put it on both layers
        t2.SetStart(P(*a)); t2.SetEnd(P(*b)); t2.SetWidth(MM(w)); t2.SetLayer(pcbnew.B_Cu); t2.SetNet(netinfo[name])
        board.Add(t2)
for name, c in vias:
    v = pcbnew.PCB_VIA(board)
    v.SetPosition(P(*c)); v.SetDrill(MM(VIA_DRILL)); v.SetNet(netinfo[name])
    try: v.SetWidth(pcbnew.F_Cu, MM(VIA_D))
    except TypeError: v.SetWidth(MM(VIA_D))
    v.SetLayerPair(pcbnew.F_Cu, pcbnew.B_Cu)
    board.Add(v)

# Ground fill on both sides, on top of the routed ground traces.
for layer in (pcbnew.F_Cu, pcbnew.B_Cu):
    z = pcbnew.ZONE(board)
    z.SetLayer(layer); z.SetNet(netinfo["GND"])
    # Ground pads sit solidly in the fill (no thermal-relief spokes).
    z.SetPadConnection(pcbnew.ZONE_CONNECTION_FULL)
    o = z.Outline(); o.NewOutline()
    for x, y in ((0.5, 0.5), (W - 0.5, 0.5), (W - 0.5, H - 0.5), (0.5, H - 0.5)): o.Append(MM(x), MM(y))
    board.Add(z)
pcbnew.ZONE_FILLER(board).Fill(board.Zones())

path = os.path.join(out_dir, "carrier.kicad_pcb")
pcbnew.SaveBoard(path, board)
print("board %.2f x %.2f mm, %d nets, %d track segments, %d vias -> %s" % (W, H, len(NETS), len(tracks), len(vias), path))
for f in failed: print("UNROUTED", f)
sys.exit(1 if failed else 0)
