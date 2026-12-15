"""Resolve approved static asset revisions and publish through the offline editor."""

import hashlib
import json
from pathlib import Path
import re
import struct
import subprocess
import tempfile

import classic_cache as cache
from mesh import native_mesh

HEAD = re.compile(r"revision-[0-9]{6}")
KEY = re.compile(r"[a-z][a-z0-9-]*(\.[a-z][a-z0-9-]*)+")
REVISION = re.compile(r"[a-zA-Z0-9][a-zA-Z0-9._-]{0,79}")
DIGEST = re.compile(r"[0-9a-f]{64}")


def unique_members(pairs):
    result = {}
    for key, value in pairs:
        if key in result:
            raise ValueError(f"Duplicate JSON member: {key}")
        result[key] = value
    return result


def read_json(path):
    return json.loads(path.read_bytes(), object_pairs_hook=unique_members)


def digest_json(value):
    return hashlib.sha256(json.dumps(value, sort_keys=True, separators=(",", ":")).encode()).hexdigest()


def editor_fingerprint(path):
    """Follow PlacementRevisions' ordered, length-delimited file fingerprint."""
    digest = hashlib.sha256()
    for filename in cache.CACHE_FILES:
        file = path / filename
        digest.update(f"{filename}:{file.stat().st_size}\n".encode())
        with file.open("rb") as stream:
            while block := stream.read(65536):
                digest.update(block)
    return digest.hexdigest()


def package(path):
    from pipeline import read_input

    read_json(path)
    manifest, asset, target, placement, mesh, textures, files = read_input(path, registration=True)
    if not KEY.fullmatch(asset["id"]) or not REVISION.fullmatch(asset["revision"]):
        raise ValueError("Use a dotted scenery asset key and a valid revision")
    definition = {name: placement[name] for name in ("footprint", "solid", "offset_tiles")}
    inputs = {str(file.relative_to(path.parent)): cache.digest(file)
              for file in sorted(files) if file != path}
    identity = {
        "asset": asset,
        "coordinates": manifest["coordinates"],
        "geometry": manifest["geometry"],
        "definition": definition,
        "target": {"format": target["format"], "allowed_losses": target["allowed_losses"]},
        "files": inputs,
    }
    return digest_json(identity), asset, target, definition, manifest["coordinates"], mesh, textures


def approved_revision(registry_path, asset, package_digest):
    asset_key, revision = asset["id"], asset["revision"]
    registry_bytes = registry_path.read_bytes()
    registry = json.loads(registry_bytes, object_pairs_hook=unique_members)
    if registry["schema"] != 1 or not isinstance(registry["assets"], dict):
        raise ValueError("Expected a schema 1 scenery registry")
    entry = registry["assets"].get(asset_key)
    if not entry or entry.get("retired", False):
        raise ValueError(f"Scenery asset {asset_key} is absent or retired in the registry")
    version = entry["revisions"].get(revision)
    if not version or entry["current"] not in entry["revisions"] or not version.get("artifact"):
        raise ValueError(f"Scenery revision {asset_key}@{revision} is not approved")
    if version.get("label") != asset["label"]:
        raise ValueError(f"Package label differs from the approved revision {asset_key}@{revision}")
    if not DIGEST.fullmatch(version["sha256"]) or version["sha256"] != package_digest:
        raise ValueError(f"Package digest differs from the approved revision {asset_key}@{revision}")
    return hashlib.sha256(registry_bytes).hexdigest()


def workspace_head(workspace):
    try:
        head = (workspace / "LATEST").read_text().strip()
    except FileNotFoundError:
        return "base"
    if not HEAD.fullmatch(head):
        raise ValueError("Invalid editor workspace revision")
    return head


def records(config):
    data = cache.member_payload(config, cache.name_hash("loc.dat"))
    index = cache.member_payload(config, cache.name_hash("loc.idx"))
    sizes = [size for (size,) in struct.iter_unpack(">H", index[2:])]
    if len(sizes) != int.from_bytes(index[:2], "big") or index[:2] != data[:2] or sum(sizes) != len(data) - 2:
        raise ValueError("Native location archive entered registration with inconsistent counts")
    cursor = 2
    result = []
    for size in sizes:
        result.append(data[cursor:cursor + size])
        cursor += size
    return result


def native_ids(baseline, config_records):
    length = (baseline / "main_file_cache.idx1").stat().st_size
    if length % 6 or length // 6 >= 65536:
        raise ValueError("No append-only native model ID available")
    # A definition must be placeable in a region with no lower location ID.
    if len(config_records) >= 32767:
        raise ValueError("No native location ID remains within the standalone spawn-delta range")
    return length // 6, len(config_records)


def bindings_at(workspace, head):
    path = workspace / head / "scenery-bindings.json"
    seal = path.with_suffix(".sha256")
    if head == "base" or not (path.exists() or seal.exists()):
        return []
    if not path.is_file() or not seal.is_file() or cache.digest(path) != seal.read_text().strip():
        raise ValueError("Static scenery binding sidecar fingerprint differs")
    document = read_json(path)
    if document["schema"] != 1 or not isinstance(document["bindings"], list):
        raise ValueError("Invalid scenery binding sidecar")
    entries = document["bindings"]
    for name in ("model_id", "location_id"):
        if len({entry[name] for entry in entries}) != len(entries):
            raise ValueError(f"Duplicate {name} in the native binding record")
    textures = [tex["id"] for entry in entries for tex in entry["textures"].values()]
    if len(set(textures)) != len(textures):
        raise ValueError("Duplicate texture ID in the native binding record")
    if len({(entry["key"], entry["revision"]) for entry in entries}) != len(entries):
        raise ValueError("Duplicate asset key and revision in the native binding record")
    return entries


def verify_bindings(bridge, baseline, locations, bindings, scratch):
    model = scratch / "verified-model.bin"
    texture = scratch / "verified-texture.rgba"
    for entry in bindings:
        location_id = entry["location_id"]
        if not 0 <= location_id < len(locations) or hashlib.sha256(locations[location_id]).hexdigest() != entry["location_sha256"]:
            raise ValueError(f"Native location binding changed for {entry['key']}@{entry['revision']}")
        cache.invoke(bridge, "model-payload", baseline, entry["model_id"], model)
        if cache.digest(model) != entry["model_sha256"]:
            raise ValueError(f"Native model binding changed for {entry['key']}@{entry['revision']}")
        for texture_entry in entry["textures"].values():
            size = cache.invoke(bridge, "texture", baseline, texture_entry["id"], texture)
            if tuple(map(int, size.split(","))) != tuple(texture_entry["size"]) or cache.digest(texture) != texture_entry["rgba_sha256"]:
                raise ValueError(f"Native texture binding changed for {entry['key']}@{entry['revision']}")


def register(args):
    from pipeline import write_json

    digest, asset, target, definition, basis, mesh, textures = package(args.manifest)
    approval = approved_revision(args.registry, asset, digest)
    head = workspace_head(args.workspace)
    baseline = args.cache if head == "base" else args.workspace / head / "cache"
    baseline = baseline.resolve()
    before = editor_fingerprint(baseline)
    bindings = bindings_at(args.workspace, head)
    with tempfile.TemporaryDirectory(prefix="eldoria-register-") as temp:
        scratch = Path(temp)
        config = cache.extract_archive(args.bridge, baseline, 2, scratch / "base-config")
        original_locations = records(config)
        verify_bindings(args.bridge, baseline, original_locations, bindings, scratch)
        for entry in bindings:
            if (entry["key"], entry["revision"]) == (asset["id"], asset["revision"]):
                if entry["package_sha256"] != digest:
                    raise ValueError("An installed revision cannot be reused with different source bytes")
                if editor_fingerprint(baseline) != before or workspace_head(args.workspace) != head:
                    raise ValueError("Static registration workspace head changed during verification")
                print(json.dumps({"status": "already-registered", "workspace_revision": head, "binding": entry}, indent=2))
                return

        model_id, location_id = native_ids(baseline, original_locations)
        native = scratch / "native"
        native.mkdir()
        texture_ids, images = {}, {}
        if textures:
            texture_archive = cache.extract_archive(args.bridge, baseline, 6, scratch / "base-textures")
            texture_ids, images = cache.add_textures(
                texture_archive, textures, target["allowed_losses"].get("cutout_threshold"))
            cache.write_archive(args.bridge, texture_archive, scratch / "edited-textures", native / "textures.bin")

        losses = target["allowed_losses"]
        if mesh.notices and not losses.get("accept_mesh_notices", False):
            raise ValueError("Acknowledge representation notices in the manifest: " + ", ".join(mesh.notices))
        model, statistics, expected = native_mesh(
            mesh, basis, texture_ids, losses["grid_faces"], losses["uv_texels"])
        config_path = native / "config.bin"
        allocated, _ = cache.append_location(args.bridge, baseline, model_id, config_path, asset["label"], definition)
        if allocated != location_id:
            raise ValueError("Location allocation changed during registration")
        (native / "model.bin").write_bytes(model)
        intended_config = cache.extract_archive_file(args.bridge, config_path, scratch / "edited-config")
        intended_locations = records(intended_config)
        if len(intended_locations) != len(original_locations) + 1 or intended_locations[:-1] != original_locations:
            raise ValueError("Native location append changed existing definition records")
        binding = {
            "key": asset["id"], "revision": asset["revision"], "label": asset["label"],
            "package_sha256": digest, "registry_sha256": approval,
            "parent_cache_fingerprint": before, "model_id": model_id, "location_id": location_id,
            "model_sha256": hashlib.sha256(model).hexdigest(),
            "location_sha256": hashlib.sha256(intended_locations[location_id]).hexdigest(),
            "textures": {name: metadata | {"rgba_sha256": hashlib.sha256(images[name]).hexdigest()}
                         for name, metadata in texture_ids.items()},
        }
        if args.plan:
            print(json.dumps({"status": "planned", "parent_revision": head, "binding": binding,
                              "geometry": statistics}, indent=2))
            return

        stage = scratch / "cache"
        cache.copy_cache(baseline, stage)
        model_index = stage / "main_file_cache.idx1"
        if int(cache.invoke(args.bridge, "register", stage, model_id, native)) != model_id:
            raise ValueError("Native model did not receive the planned ID")
        index = (baseline / "main_file_cache.idx1").read_bytes()
        if model_index.read_bytes()[:len(index)] != index:
            raise ValueError("Static registration changed an existing model index entry")

        decoded_config = cache.extract_archive(args.bridge, stage, 2, scratch / "readback-config")
        if decoded_config != intended_config:
            raise ValueError("Static registration config archive differs on native readback")
        if textures and cache.extract_archive(args.bridge, stage, 6, scratch / "readback-textures") != texture_archive:
            raise ValueError("Static registration texture archive differs on native readback")
        cache.verify_model_and_textures(args.bridge, stage, model_id, texture_ids, expected, images, scratch)
        verify_bindings(args.bridge, stage, intended_locations, [binding], scratch)
        if package(args.manifest)[0] != digest or approved_revision(args.registry, asset, digest) != approval:
            raise ValueError("Approved inputs changed while staging")

        after = editor_fingerprint(stage)
        binding["registered_cache_fingerprint"] = after
        write_json(scratch / "scenery-bindings.json", {"schema": 1, "bindings": [*bindings, binding]})
        receipt = ["eldoria-static-registration-1", head, before, after, model_id, location_id, len(texture_ids)]
        receipt.extend(metadata["id"] for metadata in texture_ids.values())
        (scratch / "adoption.txt").write_text(" ".join(map(str, receipt)) + "\n")
        command = [args.editor, "--offline", "--cache", args.cache, "--editor-workspace", args.workspace,
                   "--revision", head, "--adopt-static-scenery", scratch]
        if args.spawn:
            command.extend(["--spawn", *map(str, args.spawn)])
        try:
            result = subprocess.run(command, capture_output=True, text=True, timeout=120)
        except subprocess.TimeoutExpired as exc:
            raise ValueError("Editor publisher timed out; reopen the workspace to check its head") from exc
        if result.returncode:
            raise ValueError(result.stderr.strip() or "Editor rejected the static registration")
        published = result.stdout.strip()
        if not HEAD.fullmatch(published):
            raise ValueError("Editor publisher returned an invalid revision name")
        print(json.dumps({"status": "registered", "workspace_revision": published, "binding": binding,
                          "geometry": statistics}, indent=2))


def print_package_digest(args):
    print(package(args.manifest)[0])


def add_commands(commands):
    register_parser = commands.add_parser("register", help="Register approved static scenery without placing it")
    for name in ("manifest", "registry", "bridge", "cache", "workspace", "editor"):
        register_parser.add_argument(f"--{name}", required=True, type=lambda path: Path(path).resolve())
    register_parser.add_argument("--spawn", type=int, nargs=2, metavar=("X", "Y"))
    register_parser.add_argument("--plan", action="store_true")
    register_parser.set_defaults(run=register)
    digest_parser = commands.add_parser("package-digest", help="Fingerprint the immutable source and scenery definition")
    digest_parser.add_argument("--manifest", required=True, type=lambda path: Path(path).resolve())
    digest_parser.set_defaults(run=print_package_digest)
