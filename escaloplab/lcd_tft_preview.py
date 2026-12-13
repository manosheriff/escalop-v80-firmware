"""
Preview of the TripleF3D screens on the 128x64 Marlin-mode screen (BTT TFT24 V1.1 emulating a 12864 LCD).

Draws with Marlin's own 5x7 menu font (parsed from fontdata_ISO10646_1.h) and the generated logo bitmaps,
following the layouts in menu_info.cpp (graphic deck) and menu_escaloplab_wifi.cpp (graphic screens).
It mirrors the C code by hand: after changing a layout there, change it here too.

  python escaloplab/lcd_tft_preview.py <out.png>      (run from the Marlin Escaloplab folder)
"""
import os, re, sys
from PIL import Image, ImageDraw

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
M = os.path.join(ROOT, "Marlin")


def c_array(path, name):
    src = open(path, encoding="utf-8").read()
    m = re.search(re.escape(name) + r"\[[^\]]*\][^{]*\{(.*?)\};", src, re.S)
    body = m.group(1)
    out = []
    for tok in re.findall(r"0x[0-9A-Fa-f]+|B[01]{1,8}", body):
        out.append(int(tok, 16) if tok.startswith("0x") else int(tok[1:], 2))
    return out


def last_c_array(path, name):
    """The font file has two versions of the array; Marlin builds the full one (the last)."""
    src = open(path, encoding="utf-8").read()
    ms = list(re.finditer(re.escape(name) + r"\[[^\]]*\][^{]*\{(.*?)\};", src, re.S))
    return [int(t, 16) for t in re.findall(r"0x[0-9A-Fa-f]+", ms[-1].group(1))]


class Font:
    def __init__(self, data):
        self.d = data
        self.start, self.end = data[10], data[11]
        self.glyphs = {}
        p = 17
        for enc in range(self.start, self.end + 1):
            if data[p] == 255:
                self.glyphs[enc] = None; p += 1; continue
            w, h, size, dx, xo, yo = data[p:p + 6]
            yo = yo - 256 if yo > 127 else yo
            xo = xo - 256 if xo > 127 else xo
            self.glyphs[enc] = (w, h, dx, xo, yo, data[p + 6:p + 6 + size])
            p += 6 + size

    def draw(self, scr, x, base, s, color=1):
        for ch in s:
            g = self.glyphs.get(ord(ch))
            if not g:
                x += 6; continue
            w, h, dx, xo, yo, bm = g
            bpr = (w + 7) // 8
            top = base - (h + yo)
            for gy in range(h):
                for gx in range(w):
                    if bm[gy * bpr + gx // 8] >> (7 - gx % 8) & 1:
                        scr.px(x + xo + gx, top + gy, color)
            x += dx
        return x


class Screen:
    def __init__(self):
        self.p = [[0] * 128 for _ in range(64)]

    def px(self, x, y, c=1):
        if 0 <= x < 128 and 0 <= y < 64:
            self.p[y][x] = c

    def box(self, x, y, w, h, c=1):
        for yy in range(y, y + h):
            for xx in range(x, x + w):
                self.px(xx, yy, c)

    def frame(self, x, y, w, h):
        for xx in range(x, x + w): self.px(xx, y); self.px(xx, y + h - 1)
        for yy in range(y, y + h): self.px(x, yy); self.px(x + w - 1, yy)

    def bitmap(self, x, y, bpr, h, data):
        for yy in range(h):
            for xx in range(bpr * 8):
                if data[yy * bpr + xx // 8] >> (7 - xx % 8) & 1:
                    self.px(x + xx, y + yy)

    def glyph5(self, x, base, rows):
        for py, bits in enumerate(rows):
            for px in range(5):
                if bits >> (4 - px) & 1:
                    self.px(x + px, base - 7 + py)

    def image(self, scale=3):
        im = Image.new("RGB", (128 * scale + 8, 64 * scale + 8), (10, 10, 10))
        d = ImageDraw.Draw(im)
        for y in range(64):
            for x in range(128):
                col = (230, 236, 255) if self.p[y][x] else (25, 50, 175)
                d.rectangle([4 + x * scale, 4 + y * scale, 4 + x * scale + scale - 1, 4 + y * scale + scale - 1], fill=col)
        return im


FONT = Font(last_c_array(os.path.join(M, "src/lcd/dogm/fontdata/fontdata_ISO10646_1.h"), "ISO10646_1_5x7"))
DEG = "\x09"
PAGES = 6
ICONS = {
    "noz": [0b11111, 0b11111, 0b01110, 0b11111, 0b11111, 0b01110, 0b00100, 0],
    "bed": [0b01001, 0b10010, 0b01001, 0, 0b11111, 0b11111, 0b10001, 0],
    "clock": [0, 0b01110, 0b10011, 0b10101, 0b10001, 0b01110, 0, 0],
    "warn": [0b00100, 0b01110, 0b01010, 0b11011, 0b11111, 0b11011, 0b11111, 0],
}
ROW_Y = [26, 41, 56]


def header(s, title, page):
    s.box(0, 0, 128, 12)
    FONT.draw(s, 3, 9, title, 0)
    for i in range(PAGES):
        x = 128 - 4 - (PAGES - i) * 7
        if i == page: s.box(x, 4, 6, 4, 0)
        else: s.box(x + 2, 5, 2, 2, 0)


def row(s, r, label, value, icon=None):
    if icon: s.glyph5(1, ROW_Y[r], ICONS[icon])
    FONT.draw(s, 10, ROW_Y[r], label)
    FONT.draw(s, 127 - len(value) * 6, ROW_Y[r], value)


def info_cards():
    wide = c_array(os.path.join(M, "src/lcd/dogm/esc_logo_info.h"), "esc_logo_wide_bmp")
    src = open(os.path.join(M, "src/lcd/dogm/esc_logo_info.h")).read()
    ww = int(re.search(r"ESC_LOGO_WIDE_W (\d+)", src).group(1))
    wh = int(re.search(r"ESC_LOGO_WIDE_H (\d+)", src).group(1))
    cards = []
    s = Screen()
    FONT.draw(s, (128 - 66) // 2, 9, "3D PRINTERS")
    s.bitmap((128 - ww) // 2, 15, (ww + 7) // 8, wh, wide)
    FONT.draw(s, (128 - 13 * 6) // 2, 50, "triplef3d.com")
    for i in range(PAGES):
        x = (128 - PAGES * 7) // 2 + i * 7
        if i == 0: s.box(x, 58, 6, 4)
        else: s.box(x + 2, 59, 2, 2)
    FONT.draw(s, 127 - 6, 62, ">")
    cards.append(("Info: cover", s))

    s = Screen(); header(s, "LIVE", 1)
    row(s, 0, "Hotend", "205/210" + DEG + "C", "noz"); row(s, 1, "Bed", "60/60" + DEG + "C", "bed")
    row(s, 2, "Powered on", "01:12", "clock")
    cards.append(("Info: live", s))

    s = Screen(); header(s, "MACHINE", 2)
    row(s, 0, "Build", "210x210x200"); row(s, 1, "Hotend", "E3D V6"); row(s, 2, "Bed", "MK2B + PEI")
    cards.append(("Info: machine", s))

    s = Screen(); header(s, "STEPS / MM", 3)
    for r, (a, va, b, vb) in enumerate([("X", "80.0", "Y", "80.0"), ("Z", "400.0", "E", "93.0")]):
        FONT.draw(s, 4, ROW_Y[r], a); FONT.draw(s, 58 - len(va) * 6, ROW_Y[r], va)
        FONT.draw(s, 70, ROW_Y[r], b); FONT.draw(s, 127 - len(vb) * 6, ROW_Y[r], vb)
    for x in range(4, 124): s.px(x, ROW_Y[1] + 4)
    FONT.draw(s, 4, ROW_Y[2], "X Y Z E  1/16 A4988")
    cards.append(("Info: steps/mm", s))

    s = Screen(); header(s, "WI-FI", 4)
    row(s, 0, "Wi-Fi", "Connected"); row(s, 1, "IP", "192.168.1.42"); row(s, 2, "Serial", "00003")
    cards.append(("Info: Wi-Fi", s))

    s = Screen(); header(s, "FIRMWARE", 5)
    row(s, 0, "TripleF3D", "v1.9.0"); row(s, 1, "Marlin", "2.1.2.9"); row(s, 2, "Board", "RAMPS 1.4")
    cards.append(("Info: firmware", s))
    return cards


W = 21
ROW_BASE = [13, 28, 43, 58]


def wrow(s, r, text, center=True, inv=None):
    n = min(len(text), W)
    c0 = (W - n) // 2 if center else 0
    for c in range(W):
        ch = text[c - c0] if c0 <= c < c0 + n else " "
        x = c * 6 + 1
        if inv and inv[0] <= c < inv[1]:
            s.box(x - 1, ROW_BASE[r] - 10, 6, 13)
            FONT.draw(s, x, ROW_BASE[r], ch, 0)
        elif ch != " ":
            FONT.draw(s, x, ROW_BASE[r], ch)


def wifi_screens():
    out = []
    s = Screen()
    wrow(s, 0, "New firmware 1.9.1"); wrow(s, 1, "is available."); wrow(s, 2, "Installs over Wi-Fi.")
    line = " Update" + " " * (W - 2 - 5 - 7) + " Later "
    wrow(s, 3, line, False, (0, 8))
    out.append(("Update offer", s))

    s = Screen()
    wrow(s, 0, "* MyHomeWiFi", False)
    wrow(s, 1, "hunter2_", False)
    strip = "stuvwxyz[A]BCDEFGHIJ"[:W]
    wrow(s, 2, "rstuvwxyz[A]BCDEFGHI", False, (10, 11))
    wrow(s, 3, "Add: A          7/63", False)
    out.append(("Wi-Fi password", s))

    s = Screen()
    wrow(s, 0, "Receiving over Wi-Fi"); wrow(s, 1, "Benchy_0.2mm.gcode")
    s.frame(4, ROW_BASE[2] - 8, 120, 9); s.box(6, ROW_BASE[2] - 6, 62 * 116 // 100, 5)
    wrow(s, 3, "62%   1984 KB")
    out.append(("Upload progress", s))
    return out


def main():
    out_path = sys.argv[1]
    boot = Screen()
    boot.bitmap(0, 0, 16, 64, c_array(os.path.join(M, "_Bootscreen.h"), "custom_start_bmp"))
    shots = [("Boot", boot)] + info_cards() + wifi_screens()
    tiles = []
    for title, s in shots:
        im = s.image()
        t = Image.new("RGB", (im.width, im.height + 22), (255, 255, 255))
        t.paste(im, (0, 22))
        ImageDraw.Draw(t).text((4, 4), title, fill=(0, 0, 0))
        tiles.append(t)
    cols = 2
    tw, th = tiles[0].width, tiles[0].height
    rows = (len(tiles) + cols - 1) // cols
    sheet = Image.new("RGB", (cols * tw + (cols + 1) * 10, rows * th + (rows + 1) * 10), (255, 255, 255))
    for i, t in enumerate(tiles):
        sheet.paste(t, (10 + (i % cols) * (tw + 10), 10 + (i // cols) * (th + 10)))
    sheet.save(out_path)
    print("wrote", out_path)


if __name__ == "__main__":
    main()
