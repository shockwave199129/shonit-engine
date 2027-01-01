"""Adds the second face, for signs and titles, under the first one in render/font_atlas.h and render/font_data.blood. Run it after
bake.py, which writes both files anew. Needs numpy, scipy and Pillow.

    python3 bake_signs.py SairaCondensed-SemiBold.ttf

Its letters stand in the same table, with SIGNS added to their codes.
"""
import re
import sys
import numpy as np
from PIL import Image, ImageDraw, ImageFont
from scipy.ndimage import distance_transform_edt

EM, SPREAD, OVER, WIDTH, SIGNS = 40, 5, 8, 512, 0x200000
CODES = sorted({*range(32, 127), *range(0xA1, 0x100), *map(ord, "–—‘’“”•…€")})
font = ImageFont.truetype(sys.argv[1], EM * OVER)
missing = font.getmask(chr(0x10FFFE)).getbbox(), font.getlength(chr(0x10FFFE))

data, atlas = open("../font_data.blood").read(), open("../font_atlas.h").read()
rows = [tuple(map(int, r.split(","))) for r in re.findall(r"^    ((?:-?\d+, ){7}-?\d+),$", data, re.M)]
rows = [r for r in rows if r[0] < SIGNS]
pixels = np.array(list(map(int, atlas.split("{", 1)[1].split("}")[0].replace("\n", "").strip(",").split(","))), np.uint8).reshape(-1, WIDTH)
first = -(-max(r[2] + r[4] for r in rows) // 4) * 4
pixels = pixels[:first]

# The capitals begin as high as those of the first face.
drop = next(r for r in rows if r[0] == ord("H"))[6] + SPREAD - font.getbbox("H")[1] // OVER
cells = []
for code in CODES:
    ch = chr(code)
    x0, y0, x1, y1 = font.getbbox(ch)
    if code != 32 and (font.getmask(ch).getbbox(), font.getlength(ch)) == missing:
        continue
    if code == 32 or x1 <= x0 or y1 <= y0:
        cells.append((code, None, 0, 0, font.getlength(ch)))
        continue
    left, top = x0 // OVER - SPREAD, y0 // OVER - SPREAD
    w, h = -(-x1 // OVER) + SPREAD - left, -(-y1 // OVER) + SPREAD - top
    big = Image.new("L", (w * OVER, h * OVER))
    ImageDraw.Draw(big).text((-left * OVER, -top * OVER), ch, font=font, fill=255)
    ink = np.asarray(big) >= 128
    dist = distance_transform_edt(ink) - distance_transform_edt(~ink)
    small = dist.reshape(h, OVER, w, OVER).mean(axis=(1, 3)) / OVER
    cells.append((code, np.clip(127.5 + small * 127.5 / SPREAD, 0, 255).round().astype(np.uint8), left, top + drop, font.getlength(ch)))

x = y = high = 0
placed, new = [], np.zeros((4096, WIDTH), np.uint8)
for code, sdf, left, top, advance in sorted(cells, key=lambda c: -(c[1].shape[0] if c[1] is not None else 0)):
    far = round(advance * 64 / OVER)
    if sdf is None:
        placed.append((code + SIGNS, 0, 0, 0, 0, 0, 0, far))
        continue
    h, w = sdf.shape
    if x + w > WIDTH:
        x, y, high = 0, y + high, 0
    new[y:y + h, x:x + w] = sdf
    placed.append((code + SIGNS, x, first + y, w, h, left, top, far))
    x, high = x + w, max(high, h)
pixels = np.vstack([pixels, new[:-(-(y + high) // 4) * 4]])
rows += sorted(placed)

head = re.sub(r" and Saira Condensed.*?\)", "", atlas.split("\n")[0]).replace("see font/OFL.txt)", "see font/OFL.txt) and Saira Condensed (the same, see font/OFL-Saira.txt)")
with open("../font_atlas.h", "w", newline="\n") as f:
    f.write(f"{head}\n#define FONT_W {WIDTH}\n#define FONT_H {len(pixels)}\nstatic const unsigned char font_atlas[] = {{\n")
    for line in pixels.reshape(-1, 64):
        f.write(",".join(map(str, line)) + ",\n")
    f.write("};\n")
data = re.sub(r"FONT_H: f32 = \d+", f"FONT_H: f32 = {len(pixels)}", data)
data = re.sub(r"FONT_COUNT: u64 = \d+", f"FONT_COUNT: u64 = {len(rows)}", data)
data = re.sub(r"\[i32; \d+\]", f"[i32; {len(rows) * 8}]", data)
data = data.split(" = [\n")[0] + " = [\n" + "".join("    " + ", ".join(map(str, r)) + ",\n" for r in rows) + "]\n"
open("../font_data.blood", "w", newline="\n").write(data)
print(len(rows), "letters,", WIDTH, "x", len(pixels))
