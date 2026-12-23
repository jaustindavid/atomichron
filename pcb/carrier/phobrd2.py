"""phobrd2: a general-purpose breakout board for the Photon 2.

The Photon 2 successor to phobrd (2020), the same idea for the original
Photon. This file is the board's description only; gen_board.py turns it
into phobrd2.kicad_pcb:

    <KiCad's python3> pcb/carrier/gen_board.py phobrd2

Every Photon pin gets a row of five holes running outward from its
header pin:

    [header] [pin] [pin] [VCC] [GND]

The first three are joined, so each pin has two more places to connect
besides the Photon's own socket. The last three (pin, VCC, GND) are in
servo order, power in the middle, so a servo lead or a three-pin header
drops straight on, and a reversed plug does no harm. A 3-pin JST-XH
header fits the same three holes: the hole it leaves free between itself
and the Photon's socket is what gives its longer body room. It covers
the row on either side.

VCC is a bus down each side of the board, with its own selector: a
3-pin header, 3V3 - VCC - 5V, one shunt. The two sides are independent,
so one can run 5 V servos while the other runs 3.3 V sensors.

Power. The Photon 2 cannot be powered through its 3V3 pin (unlike the
original Photon; Particle's datasheet is explicit). So where phobrd
made 3.3 V, this board makes 5 V:

    screw terminal -> regulator (7805 pinout: in, gnd, out) -> 5 V rail
    5 V rail -> JP1 -> VUSB, which powers the Photon
    3V3 always comes from the Photon's own regulator, 500 mA at most

JP1 fitted and nothing on the terminal: the Photon's USB feeds the 5 V
rail. JP1 fitted and the regulator powered: it feeds the Photon (do not
also plug in USB). JP1 removed: the two are separate.

Cautions, printed on the board where they fit:
  - Photon 2 pins are NOT 5 V tolerant. A 5 V bank is for things that
    only listen (servos). A 5 V device that drives its signal line back
    needs a divider.
  - TX and D7 are read at power-up: TX held low enters flash download
    mode, D7 held low enters a test mode. Marked with a star.
"""

G = 1.27                    # routing grid, mm. Every 2.54 mm part sits on it.
W, H = 42 * G, 58 * G       # 53.34 x 73.66 mm
HOLE_IN = 3 * G             # mounting hole centres, in from both edges (3.81 mm)
CORNER_R = HOLE_IN          # corner fillet, concentric with its mounting hole
CLEAR = 0.2                 # copper-to-copper clearance the router keeps, mm
VIA_D, VIA_DRILL = 0.8, 0.4
NAME = "phobrd2"
FILL_NET = "GND"

# Photon 2 pin names on the Feather footprint's pad numbers (see carrier.py).
PHOTON = {
    1: "RST", 2: "3V3", 3: "MODE", 4: "GND", 5: "A0", 6: "A1", 7: "A2", 8: "A5",
    9: "S4", 10: "S3", 11: "SCK", 12: "MOSI", 13: "MISO", 14: "RX", 15: "TX", 16: "NC",
    17: "D0", 18: "D1", 19: "D2", 20: "D3", 21: "D4", 22: "D5", 23: "D6", 24: "D7",
    25: "D10", 26: "VUSB", 27: "EN", 28: "LI+",
}
BOOT_PINS = {"TX", "D7"}

PX, PY = 13 * G, 6 * G      # Photon pad 1 (left row, USB end)
RX = PX + 16 * G            # the right row
ROWS = 16
# Columns, as offsets from each side's header row, going outward.
S1, S2, VCC, GND = 2 * G, 4 * G, 6 * G, 8 * G
YB = PY + 30 * G            # the last row

def col(ref, n, x, y0):
    return ("@spare", "Spare_1x%d" % n, "", (x, y0), (n, (x, y0 + (n - 1) * 2 * G)))

PARTS = {
    "A1":   ("@spare", "Photon2_Feather", "Photon 2", (PX, PY), (16, (PX, YB))),
    "L_S1": col("L_S1", 16, PX - S1, PY), "L_S2": col("L_S2", 16, PX - S2, PY),
    "L_V":  col("L_V", 16, PX - VCC, PY), "L_G":  col("L_G", 16, PX - GND, PY),
    # The right header has 12 pins, starting four rows down; the power
    # buses still run the full length.
    "R_S1": col("R_S1", 12, RX + S1, PY + 8 * G), "R_S2": col("R_S2", 12, RX + S2, PY + 8 * G),
    "R_V":  col("R_V", 16, RX + VCC, PY), "R_G":  col("R_G", 16, RX + GND, PY),
    # Under the Photon, between its two rows: seven more columns. Two
    # more pads for each pin on either side, and in the middle a 3V3
    # bus, a ground bus and a second 3V3 bus. These are always 3V3,
    # straight from the Photon, with no selector. Only wires and flat
    # parts fit here with the Photon seated (it stands 8.5 mm up).
    "C_L1": col("C_L1", 16, PX + 2 * G, PY), "C_L2": col("C_L2", 16, PX + 4 * G, PY),
    "C_3A": col("C_3A", 16, PX + 6 * G, PY), "C_G": col("C_G", 16, PX + 8 * G, PY), "C_3B": col("C_3B", 16, PX + 10 * G, PY),
    "C_R2": col("C_R2", 12, PX + 12 * G, PY + 8 * G), "C_R1": col("C_R1", 12, PX + 14 * G, PY + 8 * G),
    # VCC selectors, one per side: 3V3 - VCC - 5V, left to right.
    "JP_L": ("Connector_PinHeader_2.54mm", "PinHeader_1x03_P2.54mm_Vertical", "VCC L", (5 * G, 39 * G), (3, (9 * G, 39 * G))),
    "JP_R": ("Connector_PinHeader_2.54mm", "PinHeader_1x03_P2.54mm_Vertical", "VCC R", (33 * G, 39 * G), (3, (37 * G, 39 * G))),
    "JP1":  ("Connector_PinHeader_2.54mm", "PinHeader_1x02_P2.54mm_Vertical", "5V-VUSB", (20 * G, 44 * G), (2, (22 * G, 44 * G))),
    "J_IN": ("TerminalBlock_Phoenix", "TerminalBlock_Phoenix_MKDS-1,5-2-5.08_1x02_P5.08mm_Horizontal", "VIN",
             (9 * G, 51 * G), (2, (13 * G, 51 * G))),
    "C1":   ("Capacitor_THT", "CP_Radial_D6.3mm_P2.50mm", "100u", (17.6 * G, 51 * G), (2, (17.6 * G + 2.5, 51 * G))),
    "U1":   ("Converter_DCDC", "Converter_DCDC_RECOM_R-78E-0.5_THT", "5V", (25 * G, 54 * G), (3, (29 * G, 54 * G))),
    "C2":   ("Capacitor_THT", "CP_Radial_D6.3mm_P2.50mm", "100u", (33.8 * G, 49 * G), (2, (33.8 * G + 2.5, 49 * G))),
    "H1":   ("MountingHole", "MountingHole_3.2mm_M3", "", (HOLE_IN, HOLE_IN), None),
    "H2":   ("MountingHole", "MountingHole_3.2mm_M3", "", (W - HOLE_IN, HOLE_IN), None),
    "H3":   ("MountingHole", "MountingHole_3.2mm_M3", "", (HOLE_IN, H - HOLE_IN), None),
    "H4":   ("MountingHole", "MountingHole_3.2mm_M3", "", (W - HOLE_IN, H - HOLE_IN), None),
}

# VUSB, 3V3 and ground cross the columns between pads on 2.54 mm
# centres, where 0.5 mm is the widest trace that keeps its clearance.
# Ground also has the copper fill on both faces.
WIDTH = {"GND": 0.5, "+5V": 0.8, "VUSB": 0.5, "VIN": 0.8, "VCC_L": 0.8, "VCC_R": 0.8, "3V3": 0.5}
POWER_ORDER = ["VUSB", "+5V", "VIN", "VCC_L", "VCC_R", "3V3", "GND"]
SIGNAL_W = 0.4
NETS = {}
def net(name, *pins): NETS.setdefault(name, []).extend(pins)

for pad, name in PHOTON.items():
    if pad <= 16: net(name, ("A1", pad), ("L_S1", pad), ("L_S2", pad), ("C_L1", pad), ("C_L2", pad))
    else:         net(name, ("A1", pad), ("R_S1", 29 - pad), ("R_S2", 29 - pad), ("C_R1", 29 - pad), ("C_R2", 29 - pad))
for k in range(1, ROWS + 1):
    net("VCC_L", ("L_V", k)); net("VCC_R", ("R_V", k))
    net("GND", ("L_G", k), ("R_G", k), ("C_G", k))
    net("3V3", ("C_3A", k), ("C_3B", k))
net("3V3", ("JP_L", 1), ("JP_R", 1))
net("VCC_L", ("JP_L", 2)); net("VCC_R", ("JP_R", 2))
net("+5V", ("JP_L", 3), ("JP_R", 3), ("JP1", 1), ("U1", 3), ("C2", 1))
net("VUSB", ("JP1", 2))
net("VIN", ("J_IN", 1), ("C1", 1), ("U1", 1))
net("GND", ("J_IN", 2), ("C1", 2), ("U1", 2), ("C2", 2))

# Silkscreen: text, x, y, size, angle, and optionally "back" for the
# underside.
LABELS = [
    ("phobrd2 r0", 21 * G, 49 * G, 2.0, 0, "back"),
    ("austindavid.com/phobrd2", 21 * G, 46.4 * G, 1.2, 0, "back"),
    ("2026-12-23", 25.6 * G, 51.5 * G, 1.0, 0, "back"),
    ("* = HIGH AT BOOT", 28.6 * G, 44 * G, 0.8, 0),
    ("S", PX + 2 * G, 4.2 * G, 0.9, 0), ("S", PX + 4 * G, 4.2 * G, 0.9, 0), ("3", PX + 6 * G, 4.2 * G, 0.9, 0),
    ("G", PX + 8 * G, 4.2 * G, 0.9, 0), ("3", PX + 10 * G, 4.2 * G, 0.9, 0),
    ("S", PX + 12 * G, 4.2 * G, 0.9, 0), ("S", PX + 14 * G, 4.2 * G, 0.9, 0),
    ("USB", 21 * G, 2.2 * G, 1.0, 0),
    ("G", PX - GND, 4.2 * G, 0.9, 0), ("V", PX - VCC, 4.2 * G, 0.9, 0), ("S", PX - S2, 4.2 * G, 0.9, 0), ("S", PX - S1, 4.2 * G, 0.9, 0),
    ("S", RX + S1, 4.2 * G, 0.9, 0), ("S", RX + S2, 4.2 * G, 0.9, 0), ("V", RX + VCC, 4.2 * G, 0.9, 0), ("G", RX + GND, 4.2 * G, 0.9, 0),
    ("3V3  V  5V", 7 * G, 41.4 * G, 0.8, 0), ("3V3  V  5V", 35 * G, 41.4 * G, 0.8, 0),
    ("5V=USB", 21 * G, 46.2 * G, 0.8, 0),
    ("PINS NOT 5V TOLERANT", 21 * G, 42.2 * G, 0.8, 0),
    ("VIN 7-30V", 11 * G, 45.6 * G, 0.8, 0),
    ("+", 9 * G, 56.3 * G, 1.0, 0), ("-", 13 * G, 56.3 * G, 1.0, 0),
    ("C1 100u", 18.6 * G, 47.6 * G, 0.8, 0), ("C2 100u", 34.8 * G, 45.6 * G, 0.8, 0),
    ("5V REG", 27 * G, 47.9 * G, 0.8, 0), ("IN G OUT", 27 * G, 56.2 * G, 0.8, 0),
]
# Pin names outside each ground bus, on both faces of the board.
PIN_LABELS = []
for pad, name in PHOTON.items():
    text = name + "*" if name in BOOT_PINS else name
    if pad <= 16: PIN_LABELS.append((text, PX - GND - 1.3, PY + (pad - 1) * 2 * G, "right"))
    else:         PIN_LABELS.append((text, RX + GND + 1.3, YB - (pad - 17) * 2 * G, "left"))
