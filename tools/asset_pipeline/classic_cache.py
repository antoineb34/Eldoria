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


def recipe(target, commands=()):
    return {"format": "eldoria.forge", "version": 1, "target": target, "commands": list(commands)}


def write_plan(path, steps):
    path.write_text(json.dumps({"format": "eldoria.forge.publication", "version": 1, "steps": steps}, indent=2) + "\n")


def texture_steps(prepared, expected=None):
    steps = []
    for ordinal, (name, (png, _, _)) in enumerate(prepared.items()):
        entry = {"name": f"texture-{ordinal}", "recipe": recipe(
            {"type": "import", "file": str(png), "destination": {"type": "texture"}})}
        if expected is not None:
            entry["expect_id"] = expected[name]["id"]
        steps.append(entry)
    return steps


def plan_textures(bridge, baseline, prepared, scratch):
    if not prepared:
        return {}, {}
    staging = scratch / "planned-textures-cache"
    copy_cache(baseline, staging)
    plan = scratch / "planned-textures.json"
    write_plan(plan, texture_steps(prepared))
    result = json.loads(invoke(bridge, "publish-plan", staging, plan))
    textures, images = {}, {}
    for (name, (_, metadata, expected)), item in zip(prepared.items(), result["assets"], strict=True):
        textures[name] = {"id": item["ids"][0], **metadata}
        images[name] = expected
    return textures, images


def location_records(config):
    data = config[name_hash("loc.dat")]
    index = config[name_hash("loc.idx")]
    sizes = [size for (size,) in struct.iter_unpack(">H", index[2:])]
    if len(sizes) != int.from_bytes(index[:2], "big") or index[:2] != data[:2] or sum(sizes) != len(data) - 2:
        raise ValueError("Native location archive has inconsistent counts")
    cursor = 2
    result = []
    for size in sizes:
        result.append(data[cursor:cursor + size])
        cursor += size
    return result


def location_fields(name, model, placement):
    width, depth = placement["footprint"]
    x, north, lift = placement["offset_tiles"]
    return {
        "models": [{"id": model, "type": None}], "name": name, "width": width, "length": depth,
        "interactionType": 0, "solid": placement["solid"], "impenetrable": placement["solid"],
        "offsetX": round(x * 128), "offsetY": round(-lift * 128), "offsetZ": round(north * 128),
    }


def scenery_plan(directory, label, model_id, location_id, definition, prepared, textures, placement=None):
    steps = [
        {"name": "model", "native_model": {"file": "model.bin"}, "expect_id": model_id},
        {"name": "scenery", "expect_id": location_id,
         "recipe": recipe({"type": "new_definition", "family": "location"}, [
             {"type": "definition.set", "fields": location_fields(
                 label, {"ref": "model", "kind": "model"}, definition)}
         ])},
    ]
    if placement is not None:
        region = placement["region"]
        x, y = placement["tile"]
        anchor = [(region >> 8) * 64 + x, (region & 255) * 64 + y, placement["plane"]]
        steps.append({"name": "placement", "recipe": recipe({"type": "world", "regions": [region]}, [
            {"type": "place", "definition": {"ref": "scenery", "kind": "location"},
             "anchor": anchor, "shape": 10, "rotation": placement["turn"]}
        ])})
    steps.extend(texture_steps(prepared, textures))
    path = directory / "publication.json"
    write_plan(path, steps)
    return path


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
