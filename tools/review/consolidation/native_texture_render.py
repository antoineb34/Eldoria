"""Publish PNG textures to disposable World 005 caches and verify cold rendering."""
import argparse
import hashlib
import os
from pathlib import Path
import select
import shlex
import subprocess

from PIL import Image, ImageChops

CACHE_FILES = ("main_file_cache.dat", *(f"main_file_cache.idx{i}" for i in range(5)))
CAMERAS = ("camera pose 5214.5 5175.5 12 0 -80", "capture south",
           "camera pose 5214.5 5171.5 10 0 -52", "capture north")


def cache_bytes(root):
    return {name: (root / name).read_bytes() for name in CACHE_FILES}


def stage(source, destination):
    destination.mkdir()
    for name, contents in cache_bytes(source).items():
        (destination / name).write_bytes(contents)
    (destination / ".asset-pipeline-copy").touch()


def invoke(bridge, command, cache, *args):
    return subprocess.run([bridge, command, cache, *map(str, args)], check=True,
                          text=True, capture_output=True, timeout=30).stdout.strip()


def extract(bridge, root, archive, output):
    output.mkdir()
    invoke(bridge, "extract", root, archive, output)
    return {path.name: path.read_bytes() for path in output.iterdir()}


def run(client, capture, cache, workspace, revision, commands):
    capture.mkdir()
    args = [client, "--offline", "--cache", cache, "--spawn", "5214", "5174",
            "--editor-workspace", workspace, "--revision", revision, "--authoring-stdio", capture]
    env = dict(os.environ, SDL_VIDEODRIVER="offscreen", EGL_PLATFORM="surfaceless",
               LIBGL_ALWAYS_SOFTWARE="1", GALLIUM_DRIVER="llvmpipe", LP_NUM_THREADS="2")
    with (capture / "client.stderr").open("w") as stderr, (capture / "client.stdout").open("w") as log:
        process = subprocess.Popen(args, env=env, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                   stderr=stderr, text=True, bufsize=1)
        replies = []
        try:
            for index, command in enumerate((*commands, "quit"), 1):
                process.stdin.write(f"{index} {command}\n")
                process.stdin.flush()
                if not select.select([process.stdout], [], [], 30)[0]:
                    raise TimeoutError(f"{capture.name}: {command}")
                reply = process.stdout.readline().strip()
                log.write(f"> {index} {command}\n{reply}\n")
                log.flush()
                assert reply.startswith(f"{index} ok"), (capture.name, command, reply)
                replies.append(reply)
            assert process.wait(timeout=8) == 0
        finally:
            if process.poll() is None:
                process.kill()
                process.wait()
    return replies


def file_hash(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def write_texture(path, first, second):
    pixels = [first if (x // 16 + y // 16) % 2 else second for y in range(64) for x in range(64)]
    with Image.new("RGBA", (64, 64)) as png:
        png.putdata(pixels)
        png.save(path)
    return b"".join(map(bytes, pixels))


def verify(args):
    root = args.output.resolve()
    root.mkdir()
    original = root / "original"
    authored = root / "authored"
    stage(args.cache, original)
    stage(args.cache, authored)
    original_bytes = cache_bytes(original)
    name = "Texture pipeline witness"

    png = root / "initial.png"
    expected = write_texture(png, (252, 16, 12, 255), (184, 12, 8, 255))
    texture = int(invoke(args.bridge, "texture-create", authored, png))
    readback = root / "initial.rgba"
    assert invoke(args.bridge, "texture", authored, texture, readback) == "64,64"
    assert readback.read_bytes() == expected
    floor = int(invoke(args.bridge, "floor-create", authored, "-", texture, "-", "overlay", "occlude", name))
    assert f"texture={texture}" in invoke(args.bridge, "floor", authored, floor)

    bad_png = root / "broken.png"
    bad_png.write_bytes(png.read_bytes()[:-5])
    bad_alpha = root / "partial.png"
    write_texture(bad_alpha, (255, 0, 0, 128), (0, 0, 0, 0))
    saved_bytes = cache_bytes(authored)
    for command, values in (("texture-create", (bad_png,)), ("texture-update", (texture, bad_alpha))):
        rejected = subprocess.run([args.bridge, command, authored, *map(str, values)], capture_output=True)
        assert rejected.returncode != 0
        assert cache_bytes(authored) == saved_bytes

    before = root / "before"
    control = root / "control"
    run(args.baseline_client, before, original, root / "base-workspace", "base", ("mode edit", *CAMERAS))
    run(args.client, control, original, root / "control-workspace", "base", ("mode edit", *CAMERAS))
    for angle in ("north", "south"):
        frame = f"{angle}.ppm"
        assert (before / frame).read_bytes() == (control / frame).read_bytes()
        print(f"Unchanged {angle} SHA-256 {file_hash(control / frame)}", flush=True)

    workspace = root / "workspace"
    raw = floor + 1
    painted = root / "painted"
    replies = run(args.client, painted, authored, workspace, "base", (
        "mode edit", f'inspect catalog floor "{name}"',
        f"apply brush paint 0 1.5 5214.5,5175.5 overlay={raw} shape=0 turn=0 if_generation=0",
        "inspect tiles 5214 5175 1 1 0", *CAMERAS, "save",
    ))
    assert name in replies[1] and f",{raw},0,0," in replies[3]
    revision = next(item.split("=", 1)[1] for item in shlex.split(replies[-2]) if item.startswith("revision="))
    cold = root / "cold"
    replies = run(args.client, cold, authored, workspace, revision, (
        "mode edit", "inspect tiles 5214 5175 1 1 0", *CAMERAS,
    ))
    assert f",{raw},0,0," in replies[1]

    paint_base = workspace / revision / "cache"
    updated = root / "updated"
    stage(paint_base, updated)
    old_texture_members = extract(args.bridge, paint_base, 6, root / "texture-members-before")
    old_floor_members = extract(args.bridge, paint_base, 2, root / "floor-members-before")
    old_cache = cache_bytes(updated)
    replacement = root / "replacement.png"
    updated_pixels = write_texture(replacement, (10, 30, 250, 255), (14, 21, 189, 255))
    assert int(invoke(args.bridge, "texture-update", updated, texture, replacement)) == texture
    after = cache_bytes(updated)
    assert after[CACHE_FILES[0]].startswith(old_cache[CACHE_FILES[0]])
    for name in CACHE_FILES[2:]:
        assert after[name] == old_cache[name]
    assert after[CACHE_FILES[1]][:36] == old_cache[CACHE_FILES[1]][:36]
    assert after[CACHE_FILES[1]][42:] == old_cache[CACHE_FILES[1]][42:]

    new_texture_members = extract(args.bridge, updated, 6, root / "texture-members-after")
    assert new_texture_members.keys() == old_texture_members.keys()
    assert sum(new_texture_members[k] != value for k, value in old_texture_members.items()) == 2
    assert extract(args.bridge, updated, 2, root / "floor-members-after") == old_floor_members
    readback = root / "updated.rgba"
    assert invoke(args.bridge, "texture", updated, texture, readback) == "64,64"
    assert readback.read_bytes() == updated_pixels

    revised = root / "updated-cold"
    replies = run(args.client, revised, updated, root / "updated-workspace", "base", (
        "mode edit", "inspect tiles 5214 5175 1 1 0", *CAMERAS,
    ))
    assert f",{raw},0,0," in replies[1]
    changed_to_blue = 0
    for angle in ("north", "south"):
        frame = f"{angle}.ppm"
        assert (painted / frame).read_bytes() == (cold / frame).read_bytes()
        with Image.open(cold / frame) as first, Image.open(revised / frame) as second:
            bounds = ImageChops.difference(first, second).getbbox()
            old_rgb, new_rgb = first.tobytes(), second.tobytes()
            changed_to_blue += sum(old_rgb[i] > 2 * old_rgb[i + 2] and new_rgb[i + 2] > 2 * new_rgb[i]
                                   for i in range(0, len(old_rgb), 3))
        print(f"Authored {angle} SHA-256 {file_hash(cold / frame)}", flush=True)
        print(f"Updated {angle} SHA-256 {file_hash(revised / frame)} bounds={bounds}", flush=True)
    assert changed_to_blue > 100, changed_to_blue
    assert cache_bytes(args.cache) == original_bytes
    assert cache_bytes(original) == original_bytes
    print(f"Texture {texture}, floor {floor}, World 005 {revision}: {changed_to_blue} red-to-blue pixels")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for flag in ("baseline-client", "client", "bridge", "cache", "output"):
        parser.add_argument(f"--{flag}", type=lambda value: Path(value).resolve(), required=True)
    verify(parser.parse_args())
