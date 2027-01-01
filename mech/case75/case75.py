#!/usr/bin/env python3
"""Wall case for a Waveshare 7.5" e-paper panel and four 18650 cells.

Three printed parts, none needing supports:

  bezel  printed face down. Window, a pocket for the glass, four M3 holes.
  body   printed front down. Its flat front backs the glass; its open rear
         holds two cell bays each side, the charger, and free space in the
         middle for the driver board and the ESP32.
  cover  printed back down. Slips over a step round the rear of the body
         and is held by four countersunk M3 screws into the corner posts.

Why a separate body: the glass is 1.2 mm thick and must never carry a
spring or a cell, and the cells should stay put when the cover comes off.

Frame used throughout: looking at the BACK of the clock, x to the right,
y up, z towards you. z = 0 is the front of the body (the glass lies on
it); the bezel is at negative z. Anything measured from the front of the
display ("west", "east") is mirrored in x here.

Run:  mech/.venv/bin/python mech/case75/case75.py [out_dir]
"""
import sys
from pathlib import Path

import numpy as np
import trimesh
from manifold3d import CrossSection, JoinType, Manifold

# ---- measured or from the data sheet ------------------------------------
PANEL_W, PANEL_H, PANEL_T = 170.2, 111.2, 1.18   # Waveshare 7.5" V2 spec
# Dead border as measured on the part (the display has not been driven
# yet, so the lit area may sit up to ~1 mm inside these).
DEAD_N, DEAD_S, DEAD_SIDE = 2.0, 8.8, 2.0
WINDOW_OVERLAP = 1.0          # bezel covers this much beyond the dead border
# Ribbon: 15.4 wide, 76.3 from the west edge and 78 from the east edge as
# seen from the front. Those add up 0.5 short of the panel; split it.
RIBBON_W = 15.4
RIBBON_C_FROM_WEST = (76.3 + (PANEL_W - 78.0)) / 2.0

CELL_D, CELL_L = 18.5, 66.0   # scavenged 18650s measure 65-66 long
SPRING_FREE, SPRING_SOLID = 9.4, 2.5
BUTTON_H = 1.6                # the plain terminal's dimple
TERM_W, TERM_H, TERM_T = 10.0, 9.0, 0.1

CHG_W, CHG_L = 17.2, 28.0     # USB-C charger board
CHG_PCB_T = 1.0               # 4.2 overall less a 3.2 socket
USB_SOCKET_W, USB_SOCKET_H = 9.0, 3.2

# ---- chosen --------------------------------------------------------------
POCKET_CLR = 0.3              # each side of the glass
# Extra room left and right in the bezel's pocket only. The first print
# fitted top to bottom but gripped the glass side to side. Widening the
# pocket here, not POCKET_CLR, leaves the outside size and the other two
# parts exactly as printed.
POCKET_EXTRA_X = 0.2          # each side, on top of POCKET_CLR
BORDER = 7.0                  # frame round the glass; room for corner screws
CORNER_R = 3.0
FACE_T = 1.6                  # bezel in front of the glass
POCKET_D = 1.4                # glass 1.18 plus a little
BEVEL = 0.8                   # on the window's front edge

FLOOR = 1.6                   # body front wall, behind the glass
WALL = 3.2
BAY_W = CELL_D + 0.3
BAY_DEPTH = CELL_D + 0.5      # floor to the cover
BAY_L = 71.0                  # between end walls; see spring check below
BAY_GAP = 1.2                 # wall between the two cells of a side
BAY_INNER_WALL = 1.6
BAY_END_WALL = 2.4
TERM_RECESS = 0.6             # terminal well, let into the end wall
TERM_CLR = 0.4

SCREW_IN = 4.5                # corner screws, from each outer edge
SCREW_CLEAR_D = 3.4           # through the bezel
SCREW_PILOT_D = 2.8           # into the body; M3 cuts its own thread
SCREW_PILOT_DEPTH = 12.0

# Cover screws: countersunk ("flat head") M3, into the rear of the same
# corner posts. The push fit alone did not grip on the first PETG print.
# The rear pilot stops short of the front one, so the two screws in a post
# can never meet. A body printed before these holes existed can be
# drilled 2.5 mm through the cover's holes instead of being reprinted.
COVER_PILOT_DEPTH = 7.0       # from the rear of the post; suits M3 x 6 or x 8
CSK_HEAD_D = 6.2              # M3 flat head is 6.0 across
CSK_DEPTH = (CSK_HEAD_D - SCREW_CLEAR_D) / 2   # 90 degree head

STEP = 1.75                   # body steps in by this at the rear
STEP_DEPTH = 5.2
COVER_T = 1.6
SKIRT_T = 1.6                 # leaves 0.15 clearance each side on the step
SKIRT_D = 5.0

CHG_X = 62.0                  # charger centre line
CHG_PAD = 1.2                 # charger sits on this, to lift the plug recess
USB_RECESS_W, USB_RECESS_H = 13.0, 7.5   # for the plug's moulded body
USB_WEB = 1.0                 # wall left between recess and socket

HANG_W, HANG_H = 24.0, 16.0   # block under the top wall
HANG_SLOT_W = 4.5             # shank of the wall screw
HANG_HEAD_W = 11.0            # its head
HANG_LIP = 2.4                # body left behind the head

PIGTAIL_X, PIGTAIL_W = 120.0, 6.0

# Zip-tie staples on the body floor: two legs and a bar, with a gap under
# the bar for a 2.5 mm tie. The bar lies along y, the way the wires run,
# so the tie wraps the bundle. The bar is a 4 mm bridge when printing
# (front down), which needs no support. They stand off the cell blocks
# because a loop on the side of a wall would be an overhang, and a slot
# through the wall would put the tie against a cell.
TIE_LEN, TIE_BAR_W = 8.0, 3.0      # along y, along x
TIE_LEG = 2.0                      # each leg, along y
TIE_GAP_H, TIE_BAR_T = 2.0, 1.6    # room under the bar, bar thickness
TIE_OFF_WALL = 2.5                 # from a cell block's inner wall
TIE_Y = (38.0, 88.0)               # either side of the thumb notch

W = PANEL_W + 2 * POCKET_CLR + 2 * BORDER
H = PANEL_H + 2 * POCKET_CLR + 2 * BORDER
D = FLOOR + BAY_DEPTH         # body depth
CELL_Z = FLOOR + CELL_D / 2 + 0.15   # cell axis
BAY_Y0 = (H - BAY_L) / 2
BAY_Y1 = BAY_Y0 + BAY_L
# Ribbon centre in this (back view) frame.
RIBBON_X = W - (BORDER + POCKET_CLR + RIBBON_C_FROM_WEST)


def box(x0, y0, z0, x1, y1, z1):
    return Manifold.cube((x1 - x0, y1 - y0, z1 - z0)).translate((x0, y0, z0))


def cyl(x, y, z0, z1, d):
    return Manifold.cylinder(z1 - z0, d / 2, d / 2, 48).translate((x, y, z0))


def outline(z0, z1):
    """The rounded outer shape, as a prism."""
    cs = CrossSection.square((W - 2 * CORNER_R, H - 2 * CORNER_R)) \
        .translate((CORNER_R, CORNER_R)).offset(CORNER_R, JoinType.Round, 2.0, 64)
    return cs.extrude(z1 - z0).translate((0, 0, z0))


def prism_along_y(points_xz, y0, y1):
    """Extrude an (x, z) outline from y0 to y1."""
    # Rotating +90 deg about x sends the outline's second coordinate to z
    # and the extrusion to -y. Points must run anticlockwise.
    cs = CrossSection([points_xz])
    assert cs.area() > 0, "outline must run anticlockwise"
    return cs.extrude(y1 - y0).rotate((90, 0, 0)).translate((0, y1, 0))


def tie_staple(xc, yc):
    x0, x1 = xc - TIE_BAR_W / 2, xc + TIE_BAR_W / 2
    y0, y1 = yc - TIE_LEN / 2, yc + TIE_LEN / 2
    top = FLOOR + TIE_GAP_H + TIE_BAR_T
    # Legs start inside the floor so they fuse with it.
    m = box(x0, y0, FLOOR - 0.5, x1, y0 + TIE_LEG, top)
    m += box(x0, y1 - TIE_LEG, FLOOR - 0.5, x1, y1, top)
    return m + box(x0, y0, FLOOR + TIE_GAP_H, x1, y1, top)


def tie_sites():
    """Centres of the staples: two by each cell block for the cell leads,
    one past the charger's wire end, one inside the pigtail slot."""
    off = TIE_OFF_WALL + TIE_BAR_W / 2
    sites = [(side_block_x(0)[1] + off, y) for y in TIE_Y]
    sites += [(side_block_x(1)[0] - off, y) for y in TIE_Y]
    sites.append((CHG_X, WALL + CHG_L + 1.5 + 3.0 + TIE_LEN / 2))
    sites.append((PIGTAIL_X, WALL + 4.0 + TIE_LEN / 2))
    return sites


def corners():
    return [(SCREW_IN, SCREW_IN), (W - SCREW_IN, SCREW_IN),
            (SCREW_IN, H - SCREW_IN), (W - SCREW_IN, H - SCREW_IN)]


def bay_x0(side, i):
    """Left edge of bay i (0 = outer) on side 0 (left) or 1 (right)."""
    off = WALL + i * (BAY_W + BAY_GAP)
    return off if side == 0 else W - off - BAY_W


def side_block_x(side):
    inner = WALL + 2 * BAY_W + BAY_GAP + BAY_INNER_WALL
    return (0.0, inner) if side == 0 else (W - inner, W)


def window_rect():
    px0 = BORDER + POCKET_CLR
    py0 = BORDER + POCKET_CLR
    cover = WINDOW_OVERLAP
    return (px0 + DEAD_SIDE + cover, py0 + DEAD_S + cover,
            px0 + PANEL_W - DEAD_SIDE - cover, py0 + PANEL_H - DEAD_N - cover)


def make_bezel():
    t = FACE_T + POCKET_D
    m = box(0, 0, -t, W, H, 0)
    # Pocket for the glass.
    m -= box(BORDER - POCKET_EXTRA_X, BORDER, -POCKET_D,
             W - BORDER + POCKET_EXTRA_X, H - BORDER, 1)
    # Room for the ribbon to turn back round the bottom edge of the glass.
    m -= box(RIBBON_X - 10, WALL, -POCKET_D, RIBBON_X + 10, BORDER + 1, 1)
    # Window, with a bevel opening towards the viewer.
    x0, y0, x1, y1 = window_rect()
    m -= box(x0, y0, -t - 1, x1, y1, 1)
    ww, wh = x1 - x0, y1 - y0
    bevel = CrossSection.square((ww + 2 * BEVEL, wh + 2 * BEVEL), True).extrude(
        BEVEL, 0, 0.0, (ww / (ww + 2 * BEVEL), wh / (wh + 2 * BEVEL)))
    m -= bevel.translate(((x0 + x1) / 2, (y0 + y1) / 2, -t))
    for x, y in corners():
        m -= cyl(x, y, -t - 1, 1, SCREW_CLEAR_D)
    return m ^ outline(-t, 0)


def make_body():
    m = box(0, 0, 0, W, H, D) - box(WALL, WALL, FLOOR, W - WALL, H - WALL, D + 1)

    # Corner posts for the screws.
    for x, y in corners():
        px = 0 if x < W / 2 else W - 9
        py = 0 if y < H / 2 else H - 9
        m += box(px, py, 0, px + 9, py + 9, D)

    # Cell bays: a solid block each side, then the two channels cut out.
    for side in (0, 1):
        bx0, bx1 = side_block_x(side)
        m += box(bx0, BAY_Y0 - BAY_END_WALL, 0, bx1, BAY_Y1 + BAY_END_WALL, D)
    for side in (0, 1):
        for i in (0, 1):
            x0 = bay_x0(side, i)
            xc = x0 + BAY_W / 2
            m -= box(x0, BAY_Y0, FLOOR, x0 + BAY_W, BAY_Y1, D + 1)
            for ya, yb in ((BAY_Y0 - TERM_RECESS, BAY_Y0 + 0.01),
                           (BAY_Y1 - 0.01, BAY_Y1 + TERM_RECESS)):
                # Terminal well: slides in from the open rear, sits on a
                # ledge so its centre is on the cell's axis.
                hw = (TERM_W + TERM_CLR) / 2
                m -= box(xc - hw, ya, CELL_Z - TERM_H / 2 - 0.2, xc + hw, yb, D + 1)
            # Let the solder tail and its wire out over each end wall.
            m -= box(xc - 2.5, BAY_Y0 - BAY_END_WALL - 1, D - 5, xc + 2.5, BAY_Y0, D + 1)
            m -= box(xc - 2.5, BAY_Y1, D - 5, xc + 2.5, BAY_Y1 + BAY_END_WALL + 1, D + 1)
        # Thumb notch through the inner wall and the wall between the cells.
        bx0, bx1 = side_block_x(side)
        nx0, nx1 = ((WALL + BAY_W - 1, bx1 + 1) if side == 0
                    else (bx0 - 1, W - WALL - BAY_W + 1))
        m -= box(nx0, H / 2 - 11, CELL_Z, nx1, H / 2 + 11, D + 1)

    # Hanging block under the top wall: a slot for the wall screw's shank
    # with a tapered chamber behind it for the head. The taper is 45 deg,
    # so it prints without support and suits a countersunk head.
    cx = W / 2
    hy1 = H - WALL
    hy0 = hy1 - HANG_H
    m += box(cx - HANG_W / 2, hy0, 0, cx + HANG_W / 2, hy1 + 1, D)
    slot_top = hy0 + 11
    m -= box(cx - HANG_SLOT_W / 2, hy0 - 1, D - HANG_LIP - 0.01,
             cx + HANG_SLOT_W / 2, slot_top, D + 1)
    taper = (HANG_HEAD_W - HANG_SLOT_W) / 2
    z_lip = D - HANG_LIP
    m -= prism_along_y([(cx - HANG_HEAD_W / 2, z_lip - taper - 2.5),
                        (cx + HANG_HEAD_W / 2, z_lip - taper - 2.5),
                        (cx + HANG_HEAD_W / 2, z_lip - taper),
                        (cx + HANG_SLOT_W / 2, z_lip),
                        (cx - HANG_SLOT_W / 2, z_lip),
                        (cx - HANG_HEAD_W / 2, z_lip - taper)], hy0 - 1, slot_top)

    # Charger: a pad under the socket end (the wire pads overhang it, so
    # solder blobs underneath are clear), rails each side and an end stop.
    hw = CHG_W / 2 + 0.25
    pad_top = FLOOR + CHG_PAD
    m += box(CHG_X - hw, WALL, FLOOR, CHG_X + hw, WALL + 20, pad_top)
    rail_top = pad_top + 3.0
    m += box(CHG_X - hw - 1.2, WALL, FLOOR, CHG_X - hw, WALL + CHG_L + 0.3, rail_top)
    m += box(CHG_X + hw, WALL, FLOOR, CHG_X + hw + 1.2, WALL + CHG_L + 0.3, rail_top)
    m += box(CHG_X - hw - 1.2, WALL + CHG_L + 0.3, FLOOR,
             CHG_X + hw + 1.2, WALL + CHG_L + 1.5, rail_top)
    m -= box(CHG_X - 4, WALL + CHG_L, pad_top, CHG_X + 4, WALL + CHG_L + 2, rail_top + 1)
    # Socket opening, and outside it a recess for the plug's moulded body.
    uz = pad_top + CHG_PCB_T + USB_SOCKET_H / 2
    m -= box(CHG_X - USB_RECESS_W / 2, -1, uz - USB_RECESS_H / 2,
             CHG_X + USB_RECESS_W / 2, WALL - USB_WEB, uz + USB_RECESS_H / 2)
    m -= box(CHG_X - USB_SOCKET_W / 2 - 0.3, -1, uz - USB_SOCKET_H / 2 - 0.3,
             CHG_X + USB_SOCKET_W / 2 + 0.3, WALL + 1, uz + USB_SOCKET_H / 2 + 0.3)

    for x, y in tie_sites():
        m += tie_staple(x, y)

    # Ribbon passes from the glass, round its bottom edge, into the body.
    m -= box(RIBBON_X - 10, WALL, -1, RIBBON_X + 10, BORDER + 0.5, FLOOR + 0.01)

    # Step round the rear for the cover.
    ring = box(-1, -1, D - STEP_DEPTH, W + 1, H + 1, D + 1) \
        - box(STEP, STEP, D - STEP_DEPTH - 1, W - STEP, H - STEP, D + 2)
    m -= ring
    # Slot for the battery disconnect lead, out through the bottom.
    m -= box(PIGTAIL_X - PIGTAIL_W / 2, -1, D - 6, PIGTAIL_X + PIGTAIL_W / 2, WALL + 1, D + 1)

    for x, y in corners():
        m -= cyl(x, y, -1, SCREW_PILOT_DEPTH, SCREW_PILOT_D)
        m -= cyl(x, y, D - COVER_PILOT_DEPTH, D + 1, SCREW_PILOT_D)
    return m ^ outline(0, D)


def make_cover():
    m = box(0, 0, D, W, H, D + COVER_T)
    m += box(0, 0, D - SKIRT_D, W, H, D) \
        - box(SKIRT_T, SKIRT_T, D - SKIRT_D - 1, W - SKIRT_T, H - SKIRT_T, D + 0.01)
    # Opening so the wall screw reaches the hanging block in the body.
    # (The clock hangs from the body, never from the cover.)
    cx = W / 2
    hy0 = H - WALL - HANG_H
    m -= box(cx - 6.5, hy0 - 14, D - 0.01, cx + 6.5, hy0 + 11.5, D + COVER_T + 1)
    # Vent slots over the charger.
    for i in range(5):
        x = CHG_X + (i - 2) * 3.6
        m -= box(x - 0.8, 8, D - 0.01, x + 0.8, 24, D + COVER_T + 1)
    # Disconnect lead.
    m -= box(PIGTAIL_X - PIGTAIL_W / 2, -1, D - SKIRT_D - 1,
             PIGTAIL_X + PIGTAIL_W / 2, SKIRT_T + 0.01, D)
    # Corner screws. The cone opens towards the print bed, so it needs no
    # support; only a thin ring is left under the head, which is why the
    # head bears on the cone and not on that ring.
    top = D + COVER_T
    for x, y in corners():
        m -= cyl(x, y, D - 1, top + 1, SCREW_CLEAR_D)
        m -= Manifold.cylinder(CSK_DEPTH + 1, SCREW_CLEAR_D / 2,
                               CSK_HEAD_D / 2 + 1, 48) \
            .translate((x, y, top - CSK_DEPTH))
    return m ^ outline(D - SKIRT_D, D + COVER_T)


def stand_ins():
    """The bought parts, for interference checks only."""
    parts = {}
    px0 = BORDER + POCKET_CLR
    parts["glass"] = box(px0, px0, -PANEL_T, px0 + PANEL_W, px0 + PANEL_H, 0)
    for side in (0, 1):
        for i in (0, 1):
            xc = bay_x0(side, i) + BAY_W / 2
            y0 = BAY_Y0 + BUTTON_H + TERM_T
            c = Manifold.cylinder(CELL_L, CELL_D / 2, CELL_D / 2, 64) \
                .rotate((-90, 0, 0)).translate((xc, y0, CELL_Z))
            parts[f"cell_{side}{i}"] = c
    pad_top = FLOOR + CHG_PAD
    parts["charger"] = box(CHG_X - CHG_W / 2, WALL, pad_top,
                           CHG_X + CHG_W / 2, WALL + CHG_L, pad_top + CHG_PCB_T)
    return parts


def to_trimesh(m):
    mesh = m.to_mesh()
    return trimesh.Trimesh(vertices=np.asarray(mesh.vert_properties)[:, :3],
                           faces=np.asarray(mesh.tri_verts), process=True)


def main():
    out = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).parent / "out"
    out.mkdir(parents=True, exist_ok=True)
    bezel, body, cover = make_bezel(), make_body(), make_cover()

    print(f"outside {W:.1f} x {H:.1f}, depth "
          f"{FACE_T + POCKET_D + D + COVER_T:.1f} mm")
    x0, y0, x1, y1 = window_rect()
    print(f"window {x1 - x0:.1f} x {y1 - y0:.1f}")
    room = BAY_L + 2 * TERM_RECESS - 2 * TERM_T - BUTTON_H
    for cell in (65.0, 66.0):
        print(f"spring length with a {cell:.0f} mm cell: {room - cell:.1f} "
              f"(free {SPRING_FREE}, solid {SPRING_SOLID})")
    print(f"ribbon centre {RIBBON_X:.2f} from the left seen from the back "
          f"(case centre {W / 2:.2f})")
    bx = side_block_x(0)[1]
    print(f"open middle {W - 2 * bx:.1f} wide x {H - 2 * WALL:.1f} tall x {BAY_DEPTH:.1f} deep")

    parts = {"bezel": bezel, "body": body, "cover": cover}
    ok = True
    for name, m in parts.items():
        t = to_trimesh(m)
        print(f"{name}: volume {m.volume() / 1000:.1f} cm3, watertight "
              f"{t.is_watertight}, pieces {len(m.decompose())}")
        ok &= t.is_watertight and len(m.decompose()) == 1
    pairs = [("bezel", "body"), ("body", "cover"), ("bezel", "cover")]
    for a, b in pairs:
        v = (parts[a] ^ parts[b]).volume()
        print(f"overlap {a}/{b}: {v:.3f} mm3")
        ok &= v < 0.01
    for sname, s in stand_ins().items():
        for name, m in parts.items():
            v = (m ^ s).volume()
            if v > 0.01:
                print(f"CLASH {sname} with {name}: {v:.2f} mm3")
                ok = False
    print("checks passed" if ok else "CHECKS FAILED")

    # Each part is written lying as it prints.
    flat = {
        "bezel": bezel.rotate((0, 180, 0)).translate((W, 0, 0)),          # face down
        "body": body,                                                    # front down
        "cover": cover.rotate((0, 180, 0)).translate((W, 0, D + COVER_T)),  # back down
    }
    for name, m in flat.items():
        t = to_trimesh(m)
        lo = t.bounds[0]
        assert abs(lo[2]) < 1e-6, (name, lo)
        t.export(out / f"case75_{name}.stl")
    asm = trimesh.util.concatenate([to_trimesh(m) for m in parts.values()])
    asm.export(out / "case75_assembled.stl")
    print(f"wrote {out}")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
