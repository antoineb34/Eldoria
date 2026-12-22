#!/usr/bin/env python3
"""Make two small, original, editable scenery studies for Eldoria Forge."""
import argparse
from collections import Counter
from math import cos, sin, tau
from pathlib import Path
import json
import random


def cross(a, b):
    x, y, z = a
    u, v, w = b
    return y*w-z*v, z*u-x*w, x*v-y*u


def check(vertices, faces):
    """Closed, integral, nonzero triangles and Forge clockwise front faces."""
    edges = Counter()
    volume = 0
    for i, j, k in faces:
        a, b, c = (vertices[t] for t in (i, j, k))
        normal = cross(tuple(x-y for x, y in zip(b, a)), tuple(x-y for x, y in zip(c, a)))
        if not any(normal):
            raise ValueError("Collapsed triangle after rounding")
        volume += sum(x*y for x, y in zip(a, normal))
        edges.update([(i, j), (j, k), (k, i)])
    if any(n != 1 or edges[b, a] != 1 for (a, b), n in edges.items()):
        raise ValueError("Unpaired edge or inconsistent winding")
    if volume >= 0 or len(set(vertices)) != len(vertices):
        raise ValueError("Wrong winding or repeated position")


def loft(name, color, rings, tip):
    """Join equal-length loops. Cap the bottom and finish at a ridge or tip."""
    n = len(rings[0])
    center = tuple(sum(p[d] for p in rings[0]) / n for d in range(3))
    vertices = [tuple(map(round, p)) for ring in rings for p in ring]
    vertices.extend([tuple(map(round, center)), tuple(map(round, tip))])
    faces = []
    for i in range(n):
        j = (i+1) % n
        faces.append((len(vertices)-2, j, i))
        for row in range(len(rings)-1):
            a, b = row*n+i, row*n+j
            faces.extend([(a, b, a+n), (b, b+n, a+n)])
        start = (len(rings)-1)*n
        faces.append((len(vertices)-1, start+i, start+j))
    check(vertices, faces)
    return name, color, vertices, faces


def outcrop(rng):
    # Three overlapping fault blocks with a common strike and sloping crowns.
    for name, color, x, z, rx, rz, height in [
        ("crest", "737580", -8, -12, 42, 33, 80),
        ("spur", "60636e", 30, 7, 25, 26, 46),
        ("scree", "8a867e", -21, 25, 27, 19, 25),
    ]:
        profile = []
        for k in range(7):
            angle = (k + rng.uniform(-.18, .18))*tau/7
            length = rng.uniform(.82, 1.1)
            profile.append((length*cos(angle), length*sin(angle)))
        rings = []
        for f, scale in [(0, .91), (.34, 1), (.89, .67)]:
            rings.append([(x+rx*(scale*a-.23*f), -7+f*height*(1-.18*a+.11*b),
                           z+rz*(scale*b+.16*f)) for a, b in profile])
        yield loft(name, color, rings, (x-rx*.43, height-5, z+rz*.3))


def fir(rng):
    # A bent spine and ragged tiers with longer windward gaps and trailing tips.
    axis = lambda h: .00046*h*h
    trunk = [[(axis(h)+r*cos(i*tau/6), h, r*sin(i*tau/6)) for i in range(6)]
             for h, r in [(-9, 14), (30, 9), (93, 6), (153, 3)]]
    yield loft("bark", "674938", trunk, (axis(185), 185, 0))
    for layer, (base, radius, color) in enumerate([
        (51, 49, "254640"), (85, 43, "2b564a"), (117, 35, "376957"),
        (146, 28, "48795f"), (172, 20, "58876a")
    ]):
        hem, shoulder = [], []
        for i in range(12):
            angle = (i + layer*.76 + rng.uniform(-.10, .10))*tau/12
            dx, dz = cos(angle), sin(angle)
            length = radius*rng.uniform(.84, 1.09)
            r = length*(.65 if i % 2 else 1)
            y = base + rng.randint(-5, 5) - (0 if i % 2 else 13)
            hem.append((axis(base)+dx*r+radius*.09, y, dz*r))
            shoulder.append((axis(base+19)+dx*length*.51, base+19+dx*4, dz*length*.51))
        top = base+52
        yield loft(f"boughs_{layer+1}", color, [hem, shoulder], (axis(top), top, 0))


def build(parts):
    obj = ["# Eldoria Forge clockwise front faces", "s off"]
    commands, offset = [], 1
    for name, color, vertices, faces in parts:
        obj.append(f"o {name}")
        obj.extend(f"v {x} {y} {z}" for x, y, z in vertices)
        obj.extend(f"f {a+offset} {b+offset} {c+offset}" for a, b, c in faces)
        offset += len(vertices)
        # Tints on broad facets, without depending on the importer's face IDs.
        def tint(label, gain, low=None, high=None):
            query = {"type": "all"}
            if low is not None:
                if not any(all(all(lo <= v <= hi for lo, v, hi in
                                   zip(low, vertices[index], high)) for index in face)
                           for face in faces):
                    return
                query = {"type": "bounds", "min": low, "max": high}
            key = name+"_"+label
            commands.extend([dict(type="select_geometry", mesh=name, element="face",
                                  query=query, save_as=key),
                             dict(type="recolor", selection=key,
                                  color=[round(c*gain/255, 6) for c in bytes.fromhex(color)])])
        left, right = min(v[0] for v in vertices), max(v[0] for v in vertices)
        mid = (left+right)//2
        top = min(vertices[i][1] for f in faces if len(vertices)-1 in f for i in f)
        tint("base", 1)
        tint("shade", .79, [mid, -512, -512], [512]*3)
        tint("sun", 1.13, [-512]*3, [mid-1, 512, 512])
        tint("crest", 1.23, [-512, top, -512], [512]*3)
    return "\n".join(obj)+"\n", commands


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path, help="New directory to create")
    parser.add_argument("--seed", type=int, default=89)
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=False)
    for shape in (outcrop, fir):
        name = shape.__name__
        obj, commands = build(shape(random.Random(args.seed)))
        recipe = dict(format="eldoria.forge", version=1, commands=commands,
                      target=dict(type="import_model", file=name+".obj"))
        (args.output/(name+".obj")).write_text(obj, encoding="ascii")
        (args.output/(name+".forge.json")).write_text(json.dumps(recipe, indent=2)+"\n")
        (args.output/(name+".paint.json")).write_text(json.dumps(commands, indent=2)+"\n")


if __name__ == "__main__":
    main()
