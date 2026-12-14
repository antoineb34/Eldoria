"""Static classic cache packaging and readback through the native bridge."""

from collections import Counter, defaultdict
from contextlib import contextmanager
import hashlib
import json
from pathlib import Path
import shutil
import struct
import subprocess

from PIL import Image


CACHE_FILES = ("main_file_cache.dat", *(f"main_file_cache.idx{i}" for i in range(5)))


def digest(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def fingerprints(cache):
    return {name: digest(cache / name) for name in CACHE_FILES}


def fingerprint(files):
    return hashlib.sha256(json.dumps(files, sort_keys=True, separators=(",", ":")).encode()).hexdigest()


def invoke(executable, command, cache, *args):
    result = subprocess.run([executable, command, cache, *map(str, args)], check=False,
                            capture_output=True, text=True, timeout=60)
    if result.returncode:
        raise ValueError(f"{command}: {result.stderr.strip() or result.stdout.strip()}")
    return result.stdout.strip()


def u16(value):
    return struct.pack(">H", value)


def u24(value):
    return value.to_bytes(3, "big")


def unsigned_smart(value):
    if not 0 <= value < 32768:
        raise ValueError(f"Map delta {value} exceeds unsigned-smart range")
    return bytes((value,)) if value < 128 else u16(value + 32768)


def name_hash(name):
    result = 0
    for letter in name.upper():
        result = (result * 61 + ord(letter) - 32) & 0xffffffff
    return result


def archive(directory):
    return {int(path.name): path.read_bytes() for path in directory.iterdir()}


def pack_archive(files):
    entries = sorted(files.items())
    headers = b"".join(struct.pack(">I", key) + u24(len(body)) * 2 for key, body in entries)
    body = u16(len(entries)) + headers + b"".join(payload for _, payload in entries)
    return u24(len(body)) * 2 + body


def add_textures(files, inputs, threshold):
    index_key = name_hash("index.dat")
    index = bytearray(files[index_key])
    options = iter(range(65536))
    textures, images = {}, {}
    for name, source in sorted(inputs.items()):
        texture_id = next((value for value in options if name_hash(f"{value}.dat") not in files), None)
        if texture_id is None or len(index) > 65535 or len(files) >= 65535:
            raise ValueError("Indexed texture archive has no addressable capacity")
        with Image.open(source) as image:
            size = image.size
            if image.format != "PNG" or any(dimension not in (64, 128) for dimension in size) or size[0] != size[1]:
                raise ValueError(f"Texture {name} needs a square 64 or 128 pixel PNG")
            rgba = image.convert("RGBA").tobytes()
        values = [tuple(rgba[i:i + 4]) for i in range(0, len(rgba), 4)]
        partial = sum(0 < pixel[3] < 255 for pixel in values)
        if partial and threshold is None:
            raise ValueError(f"Texture {name} has {partial} partial-alpha pixels. Declare a cutout threshold or bake alpha.")
        cutoff = 1 if threshold is None else threshold
        palette = sorted({pixel[:3] for pixel in values if pixel[3] >= cutoff})
        if not palette or len(palette) > 254:
            raise ValueError(f"Texture {name} has {len(palette)} opaque colors (allowed 1–254)")
        colors = {color: i + 1 for i, color in enumerate(palette)}
        encoded = bytes(colors[pixel[:3]] if pixel[3] >= cutoff else 0 for pixel in values)
        images[name] = b"".join(bytes((*palette[index - 1], 255)) if index else b"\0\0\0\0" for index in encoded)
        files[name_hash(f"{texture_id}.dat")] = u16(len(index)) + encoded
        index.extend(struct.pack(">HHB", *size, len(palette) + 1))
        index.extend(bytes(channel for color in palette for channel in color))
        index.extend(struct.pack(">BBHHB", 0, 0, *size, 0))
        textures[name] = {"id": texture_id, "size": size, "palette_colors": len(palette),
                          "transparent_pixels": encoded.count(0), "partial_alpha_pixels_changed": partial}
    files[index_key] = bytes(index)
    return textures, images


def place_record(files, name, model_id, placement):
    data_key, index_key = name_hash("loc.dat"), name_hash("loc.idx")
    data, index = files[data_key], files[index_key]
    count = int.from_bytes(data[:2], "big")
    if (len(index) != 2 + count * 2 or index[:2] != data[:2] or
            sum(size for (size,) in struct.iter_unpack(">H", index[2:])) != len(data) - 2):
        raise ValueError("Native location archive counts disagree")
    if count == 65535:
        raise ValueError("Native location archive has no free definition ID")
    width, depth = placement["footprint"]
    x, north, lift = placement["offset_tiles"]
    native_offset = (round(x * 128), round(-lift * 128), round(north * 128))
    offsets = b"".join(struct.pack(">Bh", opcode, offset) for opcode, offset in zip((70, 71, 72), native_offset))
    flags = b"" if placement["solid"] else b"\x11\x12"
    entry = b"".join((b"\x05\x01", u16(model_id), b"\x02", name.encode("ascii"), b"\n",
                      bytes((14, width, 15, depth, 19, 0)), flags, offsets, b"\x00"))
    files[data_key] = u16(count + 1) + data[2:] + entry
    files[index_key] = u16(count + 1) + index[2:] + u16(len(entry))
    return count, native_offset


def read_region(bridge, source, region_id):
    rows = [line.split(",") for line in invoke(bridge, "region", source, region_id).splitlines()]
    values = tuple(map(int, rows[0][1:]))
    if rows[0][0] != "region" or values[2] != 1:
        raise ValueError("Placement requires an unshared native location file")
    return values[1], [tuple(map(int, row[1:])) for row in rows[1:]]


def pack_spawns(spawns):
    groups = defaultdict(list)
    for location, plane, x, y, shape, turn in spawns:
        groups[location].append(((plane << 12) | (x << 6) | y, (shape << 2) | turn))
    stream = bytearray()
    previous_id = -1
    for location, group in sorted(groups.items()):
        stream.extend(unsigned_smart(location - previous_id))
        previous_id = location
        previous_tile = 0
        for tile, attributes in sorted(group, key=lambda spawn: spawn[0]):
            stream.extend(unsigned_smart(tile - previous_tile + 1))
            previous_tile = tile
            stream.append(attributes)
        stream.append(0)
    stream.append(0)
    return bytes(stream)


@contextmanager
def reserve_model_holes(path):
    """Use Store::create's append path without claiming previously empty IDs."""
    original = path.read_bytes()
    if len(original) % 6 or len(original) // 6 >= 65536:
        raise ValueError("Unsupported model index length")
    empty = bytes(6)
    positions = [offset for offset in range(0, len(original), 6) if original[offset:offset + 6] == empty]
    try:
        with path.open("r+b") as stream:
            for offset in positions:
                stream.seek(offset)
                stream.write(b"\0\0\1\0\0\1")
        yield len(original) // 6
    finally:
        with path.open("r+b") as stream:
            stream.write(original)


def copy_cache(source, destination):
    destination.mkdir()
    for name in CACHE_FILES:
        shutil.copyfile(source / name, destination / name)
    (destination / ".asset-pipeline-copy").touch()
    data = destination / CACHE_FILES[0]
    pad = (-data.stat().st_size) % 520
    with data.open("ab") as stream:
        stream.write(bytes(pad))
    return pad


def verify_model_and_textures(bridge, cache, model_id, textures, meshes, images, scratch):
    records = defaultdict(list)
    for line in invoke(bridge, "model", cache, model_id).splitlines():
        record, *values = line.split(",")
        records[record].append(tuple(map(int, values)))
    if tuple(records[record] for record in ("v", "f", "m")) != meshes:
        raise ValueError("Native vertex, face, or projection readback differs from encoded model")
    for name, expected in images.items():
        meta = textures[name]
        path = scratch / "native-texture.rgba"
        dimensions = invoke(bridge, "texture", cache, meta["id"], path)
        if tuple(map(int, dimensions.split(","))) != meta["size"] or path.read_bytes() != expected:
            raise ValueError(f"Native texture {name} differs from its indexed representation")
def verify(bridge, cache, plan, meshes, images, scratch):
    verify_model_and_textures(bridge, cache, plan["model_id"], plan["textures"], meshes, images, scratch)
    map_id, spawns = read_region(bridge, cache, plan["placement"]["region"])
    if map_id != plan["map_id"] or Counter(spawns) != Counter(plan["all_spawns"]):
        raise ValueError("Native region readback differs from the baseline plus new placement")
    state = invoke(bridge, "placement", cache, plan["placement"]["region"], plan["location_id"]).splitlines()
    location = plan["placement"]
    width, depth = location["footprint"]
    if location["turn"] % 2:
        width, depth = depth, width
    expected = ("location", plan["location_id"], location["plane"], *location["tile"],
                location["turn"], width, depth, int(location["solid"]))
    expected_prefix = ",".join(map(str, expected)) + ","
    if len(state) != 2 or not state[0].startswith(expected_prefix) or state[1] != f"model-id,{plan['model_id']}":
        raise ValueError(f"World placement or assigned model failed native readback: {state}")
    anchor_blocked, blocked_tiles = map(int, state[0].split(",")[-2:])
    if location["solid"] and blocked_tiles != width * depth:
        raise ValueError("Solid asset did not block its full native footprint")
    return {"mesh": True, "textures": list(images), "map": True, "placement": True,
            "native_footprint": [width, depth], "anchor_blocked": bool(anchor_blocked),
            "blocked_tiles_in_world_footprint": blocked_tiles}
