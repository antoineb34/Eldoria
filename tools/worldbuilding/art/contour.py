#!/usr/bin/env python3
"""Fit original paths or polygons to native 317 overlay shapes on a fresh surface.
Offline only. No Forge calls. Coordinates in input paths are relative to area's SW corner.
"""
import argparse
import json
import math
from pathlib import Path

# Counterclockwise overlay boundaries in quarter tiles. Index is the stored shape
# (0..11) in the native 317 profile. See TerrainShape.cpp in the engine.
SW, SE, NE, NW = (0, 0), (4, 0), (4, 4), (0, 4)
S, W, N = (2, 0), (0, 2), (2, 4)
A, B = (1, 2), (2, 3)
POLYS = [
    (SW, SE, NE, NW), (SW, SE, NW), (SW, N, NW), (SE, NE, N),
    (SW, SE, NE, N), (SW, SE, N, NW), (SW, S, N, NW), (SW, S, W),
    (S, SE, NE, NW, W), (SW, A, B, NE, NW), (SW, SE, NE, B, A), (SW, SE, (3, 1), (1, 1)),
]
SAMPLES = 8


def rotated(poly, turns):
    for _ in range(turns):
        poly = [(y, 4-x) for x, y in poly]
    return [(x/4, y/4) for x, y in poly]


def inside(x, y, points):
    result = False
    for (u, v), (a, b) in zip(points, points[1:] + points[:1]):
        if (v > y) != (b > y) and x < (a-u)*(y-v)/(b-v) + u:
            result = not result
    return result


def on_path(x, y, line):
    for (u, v, r), (a, b, s) in zip(line, line[1:]):
        dx, dy = a-u, b-v
        projected = ((x-u)*dx + (y-v)*dy) / (dx*dx + dy*dy)
        p = max(0, min(1, projected))
        if math.hypot(x-u-p*dx, y-v-p*dy) <= r + p*(s-r):
            return True
    return False


def check(spec):
    keys = ("x", "y", "width", "height", "plane")
    rect = spec["area"]
    if set(rect) != set(keys) or any(type(rect[key]) is not int for key in keys):
        raise ValueError("Use integer x, y, width, height and plane in area.")
    x, y, w, h, plane = (rect[key] for key in keys)
    if not (0 <= plane <= 3 and 0 < w <= 128 and 0 < h <= 128 and
            0 <= x <= 16384-w and 0 <= y <= 16384-h):
        raise ValueError("Use a 1..128 by 1..128 area within 0..16383, plane 0..3.")
    if type(spec["overlay"]) is not int or not 0 <= spec["overlay"] < 255:
        raise ValueError("Check zero-based overlay ID.")
    if ("path" in spec) == ("polygon" in spec):
        raise ValueError("Specify one path or one simple polygon.")
    path = "path" in spec
    points = spec["path" if path else "polygon"]
    if not (2 if path else 3) <= len(points) <= 64:
        raise ValueError("Check point count.")
    for point in points:
        if len(point) != (3 if path else 2) or not all(
                type(n) in (int, float) and abs(n) <= 16384 for n in point):
            raise ValueError("Use [east,north,half_width] for paths or [east,north] for polygons.")
        if path and not .25 <= point[2] <= 64:
            raise ValueError("Check half_width (0.25..64 tiles).")
    if any(a[:2] == b[:2] for a, b in zip(points, points[1:])):
        raise ValueError("Adjacent points must differ.")
    return w, h, points, on_path if path else inside


def refine_edges(choices, boundary, shapes):
    # Prefer matching edge coverage between neighbors. Optimize only boundary
    # tiles so the interior and untouched land remain intact. Edge order is W,E,S,N.
    edges = []
    samples = [(i+.5)/SAMPLES for i in range(SAMPLES)]
    edge_points = (lambda f: (.001, f), lambda f: (.999, f),
                   lambda f: (f, .001), lambda f: (f, .999))
    for _, _, poly in shapes:
        edges.append([sum(1 << i for i, f in enumerate(samples) if inside(*point(f), poly))
                      for point in edge_points])
    for sweep in range(6):
        changes = 0
        items = reversed(boundary.items()) if sweep % 2 else boundary.items()
        for (x, y), errors in items:
            adjacent = ((x-1, y), (x+1, y), (x, y-1), (x, y+1))
            neighbors = [(i, edges[choices[pos]][i ^ 1])
                         for i, pos in enumerate(adjacent) if pos in choices]

            def cost(index):
                mismatch = sum((edges[index][i] ^ other).bit_count() for i, other in neighbors)
                return errors[index] + 2*mismatch

            old = choices[x, y]
            new = min(range(len(shapes)), key=cost)
            if cost(new) < cost(old):
                choices[x, y] = new
                changes += 1
        if not changes:
            break


def fit(spec):
    w, h, points, covered = check(spec)
    # Stagger sample offsets away from exact diagonals. Ties prefer simpler boundaries.
    samples = [((i+.53)/SAMPLES, (j+.49)/SAMPLES) for j in range(SAMPLES) for i in range(SAMPLES)]
    shapes = [(-1, 0, [])] + [(s, t, rotated(poly, t)) for s, poly in enumerate(POLYS)
                              for t in range(1 if s == 0 else 4)]
    masks = [sum(1 << i for i, (a, b) in enumerate(samples) if inside(a, b, poly))
             for _, _, poly in shapes]
    choices, boundary, full = {}, {}, []
    for y in range(h):
        for x in range(w):
            if covered(x+.5, y+.5, points):
                full.append((x, y))
            goal = sum(1 << i for i, (a, b) in enumerate(samples) if covered(x+a, y+b, points))
            if goal == 0 or goal == masks[1]:
                choices[x, y] = int(goal != 0)
            else:
                errors = [(goal ^ mask).bit_count() for mask in masks]
                choices[x, y] = errors.index(min(errors))
                boundary[x, y] = errors
    refine_edges(choices, boundary, shapes)
    painted = {pos: shapes[i] for pos, i in choices.items() if i != 0}
    if not painted:
        raise ValueError("No visible tiles. Use area-relative coordinates or a wider path.")
    return painted, full


def commands(spec, painted):
    rect = spec["area"]
    ops = []

    def emit(label, operation, value, tiles):
        if not tiles:
            return
        key = "maplab_" + label
        bits = "".join("1" if (x, y) in tiles else "0"
                       for y in reversed(range(rect["height"])) for x in range(rect["width"]))
        ops.append(dict(type="select_layout_mask", save_as=key, area=rect, bits=bits))
        ops.append(dict(type=operation, selection=key, value=value))

    emit("contour", "paint_overlay", spec["overlay"], painted)
    for k in range(1, 12):
        emit(f"edge_{k}", "set_shape", k, {pos for pos, (s, t, p) in painted.items() if s == k})
    for k in range(1, 4):
        emit(f"turn_{k}", "rotate_surface", k, {pos for pos, (s, t, p) in painted.items() if t == k})
    return ops


def diagram(spec, painted, full):
    w, h, _, _ = check(spec)
    panels = []
    for title, tiles in [("Whole tiles", [(x, y, rotated(POLYS[0], 0)) for x, y in full]),
                         ("Fitted edges", [(x, y, p) for (x, y), (s, t, p) in painted.items()])]:
        faces = []
        for x, y, poly in tiles:
            coords = " ".join(f"{x+a},{h-y-b}" for a, b in poly)
            faces.append(f'<polygon points="{coords}"/>')
        panels.append(f'<section><h2>{title}</h2><svg viewBox="0 0 {w} {h}"><g>{"".join(faces)}</g></svg></section>')
    atlas = []
    for shape, poly in enumerate(POLYS):
        row = []
        for turn in range(4):
            points = " ".join(f"{x},{1-y}" for x, y in rotated(poly, turn))
            row.append(f'<svg viewBox="0 0 1 1"><polygon points="{points}"/></svg>')
        atlas.append(f'<div class="swatch"><b>{shape}</b>{"".join(row)}</div>')
    return """<!doctype html><html lang="en"><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Worldbuilding · Native edge study</title><style>
body{background:#142426;color:#f4ebd9;font:16px/1.5 system-ui;margin:4vw auto;width:min(1180px,92vw)}
h1{font:500 clamp(32px,5vw,56px)/1.1 Georgia;margin:0}h2{font-weight:500;margin:16px 0 10px}
p{color:#c1cfca}main{display:grid;grid-template-columns:1fr 1fr;gap:20px}svg{background:#617b54;width:100%;border-radius:6px;display:block}
polygon{fill:#ebc288;stroke:#ebc288;stroke-width:.007}aside{display:grid;gap:10px;grid-template-columns:repeat(auto-fit,minmax(220px,1fr))}
.swatch{display:grid;grid-template-columns:26px repeat(4,1fr);gap:6px;align-items:center;background:#203739;padding:10px;border-radius:8px}
@media(max-width:720px){main{display:block}}</style><h1>Where the path bends</h1>
<p>Both coverage diagrams use the same footprint. North is up and sand represents the overlay. Check the actual materials in Forge.</p>
<main>""" + "".join(panels) + """</main><h2>Native shapes</h2>
<p>Each row shows a stored shape ID with clockwise turns 0, 1, 2 and 3 from left to right. Forge adds rotation to the current turn.</p>
<aside>""" + "".join(atlas) + "</aside></html>"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("spec", type=Path, help="Area-relative path or polygon JSON")
    parser.add_argument("output", type=Path, help="New directory for the preview and Forge batch")
    args = parser.parse_args()
    spec = json.loads(args.spec.read_text())
    painted, full = fit(spec)
    ops = commands(spec, painted)
    regions = sorted({((x+spec["area"]["x"])//64)*256+(y+spec["area"]["y"])//64 for x, y in painted})
    args.output.mkdir(parents=True, exist_ok=False)
    (args.output / "batch.json").write_text(json.dumps(ops, indent=2) + "\n")
    (args.output / "preview.html").write_text(diagram(spec, painted, full), encoding="utf-8")
    summary = dict(regions=regions, tiles=len(painted), partial_tiles=sum(s != 0 for s, t, p in painted.values()),
                   commands=len(ops), precondition="Blank overlay with zero shape and rotation, existing underlay. "
                   "Paint once. No collision edits.")
    (args.output / "summary.json").write_text(json.dumps(summary, indent=2) + "\n")
    print(json.dumps(summary))


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, TypeError, KeyError, IndexError, ZeroDivisionError) as exc:
        parser_error = f"Contour: {exc}"
        raise SystemExit(parser_error) from None
