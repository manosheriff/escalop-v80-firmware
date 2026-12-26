"""
TripleF3D SD card package for the BTT TFT24 V1.1 touch screen (Touch mode).

The touch interface is BTT's TouchScreenFirmware (GPL) with TripleF3D's Wi-Fi and Firmware menus added (Wi-Fi status,
choose a network and type its password, phone setup; firmware version, check for updates, install): triplef3d-network.patch next to this file, applied to
the BTT clone and built there with PlatformIO (envs BIGTREE_TFT24_V1_1 and BIGTREE_GD_TFT24_V1_1). The rest of
TripleF3D's look lives on the SD card and is made here:
  - the icon theme: BTT's "Hybrid Red" icons recoloured to TripleF3D (pink accent, or a printer's own colour; near-black tiles)
  - the boot logo (Logo.bmp / Logo_portrait.bmp) from the website's logo
  - config.ini: TripleF3D colours, serial speed matching Marlin (250000), the v80's size and limits,
    and a Custom menu with the Wi-Fi / firmware buttons (Marlin's M9120)

  python escaloplab/tft24/make_tft24_sd.py [path to BIGTREETECH-TouchScreenFirmware] [--bed 300] [--printer 00003]

--printer picks a printer's own look from PRINTERS below (00003: orange instead of pink, owner's wish Dec 2026).

Output: escaloplab/out/TFT24-SD/ (or TFT24-SD-<printer>/) - copy its contents to the root of an empty SD card, put it in the TFT24
and switch the printer on. The screen updates itself and renames the files (".CUR"); then remove the card.
"""
import argparse, colorsys, os, re, shutil, subprocess, sys, tempfile
from collections import deque
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))                    # Marlin Escaloplab
WEBSITE = os.path.normpath(os.path.join(ROOT, "..", "..", "website"))
DEFAULT_BTT = os.path.normpath(os.path.join(ROOT, "..", "TFT24 TouchScreen"))
OUT = os.path.join(ROOT, "escaloplab", "out", "TFT24-SD")

# TripleF3D colours (website: #FF2E8A pink, #FFB8D6 light pink, #111217 ink)
BG = (0x11, 0x12, 0x17)
PINK, LIGHT_PINK = "FF2E8A", "FFB8D6"
# Printers with their own colours: accent (replaces the pink) and light accent (replaces the light pink)
PRINTERS = {"00003": ("FF7A1A", "FFC48F")}   # orange
ACCENT, LIGHT = PINK, LIGHT_PINK             # set by main()
THEME = "THEME_Hybrid Red Menu Material theme"


def recolor(src, dst):
    """Grey tile -> TripleF3D ink, red accents -> TripleF3D pink. White discs and black glyphs stay."""
    im = Image.open(src).convert("RGB")
    w, h = im.size
    px = im.load()

    def lowsat(p):
        return max(p) - min(p) < 28

    # The tile background: low-saturation pixels not brighter than the disc edge, reachable from the border
    tile = [[False] * w for _ in range(h)]
    q = deque((x, y) for x in range(w) for y in (0, h - 1))
    q.extend((x, y) for y in range(h) for x in (0, w - 1))
    while q:
        x, y = q.popleft()
        if not (0 <= x < w and 0 <= y < h) or tile[y][x]:
            continue
        p = px[x, y]
        if not (lowsat(p) and sum(p) / 3 <= 200):
            continue
        tile[y][x] = True
        q.extend(((x + 1, y), (x - 1, y), (x, y + 1), (x, y - 1)))

    out = Image.new("RGB", (w, h))
    o = out.load()
    for y in range(h):
        for x in range(w):
            r, g, b = px[x, y]
            if tile[y][x]:
                # 73 grey = tile, 255 = white disc: keep the anti-aliased edge as a blend
                a = max(0.0, min(1.0, ((r + g + b) / 3 - 73) / (255 - 73)))
                o[x, y] = tuple(round(BG[i] + (255 - BG[i]) * a) for i in range(3))
                continue
            hh, s, v = colorsys.rgb_to_hsv(r / 255, g / 255, b / 255)
            if s > 0.08 and (hh < 0.09 or hh > 0.9):           # red family -> accent, same strength
                ah, asat, _ = colorsys.rgb_to_hsv(*(int(ACCENT[i:i + 2], 16) / 255 for i in (0, 2, 4)))
                nr, ng, nb = colorsys.hsv_to_rgb(ah, s * asat, v)
                o[x, y] = (round(nr * 255), round(ng * 255), round(nb * 255))
            else:
                o[x, y] = (r, g, b)
    out.save(dst, "BMP")


def network_icon(dst):
    """70x70 Wi-Fi icon in the theme's style: ink tile, white disc, black waves, accent dot."""
    from PIL import ImageDraw
    k = 4                                                  # drawn 4x larger, then scaled down (smooth edges)
    im = Image.new("RGB", (70 * k, 70 * k), BG)
    d = ImageDraw.Draw(im)
    c = 35 * k
    d.ellipse([c - 31 * k, c - 31 * k, c + 31 * k, c + 31 * k], fill=(255, 255, 255))
    acc = tuple(int(ACCENT[i:i + 2], 16) for i in (0, 2, 4))
    cy = c + 12 * k                                        # the waves' centre, low in the disc
    for r in (30, 21, 12):
        d.arc([c - r * k, cy - r * k, c + r * k, cy + r * k], 225, 315, fill=(0, 0, 0), width=5 * k)
    d.ellipse([c - 4 * k, cy - 4 * k, c + 4 * k, cy + 4 * k], fill=acc)
    im.resize((70, 70), Image.LANCZOS).save(dst, "BMP")


def firmware_icon(dst):
    """70x70 update icon like network_icon: a black chip with an accent arrow pointing down into it."""
    from PIL import ImageDraw
    k = 4
    im = Image.new("RGB", (70 * k, 70 * k), BG)
    d = ImageDraw.Draw(im)
    c = 35 * k
    d.ellipse([c - 31 * k, c - 31 * k, c + 31 * k, c + 31 * k], fill=(255, 255, 255))
    acc = tuple(int(ACCENT[i:i + 2], 16) for i in (0, 2, 4))
    x0, y0, x1, y1 = c - 14 * k, c + 1 * k, c + 14 * k, c + 19 * k          # the chip
    for i in range(3):                                                       # its pins
        px = x0 + (5 + i * 9) * k
        d.rectangle([px - 1.5 * k, y0 - 4 * k, px + 1.5 * k, y1 + 4 * k], fill=(0, 0, 0))
    d.rounded_rectangle([x0, y0, x1, y1], radius=3 * k, fill=(0, 0, 0))
    d.rectangle([c - 4 * k, c - 24 * k, c + 4 * k, c - 8 * k], fill=acc)    # the arrow
    d.polygon([(c - 11 * k, c - 9 * k), (c + 11 * k, c - 9 * k), (c, c + 2 * k)], fill=acc)
    im.resize((70, 70), Image.LANCZOS).save(dst, "BMP")


def svg_png(svg, w, h, out):
    js = ("const s=require('sharp');s(process.argv[1],{density:300,limitInputPixels:false})"
          ".resize(+process.argv[3],+process.argv[4],{fit:'contain',background:{r:0,g:0,b:0,alpha:0}})"
          ".png().toFile(process.argv[2])")
    subprocess.run(["node", "-e", js, svg, out, str(w), str(h)], cwd=WEBSITE, check=True)
    return Image.open(out).convert("RGBA")


def logo(dst, size, logo_box):
    im = Image.new("RGB", size, BG)
    tmp = os.path.join(tempfile.gettempdir(), "tf3d_tft_logo.png")
    svg = open(os.path.join(WEBSITE, "public", "triplef3d-logo-stacked-for-dark-bg.svg"), encoding="utf-8").read()
    svg = re.sub(PINK, ACCENT, re.sub(LIGHT_PINK, LIGHT, svg, flags=re.I), flags=re.I)
    tsvg = os.path.join(tempfile.gettempdir(), "tf3d_tft_logo.svg")
    open(tsvg, "w", encoding="utf-8").write(svg)
    lg = svg_png(tsvg, *logo_box, tmp)
    im.paste(lg, ((size[0] - lg.width) // 2, (size[1] - lg.height) // 2 - 6), lg)
    im.save(dst, "BMP")


def set_key(cfg, key, value):
    new, n = re.subn(rf"(?m)^{re.escape(key)}:.*$", f"{key}:{value}", cfg)
    if n != 1:
        sys.exit(f"config.ini: {key} found {n} times")
    return new


def config(src, dst, bed):
    cfg = open(src, encoding="utf-8").read()
    size = {190: ("X0 Y0 Z0", "X190 Y190 Z200"), 300: ("X0 Y0 Z0", "X300 Y300 Z200")}[bed]
    for k, v in [
        ("serial_port", "P1:8 P2:0 P3:0 P4:0"),          # 250000, = BAUDRATE_2 in Marlin's Configuration.h
        ("title_background_color", "0x1D1F27"),
        ("menu_background_color", "0x111217"),
        ("menu_font_color", "0xFFFFFF"),
        ("reminder_font_color", "0x" + ACCENT),
        ("status_font_color", "0x" + LIGHT),
        ("status_xyz_bg_color", "0x2A2C36"),
        ("list_border_color", "0x3A3D4A"),
        ("list_button_bg_color", "0x2A2C36"),
        ("mesh_min_color", "0x" + LIGHT),
        ("mesh_max_color", "0x" + ACCENT),
        ("marlin_background_color", "0x111217"),         # Marlin mode (hold the knob): the 128x64 screen
        ("marlin_font_color", "0xFFFFFF"),
        ("marlin_show_title", "1"),
        ("marlin_title", "TripleF3D"),
        ("hotend_count", "1"),
        ("heated_bed", "1"),
        ("heated_chamber", "0"),
        ("ext_count", "1"),
        ("fan_count", "1"),
        ("max_temp", "T0:220 T1:220 T2:220 T3:220 T4:220 T5:220 BED:70 CHAMBER:60"),   # Marlin's limits (1.9.10): nozzle 220, bed 70
        # preheat buttons within those limits (BTT's ABS and NYLON need more heat than the v80 allows)
        ("preheat_name_1", "PLA"), ("preheat_temp_1", "T205 B60"),
        ("preheat_name_2", "PETG"), ("preheat_temp_2", "T220 B70"),
        ("preheat_name_3", "PLA+"), ("preheat_temp_3", "T215 B60"),
        ("preheat_name_4", "WOOD"), ("preheat_temp_4", "T190 B55"),
        ("preheat_name_5", "TPU"), ("preheat_temp_5", "T220 B50"),
        ("preheat_name_6", "BED"), ("preheat_temp_6", "T0 B60"),
        ("size_min", size[0]),
        ("size_max", size[1]),
        ("onboard_sd", "1"),
        ("long_filename", "1"),
        ("pause_pos", "X10.0 Y10.0"),
    ]:
        cfg = set_key(cfg, k, v)

    # Custom menu (Settings > Custom; Wi-Fi and updates have their own Network menu on the main page)
    custom = [
        ("Disable steppers", "M84"),
        ("Save settings", "M500"),
        ("Factory settings", "M502"),
    ]
    cfg = re.sub(r"(?m)^#?custom_(label|gcode)_\d+:.*\n", "", cfg)
    lines = "".join(f"custom_label_{i}:{lbl}\ncustom_gcode_{i}:{g}\\n\n" for i, (lbl, g) in enumerate(custom, 1))
    anchor = "#   Value range: label: [min: 3, max: 75 characters]\n#                G-code: [min: 3, max: 75 characters]\n"
    if anchor not in cfg:
        sys.exit("config.ini: custom G-code section not found")
    cfg = cfg.replace(anchor, anchor + lines, 1)
    cfg = "# TripleF3D v80 - made by escaloplab/tft24/make_tft24_sd.py from BTT's config.ini\n" + cfg
    open(dst, "w", encoding="utf-8", newline="\n").write(cfg)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("btt", nargs="?", default=DEFAULT_BTT)
    ap.add_argument("--bed", type=int, default=190, choices=(190, 300))  # 1.9.24: the v80 220 bed prints 190 x 190 (owner)
    ap.add_argument("--printer", choices=sorted(PRINTERS), help="a printer's own colours")
    a = ap.parse_args()
    global ACCENT, LIGHT, OUT
    if a.printer:
        ACCENT, LIGHT = PRINTERS[a.printer]
        OUT = OUT + "-" + a.printer
    sd = os.path.join(a.btt, "Copy to SD Card root directory to update")
    if not os.path.isdir(sd):
        sys.exit(f"BTT TouchScreenFirmware not found at {a.btt} (git clone https://github.com/bigtreetech/BIGTREETECH-TouchScreenFirmware)")

    shutil.rmtree(OUT, ignore_errors=True)
    os.makedirs(os.path.join(OUT, "TFT24", "bmp"))

    bins = []
    for env in ("BIGTREE_TFT24_V1_1", "BIGTREE_GD_TFT24_V1_1"):   # STM32 and GD32 boards; each takes its own file
        build = os.path.join(a.btt, ".pio", "build", env)
        found = [f for f in os.listdir(build)] if os.path.isdir(build) else []
        found = [f for f in found if f.endswith(".bin")]
        if len(found) != 1:
            sys.exit(f"{env} not built: in {a.btt} apply triplef3d-network.patch, then pio run -e {env}")
        shutil.copy(os.path.join(build, found[0]), OUT)
        bins.append(found[0])
    shutil.copytree(os.path.join(sd, THEME, "TFT24", "font"), os.path.join(OUT, "TFT24", "font"))

    src_bmp = os.path.join(sd, THEME, "TFT24", "bmp")
    n = 0
    for f in sorted(os.listdir(src_bmp)):
        if not f.lower().endswith(".bmp"):
            continue
        dst = os.path.join(OUT, "TFT24", "bmp", f)
        if f.lower() == "logo.bmp":
            logo(dst, (320, 240), (280, 186))
        elif f.lower() == "logo_portrait.bmp":
            logo(dst, (240, 320), (220, 146))
        else:
            recolor(os.path.join(src_bmp, f), dst)
        n += 1

    network_icon(os.path.join(OUT, "TFT24", "bmp", "network.bmp"))     # the Wi-Fi menu's icon (icon_list.inc)
    firmware_icon(os.path.join(OUT, "TFT24", "bmp", "firmware.bmp"))   # the Firmware menu's icon
    n += 2

    config(os.path.join(sd, "config.ini"), os.path.join(OUT, "config.ini"), a.bed)
    print(f"{OUT}: {', '.join(bins)}, {n} images, config.ini (bed {a.bed}, accent #{ACCENT})")


if __name__ == "__main__":
    main()
