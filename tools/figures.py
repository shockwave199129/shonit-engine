"""The enemies of The Shrine Archer and the fox statue, sculpted from simple shapes.

    pip install numpy scikit-image scipy
    python tools/figures.py            all of them
    python tools/figures.py slime      one of them

A figure is a function that says how far any point is from its surface. Rounded shapes that melt into each
other come out by themselves. Everything is about 1 high while it is made, stands on y = 0 and looks to +z.
"""
import io, json, struct, sys, os
import numpy as np
from numpy import sin, cos, pi
from skimage.measure import marching_cubes

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

# ---- Shapes. Each takes points (n, 3) and gives distances ----

def ball(p, at, r):
    r = np.broadcast_to(np.asarray(r, float), 3)
    q = (p - at) / r
    k = np.linalg.norm(q, axis=1)
    return (k - 1) * r.min() * np.clip(k, .4, 1.6) / np.clip(k, .4, None)

def limb(p, a, b, ra, rb=None):
    """A rod from a to b that may get thinner."""
    a, b = np.asarray(a, float), np.asarray(b, float)
    d = b - a
    t = np.clip((p - a) @ d / (d @ d), 0, 1)
    return np.linalg.norm(p - a - t[:, None] * d, axis=1) - (ra + ((ra if rb is None else rb) - ra) * t)

def chain(p, pts, radii, k=.02):
    d = limb(p, pts[0], pts[1], radii[0], radii[1])
    for i in range(1, len(pts) - 1): d = melt(d, limb(p, pts[i], pts[i + 1], radii[i], radii[i + 1]), k)
    return d

def box(p, at, half, r=.01):
    q = np.abs(p - at) - (np.asarray(half, float) - r)
    return np.linalg.norm(np.maximum(q, 0), axis=1) + np.minimum(q.max(1), 0) - r

def melt(a, b, k):
    h = np.clip(.5 + .5 * (b - a) / k, 0, 1)
    return b * (1 - h) + a * h - k * h * (1 - h)

def cut(a, b, k=.01): return -melt(-a, b, k)

def step(x, a, b):
    t = np.clip((x - a) / (b - a), 0, 1)
    return t * t * (3 - 2 * t)

def noise(p, size, seed=0):
    """Soft spots, from -1 to 1."""
    r = np.random.default_rng(seed)
    out = np.zeros(len(p))
    for _ in range(9):
        d = r.standard_normal(3)
        out += sin(p @ (d / np.linalg.norm(d)) * 2 * pi / size * r.uniform(.6, 1.6) + r.uniform(0, 6.28))
    return out / 4

def mesh(f, lo, hi, cell):
    """Turns a shape into triangles, with smooth normals."""
    lo, hi = np.asarray(lo, float), np.asarray(hi, float)
    n = np.ceil((hi - lo) / cell).astype(int) + 1
    axes = [lo[i] + np.arange(n[i]) * cell for i in range(3)]
    grid = np.stack(np.meshgrid(*axes, indexing="ij"), -1).reshape(-1, 3)
    v, t, _, _ = marching_cubes(f(grid).reshape(n), 0, spacing=(cell,) * 3)
    v = v + lo
    e = cell * .35
    g = np.stack([f(v + e * np.eye(3)[i]) - f(v - e * np.eye(3)[i]) for i in range(3)], 1)
    g /= np.maximum(np.linalg.norm(g, axis=1, keepdims=True), 1e-9)
    a, b, c = v[t[:, 0]], v[t[:, 1]], v[t[:, 2]]
    if (np.einsum("ij,ij->i", np.cross(b - a, c - a), g[t[:, 0]]) < 0).mean() > .5: t = t[:, ::-1]
    return v, g, t

def color(*hexes): return [np.array([int(h[i:i + 2], 16) / 255 for i in (0, 2, 4)]) ** 2.2 for h in hexes]

def blend(a, b, t): return a * (1 - t[:, None]) + b * t[:, None]

class Figure:
    """Parts with colours and, when it moves, which bones pull them how much."""
    def __init__(s, bones=None):
        s.parts, s.bones = [], bones

    def add(s, f, lo, hi, cell, paint, pull=None, look="body"):
        v, n, t = mesh(f, lo, hi, cell)
        c = paint(v, n) if callable(paint) else np.tile(paint, (len(v), 1))
        w = None
        if s.bones:
            w = np.zeros((len(v), len(s.bones.names)))
            pull = pull(v) if callable(pull) else {pull: np.ones(len(v))}
            for name, k in pull.items(): w[:, s.bones.i[name]] += np.maximum(k, 0)
            w /= np.maximum(w.sum(1, keepdims=True), 1e-9)
        s.parts.append((v, n, t, np.clip(c, 0, 1), w, look))

# ---- Bones and movements ----

def R(x=0,y=0,z=0):
    x,y,z=np.radians([x,y,z]);cx,sx,cy,sy,cz,sz=cos(x),sin(x),cos(y),sin(y),cos(z),sin(z)
    return np.array([[cy,0,sy],[0,1,0],[-sy,0,cy]])@np.array([[1,0,0],[0,cx,-sx],[0,sx,cx]])@np.array([[cz,-sz,0],[sz,cz,0],[0,0,1]])
def quat(M):
    t=np.trace(M)
    if t>0: s=np.sqrt(t+1)*2;q=[(M[2,1]-M[1,2])/s,(M[0,2]-M[2,0])/s,(M[1,0]-M[0,1])/s,s/4]
    else:
        i=int(np.argmax(np.diag(M)));j,k=(i+1)%3,(i+2)%3;s=np.sqrt(max(1+M[i,i]-M[j,j]-M[k,k],1e-12))*2;q=[0,0,0,(M[k,j]-M[j,k])/s];q[i]=s/4;q[j]=(M[j,i]+M[i,j])/s;q[k]=(M[k,i]+M[i,k])/s
    return np.array(q)/np.linalg.norm(q)
class Rig:
    def __init__(s,bones): s.names=[b[0] for b in bones];s.at={b[0]:np.array(b[1],float) for b in bones};s.up={b[0]:b[2] for b in bones};s.i={n:k for k,n in enumerate(s.names)}
    def pose(s,q):
        W={}
        for n in s.names:
            r,t,z=q.get(n,(np.eye(3),np.zeros(3),1.));p=s.up[n];l=s.at[n]-(s.at[p] if p else 0)+t;M=r*z
            W[n]=(M,l) if p is None else (W[p][0]@M,W[p][0]@l+W[p][1])
        return W
def K(keys):
    """Keys for one bone: time, turn (x, y, z in degrees), move, size."""
    t=np.array([k[0] for k in keys],float);A=np.array([list(k[1])+list(k[2] if len(k)>2 else (0,0,0))+[k[3] if len(k)>3 else 1.] for k in keys],float)
    def f(x):
        i=int(np.clip(np.searchsorted(t,x,'right')-1,0,len(t)-2));u=np.clip((x-t[i])/(t[i+1]-t[i]),0,1);u=u*u*(3-2*u);v=A[i]*(1-u)+A[i+1]*u;return R(*v[:3]),v[3:6],v[6]
    return f
def S(T,*w):
    """Swaying: for each of x, y, z turn and x, y, z move: size, how many times a loop, and when."""
    def f(x): v=[a*sin(2*pi*(n*x/T+p))+c for a,n,p,c in w]+[0]*(6-len(w));return R(*v[:3]),np.array(v[3:6],float),1.
    return f
O=(0,1,0,0)
Z=(0,0,0)

LOOKS = {
    "body": {"pbrMetallicRoughness": {"metallicFactor": 0, "roughnessFactor": .78}},
    "wet": {"pbrMetallicRoughness": {"metallicFactor": 0, "roughnessFactor": .16}},
    "stone": {"pbrMetallicRoughness": {"metallicFactor": 0, "roughnessFactor": .92}},
    "metal": {"pbrMetallicRoughness": {"metallicFactor": 1, "roughnessFactor": .34}},
    "glow": {"pbrMetallicRoughness": {"metallicFactor": 0}, "strong": 3.0},
    "eyes": {"pbrMetallicRoughness": {"metallicFactor": 0}, "strong": 5.5},
}

def write(path, scale, fig, clips=None):
    buf, views, accs, mats, prims = bytearray(), [], [], [], []
    def acc(a, kind, ct, limits=False, target=None):
        a = np.ascontiguousarray(a)
        while len(buf) % 4: buf.append(0)
        views.append({"buffer": 0, "byteOffset": len(buf), "byteLength": a.nbytes, **({"target": target} if target else {})})
        buf.extend(a.tobytes())
        d = {"bufferView": len(views) - 1, "componentType": ct, "count": a.size if kind == "SCALAR" else len(a), "type": kind}
        if limits:
            m = a.reshape(d["count"], -1)
            d["min"], d["max"] = [float(x) for x in m.min(0)], [float(x) for x in m.max(0)]
        accs.append(d)
        return len(accs) - 1
    groups = {}
    for p in fig.parts: groups.setdefault((p[5], tuple(np.round(p[3][0], 3)) if "strong" in LOOKS[p[5]] else None), []).append(p)
    total = 0
    for (look, tint), parts in groups.items():
        m = json.loads(json.dumps(LOOKS[look]))
        strong = m.pop("strong", None)
        m["name"] = look
        if strong:
            m["pbrMetallicRoughness"]["baseColorFactor"] = [*tint, 1]
            m["emissiveFactor"] = [float(x) for x in np.array(tint) / max(tint)]
            m["extensions"] = {"KHR_materials_emissive_strength": {"emissiveStrength": strong}}
        mats.append(m)
        at, tri = 0, []
        for p in parts:
            tri.append(p[2] + at)
            at += len(p[0])
        cat = lambda k: np.concatenate([p[k] for p in parts])
        a = {"POSITION": acc((cat(0) * scale).astype("<f4"), "VEC3", 5126, True, 34962), "NORMAL": acc(cat(1).astype("<f4"), "VEC3", 5126, False, 34962)}
        if not strong: a["COLOR_0"] = acc(cat(3).astype("<f4"), "VEC3", 5126, False, 34962)
        if fig.bones:
            w = cat(4)
            o = np.argsort(-w, 1)[:, :4]
            k = np.take_along_axis(w, o, 1)
            a["JOINTS_0"] = acc(o.astype("u1"), "VEC4", 5121, False, 34962)
            a["WEIGHTS_0"] = acc((k / k.sum(1, keepdims=True)).astype("<f4"), "VEC4", 5126, False, 34962)
        tri = np.concatenate(tri)
        total += len(tri)
        prims.append({"attributes": a, "indices": acc(tri.astype("<u4").ravel(), "SCALAR", 5125, False, 34963), "material": len(mats) - 1})
    g = {"asset": {"version": "2.0", "generator": "Shonit Engine figures.py", "copyright": "Shonit Engine contributors, MIT licence"}, "scene": 0}
    if fig.bones:
        rig = fig.bones
        rest = {n: rig.at[n] - (rig.at[rig.up[n]] if rig.up[n] else 0) for n in rig.names}
        nodes = [{"name": n, "translation": [float(x * scale) for x in rest[n]]} for n in rig.names]
        for k, n in enumerate(rig.names):
            if rig.up[n]: nodes[rig.i[rig.up[n]]].setdefault("children", []).append(k)
        undo = np.tile(np.eye(4, dtype="<f4"), (len(rig.names), 1, 1))
        for k, n in enumerate(rig.names): undo[k, 3, :3] = -rig.at[n] * scale
        nodes.append({"name": "mesh", "mesh": 0, "skin": 0})
        g["skins"] = [{"joints": list(range(len(rig.names))), "inverseBindMatrices": acc(undo.reshape(-1, 16), "MAT4", 5126), "skeleton": 0}]
        g["animations"] = []
        for name, (length, tracks) in clips.items():
            ts = np.linspace(0, length, max(int(length * 30), 2) + 1)
            ti = acc(ts.astype("<f4"), "SCALAR", 5126, True)
            samplers, channels = [], []
            for n, track in tracks.items():
                turns, moves, sizes = [], [], []
                for x in ts:
                    r, t, z = track(x)
                    q = quat(r)
                    turns.append(-q if turns and turns[-1] @ q < 0 else q)
                    moves.append((rest[n] + t) * scale)
                    sizes.append([z] * 3)
                for where, v, kind in (("rotation", turns, "VEC4"), ("translation", moves, "VEC3"), ("scale", sizes, "VEC3")):
                    samplers.append({"input": ti, "output": acc(np.array(v, "<f4"), kind, 5126), "interpolation": "LINEAR"})
                    channels.append({"sampler": len(samplers) - 1, "target": {"node": rig.i[n], "path": where}})
            g["animations"].append({"name": name, "samplers": samplers, "channels": channels})
        roots = [0, len(nodes) - 1]
    else:
        nodes, roots = [{"name": "mesh", "mesh": 0}], [0]
    while len(buf) % 4: buf.append(0)
    g.update(scenes=[{"nodes": roots}], nodes=nodes, meshes=[{"primitives": prims}], materials=mats, accessors=accs, bufferViews=views, buffers=[{"byteLength": len(buf)}],
             extensionsUsed=["KHR_materials_emissive_strength"])
    j = json.dumps(g, separators=(",", ":")).encode()
    j += b" " * (-len(j) % 4)
    full = os.path.join(HERE, path)
    os.makedirs(os.path.dirname(full), exist_ok=True)
    with open(full, "wb") as out:
        out.write(struct.pack("<4sII", b"glTF", 2, 28 + len(j) + len(buf)) + struct.pack("<I4s", len(j), b"JSON") + j + struct.pack("<I4s", len(buf), b"BIN\0") + bytes(buf))
    print(f"{path}: {total} triangles, {(28 + len(j) + len(buf)) // 1024} KB")

# ---- The figures ----

def slime():
    f = Figure()
    pale, deep, dark = color("a6e05a", "2f8f3a", "10301a")
    eye, = color("ffd23a")
    drips = [(a, .30 + .05 * sin(a * 5), .10 + .05 * cos(a * 3)) for a in np.linspace(0, 2 * pi, 9)[:-1] + .2]
    def body(p):
        d = ball(p, (0, .40, 0), (.50, .56, .47))
        d = melt(d, ball(p, (.02, .80, -.02), (.17, .20, .16)), .20)
        for a, r, s in drips: d = melt(d, ball(p, (cos(a) * .46, s * .5, sin(a) * .43), (.15, .11, .15)), .11)
        d = cut(d, ball(p, (0, .335, .47), (.19, .060 , .12)), .03)
        for x in (-.155, .155): d = cut(d, ball(p, (x, .53, .425), (.085, .10, .07)), .03)
        return np.maximum(d, -p[:, 1])
    def paint(v, n):
        c = blend(deep, pale, np.clip(step(v[:, 1], .0, .85) + .18 * noise(v, .35), 0, 1))
        inside = np.maximum(step(-ball(v, (0, .335, .47), (.205, .075, .13)), -.012, .006), max_of([step(-ball(v, (x, .53, .425), (.095, .11, .08)), -.012, .006) for x in (-.155, .155)]))
        return blend(c, dark, inside)
    f.add(body, (-.72, -.02, -.72), (.72, 1.08, .72), .021, paint, look="wet")
    for x in (-.155, .155): f.add(lambda p: ball(p, (x * .98, .525, .385), (.052, .066, .05)), (x - .08, .44, .31), (x + .08, .61, .46), .010, eye, look="eyes")
    for x, y, z, r in ((.33, .60, .24, .05), (-.38, .35, .28, .04), (.10, .93, .10, .035), (-.20, .74, -.28, .045)):
        f.add(lambda p: ball(p, (x, y, z), r), np.array((x, y, z)) - r * 1.3, np.array((x, y, z)) + r * 1.3, r / 5, pale, look="wet")
    write("games/archer/models/slime.glb", 1.2, f)

def max_of(all): return np.max(np.stack(all), 0)

def robe(p, top, r0, r1, folds, wave, ragged):
    """A long robe with folds, open at the ragged hem. It is `r0` wide at the ground and `r1` at `top`."""
    a = np.arctan2(p[:, 0], p[:, 2])
    y = np.clip(p[:, 1] / top, 0, 1)
    r = r1 + (r0 - r1) * (1 - y) ** 1.35
    r = r * (1 + wave * (1 - y) * sin(a * folds + 2.2 * sin(a * 2) + 3 * y))
    d = (np.hypot(p[:, 0], p[:, 2]) - r) * .80
    hem = ragged * (.6 + .4 * sin(a * 5 + 1) + .5 * np.abs(sin(a * 11)))
    return np.maximum(np.maximum(d, p[:, 1] - top), hem - p[:, 1])

def robe_pull(v, rig, chest=None):
    """The hem swings, with its sides on bones of their own, and the top follows the body."""
    x, y = v[:, 0], v[:, 1]
    low = step(y, .34, .12)
    l, r = step(x, .05, .20), step(x, -.05, -.20)
    up = step(y, .32, .44) if chest else np.zeros(len(v))
    out = {"body": (1 - low) * (1 - up), "hemL": low * l, "hemR": low * r, "hem": low * (1 - l - r)}
    if chest: out[chest] = up
    return out

def blue_reaper():
    """The lantern keeper: an empty hood, a staff with a moon, and a lamp with a cold flame."""
    rig = Rig([("root", (0, 0, 0), None), ("body", (0, .34, 0), "root"), ("head", (0, .56, 0), "body"), ("hood", (0, .86, -.10), "head"), ("staff", (.20, .45, .15), "body"), ("armR", (-.13, .50, .02), "body"),
               ("lantern", (-.33, .47, .13), "armR"), ("hem", (0, .30, -.04), "body"), ("hemL", (.14, .30, 0), "body"), ("hemR", (-.14, .30, 0), "body")])
    f = Figure(rig)
    night, sea, foam, void, bone, wood, brass = color("1b2a5c", "2c7fa0", "8fd6e0", "05060d", "c9d2d6", "4a3526", "c79a4a")
    flame, = color("5fe6ff")
    def cloth(p):
        d = robe(p, .56, .27, .115, 8, .13, .07)
        d = melt(d, ball(p, (0, .50, 0), (.17, .085, .125)), .06)
        d = melt(d, limb(p, (.12, .50, .02), (.20, .455, .13), .052, .062), .04)
        return melt(d, limb(p, (-.12, .50, .02), (-.29, .505, .11), .052, .068), .04)
    def cloth_paint(v, n):
        c = blend(night, sea, np.clip(step(v[:, 1], .34, .0) * .85 + .22 * noise(v, .25, 2), 0, 1))
        return blend(c, foam, step(v[:, 1], .085, .02) * .5)
    def cloth_pull(v):
        w = robe_pull(v, rig)
        r, l = step(v[:, 0], -.15, -.24) * step(v[:, 1], .36, .43), step(v[:, 0], .15, .20) * step(v[:, 1], .36, .42) * step(v[:, 2], .02, .10)
        for k in w: w[k] = w[k] * (1 - r) * (1 - l)
        w["armR"], w["staff"] = r, l * .8
        w["body"] = w["body"] + l * .2
        return w
    f.add(cloth, (-.42, -.01, -.36), (.36, .62, .36), .0125, cloth_paint, cloth_pull)
    def hood(p):
        d = ball(p, (0, .70, -.01), (.170, .185, .165))
        d = melt(d, chain(p, [(0, .82, -.06), (0, .90, -.13), (.01, .935, -.23), (.02, .90, -.31)], [.095, .062, .036, .012], .04), .06)
        d = melt(d, ball(p, (0, .555, 0), (.15, .05, .13)), .05)
        return cut(d, ball(p, (0, .685, .115), (.112, .135, .135)), .022)
    def hood_paint(v, n):
        c = blend(night, sea, np.clip(.25 + .25 * noise(v, .2, 3), 0, .6))
        rim = np.exp(-(ball(v, (0, .685, .115), (.118, .141, .141)) / .010) ** 2) * step(v[:, 2], .06, .10)
        return blend(blend(c, void, step(-ball(v, (0, .685, .115), (.114, .137, .137)), -.004, .004)), foam, rim * .75)
    f.add(hood, (-.24, .48, -.36), (.24, 1.0, .24), .0115, hood_paint, lambda v: {"head": 1 - step(v[:, 2], -.08, -.20) * step(v[:, 1], .72, .84), "hood": step(v[:, 2], -.08, -.20) * step(v[:, 1], .72, .84)})
    for x in (-.043, .043): f.add(lambda p: ball(p, (x, .695, .035), (.019, .030, .016)), (x - .03, .65, .01), (x + .03, .74, .06), .0045, flame, "head", "eyes")
    for x, y, z, bone_ in ((.20, .45, .150, "staff"), (-.325, .505, .125, "armR")):
        f.add(lambda p: melt(ball(p, (x, y, z), (.030, .036, .030)), melt(limb(p, (x, y + .012, z), (x - .012, y - .02, z + .034), .012, .008), limb(p, (x, y - .01, z), (x + .012, y - .035, z + .028), .012, .008), .01), .012), (x - .06, y - .07, z - .05), (x + .06, y + .06, z + .07), .006, bone, bone_)
    # the staff, with a moon that holds a light
    f.add(lambda p: limb(p + np.stack([.006 * sin(p[:, 1] * 16), 0 * p[:, 1], .006 * cos(p[:, 1] * 13)], 1), (.20, .03, .155), (.20, .80, .155), .014, .012), (.16, 0, .11), (.24, .84, .20), .0075, lambda v, n: blend(wood, wood * .5, np.clip(.5 + .5 * noise(v, .08, 5), 0, 1)), "staff")
    moon = np.array((.20, .895, .155))
    def crescent(p):
        q = p - moon
        ring = np.hypot(np.hypot(q[:, 0], q[:, 1]) - .078, q[:, 2])
        a = np.arctan2(q[:, 0], -q[:, 1])
        return ring - .020 * np.clip(1.18 - (np.abs(a) / 2.55) ** 2, .02, 1) + np.where(np.abs(a) > 2.6, .03, 0)
    f.add(crescent, moon - .115, moon + .115, .0062, brass, "staff", "metal")
    f.add(lambda p: ball(p, moon + (0, .004, 0), (.030, .040, .030)), moon - .05, moon + .05, .0062, flame, "staff", "glow")
    # the lamp
    x, y, z = -.33, .285, .13
    at = np.array((x, y, z))
    def frame(p):
        d = limb(p, (x, .47, z), (x, y + .10, z), .0055)
        d = np.minimum(d, np.maximum(box(p, at + (0, .083, 0), (.062, .016, .062), .006), -1))
        d = np.minimum(d, limb(p, at + (0, .088, 0), at + (0, .122, 0), .046, .010))
        d = np.minimum(d, box(p, at - (0, .083, 0), (.062, .013, .062), .006))
        for a in (-1, 1):
            for b in (-1, 1): d = np.minimum(d, limb(p, at + (a * .050, -.08, b * .050), at + (a * .050, .08, b * .050), .0075))
        return d
    f.add(frame, at - (.08, .12, .08), at + (.08, .21, .08), .0065, brass, "lantern", "metal")
    f.add(lambda p: melt(ball(p, at - (0, .018, 0), (.034, .040, .034)), limb(p, at, at + (.006, .055, 0), .020, .003), .02), at - .07, at + .07, .0065, flame, "lantern", "glow")
    write("games/archer/models/blue-reaper.glb", 1.75, f, BLUE)

def purple_reaper():
    """The last enemy: a horned mask, a mane like smoke, and a scythe as long as itself."""
    rig = Rig([("root", (0, 0, 0), None), ("body", (0, .27, 0), "root"), ("chest", (0, .42, .02), "body"), ("head", (0, .60, .04), "chest"), ("tail1", (0, .80, -.10), "head"), ("tail2", (0, .66, -.27), "tail1"), ("scythe", (0, .46, .20), "chest"),
               ("hem", (0, .30, -.05), "body"), ("hemL", (.13, .28, .03), "body"), ("hemR", (-.13, .28, .03), "body"), ("footL", (.095, .07, .05), "root"), ("footR", (-.095, .07, .05), "root")])
    f = Figure(rig)
    plum, wine, ash, black, mask, iron, gold, smoke = color("3b1a5e", "7a2a86", "b9a4c9", "120a1a", "e6ddcf", "8d93a3", "c9973f", "241035")
    red, = color("ff2a3c")
    def cloth(p):
        d = robe(p, .52, .285, .15, 7, .12, .085)
        d = melt(d, ball(p, (0, .455, .01), (.200, .115, .140)), .06)
        for s in (-1, 1): d = melt(d, limb(p, (s * .20, .51, .02), (s * .155 if s < 0 else .13, .435 if s < 0 else .49, .18), .056, .046), .035)
        return d
    def cloth_paint(v, n):
        c = blend(plum, wine, np.clip(step(v[:, 1], .36, .0) * .7 + .25 * noise(v, .22, 7), 0, 1))
        belt = step(np.abs(v[:, 1] - .345 - .01 * sin(np.arctan2(v[:, 0], v[:, 2]) * 3)), .024, .017)
        return blend(blend(c, ash, step(v[:, 1], .115, .04) * .35), gold * .8, belt)
    def cloth_pull(v):
        w = robe_pull(v, rig, "chest")
        arm = step(v[:, 2], .075, .16) * step(v[:, 1], .37, .42)
        for k in w: w[k] = w[k] * (1 - arm)
        w["scythe"], w["chest"] = arm * .7, w["chest"] + arm * .3
        return w
    f.add(cloth, (-.36, -.01, -.36), (.36, .62, .36), .0125, cloth_paint, cloth_pull)
    for s, n_ in ((1, "footL"), (-1, "footR")):
        f.add(lambda p: np.maximum(melt(ball(p, (s * .095, .045, .10), (.058, .052, .095)), limb(p, (s * .095, .05, .05), (s * .095, .15, .02), .045, .04), .03), -p[:, 1]), (s * .095 - .08, -.01, -.05), (s * .095 + .08, .21, .22), .0095, black * 2 + .01, n_)
    # shoulders with spikes
    for s in (-1, 1):
        def guard(p):
            d = cut(ball(p, (s * .205, .545, .0), (.090, .070, .095)), ball(p, (s * .185, .49, .0), (.085, .062, .10)), .01)
            for a, l in ((-.35, .075), (.25, .10), (.85, .07)):
                e = np.array((s * sin(a + .35), cos(a + .35), 0))
                d = melt(d, limb(p, np.array((s * .205, .545, 0)) + e * .055, np.array((s * .205, .545, 0)) + e * (.075 + l), .018, .002), .014)
            return d
        f.add(guard, (s * .22 - .16, .44, -.12), (s * .22 + .18, .76, .12), .0085, iron * .7, "chest", "metal")
    # the head: a bone mask in a dark cowl
    def cowl(p):
        d = ball(p, (0, .725, -.005), (.142, .155, .135))
        d = melt(d, ball(p, (0, .585, .0), (.135, .05, .11)), .05)
        return d
    f.add(cowl, (-.2, .5, -.18), (.2, .92, .18), .012, lambda v, n: blend(smoke, plum, np.clip(.4 + .4 * noise(v, .15, 9), 0, 1)), "head")
    def face(p):
        q = p.copy()
        q[:, 0] = np.abs(q[:, 0])
        d = ball(q, (0, .735, .055), (.108, .118, .105))
        d = melt(d, ball(q, (0, .640, .098), (.058, .062, .058)), .05)
        d = melt(d, limb(q, (.028, .795, .150), (.092, .815, .105), .017, .011), .018)
        d = cut(d, ball(q, (.050, .745, .150), (.036, .030, .045)), .012)
        d = cut(d, limb(q, (.006, .692, .170), (.014, .672, .170), .008, .010), .006)
        for x in (.0, .017, .034): d = cut(d, limb(q, (x, .640 + x * .2, .165 - x * .5), (x, .605 + x * .35, .162 - x * .5), .0042), .004)
        return np.maximum(d, .02 - p[:, 2])
    def face_paint(v, n):
        q = np.abs(v[:, 0])
        c = blend(mask, mask * .55, np.clip(.35 + .5 * noise(v, .09, 4), 0, 1) * .6)
        hole = step(-ball(np.c_[q, v[:, 1:]], (.050, .745, .150), (.040, .034, .050)), -.008, .006)
        stripe = step(np.abs(q - .062 - (.70 - v[:, 1]) * .25), .011, .006) * step(v[:, 1], .725, .705) * step(v[:, 1], .625, .645)
        return blend(blend(c, wine * .9, stripe), black, hole)
    f.add(face, (-.15, .55, 0), (.15, .89, .22), .0082, face_paint, "head")
    for x in (-.050, .050): f.add(lambda p: ball(p, (x, .745, .128), (.017, .014, .014)), (x - .025, .72, .105), (x + .025, .77, .15), .004, red, "head", "eyes")
    for s in (-1, 1):
        def horn(p): return chain(p, [(s * .085, .830, .02), (s * .150, .880, .015), (s * .195, .945, .0), (s * .190, 1.01, .025), (s * .150, 1.055, .055)], [.038, .032, .024, .014, .003], .02)
        f.add(horn, (s * .14 - .12, .77, -.05), (s * .14 + .12, 1.08, .10), .0085, lambda v, n: blend(black * 1.5 + .012, ash, step(v[:, 1], .86, 1.05) * (.75 + .25 * sin(v[:, 1] * 160))), "head")
    # the mane, which drifts behind it
    def mane(p):
        d = chain(p, [(0, .84, -.06), (0, .86, -.16), (.01, .76, -.26), (0, .62, -.31), (-.01, .47, -.32), (0, .34, -.36)], [.085, .100, .095, .080, .055, .008], .05)
        for k, (x, y, z, l) in enumerate(((.075, .80, -.20, .20), (-.08, .78, -.21, .22), (.06, .64, -.29, .20), (-.055, .60, -.30, .21), (.035, .90, -.14, .10), (-.04, .90, -.13, .11))):
            up = k > 3
            d = melt(d, chain(p, [(x, y, z), (x * 1.5, y + (.06 if up else -l * .45), z - .05), (x * 1.9, y + (.13 if up else -l), z - .06 - (.03 if up else .07))], [.050, .034, .003], .03), .035)
        return d + .006 * noise(p, .07, 12)
    f.add(mane, (-.26, .28, -.50), (.26, 1.08, .06), .0135, lambda v, n: blend(smoke, wine, np.clip(step(v[:, 2], -.12, -.42) + .3 * noise(v, .16, 8), 0, 1)),
          lambda v: {"head": 1 - step(v[:, 2], -.06, -.17), "tail1": step(v[:, 2], -.06, -.17) * step(v[:, 1], .56, .72), "tail2": step(v[:, 2], -.06, -.17) * (1 - step(v[:, 1], .56, .72))})
    # the scythe: down on its right, up on its left
    a, b = np.array((-.40, .10, .205)), np.array((.285, .705, .205))
    f.add(lambda p: np.minimum(limb(p, a, b, .0145), np.minimum(limb(p, a, a - (b - a) * .05, .021, .004), limb(p, b - (b - a) * .10, b, .024, .020))), (-.48, .02, .16), (.33, .75, .25), .0088, lambda v, n: blend(black * 2 + .02, gold, step(v[:, 0], .19, .22) + step(v[:, 0], -.375, -.39)), "scythe")
    for h in ((-.145, .435), (.125, .495)):
        t = ((h[0] - a[0]) / (b[0] - a[0]))
        c = a + (b - a) * t
        f.add(lambda p: melt(ball(p, c, (.040, .040, .040)), ball(p, c + (0, .0, .022), (.034, .030, .028)), .02), c - .065, c + .065, .0085, black * 2.2 + .012, "scythe")
    def blade(p):
        # part of a ring, wide near the shaft, thin and sharp at its tip
        c = np.array((.215, .385))
        q = p[:, :2] - c
        ang = np.arctan2(q[:, 1], q[:, 0])
        t = np.clip((1.42 - ang) / 2.0, 0, 1)
        r = np.hypot(q[:, 0], q[:, 1])
        wide = .062 * (1 - t) ** .75 + .003
        edge = np.abs(r - (.292 - .5 * wide)) - wide * .5
        thin = np.abs(p[:, 2] - .205) - .012 * np.clip((.292 - r) / wide * -1 + 1.25, .10, 1)
        return np.maximum(np.maximum(edge, thin) * .7, np.maximum(ang - 1.50, -.62 - ang) * .2)
    f.add(blade, (.12, .12, .175), (.54, .72, .235), .0058, lambda v, n: blend(iron * .55, iron * 1.5, step(np.hypot(v[:, 0] - .215, v[:, 1] - .385), .255, .288)), "scythe", "metal")
    write("games/archer/models/purple-reaper.glb", 3.0, f, PURPLE)

def fox():
    """A guardian fox of stone, as they sit in front of shrines, with a red bib."""
    f = Figure()
    pale, grey, moss, red, gold = color("a7a69c", "6f7068", "5d6b34", "a8211c", "d0a040")
    def body(q):
        p = q.copy()
        p[:, 0] = np.abs(p[:, 0])
        d = chain(p, [(0, .24, -.10), (0, .42, -.02), (0, .56, .06)], [.150, .125, .085], .06)
        d = melt(d, ball(p, (.085, .20, -.08), (.085, .115, .135)), .04)
        d = melt(d, ball(p, (.095, .115, .04), (.045, .035, .085)), .03)
        d = melt(d, chain(p, [(.055, .44, .08), (.060, .26, .125), (.060, .125, .135)], [.058, .040, .034], .03), .035)
        d = melt(d, ball(p, (.060, .115, .160), (.040, .030, .055)), .02)
        d = melt(d, limb(p, (0, .54, .05), (0, .66, .075), .078, .068), .05)
        d = melt(d, ball(p, (0, .725, .085), (.098, .088, .098)), .035)
        d = melt(d, limb(p, (0, .700, .150), (0, .680, .245), .050, .024), .045)
        d = melt(d, ball(p, (.050, .690, .110), (.055, .045, .060)), .03)
        ear = np.maximum(limb(p, (.058, .775, .065), (.085, .925, .045), .046, .004), np.abs(p[:, 2] - .06 + (p[:, 1] - .78) * .12) - .026)
        d = melt(d, ear, .015)
        d = cut(d, limb(p, (.062, .800, .096), (.080, .885, .078), .020, .004), .008)
        d = cut(d, limb(p, (.030, .742, .176), (.066, .756, .152), .0085, .005), .006)
        return d
    def tail(p): return chain(p, [(.03, .17, -.20), (.08, .24, -.31), (.09, .42, -.36), (.06, .62, -.31), (.03, .78, -.25), (.02, .90, -.26)], [.055, .085, .110, .100, .062, .006], .05)
    whole = lambda p: melt(body(p), tail(p), .03)
    def paint(v, n):
        c = blend(grey, pale, np.clip(.55 + .35 * n[:, 1] + .35 * noise(v, .10, 21), 0, 1))
        return blend(c, moss, np.clip(step(noise(v, .22, 22) + .5 * n[:, 1] - v[:, 1] * .9, .25, .9), 0, 1) * .75)
    f.add(whole, (-.24, .085, -.50), (.24, .97, .31), .0118, paint, look="stone")
    f.add(lambda p: box(p, (0, .05, -.05), (.235, .05, .33), .012), (-.25, -.012, -.40), (.25, .115, .30), .0165, paint, look="stone")
    # the bib lies on its chest
    def bib(p):
        near = np.abs(whole(p) - .006) - .008
        a = np.hypot(p[:, 0] * 1.05, p[:, 1] - .585)
        return np.maximum(np.maximum(near, a - .150 - .006 * cos(np.arctan2(p[:, 0], .585 - p[:, 1]) * 11)), np.maximum(.045 - p[:, 2] + (p[:, 1] - .5) * .4, p[:, 1] - .605))
    f.add(bib, (-.19, .40, .0), (.19, .63, .24), .0072, lambda v, n: blend(red, red * .5, np.clip(.4 + .5 * noise(v, .08, 5), 0, 1)))
    f.add(lambda p: ball(p, (0, .540, .168), .023), (-.03, .51, .138), (.03, .57, .198), .005, gold, look="metal")
    for path in ("games/archer/models/guardian.glb", "games/showroom/models/statue.glb"): write(path, 1.0, f)

# ---- Movements: for each clip its length and what each bone does ----

BLUE = {'Idle':(2.8,{'body':S(2.8,(2.5,1,0,2),(4,1,.25,0),(2,1,.5,0)),'head':S(2.8,(3,1,.3,0),(6,1,.1,0),(2,1,.7,0)),'hood':S(2.8,(6,1,.4,0),(8,1,.6,0)),'staff':S(2.8,(3,1,.2,0),O,(4,1,.45,0)),'armR':S(2.8,(4,1,.6,0),O,(5,1,.1,0)),'lantern':S(2.8,(12,2,.1,0),O,(10,2,.35,0)),'hem':S(2.8,(9,1,.3,6)),'hemL':S(2.8,(7,2,.1,5),O,(8,1,.4,0)),'hemR':S(2.8,(7,2,.4,5),O,(9,1,.8,0))}),
    'Glide':(1.4,{'body':S(1.4,(2,1,0,16),(3,1,.25,0),(3,1,.5,0)),'head':S(1.4,(2,1,.3,-9)),'hood':S(1.4,(6,2,.4,10),(6,1,.6,0)),'staff':S(1.4,(3,1,.2,10),O,(4,1,.45,0)),'armR':S(1.4,(4,1,.6,14)),'lantern':S(1.4,(10,2,.1,22),O,(9,1,.35,0)),'hem':S(1.4,(10,2,.3,30)),'hemL':S(1.4,(9,2,.1,28),O,(6,1,.4,0)),'hemR':S(1.4,(9,2,.4,28),O,(6,1,.8,0))}),
    'Cast':(1.1,{'body':K([(0,Z),(.38,(-14,-22,0)),(.55,(18,16,0),(0,0,.06)),(.75,(14,12,0),(0,0,.05)),(1.1,Z)]),'armR':K([(0,Z),(.38,(-70,0,-18)),(.55,(-88,20,0)),(.78,(-80,16,0)),(1.1,Z)]),'lantern':K([(0,Z),(.38,(46,0,0)),(.55,(104,0,0)),(.7,(66,0,0)),(1.1,Z)]),'staff':K([(0,Z),(.4,(12,0,10)),(.6,(-14,0,-8)),(1.1,Z)]),'head':K([(0,Z),(.38,(-8,12,0)),(.55,(6,-10,0)),(1.1,Z)]),'hem':K([(0,Z),(.4,(-14,0,0)),(.62,(24,0,0)),(1.1,Z)])}),
    'Hurt':(.45,{'body':K([(0,Z),(.12,(-24,14,8),(0,0,-.05)),(.45,Z)]),'head':K([(0,Z),(.14,(-18,-12,0)),(.45,Z)]),'lantern':K([(0,Z),(.15,(40,0,0)),(.45,Z)])}),
    'Die':(1.3,{'root':K([(0,Z),(.45,(0,60,0),(0,.10,0),1.06),(1.3,(0,560,0),(0,.02,0),.02)]),'body':K([(0,Z),(.4,(-30,0,0)),(1.3,(-10,0,20))]),'armR':K([(0,Z),(.4,(-50,0,-40)),(1.3,(-60,0,-60))]),'staff':K([(0,Z),(.4,(-20,0,40)),(1.3,(-20,0,70))])})}

PURPLE = {'Idle':(2.6,{'body':S(2.6,(1.5,1,0,0),(3,1,.2,0),O,O,(.008,2,0,0)),'head':S(2.6,(3,1,.4,2),(5,1,.1,0),(2,1,.6,0)),'tail1':S(2.6,(6,1,.1,0),(8,1,.35,0)),'tail2':S(2.6,(9,1,.3,0),(12,1,.55,0)),'scythe':S(2.6,(2,1,.3,0),O,(2,1,.1,0)),'hem':S(2.6,(4,1,.5,0)),'hemL':S(2.6,O,O,(2,1,.2,0)),'hemR':S(2.6,O,O,(2,1,.7,0))}),
    'Walk':(1.0,{'body':S(1.,(1,2,0,5),(6,1,0,0),(4,1,.0,0),O,(.018,2,.1,.012)),'head':S(1.,(3,2,.3,-3),(-5,1,0,0),(3,1,.1,0)),'tail1':S(1.,(9,2,.1,0),(10,1,.2,0)),'tail2':S(1.,(13,2,.3,0),(15,1,.35,0)),'scythe':S(1.,(4,2,.2,-4),O,(3,1,.2,0)),'hem':S(1.,(9,2,.2,12),(6,1,0,0)),'hemL':S(1.,(10,1,.05,0),O,(4,1,.3,2)),'hemR':S(1.,(10,1,.55,0),O,(4,1,.8,-2)),
        'footL':lambda t:(R(18*sin(2*pi*t+.6),0,0),np.array([0,max(0,.055*sin(2*pi*t)),.075*-cos(2*pi*t)]),1.),'footR':lambda t:(R(18*sin(2*pi*t+pi+.6),0,0),np.array([0,max(0,.055*sin(2*pi*t+pi)),.075*-cos(2*pi*t+pi)]),1.)}),
    'Slam':(1.5,{'body':K([(0,Z),(.55,(-16,14,0),(0,-.02,-.04)),(.70,(-18,16,0),(0,-.02,-.05)),(.84,(32,-8,0),(0,-.05,.10)),(1.05,(30,-8,0),(0,-.05,.10)),(1.5,Z)]),'chest':K([(0,Z),(.6,(-12,10,0)),(.84,(18,-6,0)),(1.1,(16,-5,0)),(1.5,Z)]),'scythe':K([(0,Z),(.55,(-64,0,24),(0,.17,.20)),(.70,(-70,0,24),(0,.19,.20)),(.84,(52,0,-6),(0,-.02,.05)),(1.08,(48,0,-6),(0,-.02,.05)),(1.5,Z)]),'head':K([(0,Z),(.6,(-10,0,0)),(.84,(-14,0,0)),(1.5,Z)]),'tail1':K([(0,Z),(.6,(18,0,0)),(.9,(-32,0,0)),(1.5,Z)]),'tail2':K([(0,Z),(.65,(24,0,0)),(.95,(-40,0,0)),(1.5,Z)]),'hem':K([(0,Z),(.6,(-10,0,0)),(.9,(28,0,0)),(1.5,Z)])}),
    'Spin':(1.8,{'root':K([(0,Z),(.55,(0,55,0)),(.65,(0,58,0)),(.95,(0,-180,0),(0,.05,0)),(1.25,(0,-440,0),(0,.05,0)),(1.45,(0,-690,0)),(1.8,(0,-720,0))]),'body':K([(0,Z),(.55,(8,12,0),(0,-.04,0)),(.9,(10,0,0)),(1.4,(10,0,0)),(1.8,Z)]),'scythe':K([(0,Z),(.5,(-18,30,-30),(.03,.0,.05)),(.8,(-62,0,-38),(0,-.03,.12)),(1.4,(-62,0,-38),(0,-.03,.12)),(1.8,Z)]),'hem':K([(0,Z),(.8,(30,20,0)),(1.4,(34,24,0)),(1.8,Z)]),'hemL':K([(0,Z),(.8,(0,0,26)),(1.4,(0,0,28)),(1.8,Z)]),'hemR':K([(0,Z),(.8,(0,0,-26)),(1.4,(0,0,-28)),(1.8,Z)]),'tail1':K([(0,Z),(.55,(0,-25,0)),(.9,(10,48,0)),(1.4,(10,50,0)),(1.8,Z)]),'tail2':K([(0,Z),(.55,(0,-30,0)),(.9,(16,44,0)),(1.4,(16,46,0)),(1.8,Z)])}),
    'Summon':(1.6,{'body':K([(0,Z),(.5,(10,0,0),(0,-.05,0)),(.9,(-12,0,0),(0,.03,0)),(1.3,(-12,0,0),(0,.03,0)),(1.6,Z)]),'scythe':K([(0,Z),(.5,(12,0,0)),(.9,(-50,0,52),(0,.20,.20)),(1.3,(-46,0,56),(0,.20,.20)),(1.6,Z)]),'head':K([(0,Z),(.5,(14,0,0)),(.9,(-20,0,0)),(1.02,(-20,9,0)),(1.14,(-20,-9,0)),(1.26,(-20,7,0)),(1.6,Z)]),'tail1':K([(0,Z),(.9,(22,0,0)),(1.6,Z)])}),
    'Hurt':(.45,{'body':K([(0,Z),(.12,(-14,12,0),(0,0,-.03)),(.45,Z)]),'head':K([(0,Z),(.14,(-16,-10,6)),(.45,Z)]),'tail1':K([(0,Z),(.2,(18,0,0)),(.45,Z)])}),
    'Die':(2.4,{'root':K([(0,Z),(1.3,Z),(2.4,(0,200,0),(0,-.05,0),.02)]),'body':K([(0,Z),(.3,(-16,10,0)),(.7,(14,-6,4),(0,-.08,0)),(1.3,(34,0,8),(0,-.17,.04)),(2.4,(40,0,8),(0,-.2,.05))]),'scythe':K([(0,Z),(.3,(-30,0,10)),(.8,(30,0,-40),(0,-.10,.10)),(1.3,(60,0,-60),(0,-.22,.16)),(2.4,(60,0,-60),(0,-.22,.16))]),'head':K([(0,Z),(.3,(-24,0,0)),(1.2,(30,0,12)),(2.4,(34,0,14))]),'tail1':K([(0,Z),(.4,(30,0,0)),(1.3,(-30,0,0)),(2.4,(-30,0,0))])}),
    'Charge':(.6,{'body':S(.6,(1,1,0,24),O,O,O,(.012,1,0,0)),'head':lambda t:(R(-20,0,0),np.zeros(3),1.),'scythe':S(.6,(3,1,0,-50),O,(0,1,0,-22)),'hem':S(.6,(8,2,0,40)),'tail1':S(.6,(6,2,0,20)),'tail2':S(.6,(9,2,.2,20)),'footL':lambda t:(R(30,0,0),np.array([0,.03,-.05]),1.),'footR':lambda t:(R(30,0,0),np.array([0,.03,-.05]),1.)})}

if __name__ == "__main__":
    all = {"slime": slime, "blue-reaper": blue_reaper, "purple-reaper": purple_reaper, "fox": fox}
    for name in sys.argv[1:] or all: all[name]()
