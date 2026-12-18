#!/usr/bin/env python3
"""mkdrift.py - build src/drift_data.c/.h for KNS : Drift Racer (Studio So Not Kansai).

The track is Tamaki Drive (designed for this engine in December 2026).

Everything the polygon engine needs, baked so the NGPC never does a float:
  - trig and perspective tables
  - the one track: a closed ribbon of sections (centre, half-width edge
    offset, height, segment direction, AI speed, flags)
  - scenery placements and the polygon models (all original, built here)
  - the HUD font (5x7, ours)

World units: 1 unit = 4 cm.  Road 224 wide (9 m), sections ~256 apart (10 m).
Angles: u16, 65536 = 360 deg, 0 = +z (north), clockwise towards +x (east).
"""
import math, os, sys
import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "..", "src")

SEG = 256          # nominal section spacing
HW = 112           # road half width
F = 104            # focal length (pixels) for a 160 wide view
NEAR = 24

# ------------------------------------------------------------------ track
# (segments, turn degrees (+ = right), height change, flags, name)
FL_CITY, FL_TUNNEL, FL_SEA, FL_LINE, FL_PALM, FL_CHECK = 1, 2, 4, 8, 16, 32
LAYOUT = [
    (26,    0,    0, FL_SEA | FL_PALM,  "waterfront straight (start)"),
    (16,   55,    0, FL_SEA | FL_PALM,  "Mission Bay sweeper"),
    (14,    0,  300, FL_SEA,            "climb"),
    (12,  -45, -140, 0,                 "Bastion left"),
    (10,    0, -160, FL_PALM,           "drop"),
    (12,   60,    0, 0,                 "Judges right"),
    (22,    0,    0, FL_CITY,           "Parnell city straight"),
    (10,  150,    0, FL_CITY,           "Hobson hairpin"),
    (16,    0,    0, FL_TUNNEL,         "harbour tunnel"),
    ( 8,  -40,   60, 0,                 "esses left"),
    ( 8,   40,  -60, 0,                 "esses right"),
    (20,   80,    0, FL_SEA | FL_PALM,  "Okahu long right"),
    (18,    0,    0, FL_SEA | FL_PALM,  "back straight"),
    (12,   60,    0, FL_SEA,            "Kelly Tarlton's corner"),
]

def build_track():
    turns = []; dhs = []; flags = []
    for n, t, dh, fl, _ in LAYOUT:
        for i in range(n):
            turns.append(t / n); dhs.append(dh / n); flags.append(fl)
    N = len(turns)
    tot = sum(turns)
    # spread the closing error over the curved segments only
    curved = [i for i in range(N) if turns[i] != 0]
    corr = (360.0 - tot) / len(curved)
    for i in curved: turns[i] += corr
    # positions: step along the heading at the middle of each segment
    hd = 0.0; x = 0.0; z = 0.0
    P = [(0.0, 0.0)]; H = []
    for i in range(N):
        h = hd + turns[i] / 2
        H.append(h)
        x += SEG * math.sin(math.radians(h)); z += SEG * math.cos(math.radians(h))
        P.append((x, z))
        hd += turns[i]
    gx, gz = P[-1]
    # close the position gap by shearing it out along the lap
    P = [(px - gx * i / N, pz - gz * i / N) for i, (px, pz) in enumerate(P)][:N]
    # heights: cumulative, closed, then smoothed
    y = [0.0]
    for i in range(N - 1): y.append(y[-1] + dhs[i])
    gy = y[-1] + dhs[-1]
    y = [yy - gy * i / N for i, yy in enumerate(y)]
    ys = [(y[i - 1] + 2 * y[i] + y[(i + 1) % N]) / 4 for i in range(N)]
    return N, P, ys, turns, flags

N, P, Y, TURN, FLAGS = build_track()
# segment vectors i -> i+1
UX = []; UZ = []; SL = []; TH = []
for i in range(N):
    ax, az = P[i]; bx, bz = P[(i + 1) % N]
    dx, dz = bx - ax, bz - az
    l = math.hypot(dx, dz)
    UX.append(dx / l); UZ.append(dz / l); SL.append(l)
    TH.append(math.atan2(dx, dz))
# section normals (right of travel), from the average of the two segments
EX = []; EZ = []; SH = []
for i in range(N):
    a = TH[i - 1]; b = TH[i]
    m = math.atan2(math.sin(a) + math.sin(b), math.cos(a) + math.cos(b))
    SH.append(m)
    EX.append(HW * math.cos(m)); EZ.append(-HW * math.sin(m))

# AI / advisory speeds (Q8 units per frame).  Grip ~1.8 g in game units.
AGRIP = 0.122
VTOP = 5900 / 256
vlim = []
for i in range(N):
    k = abs(math.radians(sum(TURN[(i + j) % N] for j in range(-1, 2)) / 3)) / SEG
    v = VTOP if k < 1e-6 else min(VTOP, math.sqrt(AGRIP / k))
    vlim.append(v)
sv = vlim[:]
for _ in range(3):
    for i in reversed(range(N)):
        sv[i] = min(sv[i], sv[(i + 1) % N] + 0.55)

def check_layout():
    # no section may come near a non-neighbour section
    pts = np.array(P)
    bad = 0
    for i in range(N):
        d = np.hypot(pts[:, 0] - pts[i, 0], pts[:, 1] - pts[i, 1])
        for j in range(N):
            gap = min((i - j) % N, (j - i) % N)
            if gap > 6 and d[j] < 3 * HW + 120: bad += 1
    return bad

# ------------------------------------------------------------------ scenery
# model ids
M_CAR, M_CARLO, M_PALM, M_LAMP, M_BOARD, M_GANTRY, M_BLDA, M_BLDB, M_BLDC, M_STAND, M_PORTAL, M_TOWER, M_ISLAND, M_BOAT, M_PCAR, M_LTREE, M_LIGHT, M_GIRLA, M_GIRLB, M_HELIA, M_HELIB, M_PLANE, M_BANNER, M_SHOW = range(24)
SCN = []          # (sec, lat, model, col)
for i in range(N):
    fl = FLAGS[i]
    if fl & FL_TUNNEL:
        continue
    if fl & FL_PALM and i % 3 == 0:
        SCN.append((i, HW + 90, M_PALM, 0))
        if not fl & FL_SEA: SCN.append((i, -(HW + 90), M_PALM, 0))
    if fl & FL_SEA and i % 5 == 2:
        SCN.append((i, -(HW + 60), M_LAMP, 0))
    if fl & FL_SEA and i % 11 == 7:
        SCN.append((i, -(HW + 900 + (i * 37) % 500), M_BOAT, 0))
    if fl & FL_CITY and i % 2 == 0:
        for side in (-1, 1):
            m = (M_BLDA, M_BLDB, M_BLDC)[(i * 7 + side * 3) % 3]
            SCN.append((i, side * (HW + 200 + (i * 13) % 60), m, 0))
    if not fl & (FL_CITY | FL_TUNNEL | FL_PALM) and i % 4 == 1:
        SCN.append((i, HW + 70, M_LAMP, 0))
for s in (40, 75, 128, 160):
    SCN.append((s, (HW + 60) * (1 if s % 2 else -1), M_BOARD, 0))
SCN.append((0, 0, M_GANTRY, 0))
GRID_BACK = N - 9                       # the player's slot (8th) is about here
SCN.append((GRID_BACK + 3, HW + 70, M_LTREE, 0))
for k in range(5):
    SCN.append((GRID_BACK + 3, HW + 70, M_LIGHT, 2 + k))   # lamp k: colour set at run time
SCN.append((1, -(HW + 150), M_STAND, 0))
SCN.append((4, -(HW + 150), M_STAND, 0))
tun = [i for i in range(N) if FLAGS[i] & FL_TUNNEL]
SCN.append((tun[0], 0, M_PORTAL, 0))
SCN.sort()

# ------------------------------------------------------------------ models
# vertices (x right, y up, z forward), faces wound clockwise on screen when
# seen from outside.  Colour 1 dark, 2 light, 3 red; 4/5 = per-instance.
MODELS = {}
def box(x0, x1, y0, y1, z0, z1, top, side, front, back, base=0):
    v = [(x0, y0, z0), (x1, y0, z0), (x1, y1, z0), (x0, y1, z0),
         (x0, y0, z1), (x1, y0, z1), (x1, y1, z1), (x0, y1, z1)]
    v = [(a, b, c) for a, b, c in v]
    f = []
    if back is not None: f.append((back, [base + 0, base + 3, base + 2, base + 1]))   # -z face
    if front is not None: f.append((front, [base + 5, base + 6, base + 7, base + 4]))  # +z face
    if side is not None:
        f.append((side, [base + 4, base + 7, base + 3, base + 0]))   # -x
        f.append((side, [base + 1, base + 2, base + 6, base + 5]))   # +x
    if top is not None: f.append((top, [base + 3, base + 7, base + 6, base + 2]))
    return v, f

def car(body, glass):
    # lower body, then a cabin; faces ordered so the cabin paints last
    v, f = box(-22, 22, 0, 15, -56, 56, body, body, body, body)
    cv = [(-18, 15, -34), (18, 15, -34), (15, 28, -26), (-15, 28, -26),
          (-18, 15, 14), (18, 15, 14), (15, 28, 4), (-15, 28, 4)]
    b = 8
    cf = [(glass, [b + 0, b + 3, b + 2, b + 1]),        # rear window
          (glass, [b + 5, b + 6, b + 7, b + 4]),        # windscreen
          (glass, [b + 4, b + 7, b + 3, b + 0]),        # left windows
          (glass, [b + 1, b + 2, b + 6, b + 5]),        # right windows
          (body,  [b + 3, b + 7, b + 6, b + 2])]        # roof
    return v + cv, f + cf

MODELS[M_CAR] = car(4, 5)
def pcar():
    # the player's car: red body, white roof stripe, dark glass (sprite palette)
    v, f = car(3, 1)
    b = len(v)
    v = v + [(-4, 28.3, -26), (4, 28.3, -26), (4, 28.3, 4), (-4, 28.3, 4)]
    f = f + [(2, [b + 0, b + 3, b + 2, b + 1])]
    return v, f
MODELS[M_PCAR] = pcar()
def ltree():
    # start lights: a post on the verge with a dark housing, lamps added by M_LIGHT
    v, f = box(-4, 4, 0, 150, -4, 4, 1, 1, 1, 1)
    b = len(v)
    v += [(-12, 60, -6), (12, 60, -6), (12, 150, -6), (-12, 150, -6)]
    f += [(1, [b + 0, b + 3, b + 2, b + 1])]
    return v, f
MODELS[M_LTREE] = ltree()

def merge(parts):
    V = []; Fc = []
    for v, f in parts:
        b = len(V); V += v
        Fc += [(c, [i + b for i in idx]) for c, idx in f]
    return V, Fc

def girl(step):
    # the grid girl: about 1.7 m (42 units), red jacket, dark trousers, a board held up
    s = 3 * step
    parts = [box(-5, -2, 0, 20, -2 + s, 2 + s, 1, 1, 1, 1),            # legs, one forward
             box(2, 5, 0, 20, -2 - s, 2 - s, 1, 1, 1, 1),
             box(-6, 6, 19, 34, -4, 4, 3, 3, 3, 3),                    # jacket
             box(-3, 3, 34, 41, -3, 3, 2, 2, 2, 2),                    # head
             box(-8, -6, 30, 47, -2, 2, 3, 3, 3, 3),                   # arms up
             box(6, 8, 30, 47, -2, 2, 3, 3, 3, 3)]
    # the board, facing forward (+z), white with a red band; dark on the back
    bv = [(-18, 44, 5), (18, 44, 5), (18, 62, 5), (-18, 62, 5), (-18, 51, 5.5), (18, 51, 5.5), (18, 55, 5.5), (-18, 55, 5.5)]
    bf = [(2, [1, 2, 3, 0]), (1, [0, 3, 2, 1]), (3, [5, 6, 7, 4])]
    parts.append((bv, bf))
    return merge(parts)
MODELS[M_GIRLA] = girl(1)
MODELS[M_GIRLB] = girl(-1)

def heli(phase):
    # the TV helicopter: white body, dark glass and skids, red tail fin
    parts = [box(-30, 30, 0, 70, -60, 90, 2, 2, 1, 2),                 # cabin, dark nose
             box(-8, 8, 40, 56, -230, -60, 2, 2, None, 2),               # tail boom
             ([(0, 40, -240), (0, 110, -240), (0, 110, -205), (0, 40, -215)], [(3, [0, 1, 2, 3]), (3, [3, 2, 1, 0])]),
             box(-44, -38, -22, -16, -60, 90, 1, 1, 1, 1),               # skids
             box(38, 44, -22, -16, -60, 90, 1, 1, 1, 1)]
    a = math.radians(45 * phase)
    blades = []
    for t in (0, math.pi / 2):
        c, sn = math.cos(a + t), math.sin(a + t)
        pts = [(-220, -10), (220, -10), (220, 10), (-220, 10)]
        q = [(x * c - z * sn, 82, x * sn + z * c) for x, z in pts]
        blades.append((q, [(1, [0, 3, 2, 1]), (1, [1, 2, 3, 0])]))
    return merge(parts + blades)
MODELS[M_HELIA] = heli(0)
MODELS[M_HELIB] = heli(1)

def skiplane():
    # the ski plane from SKI PLANE, at racer scale (its units were 0.25 m; ours are 4 cm)
    import importlib.util, os as _os
    k = 6.25
    V = []; Fc = []
    def add(v, f):
        b = len(V); V.extend(v); Fc.extend((c, [i + b for i in idx]) for c, idx in f)
    for sx in (-1, 1):
        add(*box(sx * 8 - 2, sx * 8 + 2, -9, -8, -6, 12, 2, 2, 2, 2))
    add([(-3, -2, 3), (3, -2, 3), (3, 6, 3), (-3, 6, 3), (-1, 2, -22), (1, 2, -22), (1, 5, -22), (-1, 5, -22)],
        [(2, [4, 7, 3, 0]), (2, [1, 2, 6, 5]), (2, [3, 7, 6, 2]), (3, [0, 1, 5, 4]), (3, [4, 5, 6, 7])])
    add([(-4, -3, 3), (4, -3, 3), (4, 7, 3), (-4, 7, 3), (-3, -2, 13), (3, -2, 13), (3, 4, 13), (-3, 4, 13)],
        [(2, [4, 7, 3, 0]), (2, [1, 2, 6, 5]), (3, [3, 7, 6, 2]), (3, [5, 6, 7, 4]), (2, [0, 1, 5, 4]), (2, [0, 3, 2, 1])])
    add([(-8, 4, -22), (-8, 4, -17), (8, 4, -17), (8, 4, -22)], [(3, [0, 1, 2, 3]), (2, [3, 2, 1, 0])])
    add([(0, 4, -22), (0, 12, -22), (0, 12, -18), (0, 4, -16)], [(3, [0, 1, 2, 3]), (3, [3, 2, 1, 0])])
    add([(-26, 8, 2), (-26, 8, 9), (26, 8, 9), (26, 8, 2)], [(2, [0, 1, 2, 3]), (2, [3, 2, 1, 0])])
    for sx in (-1, 1):
        x0, x1 = sorted((sx * 12, sx * 26))
        add([(x0, 8.2, 2), (x0, 8.2, 9), (x1, 8.2, 9), (x1, 8.2, 2)], [(3, [0, 1, 2, 3])])
    return [(x * k, y * k, z * k) for x, y, z in V], Fc
MODELS[M_PLANE] = skiplane()

def banner():
    # towed behind the plane: a tow line and a long white banner with red bands (both sides)
    V = [(-1, 20, -140), (1, 20, -140), (1, 20, -420), (-1, 20, -420)]
    F = [(1, [0, 1, 2, 3]), (1, [3, 2, 1, 0])]
    def panel(y0, y1, z0, z1, col, x):
        b = len(V)
        V.extend([(x, y0, z0), (x, y1, z0), (x, y1, z1), (x, y0, z1)])
        F.extend([(col, [b, b + 1, b + 2, b + 3]), (col, [b + 3, b + 2, b + 1, b])])
    panel(-40, 80, -420, -1200, 2, 0)
    for k, z in enumerate((-480, -720, -960)):
        panel(-40, 80, z, z - 120, 3, 1 if k % 2 else -1)
    return V, F
MODELS[M_BANNER] = banner()

# one lamp, stacked at run time: 5 of them up the housing (colour from cmap)
MODELS[M_LIGHT] = ([(-8, 0, -8), (8, 0, -8), (8, 14, -8), (-8, 14, -8)], [(4, [0, 3, 2, 1])])
# LOD car: one box
MODELS[M_CARLO] = box(-22, 22, 0, 26, -56, 56, 4, 4, 4, 4)
def palm():
    v = [(-4, 0, 0), (4, 0, 0), (2, 150, 0), (-2, 150, 0),
         (-40, 140, 0), (0, 160, -30), (40, 140, 0), (0, 160, 30), (0, 150, 0)]
    f = [(1, [0, 3, 2, 1]), (1, [1, 2, 3, 0]),
         (1, [8, 4, 5]), (1, [8, 5, 6]), (1, [8, 6, 7]), (1, [8, 7, 4]),
         (1, [8, 5, 4]), (1, [8, 6, 5]), (1, [8, 7, 6]), (1, [8, 4, 7])]
    return v, f
MODELS[M_PALM] = palm()
def lamp():
    v = [(-2, 0, 0), (2, 0, 0), (2, 130, 0), (-2, 130, 0), (-2, 130, 0), (30, 130, 0), (30, 124, 0), (-2, 124, 0)]
    f = [(1, [0, 3, 2, 1]), (1, [1, 2, 3, 0]), (2, [4, 5, 6, 7]), (2, [7, 6, 5, 4])]
    return v, f
MODELS[M_LAMP] = lamp()
def board():
    # billboard facing the road: posts + panel, double sided
    v = [(-60, 40, 0), (60, 40, 0), (60, 100, 0), (-60, 100, 0),
         (-60, 58, 0), (60, 58, 0), (60, 64, 0), (-60, 64, 0),
         (-46, 0, 0), (-42, 0, 0), (-42, 40, 0), (-46, 40, 0)]
    f = [(1, [8, 11, 10, 9]), (1, [9, 10, 11, 8]),
         (2, [0, 3, 2, 1]), (2, [1, 2, 3, 0]), (3, [4, 7, 6, 5]), (3, [5, 6, 7, 4])]
    return v, f
MODELS[M_BOARD] = board()
def gantry():
    w = HW + 20
    v = [(-w, 0, 0), (-w + 8, 0, 0), (-w + 8, 110, 0), (-w, 110, 0),
         (w - 8, 0, 0), (w, 0, 0), (w, 110, 0), (w - 8, 110, 0),
         (-w, 110, 0), (w, 110, 0), (w, 140, 0), (-w, 140, 0)]
    f = [(2, [0, 3, 2, 1]), (2, [1, 2, 3, 0]), (2, [4, 7, 6, 5]), (2, [5, 6, 7, 4]),
         (3, [8, 11, 10, 9]), (3, [9, 10, 11, 8])]
    return v, f
MODELS[M_GANTRY] = gantry()
MODELS[M_BLDA] = box(-90, 90, 0, 260, -100, 100, 2, 1, 2, 2)
MODELS[M_BLDB] = box(-70, 70, 0, 420, -80, 80, 2, 1, 2, 2)
MODELS[M_BLDC] = box(-110, 110, 0, 170, -120, 120, 3, 1, 2, 2)
def stand():
    v = [(-60, 0, -120), (60, 0, -120), (60, 80, -120), (-60, 20, -120),
         (-60, 0, 120), (60, 0, 120), (60, 80, 120), (-60, 20, 120)]
    # sloped seating faces the road (+x side for a stand on the left)
    f = [(2, [3, 7, 6, 2]), (1, [1, 2, 6, 5]), (1, [0, 3, 2, 1]), (1, [5, 6, 7, 4])]
    return v, f
MODELS[M_STAND] = stand()
def portal():
    # face across the road at the tunnel mouth: lintel and two cheeks
    w = HW; R = 140; o = 260; t = 300
    v = [(-w - o, R, 0), (w + o, R, 0), (w + o, R + t, 0), (-w - o, R + t, 0),
         (-w - o, 0, 0), (-w, 0, 0), (-w, R, 0), (-w - o, R, 0),
         (w, 0, 0), (w + o, 0, 0), (w + o, R, 0), (w, R, 0)]
    f = [(1, [0, 3, 2, 1]), (1, [4, 7, 6, 5]), (1, [8, 11, 10, 9])]
    return v, f
MODELS[M_PORTAL] = portal()
def tower():
    # a needle with a pod: far landmark (drawn at fixed bearing)
    v = [(-14, 0, 0), (14, 0, 0), (8, 300, 0), (-8, 300, 0),
         (-34, 300, 0), (34, 300, 0), (26, 340, 0), (-26, 340, 0),
         (-3, 340, 0), (3, 340, 0), (1, 470, 0), (-1, 470, 0)]
    f = [(2, [0, 3, 2, 1]), (2, [4, 7, 6, 5]), (2, [8, 11, 10, 9])]
    return v, f
MODELS[M_TOWER] = (lambda v, f: ([(3 * a, 3 * b, c) for a, b, c in v], f))(*tower())
def island():
    # low volcanic cone: far landmark
    v = [(-900, 0, 0), (-300, 120, 0), (300, 120, 0), (900, 0, 0), (-80, 150, 0), (80, 150, 0)]
    f = [(1, [0, 1, 2, 3]), (1, [1, 4, 5, 2])]
    return v, f
MODELS[M_ISLAND] = (lambda v, f: ([(3 * a, 3 * b, c) for a, b, c in v], f))(*island())
def boat():
    v = [(-50, 0, 0), (50, 0, 0), (40, 14, 0), (-56, 14, 0), (0, 14, 0), (0, 90, 0), (40, 18, 0)]
    f = [(2, [0, 3, 2, 1]), (2, [1, 2, 3, 0]), (2, [4, 5, 6]), (2, [6, 5, 4])]
    return v, f
MODELS[M_BOAT] = boat()

# ---- the showroom car: the most detailed model the engine takes (<= 104 vertices,
# <= 64 faces, depth-sorted).  Colours: 1 grey (glass, tyres), 2 white (trim), 3 red.
def outward(verts, idx, out):
    """order a face so cross(v1-v0, v2-v0) points along out (the engine's winding)"""
    a, b, c = (verts[i] for i in idx[:3])
    u = [b[k] - a[k] for k in range(3)]; w = [c[k] - a[k] for k in range(3)]
    n = (u[1] * w[2] - u[2] * w[1], u[2] * w[0] - u[0] * w[2], u[0] * w[1] - u[1] * w[0])
    if sum(n[k] * out[k] for k in range(3)) < 0: idx = [idx[0]] + list(reversed(idx[1:]))
    return list(idx)

def showcar():
    V = []; F = []
    def face(col, idx, out): F.append((col, outward(V, idx, out)))
    # hull: rings along z, each (half-width, sill, shoulder, top) - a wedge, low nose
    rings = [(-56, 21, 5, 15, 18), (-42, 22, 4, 15, 19), (18, 22, 4, 14, 17), (42, 21, 4, 11, 13), (56, 19, 5, 8, 9)]
    for z, hw, y0, y1, y2 in rings:
        V.extend([(-hw, y0, z), (-hw, y1, z), (-hw + 4, y2, z), (hw - 4, y2, z), (hw, y1, z), (hw, y0, z)])
    outs = [(-1, 0, 0), (-1, 1, 0), (0, 1, 0), (1, 1, 0), (1, 0, 0)]
    cols = [3, 2, 3, 2, 3]                                   # red sides and deck, white shoulder lines
    for r in range(len(rings) - 1):
        a = r * 6; b = a + 6
        for k in range(5):
            face(cols[k], [a + k, a + k + 1, b + k + 1, b + k], outs[k])
    n = len(rings) * 6
    face(3, [0, 1, 4, 5], (0, 0, -1)); face(3, [1, 2, 3, 4], (0, 0, -1))           # tail
    face(3, [n - 6, n - 5, n - 2, n - 1], (0, 0, 1)); face(3, [n - 5, n - 4, n - 3, n - 2], (0, 0, 1))   # nose
    # glasshouse
    b = len(V)
    V.extend([(-17, 18, -30), (17, 18, -30), (17, 18, 14), (-17, 18, 14),
              (-13, 30, -22), (13, 30, -22), (13, 30, 2), (-13, 30, 2)])
    face(1, [b + 0, b + 1, b + 5, b + 4], (0, 1, -1))       # rear window
    face(1, [b + 3, b + 7, b + 6, b + 2], (0, 1, 1))        # windscreen
    face(1, [b + 0, b + 4, b + 7, b + 3], (-1, 0, 0))       # left glass
    face(1, [b + 1, b + 2, b + 6, b + 5], (1, 0, 0))        # right glass
    face(3, [b + 4, b + 5, b + 6, b + 7], (0, 1, 0))        # roof
    # wheels: octagon tyres with a white hub, on the outside of each flank
    for sx in (-1, 1):
        for wz in (-36, 34):
            b = len(V)
            for k in range(8):
                a = (k + 0.5) * math.pi / 4
                V.append((sx * 23, round(8 + 8.5 * math.sin(a)), round(wz + 8.5 * math.cos(a))))
            face(1, [b + 0, b + 1, b + 2, b + 3], (sx, 0, 0))
            face(1, [b + 0, b + 3, b + 4, b + 7], (sx, 0, 0))
            face(1, [b + 4, b + 5, b + 6, b + 7], (sx, 0, 0))
            h = len(V)
            V.extend([(sx * 24, 11, wz), (sx * 24, 8, wz + 3), (sx * 24, 5, wz), (sx * 24, 8, wz - 3)])
            face(2, [h, h + 1, h + 2, h + 3], (sx, 0, 0))
    # rear wing on the tail deck
    b = len(V)
    V.extend([(-20, 23, -56), (20, 23, -56), (20, 25, -47), (-20, 25, -47),
              (-20, 19, -56), (20, 19, -56), (20, 21, -47), (-20, 21, -47)])
    face(3, [b + 0, b + 1, b + 2, b + 3], (0, 1, 0))
    face(1, [b + 4, b + 5, b + 1, b + 0], (0, 0, -1))
    face(2, [b + 7, b + 3, b + 2, b + 6], (0, 0, 1))
    face(1, [b + 4, b + 7, b + 6, b + 5], (0, -1, 0))
    # headlights on the nose
    b = len(V)
    V.extend([(-17, 6, 56.5), (-17, 8, 56.5), (-8, 8, 56.5), (-8, 6, 56.5),
              (8, 6, 56.5), (8, 8, 56.5), (17, 8, 56.5), (17, 6, 56.5)])
    face(2, [b + 0, b + 1, b + 2, b + 3], (0, 0, 1)); face(2, [b + 4, b + 5, b + 6, b + 7], (0, 0, 1))
    assert len(V) <= 104 and len(F) <= 64, (len(V), len(F))
    return V, F
MODELS[M_SHOW] = showcar()

# ---- the track map for the select screen: each section's centre fitted into
# a 148 x 70 box in the middle of the 160 x 80 view (north up)
def track_map():
    xs = [p[0] for p in P]; zs = [p[1] for p in P]
    k = min(148.0 / (max(xs) - min(xs)), 70.0 / (max(zs) - min(zs)))
    ox = (160 - (max(xs) - min(xs)) * k) / 2; oy = (80 - (max(zs) - min(zs)) * k) / 2
    return ([int(round(ox + (x - min(xs)) * k)) for x in xs], [int(round(oy + (max(zs) - z) * k)) for z in zs])

# ------------------------------------------------------------------ font
FONT5 = {
 '0': ["###", "#.#", "#.#", "#.#", "#.#", "#.#", "###"], '1': [".#.", "##.", ".#.", ".#.", ".#.", ".#.", "###"],
 '2': ["###", "..#", "..#", "###", "#..", "#..", "###"], '3': ["###", "..#", "..#", "###", "..#", "..#", "###"],
 '4': ["#.#", "#.#", "#.#", "###", "..#", "..#", "..#"], '5': ["###", "#..", "#..", "###", "..#", "..#", "###"],
 '6': ["###", "#..", "#..", "###", "#.#", "#.#", "###"], '7': ["###", "..#", "..#", ".#.", ".#.", ".#.", ".#."],
 '8': ["###", "#.#", "#.#", "###", "#.#", "#.#", "###"], '9': ["###", "#.#", "#.#", "###", "..#", "..#", "###"],
 'A': [".#.", "#.#", "#.#", "###", "#.#", "#.#", "#.#"], 'B': ["##.", "#.#", "#.#", "##.", "#.#", "#.#", "##."],
 'C': ["###", "#..", "#..", "#..", "#..", "#..", "###"], 'D': ["##.", "#.#", "#.#", "#.#", "#.#", "#.#", "##."],
 'E': ["###", "#..", "#..", "##.", "#..", "#..", "###"], 'F': ["###", "#..", "#..", "##.", "#..", "#..", "#.."],
 'G': ["###", "#..", "#..", "#.#", "#.#", "#.#", "###"], 'H': ["#.#", "#.#", "#.#", "###", "#.#", "#.#", "#.#"],
 'I': ["###", ".#.", ".#.", ".#.", ".#.", ".#.", "###"], 'J': ["..#", "..#", "..#", "..#", "#.#", "#.#", "###"],
 'K': ["#.#", "#.#", "##.", "#..", "##.", "#.#", "#.#"], 'L': ["#..", "#..", "#..", "#..", "#..", "#..", "###"],
 'M': ["#...#", "##.##", "#.#.#", "#...#", "#...#", "#...#", "#...#"],
 'N': ["#..#", "##.#", "##.#", "#.##", "#.##", "#..#", "#..#"], 'O': ["###", "#.#", "#.#", "#.#", "#.#", "#.#", "###"],
 'P': ["###", "#.#", "#.#", "###", "#..", "#..", "#.."], 'Q': ["###", "#.#", "#.#", "#.#", "#.#", "###", "..#"],
 'R': ["###", "#.#", "#.#", "##.", "#.#", "#.#", "#.#"], 'S': ["###", "#..", "#..", "###", "..#", "..#", "###"],
 'T': ["###", ".#.", ".#.", ".#.", ".#.", ".#.", ".#."], 'U': ["#.#", "#.#", "#.#", "#.#", "#.#", "#.#", "###"],
 'V': ["#.#", "#.#", "#.#", "#.#", "#.#", ".#.", ".#."], 'W': ["#...#", "#...#", "#...#", "#.#.#", "#.#.#", "##.##", "#...#"],
 'X': ["#.#", "#.#", ".#.", ".#.", ".#.", "#.#", "#.#"], 'Y': ["#.#", "#.#", "#.#", ".#.", ".#.", ".#.", ".#."],
 'Z': ["###", "..#", "..#", ".#.", "#..", "#..", "###"], '/': ["..#", "..#", ".#.", ".#.", ".#.", "#..", "#.."],
 ' ': [], ':': ["...", ".#.", "...", "...", "...", ".#.", "..."], '.': ["...", "...", "...", "...", "...", "...", ".#."],
 '<': ["..#", ".#.", "#..", "#..", "#..", ".#.", "..#"], '>': ["#..", ".#.", "..#", "..#", "..#", ".#.", "#.."],
 '+': ["...", "...", ".#.", "###", ".#.", "...", "..."], '-': ["...", "...", "...", "###", "...", "...", "..."],
 "'": [".#.", ".#.", "...", "...", "...", "...", "..."], '!': [".#.", ".#.", ".#.", ".#.", ".#.", "...", ".#."],
}
FONT_CHARS = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ/ :.+-'!<>"

def word(row):
    w = 0
    for p in row: w = (w << 2) | int(p)
    return w

def glyph(ch, bg, fg):
    g = FONT5[ch]
    t = np.full((8, 8), bg, np.uint8)
    w = len(g[0]) if g else 0
    x0 = (8 - w) // 2
    for y, row in enumerate(g):
        for x, c in enumerate(row):
            if c == '#': t[y, x0 + x] = fg
    return [word(t[r]) for r in range(8)]

# HUD tiles: font (bg 1, ink 2), then bar pieces
UI = [glyph(c, 1, 2) for c in FONT_CHARS]
def solid(c, rows=range(8), bg=1):
    t = np.full((8, 8), bg, np.uint8)
    for r in rows: t[r, :] = c
    return [word(t[r]) for r in range(8)]
T_BAR0 = len(UI); UI.append(solid(1, range(2, 6), 1))       # empty bar
T_BAR1 = len(UI); UI.append(solid(2, range(2, 6)))         # light bar
T_BAR2 = len(UI); UI.append(solid(3, range(2, 6)))         # red bar
T_RULE = len(UI); UI.append(solid(3, range(0, 1)))         # rule line
def tile(rows):
    return [word([int(ch) for ch in r]) for r in rows]
T_TRACK = len(UI); UI.append(solid(2, range(4, 5), 1))     # the track strip: a thin line
T_TEND = len(UI); UI.append(tile(["11111111", "11111111", "11111131", "11111131",
                                  "22222231", "11111131", "11111131", "11111111"]))   # its end: the line
T_MRIV = len(UI); UI.append(tile(["00000000", "00000000", "00220000", "00220000",
                                  "00220000", "00220000", "00220000", "00000000"]))   # sprite: rival
T_MPLR = len(UI); UI.append(tile(["00000000", "00000000", "00300000", "03330000",
                                  "33133000", "03330000", "00300000", "00000000"]))   # sprite: you
T_SOLID = len(UI); UI.append(solid(1, range(8), 1))          # backdrop tile: all colour 1
T_BLANK = FONT_CHARS.index(' ')
assert len(UI) <= 63, len(UI)

# ------------------------------------------------------------------ write
def cs16(a): return "%d" % int(round(a))

def emit():
    sin = [int(round(16384 * math.sin(2 * math.pi * i / 1024))) for i in range(1024)]
    kt = [min(65535, (F << 12) // max(m, 16)) for m in range(256)]
    # grip yaw limit per speed band (sp >> 6), angle units per frame
    R0 = 520.0
    yr = []
    for i in range(128):
        v = max((i * 64 + 32) / 256.0, 0.05)
        rate = min(v / R0, AGRIP / v)
        yr.append(int(round(rate * 65536 / (2 * math.pi))))
    L = []
    L.append("/* drift_data.c - generated by tools/mktam.py. Do not edit. */")
    L.append('#include "drift_data.h"')
    L.append("const s16 SIN[1024] = {%s};" % ",".join(map(str, sin)))
    L.append("const u16 KT[256] = {%s};" % ",".join(map(str, kt)))
    L.append("const u16 YRMAX[128] = {%s};" % ",".join(map(str, yr)))
    atn = [int(round(math.atan(i / 256) / (2 * math.pi) * 65536)) for i in range(257)]
    L.append("const u16 ATN[257] = {%s};" % ",".join(map(str, atn)))
    L.append("const s32 TX[NSEC] = {%s};" % ",".join(cs16(p[0]) for p in P))
    mx, my = track_map()
    L.append("const u8 MAPX[NSEC] = {%s};" % ",".join(map(str, mx)))
    L.append("const u8 MAPY[NSEC] = {%s};" % ",".join(map(str, my)))
    L.append("const s32 TZ[NSEC] = {%s};" % ",".join(cs16(p[1]) for p in P))
    L.append("const s16 TY[NSEC] = {%s};" % ",".join(cs16(y) for y in Y))
    L.append("const s16 EX[NSEC] = {%s};" % ",".join(cs16(e) for e in EX))
    L.append("const s16 EZ[NSEC] = {%s};" % ",".join(cs16(e) for e in EZ))
    L.append("const s16 UX[NSEC] = {%s};" % ",".join(cs16(16384 * u) for u in UX))
    L.append("const s16 UZ[NSEC] = {%s};" % ",".join(cs16(16384 * u) for u in UZ))
    L.append("const u16 SLEN[NSEC] = {%s};" % ",".join(cs16(s) for s in SL))
    L.append("const u16 TH[NSEC] = {%s};" % ",".join(str(int(round(h / (2 * math.pi) * 65536)) & 0xFFFF) for h in TH))
    L.append("const u8 TFLAG[NSEC] = {%s};" % ",".join(str(f) for f in FLAGS))
    L.append("const u16 SVMAX[NSEC] = {%s};" % ",".join(str(int(v * 256)) for v in sv))
    # scenery
    first = [0] * (N + 1)
    j = 0
    for i in range(N + 1):
        while j < len(SCN) and SCN[j][0] < i: j += 1
        first[i] = j
    rows = []
    for sec, lat, m, c in SCN:
        x = P[sec][0] + EX[sec] * lat / HW; z = P[sec][1] + EZ[sec] * lat / HW
        h = SH[sec]
        if m == M_LAMP and lat > 0: h += math.pi
        fl = 1 if m == M_GANTRY else c
        rows.append("{%d,%d,%d,%d,%d,%d,%d}" % (round(x), round(z), round(Y[sec]), int(round(h / (2 * math.pi) * 65536)) & 0xFFFF, sec, m, fl))
    L.append("const SCN scn[NSCN] = {%s};" % ",".join(rows))
    L.append("const u8 SCN_FIRST[NSEC + 1] = {%s};" % ",".join(map(str, first)))
    assert len(SCN) < 256
    # models
    allv = []; allf = []; mtab = []
    for m in range(len(MODELS)):
        v, f = MODELS[m]
        mtab.append((len(allv), len(v), len(allf), len(f)))
        allv += v
        for col, idx in f:
            idx = list(idx) + [255] * (4 - len(idx))
            allf.append((col, len(f and idx) and sum(1 for k in idx if k != 255), idx))
    L.append("const MV mvert[%d] = {%s};" % (len(allv), ",".join("{%d,%d,%d}" % tuple(map(int, p)) for p in allv)))
    L.append("const MF mface[%d] = {%s};" % (len(allf), ",".join("{%d,%d,{%d,%d,%d,%d}}" % ((c, n) + tuple(i)) for c, n, i in allf)))
    L.append("const MODEL models[NMODEL] = {%s};" % ",".join("{%d,%d,%d,%d}" % t for t in mtab))
    L.append("const u16 ui_tiles[%d][8] = {%s};" % (len(UI), ",".join("{%s}" % ",".join("0x%04X" % w for w in t) for t in UI)))
    open(os.path.join(OUT, "drift_data.c"), "w").write("\n".join(L) + "\n")

    H = []
    H.append("/* drift_data.h - generated by tools/mktam.py. Do not edit. */")
    H.append("#ifndef DRIFT_DATA_H\n#define DRIFT_DATA_H\n#include \"ngpc.h\"")
    H.append("#define NSEC %d" % N)
    H.append("#define HW %d\n#define F_LEN %d\n#define NEAR %d\n#define SEGLEN %d" % (HW, F, NEAR, SEG))
    H.append("#define CARL %d\n#define CARW %d" % (112, 44))
    H.append("#define FL_CITY %d\n#define FL_TUNNEL %d\n#define FL_SEA %d\n#define FL_PALM %d" % (FL_CITY, FL_TUNNEL, FL_SEA, FL_PALM))
    for i, nm in enumerate("CAR CARLO PALM LAMP BOARD GANTRY BLDA BLDB BLDC STAND PORTAL TOWER ISLAND BOAT PCAR LTREE LIGHT GIRLA GIRLB HELIA HELIB PLANE BANNER SHOW".split()):
        H.append("#define M_%s %d" % (nm, i))
    H.append("#define NMODEL %d" % len(MODELS))
    H.append("#define NSCN %d" % len(SCN))
    H.append("#define N_UI %d\n#define T_BAR0 %d\n#define T_BAR1 %d\n#define T_BAR2 %d\n#define T_RULE %d\n#define T_BLANK %d\n#define T_SOLID %d\n#define T_TRACK %d\n#define T_TEND %d\n#define T_MRIV %d\n#define T_MPLR %d" % (len(UI), T_BAR0, T_BAR1, T_BAR2, T_RULE, T_BLANK, T_SOLID, T_TRACK, T_TEND, T_MRIV, T_MPLR))
    H.append("#define GRID_BACK %d" % GRID_BACK)
    H.append('#define FONT_CHARS "%s"' % FONT_CHARS)
    H.append("typedef struct { s32 x, z; s16 y; u16 h; u16 sec; u8 model; u8 fl; } SCN;")
    H.append("typedef struct { s16 x, y, z; } MV;")
    H.append("typedef struct { u8 col; u8 n; u8 v[4]; } MF;")
    H.append("typedef struct { u16 v0; u8 nv; u16 f0; u8 nf; } MODEL;")
    for decl in ["const s16 SIN[1024]", "const u16 KT[256]", "const u16 YRMAX[128]", "const u16 ATN[257]",
                 "const s32 TX[NSEC]", "const u8 MAPX[NSEC]", "const u8 MAPY[NSEC]", "const s32 TZ[NSEC]", "const s16 TY[NSEC]", "const s16 EX[NSEC]", "const s16 EZ[NSEC]",
                 "const s16 UX[NSEC]", "const s16 UZ[NSEC]", "const u16 SLEN[NSEC]", "const u16 TH[NSEC]", "const u8 TFLAG[NSEC]",
                 "const u16 SVMAX[NSEC]", "const SCN scn[NSCN]", "const u8 SCN_FIRST[NSEC + 1]",
                 "const MV mvert[]", "const MF mface[]", "const MODEL models[NMODEL]", "const u16 ui_tiles[][8]"]:
        H.append("extern %s;" % decl)
    H.append("#endif")
    open(os.path.join(OUT, "drift_data.h"), "w").write("\n".join(H) + "\n")

def plot(path):
    from PIL import Image, ImageDraw
    pts = np.array(P)
    mn = pts.min(0) - 600; mx = pts.max(0) + 600
    s = 900 / max(mx - mn)
    W = int((mx[0] - mn[0]) * s) + 1; Hh = int((mx[1] - mn[1]) * s) + 1
    im = Image.new("RGB", (W, Hh), (20, 40, 80)); d = ImageDraw.Draw(im)
    def tp(x, z): return ((x - mn[0]) * s, Hh - (z - mn[1]) * s)
    for i in range(N):
        a = P[i]; b = P[(i + 1) % N]
        col = (220, 220, 220)
        if FLAGS[i] & FL_TUNNEL: col = (80, 80, 80)
        elif FLAGS[i] & FL_CITY: col = (230, 160, 60)
        d.line([tp(*a), tp(*b)], fill=col, width=max(2, int(2 * HW * s)))
    for sec, lat, m, c in SCN:
        x = P[sec][0] + EX[sec] * lat / HW; z = P[sec][1] + EZ[sec] * lat / HW
        d.ellipse([tp(x, z)[0] - 2, tp(x, z)[1] - 2, tp(x, z)[0] + 2, tp(x, z)[1] + 2], fill=(90, 200, 90))
    x, y = tp(*P[0]); d.rectangle([x - 4, y - 4, x + 4, y + 4], fill=(255, 0, 0))
    im.save(path)

if __name__ == "__main__":
    bad = check_layout()
    lap = sum(SL)
    print("sections %d, lap %.0f units = %.2f km, scenery %d, overlap %d" % (N, lap, lap * 0.04 / 1000, len(SCN), bad))
    print("height range %.0f..%.0f   min advisory %.0f km/h" % (min(Y), max(Y), min(sv) * 256 * 69 / 2048))
    emit()
    plot(os.path.join(HERE, "..", "design", "track.png"))
