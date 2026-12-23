"""atomichron carrier board for a Photon 2: the clock board.

This file is the board's description only: where the parts go, what
connects to what, and the silkscreen. gen_board.py turns it into
carrier.kicad_pcb:

    <KiCad's python3> pcb/carrier/gen_board.py carrier

Change a position or a pin assignment here, run that again, and run
KiCad's design-rule check on the result.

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
NAME = "carrier"
FILL_NET = "GND"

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
POWER_ORDER = ["VUSB", "+5V", "3V3", "GND"]     # routed after the signals, in this order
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
# is labelled from here instead: text, x, y, size, angle, and optionally
# "back" for the underside.
LABELS = [
    ("atomichron carrier r1", 27.6 * G, 23 * G, 1.0, 90),
    ("austindavid.com/atomichron", 28 * G, 21 * G, 1.0, 90, "back"),
    ("2026-12-23", 30 * G, 21 * G, 1.0, 90, "back"),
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


