#!/usr/bin/env python3
"""Browse local art references and record visual decisions alongside Forge captures."""
import argparse
import base64
from datetime import datetime, timezone
import fcntl
import hashlib
import json
import os
from pathlib import Path
import re
import sys
import tempfile

ART = Path(__file__).resolve().parent
WORKSPACE = ART.parent
STATUSES = ("study", "revision", "approved")
MARKER = "<!doctype html>\n<!-- Eldoria reference board v1 -->"
FORMAT = "eldoria.studio.references.v1"
IMAGE = re.compile(r"[a-f0-9]{64}\.(png|jpg|webp)")
STARTERS = [
    ("edge", "Fitted trail", "trail,bank,river,terrain,contour", "path",
     "Partial overlays follow a variable-width bend. Compare the left bank with the whole-tile pass."),
    ("path", "Whole-tile trail", "trail,path,terrain,mask", "",
     "A useful starting mask. The outer corner at the second bend is visibly stepped."),
    ("fir", "Wind-shaped fir", "tree,forest,fir,loft", "",
     "Bent trunk and five uneven tiers. Check the outline against neighboring trees at player distance."),
    ("outcrop", "Split outcrop", "stone,rock,cliff,loft", "",
     "The three overlapping masses share a slope. Check the smallest stone in shadow.")
]


def atomic_write(target, data):
    """Publish only complete files. Calls are serialized under the board lock."""
    output = tempfile.NamedTemporaryFile(dir=target.parent, delete=False)
    try:
        with output:
            output.write(data)
        os.replace(output.name, target)
    finally:
        Path(output.name).unlink(missing_ok=True)


def image_format(data):
    if data.startswith(b"\x89PNG\r\n\x1a\n") and data[12:16] == b"IHDR":
        return "png"
    if data.startswith(b"\xff\xd8\xff"):
        return "jpg"
    if data[:4] == b"RIFF" and data[8:12] == b"WEBP":
        return "webp"
    raise ValueError("Expected a PNG, JPEG or WebP image. Use Forge capture for a PNG.")


def directory(path):
    if path.is_symlink():
        raise ValueError(f"Expected a real directory at {path}")
    path.mkdir(exist_ok=True, mode=0o700)
    return path


def store_image(images, data):
    name = hashlib.sha256(data).hexdigest() + "." + image_format(data)
    target = images / name
    if target.is_symlink() or (target.exists() and target.read_bytes() != data):
        raise ValueError(f"Image conflict for {name}")
    if not target.exists():
        atomic_write(target, data)
    return name


def initial_records(images):
    records = []
    for key, title, tags, variant, notes in STARTERS:
        name = store_image(images, base64.b64decode((ART / "examples" / (key + ".png.b64")).read_bytes()))
        terrain = key in ("edge", "path")
        records.append(dict(id=key, title=title, tags=tags.split(","), variant=variant,
                            source="Original Eldoria terrain diagram" if terrain else "Original Eldoria OBJ, seed 89",
                            camera="North-up coverage diagram" if terrain else "Forge compiled software preview, 317",
                            recipe="art/examples/footpath.json" if terrain else "art/loft.py",
                            asset="", notes=notes, image=name, status="study", reviews=[]))
    return records


def required(text):
    if not text.strip():
        raise argparse.ArgumentTypeError("A non-empty value is required")
    return text.strip()


def parse():
    parser = argparse.ArgumentParser(description=__doc__)
    tasks = parser.add_subparsers(dest="action", required=True)
    tasks.add_parser("build", help="Build or refresh work/board.html")
    find = tasks.add_parser("find", help="Search tags, notes, ID, asset and camera")
    find.add_argument("terms", nargs="*")
    find.add_argument("--status", choices=STATUSES)
    find.add_argument("--limit", type=int, default=12)
    find.add_argument("--offset", type=int, default=0)
    show = tasks.add_parser("show", help="Inspect full record and decision history")
    show.add_argument("id")
    add = tasks.add_parser("add", help="Copy a local image and record its provenance")
    add.add_argument("image", type=Path)
    add.add_argument("--title", required=True, type=required)
    add.add_argument("--source", required=True, type=required, help="Origin and permitted use")
    add.add_argument("--camera", required=True, type=required, help="View, lighting and scale")
    add.add_argument("--notes", required=True, type=required)
    add.add_argument("--tags", required=True, type=required, help="Comma-separated labels")
    add.add_argument("--asset", default="", help="Project, profile, family, ID or draft and revision")
    add.add_argument("--recipe", type=Path, help="Existing file in this workspace")
    add.add_argument("--variant", default="", help="ID of the control image")
    review = tasks.add_parser("review", help="Append a decision without erasing earlier notes")
    review.add_argument("id")
    review.add_argument("--notes", required=True, type=required)
    review.add_argument("--status", required=True, choices=STATUSES)
    return parser.parse_args()


def get(records, key):
    for record in records:
        if record["id"] == key:
            return record
    raise ValueError(f"Unknown reference ID {key}. Run find first.")


def add_reference(args, images, records):
    if args.variant:
        get(records, args.variant)
    tags = list(dict.fromkeys(t.strip().casefold() for t in args.tags.split(",") if t.strip()))
    if not tags:
        raise ValueError("Supply at least one tag.")
    recipe = ""
    if args.recipe:
        path = args.recipe.resolve()
        if not path.is_relative_to(WORKSPACE) or not path.is_file():
            raise ValueError("Use an existing recipe inside this workspace.")
        recipe = str(path.relative_to(WORKSPACE))
    if not args.image.is_file() or args.image.stat().st_size > 32 * 1024 * 1024:
        raise ValueError("Supply a local image up to 32 MiB.")
    name = store_image(images, args.image.read_bytes())
    key = f"ref-{len(records)+1:04d}"
    records.insert(0, dict(id=key, title=args.title, tags=tags, variant=args.variant,
                           source=args.source, camera=args.camera, recipe=recipe, asset=args.asset,
                           notes=args.notes, image=name, status="study", reviews=[]))
    return key


def search(args, records):
    if args.offset < 0 or not 1 <= args.limit <= 100:
        raise ValueError("Offset must be nonnegative and limit must be 1..100.")
    matches = []
    for record in records:
        if args.status and args.status != record["status"]:
            continue
        text = json.dumps(list(record.values()), ensure_ascii=False).casefold()
        if all(t.casefold() in text for t in args.terms):
            item = {key: record[key] for key in ("id", "title", "asset", "status", "tags", "variant", "recipe")}
            item["image"] = "references/board/images/" + record["image"]
            item["notes"] = (record["reviews"] or [record])[-1]["notes"][:240]
            matches.append(item)
    end = args.offset + args.limit
    return dict(total=len(matches), matches=matches[args.offset:end],
                next_offset=end if end < len(matches) else None)


def render(records):
    page = ART / "board.html"
    payload = json.dumps(records, ensure_ascii=False).replace("<", r"\u003c")
    return page.read_text(encoding="utf-8").replace("<!--RECORDS-->", payload).encode()


def run(args, location):
    images = directory(location / "images")
    index = location / "index.json"
    if index.is_symlink():
        raise ValueError("Board index cannot be a symlink.")
    first = not index.exists()
    if first:
        records = initial_records(images)
    else:
        data = json.loads(index.read_text(encoding="utf-8"))
        if data["format"] != FORMAT:
            raise ValueError("Unknown board format. Preserve this index and check the Studio version.")
        records = data["records"]
    if any(not IMAGE.fullmatch(item["image"]) for item in records):
        raise ValueError("Unexpected image name in the reference index.")
    changed = args.action in ("add", "review")
    result = {}
    if args.action == "find":
        result = search(args, records)
    elif args.action == "show":
        result = dict(get(records, args.id))
        result["image"] = "references/board/images/" + result["image"]
    elif args.action == "add":
        result["id"] = add_reference(args, images, records)
    elif args.action == "review":
        item = get(records, args.id)
        item["status"] = args.status
        item["reviews"].append(dict(at=datetime.now(timezone.utc).isoformat(timespec="seconds"),
                                    status=args.status, notes=args.notes))
        result.update(id=args.id, status=args.status)
    if changed or args.action == "build":
        board = directory(WORKSPACE / "work") / "board.html"
        if board.is_symlink():
            raise ValueError("Expected a local file for work/board.html.")
        if board.exists():
            with board.open("rb") as f:
                if f.read(len(MARKER)) != MARKER.encode():
                    raise ValueError("Move the unrelated work/board.html file before continuing.")
        page = render(records)
        result.update(board="work/board.html", total=len(records))
    if first or changed:
        atomic_write(index, (json.dumps(dict(format=FORMAT, records=records), indent=2, ensure_ascii=False) + "\n").encode())
    if changed or args.action == "build":
        atomic_write(board, page)
    return result


def main():
    args = parse()
    if (WORKSPACE / "install.py").exists():
        raise ValueError("Run art/board.py from the installed worldbuilding folder outside the engine checkout.")
    os.umask(0o077)
    location = directory(directory(WORKSPACE / "references") / "board")
    # Different agents can refresh their views concurrently without losing edits.
    lock = os.open(location / ".lock", os.O_CREAT | os.O_RDWR | os.O_NOFOLLOW, 0o600)
    with os.fdopen(lock, "r+b") as handle:
        fcntl.flock(handle, fcntl.LOCK_EX)
        print(json.dumps(run(args, location), ensure_ascii=False, indent=2))


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, TypeError, KeyError) as exc:
        sys.exit(f"Reference board: {exc}")
