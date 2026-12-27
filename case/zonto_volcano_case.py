#!/usr/bin/env python3
"""Zonto Volcano: a two-part console case for the Raspberry Pi 5.

    python3 -m venv .venv && .venv/bin/pip install manifold3d trimesh numpy scipy fonttools
    .venv/bin/python zonto_volcano_case.py            # writes stl/*.stl and runs the fit checks

Frame: millimetres, the same as Raspberry Pi's mechanical drawing. The board's corner by the
USB-C socket is x=0 y=0; x runs along the 85 mm edge, y along the 56 mm edge. z=0 is the table.
  y=0   USB-C + HDMI           -> back of the console
  y=56  GPIO header            -> front (name plate)
  x=85  USB + Ethernet         -> right-hand side seen from the back
  x=0   power button + microSD -> the other side
Board numbers come from the official drawings (RP-008347-DS-1 and RP-008188-DS-2); anything
marked "est" was scaled off those drawings and has clearance to match.
"""
import argparse, math, os, sys
import numpy as np
import trimesh
from manifold3d import CrossSection, Manifold, Mesh, OpType

SEG = 64  # facets per full circle
HERE = os.path.dirname(os.path.abspath(__file__))
ASSETS = os.path.join(HERE, "..", "assets")

# ---- board --------------------------------------------------------------------------------
BX, BY, PCB = 85.0, 56.0, 1.6
HOLES = [(3.5, 3.5), (3.5, 52.5), (61.5, 3.5), (61.5, 52.5)]
FAN = (42.2, 32.9)            # Active Cooler fan centre, est
# ---- case ---------------------------------------------------------------------------------
FLOOR, STAND = 2.4, 4.0
P = FLOOR + STAND + PCB       # parting line = top face of the board, so it drops straight in
WALL_H = 17.6                 # lid wall above the board (USB stacks are 16)
CONE_H = 33.0
SHOULDER, TOP = P + WALL_H, P + WALL_H + CONE_H
IN = (-2.4, -0.6, 85.7, 57.0)     # inner cavity x0 y0 x1 y1
OUT = (-4.8, -2.8, 87.9, 59.4)    # outer walls
R_IN, R_OUT = 3.6, 6.5
CRATER_R, THROAT_R = 17.0, 13.5
PLUG_Z = P + 1.6                  # centre height of the USB-C and HDMI sockets
BTN = (18.4, P + 1.9)             # y, z of the side power button (z est)
N, LEVELS = 360, 66


def box(x0, y0, z0, x1, y1, z1):
    return Manifold.cube((x1 - x0, y1 - y0, z1 - z0)).translate((x0, y0, z0))


def rrect(x0, y0, x1, y1, r):
    c = CrossSection.square((x1 - x0 - 2 * r, y1 - y0 - 2 * r)).translate((x0 + r, y0 + r))
    return c.offset(r, quality=96)


def cyl(x, y, z0, z1, r, r2=None):
    return Manifold.cylinder(z1 - z0, r, r if r2 is None else r2, SEG).translate((x, y, z0))


def cyl_x(y, z, x0, x1, r):
    return Manifold.cylinder(x1 - x0, r, r, SEG).rotate((0, 90, 0)).translate((x0, y, z))


def slot_y(xc, zc, w, h, y0, y1, r):
    """A rounded slot through the back wall."""
    s = CrossSection.square((w - 2 * r, h - 2 * r), True).offset(r, quality=48)
    return Manifold.extrude(s, y1 - y0).rotate((90, 0, 0)).translate((xc, y1, zc))


# ---- mountain -------------------------------------------------------------------------------
TH = np.linspace(0, 2 * math.pi, N, endpoint=False)


def ray_rrect(rect, r):
    """Distance from the fan centre to a rounded rectangle, per angle."""
    x0, y0, x1, y1 = rect
    cx, cy = (x0 + x1) / 2, (y0 + y1) / 2
    hx, hy = (x1 - x0) / 2 - r, (y1 - y0) / 2 - r
    out = np.empty(N)
    for i, t in enumerate(TH):
        dx, dy = math.cos(t), math.sin(t)
        lo, hi = 0.0, 200.0
        for _ in range(44):
            m = (lo + hi) / 2
            qx, qy = abs(FAN[0] + dx * m - cx) - hx, abs(FAN[1] + dy * m - cy) - hy
            d = math.hypot(max(qx, 0), max(qy, 0)) + min(max(qx, qy), 0) - r
            lo, hi = (m, hi) if d < 0 else (lo, m)
        out[i] = lo
    return out


def ridges(t):
    """Rock ridges (mm outwards) at height fraction t. Zero at the shoulder, always outward."""
    rng = np.random.RandomState(5)
    v = np.zeros(N)
    for k, a in ((7, 1.0), (13, .75), (23, .45), (41, .22)):
        ph, tw = rng.rand() * 6.28, (rng.rand() - .5) * 1.6
        v += a * (1 - np.abs(np.sin((k * TH + ph + tw * t * 3) / 2)) * 2)
    v = (v - v.min()) / (v.max() - v.min())
    # Breaks in the ridges so the flanks look like rock, not pleats.
    rough = .5 + .5 * np.sin(5 * TH + 9 * t) * np.sin(3 * TH - 14 * t + 1.7)
    env = min(1.0, t / .18) * (1.0 - .45 * t)
    return env * (4.4 * v * (.55 + .45 * rough) + .9 * rough)


def rim(t):
    """The crater's broken edge: extra height near the very top."""
    w = np.abs(np.sin(2.5 * TH + .6)) + .6 * np.abs(np.sin(5.5 * TH + 2.1))
    return max(0.0, (t - .8) / .2) ** 2 * 2.6 * w


def loft(rings, zs):
    """Closed solid from star-shaped rings around the fan centre."""
    vs = [np.column_stack([FAN[0] + r * np.cos(TH), FAN[1] + r * np.sin(TH), np.zeros(N) + z]) for r, z in zip(rings, zs)]
    v = np.vstack(vs + [[[*FAN, np.min(zs[0])], [*FAN, np.max(zs[-1])]]])
    f, L = [], len(rings)
    i = np.arange(N); j = (i + 1) % N
    for k in range(L - 1):
        a, b = k * N, (k + 1) * N
        f += [np.column_stack([a + i, a + j, b + j]), np.column_stack([a + i, b + j, b + i])]
    f += [np.column_stack([np.full(N, L * N), j, i]), np.column_stack([np.full(N, L * N + 1), (L - 1) * N + i, (L - 1) * N + j])]
    m = Manifold(Mesh(v.astype(np.float32), np.vstack(f).astype(np.uint32)))
    assert m.volume() > 0, m.status()
    return m


def mountain():
    ts = np.linspace(0, 1, LEVELS)
    zs = SHOULDER + ts * CONE_H
    ro, ri = ray_rrect(OUT, R_OUT), ray_rrect(IN, R_IN)
    outer = loft([ro + (CRATER_R - ro) * t + ridges(t) for t in ts], [z + rim(t) for t, z in zip(ts, zs)])
    # The inside is a plain cone so every wall is a steady, printable slope.
    top_in = THROAT_R
    inner = loft([ri + (top_in - ri) * t for t in ts], zs)
    return outer, inner


LAVA = [(math.radians(a), seed) for a, seed in ((62, 1), (100, 2), (128, 3), (205, 4), (300, 5))]


def lava_tool(width, t0, t1, depth_out, depth_in):
    """Winding channels down the flanks, as one solid that crosses the shell surface."""
    ro = ray_rrect(OUT, R_OUT)
    links = []
    for ang, seed in LAVA:
        rng = np.random.RandomState(seed)
        ph = rng.rand() * 6.28
        pts = []
        for t in np.linspace(t0, t1, 26):
            a = ang + .10 * math.sin(ph + t * 8.0) * (1.15 - t)
            k = int(round(a / (2 * math.pi) * N)) % N
            r = ro[k] + (CRATER_R - ro[k]) * t + ridges(t)[k]
            pts.append((a, r, SHOULDER + t * CONE_H, width * (1.25 - .5 * t)))
        blobs = []
        for a, r, z, w in pts:
            c = Manifold.cylinder(depth_out + depth_in, w / 2, w / 2, 20).rotate((0, 90, 0)).translate((r - depth_in, 0, 0))
            blobs.append(c.rotate((0, 0, math.degrees(a))).translate((*FAN, z)))
        links += [Manifold.batch_hull([p, q]) for p, q in zip(blobs, blobs[1:])]
    return Manifold.batch_boolean(links, OpType.Add)


# ---- lettering ----------------------------------------------------------------------------------
def outline(draw, tol=10):
    """fontTools drawing -> CrossSection (font units)."""
    from fontTools.pens.basePen import BasePen
    polys = []

    class P2(BasePen):
        def _moveTo(self, p): self.c = [p]
        def _lineTo(self, p): self.c.append(p)
        def _curveToOne(self, a, b, c):
            p = self.c[-1]
            for i in range(1, tol + 1):
                t = i / tol; u = 1 - t
                self.c.append(tuple(u**3 * p[k] + 3 * u*u*t * a[k] + 3 * u*t*t * b[k] + t**3 * c[k] for k in (0, 1)))
        def _closePath(self): polys.append(self.c)
        def _endPath(self): polys.append(self.c)
    draw(P2)
    polys = [np.array(p, float) for p in polys if len(p) > 2]
    area = sum(np.sum(p[:, 0] * np.roll(p[:, 1], -1) - np.roll(p[:, 0], -1) * p[:, 1]) for p in polys)
    return CrossSection([p[::-1] for p in polys] if area < 0 else polys)   # outer contours anticlockwise


def text(s, cap_h, track=0.0):
    from fontTools.ttLib import TTFont
    f = TTFont(os.path.join(ASSETS, "fonts", "Figtree-ExtraBold.ttf"))
    gs, cmap, x, out = f.getGlyphSet(), f.getBestCmap(), 0.0, CrossSection()
    for ch in s:
        g = gs[cmap[ord(ch)]]
        if ch != " ":
            out += outline(lambda pen, g=g: g.draw(pen(gs))).translate((x, 0))
        x += g.width + track
    k = cap_h / f["OS/2"].sCapHeight
    return out.scale((k, k)), x * k


def logo(h):
    from fontTools.svgLib.path import parse_path
    import re
    svg = open(os.path.join(ASSETS, "logo", "zonto-volcano.svg")).read()
    out = CrossSection()
    for d in re.findall(r'<path[^>]* d="([^"]+)"', svg):
        out += outline(lambda pen, d=d: parse_path(d, pen(None)), 6)
    x0, y0, x1, y1 = out.bounds()
    k = h / (y1 - y0)
    return out.translate((-x0, -y0)).scale((k, k)).simplify(.03), (x1 - x0) * k


def on_front(cs, x_left, z0, depth):
    """Sink a 2D shape into the front face. `x_left` is the left edge as the player sees it."""
    m = Manifold.extrude(cs, depth + 1).rotate((90, 0, 180))   # local x -> -x, y -> z, extrusion -> +y
    return m.translate((x_left, OUT[3] - depth, z0))


# ---- openings shared by both halves -------------------------------------------------------------
def port_cuts():
    y0, y1 = OUT[1] - 2, IN[1] + .4
    c = slot_y(11.2, PLUG_Z, 13.0, 8.0, y0, y1, 2.0)                      # USB-C plug overmould
    for x in (25.8, 39.2):
        c += slot_y(x, PLUG_Z, 12.0, 8.4, y0, y1, 1.6)                    # micro HDMI plug overmould
    x0, x1 = IN[2] - .4, OUT[2] + 2
    c += box(x0, 10.2 - 8.4, P - .3, x1, 10.2 + 8.4, P + 14.2)            # Ethernet
    for y in (29.1, 47.0):
        c += box(x0, y - 7.6, P - .3, x1, y + 7.6, P + 16.4)              # USB stacks, spring flanges included
    c += cyl_x(*BTN, OUT[0] - 1, IN[0] + 1, 3.1)                          # power button plunger
    c += cyl_x(13.0, P + .9, OUT[0] - 1, IN[0] + 1, 1.1)                  # status LED light hole
    return c


# ---- parts --------------------------------------------------------------------------------------
def base():
    m = Manifold.extrude(rrect(*OUT, R_OUT), P)
    m = m - Manifold.extrude(rrect(*IN, R_IN), P).translate((0, 0, FLOOR))
    for x, y in HOLES:
        m += cyl(x, y, FLOOR - .1, P - PCB, 3.0)
    for x, y in HOLES:
        m -= cyl(x, y, -1, P, 1.45)                    # M2.5 clearance
        m -= cyl(x, y, -.01, 1.5, 2.7, 1.45)           # countersunk head
    # Cool air comes in under the board, clear of the standoffs and feet.
    for i in range(9):
        x = 14.5 + i * 5.2
        m -= Manifold.extrude(CrossSection.square((2.4 - 1.2, 28 - 1.2), True).offset(.6, quality=32), FLOOR + 2).translate((x, 28, -1))
    # microSD: an opening under the board edge plus a finger scoop through the floor.
    m -= box(OUT[0] - 1, 21.4, FLOOR, 1, 35.0, P - PCB + .2)
    m -= Manifold.extrude(rrect(OUT[0] - 6, 21.4, 3.0, 35.0, 3.0), FLOOR + 2).translate((0, 0, -1))
    # Recesses for 8 mm stick-on rubber feet: they lift the intake slots off the table.
    for x, y in ((5.5, 13), (5.5, 46), (77.5, 7), (77.5, 49)):
        m -= cyl(x, y, -1, .6, 4.2)
    return m - port_cuts()


def lid_shell():
    outer, inner = mountain()
    wall_o = Manifold.extrude(rrect(*OUT, R_OUT), WALL_H - .03).translate((0, 0, P + .05))   # a hair of assembly gap
    wall_i = Manifold.extrude(rrect(*IN, R_IN), WALL_H + .04).translate((0, 0, P - .01))
    return wall_o + outer, wall_i + inner


def lid():
    outer, inner = lid_shell()
    m = outer - inner
    # Screw posts grow from the print bed up into the roof, webbed to the nearest wall.
    for x, y in HOLES:
        post = cyl(x, y, P + .1, TOP, 2.6)
        if y > 28: post += box(x - .8, y, P + .1, x + .8, IN[3] + .5, TOP)
        else: post += box(x - .8, IN[1] - .5, P + .1, x + .8, y, TOP)
        if x < 10: post += box(IN[0] - .5, y - .8, P + 5.5, x, y + .8, TOP)
        m += post ^ outer
    # Crater: a funnel lip, then vanes whose undersides climb at 45 degrees (no supports).
    m -= Manifold.cylinder(9.0, THROAT_R - .6, CRATER_R + .8, 180).translate((*FAN, TOP - 4.0))
    m -= Manifold.cylinder(6.0, THROAT_R, THROAT_R, 180).translate((*FAN, TOP - 5.0))
    vanes = Manifold()
    for i in range(10):
        blade = Manifold.extrude(CrossSection([np.array([(0, 0), (THROAT_R + 4, -THROAT_R - 4), (THROAT_R + 4, 3), (0, 3)], float)]), 1.6)
        blade = blade.translate((0, 0, -.8)).rotate((90, 0, 0)).rotate((0, 0, i * 36))
        vanes += blade
    vanes = (vanes + Manifold.cylinder(3, 2.4, 2.4, SEG)).translate((*FAN, TOP - 9.0))
    m += vanes ^ (outer - Manifold.cylinder(6, 60, 60, 12).translate((*FAN, TOP - 5.9)))
    # Exhaust: the cooler blows towards the microSD side.
    for i in range(8):
        y = 26.0 + i * 3.7
        m -= box(OUT[0] - 1, y, P + 6.0, IN[0] + 1, y + 1.9, P + 15.0)
    for i in range(3):                                                   # and out over the HDMI side
        x = 48.0 + i * 3.7
        m -= box(x, OUT[1] - 1, P + 5.0, x + 1.9, IN[1] + 1, P + 15.0)
    # Screw pilots last, so nothing refills them.
    for x, y in HOLES:
        m -= cyl(x, y, P - 1, P + 15, 1.05)
    m -= port_cuts()
    # Stiffen the slim pillars between the USB and Ethernet openings with ribs that run in between the sockets.
    for y0, y1 in ((18.7, 21.3), (36.8, 39.3)):
        m += box(79.0, y0, P + .1, IN[2] + .5, y1, SHOULDER + 14) ^ outer
    m -= box(OUT[0] - 1, BTN[0] - 3.1, P - 1, IN[0] + 1, BTN[0] + 3.1, BTN[1])   # open-bottomed: the lid passes over the button
    # Lava: grooves down the flanks, cracked right through along the middle so heat (and light) gets out.
    m -= lava_tool(3.6, .10, 1.0, 6, 1.1)
    m -= lava_tool(1.5, .22, .80, 6, 9) - posts_keepout()
    # Name plate.
    mark, mw = logo(11.0)
    m -= on_front(mark, 82.0, P + 3.4, .8)
    room = 82.0 - mw - 4.5 - 1.0
    cap = 6.2
    word, ww = text("ZONTO VOLCANO", cap, 60)
    if ww > room:
        cap *= room / ww
        word, ww = text("ZONTO VOLCANO", cap, 60)
    m -= on_front(word, 82.0 - mw - 4.5, P + 3.4 + (11.0 - cap) / 2, .8)
    return m


def posts_keepout():
    k = Manifold()
    for x, y in HOLES:
        k += cyl(x, y, P, TOP, 4.2)
    return k


def lava_inlay():
    """Fills the grooves flush: print it in orange with a multi-material printer, in the lid's place."""
    outer, inner = lid_shell()
    g = lava_tool(3.6, .10, .97, 6, 1.1) ^ (outer - Manifold.cylinder(6, 60, 60, 12).translate((*FAN, TOP - 4.7)))
    return g - lava_tool(1.5, .22, .80, 6, 9)


def button():
    """Loose plunger: sits in the half-round notch, trapped when the lid closes."""
    y, z = BTN
    m = cyl_x(y, z, OUT[0] - .7, IN[0] + .2, 2.75)
    return m + cyl_x(y, z, IN[0] + .15, IN[0] + 1.35, 3.7)


# ---- what has to fit inside ------------------------------------------------------------------------
def board_proxies():
    b = {"pcb": Manifold.extrude(rrect(0, 0, BX, BY, 3.0), PCB).translate((0, 0, P - PCB))}
    for x, y in HOLES:
        b["pcb"] -= cyl(x, y, 0, P + 1, 1.35)
    b["ethernet"] = box(67, 2.2, P, 88, 18.2, P + 13.6)
    b["usb3"] = box(71, 29.1 - 7.3, P, 88.2, 29.1 + 7.3, P + 16.0)
    b["usb2"] = box(71, 47 - 7.3, P, 88.2, 47 + 7.3, P + 16.0)
    b["usb-c"] = box(11.2 - 4.5, -1.4, P, 11.2 + 4.5, 6.2, P + 3.2)
    b["hdmi0"] = box(25.8 - 3.7, -1.8, P - .4, 25.8 + 3.7, 6.5, P + 3.4)
    b["hdmi1"] = box(39.2 - 3.7, -1.8, P - .4, 39.2 + 3.7, 6.5, P + 3.4)
    b["gpio"] = box(7.1, 49.9, P, 57.9, 55.0, P + 8.6)
    b["mipi"] = box(47.0, .8, P, 57.0, 17, P + 4.2)
    b["pcie"] = box(1.0, 24.7, P, 5.0, 35.4, P + 4.2)
    b["poe"] = box(59.0, 7.0, P, 64.4, 12.1, P + 8.6)
    b["fan-plug"] = box(65.2, 48.8, P, 68.6, 55, P + 7)
    b["power-switch"] = box(-.45, 16.2, P, 3, 20.6, P + 4.1)
    b["microsd"] = box(-1.9, 22.7, P - PCB - 1.6, 14, 33.7, P - PCB)
    b["underside-solder"] = box(7, 6, P - PCB - 3.0, 58, 50, P - PCB) + box(66.5, 3, P - PCB - 3.0, 84, 55, P - PCB)
    # Active Cooler, 13.7 overall including the pins that pass through the board.
    cool = box(6.6, 8.6, P + 1, 27, 48.6, P + 10.6) + box(26.8, 17.9, P + 1, 56.8, 48.0, P + 11.6)
    cool += cyl(3.5, 9.5, P, P + 11.6, 3.2) + cyl(61.5, 46.5, P, P + 11.6, 3.2)
    b["active-cooler"] = cool
    return b


def plug_proxies():
    d = {"usb-c plug": slot_y(11.2, PLUG_Z, 12.4, 7.0, -30, -1.4, 2.0)}
    for i, x in enumerate((25.8, 39.2)):
        d[f"micro-HDMI plug {i}"] = slot_y(x, PLUG_Z, 11.2, 7.8, -30, -1.8, 1.4)
    return d


def tm(m):
    g = m.to_mesh()
    return trimesh.Trimesh(g.vert_properties[:, :3], g.tri_verts, process=True)


def overhang(mesh, limit=57):
    """Area of down-facing skin flatter than `limit` degrees from vertical, off the bed."""
    n, a, c = mesh.face_normals, mesh.area_faces, mesh.triangles_center
    s = (n[:, 2] < -math.sin(math.radians(limit))) & (c[:, 2] > mesh.bounds[0][2] + .3)
    return a[s].sum(), c[s]


def min_wall(mesh, count=6000, seed=1):
    """Thickness sampled by shooting a ray inwards from the skin."""
    pts, fi = trimesh.sample.sample_surface(mesh, count, seed=seed)
    d = -mesh.face_normals[fi]
    loc, ray, _ = mesh.ray.intersects_location(pts + d * 1e-3, d, multiple_hits=False)
    t = np.linalg.norm(loc - pts[ray], axis=1)
    return np.percentile(t, [0.5, 2, 10, 50])


def print_report(m, h=.4):
    """Slice bottom-up. Returns (mid-air starts, longest unsupported reach in mm)."""
    z0, z1 = m.bounding_box()[2], m.bounding_box()[5]
    prev, islands, reach = m.slice(z0 + h / 2), [], 0.0
    for z in np.arange(z0 + h * 1.5, z1, h):
        cur = m.slice(z)
        free = cur - prev.offset(h * 1.4, quality=12)
        for c in free.decompose():
            if c.area() < .15: continue
            # A piece that touches nothing below it, not even as a bridge or ledge, starts in mid-air.
            whole = [k for k in cur.decompose() if (k ^ c).area() > 0]
            if all((k ^ prev).area() < 1e-3 for k in whole) and c.area() > .4:
                islands.append((round(float(z), 1), round(c.area(), 2)))
            d = 0.0
            while (c := c.offset(-.5, quality=12)).area() > 1e-3: d += .5
            reach = max(reach, d)
        prev = cur
    return islands, reach


def check(parts):
    bad = 0
    def say(ok, what):
        nonlocal bad
        bad += not ok
        print(("  ok    " if ok else "  FAIL  ") + what)
    for name, m in parts.items():
        t = tm(m)
        solids = len(m.decompose())
        say(t.is_watertight and t.is_winding_consistent, f"{name}: watertight ({len(t.faces)} faces, {solids} solid(s), {m.volume() / 1000:.1f} cm3)")
        if name != "lava-inlay":
            say(solids == 1, f"{name}: one connected piece")
    b, l, k = parts["base"], parts["lid"], parts["button"]
    say((b ^ l).volume() < 1e-3, "base and lid don't overlap")
    for n, p in {**board_proxies(), **plug_proxies()}.items():
        for cn, c in (("base", b), ("lid", l), ("button", k)):
            v = (c ^ p).volume()
            if v > 1e-3 or cn == "lid":
                say(v <= 1e-3, f"{n} clears the {cn}" + (f" (clash {v:.2f} mm3)" if v > 1e-3 else ""))
    # Assembly: the populated board lowers straight into the base, then the lid lowers over it.
    allb = sum(board_proxies().values(), Manifold())
    say(all((b ^ allb.translate((0, 0, dz))).volume() < 1e-3 for dz in np.arange(0, 20, 1.0)), "board drops straight into the base")
    say(all((l.translate((0, 0, dz)) ^ (allb + k)).volume() < 1e-3 for dz in np.arange(0, 30, 1.0)), "lid lowers straight over the board and button")
    say((k ^ (b + l)).volume() < 1e-3, "button moves freely in its hole")
    push = k.translate((0.9, 0, 0)) ^ board_proxies()["power-switch"]
    say(push.volume() > 0 and (k.translate((-3, 0, 0)) ^ (b + l)).volume() > 0, "button reaches the switch and can't fall out")
    for n in ("base", "lid", "button"):
        m = parts[n] if n != "button" else parts[n].rotate((0, 90, 0))
        isl, reach = print_report(m)
        say(not isl, f"{n}: no layer starts in mid-air" + (f" {isl[:6]}" if isl else ""))
        say(reach <= 4.5, f"{n}: widest bridge or ledge reaches {reach:.1f} mm from support")
    return bad


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default=os.path.join(HERE, "stl"))
    ap.add_argument("--check-only", action="store_true")
    ap.add_argument("--preview", help="also write the parts in their assembled position to this folder")
    a = ap.parse_args()
    parts = {"base": base(), "lid": lid(), "button": button(), "lava-inlay": lava_inlay()}
    parts = {k: v.simplify(.012) for k, v in parts.items()}   # below what a printer can resolve; checks run on the result
    bad = check(parts)
    for n in ("base", "lid"):
        t = tm(parts[n])
        area, where = overhang(t)
        print(f"  info  {n}: size {np.round(t.extents, 1)}, skin flatter than 57 deg {area:.0f} mm2, wall p0.5/p2/p10/p50 {np.round(min_wall(t), 2)}")
    if not a.check_only:
        os.makedirs(a.out, exist_ok=True)
        drop = lambda m: m.translate((0, 0, -m.bounding_box()[2]))
        flat = drop(parts["button"].rotate((0, 90, 0)))       # flange on the bed
        bb = flat.bounding_box()
        flat = flat.translate((-(bb[0] + bb[3]) / 2, -(bb[1] + bb[4]) / 2, 0))
        plate = parts["base"] + drop(parts["lid"]).translate((0, 72, 0)) + flat.translate((100, 28, 0))
        for n, m in {"zonto-volcano-base": parts["base"], "zonto-volcano-lid": drop(parts["lid"]), "zonto-volcano-button": flat,
                     "zonto-volcano-lava-inlay": parts["lava-inlay"].translate((0, 0, -P)), "zonto-volcano-print-plate": plate}.items():
            tm(m).export(os.path.join(a.out, n + ".stl"))
        print("  wrote", a.out)
    if a.preview:
        os.makedirs(a.preview, exist_ok=True)
        for n, m in {**parts, "board": sum(board_proxies().values(), Manifold())}.items():
            tm(m).export(os.path.join(a.preview, n + ".stl"))
    print("FAILED" if bad else "all fit checks passed")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
