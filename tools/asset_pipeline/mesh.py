"""Read author-independent triangle exports and encode classic static models."""

from collections import Counter
import colorsys
from dataclasses import dataclass
import json
import math
from pathlib import Path
import struct


@dataclass(frozen=True)
class Face:
    corners: tuple[int, int, int]
    color: int
    flat: int
    texture: str | None
    basis: int


@dataclass
class Mesh:
    points: list
    faces: list[Face]
    bases: list
    notices: list[str]


def finite(values):
    return all(type(value) in (int, float) and math.isfinite(value) for value in values)


def indexed(path):
    data = json.loads(path.read_text())
    optional = {"face_groups"}
    if set(data) - {"vertices", "triangles", "mappings"} - optional:
        raise ValueError("Unsupported indexed-mesh fields")
    faces = [Face(tuple(face[:3]), *face[3:]) for face in data["triangles"]]
    notices = ["Source face-group labels are retained in the export only"] if "face_groups" in data else []
    return Mesh(data["vertices"], faces, data["mappings"], notices)


def obj_index(value, size):
    number = int(value)
    index = number - 1 if number > 0 else size + number
    if number == 0 or not 0 <= index < size:
        raise ValueError("OBJ index is out of bounds")
    return index


def projection(points, uv):
    """Solve the affine plane at UV (0,0), (1,0), (0,1)."""
    u0, v0 = uv[0]
    du, dv = uv[1][0] - u0, uv[1][1] - v0
    eu, ev = uv[2][0] - u0, uv[2][1] - v0
    determinant = du * ev - dv * eu
    if abs(determinant) < 1e-9:
        raise ValueError("A textured OBJ face has singular UVs")
    results = []
    for u, v in ((0, 0), (1, 0), (0, 1)):
        first = ((u - u0) * ev - (v - v0) * eu) / determinant
        second = (du * (v - v0) - dv * (u - u0)) / determinant
        results.append(tuple(a + first * (b - a) + second * (c - a) for a, b, c in zip(*points)))
    return tuple(results)


def load_mtl(path, notices):
    materials = {}
    material = None
    for line in path.read_text().splitlines():
        fields = line.partition("#")[0].split(maxsplit=1)
        if not fields:
            continue
        keyword, value = fields
        if keyword == "newmtl":
            if value in materials:
                raise ValueError(f"Duplicate MTL material {value}")
            material = {"rgb": (1., 1., 1.), "texture": None}
            materials[value] = material
        elif material is None:
            raise ValueError("MTL property precedes its material")
        elif keyword == "Kd":
            rgb = tuple(map(float, value.split()))
            if len(rgb) != 3 or not finite(rgb) or any(not 0 <= part <= 1 for part in rgb):
                raise ValueError(f"Invalid diffuse RGB in {path}")
            material["rgb"] = rgb
        elif keyword == "map_Kd":
            if value.startswith("-"):
                raise ValueError("Bake diffuse map options before exporting OBJ")
            material["texture"] = value
        elif keyword in ("d", "Tr"):
            if float(value) != (1 if keyword == "d" else 0):
                raise ValueError("Static OBJ faces require opaque materials or cutout textures")
        else:
            notices.add(f"MTL property {keyword} has no representation in the static native model")
    return materials


def pack_rgb(rgb):
    hue, light, saturation = colorsys.rgb_to_hls(*rgb)
    return min(63, int(hue * 64)) << 10 | min(7, int(saturation * 8)) << 7 | min(127, int(light * 128))


def wavefront(path, material_inputs):
    points, uv, faces, bases = [], [], [], []
    basis_indices = {}
    notices = set()
    materials = {}
    material = {"rgb": (1., 1., 1.), "texture": None}
    flat = 1
    for number, line in enumerate(path.read_text().splitlines(), 1):
        fields = line.partition("#")[0].split(maxsplit=1)
        if not fields:
            continue
        keyword = fields[0]
        value = fields[1] if len(fields) == 2 else ""
        try:
            if keyword == "v":
                point = tuple(map(float, value.split()))
                if len(point) != 3 or not finite(point):
                    raise ValueError("Expected finite XYZ")
                points.append(point)
            elif keyword == "vt":
                coord = tuple(map(float, value.split()))
                if len(coord) != 2 or not finite(coord):
                    raise ValueError("Expected finite two-dimensional UV")
                uv.append((coord[0], 1 - coord[1]))
            elif keyword == "mtllib":
                if value not in material_inputs:
                    raise ValueError("MTL file must be declared in the input manifest")
                new = load_mtl(material_inputs[value], notices)
                if materials.keys() & new.keys():
                    raise ValueError("Duplicate material across libraries")
                materials.update(new)
            elif keyword == "usemtl":
                material = materials[value]
            elif keyword == "s":
                flat = int(value in ("off", "0"))
            elif keyword == "f":
                corners = [part.split("/") for part in value.split()]
                if len(corners) != 3:
                    raise ValueError("Triangulate the OBJ before export")
                for corner in corners:
                    if len(corner) > 3:
                        raise ValueError("Invalid OBJ face corner")
                indices = tuple(obj_index(corner[0], len(points)) for corner in corners)
                texture = material["texture"]
                base = -1
                if texture:
                    coords = [uv[obj_index(corner[1], len(uv))] for corner in corners]
                    mapping = projection([points[i] for i in indices], coords)
                    # A key only de-duplicates equivalent affine bases. The
                    # unrounded mapping is retained for the quantization report.
                    key = tuple(tuple(round(value, 8) for value in p) for p in mapping)
                    if key not in basis_indices:
                        basis_indices[key] = len(bases)
                        bases.append(mapping)
                    base = basis_indices[key]
                    if material["rgb"] != (1., 1., 1.):
                        notices.add("Textured MTL diffuse tints were omitted")
                faces.append(Face(indices, pack_rgb(material["rgb"]), flat, texture, base))
            elif keyword == "vn":
                notices.add("OBJ custom normals reduce to the face smoothing flag")
            elif keyword not in ("o", "g"):
                raise ValueError(f"Unsupported OBJ directive {keyword}")
        except (ValueError, KeyError, IndexError) as error:
            raise ValueError(f"{path.name}:{number}: {error}") from error
    # OBJ negative indices must resolve before adding texture helper vertices.
    texture_points = {point: index for index, point in enumerate(points)}
    mappings = []
    for basis in bases:
        indices = []
        for point in basis:
            if point not in texture_points:
                texture_points[point] = len(points)
                points.append(point)
            indices.append(texture_points[point])
        mappings.append(indices)
    return Mesh(points, faces, mappings, sorted(notices))


def signed_smart(number):
    if -64 <= number < 64:
        return bytes((number + 64,))
    if -16384 <= number < 16384:
        return struct.pack(">H", number + 49152)
    raise ValueError(f"Native vertex or face delta exceeds signed-smart range: {number}")


def nonzero(points, a, b, c):
    u = [points[b][axis] - points[a][axis] for axis in range(3)]
    v = [points[c][axis] - points[a][axis] for axis in range(3)]
    return any(u[i - 2] * v[i - 1] != u[i - 1] * v[i - 2] for i in range(3))


def reported_bounds(points, indices):
    return [(min(points[i][axis] for i in indices), max(points[i][axis] for i in indices)) for axis in range(3)]


def uv_for(points, origin, u_end, v_end, index):
    base = points[origin]
    u = tuple(a - b for a, b in zip(points[u_end], base))
    v = tuple(a - b for a, b in zip(points[v_end], base))
    p = tuple(a - b for a, b in zip(points[index], base))
    def dot(a, b):
        return sum(x * y for x, y in zip(a, b))
    uu, uv, vv = dot(u, u), dot(u, v), dot(v, v)
    pu, pv = dot(p, u), dot(p, v)
    divisor = uu * vv - uv * uv
    return (vv * pu - uv * pv) / divisor, (uu * pv - uv * pu) / divisor


def native_mesh(mesh, coordinates, textures, max_dropped, max_error_texels):
    if not mesh.faces or len(mesh.points) > 65535 or len(mesh.faces) > 65535 or len(mesh.bases) > 64:
        raise ValueError("Native model requires 1–65535 faces, at most 65535 vertices and at most 64 texture bases")
    if any(len(p) != 3 or not finite(p) for p in mesh.points):
        raise ValueError("Every source vertex must be a finite XYZ triple")
    if any(len(point) != 3 for point in mesh.bases):
        raise ValueError("A texture basis must name exactly three vertices")
    def point_index(index):
        return type(index) is int and 0 <= index < len(mesh.points)
    if any(not point_index(i) for basis in mesh.bases for i in basis):
        raise ValueError("A texture basis has invalid vertex indices")
    basis = coordinates["basis"]
    units = coordinates["tiles_per_unit"]
    pivot = coordinates["pivot"]
    if basis not in ("east-north-up", "east-up-south") or not finite([units, *pivot]) or units <= 0 or len(pivot) != 3:
        raise ValueError("Invalid coordinate basis, units or origin")
    continuous = []
    for point in mesh.points:
        x, y, z = [(component - offset) * 128 * units for component, offset in zip(point, pivot)]
        continuous.append((x, -z, y) if basis == "east-north-up" else (x, -y, -z))
    points = [tuple(round(value) for value in p) for p in continuous]
    if any(not nonzero(points, *projection) or not nonzero(continuous, *projection) for projection in mesh.bases):
        raise ValueError("A texture projection is singular at source or native precision")
    dropped, kept = [], []
    edges = Counter()
    worst_error = 0.
    worst_sample = None
    source_used = set()
    for number, face in enumerate(mesh.faces):
        if len(face.corners) != 3 or not all(point_index(i) for i in face.corners):
            raise ValueError(f"Face {number} uses invalid vertex indices")
        if type(face.color) is not int or not 0 <= face.color <= 65535 or face.flat not in (0, 1):
            raise ValueError(f"Face {number} has invalid packed HSL or flat shading flag")
        if face.texture is not None:
            if face.texture not in textures or type(face.basis) is not int or not 0 <= face.basis < len(mesh.bases):
                raise ValueError(f"Face {number} has an undeclared texture or invalid texture basis")
        elif face.basis != -1:
            raise ValueError(f"Untextured face {number} must use basis -1")
        source_used.update(face.corners)
        if not nonzero(continuous, *face.corners):
            raise ValueError(f"Face {number} is degenerate in source geometry")
        if not nonzero(points, *face.corners):
            dropped.append(number)
            continue
        a, b, c = face.corners
        edges.update(tuple(sorted(edge)) for edge in ((a, b), (b, c), (c, a)))
        if face.texture is not None:
            indices = mesh.bases[face.basis]
            size = textures[face.texture]["size"]
            for corner in face.corners:
                before = uv_for(continuous, *indices, corner)
                after = uv_for(points, *indices, corner)
                error = max(abs(a - b) * dim for a, b, dim in zip(before, after, size))
                if error > worst_error:
                    worst_error = error
                    worst_sample = {"face": number, "vertex": corner, "texture": face.texture,
                                    "source_uv": before, "native_uv": after}
        kept.append(face)
    if len(dropped) > max_dropped or not kept:
        raise ValueError(f"Grid removed {len(dropped)} faces (allowed {max_dropped}), indices: {dropped}")
    if worst_error > max_error_texels:
        raise ValueError(f"UV drift of {worst_error:.3f} texels exceeds {max_error_texels}")
    flags, streams, previous = bytearray(), [bytearray() for _ in range(3)], (0, 0, 0)
    for point in points:
        changes = [value - old for value, old in zip(point, previous)]
        flags.append(sum(1 << axis for axis, delta in enumerate(changes) if delta))
        for stream, delta in zip(streams, changes):
            if delta:
                stream.extend(signed_smart(delta))
        previous = point

    shading, face_indices, colors = bytearray(), bytearray(), bytearray()
    previous_index = 0
    verification = []
    for face in kept:
        a, b, c = face.corners
        for index in (a, b, c):
            face_indices.extend(signed_smart(index - previous_index))
            previous_index = index
        texture = textures[face.texture]["id"] if face.texture is not None else -1
        color = face.color if texture < 0 else texture
        shading.append(face.flat if texture < 0 else face.flat | 2 | (face.basis << 2))
        colors.extend(struct.pack(">H", color))
        verification.append((a, b, c, color, face.flat, texture, face.basis))
    vertex_stream_lengths = [len(axis) for axis in streams]
    if max(*vertex_stream_lengths, len(face_indices)) > 65535:
        raise ValueError("Native delta stream exceeds the 16-bit footer limit")
    footer = struct.pack(">HH6B4H", len(points), len(kept), len(mesh.bases), 1, 0, 0, 0, 0,
                         *vertex_stream_lengths, len(face_indices))
    maps = b"".join(struct.pack(">3H", *basis) for basis in mesh.bases)
    payload = b"".join((flags, bytes([1]) * len(kept), shading, face_indices, colors, maps, *streams, footer))
    stats = {
        "vertices": len(points), "source_faces": len(mesh.faces), "native_faces": len(kept),
        "texture_bases": len(mesh.bases), "quantized_face_indices_dropped": dropped,
        "source_native_unit_bounds": reported_bounds(continuous, source_used),
        "native_bounds": reported_bounds(points, {i for f in kept for i in f.corners}),
        "max_vertex_shift_native_units": round(max(math.dist(a, b) for a, b in zip(points, continuous)), 5),
        "max_uv_error_texels": round(worst_error, 5), "worst_uv_sample": worst_sample, "index_boundary_edges": sum(n == 1 for n in edges.values()),
        "index_nonmanifold_edges": sum(n > 2 for n in edges.values()), "material_and_mesh_notices": mesh.notices,
    }
    return payload, stats, (points, verification, [tuple(mapping) for mapping in mesh.bases])
