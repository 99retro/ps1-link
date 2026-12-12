# PS1 Link case (YD-ESP32-S3 / "YD-ESP32-23 2022-V1.3") - runs INSIDE Blender (1 unit = 1 mm).
# The board, every clearance, the rails and the snap latch are those of the SC64 Link case
# (github.com/99retro/sc64-link, case/), which was printed and fitted; what changes is the lid's face.
#   VARIANT = "card"   a PlayStation memory card: a label with the whole logo, the arrow, the grip
#             "pad"    the pad's four buttons where the pad has them, as four caps with their symbols
#             "mark"   the logo's chain of four symbols alone, in a label
# Run by make_all.py, which sets VARIANT. Base = tray with dovetail rails, lid = flat plate that
# slides in from the USB end (logo printed face up). The logo's blocks come from tools/pixel_art.py.
# Axes: x across, y along (USB end face at y=0, antenna end at y=L), z up (z=0 = underside of the base).
import bpy, bmesh, json, math, os
from mathutils import Vector

HERE = globals().get("HERE") or os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "..", "docs", "case")        # what the project page hands out
VARIANT = globals().get("VARIANT", "card")
import sys; sys.path.insert(0, os.path.join(HERE, "..", "tools")); import pixel_art

# ---- board (see NOTES.md for where each number comes from) -----------------------------------
PCB_W, PCB_L, PCB_T = 27.94, 57.15, 1.6      # official drawing; the seller's photos agree (28 x 57.1)
ANT_OVER = 6.35                               # module overhang at the antenna end: 63.5 total (listing), 6.24 drawing, 6.4 photo
MOD_W, MOD_L, MOD_H = 18.0, 25.5, 3.1         # ESP32-S3-WROOM-1 datasheet
USB_X, USB_W, USB_D, USB_H = 5.93, 8.94, 7.35, 3.26   # socket centres +-5.93 from the centreline (drawing; photos 5.9..6.0)
USB_OUT = 0.3                                 # sockets stick out past the PCB edge (top-view photo)
LED_X, LED_Y = -5.15, 18.4                    # WS2812 centre: from the centreline (3V3/5Vin side), from the USB edge (photo)
TALLEST = 3.26                                # tallest part above the PCB (USB-C shell); nothing taller in the photos

# ---- case ----------------------------------------------------------------------------------
C_SIDE = 0.38        # PCB clearance per side (width)
C_FRONT = 0.5        # PCB front edge to the inside of the USB end wall
C_REAR = 0.4         # PCB rear edge to the stop posts
C_ANT = 1.1          # antenna tip to the inside of the end wall
WALL, FLOOR, LID_T = 2.0, 1.6, 2.0
GAP_UNDER = 1.6      # under the PCB (USB shell tabs / solder jumper)
GAP_OVER = 3.7       # PCB top to lid underside (TALLEST + 0.44)
R_USB, R_ANT = 2.0, 8.0          # plan corner radii (cartridge-like: big radius at the antenna end)
LEDGE_W = 1.8        # PCB support ledges along the long edges
DOVE = 0.6           # dovetail: 45 deg over 0.6 mm
C_LID = 0.10         # lid/rail clearance per side (v1 had 0.15: the printed lid rattled)
LID_FRONT = 3.0      # lid front edge (the 3 mm in front of it are the open bay for the plug overmoulds)
PLUG_W, PLUG_H = 13.0, 7.5       # allowance per USB-C plug overmould
LOGO_H = 1.0         # logo top above the lid top (v3: 0.6 -> 1.0, owner wants it to stand out)
# v3 look ("cartucho"): logo sits in a label recess; air vents over the antenna (lid end + both side walls)
LABEL = (-13.0, 13.0, 18.6, 57.2, 2.2)   # x0, x1, y0, y1, corner radius of the label recess
LABEL_D = 0.4        # recess depth (logo stands LOGO_H + LABEL_D off the recess floor)
VENT_LID = [59.0, 60.6, 62.2, 63.8]      # y of the lid vent slots (0.7 wide, x +-8.5, through)
VENT_SIDE = [46 + 2.0 * i for i in range(8)]   # y of the side wall vent slots (0.9 wide, z 1.6..7.6, through)
# snap latch (v2): v1 had a rigid 0.35 bump in a shallow V notch (16 deg ramps) -> it just slid out.
# Now each front corner of the lid is a flexible arm (slit open at the lid front edge) with a tooth:
# 45 deg retention face towards the USB end, 22 deg lead-in towards the antenna end.
ARM_L, ARM_W, SLIT = 14.0, 1.6, 0.8   # arm length from the lid front edge, arm width at the top face, slit width
ENGAGE = 0.6         # tooth depth past the rail face (arm deflects this much on the way in)
PRELOAD = 0.05       # notch retention face sits this far past the tooth: the arm pushes the lid home
TOOTH_Y = 4.5        # tooth root (retention side), y on the lid
T_RET, T_IN = 45, 22 # tooth face angles, deg
BUMP = ENGAGE + C_LID  # tooth height off the lid edge
LED_HOLE = 2.5       # light hole in the lid over the RGB LED

HW_IN = PCB_W / 2 + C_SIDE                    # cavity half width
HWO = HW_IN + WALL                            # outer half width
L = WALL + C_FRONT + PCB_L + ANT_OVER + C_ANT + WALL
Y_PCB0 = WALL + C_FRONT; Y_PCB1 = Y_PCB0 + PCB_L; Y_ANT = Y_PCB1 + ANT_OVER
Z_PCB0 = FLOOR + GAP_UNDER; Z_PCB1 = Z_PCB0 + PCB_T
ZC = Z_PCB1 + GAP_OVER                        # lid underside
ZTOP = ZC + LID_T
Z_USB = Z_PCB1 + USB_H / 2                    # socket centre height
SLOT_HW = USB_X + PLUG_W / 2
SLOT_Z0 = Z_USB - PLUG_H / 2
RAIL0 = WALL - 0.65                           # rail offset from the outside at ZC (0.65 mm shelf for the lid)
RAIL1 = RAIL0 + DOVE
NSEG = 24

# ---- helpers -------------------------------------------------------------------------------
col = bpy.data.collections.get("ps1_link_" + VARIANT)
if col:
    for o in list(col.objects): bpy.data.objects.remove(o, do_unlink=True)
else:
    col = bpy.data.collections.new("ps1_link_" + VARIANT); bpy.context.scene.collection.children.link(col)
bpy.context.scene.unit_settings.system = "METRIC"; bpy.context.scene.unit_settings.scale_length = 0.001
bpy.context.scene.unit_settings.length_unit = "MILLIMETERS"

def outline(off, ext=False):
    """Plan outline offset inwards by `off`. ext=True: runs out past the USB end (open end of the rails)."""
    y0 = (-6.0 if ext else 0.0) + off; y1 = L - off; hw = HWO - off
    r0 = max((0 if ext else R_USB) - off, 0.02); r1 = max(R_ANT - off, 0.02)
    pts = []
    for cx, cy, r, a0 in ((hw - r0, y0 + r0, r0, -90), (hw - r1, y1 - r1, r1, 0), (-(hw - r1), y1 - r1, r1, 90), (-(hw - r0), y0 + r0, r0, 180)):
        for i in range(NSEG + 1):
            a = math.radians(a0 + 90 * i / NSEG); pts.append((cx + r * math.cos(a), cy + r * math.sin(a)))
    return pts

def obj_from_bm(name, bm):
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
    me = bpy.data.meshes.new(name); bm.to_mesh(me); bm.free()
    o = bpy.data.objects.new(name, me); col.objects.link(o); return o

def loft(name, rings):
    """rings = [(z, pts)], same point count each -> closed solid."""
    bm = bmesh.new(); vs = [[bm.verts.new((x, y, z)) for x, y in pts] for z, pts in rings]
    n = len(vs[0]); bm.faces.new(reversed(vs[0])); bm.faces.new(vs[-1])
    for a, b in zip(vs, vs[1:]):
        for i in range(n): bm.faces.new((a[i], a[(i + 1) % n], b[(i + 1) % n], b[i]))
    return obj_from_bm(name, bm)

def prism(name, pts, z0, z1): return loft(name, [(z0, pts), (z1, pts)])
def box(name, x0, x1, y0, y1, z0, z1): return prism(name, [(x0, y0), (x1, y0), (x1, y1), (x0, y1)], z0, z1)

def boolean(a, b, op):
    m = a.modifiers.new("b", "BOOLEAN"); m.operation = op; m.object = b; m.solver = "EXACT"
    bpy.context.view_layer.update()
    me = bpy.data.meshes.new_from_object(a.evaluated_get(bpy.context.evaluated_depsgraph_get()))
    a.modifiers.remove(m); old = a.data; a.data = me; me.name = a.name
    bpy.data.meshes.remove(old); bpy.data.objects.remove(b, do_unlink=True)
    return a
cut = lambda a, b: boolean(a, b, "DIFFERENCE")
add = lambda a, b: boolean(a, b, "UNION")

def rrect(x0, x1, y0, y1, r, n=12):
    pts = []
    for cx, cy, a0 in ((x1 - r, y0 + r, -90), (x1 - r, y1 - r, 0), (x0 + r, y1 - r, 90), (x0 + r, y0 + r, 180)):
        for i in range(n + 1):
            a = math.radians(a0 + 90 * i / n); pts.append((cx + r * math.cos(a), cy + r * math.sin(a)))
    return pts

def mend(cells, taken=()):
    """Two blocks that meet only at a corner get a third (one no other colour holds): a solid must not hang by a point."""
    cells = set(cells); again = True
    while again:
        again = False
        for i, j in list(cells):
            for a, b in ((1, 1), (1, -1)):
                if (i + a, j + b) in cells and (i + a, j) not in cells and (i, j + b) not in cells:
                    for c in ((i + a, j), (i, j + b)):
                        if c not in taken:
                            cells.add(c); again = True; break
    return cells

def block_solid(name, cells, place, z0, z1):
    """Blocks of the logo's grid -> one closed solid; place maps a grid corner to case x, y."""
    bm = bmesh.new(); seen = {}
    def v(i, j, z):
        k = (i, j, z)
        if k not in seen: seen[k] = bm.verts.new((*place(i, j), z))
        return seen[k]
    for i, j in cells:
        bm.faces.new((v(i, j, z0), v(i + 1, j, z0), v(i + 1, j + 1, z0), v(i, j + 1, z0)))
        bm.faces.new((v(i, j, z1), v(i + 1, j, z1), v(i + 1, j + 1, z1), v(i, j + 1, z1)))
        for (di, dj), (a, b) in (((0, -1), ((i, j), (i + 1, j))), ((1, 0), ((i + 1, j), (i + 1, j + 1))), ((0, 1), ((i + 1, j + 1), (i, j + 1))), ((-1, 0), ((i, j + 1), (i, j)))):
            if (i + di, j + dj) not in cells:
                bm.faces.new((v(*a, z0), v(*b, z0), v(*b, z1), v(*a, z1)))
    return obj_from_bm(name, bm)

# ---- base ----------------------------------------------------------------------------------
base = loft("base", [(0, outline(0.8)), (0.8, outline(0)), (ZTOP - 0.4, outline(0)), (ZTOP, outline(0.4))])
cut(base, prism("cav", outline(WALL), FLOOR, ZC + 0.01))                                    # board cavity
cut(base, loft("rail", [(ZC, outline(RAIL0, True)), (ZC + DOVE, outline(RAIL1, True)), (ZTOP + 1, outline(RAIL1, True))]))
cut(base, box("slot", -SLOT_HW, SLOT_HW, -1, WALL + 0.01, SLOT_Z0, ZC + 0.01))               # USB bay (one wide slot)
for s in (-1, 1):
    x0, x1 = sorted((s * (HW_IN - LEDGE_W), s * (HW_IN + 0.01)))
    add(base, box("ledge", x0, x1, WALL - 0.01, Y_PCB1 - 0.6, FLOOR - 0.1, Z_PCB0))         # PCB rests here
    x0, x1 = sorted((s * (HW_IN - 2.0), s * (HW_IN + 0.01)))
    add(base, box("stop", x0, x1, Y_PCB1 + C_REAR, Y_PCB1 + C_REAR + 2.0, FLOOR - 0.1, Z_PCB1 + 1.0))   # rear stop posts
    xr = s * (HWO - RAIL1)                                                                   # snap notch in the rail
    d = ENGAGE + 0.15; y0 = TOOTH_Y + C_LID + PRELOAD; y1 = y0 + d / math.tan(math.radians(T_RET))
    y2 = y1 + 0.8; y3 = y2 + d / math.tan(math.radians(T_IN))
    cut(base, prism("notch", [(xr - s * 0.01, y0 - 0.01), (xr + s * d, y1), (xr + s * d, y2), (xr - s * 0.01, y3 + 0.03)][::s], ZC + DOVE - 0.1, ZTOP + 1))

for s in (-1, 1):                                                                           # side air vents
    for y in VENT_SIDE:
        x0, x1 = sorted((s * (HW_IN + 0.01), s * (HWO + 1)))
        cut(base, box("vent", x0, x1, y, y + 0.9, FLOOR, FLOOR + 6.0))

# ---- lid -----------------------------------------------------------------------------------
o0 = RAIL0 + C_LID; o1 = RAIL1 + C_LID
# first 0.2 mm is not a knife edge (elephant foot would bind in the rail)
lid = loft("lid", [(ZC, outline(o0 + 0.2, True)), (ZC + 0.2, outline(o0 + 0.2, True)), (ZC + DOVE, outline(o1, True)), (ZTOP - 0.3, outline(o1, True)), (ZTOP, outline(o1 + 0.3, True))])
cut(lid, box("front", -30, 30, -10, LID_FRONT, ZC - 1, ZTOP + 1))
for s in (-1, 1):
    xl = s * (HWO - o1)
    t1 = TOOTH_Y + BUMP / math.tan(math.radians(T_RET)); t2 = t1 + 0.6; t3 = t2 + BUMP / math.tan(math.radians(T_IN))
    add(lid, prism("tooth", [(xl - s * 0.01, TOOTH_Y), (xl + s * BUMP, t1), (xl + s * BUMP, t2), (xl - s * 0.01, t3)][::s], ZC + DOVE, ZTOP - 0.3))
    xa, xb = sorted((s * (HWO - o1 - ARM_W - SLIT), s * (HWO - o1 - ARM_W)))                 # slit -> flexible arm
    ye = LID_FRONT + ARM_L; r = SLIT / 2; xm = (xa + xb) / 2
    slit = [(xa, LID_FRONT - 1), (xb, LID_FRONT - 1)] + [(xm + r * math.cos(math.radians(a)), ye + r * math.sin(math.radians(a))) for a in range(0, 181, 15)]
    cut(lid, prism("slit", slit, ZC - 1, ZTOP + 1))
LED = (LED_X, Y_PCB0 + LED_Y)
disc = lambda r: [(LED[0] + r * math.cos(math.radians(a)), LED[1] + r * math.sin(math.radians(a))) for a in range(0, 360, 10)]
cut(lid, prism("led", disc(LED_HOLE / 2), ZC - 1, ZTOP + 1))                                 # light hole over the RGB LED
for y in VENT_LID: cut(lid, box("vent", -8.5, 8.5, y, y + 0.7, ZC - 1, ZTOP + 1))            # air vents over the antenna
circle = lambda cx, cy, r, n=48: [(cx + r * math.cos(2 * math.pi * i / n), cy + r * math.sin(2 * math.pi * i / n)) for i in range(n)]
def raised(name, pts, h, hole=None):
    """A relief on the lid's top face, 0.2 mm into it so that the two are one body."""
    o = prism(name, pts, ZTOP - 0.2, ZTOP + h)
    if hole: cut(o, prism("h", hole, ZTOP - 1, ZTOP + h + 1))
    add(lid, o)
LOGO_Z0 = ZTOP - LABEL_D                              # where the logo stands (the label's floor, or the lid's face)
if VARIANT in ("card", "mark"):
    cut(lid, prism("label", rrect(*LABEL), ZTOP - LABEL_D, ZTOP + 1))                        # label recess for the logo
if VARIANT == "card":
    raised("arrow", [(-4.2, 14.6), (4.2, 14.6), (0, 7.6)], 0.6)                              # the way in, as on a memory card
LOGO_TOP = ZTOP + LOGO_H
if VARIANT == "pad":
    PADC, PADR, CAP_R, CAP_H = 40.3, 8.6, 4.6, 1.0                                           # the four caps, as on the pad
    for cx, cy in ((0, PADR), (PADR, 0), (0, -PADR), (-PADR, 0)):
        raised("cap", circle(cx, PADC + cy, CAP_R, 64), CAP_H)
    LOGO_Z0 = ZTOP + CAP_H; LOGO_TOP = LOGO_Z0 + 0.6

# ---- logo (raised, one body per colour) -------------------------------------------------------
# card: the chain over the name, along the lid, read with the USB end on the right; mark: the chain alone;
# pad: one symbol on each cap. A block is PX mm.
Y_LID1 = L - o1                                   # far end of the lid top face
Y_FREE0 = LED[1] + LED_HOLE / 2 + 1.5             # the logo stops 1.5 mm short of the light hole...
Y_FREE1 = VENT_LID[0] - 1.5                       # ...and of the vents
YC = (Y_FREE0 + Y_FREE1) / 2
pieces = []                                       # (colour, blocks, place)
if VARIANT == "pad":
    PX = 0.8
    for k, (cx, cy) in {"tri": (0, PADR), "cir": (PADR, 0), "crs": (0, -PADR), "sqr": (-PADR, 0)}.items():
        cells = mend({(i, j) for j, row in enumerate(pixel_art.SMALL[k]) for i, c in enumerate(row) if c == "#"})
        pieces.append((k, cells, lambda i, j, cx=cx, cy=cy: (cx + (i - 3.5) * PX, PADC + cy + (3.5 - j) * PX)))
    span = (PADC - PADR - 3.5 * PX, PADC + PADR + 3.5 * PX); LOGO_W = LOGO_T = 2 * PADR + 7 * PX
    whole = [(cells, place) for _, cells, place in pieces]
else:
    PX = 0.78
    blocks, (GW, GH) = pixel_art.logo_blocks("stacked" if VARIANT == "card" else "mark")
    place = lambda i, j: ((GH / 2 - j) * PX, YC - (i - GW / 2) * PX)          # the logo's x runs from the antenna end to the USB end
    for k, cells in blocks.items():
        pieces.append((k, mend(cells, set().union(*(v for n, v in blocks.items() if n != k))), place))
    span = (YC - GW / 2 * PX, YC + GW / 2 * PX); LOGO_W, LOGO_T = GW * PX, GH * PX
    whole = [(mend(set().union(*blocks.values())), place)]                     # the colours as one shape: they touch each other
assert span[0] >= Y_FREE0 - 0.01 and span[1] <= Y_FREE1 + 0.01, ("logo does not fit", span, Y_FREE0, Y_FREE1)
parts = {k: block_solid("logo_" + k, cells, place, LOGO_Z0, LOGO_TOP) for k, cells, place in pieces}

# ---- board mock-up (fit check + renders only) -------------------------------------------------
board = box("board", -PCB_W / 2, PCB_W / 2, Y_PCB0, Y_PCB1, Z_PCB0, Z_PCB1)
add(board, box("m", -MOD_W / 2, MOD_W / 2, Y_ANT - MOD_L, Y_ANT, Z_PCB1 - 0.01, Z_PCB1 + 0.8))
add(board, box("m", -MOD_W / 2 + 0.5, MOD_W / 2 - 0.5, Y_ANT - MOD_L + 0.8, Y_ANT - 6.4, Z_PCB1, Z_PCB1 + MOD_H))
for s in (-1, 1):
    add(board, box("u", s * USB_X - USB_W / 2, s * USB_X + USB_W / 2, Y_PCB0 - USB_OUT, Y_PCB0 - USB_OUT + USB_D, Z_PCB1 - 0.01, Z_PCB1 + USB_H))
add(board, box("led", LED[0] - 2.5, LED[0] + 2.5, LED[1] - 2.5, LED[1] + 2.5, Z_PCB1 - 0.01, Z_PCB1 + 1.6))      # WS2812
for yb in (28.35, 33.75):                                                                                       # BOOT, RST
    add(board, box("btn", 5.2 - 2.0, 5.2 + 2.0, Y_PCB0 + yb - 1.5, Y_PCB0 + yb + 1.5, Z_PCB1 - 0.01, Z_PCB1 + 2.5))

# ---- checks --------------------------------------------------------------------------------
def stats(o):
    bm = bmesh.new(); bm.from_mesh(o.data)
    r = (bm.calc_volume(), sum(1 for e in bm.edges if not e.is_manifold)); bm.free(); return r
def overlap(a, b):
    t = a.copy(); t.data = a.data.copy(); col.objects.link(t); u = b.copy(); u.data = b.data.copy(); col.objects.link(u)
    boolean(t, u, "INTERSECT"); v = abs(stats(t)[0]) if len(t.data.polygons) else 0.0
    bpy.data.objects.remove(t, do_unlink=True); return v
def bb(o):
    c = [o.matrix_world @ v.co for v in o.data.vertices]
    return [(round(min(p[i] for p in c), 2), round(max(p[i] for p in c), 2)) for i in range(3)]

rep = []
P = lambda *a: rep.append(" ".join(str(x) for x in a))
P(f"outer size        {2*HWO:.2f} x {L:.2f} x {ZTOP:.2f} mm (+{LOGO_H} raised logo)")
P(f"cavity            {2*HW_IN:.2f} x {L-2*WALL:.2f} mm, floor->lid {ZC-FLOOR:.2f} mm")
P(f"board             {PCB_W} x {PCB_L} PCB, {PCB_L+ANT_OVER:.2f} with antenna, {PCB_T}+{TALLEST} tall")
P(f"clearance width   {C_SIDE} per side | front {C_FRONT} (socket face {C_FRONT-USB_OUT:.2f}) | rear stop {C_REAR} | antenna tip {L-WALL-Y_ANT:.2f}")
P(f"clearance height  under PCB {GAP_UNDER} | above tallest part {GAP_OVER-TALLEST:.2f}")
P(f"walls             side {WALL} (rail neck {RAIL0:.2f}, rail top {RAIL1-0.4:.2f}) | floor {FLOOR} | lid {LID_T}")
P(f"PCB on ledges     overlap {LEDGE_W-C_SIDE:.2f} mm per side, PCB corners behind end-wall stubs by {PCB_W/2-SLOT_HW:.2f} mm")
P(f"USB bay           {2*SLOT_HW:.2f} wide x {ZC-SLOT_Z0:.2f} (open above), z {SLOT_Z0:.2f}..open; socket centres x=+-{USB_X}, z={Z_USB:.2f}")
P(f"  plug envelope   each {PLUG_W} x {PLUG_H}: x {USB_X-PLUG_W/2:.2f}..{USB_X+PLUG_W/2:.2f} (bay edge {SLOT_HW:.2f}), z {Z_USB-PLUG_H/2:.2f}..{Z_USB+PLUG_H/2:.2f} (sill {SLOT_Z0:.2f}, lid top {ZTOP:.2f})")
P(f"lid on shelf      overlap {HW_IN + 0.65 - C_LID - 0.2 - HW_IN:.2f} mm per side")
E, Lb, tw = 3500.0, LID_FRONT + ARM_L - (TOOTH_Y + 1.0), ARM_W + 0.2      # PLA, lever from slit end to tooth peak, mean arm width
k = 3 * E * (LID_T * tw ** 3 / 12) / Lb ** 3; Fl = k * ENGAGE; mu = math.atan(0.3)
P(f"snap latch        2 arms {ARM_L} long, {ARM_W}-{ARM_W+0.4:.1f} wide, slit {SLIT}; tooth {ENGAGE} past the rail, {T_RET} deg hold / {T_IN} deg lead-in, preload {PRELOAD}")
P(f"  estimate        arm stiffness {k:.1f} N/mm, side force {Fl:.1f} N, strain {300*tw*ENGAGE/(2*Lb**2):.2f} %; "
  f"push-in ~{2*Fl*math.tan(math.radians(T_IN)+mu):.0f} N, pull-out ~{2*Fl*math.tan(math.radians(T_RET)+mu):.0f} N (both arms, mu 0.3; v1 ~3 N)")
P(f"lid               top face {2*(HWO-o1):.2f} x {Y_LID1-LID_FRONT:.2f}, slides in from the USB end, clearance {C_LID}/side")
P(f"variant           {VARIANT}")
P(f"logo              {LOGO_W:.2f} x {LOGO_T:.2f} mm, block {PX} mm, y {span[0]:.2f}..{span[1]:.2f} (free {Y_FREE0:.2f}..{Y_FREE1:.2f}), lid half width {HWO-o1:.2f}")
P(f"light hole        dia {LED_HOLE} at x={LED[0]:.2f} y={LED[1]:.2f}, on the LED axis; LED top {GAP_OVER-1.6:.2f} below the lid")
for o in (base, lid, board, *parts.values()):
    v, nm = stats(o); P(f"mesh {o.name:12s} volume {v/1000:7.3f} cm3  non-manifold edges {nm}  bbox {bb(o)}")
P(f"overlap base/lid   {overlap(base, lid):.4f} mm3")
P(f"overlap base/board {overlap(base, board):.4f} mm3")
P(f"overlap lid/board  {overlap(lid, board):.4f} mm3")
P(f"overlap base/logo  {sum(overlap(base, p) for p in parts.values()):.4f} mm3")
ps = list(parts.values())
P(f"overlap logo/logo  {sum(overlap(a, b) for i, a in enumerate(ps) for b in ps[i + 1:]):.4f} mm3 (colour bodies do not touch)")
def slide(dy):                                   # lid pulled out towards the USB end by dy
    t = lid.copy(); t.data = lid.data.copy(); col.objects.link(t)
    for v in t.data.vertices: v.co.y -= dy
    r = overlap(base, t); bpy.data.objects.remove(t, do_unlink=True); return r
P("lid slide check   interference mm3 with the lid pulled out by: " + ", ".join(f"{d} mm {slide(d):.3f}" for d in (0, 1, 2, 3, 5, 8, 20, 40, 60)))
P("                  (only the two teeth touch, over the last ~8 mm of travel - the arms flex there; ~0 when seated = click)")
open(os.path.join(HERE, f"fit_check_{VARIANT}.txt"), "w").write("\n".join(rep) + "\n")
print("\n".join(rep))

# ---- export (print orientation: base as modelled, lid underside on the bed) --------------------
def export(name, objs, dx=0.0, dz=0.0):
    bm = bmesh.new()
    for o, ox, oz in objs:
        t = bmesh.new(); t.from_mesh(o.data); bmesh.ops.translate(t, verts=t.verts, vec=(ox, 0, oz))
        me = bpy.data.meshes.new("t"); t.to_mesh(me); t.free(); bm.from_mesh(me); bpy.data.meshes.remove(me)
    tmp = obj_from_bm("tmp_export", bm)
    for o in bpy.context.view_layer.objects: o.select_set(False)
    tmp.select_set(True); bpy.context.view_layer.objects.active = tmp
    bpy.ops.wm.stl_export(filepath=os.path.join(OUT, name), export_selected_objects=True, global_scale=1.0, forward_axis="Y", up_axis="Z")
    r = bb(tmp); bpy.data.objects.remove(tmp, do_unlink=True); print("export", name, r)

lid_full = lid.copy(); lid_full.data = lid.data.copy(); lid_full.name = "lid_full"; col.objects.link(lid_full)
for cells, place in whole: add(lid_full, block_solid("t", cells, place, LOGO_Z0 - 0.2, LOGO_TOP))
assert stats(lid_full)[1] == 0, "lid+logo union is not manifold"
DX = 2 * HWO + 6
os.makedirs(os.path.join(OUT, "multicolour", VARIANT), exist_ok=True)
if VARIANT == "card": export("base.stl", [(base, 0, 0)])                # the base is the same for every lid
export(f"lid-{VARIANT}.stl", [(lid_full, 0, -ZC)])                      # lid + logo in one piece (one colour, or a colour change by layer)
# multi-colour set: the same frame for every piece, so that a slicer can assemble them
export(f"multicolour/{VARIANT}/base.stl", [(base, -DX, 0)])
export(f"multicolour/{VARIANT}/lid.stl", [(lid, 0, -ZC)])
for c, p in parts.items(): export(f"multicolour/{VARIANT}/logo-{c}.stl", [(p, 0, -ZC)])
bpy.data.objects.remove(lid_full, do_unlink=True)
