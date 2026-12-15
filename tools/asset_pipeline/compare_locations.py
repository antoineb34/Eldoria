"""Stage a readback-verified static swap for comparing two existing native locations."""

import argparse
from pathlib import Path

import classic_cache as cache
from pipeline import new_output, write_json


def swap(args):
    if args.output.resolve().is_relative_to(args.cache.resolve()):
        raise ValueError("Keep the comparison outside its baseline cache")
    baseline_hashes = cache.fingerprints(args.cache)
    map_id, original = cache.read_region(args.bridge, args.cache, args.region)
    x, y = args.tile
    matches = [spawn for spawn in original if spawn[:4] == (args.ready, args.plane, x, y)]
    if len(matches) != 1:
        raise ValueError(f"Expected one source placement at {args.tile}, got {len(matches)}")
    source = matches[0]
    replacement = (args.replacement, *source[1:])
    if replacement in original:
        raise ValueError("Replacement already occupies the specified tile")
    changed = [replacement if spawn == source else spawn for spawn in original]
    with new_output(args.output.absolute()) as output:
        staged = output / "cache"
        pad = cache.copy_cache(args.cache, staged)
        data = output / "location-stream.bin"
        cache.write_spawns(args.bridge, changed, output / "placements.txt", data)
        (output / "placements.txt").unlink()
        cache.invoke(args.bridge, "stage-map", staged, map_id, data)
        decoded_id, decoded = cache.read_region(args.bridge, staged, args.region)
        if decoded_id != map_id or decoded != sorted(changed, key=lambda spawn: spawn[:4]):
            raise ValueError("Native comparison map differs from the one-placement change")

        def occupancy(root, location_id):
            locations = cache.invoke(args.bridge, "placement", root, args.region, location_id)
            for line in locations.splitlines():
                kind, *row = line.split(",")
                if kind == "location" and tuple(map(int, row[:4])) == (location_id, args.plane, x, y):
                    turn, width, length, solid, blocked, blocked_tiles = map(int, row[4:])
                    return {"turn": turn, "width": width, "length": length,
                            "solid": bool(solid), "anchor_blocked": bool(blocked),
                            "blocked_tiles_in_world_footprint": blocked_tiles}
            raise ValueError("RegionBuilder did not return the expected comparison location")

        if cache.fingerprints(args.cache) != baseline_hashes:
            raise ValueError("Baseline cache changed during comparison")
        write_json(output / "technical-report.json", {
            "asset": {"revision": "static-native-location-comparison"},
            "scope": "Static native location swap for independent content inspection",
            "baseline_cache_sha256": baseline_hashes,
            "staged_cache_sha256": cache.fingerprints(staged),
            "copied_data_padding_bytes": pad,
            "region": args.region, "map_id": map_id, "tile": args.tile, "plane": args.plane,
            "ready_id": args.ready, "replacement_id": args.replacement,
            "ready": occupancy(args.cache, args.ready),
            "replacement": occupancy(staged, args.replacement),
        })


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("cache", "bridge", "output"):
        parser.add_argument(f"--{name}", required=True, type=Path)
    for name in ("region", "plane", "ready", "replacement"):
        parser.add_argument(f"--{name}", required=True, type=int)
    parser.add_argument("--tile", required=True, type=int, nargs=2)
    try:
        swap(parser.parse_args())
    except (OSError, ValueError) as error:
        parser.exit(1, f"Native location comparison: {error}\n")
