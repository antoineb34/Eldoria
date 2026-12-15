"""Capture stock ElClient baseline and stage with identical camera input."""

import argparse
import json
import os
from pathlib import Path
import re
import shlex
import shutil
import subprocess
import tempfile

from PIL import Image, ImageChops

from classic_cache import digest, fingerprints
from mesh import finite
from pipeline import new_output, write_json


def view_recipe(path):
    views = json.loads(path.read_text())
    names = set()
    if not isinstance(views, list) or not views:
        raise ValueError("Capture recipe must include at least one view")
    for view in views:
        name = view["name"]
        if re.fullmatch(r"[a-z0-9][a-z0-9-]{0,49}", name) is None or name in names:
            raise ValueError("Use retrievable, unique lowercase capture names")
        names.add(name)
        yaw, elevation, distance = view["camera"]
        if not finite([yaw, elevation, distance]) or not 4 <= distance <= 30 or not 5 <= elevation <= 75:
            raise ValueError("View is outside the stock follow-camera range")
        left, top, right, bottom = view["roi"]
        if not all(type(v) is int for v in (left, top, right, bottom)) or not (0 <= left < right and 0 <= top < bottom):
            raise ValueError("Capture ROI requires valid pixel coordinates")
        if type(view["min_changed_pixels"]) is not int or view["min_changed_pixels"] <= 0:
            raise ValueError("Capture ROI requires a positive detection threshold")
    return views


def capture(client, cache, directory, library, views):
    directory.mkdir()
    runtime = directory / "runtime"
    runtime.mkdir(mode=0o700)
    (directory / "cache").symlink_to(cache.resolve(), target_is_directory=True)
    (directory / "asset-pipeline-views.txt").write_text("".join(
        view["name"] + " " + " ".join(map(str, view["camera"])) + "\n" for view in views))
    env = {**os.environ, "SDL_VIDEO_DRIVER": "offscreen", "XDG_RUNTIME_DIR": str(runtime),
           "XDG_CACHE_HOME": str(directory / "xdg"), "MESA_SHADER_CACHE_DISABLE": "true",
           "LIBGL_ALWAYS_SOFTWARE": "1", "LP_NUM_THREADS": "3", "LD_PRELOAD": str(library)}
    with (directory / "elclient.log").open("wb") as log:
        subprocess.run([client, "--offline"], cwd=directory, stdout=log, stderr=subprocess.STDOUT,
                       env=env, timeout=150, check=True)


def difference(one, two):
    rgb = ImageChops.difference(one, two)
    r, g, b = rgb.split()
    return ImageChops.lighter(ImageChops.lighter(r, g), b).point(lambda p: 255 if p >= 12 else 0)


def review(args):
    if any(args.output.resolve().is_relative_to(path.resolve()) for path in (args.baseline, args.stage)):
        raise ValueError("Keep the capture outside its baseline and staged asset package")
    views = view_recipe(args.views)
    staged_report = json.loads((args.stage / "technical-report.json").read_text())
    if fingerprints(args.baseline) != staged_report["baseline_cache_sha256"]:
        raise ValueError("Capture baseline differs from the cache used to prepare the stage")
    if fingerprints(args.stage / "cache") != staged_report["staged_cache_sha256"]:
        raise ValueError("Staged cache differs from the native verification report")
    client = args.client.resolve()
    with new_output(args.output.absolute()) as result, tempfile.TemporaryDirectory(prefix="eldoria-capture-") as temp:
        work = Path(temp)
        library = work / "capture.so"
        flags = subprocess.check_output(["pkg-config", "--cflags", "--libs", "sdl3"], text=True)
        subprocess.run(["cc", "-shared", "-fPIC", "-Wall", "-Wextra", "-o", library,
                        Path(__file__).with_name("capture_frames.c"), *shlex.split(flags), "-ldl"], check=True)
        caches = {"baseline": args.baseline, "staged": args.stage / "cache", "repeat": args.stage / "cache"}
        for name, cache in caches.items():
            capture(client, cache, work / name, library, views)
            shutil.copyfile(work / name / "elclient.log", result / f"{name}-elclient.log")
        outcomes = []
        for view in views:
            name = view["name"]
            images = {}
            for version in caches:
                with Image.open(work / version / f"{name}.ppm") as raw:
                    images[version] = raw.convert("RGB")
                images[version].save(result / f"{name}-{version}.png")
            roi = tuple(view["roi"])
            if len({im.size for im in images.values()}) != 1 or roi[2] > images["baseline"].width or roi[3] > images["baseline"].height:
                raise ValueError(f"Capture {name} changed frame size or ROI is out of bounds")
            first = difference(images["baseline"], images["staged"])
            second = difference(images["baseline"], images["repeat"])
            stable = ImageChops.darker(first, second)
            variance = difference(images["staged"], images["repeat"]).crop(roi).histogram()[255]
            # Exclude changes caused by remaining staged-versus-repeat motion.
            stable = ImageChops.subtract(stable, difference(images["staged"], images["repeat"]))
            stable.save(result / f"{name}-stable-difference.png")
            pixels = stable.crop(roi).histogram()[255]
            outcomes.append({"view": name, "camera": view["camera"], "roi": roi, "stable_changed_pixels": pixels,
                             "staged_repeat_variance_pixels": variance, "required_pixels": view["min_changed_pixels"],
                             "passed": pixels >= view["min_changed_pixels"]})
        passed = all(view["passed"] for view in outcomes)
        write_json(result / "visual-verification.json", {
            "asset_revision": staged_report["asset"]["revision"], "client_sha256": digest(client),
            "recipe_sha256": digest(args.views), "stage_report_sha256": digest(args.stage / "technical-report.json"),
            "scope": "Offline stock client, matched camera, repeat-stable framebuffer change in the specified ROI",
            "technical_capture_passed": passed, "artistic_verdict": "Requires visual inspection",
            "views": outcomes,
        })
        shutil.copyfile(args.views, result / "views.json")
    return passed


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("client", "baseline", "stage", "views", "output"):
        parser.add_argument(f"--{name}", required=True, type=Path)
    try:
        if not review(parser.parse_args()):
            parser.exit(1, "The capture completed, but at least one ROI failed its detection threshold\n")
    except (OSError, ValueError, KeyError, TypeError, subprocess.SubprocessError) as error:
        parser.exit(1, f"Asset capture: {error}\n")
