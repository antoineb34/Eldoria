"""Plan or stage a single author-supplied static prop in an isolated cache."""

import argparse
from contextlib import contextmanager
import json
import os
from pathlib import Path
import shutil
import struct
import sys
import tempfile

import classic_cache as cache
from mesh import finite, indexed, native_mesh, wavefront


def write_json(path, value):
    path.write_text(json.dumps(value, indent=2) + "\n")


def integer(value, low, high):
    return type(value) is int and low <= value <= high


def relative(root, name):
    path = Path(name)
    actual = (root / path).resolve()
    if path.is_absolute() or not actual.is_relative_to(root) or not actual.is_file():
        raise ValueError(f"Input must be a file inside the asset package: {name}")
    return actual


def validate(manifest, registration=False):
    target = manifest["target"]
    if manifest.get("schema") != 1 or target["format"] != "classic-cache-static-v1":
        raise ValueError("Expected schema 1 and the classic-cache-static-v1 target")
    asset = manifest["asset"]
    label = asset["label"]
    if not isinstance(label, str) or not label or len(label) > 80 or any(not 32 <= ord(c) <= 126 for c in label):
        raise ValueError("Native location label must contain 1–80 printable ASCII characters")
    if any(not asset.get(key) for key in ("id", "revision", "author", "provenance", "rights", "editable_sources", "style_brief")):
        raise ValueError("Provide asset identity, author, provenance, rights, editable source and style brief")
    coordinates = manifest["coordinates"]
    if coordinates["basis"] == "east-north-up":
        fronts = ("+x", "-x", "+y", "-y")
    else:
        fronts = ("+x", "-x", "+z", "-z")
    if coordinates["front"] not in fronts:
        raise ValueError("Declare the horizontal front axis in source coordinates")
    placement = (manifest.get("scenery") if registration else None) or manifest["placement"]
    width, length = placement["footprint"]
    if not all(integer(value, 1, 64) for value in (width, length)) or type(placement["solid"]) is not bool:
        raise ValueError("Invalid static scenery footprint or collision flag")
    if not registration:
        if (not integer(placement["region"], 0, 65535) or placement["plane"] != 0 or
                not integer(placement["turn"], 0, 3)):
            raise ValueError("This target stages a plane-zero static location with a classic quarter turn")
        x, y = placement["tile"]
        if not all(integer(value, 0, 63) for value in (x, y)):
            raise ValueError("Invalid region-local tile")
        w, n = (length, width) if placement["turn"] % 2 else (width, length)
        if x + w > 64 or y + n > 64:
            raise ValueError("Rotated placement footprint spans a region boundary")
    offset = placement["offset_tiles"]
    if len(offset) != 3 or not finite(offset) or any(not -32767 <= round(128 * value) <= 32767 for value in offset):
        raise ValueError("Invalid placement offset in east, north, up tile units")
    losses = target["allowed_losses"]
    if (not integer(losses["grid_faces"], 0, 65535) or not finite([losses["uv_texels"]]) or
            losses["uv_texels"] < 0):
        raise ValueError("Invalid conversion tolerances")
    if type(losses.get("accept_mesh_notices", False)) is not bool:
        raise ValueError("accept_mesh_notices must be a boolean")
    threshold = losses.get("cutout_threshold")
    if threshold is not None and not integer(threshold, 1, 255):
        raise ValueError("Alpha threshold must be between 1 and 255")
    return asset, target, placement


def read_input(path, registration=False):
    manifest = json.loads(path.read_text())
    asset, target, placement = validate(manifest, registration)
    root = path.parent
    geometry = manifest["geometry"]
    aliases = {alias: relative(root, name) for alias, name in geometry.get("materials", {}).items()}
    textures = {name: relative(root, file) for name, file in geometry["textures"].items()}
    exported = relative(root, geometry["file"])
    if geometry["format"] == "indexed-mesh-v1":
        mesh = indexed(exported)
    elif geometry["format"] == "wavefront-triangles":
        mesh = wavefront(exported, aliases)
    else:
        raise ValueError("Unknown mesh input format")
    used = {face.texture for face in mesh.faces if face.texture is not None}
    if used != textures.keys():
        raise ValueError(f"Texture declarations disagree with face materials: {sorted(used ^ textures.keys())}")
    files = {exported, *aliases.values(), *textures.values(), path}
    files.update(relative(root, name) for name in asset["editable_sources"])
    files.add(relative(root, asset["style_brief"]))
    return manifest, asset, target, placement, mesh, textures, files


def prepare(path, bridge, baseline, work):
    manifest, asset, target, placement, mesh, texture_inputs, files = read_input(path)
    hashes = cache.fingerprints(baseline)
    if cache.fingerprint(hashes) != target["cache_fingerprint"]:
        raise ValueError("Baseline cache fingerprint differs from the declared target")
    map_id, spawns = cache.read_region(bridge, baseline, placement["region"])
    index_size = (baseline / cache.CACHE_FILES[2]).stat().st_size
    if index_size % 6 or index_size // 6 >= 65536:
        raise ValueError("Model index cannot append another ID")
    model_id = index_size // 6
    config_dir = work / "config"
    config_dir.mkdir()
    cache.invoke(bridge, "extract", baseline, 2, config_dir)
    configs = cache.archive(config_dir)
    losses = target["allowed_losses"]
    if mesh.notices and not losses.get("accept_mesh_notices", False):
        raise ValueError("Acknowledge representation notices in the manifest: " + "; ".join(mesh.notices))
    prepared = cache.prepare_model_textures(texture_inputs, losses.get("cutout_threshold"), work)
    texture_ids, expected_images = cache.plan_textures(bridge, baseline, prepared, work)
    payloads = {}
    model_records, statistics, expected_mesh = native_mesh(
        mesh, manifest["coordinates"], texture_ids, losses["grid_faces"], losses["uv_texels"])
    model_input = work / "model.csv"
    model_input.write_bytes(model_records)
    cache.invoke(bridge, "encode-model", baseline, model_input, work / "validated-model.bin")
    location_id = len(cache.location_records(configs))
    location = cache.location_fields(asset["label"], model_id, placement)
    native_offset = [location[key] for key in ("offsetX", "offsetY", "offsetZ")]
    added = (location_id, placement["plane"], *placement["tile"], 10, placement["turn"])
    source_checksums = {str(p.relative_to(path.parent)): cache.digest(p) for p in sorted(files)}
    plan = {"asset": asset, "target": target, "source_sha256": source_checksums,
            "baseline_cache_sha256": hashes, "coordinates": manifest["coordinates"],
            "model_id": model_id, "location_id": location_id, "map_id": map_id,
            "placement": placement, "offset_native_xyz": native_offset, "textures": texture_ids,
            "geometry": statistics, "source_spawn_count": len(spawns), "all_spawns": [*spawns, added]}
    payloads.update({"model.bin": (work / "validated-model.bin").read_bytes(), "model.csv": model_records})
    return plan, payloads, expected_mesh, expected_images, prepared


@contextmanager
def new_output(output):
    output.parent.mkdir(parents=True, exist_ok=True)
    lock = output.parent / f".{output.name}.lock"
    descriptor = os.open(lock, os.O_CREAT | os.O_EXCL | os.O_WRONLY, 0o600)
    os.close(descriptor)
    try:
        if output.exists() or output.is_symlink():
            raise ValueError(f"Output already exists: {output}")
        with tempfile.TemporaryDirectory(prefix=f".{output.name}-", dir=output.parent) as scratch:
            result = Path(scratch) / "result"
            result.mkdir()
            yield result
            result.rename(output)
    finally:
        lock.unlink()


def stage(args):
    output = args.output.absolute()
    source = args.manifest.resolve()
    baseline = args.cache.resolve()
    if output.resolve().is_relative_to(source.parent) or output.resolve().is_relative_to(baseline):
        raise ValueError("Keep staged output outside the editable package and baseline cache")
    with new_output(output) as result, tempfile.TemporaryDirectory(prefix="eldoria-stage-") as temp:
        scratch = Path(temp)
        staged = result / "cache"
        plan, payloads, meshes, images, prepared = prepare(source, args.bridge, baseline, scratch)
        cache.copy_cache(baseline, staged)
        payload_dir = result / "native"
        payload_dir.mkdir()
        for name, payload in payloads.items():
            (payload_dir / name).write_bytes(payload)
        model_index = staged / cache.CACHE_FILES[2]
        inputs = {}
        for ordinal, (name, (png, metadata, pixels)) in enumerate(prepared.items()):
            filename = f"texture-{ordinal}.png"
            shutil.copyfile(png, payload_dir / filename)
            inputs[name] = (filename, metadata, pixels)
        recipe = cache.scenery_plan(payload_dir, plan["asset"]["label"], plan["model_id"], plan["location_id"],
                                    plan["placement"], inputs, plan["textures"], plan["placement"])
        cache.invoke(args.bridge, "publish-plan", staged, recipe)
        original_index = (baseline / cache.CACHE_FILES[2]).read_bytes()
        if model_index.read_bytes()[:len(original_index)] != original_index:
            raise ValueError("Original model index entries changed")
        verification = cache.verify(args.bridge, staged, plan, meshes, images, scratch)
        if cache.fingerprints(baseline) != plan["baseline_cache_sha256"]:
            raise ValueError("Baseline cache changed while staging")
        for name, receipt in plan["source_sha256"].items():
            target = result / "source" / name
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(source.parent / name, target)
            if cache.digest(target) != receipt:
                raise ValueError(f"Author source changed while staging: {name}")
        del plan["all_spawns"]
        plan.update({"native_readback": verification, "baseline_model_index_preserved": True,
                     "staged_cache_sha256": cache.fingerprints(staged),
                     "native_payload_sha256": {p.name: cache.digest(p) for p in sorted(payload_dir.iterdir())},
                     "verdict": "native staging passed", "visual_verification": "Run capture.py"})
        write_json(result / "technical-report.json", plan)
        (result / "artistic-review.md").write_text(
            f"# Artistic review · {plan['asset']['label']}\n\n"
            "Verdict pending visual inspection.\n\n"
            "Review the style brief and matched in-game frames at play distance, then check a close view. "
            "Record how the silhouette, material hierarchy and placement read. Cite frame names and "
            "write a specific revision for any missed visual goal.\n")


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    fp = commands.add_parser("fingerprint")
    fp.add_argument("--cache", required=True, type=Path)
    for command in ("plan", "stage"):
        sub = commands.add_parser(command)
        for name in ("manifest", "bridge", "cache"):
            sub.add_argument(f"--{name}", required=True, type=Path)
        if command == "stage":
            sub.add_argument("--output", required=True, type=Path)
    from registration import add_commands
    add_commands(commands)
    args = parser.parse_args(argv)
    try:
        if args.command == "fingerprint":
            print(cache.fingerprint(cache.fingerprints(args.cache)))
        elif args.command == "plan":
            with tempfile.TemporaryDirectory(prefix="eldoria-plan-") as root:
                plan, _, _, _, _ = prepare(args.manifest.resolve(), args.bridge, args.cache, Path(root))
                del plan["all_spawns"]
                print(json.dumps(plan, indent=2))
        elif args.command == "stage":
            stage(args)
        else:
            args.run(args)
    except (OSError, ValueError, KeyError, OverflowError, TypeError, struct.error) as error:
        parser.exit(1, f"Asset pipeline: {error}\n")


if __name__ == "__main__":
    main()
