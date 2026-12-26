#!/usr/bin/env python3
"""Draws the three-board AirWatch printed circuit board (rev B) and writes the
files a board maker takes.

    pip install matplotlib shapely pillow
    python3 pcb/pcb_gen.py OUTFOLDER            # e.g. pcb/airwatch3_rev_c
    python3 pcb/pcb_gen.py --compare pcb/airwatch3_rev_b/gerbers

The first form writes OUTFOLDER/gerbers/ (8 files), a zip of them to upload,
and a picture of each side. The second writes nothing: it draws the board in
memory and says whether every layer matches the Gerbers in that folder.

The script that first drew rev B was lost. This one was rebuilt from rev B's
Gerbers, and with nothing changed it draws the same board: --compare is the
proof. To correct the board, edit PARTS, TRACKS and LABELS below, raise REV,
and write to a new folder. Everything else (ground fill, stitching vias, solder
mask, drills) follows. Before writing, the script checks that every net is
joined up and that no two nets come closer than CLEAR_MIN; it writes nothing if
that fails. pcb/check_netlist.py then checks the result independently.

Positions are perfboard holes, as in docs/perfboard_gen.py: (column, row), 2.54
mm apart, seen from the top, column 1 on the left, row 1 at the back edge (the
USB side). Fractions are fine: (7.75, 2.5) is between holes. Sizes are in mm.
"""
import argparse
import io
import math
import os
import re
import sys
import zipfile

import matplotlib
from matplotlib.font_manager import FontProperties
from matplotlib.textpath import TextPath
from PIL import Image, ImageDraw
from shapely import affinity
from shapely.geometry import LineString, Point, Polygon, box
from shapely.ops import unary_union

NAME = "airwatch3"
REV = "B"

# ---------------- sizes (mm) ----------------
PITCH = 2.54
BOARD_W, BOARD_H, CORNER = 90.1, 70.1, 1.0
X0, Y0 = 6.95, 66.8              # hole (1, 1), from the board's bottom-left corner
FILL_X, FILL_Y = 3.0, 1.0        # ground fill stops this far from the side / front and back edges
PAD, PAD_DRILL = 1.6, 1.0        # XIAO and part holes
CONN, CONN_DRILL = 2.6, 1.4      # connector holes
VIA, VIA_DRILL = 0.8, 0.4
MASK_GROW = 0.1                  # solder mask opening is this much wider than the pad
CLEAR = 0.305                    # ground fill to any other net
HOLE_GAP = 0.25                  # smallest wall allowed between two holes
CLEAR_MIN = 0.2                  # smallest gap allowed between two nets' own copper
THERMAL_GAP, SPOKE = 0.3, 0.7    # a ground pad's ring gap, and the four spokes across it
FILL_MIN = 0.25                  # the fill has no neck thinner than this
STITCH_GAP = 5.0                 # ground vias are at least this far apart
STITCH_EDGE = 3.0                # this far inside the fill's edge
STITCH_ROOM = 0.1                # with this much fill around them

LEFT = ["D0", "D1", "D2", "D3", "D4", "D5", "D6"]
RIGHT = ["5V", "GND", "3V3", "D10", "D9", "D8", "D7"]


def xy(hole):
    """(column, row) to mm from the bottom-left corner."""
    return round(X0 + (hole[0] - 1) * PITCH, 6), round(Y0 - (hole[1] - 1) * PITCH, 6)


# ---------------- parts: every pad, its hole and its net ----------------
def xiao(col, nets):
    pins = {n: (col, 2 + i) for i, n in enumerate(LEFT)}
    pins.update({n: (col + 6, 2 + i) for i, n in enumerate(RIGHT)})
    return [(n, pins[n], nets.get(n)) for n in LEFT + RIGHT]


# part: (pad size, drill, [(pin, hole, net), ...]). Net None: the pad joins nothing.
PARTS = {
    "BT":   (PAD, PAD_DRILL, xiao(4, {"5V": "5V_BT", "GND": "GND", "D7": "BT_RX", "D6": "BT_TX"})),
    "MAIN": (PAD, PAD_DRILL, xiao(13, {
        "5V": "5V", "GND": "GND", "3V3": "3V3", "D0": "TO_BT", "D10": "FROM_BT", "D8": "TO_C5",
        "D9": "FROM_C5", "D1": "BUTTON", "D2": "BUZZ", "D3": "LED", "D4": "SDA", "D5": "SCL",
        "D7": "GPS_TX"})),
    "C5M":  (PAD, PAD_DRILL, xiao(22, {"5V": "5V_C5", "GND": "GND", "D7": "C5_RX", "D6": "C5_TX"})),
    # connectors: LED, button, screen, buzzer, GPS
    "J3": (CONN, CONN_DRILL, [("DIN", (2, 24), "LED_DIN"), ("5V", (4, 24), "5V_LED"), ("GND", (6, 24), "GND")]),
    "J5": (CONN, CONN_DRILL, [("SW", (8, 24), "BUTTON"), ("GND", (10, 24), "GND")]),
    "J2": (CONN, CONN_DRILL, [("GND", (12, 15), "GND"), ("3V3", (14, 15), "3V3"),
                              ("SCL", (16, 15), "SCL"), ("SDA", (18, 15), "SDA")]),
    "J4": (CONN, CONN_DRILL, [("+", (23, 24), "5V"), ("-", (25, 24), "BUZZ_LOW")]),
    "G1": (PAD, PAD_DRILL, [("VCC", (20, 17), "3V3"), ("GND", (21, 17), "GND"), ("TX", (22, 17), "GPS_TX"),
                            ("RX", (23, 17), None), ("PPS", (24, 17), None)]),
    "C1": (PAD, PAD_DRILL, [("+", (6, 10), "5V"), ("-", (6, 11), "GND")]),
    # diodes: A anode, K cathode (the end with the bar)
    "D1": (PAD, PAD_DRILL, [("A", (11.5, 8), "5V"), ("K", (11.5, 4), "5V_BT")]),
    "D2": (PAD, PAD_DRILL, [("A", (29.5, 8), "5V"), ("K", (29.5, 4), "5V_C5")]),
    "D3": (PAD, PAD_DRILL, [("A", (26, 21), "BUZZ_LOW"), ("K", (23, 21), "5V")]),
    "D4": (PAD, PAD_DRILL, [("A", (4, 17), "5V"), ("K", (4, 20), "5V_LED")]),
    "R1": (PAD, PAD_DRILL, [("1", (15, 5), "LED"), ("2", (15, 8), "LED_DIN")]),
    "R2": (PAD, PAD_DRILL, [("1", (17, 5), "TO_C5"), ("2", (17, 8), "C5_RX")]),
    "R3": (PAD, PAD_DRILL, [("1", (24, 8), "C5_TX"), ("2", (24, 5), "FROM_C5")]),
    "R4": (PAD, PAD_DRILL, [("1", (16, 5), "TO_BT"), ("2", (16, 8), "BT_RX")]),
    "R5": (PAD, PAD_DRILL, [("1", (6, 8), "BT_TX"), ("2", (6, 5), "FROM_BT")]),
    "R6": (PAD, PAD_DRILL, [("1", (28, 17), "BUZZ"), ("2", (28, 20), "BASE")]),
    "R7": (PAD, PAD_DRILL, [("1", (30, 20), "BASE"), ("2", (30, 23), "GND")]),
    "Q1": (PAD, PAD_DRILL, [("C", (27, 23), "BUZZ_LOW"), ("B", (28, 23), "BASE"), ("E", (29, 23), "GND")]),
    "C2": (PAD, PAD_DRILL, [("1", (7.75, 2.5), "5V_BT"), ("2", (7.75, 3.5), "GND")]),
    "C3": (PAD, PAD_DRILL, [("1", (16.75, 2.5), "5V"), ("2", (16.75, 3.5), "GND")]),
    "C4": (PAD, PAD_DRILL, [("1", (25.75, 2.5), "5V_C5"), ("2", (25.75, 3.5), "GND")]),
    "C5": (PAD, PAD_DRILL, [("1", (10, 14.5), "3V3"), ("2", (10, 15.5), "GND")]),
    "C6": (PAD, PAD_DRILL, [("1", (20, 15.5), "3V3"), ("2", (21, 15.5), "GND")]),
}

# ---------------- copper tracks: (net, side, width, corners) ----------------
# T = top, B = bottom. GND has none: the fill on both sides joins it. A via is
# made wherever a net's top and bottom tracks end at the same point, away from a pad.
TRACKS = [
    ("5V", "T", 2.0, [(4, 10), (29.5, 10)]),                                       # the 5V rail
    ("5V", "T", 1.5, [(19, 2), (20, 2), (20, 10)]),                                # main 5V to the rail
    ("5V", "T", 1.5, [(11.5, 8), (11.5, 10)]),
    ("5V", "T", 1.5, [(29.5, 8), (29.5, 10)]),
    ("5V_BT", "T", 1.5, [(11.5, 4), (11.5, 2.5), (11, 2), (10, 2)]),
    ("5V_BT", "T", 0.8, [(10, 2), (8.25, 2), (7.75, 2.5)]),
    ("5V_C5", "T", 1.5, [(29.5, 4), (29.5, 2.5), (29, 2), (28, 2)]),
    ("5V_C5", "T", 0.8, [(28, 2), (26.25, 2), (25.75, 2.5)]),
    ("5V", "T", 0.8, [(19, 2), (17.25, 2), (16.75, 2.5)]),
    ("5V", "T", 0.8, [(4, 10), (4, 17)]),
    ("5V_LED", "T", 0.8, [(4, 20), (4, 24)]),
    ("5V", "T", 0.8, [(25.5, 10), (25.5, 18.5), (23, 21), (23, 24)]),
    ("BT_RX", "T", 0.3, [(10, 8), (10.5, 7.5), (15.5, 7.5), (16, 8)]),
    ("FROM_BT", "T", 0.3, [(19, 5), (18.5, 5.5), (6.5, 5.5), (6, 5)]),
    ("TO_BT", "T", 0.3, [(13, 2), (16, 5)]),
    ("SDA", "T", 0.3, [(13, 6), (14.75, 6), (16.5, 7.75), (16.5, 9.25)]),
    ("SDA", "B", 0.3, [(16.5, 9.25), (16.5, 10.75)]),
    ("SDA", "T", 0.3, [(16.5, 10.75), (16.5, 13.5), (18, 15)]),
    ("3V3", "T", 0.5, [(19, 4), (19, 4.25), (18.25, 5)]),
    ("3V3", "B", 0.5, [(18.25, 5), (18.25, 6)]),
    ("3V3", "T", 0.5, [(18.25, 6), (18.25, 9.25)]),
    ("3V3", "B", 0.5, [(18.25, 9.25), (18.25, 10.75)]),
    ("3V3", "T", 0.5, [(18.25, 10.75), (18.25, 13.75), (20, 15.5)]),
    ("3V3", "T", 0.5, [(20, 15.5), (20, 17)]),
    ("3V3", "T", 0.5, [(19.5, 15), (18.75, 15.75), (14.75, 15.75), (14, 15)]),
    ("3V3", "T", 0.5, [(14, 15), (13.25, 14.25), (10.25, 14.25), (10, 14.5)]),
    ("FROM_C5", "B", 0.3, [(19, 6), (20.75, 6)]),
    ("FROM_C5", "T", 0.3, [(20.75, 6), (21.25, 5.5), (23.5, 5.5), (24, 5)]),
    ("BUTTON", "T", 0.3, [(13, 3), (13, 3.25), (11.75, 4.5), (5.75, 4.5), (4.5, 5.75), (4.5, 8.5),
                          (3.25, 9.75), (3.25, 18.5), (8, 23.25), (8, 24)]),
    ("LED_DIN", "T", 0.3, [(2, 24), (2.75, 24.75), (8.25, 24.75), (9.5, 23.5), (9.5, 14.25), (13, 10.75)]),
    ("LED_DIN", "B", 0.3, [(13, 10.75), (13, 9.25)]),
    ("LED_DIN", "T", 0.3, [(13, 9.25), (13.75, 9.25), (15, 8)]),
    ("BT_TX", "B", 0.3, [(4, 8), (5, 8)]),
    ("BT_TX", "T", 0.3, [(5, 8), (6, 8)]),
    ("C5_TX", "T", 0.3, [(22, 8), (24, 8)]),
    ("SCL", "B", 0.3, [(13, 7), (13.5, 7.5), (13.5, 10.75)]),
    ("SCL", "T", 0.3, [(13.5, 10.75), (13.5, 12.5), (16, 15)]),
    ("BASE", "T", 0.3, [(28, 20), (30, 20)]),
    ("BASE", "T", 0.3, [(28, 20), (28, 23)]),
    ("C5_RX", "T", 0.3, [(28, 8), (27.5, 8.5), (20.75, 8.5)]),
    ("C5_RX", "B", 0.3, [(20.75, 8.5), (17.75, 8.5)]),
    ("C5_RX", "T", 0.3, [(17.75, 8.5), (17.25, 8), (17, 8)]),
    ("LED", "T", 0.3, [(13, 5), (15, 5)]),
    ("TO_C5", "T", 0.3, [(19, 7), (19.5, 6.5), (19.5, 3.75), (19.25, 3.5), (18.5, 3.5), (17, 5)]),
    ("GPS_TX", "T", 0.3, [(19, 8), (19, 9.25)]),
    ("GPS_TX", "B", 0.3, [(19, 9.25), (19, 10.75)]),
    ("GPS_TX", "T", 0.3, [(19, 10.75), (22, 13.75), (22, 17)]),
    ("BUZZ_LOW", "T", 0.3, [(25, 24), (26, 24), (27, 23)]),
    ("BUZZ_LOW", "T", 0.3, [(27, 23), (27, 22), (26, 21)]),
    ("BUZZ", "T", 0.3, [(13, 4), (14.5, 4)]),
    ("BUZZ", "B", 0.3, [(14.5, 4), (15, 3.5)]),
    ("BUZZ", "T", 0.3, [(15, 3.5), (17, 1.5), (22.75, 1.5), (27.75, 6.5), (28.75, 6.5), (30.25, 8),
                        (30.25, 14.75), (28, 17)]),
]

# ---------------- silkscreen ----------------
FONT = FontProperties(fname=os.path.join(matplotlib.get_data_path(), "fonts/ttf/DejaVuSans-Bold.ttf"))
CAP = 0.729                      # capital height of that font at size 1
SILK_PAD_GAP = 0.2               # outlines stop this far from a pad


def text(s, x, y, h, at="center", rot=0, mirror=False):
    """Text whose capitals are h mm tall and centred on y; its ink starts, centres or
    ends on x. rot=1 turns it to read upwards. mirror=True is for the bottom side."""
    shape = Polygon()
    for ring in TextPath((0, 0), s, size=h / CAP, prop=FONT).to_polygons():
        shape = shape.symmetric_difference(Polygon(ring))
    if mirror:
        shape = affinity.scale(shape, -1, 1, origin=(0, 0))
    left, _, right, _ = shape.bounds
    shape = affinity.translate(shape, {"left": -left, "center": -(left + right) / 2, "right": -right}[at], -h / 2)
    if rot:
        shape = affinity.rotate(shape, 90, origin=(0, 0))
    return affinity.translate(shape, x, y)


def frame(x, y, w, h, line):
    """A rectangle's outline, centred on (x, y); w and h are to the middle of the line."""
    return (box(x - (w + line) / 2, y - (h + line) / 2, x + (w + line) / 2, y + (h + line) / 2)
            .difference(box(x - (w - line) / 2, y - (h - line) / 2, x + (w - line) / 2, y + (h - line) / 2)))


def middle(part):
    points = [xy(hole) for _, hole, _ in PARTS[part][2]]
    xs, ys = [p[0] for p in points], [p[1] for p in points]
    return (min(xs) + max(xs)) / 2, (min(ys) + max(ys)) / 2


def silkscreen():
    """{"T": shapes, "B": shapes}. Labels follow their part when it moves."""
    top, bottom = [], []

    def both(*a, **kw):
        top.append(text(*a, **kw))
        bottom.append(text(*a, mirror=True, **kw))

    for part, name, chip, role in (("BT", "BT", "S3/C3/C6", "Bluetooth"),
                                   ("MAIN", "MAIN", "XIAO S3", "USB POWER HERE"),
                                   ("C5M", "C5", "XIAO C5", "5 GHz Wi-Fi")):
        x, y = middle(part)
        top += [frame(x, y, 17.8, 21, 0.2), frame(x, y + 10, 9, 4, 0.15), text("USB-C", x, y + 9.2, 1.1),
                text(chip, x - 2.1, y + 3.7, 0.8), text(role, x, y - 9.24, 1.0)]
        both(name, x - 1.9, y + 5.2, 1.1)
        for pin, hole, _ in PARTS[part][2]:
            px, py = xy(hole)
            if pin in LEFT:
                both(pin, px + 1.15, py, 0.9, at="left")
            else:
                both(pin, px - 1.15, py, 0.9, at="right")

    for part, title in (("J3", "LED"), ("J5", "BUTTON"), ("J2", "SCREEN"), ("J4", "BUZZER")):
        x, y = middle(part)
        top += [frame(x, y, 2 * PITCH * len(PARTS[part][2]), 7, 0.2), text(f"{part} {title}", x, y + 4.9, 1.2)]
        bottom.append(text(part, x, y + 4.9, 1.2, mirror=True))
        for pin, hole, _ in PARTS[part][2]:
            both(pin, xy(hole)[0], y - 4.6, 1.2)

    x, y = middle("G1")
    top += [frame(x, y, 5 * PITCH, PITCH, 0.2), frame(x, y + 6.67, 13, 16, 0.15),
            text("GPS MODULE", x, y + 11.5, 1.1), text("shield side up", x, y + 9.3, 0.9),
            text("G1 GPS", x, y - 5.1, 1.2)]
    bottom.append(text("G1", x, y - 5.1, 1.2, mirror=True))
    for i, (pin, hole, _) in enumerate(PARTS["G1"][2]):
        both(pin, xy(hole)[0], y - (3.4 if i % 2 else 2.1), 0.9)        # two rows, so they fit

    x, y = middle("C1")                                                  # lies flat, legs to the left
    top += [frame(x + 8.15, y, 12.5, 8, 0.2), text("C1 470uF", x + 8.2, y, 1.2)]
    for pin, hole, _ in PARTS["C1"][2]:
        px, py = xy(hole)
        top.append(text(pin, px - 1.9, py, 1.4))
        bottom.append(text(f"C1 {pin}", px + 1.4, py, 1.0, at="left", mirror=True))

    for part, length, width in (("D1", 5.6, 2.8), ("D2", 5.6, 2.8), ("D3", 4.6, 2.1), ("D4", 4.6, 2.1)):
        x, y = middle(part)
        kx, ky = next(xy(hole) for pin, hole, _ in PARTS[part][2] if pin == "K")
        upright = abs(kx - x) < 0.01
        way = math.copysign(1, ky - y if upright else kx - x)            # towards the cathode
        shift = way * (length / 2 - 0.9)
        if upright:
            top += [frame(x, y, width, length, 0.15), box(x - width / 2, y + shift - 0.25, x + width / 2, y + shift + 0.25),
                    text(part, x, y - way * 0.4, 0.9, rot=1)]
        else:
            top += [frame(x, y, length, width, 0.15), box(x + shift - 0.25, y - width / 2, x + shift + 0.25, y + width / 2),
                    text(part, x - way * 0.4, y, 0.9)]

    for part, value in (("R1", "330"), ("R2", "470"), ("R3", "470"), ("R4", "470"), ("R5", "470"),
                        ("R6", "1k"), ("R7", "10k")):
        x, y = middle(part)
        top += [frame(x, y, 2.2, 5.5, 0.15), text(f"{part} {value}", x, y, 0.8, rot=1)]

    for part, flat, dx, dy in (("C2", 0, 0, -3.2), ("C3", 0, 0, -3.2), ("C4", 0, 0, -3.2),
                               ("C5", 0, -2.2, 0), ("C6", 1, 3.6, 0)):
        x, y = middle(part)
        top += [frame(x, y, 4.8 if flat else 2.2, 2.2 if flat else 4.8, 0.15), text(part, x + dx, y + dy, 0.8)]

    x, y = middle("Q1")                                                  # TO-92, flat side to the back
    body = Point(x, y).buffer(2.5, quad_segs=32).intersection(box(x - 3, y - 3, x + 3, y + 1.6))
    top += [body.exterior.buffer(0.1), text("Q1", x, y - 3.4, 0.9)]

    both(f"AirWatch 3-board  rev {REV}", 46, 18, 1.4)
    top.append(text("USB power: MAIN only", 46, 15.4, 1.2))

    pads = unary_union([Point(p[:2]).buffer(p[2] / 2, quad_segs=32) for p in all_pads()]).buffer(SILK_PAD_GAP)
    return {"T": polygons(unary_union(top).difference(pads)), "B": polygons(unary_union(bottom).difference(pads))}


# ---------------- copper ----------------
def polygons(shape):
    """Its polygons, largest first."""
    return sorted((g for g in getattr(shape, "geoms", [shape]) if g.geom_type == "Polygon" and not g.is_empty),
                  key=lambda g: -g.area)


def all_pads():
    """[(x, y, diameter, drill, net, name)]"""
    return [(*xy(hole), size, drill, net, f"{part}.{pin}")
            for part, (size, drill, pins) in PARTS.items() for pin, hole, net in pins]


def track_vias(pads):
    """[(x, y, net)]: where a net's top and bottom tracks meet away from a pad."""
    at_pad = {p[:2] for p in pads}
    ends = {}
    for net, side, _, path in TRACKS:
        for hole in (path[0], path[-1]):
            ends.setdefault((*xy(hole), net), set()).add(side)
    return [k for k, sides in ends.items() if len(sides) == 2 and k[:2] not in at_pad]


def disc(x, y, d):
    return Point(x, y).buffer(d / 2, quad_segs=32)


def net_copper(side, pads, vias):
    """{net: shape} of the pads, tracks and vias on one side, without the fill. A pad on no
    net is a net of its own."""
    shapes = {}
    for x, y, size, _, net, name in pads:
        shapes.setdefault(net or name, []).append(disc(x, y, size))
    for x, y, net in vias:
        shapes.setdefault(net, []).append(disc(x, y, VIA))
    for net, s, width, path in TRACKS:
        if s == side:
            shapes.setdefault(net, []).append(LineString([xy(h) for h in path]).buffer(width / 2))
    return {net: unary_union(v) for net, v in shapes.items()}


def ground_fill(pads, copper):
    """The fill before stray islands are dropped."""
    others = unary_union([shape for net, shape in copper.items() if net != "GND"])
    fill = box(FILL_X, FILL_Y, BOARD_W - FILL_X, BOARD_H - FILL_Y).difference(others.buffer(CLEAR, quad_segs=32))
    rings = []
    for x, y, size, _, net, _ in pads:
        if net == "GND":
            r = size / 2 + THERMAL_GAP + 1
            spokes = box(x - SPOKE / 2, y - r, x + SPOKE / 2, y + r).union(box(x - r, y - SPOKE / 2, x + r, y + SPOKE / 2))
            rings.append(disc(x, y, size + 2 * THERMAL_GAP).difference(spokes).difference(disc(x, y, size)))
    fill = fill.difference(unary_union(rings))
    return fill.buffer(-FILL_MIN / 2).buffer(FILL_MIN / 2 - 0.001).simplify(0.003)


def stitching(pads, vias, fills):
    """Ground vias wherever both fills have room, on the points between the holes."""
    room = fills["T"].intersection(fills["B"])
    edge = box(FILL_X, FILL_Y, BOARD_W - FILL_X, BOARD_H - FILL_Y).buffer(-STITCH_EDGE)
    out = []
    for col in range(0, 31):
        for row in range(0, 26):
            x, y = xy((col + 0.5, row + 0.5))
            if (edge.contains(Point(x, y)) and room.contains(disc(x, y, VIA + 2 * STITCH_ROOM))
                    and all(math.dist((x, y), v[:2]) >= STITCH_GAP for v in out)):
                out.append((x, y, "GND"))
    return out


class Board:
    def __init__(self):
        self.pads = all_pads()
        vias = track_vias(self.pads)
        self.copper = {side: net_copper(side, self.pads, vias) for side in "TB"}
        fills = {side: ground_fill(self.pads, self.copper[side]) for side in "TB"}
        stitches = stitching(self.pads, vias, fills)
        self.vias = vias + stitches
        # a piece of fill that no ground pad or via reaches is dropped
        ground = [Point(p[:2]) for p in stitches] + [Point(p[:2]) for p in self.pads if p[4] == "GND"]
        self.fill = {side: [g for g in polygons(f) if any(g.contains(p) for p in ground)] for side, f in fills.items()}
        for side in "TB":
            self.copper[side]["GND"] = unary_union([self.copper[side]["GND"], *self.fill[side],
                                                    *[disc(x, y, VIA) for x, y, _ in stitches]])
        self.silk = silkscreen()
        self.outline = box(CORNER, CORNER, BOARD_W - CORNER, BOARD_H - CORNER).buffer(CORNER, quad_segs=32)

    def problems(self):
        """What must be put right before this board can be ordered: opens, shorts, thin gaps."""
        bad = []
        for side, name in (("T", "top"), ("B", "bottom")):
            nets = list(self.copper[side].items())
            for i, (a, sa) in enumerate(nets):
                for b, sb in nets[i + 1:]:
                    gap = sa.distance(sb)
                    if gap < CLEAR_MIN:
                        bad.append(f"{name}: {a} and {b} " + ("touch" if gap == 0 else f"are only {gap:.2f} mm apart"))
                if not self.outline.buffer(-0.5).contains(sa):
                    bad.append(f"{name}: {a} is within 0.5 mm of the board's edge")
        joints = [(x, y, net) for x, y, _, _, net, _ in self.pads if net] + self.vias
        for net in sorted({j[2] for j in joints}):
            pieces = [(side, g) for side in "TB" for g in polygons(self.copper[side].get(net, Polygon()))]
            group = list(range(len(pieces)))
            for x, y, n in joints:
                if n == net:
                    here = {group[i] for i, (_, g) in enumerate(pieces) if g.intersects(Point(x, y))}
                    group = [min(here) if k in here else k for k in group]
            if len(set(group)) > 1:
                bad.append(f"{net} is in {len(set(group))} separate pieces")
        holes = [(x, y, drill) for x, y, _, drill, _, _ in self.pads] + [(x, y, VIA_DRILL) for x, y, _ in self.vias]
        for i, a in enumerate(holes):
            for b in holes[i + 1:]:
                if math.dist(a[:2], b[:2]) - (a[2] + b[2]) / 2 < HOLE_GAP:
                    bad.append(f"holes at {a[:2]} and {b[:2]} are too close")
        return bad

    def files(self):
        """{file name: contents}"""
        top, bottom = self._copper_file("T", "Copper,L1,Top"), self._copper_file("B", "Copper,L2,Bot")
        out = {"GTL": top, "GBL": bottom, "GTS": self._mask_file("Soldermask,Top"), "GBS": self._mask_file("Soldermask,Bot"),
               "GTO": gerber("Legend,Top", regions(self.silk["T"])), "GBO": gerber("Legend,Bot", regions(self.silk["B"])),
               "GKO": self._outline_file(), "DRL": self._drill_file()}
        return {f"{NAME}.{ext}": body for ext, body in out.items()}

    def _copper_file(self, side, function):
        tools = Tools()
        body = regions(self.fill[side]) + ["%LPD*%"]
        for net, s, width, path in TRACKS:
            if s == side:
                body += tools.use(width, "Conductor") + [point(xy(path[0]), 2)] + [point(xy(h), 1) for h in path[1:]]
        for x, y, size, *_ in self.pads:
            body += tools.use(size, "ComponentPad") + [point((x, y), 3)]
        for x, y, _ in self.vias:
            body += tools.use(VIA, "ViaPad") + [point((x, y), 3)]
        return gerber(function, body, tools)

    def _mask_file(self, function):
        tools, body = Tools(), ["%LPD*%"]
        for x, y, size, *_ in self.pads:                                 # vias stay covered
            body += tools.use(round(size + MASK_GROW, 3)) + [point((x, y), 3)]
        return gerber(function, body, tools, "Negative")

    def _outline_file(self):
        tools = Tools()
        corners = list(self.outline.exterior.coords)
        body = ["%LPD*%"] + tools.use(0.1, "Profile") + [point(corners[0], 2)] + [point(c, 1) for c in corners[1:]]
        return gerber("Profile,NP", body, tools)

    def _drill_file(self):
        holes = {}
        for x, y, _, drill, _, _ in self.pads:
            holes.setdefault(drill, []).append((x, y))
        for x, y, _ in self.vias:
            holes.setdefault(VIA_DRILL, []).append((x, y))
        sizes = sorted(holes)
        lines = ["M48", "; plated through holes", "; #@! TF.FileFunction,Plated,1,2,PTH", "FMAT,2", "METRIC"]
        lines += [f"T{i}C{d:.3f}" for i, d in enumerate(sizes, 1)] + ["%", "G90", "G05"]
        for i, d in enumerate(sizes, 1):
            lines += [f"T{i}"] + [f"X{x:.4f}Y{y:.4f}" for x, y in sorted(holes[d])]
        return "\n".join(lines + ["T0", "M30"]) + "\n"

    def picture(self, side):
        """The finished board as seen from that side, 20 pixels per mm."""
        px, soft = 20, 2                                                 # drawn at twice the size, then halved
        size = (round(BOARD_W * px * soft), round(BOARD_H * px * soft))
        image = Image.new("RGB", size, "white")

        def paint(shapes, colour):
            stencil = Image.new("L", size, 0)
            pen = ImageDraw.Draw(stencil)
            for g in shapes:
                for ring, value in [(g.exterior, 255)] + [(r, 0) for r in g.interiors]:
                    pen.polygon([(x * px * soft, (BOARD_H - y) * px * soft) for x, y in ring.coords], fill=value)
            image.paste(Image.new("RGB", size, colour), mask=stencil)

        paint([self.outline], "#0b5a34")
        paint(polygons(unary_union(list(self.copper[side].values()))), "#15804c")
        paint(self.silk[side], "white")
        paint([disc(x, y, d) for x, y, d, *_ in self.pads], "#d9b45b")
        paint([disc(x, y, d) for x, y, _, d, *_ in self.pads], "#222222")
        if side == "B":
            image = image.transpose(Image.Transpose.FLIP_LEFT_RIGHT)
        out = io.BytesIO()
        image.resize((size[0] // soft, size[1] // soft), Image.Resampling.LANCZOS).save(out, "PNG")
        return out.getvalue()


# ---------------- Gerber ----------------
def point(p, code):
    return f"X{round(p[0] * 1e6)}Y{round(p[1] * 1e6)}D0{code}*"


def regions(shapes):
    """Filled areas; a hole is drawn over its area in clear."""
    out = []
    for g in shapes:
        for ring, polarity in [(g.exterior, "D")] + [(r, "C") for r in g.interiors]:
            c = list(ring.coords)
            out += [f"%LP{polarity}*%", "G36*", point(c[0], 2)] + [point(p, 1) for p in c[1:]] + ["G37*"]
    return out


class Tools:
    """Round apertures, numbered from D10 as they are first used."""
    def __init__(self):
        self.known, self.now = {}, None

    def use(self, size, function=None):
        n = self.known.setdefault((size, function), 10 + len(self.known))
        change = [] if n == self.now else [f"D{n}*"]
        self.now = n
        return change


def gerber(function, body, tools=None, polarity="Positive"):
    head = ["%TF.GenerationSoftware,AirWatch,pcb_gen.py,1*%", "%TF.SameCoordinates,Original*%",
            f"%TF.FileFunction,{function}*%", f"%TF.FilePolarity,{polarity}*%", "%FSLAX46Y46*%", "%MOMM*%"]
    for (size, use), n in (tools.known if tools else {}).items():
        define = f"%ADD{n}C,{size:.4f}*%"
        head += [f"%TA.AperFunction,{use}*%", define, "%TD*%"] if use else [define]
    return "\n".join(head + ["G01*"] + body + ["M02*"]) + "\n"


def read_gerber(body):
    """The dark area of a Gerber made by this script or its lost predecessor."""
    sizes, filled, drawn, ring, path = {}, [], [], None, []
    size, dark = 0, True

    def finish():
        if len(path) > 1:
            drawn.append(LineString(path).buffer(size / 2))

    for line in body.splitlines():
        if m := re.match(r"%ADD(\d+)C,([\d.]+)", line):
            sizes[m[1]] = float(m[2])
        elif line.startswith("%LP"):
            dark = line[3] == "D"
        elif line == "G36*":
            ring = []
        elif line == "G37*":
            filled.append([ring, []]) if dark else filled[-1][1].append(ring)
            ring = None
        elif m := re.match(r"D(\d\d)\*", line):
            finish()
            path, size = [], sizes[m[1]]
        elif m := re.match(r"X(-?\d+)Y(-?\d+)D0([123])", line):
            p = (int(m[1]) / 1e6, int(m[2]) / 1e6)
            if ring is not None:
                ring.append(p)
            elif m[3] == "1":
                path.append(p)
            else:
                finish()
                path = [p]
                if m[3] == "3":
                    drawn.append(disc(*p, size))
                    path = []
    finish()
    return unary_union([Polygon(a, holes) for a, holes in filled] + drawn)


def read_drill(body):
    sizes, tool, holes = {}, None, set()
    for line in body.splitlines():
        if m := re.match(r"(T\d+)C([\d.]+)", line):
            sizes[m[1]] = float(m[2])
        elif re.fullmatch(r"T\d+", line):
            tool = line
        elif m := re.match(r"X([\d.]+)Y([\d.]+)", line):
            holes.add((float(m[1]), float(m[2]), sizes[tool]))
    return holes


def compare(files, folder, within=0.005):
    """Prints, layer by layer, whether `files` match the Gerbers in `folder`. Returns how many don't."""
    different = 0
    for name, body in files.items():
        with open(os.path.join(folder, name)) as f:
            other = f.read()
        if name.endswith("DRL"):
            ours, theirs = read_drill(body), read_drill(other)
            where = sorted(ours ^ theirs)
            verdict = f"{len(theirs)} holes" if not where else f"DIFFERENT at {where[:5]}"
        else:
            ours, theirs = read_gerber(body), read_gerber(other)
            where = polygons(ours.difference(theirs.buffer(within)).union(theirs.difference(ours.buffer(within))))
            spots = ", ".join(f"({g.centroid.x:.1f}, {g.centroid.y:.1f})" for g in where[:5])
            verdict = f"every edge within {within} mm" if not where else f"DIFFERENT in {len(where)} places, at {spots}"
        print(f"  {name}: {'same, ' if not where else ''}{verdict}")
        different += bool(where)
    return different


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("folder", help="where to write the board, or with --compare the Gerbers to compare with")
    ap.add_argument("--compare", action="store_true", help="write nothing; compare with the Gerbers in the folder")
    args = ap.parse_args()
    board = Board()
    bad = board.problems()
    for b in bad:
        print("PROBLEM:", b)
    files = board.files()
    if args.compare:
        return 1 if compare(files, args.folder) or bad else 0
    if bad:
        print("nothing written")
        return 1
    if os.path.exists(os.path.join(args.folder, "gerbers")):
        sys.exit(f"{args.folder} already holds a board: give a new folder, so that no revision is overwritten")
    os.makedirs(os.path.join(args.folder, "gerbers"))
    for name, body in files.items():
        with open(os.path.join(args.folder, "gerbers", name), "w", newline="\n") as f:
            f.write(body)
    archive = os.path.join(args.folder, f"{NAME}_rev_{REV.lower()}_gerbers.zip")
    with zipfile.ZipFile(archive, "w", zipfile.ZIP_DEFLATED) as z:
        for name, body in files.items():
            z.writestr(name, body)
    for side, name in (("T", "top.png"), ("B", "bottom_seen_from_below.png")):
        with open(os.path.join(args.folder, name), "wb") as f:
            f.write(board.picture(side))
    print(f"wrote {args.folder}: {len(board.pads)} pads, {len(board.vias)} vias")
    return 0


if __name__ == "__main__":
    sys.exit(main())
