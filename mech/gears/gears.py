#!/usr/bin/env python3
"""Gear outlines for the atomichron stepper clock, as DXF for Onshape.

One 28BYJ-48 stepper drives both hands through three meshes:

    motor gear (64T)  ->  minute pinion (15T)      speeds up 64:15
    minute pinion     ->  intermediate wheel       first reduction
    intermediate pinion -> hour wheel              second reduction

The minute pinion is on the centre axis and carries the minute hand. The
SAME pinion is driven by the motor gear on one side and drives the
intermediate wheel on the other, so those three sit in one layer. The
intermediate pinion (printed as one piece with its wheel) and the hour
wheel sit in a second layer; the hour wheel turns on a tube around the
minute arbor and carries the hour hand.

Why 64:15. The motor makes 4096 steps per turn, so the minute hand gets
4096 * 15 / 64 = 960 steps per revolution: exactly 16 steps a minute, with
nothing to round, and a quarter of the motor work of driving it directly.

Why the two reductions share a tooth-count sum (15+45 = 12+48 = 60). Equal
sums mean equal centre distances, which is what lets the hour wheel sit on
the same axis as the minute pinion. For a 24-hour slow hand the pairs are
21:84 and 15:90 (sum 105), giving 4:1 x 6:1.

Tooth form: 20-degree involute. Pinions under 17 teeth are cut with a
positive profile shift so their roots are not undercut, and the gear each
one meshes with gets the opposite shift, which keeps every centre distance
at its standard value.

Output, in ./out (millimetres):
    <name>.dxf       one closed outline per gear, centred on the origin,
                     plus its bore; the file declares millimetres
    assembly.svg     all gears in mesh, for checking by eye
    base_layout.dxf  drilling layout for the base plate: the two fixed
                     pins, the motor shaft hole and the motor's mounting
                     holes (layer HOLES), with gear and motor outlines
                     for reference (layer REF)

Alignment dimples (layer MARK). The clock has no way to sense which
three-hour slot its hands are in, so it is ASSEMBLED to a known position
instead: each mesh between the hands gets a pair of small circles, one on
each gear, placed so that both sit on the line between the two gear
centres, facing each other, at one moment only. Cut them as shallow
dimples in the front face. Seat the gears with every pair facing, fit
the hands pointing at 12, and that is the clock's 12:00: tell the
firmware so once (`hands 12:00`, then `calibrate`). Having a clock with
nothing stored assume this position on first power-up is planned but not
yet in the firmware. The pairs:

    minute pinion  <->  intermediate wheel    (both in the lower layer:
                                               line these up first, the
                                               hour wheel covers them)
    intermediate pinion  <->  hour wheel      (upper layer, stays visible)

The two marks on the intermediate gear are at the same angle in their
two files, so they agree only if its wheel and pinion are joined exactly
as drawn, without turning one against the other. The marks come round
together once every 12 hours of hand travel (24 for the 24-hour set).
The motor gear has no mark: a stepper has no position to register.

Bores. The motor gear gets the 28BYJ-48's flatted shaft (5 mm round, 3 mm
across the flats) plus --fit. Every other gear gets a small pilot circle;
resize those in Onshape to suit the arbors and tube you actually use.

Usage:
    python3 gears.py                     12-hour set, module 1.5
    python3 gears.py --module 2 --hours 24 --backlash 0.15
"""

import argparse
import math
import os

PRESSURE_ANGLE = math.radians(20.0)
ADDENDUM = 1.0      # x module
DEDENDUM = 1.25     # x module
MOTOR_STEPS = 4096  # this kit's 28BYJ-48s are true 64:1 (bench-tested)


def inv(a):
    return math.tan(a) - a


def profile_shift(z):
    """Shift coefficient that just avoids undercut at 20 degrees (z < 17)."""
    return max(0.0, (17.0 - z) / 17.0)


class Gear:
    def __init__(self, name, teeth, module, shift, backlash, layer):
        self.name = name
        self.z = teeth
        self.m = module
        self.x = shift
        self.layer = layer
        self.r = module * teeth / 2.0                       # pitch radius
        self.rb = self.r * math.cos(PRESSURE_ANGLE)         # base radius
        self.ra = self.r + module * (ADDENDUM + shift)      # tip radius
        self.rf = self.r - module * (DEDENDUM - shift)      # root radius
        # Tooth thickness along the pitch circle. Each gear is thinned by
        # `backlash` so a printed pair has room to turn; two gears in mesh
        # therefore have twice that much play.
        self.s = module * (math.pi / 2.0 + 2.0 * shift * math.tan(PRESSURE_ANGLE)) - backlash
        self.cx = self.cy = 0.0
        self.phase = 0.0        # angle of tooth 0's centre line
        self.bore = None        # list of closed point loops, or a radius
        self.marks = []         # angles (in this gear's own frame) of alignment dimples

    def mark_radius(self):
        """Dimples sit just inside the root circle, clear of the teeth."""
        return self.rf - max(1.5, self.m)

    def mark_points(self):
        return [polar(self.mark_radius(), a) for a in self.marks]

    def half_angle(self, radius):
        """Half the tooth's angular width at a given radius."""
        radius = max(radius, self.rb)
        a = math.acos(self.rb / radius)
        return self.s / (2.0 * self.r) + inv(PRESSURE_ANGLE) - inv(a)

    def outline(self, flank_pts=8, tip_pts=2, root_pts=3):
        """Closed outline as (x, y) points, counter-clockwise, origin-centred."""
        pts = []
        start = max(self.rb, self.rf)
        radii = [start + (self.ra - start) * i / (flank_pts - 1) for i in range(flank_pts)]
        psi_tip = max(self.half_angle(self.ra), 0.0)
        psi_root = self.half_angle(start)
        pitch = 2.0 * math.pi / self.z
        for i in range(self.z):
            c = self.phase + i * pitch
            # Below the base circle an involute does not exist; the flank
            # continues as a straight radial line down to the root.
            if self.rf < self.rb:
                pts.append(polar(self.rf, c - psi_root))
            for rad in radii:                                   # rising flank
                pts.append(polar(rad, c - max(self.half_angle(rad), 0.0)))
            for k in range(1, tip_pts + 1):                     # across the tip
                a = -psi_tip + 2.0 * psi_tip * k / (tip_pts + 1)
                pts.append(polar(self.ra, c + a))
            for rad in reversed(radii):                         # falling flank
                pts.append(polar(rad, c + max(self.half_angle(rad), 0.0)))
            if self.rf < self.rb:
                pts.append(polar(self.rf, c + psi_root))
            a0, a1 = c + psi_root, c + pitch - psi_root         # along the root
            for k in range(1, root_pts + 1):
                pts.append(polar(self.rf, a0 + (a1 - a0) * k / (root_pts + 1)))
        return pts

    def tip_width(self):
        return 2.0 * self.half_angle(self.ra) * self.ra


def polar(radius, angle):
    return (radius * math.cos(angle), radius * math.sin(angle))


def mesh(driver, driven, direction_deg):
    """Place `driven` in mesh with `driver`, along the given direction."""
    b = math.radians(direction_deg)
    d = driver.r + driven.r     # shifts are equal and opposite: standard distance
    driven.cx = driver.cx + d * math.cos(b)
    driven.cy = driver.cy + d * math.sin(b)
    # A tooth of one gear must face a gap of the other along the line of
    # centres. If the driver had a tooth pointing straight at the driven
    # gear, the driven gear needs a gap pointing straight back; any other
    # driver phase rotates the driven gear the opposite way by the ratio.
    driven.phase = b + math.pi + math.pi / driven.z - (driver.phase - b) * driver.z / driven.z
    return d


MARK_DIA = 1.5      # mm


def mark_pair(driver, driven, direction_deg):
    """An alignment dimple on each gear of a mesh, on the line of centres.

    Called with the gears as drawn, i.e. in mesh in the reference
    position: the driver's mark points at the driven gear and the driven
    gear's mark points straight back.
    """
    b = math.radians(direction_deg)
    driver.marks.append(b)
    driven.marks.append(b + math.pi)


def d_bore(fit, segments=24):
    """28BYJ-48 shaft: 5 mm round with two flats 3 mm apart, plus `fit`."""
    radius = (5.0 + fit) / 2.0
    half_flat = (3.0 + fit) / 2.0
    a = math.asin(half_flat / radius)       # where each flat meets the round
    loop = []
    for start, end in ((-a, a), (math.pi - a, math.pi + a)):
        for k in range(segments + 1):
            ang = start + (end - start) * k / segments
            loop.append(polar(radius, ang))
    return [loop]


# ------------------------------------------------------------------ output

def dxf_polyline(pts, layer):
    out = ["0", "POLYLINE", "8", layer, "66", "1", "70", "1"]
    for x, y in pts:
        out += ["0", "VERTEX", "8", layer, "10", "%.5f" % x, "20", "%.5f" % y]
    out += ["0", "SEQEND"]
    return out


def dxf_circle(radius, layer):
    return ["0", "CIRCLE", "8", layer, "10", "0.0", "20", "0.0", "40", "%.5f" % radius]


def write_dxf(path, gear):
    # R12-style ASCII DXF: the most widely accepted flavour. The header
    # declares millimetres ($INSUNITS 4, $MEASUREMENT 1 = metric) for
    # importers that do not ask. $INSUNITS post-dates R12, so a strict R12
    # reader may ignore it; if a gear comes in 25.4x too big, the importer
    # assumed inches. Check: the motor gear's tip diameter is 98.65 mm at
    # the default module.
    body = ["0", "SECTION", "2", "HEADER",
            "9", "$ACADVER", "1", "AC1009",
            "9", "$INSUNITS", "70", "4",
            "9", "$MEASUREMENT", "70", "1",
            "0", "ENDSEC",
            "0", "SECTION", "2", "ENTITIES"]
    body += dxf_polyline(gear.outline(), "GEAR")
    if isinstance(gear.bore, list):
        for loop in gear.bore:
            body += dxf_polyline(loop, "BORE")
    else:
        body += dxf_circle(gear.bore, "BORE")
    for x, y in gear.mark_points():
        body += dxf_circle_at(x, y, MARK_DIA / 2.0, "MARK")
    body += ["0", "ENDSEC", "0", "EOF"]
    with open(path, "w") as f:
        f.write("\n".join(body) + "\n")


# 28BYJ-48 outline, FROM MEMORY OF THE COMMON DRAWING — check against the
# motor with calipers before cutting anything. All in mm.
MOTOR_BODY_DIA = 28.0       # round can
MOTOR_SHAFT_OFFSET = 8.0    # shaft axis to can centre
MOTOR_BOSS_DIA = 9.0        # raised collar around the shaft (~1.5 tall)
MOTOR_EAR_SPACING = 35.0    # between the two mounting-ear holes
MOTOR_EAR_HOLE = 4.2        # hole in each ear


def dxf_circle_at(cx, cy, radius, layer):
    return ["0", "CIRCLE", "8", layer, "10", "%.5f" % cx, "20", "%.5f" % cy, "40", "%.5f" % radius]


def write_base_layout(path, minute, motor, iwheel, pin_dia, boss_clearance):
    """Drilling layout for the base plate, with the centre axis at the origin.

    Layer HOLES is what to cut: the two fixed pins, the motor shaft hole
    and the two motor mounting holes. Layer REF is for reference only:
    each gear's pitch circle and tip circle, and the motor can.

    The motor sits behind the plate with its shaft coming through. Its can
    is placed on the far side of the shaft from the clock's centre, on the
    line of centres, so the can stays clear of the centre pin's boss; the
    mounting ears then lie on a line square to that.
    """
    out = ["0", "SECTION", "2", "HEADER",
           "9", "$ACADVER", "1", "AC1009",
           "9", "$INSUNITS", "70", "4",
           "9", "$MEASUREMENT", "70", "1",
           "0", "ENDSEC",
           "0", "SECTION", "2", "ENTITIES"]
    out += dxf_circle_at(minute.cx, minute.cy, pin_dia / 2.0, "HOLES")
    out += dxf_circle_at(iwheel.cx, iwheel.cy, pin_dia / 2.0, "HOLES")
    out += dxf_circle_at(motor.cx, motor.cy, (MOTOR_BOSS_DIA + boss_clearance) / 2.0, "HOLES")

    # Unit vector from the clock centre out through the motor shaft.
    dx, dy = motor.cx - minute.cx, motor.cy - minute.cy
    d = math.hypot(dx, dy)
    ux, uy = dx / d, dy / d
    can_x, can_y = motor.cx + ux * MOTOR_SHAFT_OFFSET, motor.cy + uy * MOTOR_SHAFT_OFFSET
    ears = []
    for sign in (+1, -1):
        ex = can_x - uy * sign * MOTOR_EAR_SPACING / 2.0
        ey = can_y + ux * sign * MOTOR_EAR_SPACING / 2.0
        ears.append((ex, ey))
        out += dxf_circle_at(ex, ey, MOTOR_EAR_HOLE / 2.0, "HOLES")

    out += dxf_circle_at(can_x, can_y, MOTOR_BODY_DIA / 2.0, "REF")
    for g in (minute, motor, iwheel):
        out += dxf_circle_at(g.cx, g.cy, g.r, "REF")
        out += dxf_circle_at(g.cx, g.cy, g.ra, "REF")
    out += ["0", "ENDSEC", "0", "EOF"]
    with open(path, "w") as f:
        f.write("\n".join(out) + "\n")
    return (can_x, can_y), ears


def write_svg(path, gears):
    colours = {1: "#1f6feb", 2: "#d1242f"}
    xs, ys = [], []
    for g in gears:
        xs += [g.cx - g.ra, g.cx + g.ra]
        ys += [g.cy - g.ra, g.cy + g.ra]
    pad = 8.0
    x0, y0 = min(xs) - pad, min(ys) - pad
    w, h = max(xs) - min(xs) + 2 * pad, max(ys) - min(ys) + 2 * pad
    out = ['<svg xmlns="http://www.w3.org/2000/svg" viewBox="%.2f %.2f %.2f %.2f" '
           'width="%.0f" height="%.0f">' % (x0, -(y0 + h), w, h, w * 6, h * 6),
           '<rect x="%.2f" y="%.2f" width="%.2f" height="%.2f" fill="white"/>' % (x0, -(y0 + h), w, h)]
    for g in sorted(gears, key=lambda g: g.layer):
        d = " ".join("%s%.3f,%.3f" % ("M" if i == 0 else "L", g.cx + x, -(g.cy + y))
                     for i, (x, y) in enumerate(g.outline()))
        col = colours[g.layer]
        out.append('<path d="%s Z" fill="%s" fill-opacity="0.18" stroke="%s" stroke-width="0.25"/>'
                   % (d, col, col))
        out.append('<circle cx="%.3f" cy="%.3f" r="%.3f" fill="none" stroke="%s" '
                   'stroke-width="0.15" stroke-dasharray="1 1"/>' % (g.cx, -g.cy, g.r, col))
        out.append('<circle cx="%.3f" cy="%.3f" r="1.2" fill="%s"/>' % (g.cx, -g.cy, col))
        for x, y in g.mark_points():
            out.append('<circle cx="%.3f" cy="%.3f" r="%.3f" fill="%s"/>' % (g.cx + x, -(g.cy + y), MARK_DIA / 2.0, col))
        out.append('<text x="%.3f" y="%.3f" font-size="4" font-family="sans-serif" '
                   'text-anchor="middle" fill="%s">%s %dT</text>'
                   % (g.cx, -g.cy - 2.5 - (4.5 if g.layer == 2 else 0), col, g.name, g.z))
    out.append("</svg>")
    with open(path, "w") as f:
        f.write("\n".join(out) + "\n")


# -------------------------------------------------------------------- main

def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--module", type=float, default=1.5,
                    help="tooth size in mm; pitch diameter = module x teeth (default 1.5)")
    ap.add_argument("--hours", type=int, choices=(12, 24), default=12,
                    help="hours per turn of the slow hand (default 12)")
    ap.add_argument("--backlash", type=float, default=0.10,
                    help="mm each tooth is thinned by; play in a mesh is twice this (default 0.10)")
    ap.add_argument("--fit", type=float, default=0.15,
                    help="mm added to the motor shaft bore for a press fit (default 0.15)")
    ap.add_argument("--pilot", type=float, default=3.0,
                    help="pilot bore diameter in mm for the other gears (default 3.0)")
    ap.add_argument("--pin", type=float, default=3.0,
                    help="diameter in mm of the two fixed pins, for the base layout (default 3.0)")
    ap.add_argument("--out", default=os.path.join(os.path.dirname(os.path.abspath(__file__)), "out"))
    args = ap.parse_args()

    m, bl = args.module, args.backlash
    z_motor, z_minute = 64, 15
    if args.hours == 12:
        z_iw, z_ip, z_hour = 45, 12, 48        # 3:1 then 4:1
    else:
        z_iw, z_ip, z_hour = 84, 15, 90        # 4:1 then 6:1  (minute pinion 21)
        z_minute = 21
    x_min = profile_shift(z_minute)
    x_ip = profile_shift(z_ip)

    minute = Gear("minute_pinion", z_minute, m, +x_min, bl, 1)
    motor = Gear("motor_gear", z_motor, m, -x_min, bl, 1)
    iwheel = Gear("intermediate_wheel", z_iw, m, -x_min, bl, 1)
    ipinion = Gear("intermediate_pinion", z_ip, m, +x_ip, bl, 2)
    hour = Gear("hour_wheel", z_hour, m, -x_ip, bl, 2)

    d_motor = mesh(minute, motor, 180.0)        # motor to the left of centre
    d_inter = mesh(minute, iwheel, 0.0)         # intermediate axis to the right
    ipinion.cx, ipinion.cy = iwheel.cx, iwheel.cy
    d_hour = mesh(ipinion, hour, 180.0)         # back to the centre axis
    assert abs(hour.cx - minute.cx) < 1e-9 and abs(hour.cy - minute.cy) < 1e-9, \
        "hour wheel is not concentric with the minute pinion"

    # Alignment dimples, in the position just drawn (the firmware's 12:00).
    mark_pair(minute, iwheel, 0.0)
    mark_pair(ipinion, hour, 180.0)

    gears = [motor, minute, iwheel, ipinion, hour]
    motor.bore = d_bore(args.fit)
    for g in gears[1:]:
        g.bore = args.pilot / 2.0

    os.makedirs(args.out, exist_ok=True)
    for g in gears:
        write_dxf(os.path.join(args.out, g.name + ".dxf"), g)
    write_svg(os.path.join(args.out, "assembly.svg"), gears)
    can, ears = write_base_layout(os.path.join(args.out, "base_layout.dxf"),
                                  minute, motor, iwheel, args.pin, 1.0)

    steps_per_min = MOTOR_STEPS * z_minute / z_motor / 60.0
    slow_ratio = (z_iw / z_minute) * (z_hour / z_ip)
    print("module %.2f, %d-hour slow hand, backlash %.2f mm per gear" % (m, args.hours, bl))
    print()
    print("%-20s %5s %7s %9s %9s %9s %9s" % ("gear", "teeth", "shift", "pitch dia", "tip dia", "root dia", "tip width"))
    for g in gears:
        print("%-20s %5d %+7.3f %9.2f %9.2f %9.2f %9.2f"
              % (g.name, g.z, g.x, 2 * g.r, 2 * g.ra, 2 * g.rf, g.tip_width()))
    print()
    print("centre distances (mm):  motor - centre %.3f   centre - intermediate %.3f (both layers: %.3f)"
          % (d_motor, d_inter, d_hour))
    print("minute hand: %.4f motor steps per minute%s"
          % (steps_per_min, "  (exact)" if abs(steps_per_min - round(steps_per_min)) < 1e-9
             else "  (not whole: the firmware must carry the remainder)"))
    print("slow hand:   1 turn per %.0f turns of the minute hand" % slow_ratio)
    print()
    print("alignment dimples (layer MARK, dia %.1f): angle in each gear's own file, and radius" % MARK_DIA)
    for g in gears:
        for a in g.marks:
            print("  %-20s %7.2f deg   r %.2f" % (g.name, math.degrees(a) % 360.0, g.mark_radius()))
    print("  with every pair facing across its mesh, the train is at the reference position: fit the hands at 12:00")
    print()
    print("base plate, centre axis at the origin (x, y in mm):")
    print("  centre pin              %8.2f %8.2f   dia %.1f" % (minute.cx, minute.cy, args.pin))
    print("  intermediate pin        %8.2f %8.2f   dia %.1f" % (iwheel.cx, iwheel.cy, args.pin))
    print("  motor shaft             %8.2f %8.2f   hole dia %.1f (clears the %.0f mm collar)"
          % (motor.cx, motor.cy, MOTOR_BOSS_DIA + 1.0, MOTOR_BOSS_DIA))
    print("  motor can centre        %8.2f %8.2f   dia %.0f (reference)" % (can[0], can[1], MOTOR_BODY_DIA))
    for ex, ey in ears:
        print("  motor mounting hole     %8.2f %8.2f   dia %.1f" % (ex, ey, MOTOR_EAR_HOLE))
    print("  (motor dimensions are from memory of the usual 28BYJ-48 drawing: measure yours)")
    print("written to %s" % args.out)


if __name__ == "__main__":
    main()
