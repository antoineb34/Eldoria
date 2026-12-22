#!/usr/bin/env python3
"""Install or refresh an artist workspace outside the Eldoria code checkout."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

from studio import load_json, locked, private, save_json

HERE = Path(__file__).resolve().parent
REPO = HERE.parents[1]
DIRECTORIES = ("projects", "references", "captures", "reports", "recipes", "work")
BINARY = ".studio/bin/forge"


def digest(path):
    value = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            value.update(block)
    return value.hexdigest()


def files(forge):
    sources = {BINARY: forge, "AGENTS.md": HERE / "AgentGuide.md",
               "studio.py": HERE / "studio.py", "README.md": HERE / "README.md",
               "Discovery.md": REPO / "docs/systems/forge-discovery.md",
               ".gitignore": HERE / "studio.gitignore"}
    for path in (HERE / "art").rglob("*"):
        if path.is_file() and path.suffix != ".pyc" and "__pycache__" not in path.parts:
            if path.is_symlink():
                raise ValueError(f"Expected a regular art resource: {path}")
            sources[str(path.relative_to(HERE))] = path
    return sources


def install(directory, forge, socket, project):
    directory = directory.expanduser().absolute()
    if directory.is_symlink() or directory.resolve().is_relative_to(REPO):
        raise ValueError("Choose a new directory outside the engine checkout, without a symlink.")
    directory = directory.resolve()
    project = project.expanduser().resolve(strict=True)
    socket = socket.expanduser().absolute()
    if not project.is_dir() or project.is_relative_to(directory) or directory.is_relative_to(project):
        raise ValueError("Choose a project directory separate from the artist workspace.")
    if socket.is_relative_to(directory) or directory.is_relative_to(socket.parent):
        raise ValueError("Keep the host state directory separate from the artist workspace.")
    host = {"project": str(project), "socket": str(socket)}
    forge = forge.expanduser().resolve()
    if not forge.is_file() or not os.access(forge, os.X_OK):
        raise ValueError(f"Build eldoria_forge_cli first or pass --forge PATH. Missing executable: {forge}")
    directory.mkdir(mode=0o700, parents=True, exist_ok=True)
    manifest = directory / ".studio/install.json"

    with locked(directory):
        if any(directory.iterdir()) and not manifest.is_file():
            raise ValueError("Existing files are unmanaged. Keep them and pass --directory ~/Eldoria-Worldbuilding-89.")
        private(directory)
        prior = {}
        if manifest.exists():
            private(manifest.parent)
            record = load_json(manifest)
            if record["format"] != "eldoria.worldbuilding.1" or record["host"] != host:
                raise ValueError("The workspace belongs to another host or project. Choose a new --directory.")
            prior = record["files"]
        sources = files(forge)
        hashes = {name: digest(path) for name, path in sources.items()}
        # Preflight all targets before replacing any file. Old untracked resources stay intact.
        for name in (*sources, *DIRECTORIES, ".studio/sessions"):
            target = directory / name
            if target.is_symlink() or target.resolve() != target:
                raise ValueError(f"Refusing to install through a symlink: {target}")
            if name in sources and target.exists() and (
                    not target.is_file() or digest(target) not in {prior.get(name), hashes[name]}):
                raise ValueError(f"Preserve your edited file in work/ before refreshing: {target}")
            if name not in sources and target.exists():
                private(target)
        with tempfile.TemporaryDirectory(dir=directory) as scratch:
            stage = Path(scratch)
            for name, src in sources.items():
                output = stage / name
                output.parent.mkdir(parents=True, exist_ok=True)
                shutil.copyfile(src, output)
                output.chmod(0o700 if name == BINARY else 0o600)
                if digest(output) != hashes[name]:
                    raise ValueError("Installation input changed during staging. Retry after the build completes.")
            # A copied executable can lose a relative dependency. Run it away from the checkout.
            env = dict(os.environ)
            env.pop("ELDORIA_FORGE_SESSION", None)
            probe = subprocess.run([stage / BINARY, "catalogue", "show", "live.asset"], cwd=stage,
                                   capture_output=True, text=True, env=env, timeout=20)
            if probe.returncode or "document=true" not in probe.stdout:
                raise ValueError("The staged Forge CLI failed the Batch 89 catalogue check. Rebuild the CLI and check its runtime libraries.")
            for name in (*DIRECTORIES, ".studio/sessions", ".studio/bin"):
                (directory / name).mkdir(mode=0o700, parents=True, exist_ok=True)
            for name in sources:
                target = directory / name
                target.parent.mkdir(parents=True, exist_ok=True)
                os.replace(stage / name, target)
            save_json(manifest, {"format": "eldoria.worldbuilding.1", "host": host, "files": hashes})
    # Seed only a missing board. Existing studies and operator reviews are user data.
    if not (directory / "references/board/index.json").exists():
        env = dict(os.environ)
        env.pop("ELDORIA_FORGE_SESSION", None)
        board = subprocess.run([sys.executable, "-B", "art/board.py", "find"], cwd=directory,
                               env=env, text=True, capture_output=True, timeout=20)
        if board.returncode:
            raise ValueError("Installed tools but could not initialize the reference board. " + board.stderr)
    (directory / "work/cameras").mkdir(mode=0o700, exist_ok=True)
    return directory


def main():
    os.umask(0o077)
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--directory", type=Path, default=Path.home() / "Eldoria-Worldbuilding")
    parser.add_argument("--forge", type=Path, default=REPO / "build/qualification/bin/forge")
    parser.add_argument("--socket", type=Path, default=Path.home() / "eldoria-studio-test/forge.sock")
    parser.add_argument("--project", type=Path, default=REPO / "content")
    directory = install(**vars(parser.parse_args()))
    print(f"Installed in {directory}. Run python3 studio.py check there with ElForge hosting.")


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, KeyError, TypeError, subprocess.TimeoutExpired) as error:
        sys.exit(f"Studio install: {error}")
