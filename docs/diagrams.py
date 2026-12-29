#!/usr/bin/env python3
"""Draws the pictures of the documentation: docs/diagrams.py writes docs/images/*.svg.

The positions and what is said about them were checked with the engine itself.
"""
import os
from html import escape

OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "images")
PAPER, INK, SOFT = "#fbf8f1", "#2b2b2b", "#6b665c"
WOOD, LINE = "#e9cb93", "#8a6a35"
RED, BLUE, GREEN, GOLD = "#c0392b", "#1f5fa8", "#2e7d4f", "#b7791f"
FONT = 'font-family="Helvetica,Arial,sans-serif"'


class Picture:
    def __init__(self, width, height, title):
        self.size, self.title, self.parts = (width, height), title, []

    def add(self, text):
        self.parts.append(text)

    def rect(self, x, y, w, h, fill, stroke="none", r=6, width=1.5, extra=""):
        self.add(f'<rect x="{x}" y="{y}" width="{w}" height="{h}" rx="{r}" fill="{fill}" stroke="{stroke}" '
                 f'stroke-width="{width}" {extra}/>')

    def line(self, x1, y1, x2, y2, color=INK, width=1.5, extra=""):
        self.add(f'<line x1="{x1}" y1="{y1}" x2="{x2}" y2="{y2}" stroke="{color}" stroke-width="{width}" {extra}/>')

    def arrow(self, x1, y1, x2, y2, color=INK):
        self.line(x1, y1, x2, y2, color, 1.8, 'marker-end="url(#tip)"')

    def circle(self, x, y, r, fill, stroke="none", width=1.5, extra=""):
        self.add(f'<circle cx="{x}" cy="{y}" r="{r}" fill="{fill}" stroke="{stroke}" stroke-width="{width}" {extra}/>')

    def text(self, x, y, text, size=14, color=INK, anchor="middle", weight="normal"):
        for i, row in enumerate(str(text).split("\n")):
            self.add(f'<text x="{x}" y="{y + i * size * 1.3:.1f}" font-size="{size}" fill="{color}" '
                     f'text-anchor="{anchor}" font-weight="{weight}" {FONT}>{escape(row)}</text>')

    def save(self, name):
        w, h = self.size
        with open(os.path.join(OUT, name + ".svg"), "w") as f:
            f.write(f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {w} {h}" width="{w}" height="{h}" role="img">\n'
                    f"<title>{escape(self.title)}</title>\n"
                    '<defs><marker id="tip" viewBox="0 0 10 10" refX="9" refY="5" markerWidth="7" markerHeight="7" '
                    f'orient="auto"><path d="M0 0L10 5L0 10z" fill="{INK}"/></marker></defs>\n'
                    f'<rect width="{w}" height="{h}" rx="10" fill="{PAPER}"/>\n' + "\n".join(self.parts) + "\n</svg>\n")


class Board:
    """The part of a board from column x0 and row y0 on; the engine's coordinates."""

    def __init__(self, picture, left, top, x0, y0, columns, rows, cell=30, size=15):
        self.p, self.left, self.top, self.x0, self.y0, self.cell = picture, left, top, x0, y0, cell
        self.width, self.height = columns * cell, rows * cell
        picture.rect(left, top, columns * cell, rows * cell, WOOD, LINE, 4)
        for i in range(columns):
            if 0 <= x0 + i < size:
                x = self.at(x0 + i, 0)[0]
                picture.line(x, top + (cell / 2 if y0 == 0 else 0), x, top + rows * cell - (cell / 2 if y0 + rows == size else 0), LINE, 0.8)
        for i in range(rows):
            if 0 <= y0 + i < size:
                y = self.at(0, y0 + i)[1]
                picture.line(left + (cell / 2 if x0 == 0 else 0), y, left + columns * cell - (cell / 2 if x0 + columns == size else 0), y, LINE, 0.8)

    def at(self, x, y):
        return self.left + (x - self.x0 + 0.5) * self.cell, self.top + (y - self.y0 + 0.5) * self.cell

    def stone(self, x, y, black, label="", ring=None):
        cx, cy = self.at(x, y)
        assert self.left < cx < self.left + self.width and self.top < cy < self.top + self.height
        self.p.circle(cx, cy, self.cell * 0.43, "#222" if black else "#fdfdfd", ring or "#444", 3 if ring else 1)
        if label != "":
            self.p.text(cx, cy + 4.5, label, 13, "#fff" if black else "#111", weight="bold")

    def stones(self, cells, black):
        for x, y in cells:
            self.stone(x, y, black)

    def mark(self, x, y, color, label="", dashed=False):
        cx, cy = self.at(x, y)
        self.p.circle(cx, cy, self.cell * 0.38, PAPER, color, 2.5, 'stroke-dasharray="4 3"' if dashed else "")
        if label != "":
            self.p.text(cx, cy + 4.5, label, 13, color, weight="bold")


def shapes():
    rows = [("...XX?.....", "Three", "open three", "Threatens to become an open four next move", GOLD),
            ("...OX?X....", "Three", "blocked three", "One end is closed: it can only become a simple four", SOFT),
            ("..OXX?X....", "Four", "four", "One cell completes five. The opponent must block it", GOLD),
            ("...XX?X....", "Open four", "open four", "Two cells complete five. Only one can be blocked", RED),
            (".XX.X?XX...", "Open four", "open four", "Also two completing cells (freestyle rule only)", RED),
            ("...XX?XX...", "Five", "five", "The game is won", GREEN)]
    p = Picture(860, 70 + 56 * len(rows), "What a line becomes when black plays the marked cell")
    p.text(24, 34, "What does this line become if black plays the marked cell?", 18, anchor="start", weight="bold")
    for i, (line, _, name, why, color) in enumerate(rows):
        b = Board(p, 24, 56 + 56 * i, 5, 5, 11, 1, 34, size=99)
        for x, c in enumerate(line):
            if c in "XO":
                b.stone(x + 5, 5, c == "X")
            elif c == "?":
                b.mark(x + 5, 5, color, "?")
        p.text(416, 70 + 56 * i, name, 16, color, "start", "bold")
        p.text(416, 90 + 56 * i, why, 13, SOFT, "start")
    p.save("shapes")


def double_threats():
    p = Picture(860, 300, "Three ways to make two threats with one move")
    p.text(24, 34, "One move, two threats: black plays the marked cell", 18, anchor="start", weight="bold")
    cases = [("Double three", "Strong, but not yet decided:\na four of the opponent's own can interrupt it", [(5, 7), (6, 7), (7, 5), (7, 6)], [], GOLD),
             ("Four and three", "Usually wins: once the four is blocked,\nthe three becomes an open four", [(4, 7), (5, 7), (6, 7), (7, 5), (7, 6)], [(3, 7)], GOLD),
             ("Double four", "Two cells complete five:\nas good as an open four", [(4, 7), (5, 7), (6, 7), (7, 4), (7, 5), (7, 6)], [(3, 7), (7, 3)], RED)]
    for i, (name, why, own, other, color) in enumerate(cases):
        b = Board(p, 62 + 280 * i, 54, 2, 3, 7, 6, 26)
        b.stones(own, True)
        b.stones(other, False)
        b.mark(7, 7, color, "?")
        p.text(153 + 280 * i, 236, name, 16, color, weight="bold")
        p.text(153 + 280 * i, 257, why, 12.5, SOFT)
    p.save("double-threats")


def defences():
    p = Picture(860, 420, "The moves that stop an open three")
    p.text(24, 34, "White has an open three. Which black moves can still hold?", 18, anchor="start", weight="bold")
    whites = [(6, 7), (7, 7), (8, 7)]
    b = Board(p, 24, 56, 0, 2, 13, 11, 28)
    # What the engine used to try: every cell that sees the first open-four cell.
    seen = {(5 + k * dx, 7 + k * dy) for dx, dy in ((1, 0), (0, 1), (1, 1), (1, -1)) for k in range(-5, 6)}
    for x, y in sorted(seen - set(whites)):
        cx, cy = b.at(x, y)
        p.circle(cx, cy, 7, SOFT, extra='opacity="0.55"')
    b.stones(whites, False)
    p.text(206, 390, "Up to v0.5: 38 candidates (grey),\nof which the 12 most promising were tried", 13, SOFT)
    b = Board(p, 470, 56, 0, 2, 13, 11, 28)
    b.stones(whites, False)
    for x in (5, 9):
        b.mark(x, 7, GREEN, "✓")
    p.text(652, 390, "Since v0.6: exactly the 2 moves that work,\nplus any four of black's own", 13, GREEN)
    p.save("defences")


def forced_win(name, title, y0, moves, line, before, after):
    p = Picture(860, 470, title)
    p.text(24, 34, title, 18, anchor="start", weight="bold")
    for i, numbers in enumerate((False, True)):
        b = Board(p, 24 + 426 * i, 54, 1, y0, 13, 12, 29.7)
        for k, (x, y) in enumerate(moves):
            b.stone(x, y, k % 2 == 0)
        if numbers:
            for k, (x, y) in enumerate(line):
                b.stone(x, y, k % 2 == 1, k + 1, RED if k == len(line) - 1 else None)
    p.text(217, 434, before, 13, SOFT)
    p.text(643, 434, after, 13, SOFT)
    p.save(name)


def cells(text):
    return [tuple(map(int, c.strip("()").split(","))) for c in text.split()]


def reach():
    p = Picture(860, 470, "What a stone changes, and how a line is stored")
    p.text(24, 34, "A new stone is seen by at most 40 cells", 18, anchor="start", weight="bold")
    b = Board(p, 24, 56, 0, 0, 15, 15, 26)
    for dx, dy in ((1, 0), (0, 1), (1, 1), (1, -1)):
        for k in range(-5, 6):
            if k:
                b.mark(7 + k * dx, 7 + k * dy, BLUE)
    b.stone(7, 7, True)
    x0 = 446
    p.text(x0, 76, "Each of them stores 4 lines like this one", 15, anchor="start", weight="bold")
    b = Board(p, x0, 92, 5, 5, 11, 1, 35, size=99)
    line = "...OX?X...#"
    for x, c in enumerate(line):
        if c in "XO":
            b.stone(x + 5, 5, c == "X")
        elif c == "?":
            b.mark(x + 5, 5, GOLD)
        elif c == "#":
            p.rect(x0 + x * 35, 92, 35, 35, "#7d766a", r=0)
    codes = {".": "00", "X": "01", "O": "10", "#": "11"}
    for x, c in enumerate(line):
        p.text(x0 + (x + 0.5) * 35, 148, codes.get(c, "–"), 14, SOFT if c == "?" else BLUE, weight="bold")
    p.text(x0, 180, "2 bits per neighbour: 00 empty, 01 black, 10 white, 11 off\nthe board. 10 neighbours make a 20-bit number, the line key.", 13, SOFT, "start")
    steps = [("line key", "about a million possible values"), ("pattern", "what the line becomes, for black and for white"),
             ("4 patterns → cell class", "for example \"four and three\""), ("4 patterns → learned number", "the cell's share of the score")]
    for i, (a, t) in enumerate(steps):
        y = 236 + 52 * i
        p.rect(x0, y, 385, 40, "#fff", BLUE if i < 2 else GREEN)
        p.text(x0 + 14, y + 25, a, 14, anchor="start", weight="bold")
        p.text(x0 + 372, y + 25, t, 12, SOFT, "end")
    p.save("lines")


def alpha_beta():
    p = Picture(860, 380, "Alpha-beta search on a small tree")
    p.text(24, 34, "Why most positions need not be looked at", 18, anchor="start", weight="bold")
    p.text(24, 58, "We choose the largest number, the opponent then the smallest.", 13, SOFT, "start")
    root = (430, 100)
    kids = [(150, "A", 3, [3, 5, 4], 3), (430, "B", "≤ 2", [2, "?", "?"], 1), (710, "C", 4, [6, 4, 5], 3)]
    for x, name, value, leaves, seen in kids:
        p.line(root[0], root[1] + 22, x, 188, GREEN if name == "C" else SOFT, 4 if name == "C" else 1.5)
        for i, leaf in enumerate(leaves):
            lx, cut = x + (i - 1) * 76, i >= seen
            p.line(x, 232, lx, 288, SOFT, 1.5, 'stroke-dasharray="4 4" opacity="0.5"' if cut else "")
            p.rect(lx - 22, 288, 44, 34, "#eee9dd" if cut else "#fff", "#bbb3a2" if cut else BLUE, extra='stroke-dasharray="4 4"' if cut else "")
            p.text(lx, 311, leaf, 16, "#a59d8c" if cut else INK, weight="bold")
        p.rect(x - 56, 188, 112, 44, "#fff", GREEN if name == "C" else RED)
        p.text(x, 216, f"{name}: {value}", 17, weight="bold")
    p.rect(root[0] - 80, root[1] - 22, 160, 44, "#fff", GREEN)
    p.text(root[0], root[1] + 6, "Our move: 4", 17, weight="bold")
    p.text(150, 350, "Looked at completely: worth 3", 13, SOFT)
    p.text(430, 350, "The first reply gives only 2. B can't beat A\nany more, so the other replies are skipped", 13, RED)
    p.text(710, 350, "Worth 4: the best move", 13, GREEN)
    p.save("alpha-beta")


def network():
    p = Picture(860, 560, "The network, step by step")
    p.text(24, 34, "From stones to a correction of the score", 18, anchor="start", weight="bold")
    # Left: board with regions.
    b = Board(p, 24, 76, 0, 0, 15, 15, 17)
    for i in range(6):
        p.line(24 + 51 * i, 76, 24 + 51 * i, 331, BLUE, 2)
        p.line(24, 76 + 51 * i, 279, 76 + 51 * i, BLUE, 2)
    b.stones([(7, 7), (6, 6), (8, 6), (6, 8)], True)
    b.stones([(7, 6), (8, 8), (9, 7)], False)
    p.text(151, 352, "15 × 15 cells in 25 regions of 3 × 3", 13, SOFT)
    boxes = [(320, 76, "1  One cell", "Each of its 4 lines picks a row of 32 numbers\nfrom a table. The 4 rows are added and clipped", GOLD),
             (320, 172, "2  One region", "The numbers of its empty cells are added, once\nfrom our point of view and once from the opponent's", BLUE),
             (320, 268, "3  Judging the region", "A small layer turns those 64 sums into 32 findings.\nAll regions share this layer", BLUE)]
    for x, y, a, t, c in boxes:
        p.rect(x, y, 516, 74, "#fff", c)
        p.text(x + 16, y + 25, a, 15, anchor="start", weight="bold")
        p.text(x + 200, y + 29, t, 12, SOFT, "start")
    p.arrow(279, 113, 319, 113)
    p.arrow(578, 150, 578, 171)
    p.arrow(578, 246, 578, 267)
    y = 404
    p.rect(320, y, 156, 60, "#fff", BLUE)
    p.text(398, y + 25, "Findings of all\nregions added: 32", 13)
    p.rect(494, y, 156, 60, "#fff", BLUE)
    p.text(572, y + 25, "Sums over the\nwhole board: 64", 13)
    p.rect(680, y, 156, 60, "#fff", GREEN)
    p.text(758, y + 25, "4  The head\n96 → 32 → 32 → 1", 13)
    p.arrow(398, 342, 398, y - 1)
    p.add(f'<path d="M279 208 H300 V376 H572 V{y - 2}" fill="none" stroke="{INK}" stroke-width="1.8" marker-end="url(#tip)"/>')
    p.line(476, y + 30, 494, y + 30, INK, 1.8)
    p.arrow(650, y + 30, 679, y + 30)
    p.rect(24, 480, 500, 56, "#fff", GOLD)
    p.text(274, 513, "Static evaluation: one learned number per empty cell and colour", 14)
    p.text(548, 516, "+", 24, weight="bold")
    p.rect(572, 480, 104, 56, "#fff", GREEN)
    p.text(624, 513, "Correction", 14)
    p.add(f'<path d="M758 464 V472 H624 V479" fill="none" stroke="{INK}" stroke-width="1.8" marker-end="url(#tip)"/>')
    p.text(694, 516, "=", 24, weight="bold")
    p.rect(712, 480, 124, 56, "#fff", INK)
    p.text(774, 513, "Final score", 15, weight="bold")
    p.save("network")


if __name__ == "__main__":
    os.makedirs(OUT, exist_ok=True)
    shapes()
    double_threats()
    defences()
    forced_win("fours", "A win by fours alone (VCF)", 2,
               cells("5,5 8,8 9,4 10,6 8,5 7,6 6,7 8,6 6,6 9,7 11,5 9,6 11,6 7,5 6,4"),
               cells("10,8 11,9 7,9 6,10 7,8 7,7 9,8 6,8 11,8"),
               "White to move. Can you see the win?", "White forces a five in 9 moves: 1, 3, 5 and 7 are fours,\nand each leaves black a single reply")
    forced_win("threats", "A win by fours and threes (VCT)", 3,
               cells("10,8 8,10 4,7 10,10 9,11 9,10 7,10 11,11 11,10 10,12 9,14"),
               cells("10,11 10,9 8,9 7,8 8,8 8,7 9,9 7,7 12,12"),
               "White to move", "White wins whatever black replies; shown is\none of black's most stubborn defences")
    reach()
    alpha_beta()
    network()
