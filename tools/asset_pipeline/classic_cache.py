"""Static classic cache packaging and readback through the native bridge."""

from collections import Counter, defaultdict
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


def prepare_model_texture(source, destination, threshold):
    with Image.open(source) as image:
        size = image.size
        if image.format != "PNG" or size not in ((64, 64), (128, 128)):
            raise ValueError(f"Model texture {source.name} needs a square 64 or 128 pixel PNG")
        with image.convert("RGBA") as rgba:
            raw = rgba.tobytes()
        pixels = list(zip(raw[0::4], raw[1::4], raw[2::4], raw[3::4]))
    partial = sum(0 < alpha < 255 for _, _, _, alpha in pixels)
    if partial and threshold is None:
        raise ValueError(f"Texture {source.name} has {partial} partial-alpha pixels. Declare a cutout threshold or bake alpha.")

    cutoff = 1 if threshold is None else threshold
    opaque = {pixel[:3] for pixel in pixels if pixel[3] >= cutoff}
    expected = [(*pixel[:3], 255) if pixel[3] >= cutoff else (0, 0, 0, 0) for pixel in pixels]
    hidden = sum(alpha == 0 and (red or green or blue) != 0 for red, green, blue, alpha in pixels)
    prepared = source
    if partial or hidden:
        # Model materials publish transparent black. Record the hidden RGB
        # normalization and any explicitly approved cutout before compilation.
        with Image.new("RGBA", size) as cutout:
            cutout.putdata(expected)
            cutout.save(destination)
        prepared = destination
    metadata = {"size": size, "palette_colors": len(opaque),
                "transparent_pixels": sum(pixel[3] == 0 for pixel in expected),
                "partial_alpha_pixels_changed": partial,
                "transparent_rgb_pixels_cleared": hidden}
    return prepared, metadata, b"".join(map(bytes, expected))


def prepare_model_textures(inputs, threshold, scratch):
    return {name: prepare_model_texture(source, scratch / f"cutout-{ordinal}.png", threshold)
            for ordinal, (name, source) in enumerate(sorted(inputs.items()))}


def install_textures(bridge, staged, prepared):
    textures, images = {}, {}
    for name, (png, metadata, expected) in prepared.items():
        texture_id = int(invoke(bridge, "texture-create", staged, png))
        textures[name] = {"id": texture_id, **metadata}
        images[name] = expected
    return textures, images


def plan_textures(bridge, baseline, prepared, scratch):
    if not prepared:
        return {}, {}
    staging = scratch / "planned-textures-cache"
    copy_cache(baseline, staging)
    return install_textures(bridge, staging, prepared)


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


def copy_cache(source, destination):
    destination.mkdir()
    for name in CACHE_FILES:
        shutil.copyfile(source / name, destination / name)
    (destination / ".asset-pipeline-copy").touch()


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
