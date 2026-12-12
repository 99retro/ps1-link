#!/usr/bin/env python3
"""Draws the project's pixel art: the console with its memory card and the Link, the icons of the
Link's page, the pad's four buttons and the logo. Python alone, no image library.

    python3 tools/pixel_art.py            writes docs/img/px/*.png, sprites.css, docs/icon.png and docs/brand/logo-mark.png
    python3 tools/pixel_art.py --check    fails if what is on disk is not what this draws

sprites.css holds the small ones as data: URLs in custom properties; the same block is pasted in
docs/index.html and firmware/web/index.html between /*<sprites>*/ and /*</sprites>*/, and --check
also holds the two pages to the same kit (their CSS between /*<kit>*/ and /*</kit>*/).
"""
import base64, os, struct, sys, zlib

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
OUT = os.path.join(ROOT, "docs", "img", "px")

# The palette: the console's grey plastic, the black of a TV that is off, and the pad's four colours.
INK = "#17171f"
G0, G1, G2, G3, G4, G5 = "#f1f1f5", "#dcdce4", "#c6c6d0", "#a9a9b8", "#80808f", "#565664"
TRI, CIR, CRS, SQR = "#2fd6a2", "#ff5a5f", "#6fa8ff", "#ff7ad9"
GOLD, GOLD2, GOLD3 = "#ffd23e", "#f0a020", "#a86410"
LED = "#52ff7a"
PCB, PCB2 = "#1f9a5a", "#157043"


def rgb(colour):
    return tuple(int(colour[i:i + 2], 16) for i in (1, 3, 5))


class Art:
    def __init__(self, w, h):
        self.w, self.h, self.px = w, h, [[None] * w for _ in range(h)]

    def dot(self, x, y, c):
        if 0 <= x < self.w and 0 <= y < self.h:
            self.px[y][x] = c

    def rect(self, x, y, w, h, c):
        for j in range(y, y + h):
            for i in range(x, x + w):
                self.dot(i, j, c)

    def box(self, x, y, w, h, c, edge=INK):
        self.rect(x, y, w, h, edge)
        self.rect(x + 1, y + 1, w - 2, h - 2, c)

    def oval(self, cx, cy, rx, ry, c, edge=None):
        """A filled ellipse on half-pixel centres, with an outline one pixel wide when edge is given."""
        inside = lambda i, j: ((i - cx) / rx) ** 2 + ((j - cy) / ry) ** 2 <= 1.0
        for j in range(int(cy - ry) - 1, int(cy + ry) + 2):
            for i in range(int(cx - rx) - 1, int(cx + rx) + 2):
                if inside(i, j):
                    rim = edge and not (inside(i - 1, j) and inside(i + 1, j) and inside(i, j - 1) and inside(i, j + 1))
                    self.dot(i, j, edge if rim else c)

    def rows(self, x, y, lines, colours):
        for j, line in enumerate(lines):
            for i, ch in enumerate(line):
                if ch in colours:
                    self.dot(x + i, y + j, colours[ch])

    def png(self, scale=1):
        rows = [[c for c in row for _ in range(scale)] for row in self.px for _ in range(scale)]
        raw = b"".join(b"\0" + b"".join(bytes(rgb(c)) + b"\xff" if c else b"\0\0\0\0" for c in row) for row in rows)
        def chunk(kind, data):
            return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))
        return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", self.w * scale, self.h * scale, 8, 6, 0, 0, 0))
                + chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))


def card(a, x, y):
    """A memory card standing up, 12 by 16: the grip, the label, the contacts."""
    a.box(x, y, 12, 16, G4)
    a.rect(x + 1, y + 1, 10, 1, G3)
    for j in (3, 5):
        a.rect(x + 2, y + j, 8, 1, G5)
    a.box(x + 2, y + 7, 8, 5, CRS, G5)
    a.rect(x + 3, y + 8, 3, 1, G0)
    a.rect(x + 2, y + 13, 8, 2, G5)
    for i in (3, 5, 7, 9):
        a.dot(x + i, y + 14, GOLD)


def console():
    """The console from above and in front, a card in slot 1, and the Link on the card's cable."""
    a = Art(112, 74)
    for i in range(6, 106):                                    # its shadow on the shelf
        for j in (60, 61):
            if (i + j) % 2 == 0:
                a.dot(i, j, "#07070c")
    a.box(4, 4, 104, 42, G2)                                   # the top
    a.rect(5, 5, 102, 1, G0); a.rect(5, 5, 1, 40, G0)
    a.rect(5, 44, 102, 1, G3); a.rect(106, 6, 1, 39, G3)
    a.box(4, 45, 104, 15, G3)                                  # the front
    a.rect(5, 46, 102, 1, G1); a.rect(5, 57, 102, 2, G4)
    a.oval(58, 23.5, 29, 16.5, G1, G4)                         # the lid
    a.oval(58, 23.5, 26, 14, G2, G3)
    a.oval(58, 23.5, 9, 5, G1, G3)
    a.rect(50, 5, 17, 2, G4)                                   # its hinge
    a.oval(15, 36, 6.5, 4.5, G3, G5); a.oval(15, 35, 5, 3, G1, G4)      # POWER
    a.rect(23, 31, 3, 2, INK); a.rect(24, 31, 1, 1, LED); a.dot(24, 32, "#1f9a3a")
    a.oval(13, 22, 4.5, 3.2, G3, G5); a.oval(13, 21.5, 3, 1.8, G1, G4)  # RESET
    a.oval(99, 36, 6.5, 4.5, G3, G5); a.oval(99, 35, 5, 3, G1, G4)      # OPEN
    for x in (26, 66):                                         # two card slots over two controller ports
        a.box(x, 47, 20, 4, "#2a2a34", G5)
        a.box(x - 2, 52, 24, 6, "#2a2a34", G5)
        a.rect(x, 54, 20, 2, "#44444f")
        for i in range(x + 1, x + 19, 2):
            a.dot(i, 54, G4)
    a.box(29, 46, 14, 9, G4)                                   # the card in slot 1, seen from its end
    a.rect(30, 47, 12, 1, G3); a.rect(31, 49, 10, 3, CRS); a.rect(32, 50, 3, 1, G0)
    wire, wire2 = "#4a4a58", "#2c2c36"
    for j in range(55, 68):                                    # the cable
        a.rect(35, j, 2, 1, wire); a.dot(36, j, wire2)
    a.rect(35, 67, 21, 2, wire); a.rect(35, 68, 21, 1, wire2)
    a.box(56, 62, 26, 12, PCB)                                 # the Link
    a.rect(57, 72, 24, 1, PCB2)
    a.box(53, 65, 5, 6, G3, G5)                                # its USB socket
    a.box(60, 64, 9, 8, "#30303a", "#101016"); a.rect(62, 66, 5, 4, G4)   # the module, under its can
    for i in (71, 73, 75, 77, 79):
        a.dot(i, 64, GOLD); a.dot(i, 71, GOLD)
    a.rect(72, 66, 6, 3, "#101016"); a.dot(74, 67, LED)
    waves = ["..pppp....", ".p....p...", "p..bbb..p.", "..b...b..p", ".b..gg..b.", "...g..g..b", "..g....g..", "....rr....", "....rr...."]
    a.rows(86, 59, waves, {"p": SQR, "b": CRS, "g": TRI, "r": CIR})
    return a


def tv_scene():
    """What the TV in the hero shows behind the balloon: a castle corridor in a few flat colours,
    160 by 120, half the console's 320 by 240."""
    W = 160
    a = Art(W, 120)
    a.rect(0, 0, W, 120, "#0b0b1c")
    walls = ["#12122b", "#16163a", "#1b1b47", "#202055", "#262663", "#2c2c70"]
    for j in range(0, 80):                                     # the wall, darker towards the top, dithered between bands
        for i in range(W):
            band = j // 16
            a.dot(i, j, walls[band + 1] if (i + j) % 2 == 0 and j % 16 > 11 else walls[band])
    for x in range(8, W, 40):                                  # arched windows
        a.rect(x, 34, 18, 46, "#0a0a18"); a.oval(x + 8.5, 35, 9, 9, "#0a0a18")
        a.rect(x + 2, 36, 14, 42, "#243a7a"); a.oval(x + 8.5, 37, 7, 7, "#243a7a")
        a.rect(x + 8, 30, 2, 50, "#0a0a18"); a.rect(x + 2, 52, 14, 2, "#0a0a18")
    a.oval(101, 44, 4.5, 4.5, "#e9e6c8")                       # the moon in one of them
    for x in range(30, W, 40):                                 # columns
        a.rect(x, 26, 8, 62, "#3a3a55"); a.rect(x, 26, 2, 62, "#55557a"); a.rect(x + 6, 26, 2, 62, "#26263c")
        a.rect(x - 2, 24, 12, 3, "#55557a"); a.rect(x - 2, 85, 12, 3, "#55557a")
    a.rect(0, 88, W, 32, "#1a1422")                            # the floor, in tiles
    for j in range(88, 120, 8):
        a.rect(0, j, W, 1, "#2e2438")
        for i in range((j // 8) % 2 * 12, W, 24):
            a.rect(i, j, 1, 8, "#2e2438")
    a.rect(0, 88, W, 2, "#4a3a5a")
    hero = ["....ww....", "...wwww...", "...wffw...", "...kffk...", "..kkkkkk..", ".kkkrrkkk.", ".kkkrrkkk.", ".kfkkkkfk.",
            "..kkkkkk..", "..kkkkkk..", "..kk..kk..", "..kk..kk..", "..kk..kk..", ".kkk..kkk."]
    a.rows(52, 74, hero, {"w": "#e8e8f0", "f": "#f0c8a8", "k": "#101018", "r": "#b01830"})
    a.rect(44, 82, 8, 1, "#c8c8d8")                            # his sword
    bat = ["#.....#", "##.#.##", "#######", ".#.#.#."]
    a.rows(96, 62, bat, {"#": "#4a2a6a"}); a.rows(132, 70, bat, {"#": "#4a2a6a"})
    a.rect(5, 108, 42, 5, "#101018"); a.rect(6, 109, 28, 3, "#d03040"); a.rect(34, 109, 12, 3, "#40202a")   # a life bar
    return a


def frame(fill, hi, lo, edge=INK, deep=1):
    """A 9 by 9 frame for border-image (slice 4): outline with the corners cut, a lit edge, a shaded one."""
    a = Art(9, 9)
    a.rect(1, 0, 7, 9, edge); a.rect(0, 1, 9, 7, edge)
    a.rect(1, 1, 7, 7, fill)
    a.rect(1, 1, 7, 1, hi); a.rect(1, 1, 1, 7, hi)
    a.rect(2, 8 - deep, 6, deep, lo); a.rect(7, 2, 1, 6, lo)
    return a


def sky():
    """The backdrop: night blue falling to black, in six colours with an ordered dither. 4 wide, tiled."""
    steps = ["#232a7a", "#1d2266", "#181b52", "#14153e", "#10102a", "#0d0d16"]
    bayer = [[0, 8, 2, 10], [12, 4, 14, 6], [3, 11, 1, 9], [15, 7, 13, 5]]
    a = Art(4, 240)
    for j in range(240):
        at = j / 240 * (len(steps) - 1)
        for i in range(4):
            a.dot(i, j, steps[min(len(steps) - 1, int(at) + (at - int(at) > (bayer[j % 4][i] + .5) / 16))])
    return a


def icon_phone():
    a = Art(16, 16)
    a.box(3, 0, 10, 16, G5)
    a.rect(4, 2, 8, 10, "#101830"); a.rect(5, 3, 6, 2, CRS); a.rect(5, 6, 6, 1, G3); a.rect(5, 8, 4, 1, G3); a.rect(5, 10, 3, 1, GOLD)
    a.rect(7, 13, 2, 1, G2)
    return a


def cap():
    """A pad button with nothing on it: the number of a step goes there."""
    a = button("tri")
    a.rect(3, 3, 9, 9, "#2d2d38")
    return a


def icon_card():
    a = Art(16, 16)
    card(a, 2, 0)
    return a


def icon_trophy():
    a = Art(16, 16)
    cup = ["...oooooooooo...", ".ooYYYYYYYYYYoo.", "oYoYWYYYYYYDoYo.", "oYoYWYYYYYYDoYo.", "oYoYWYYYYYYDoYo.", ".ooYWYYYYYYDoo..",
           "...oYYYYYYDo....", "....oYYYYDo.....", ".....oYYDo......", "......oYo.......", "......oYo.......", ".....oYYDo......",
           "...ooooooooo....", "...oDDDDDDDo....", "...ooooooooo....", "................"]
    a.rows(0, 0, cup, {"o": INK, "Y": GOLD, "W": "#fff4c0", "D": GOLD2})
    return a


def icon_console():
    a = Art(16, 16)
    a.box(0, 3, 16, 8, G2); a.rect(1, 4, 14, 1, G0)
    a.box(0, 10, 16, 4, G3)
    a.oval(8.5, 6.5, 4, 2.5, G1, G4)
    a.dot(2, 8, G5); a.dot(3, 8, LED); a.dot(13, 8, G5)
    a.rect(3, 11, 4, 1, "#2a2a34"); a.rect(9, 11, 4, 1, "#2a2a34")
    return a


GLYPHS = {
    "tri": (TRI, ["....#....", "....#....", "...#.#...", "...#.#...", "..#...#..", "..#...#..", ".#.....#.", ".#######.", "........."]),
    "cir": (CIR, ["..#####..", ".#.....#.", "#.......#", "#.......#", "#.......#", "#.......#", "#.......#", ".#.....#.", "..#####.."]),
    "crs": (CRS, ["#.......#", ".#.....#.", "..#...#..", "...#.#...", "....#....", "...#.#...", "..#...#..", ".#.....#.", "#.......#"]),
    "sqr": (SQR, ["#########", "#.......#", "#.......#", "#.......#", "#.......#", "#.......#", "#.......#", "#.......#", "#########"]),
}


def button(name):
    """One of the pad's buttons, 15 by 15: a dark cap with its symbol."""
    colour, glyph = GLYPHS[name]
    a = Art(15, 15)
    cap = ["....ooooooo....", "..ooKKKKKKKoo..", ".oKKKKKKKKKKKo.", ".oKKKKKKKKKKKo.", "oKKKKKKKKKKKKKo", "oKKKKKKKKKKKKKo", "oKKKKKKKKKKKKKo",
           "oKKKKKKKKKKKKKo", "oKKKKKKKKKKKKKo", "oKKKKKKKKKKKKKo", "oKKKKKKKKKKKKKo", ".oKKKKKKKKKKKo.", ".oKKKKKKKKKKKo.", "..ooKKKKKKKoo..", "....ooooooo...."]
    a.rows(0, 0, cap, {"o": "#05050a", "K": "#2d2d38"})
    a.rect(4, 2, 7, 1, "#4a4a58")
    a.rows(3, 3, glyph, {"#": colour})
    return a


# ---- the logo: the pad's four symbols as one chain, and the name under it, all in blocks.
# Each symbol is 13 blocks square and starts 10 after the one before; where two meet, the left one
# is in front above the middle and the right one below it, which is what makes them links.
SYMBOL = {
    "tri": ["......#......", ".....###.....", ".....###.....", "....##.##....", "....##.##....", "...##...##...", "...##...##...",
            "..##.....##..", "..##.....##..", ".##.......##.", ".##.......##.", "#############", "#############"],
    "cir": ["....#####....", "..#########..", ".###.....###.", ".##.......##.", "##.........##", "##.........##", "##.........##",
            "##.........##", "##.........##", ".##.......##.", ".###.....###.", "..#########..", "....#####...."],
    "crs": ["##.........##", "###.......###", ".###.....###.", "..###...###..", "...###.###...", "....#####....", ".....###.....",
            "....#####....", "...###.###...", "..###...###..", ".###.....###.", "###.......###", "##.........##"],
    "sqr": ["#############", "#############", "##.........##", "##.........##", "##.........##", "##.........##", "##.........##",
            "##.........##", "##.........##", "##.........##", "##.........##", "#############", "#############"],
}
LETTER = {"P": ["#####", "#...#", "#...#", "#####", "#....", "#....", "#...."], "S": ["#####", "#....", "#....", "#####", "....#", "....#", "#####"],
          "1": ["..#..", ".##..", "..#..", "..#..", "..#..", "..#..", ".###."], "L": ["#....", "#....", "#....", "#....", "#....", "#....", "#####"],
          "I": ["###", ".#.", ".#.", ".#.", ".#.", ".#.", "###"], "N": ["#...#", "##..#", "###.#", "#.###", "#..##", "#...#", "#...#"],
          "K": ["#..##", "#.##.", "###..", "##...", "###..", "#.##.", "#..##"], " ": ["..", "..", "..", "..", "..", "..", ".."]}
SMALL = {"tri": ["...#...", "...#...", "..#.#..", "..#.#..", ".#...#.", ".#...#.", "#######"], "cir": [".#####.", "#.....#", "#.....#", "#.....#", "#.....#", "#.....#", ".#####."],
         "crs": ["#.....#", ".#...#.", "..#.#..", "...#...", "..#.#..", ".#...#.", "#.....#"], "sqr": ["#######", "#.....#", "#.....#", "#.....#", "#.....#", "#.....#", "#######"]}
PAD_COLOUR = {"tri": TRI, "cir": CIR, "crs": CRS, "sqr": SQR}
CHAIN_W, CHAIN_H, NAME_W = 43, 13, 41


def chain():
    """The four symbols linked: {name: set of (x, y) blocks}, y down, 43 by 13."""
    names = ("tri", "cir", "crs", "sqr")
    grid = {k: {(n * 10 + i, j) for j, row in enumerate(SYMBOL[k]) for i, c in enumerate(row) if c == "#"} for n, k in enumerate(names)}
    for a, b in zip(names, names[1:]):
        both = grid[a] & grid[b]
        grid[b] -= {c for c in both if c[1] < 6.5}
        grid[a] -= {c for c in both if c[1] > 6.5}
    for k, cells in grid.items():                              # a crossing can leave a crumb: only the largest piece stays
        left, best = set(cells), set()
        while left:
            todo, piece = [left.pop()], set()
            while todo:
                c = todo.pop(); piece.add(c)
                for d in ((1, 0), (-1, 0), (0, 1), (0, -1)):
                    n = (c[0] + d[0], c[1] + d[1])
                    if n in left:
                        left.discard(n); todo.append(n)
            best = max(best, piece, key=len)
        grid[k] = best
    return grid


def name(x0=0, y0=0, text="PS1 LINK"):
    cells, x = set(), x0
    for ch in text:
        cells |= {(x + i, y0 + j) for j, row in enumerate(LETTER[ch]) for i, c in enumerate(row) if c == "#"}
        x += len(LETTER[ch][0]) + 1
    return cells


def logo_blocks(layout):
    """{name: blocks} and the size, for "mark" (the chain), "stacked" (the chain over the name) and "wide" (on one line)."""
    blocks = chain()
    if layout == "stacked":
        blocks["ink"] = name((CHAIN_W - NAME_W) // 2, CHAIN_H + 3); return blocks, (CHAIN_W, CHAIN_H + 3 + 7)
    if layout == "wide":
        blocks["ink"] = name(CHAIN_W + 5, 3); return blocks, (CHAIN_W + 5 + NAME_W, CHAIN_H)
    return blocks, (CHAIN_W, CHAIN_H)


def logo_art(layout, ink=G0):
    blocks, (w, h) = logo_blocks(layout)
    a = Art(w, h)
    for k, cells in blocks.items():
        for x, y in cells:
            a.dot(x, y, PAD_COLOUR.get(k, ink))
    return a


def logo_svg(layout, ink):
    """The same as a drawing that scales: one rectangle per run of blocks."""
    blocks, (w, h) = logo_blocks(layout)
    out = '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 %d %d" shape-rendering="crispEdges">' % (w, h)
    for k, cells in blocks.items():
        d = ""
        for y in range(h):
            xs = sorted(x for x, yy in cells if yy == y); i = 0
            while i < len(xs):
                j = i
                while j + 1 < len(xs) and xs[j + 1] == xs[j] + 1:
                    j += 1
                d += "M%d %dh%dv1h-%dz" % (xs[i], y, j - i + 1, j - i + 1); i = j + 1
        out += '<path fill="%s" d="%s"/>' % (PAD_COLOUR.get(k, ink), d)
    return (out + "</svg>\n").encode()


def logo():
    """The square one, 32 by 32, for a browser tab or an app: the four symbols where the pad has them, on a dark tile."""
    a = Art(32, 32)
    a.rect(2, 0, 28, 32, "#05050a"); a.rect(0, 2, 32, 28, "#05050a"); a.rect(1, 1, 30, 30, "#05050a")
    a.rect(2, 1, 28, 30, INK); a.rect(1, 2, 30, 28, INK)
    a.rect(3, 1, 26, 1, "#34344a"); a.rect(1, 3, 1, 26, "#34344a")
    for k, (x, y) in {"tri": (13, 4), "cir": (21, 12), "crs": (13, 21), "sqr": (4, 12)}.items():
        a.rows(x, y, SMALL[k], {"#": PAD_COLOUR[k]})
    return a


SPRITES = {"console": console, "tv-scene": tv_scene, "card": icon_card, "trophy": icon_trophy, "system": icon_console,
           "phone": icon_phone, "cap": cap, "sky": sky, "logo-wide": lambda: logo_art("wide", "#f4f4f8"),
           "tri": lambda: button("tri"), "cir": lambda: button("cir"), "crs": lambda: button("crs"), "sqr": lambda: button("sqr"), "logo": logo,
           # frames, for border-image: the console's plastic, a key and the same pressed, a screen, a field, the TV's dark plastic
           "plastic": lambda: frame(G2, G0, G4), "key": lambda: frame(G1, G0, G4, deep=2), "key-down": lambda: frame(G3, G5, G1),
           "screen": lambda: frame("#0c0c14", "#000000", "#34344a"), "field": lambda: frame(G0, G4, "#ffffff"),
           "dark": lambda: frame("#33333f", "#58586c", "#1c1c26", deep=2)}
INLINE = ("card", "trophy", "system", "phone", "cap", "sky", "tri", "cir", "crs", "sqr", "logo", "logo-wide", "console", "tv-scene",
          "plastic", "key", "key-down", "screen", "field", "dark")


def files():
    out = {name + ".png": draw().png() for name, draw in SPRITES.items()}
    out["../../icon.png"] = logo().png(2)                      # the browser tab
    # the logo, for whoever writes about the project: "dark" is for dark backgrounds (the name in white), "light" for light ones
    out["../../brand/logo-icon.png"] = logo().png(8)
    out["../../brand/logo-mark.png"] = logo_art("mark").png(16); out["../../brand/logo-mark.svg"] = logo_svg("mark", G0)
    for theme, ink in (("dark", "#f4f4f8"), ("light", INK)):
        out["../../brand/logo-%s.png" % theme] = logo_art("stacked", ink).png(16); out["../../brand/logo-%s.svg" % theme] = logo_svg("stacked", ink)
        out["../../brand/logo-wide-%s.png" % theme] = logo_art("wide", ink).png(12); out["../../brand/logo-wide-%s.svg" % theme] = logo_svg("wide", ink)
    css = "".join("--px-%s:url(data:image/png;base64,%s);" % (name, base64.b64encode(out[name + ".png"]).decode()) for name in INLINE)
    out["sprites.css"] = ("/*<sprites>*/:root{" + css + "}/*</sprites>*/\n").encode()
    return out


if __name__ == "__main__":
    made, stale = files(), []
    for name, data in made.items():
        path = os.path.join(OUT, name)
        if "--check" in sys.argv:
            if not os.path.exists(path) or open(path, "rb").read() != data:
                stale.append(name)
        else:
            os.makedirs(OUT, exist_ok=True)
            open(path, "wb").write(data)
    if "--check" in sys.argv:                                  # the two pages wear the same sprites and the same kit
        cut = lambda text, name: text[text.index("/*<%s>*/" % name):text.index("/*</%s>*/" % name)]
        site = open(os.path.join(ROOT, "docs", "index.html"), encoding="utf-8").read()
        link = open(os.path.join(ROOT, "firmware", "web", "index.html"), encoding="utf-8").read()
        sprites = cut(made["sprites.css"].decode(), "sprites")
        stale += [where + ": sprites" for where, page in (("docs/index.html", site), ("firmware/web/index.html", link)) if cut(page, "sprites") != sprites]
        if cut(site, "kit") != cut(link, "kit"):
            stale.append("the kit of docs/index.html and of firmware/web/index.html differ")
    if stale:
        sys.exit("not what tools/pixel_art.py draws: " + ", ".join(stale))
    print(len(made), "files,", sum(map(len, made.values())), "bytes")
