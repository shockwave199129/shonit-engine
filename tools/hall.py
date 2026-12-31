"""The concrete hall of the showroom. Its walls are read from the level file, so what you see is what you bump into.

    pip install numpy pillow
    python tools/hall.py        run it again after moving a wall in games/showroom/levels/hall.json
"""
import io, json, os, struct
import numpy as np
from PIL import Image

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
S = 1024
WALL, FLOOR = 5.0, 8.0  # metres that one picture covers

fy, fx = np.meshgrid(np.fft.fftfreq(S) * S, np.fft.fftfreq(S) * S, indexing="ij")
Y, X = np.mgrid[0:S, 0:S]

def noise(lo, hi, seed, sx=1, sy=1, p=1.0):
    """Spots of many sizes that repeat without a seam."""
    r = np.random.default_rng(seed).standard_normal((S, S))
    f = np.hypot(fx * sx, fy * sy)
    a = np.fft.ifft2(np.fft.fft2(r) * np.where((f >= lo) & (f <= hi), 1 / np.maximum(f, 1) ** p, 0)).real
    return a / a.std()

def step(x, a, b):
    t = np.clip((x - a) / (b - a), 0, 1)
    return t * t * (3 - 2 * t)

def pictures(color, height, rough, bump):
    gx = (np.roll(height, -1, 1) - np.roll(height, 1, 1)) / 2 * bump
    gy = (np.roll(height, -1, 0) - np.roll(height, 1, 0)) / 2 * bump
    n = np.stack([-gx, gy, np.ones_like(height)], -1)
    n /= np.linalg.norm(n, axis=-1, keepdims=True)
    def jpg(a, quality):
        b = io.BytesIO()
        Image.fromarray((np.clip(a, 0, 1) * 255 + .5).astype(np.uint8)).save(b, "JPEG", quality=quality)
        return b.getvalue()
    return jpg(color, 90), jpg(n * .5 + .5, 90), jpg(np.stack([np.ones_like(rough), rough, np.zeros_like(rough)], -1), 85)

def seams(size, wide):
    """How deep each point is in the joints of a grid."""
    d = np.minimum.reduce([X % size[0], size[0] - X % size[0], Y % size[1], size[1] - Y % size[1]])
    return 1 - step(d, wide * .4, wide)

def wall_pictures():
    # cast in panels of 2.5 by 1.25 metres, each with four holes from the bolts that held its mould
    joint = seams((S // 2, S // 4), 3.2)
    panel = np.random.default_rng(5).uniform(-.035, .035, (4, 2))[Y // (S // 4), X // (S // 2)]
    px, py = X % (S // 2), Y % (S // 4)
    hole = np.minimum.reduce([np.hypot(px - a, py - b) for a in (S * .09, S * .41) for b in (S * .055, S * .195)])
    hole = 1 - step(hole, 4.5, 7)
    big, fine = noise(1, 14, 1), noise(60, 500, 2, p=.4)
    pits = np.clip(noise(70, 420, 3, p=.2) - 2.5, 0, 1)
    streak = np.clip(noise(1, 40, 4, sx=1, sy=.07), 0, 3)
    v = .56 + panel + .028 * big + .016 * fine - .030 * streak - .22 * np.clip(pits, 0, 1)
    v = v * (1 - .55 * joint) * (1 - .62 * hole)
    color = np.stack([v * 1.015, v, v * .965], -1)
    return pictures(color, big * .8 + fine * .35 - 7 * joint - 9 * hole - 4 * pits, np.clip(.80 + .05 * big * .5 + .08 * joint, 0, 1), .32)

def floor_pictures():
    # polished slabs of 4 by 4 metres
    joint = seams((S // 2, S // 2), 2.2)
    slab = np.random.default_rng(8).uniform(-.02, .02, (2, 2))[Y // (S // 2), X // (S // 2)]
    big, fine, worn = noise(1, 16, 11), noise(40, 500, 12, p=.5), noise(2, 40, 13)
    v = .36 + slab + .022 * big + .012 * fine
    v = v * (1 - .6 * joint)
    color = np.stack([v, v * .995, v * .98], -1)
    return pictures(color, fine * .10 - 5 * joint, np.clip(.36 + .05 * worn + .4 * joint, .2, 1), .30)

def slab_box(lo, hi, edge=.02):
    """A box with its edges cut off, and pictures laid by where it stands, so that crossing walls look like one."""
    lo, hi = np.array(lo, float), np.array(hi, float)
    P, N, U, I = [], [], [], []
    def face(pts, n):
        n = np.array(n, float) / np.linalg.norm(n)
        pts = np.array(pts, float)
        if np.cross(pts[1] - pts[0], pts[2] - pts[0]) @ n < 0: pts = pts[::-1]
        k, b = int(np.argmax(np.abs(n))), sum(map(len, P))
        uv = {0: pts[:, [2, 1]], 1: pts[:, [0, 2]], 2: pts[:, [0, 1]]}[k] * [1, -1] / WALL
        P.append(pts), N.append(np.tile(n, (len(pts), 1))), U.append(uv)
        I.extend([(b, b + i, b + i + 1) for i in range(1, len(pts) - 1)])
    for k in range(3):
        i, j = [a for a in range(3) if a != k]
        for s in (0, 1):
            if k == 1 and s == 0: continue
            q = np.zeros((4, 3))
            q[:, k] = (lo, hi)[s][k]
            a = [(lo[i] + (edge if i != 1 else 0)), hi[i] - edge]
            b = [(lo[j] + (edge if j != 1 else 0)), hi[j] - edge]
            q[:, i], q[:, j] = [a[0], a[1], a[1], a[0]], [b[0], b[0], b[1], b[1]]
            n = np.zeros(3)
            n[k] = 1 if s else -1
            face(q, n)
    for i, j in ((0, 1), (2, 1), (0, 2)):
        k = 3 - i - j
        for si in (0, 1):
            for sj in (0, 1):
                if j == 1 and sj == 0: continue
                n = np.zeros(3)
                n[i], n[j] = (1 if si else -1), (1 if sj else -1)
                q = np.zeros((4, 3))
                ei, ej = (lo, hi)[si][i], (lo, hi)[sj][j]
                q[:, i], q[:, j] = [ei, ei - n[i] * edge, ei - n[i] * edge, ei], [ej - n[j] * edge, ej, ej, ej - n[j] * edge]
                a = [lo[k] + (0 if k == 1 else edge), hi[k] - edge]
                q[:, k] = [a[0], a[0], a[1], a[1]]
                face(q, n)
    return np.concatenate(P), np.concatenate(N), np.concatenate(U), np.array(I)

def main():
    things = json.load(open(os.path.join(HERE, "games/showroom/levels/hall.json"), encoding="utf-8"))["things"]
    walls = [t for t in things if t["kind"] == "wall"]
    at, parts = 0, []
    for w in walls:
        x, y, z = w["at"]
        a, h, b = w["size"]
        p, n, u, i = slab_box((x - a / 2, y, z - b / 2), (x + a / 2, y + h, z + b / 2))
        parts.append((p, n, u, i + at))
        at += len(p)
    wall = [np.concatenate(a) for a in zip(*parts)]
    x0, x1 = min(w["at"][0] - w["size"][0] / 2 for w in walls), max(w["at"][0] + w["size"][0] / 2 for w in walls)
    z0, z1 = min(w["at"][2] - w["size"][2] / 2 for w in walls), max(w["at"][2] + w["size"][2] / 2 for w in walls)
    xs, zs = np.linspace(x0, x1, 9), np.linspace(z0, z1, 9)
    gx, gz = np.meshgrid(xs, zs, indexing="ij")
    p = np.stack([gx.ravel(), 0 * gx.ravel(), gz.ravel()], 1)
    a = np.arange(81).reshape(9, 9)
    ground = [p, np.tile([0, 1., 0], (81, 1)), p[:, [0, 2]] / FLOOR,
              np.concatenate([np.stack([a[:-1, :-1], a[:-1, 1:], a[1:, 1:]], -1).reshape(-1, 3), np.stack([a[:-1, :-1], a[1:, 1:], a[1:, :-1]], -1).reshape(-1, 3)])]

    buf, views, accs = bytearray(), [], []
    def view(b, target=None):
        while len(buf) % 4: buf.append(0)
        views.append({"buffer": 0, "byteOffset": len(buf), "byteLength": len(b), **({"target": target} if target else {})})
        buf.extend(b)
        return len(views) - 1
    def acc(a, kind, ct, target):
        d = {"bufferView": view(np.ascontiguousarray(a).tobytes(), target), "componentType": ct, "count": len(a), "type": kind}
        if kind == "VEC3": d["min"], d["max"] = [float(v) for v in a.min(0)], [float(v) for v in a.max(0)]
        accs.append(d)
        return len(accs) - 1
    images, mats, meshes, nodes = [], [], [], []
    for name, (p, n, u, i), pics in (("walls", wall, wall_pictures()), ("floor", ground, floor_pictures())):
        k = len(images)
        images += [{"mimeType": "image/jpeg", "bufferView": view(b)} for b in pics]
        mats.append({"name": name, "normalTexture": {"index": k + 1}, "pbrMetallicRoughness": {"baseColorTexture": {"index": k}, "metallicRoughnessTexture": {"index": k + 2}, "metallicFactor": 0}})
        meshes.append({"name": name, "primitives": [{"material": len(mats) - 1, "indices": acc(i.astype("<u4").ravel(), "SCALAR", 5125, 34963),
                       "attributes": {"POSITION": acc(p.astype("<f4"), "VEC3", 5126, 34962), "NORMAL": acc(n.astype("<f4"), "VEC3", 5126, 34962), "TEXCOORD_0": acc(u.astype("<f4"), "VEC2", 5126, 34962)}}]})
        nodes.append({"name": name, "mesh": len(meshes) - 1})
    while len(buf) % 4: buf.append(0)
    g = {"asset": {"version": "2.0", "generator": "Shonit Engine hall.py", "copyright": "Shonit Engine contributors, MIT licence"}, "scene": 0, "scenes": [{"nodes": [0, 1]}], "nodes": nodes, "meshes": meshes, "materials": mats,
         "textures": [{"source": i} for i in range(len(images))], "images": images, "accessors": accs, "bufferViews": views, "buffers": [{"byteLength": len(buf)}]}
    j = json.dumps(g, separators=(",", ":")).encode()
    j += b" " * (-len(j) % 4)
    with open(os.path.join(HERE, "games/showroom/models/hall.glb"), "wb") as f:
        f.write(struct.pack("<4sII", b"glTF", 2, 28 + len(j) + len(buf)) + struct.pack("<I4s", len(j), b"JSON") + j + struct.pack("<I4s", len(buf), b"BIN\0") + bytes(buf))
    print(f"hall.glb: {len(walls)} walls, {(28 + len(j) + len(buf)) // 1024} KB")

if __name__ == "__main__": main()
