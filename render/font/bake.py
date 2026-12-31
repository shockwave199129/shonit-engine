"""Rebuilds render/font_atlas.h and render/font_data.blood. Needs numpy, scipy and Pillow.

    python3 bake.py Inter-SemiBold.otf

Each pixel of the atlas says how far it is from the edge of the letter, so the letters stay sharp at
any size.
"""
import sys
import numpy as np
from PIL import Image, ImageDraw, ImageFont
from scipy.ndimage import distance_transform_edt

EM, SPREAD, OVER, WIDTH = 40, 5, 8, 512
CODES = [
    *range(32, 127), *range(0xA1, 0x100), *map(ord, "–—‘’“”•…₹€←→↑↓✓×"),
    *range(0x384, 0x3CF),  # Greek
    *range(0x400, 0x460), 0x490, 0x491,  # Cyrillic: Russian, Ukrainian, Belarusian, Bulgarian, Serbian, Macedonian
]
CODES = sorted(set(CODES))
font = ImageFont.truetype(sys.argv[1], EM * OVER)
missing = font.getmask(chr(0x10FFFE)).getbbox(), font.getlength(chr(0x10FFFE))
ascent, _ = font.getmetrics()

cells = []
for code in CODES:
    ch = chr(code)
    x0, y0, x1, y1 = font.getbbox(ch)
    if code != 32 and (font.getmask(ch).getbbox(), font.getlength(ch)) == missing:
        continue
    if x1 <= x0 or y1 <= y0 or code == 32:
        cells.append((code, None, 0, 0, font.getlength(ch)))
        continue
    # Whole atlas pixels, with room for the falloff on every side.
    left, top = x0 // OVER - SPREAD, y0 // OVER - SPREAD
    w = -(-x1 // OVER) + SPREAD - left
    h = -(-y1 // OVER) + SPREAD - top
    big = Image.new("L", (w * OVER, h * OVER))
    ImageDraw.Draw(big).text((-left * OVER, -top * OVER), ch, font=font, fill=255)
    ink = np.asarray(big) >= 128
    dist = distance_transform_edt(ink) - distance_transform_edt(~ink)
    small = dist.reshape(h, OVER, w, OVER).mean(axis=(1, 3)) / OVER
    sdf = np.clip(127.5 + small * 127.5 / SPREAD, 0, 255).round().astype(np.uint8)
    cells.append((code, sdf, left, top, font.getlength(ch)))

x = y = row = 0
placed = []
for code, sdf, left, top, advance in sorted(cells, key=lambda c: -(c[1].shape[0] if c[1] is not None else 0)):
    if sdf is None:
        placed.append((code, 0, 0, 0, 0, 0, 0, round(advance * 64 / OVER)))
        continue
    h, w = sdf.shape
    if x + w > WIDTH:
        x, y, row = 0, y + row, 0
    placed.append((code, x, y, w, h, left, top, round(advance * 64 / OVER), sdf))
    x, row = x + w, max(row, h)
height = -(-(y + row) // 4) * 4
atlas = np.zeros((height, WIDTH), np.uint8)
for p in placed:
    if len(p) == 9:
        atlas[p[2]:p[2] + p[4], p[1]:p[1] + p[3]] = p[8]

with open("../font_atlas.h", "w", newline="\n") as f:
    f.write("// Made by font/bake.py from Inter SemiBold (SIL Open Font License, see font/OFL.txt). Do not edit.\n")
    f.write(f"#define FONT_W {WIDTH}\n#define FONT_H {height}\nstatic const unsigned char font_atlas[] = {{\n")
    for line in atlas.reshape(-1, 64):
        f.write(",".join(map(str, line)) + ",\n")
    f.write("};\n")
placed.sort()
with open("../font_data.blood", "w", newline="\n") as f:
    f.write("/// Made by font/bake.py. Do not edit.\nnamespace render\n\n")
    f.write(f"const FONT_W: f32 = {WIDTH}.0\nconst FONT_H: f32 = {height}.0\nconst FONT_EM: f32 = {EM}.0\n")
    f.write(f"const FONT_COUNT: u64 = {len(placed)}\n\n")
    f.write("/// 8 numbers a letter, in order of code: the code, its place in the atlas (x, y, width, height),\n")
    f.write("/// where that goes from the pen (x, y), and how far the pen moves in 1/64.\n")
    f.write(f"const FONT: [i32; {len(placed) * 8}] = [\n")
    for p in placed:
        f.write("    " + ", ".join(map(str, p[:8])) + ",\n")
    f.write("]\n")
print(len(placed), "letters,", WIDTH, "x", height)
Image.fromarray(atlas).save("/tmp/atlas.png")
