#!/usr/bin/env python3
"""Eldoria worldbuilding client. Use install.py to create a content workspace."""
import contextlib
import fcntl
import json
import os
from pathlib import Path
import re
import secrets
import stat
import subprocess
import sys
import tempfile
import time

ROOT = Path(__file__).resolve().parent
STATE = ROOT / ".studio"
FORGE = STATE / "bin/forge"
HELP = """Usage: python3 studio.py [--agent SLOT] COMMAND ...

check              Verify the configured ElForge host without joining.
connect            Join once or reuse this slot. Prints your Follow name.
start              Connect and open Codex CLI in this workspace.
status [DRAFT]     Compact project status or the requested draft.
find WORDS...      Search installed Forge tools by task (try river or taper).
show NAME          Inspect a command schema, limits and example.
route TAB DIR FILE  Run named walks and inspect blocked tiles on your active play tab.
views DRAFT DIR NAME... [preview_id=N]   Capture work/cameras/NAME.json bookmarks.
live ARGS...       Run forge live commands as this agent. Connects automatically.

Use the editor References tab to browse local studies.
For many calls, use 'from studio import Studio' and 'with Studio() as forge:'.
Use a separate stable agent slot per concurrent artist. Default: main.
"""


def private(path, kind=stat.S_ISDIR):
    info = path.lstat()
    if not kind(info.st_mode) or info.st_uid != os.geteuid() or info.st_mode & 0o077:
        raise ValueError(f"Expected a private, user-owned path without symlinks: {path}")


@contextlib.contextmanager
def locked(path):
    """Serialize first join and installer bookkeeping without locking the editor."""
    fd = os.open(path, os.O_DIRECTORY | os.O_NOFOLLOW)
    try:
        fcntl.flock(fd, fcntl.LOCK_EX)
        yield
    finally:
        os.close(fd)


def save_json(path, data):
    with tempfile.NamedTemporaryFile(mode="w", dir=path.parent, delete=False) as stream:
        json.dump(data, stream)
        stream.flush()
        os.fsync(stream.fileno())
    os.replace(stream.name, path)


def load_json(path):
    private(path, stat.S_ISREG)
    return json.loads(path.read_text())


def installation():
    if not (STATE / "install.json").exists():
        raise ValueError("Run the installed studio.py from your worldbuilding directory. "
                         "From the engine checkout run python3 tools/worldbuilding/install.py.")
    private(ROOT)
    private(STATE)
    private(FORGE.parent)
    private(FORGE, stat.S_ISREG)
    return load_json(STATE / "install.json")["host"]


class ForgeFailure(Exception):
    def __init__(self, reply, code):
        self.reply = reply
        self.code = code


def run(host, args, token=None, joining=False):
    env = dict(os.environ, ELDORIA_FORGE_SOCKET=host["socket"])
    env.pop("ELDORIA_FORGE_SESSION", None)
    if token:
        env["ELDORIA_FORGE_SESSION"] = token
    result = subprocess.run([FORGE, *args], env=env, capture_output=True, text=True)
    output = result.stdout or result.stderr
    if result.returncode and ("Operation not permitted" in output or "Permission denied" in output):
        raise ValueError("Socket access denied. Check the agent sandbox and socket permissions. "
                         "Keep the existing host and private socket in place.")
    if joining:
        # Never echo unparsed join output, including failures.
        if result.returncode or not re.fullmatch(r"[0-9a-f]{48}", output.strip()):
            raise ValueError("Could not join this ElForge host. Check host availability "
                             "and reserved agent slots. Existing sessions remain intact.")
        return output.strip()
    if token:
        output = output.replace(token, "[redacted]")
    try:
        reply = json.loads(output)
    except json.JSONDecodeError:
        raise ValueError("Expected a Forge JSON reply. Check the installed binary and socket. "
                         "Inspect status before retrying any write.") from None
    if result.returncode:
        hint = {
            "conflict": "Read studio.py status [DRAFT] for owner, generation and revision before retrying.",
            "recipe": "Use studio.py find WORDS and studio.py show NAME to check accepted inputs.",
            "io": "Check ElForge and the socket. For uncertain writes, reuse the same --id and arguments.",
            "compilation": "Inspect native conversion and the affected geometry before retrying.",
        }.get(reply.get("category"))
        if hint:
            reply.setdefault("studio_hint", hint)
        raise ForgeFailure(reply, result.returncode)
    return reply


def status(host, draft=None, token=None):
    socket = Path(host["socket"])
    try:
        private(socket.parent)
        private(socket, stat.S_ISSOCK)
    except FileNotFoundError:
        raise ValueError(f"No live socket at {socket}. Open the configured ElForge host first.") from None
    args = ["live", "status", "--compact"]
    if draft is not None:
        args.append("draft=" + draft)
    reply = run(host, args, token)
    if reply.get("project") != host["project"]:
        raise ValueError("ElForge is serving another project. Verify the configured project and socket.")
    if not reply.get("source_snapshot") or not reply.get("profile") or "publication" not in reply:
        raise ValueError("The host lacks Batch 89 status. Check the ElForge and Forge builds.")
    return reply


def connect(host, slot):
    """Bind each credential to the configured endpoint and original source lineage."""
    folder = STATE / "sessions"
    path = folder / (slot + ".json")
    private(folder)
    with locked(folder):
        current = status(host)
        identity = {**host, "source": current["source_snapshot"], "profile": current["profile"]}
        pin = STATE / "identity.json"
        if pin.exists():
            if load_json(pin) != identity:
                raise ValueError("Source, profile or project changed. Use a separate workspace for a new lineage.")
        else:
            save_json(pin, identity)
        if path.exists() or path.is_symlink():
            existing = load_json(path)
            if existing["host"] != identity or not any(
                    a["agent"] == existing["name"] for a in current["agents"]):
                raise ValueError("Saved agent not found on this host. Check journal recovery. "
                                 "Use a new --agent SLOT only for a new identity.")
            return existing
        name = slot + "-" + secrets.token_hex(5)
        token = run(host, ["live", "join", name, "--token-only"], joining=True)
        joined = {"host": identity, "name": name, "token": token}
        save_json(path, joined)
        return joined


def check_output(value):
    """Capture, wait and export can otherwise truncate existing files."""
    if not isinstance(value, str) or not value:
        raise ValueError("Expected a new local output path.")
    path = Path(value)
    if path.exists() or path.is_symlink() or not path.resolve().is_relative_to(ROOT) or (
            path.resolve().is_relative_to(STATE)):
        raise ValueError("Choose a new output file inside this workspace, for example captures/view-2.png.")


def check_live(args):
    i = 0
    while i < len(args) and args[i].startswith("--"):
        if args[i] not in ("--id", "--generation", "--async"):
            raise ValueError("Use the installed endpoint. Live flags are --id, --generation, --async.")
        i += 1 if args[i] == "--async" else 2
    if i >= len(args):
        raise ValueError("Missing Forge live action.")
    action, *params = args[i:]
    if action in {"join", "serve", "stream", "prepare_release", "export-plan"}:
        raise ValueError("Studio manages sessions. Hosting and release operations stay with the operator.")
    if action in ("capture", "export", "wait") and len(params) >= 2:
        check_output(params[1])
    if action in ("project", "playtest") and "--png" in params:
        pos = params.index("--png") + 1
        if pos < len(params):
            check_output(params[pos])
    if action in ("asset", "open") and len(params) >= 2:
        fields = {}
        for item in params[2:]:
            if item.startswith("@"):
                packet = json.loads(Path(item[1:]).read_text())
                if not isinstance(packet, dict):
                    raise ValueError("Expected a Forge fields object.")
                fields.update(packet)
            elif "=" in item:
                key, value = item.split("=", 1)
                try:
                    fields[key] = json.loads(value)
                except json.JSONDecodeError:
                    fields[key] = value
        if action == "asset" and params[0] == "export":
            for field in ("output", "locations_output"):
                if field in fields:
                    check_output(fields[field])
        elif ((action == "asset" and fields.get("family") == "region")
              or (action == "open" and params[1] == "world")) and fields.get("document") is not True:
            raise ValueError("Use document=true for a new independent map. Inspect existing maps via status.")


class Studio:
    """One validated Forge session for a sequence of synchronous live calls."""

    def __init__(self, slot: str | None = None):
        self.slot = slot or os.getenv("ELDORIA_STUDIO_AGENT", "main")
        self.process = None
        self.name = ""

    def __enter__(self):
        if self.process is not None:
            raise ValueError("Studio is already open.")
        if Path.cwd() != ROOT:
            raise ValueError("Run the client from your installed worldbuilding directory.")
        if not re.fullmatch(r"[a-zA-Z0-9][a-zA-Z0-9_-]{0,35}", self.slot):
            raise ValueError("Invalid Studio slot.")
        host = installation()
        session = connect(host, self.slot)
        self.name = session["name"]
        self._token = session["token"]
        env = dict(os.environ, ELDORIA_FORGE_SOCKET=host["socket"], ELDORIA_FORGE_SESSION=self._token)
        self.process = subprocess.Popen([FORGE, "live", "stream"], stdin=subprocess.PIPE,
                                        stdout=subprocess.PIPE, text=True, env=env)
        try:
            current = self.live("status", "--compact")
            for key, field in (("source", "source_snapshot"), ("profile", "profile"), ("project", "project")):
                if session["host"][key] != current[field]:
                    raise ValueError("The active host changed during connection. Check Studio identity.")
            return self
        except BaseException:
            self.close()
            raise

    def close(self):
        process, self.process = self.process, None
        self._token = None
        if process is not None:
            with contextlib.suppress(BrokenPipeError):
                process.stdin.close()
            try:
                process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                process.terminate()
                process.wait()
            finally:
                process.stdout.close()

    def __exit__(self, *exc):
        self.close()

    def live(self, *args: str | int | Path, **fields) -> dict:
        """Pass CLI arguments, then optional JSON keyword fields. Never retries writes."""
        if self.process is None or Path.cwd() != ROOT:
            raise ValueError("Open Studio in a with block from your worldbuilding directory.")
        values = [str(arg) for arg in args]
        for key, value in fields.items():
            if not re.fullmatch(r"[a-zA-Z0-9_]+", key):
                raise ValueError("Expected a Forge field name.")
            if isinstance(value, Path):
                value = str(value)
            values.append(key + "=" + json.dumps(value, separators=(",", ":"), allow_nan=False))
        check_live(values)
        if "--async" in values:
            raise ValueError("Use studio.py live for asynchronous requests.")
        packet = json.dumps(values, separators=(",", ":"))
        if len(packet) > 4194304:
            raise ValueError("Use a batch file or an @fields.json file for a large request.")
        started = time.monotonic_ns()
        try:
            self.process.stdin.write(packet + "\n")
            self.process.stdin.flush()
            line = self.process.stdout.readline()
            if not line:
                raise BrokenPipeError("Forge closed the connection.")
            reply = json.loads(line.replace(self._token, "[redacted]"))
        except (OSError, json.JSONDecodeError) as error:
            self.close()
            raise ValueError("Forge stream interrupted. Inspect status before retrying any write.") from error
        reply.setdefault("timing_us", {})["client"] = (time.monotonic_ns() - started) // 1000
        if not reply.get("ok"):
            raise ForgeFailure(reply, 1)
        return reply

    def inspect(self, draft: str, query: str, **fields) -> dict:
        return self.live("inspect", draft, query, **fields)["result"]

    def assets(self, family: str, ids: list[int], fields: list[str] | None = None, **options) -> list:
        return self.live("project", "assets", family=family, ids=ids, fields=fields or [], **options)["result"]["items"]

    def route(self, tab: int, folder: Path, steps: list[dict]) -> dict:
        """Check walks and known blockers on a play tab already controlled by this slot."""
        if not isinstance(steps, list) or not 1 <= len(steps) <= 64:
            raise ValueError("Expected 1 to 64 route steps.")
        seen = set()
        for step in steps:
            if not isinstance(step, dict) or set(step) - {"name", "tile", "blocked"}:
                raise ValueError("Use name, tile and optional blocked in each step.")
            name, tile = step.get("name"), step.get("tile")
            if not isinstance(name, str) or not re.fullmatch(r"[a-zA-Z0-9_-]{1,60}", name) or name in seen:
                raise ValueError("Choose a unique short name for each route step.")
            seen.add(name)
            if (not isinstance(tile, list) or len(tile) != 3 or
                    not all(type(n) is int and 0 <= n < maximum for n, maximum in zip(tile, (16384, 16384, 4)))
                    or not isinstance(step.get("blocked", False), bool)):
                raise ValueError("Use absolute [x,y,plane] coordinates and a boolean blocked flag.")
        check_output(str(folder))
        folder.mkdir(mode=0o700, parents=True, exist_ok=False)
        report = {"tab": tab, "controller": self.name, "steps": [], "complete": False}
        path = folder / "route.json"

        def inspect(radius):
            reply = self.live("playtest", "inspect", tab=tab, radius=radius)
            if reply["controller"] != self.name or reply["paused"]:
                raise ValueError("Route requires an active playtest controlled by this slot.")
            return reply

        for step in steps:
            row = dict(step, passed=False)
            report["steps"].append(row)
            try:
                goal = step["tile"]
                before = inspect(0)
                start = before["player"]["tile"]
                row.update(start_tick=before["tick"], start=start, native_revision=before["native_revision"])
                if before["player"]["walk"]["awaiting_reply"] or goal[2] != start[2]:
                    raise ValueError("Wait for movement to settle and stay on the current plane.")
                now = before
                if step.get("blocked", False):
                    distance = max(abs(start[i] - goal[i]) for i in (0, 1))
                    if distance > 12:
                        raise ValueError("Move to within 12 tiles before checking a blocker.")
                    now = inspect(distance)
                    target = next((tile for tile in now["tiles"] if tile["tile"] == goal), {})
                    row["collision"] = target
                    if not target.get("loaded") or not target.get("blocked"):
                        raise ValueError("Expected a loaded, blocked tile.")
                    row["outcome"] = "blocked_tile"
                elif start != goal:
                    request = "walk-" + secrets.token_hex(10)
                    row["request_id"] = request
                    save_json(path, report)
                    self.live("--id", request, "playtest", "walk", tab=tab, x=goal[0], y=goal[1], plane=goal[2])
                    for _ in range(80):
                        self.live("playtest", "wait", tab=tab, after=now["tick"], timeout_ms=5000)
                        now = inspect(0)
                        walk = now["player"]["walk"]
                        row.update(walk=walk, end_tick=now["tick"], end=now["player"]["tile"])
                        if walk["sequence"] == before["player"]["walk"]["sequence"] or walk["awaiting_reply"]:
                            continue
                        if walk["outcome"] in ("rejected", "interrupted"):
                            raise ValueError("Walk " + walk["outcome"])
                        if row["end"] == goal and walk["outcome"] == "accepted":
                            break
                    else:
                        raise ValueError("Arrival unconfirmed after 80 observations.")
                    row["outcome"] = "arrived"
                else:
                    row["outcome"] = "already_here"
                row.update(end_tick=now["tick"], end=now["player"]["tile"])
                frame = folder / (step["name"] + ".png")
                shot = self.live("playtest", "capture", "--png", frame, tab=tab)
                row.update(image=frame.name, frame_tick=shot["frame_tick"], passed=True)
            except (ForgeFailure, ValueError, KeyError, OSError) as error:
                row["failure"] = error.reply if isinstance(error, ForgeFailure) else str(error)
                save_json(path, report)
                raise
            save_json(path, report)
        report["complete"] = True
        save_json(path, report)
        return {"report": str(path), "count": len(steps), "complete": True}

    def views(self, draft: str, folder: Path, names: list[str], preview_id: int | None = None) -> dict:
        """Render a matched set from saved cameras. Never overwrite a prior series."""
        if not 1 <= len(names) <= 32 or len(set(names)) != len(names):
            raise ValueError("Choose 1 to 32 distinct camera names.")
        check_output(str(folder))
        cameras = {}
        for name in names:
            if not re.fullmatch(r"[A-Za-z0-9_-]{1,64}", name):
                raise ValueError("Use bookmark names without paths or extensions.")
            source = ROOT / "work/cameras" / (name + ".json")
            if not source.resolve().is_relative_to(ROOT / "work/cameras") or source.is_symlink():
                raise ValueError("Expected a local camera file.")
            spec = json.loads(source.read_text())
            if not isinstance(spec, dict) or "preview_id" in spec:
                raise ValueError("Save the camera independently of a preview ID.")
            cameras[name] = spec
        folder.mkdir(mode=0o700, parents=True, exist_ok=False)
        record = {"draft": draft, "preview_id": preview_id, "views": []}
        expected = None
        for name, camera in cameras.items():
            target = folder / (name + ".png")
            fields = {"preview_id": preview_id} if preview_id is not None else {}
            # Save the exact inputs alongside each image for replay after bookmark edits.
            recipe = folder / (name + ".json")
            save_json(recipe, camera)
            reply = self.live("capture", draft, target, "@" + str(recipe), **fields)
            metadata = reply["capture"]
            key = (reply["project_revision"], metadata["revision"])
            if expected is not None and key != expected:
                raise ValueError("The scene changed during capture. Partial images retained. Use a new folder.")
            expected = key
            record["project_revision"], record["revision"] = key
            record["views"].append({"image": target.name, "camera": recipe.name, "metadata": metadata,
                                    "timing_us": reply["timing_us"]})
        report = folder / "index.json"
        save_json(report, record)
        return {"index": str(report), "count": len(names), "revision": record["revision"]}


def main(args):
    os.umask(0o077)
    slot = os.getenv("ELDORIA_STUDIO_AGENT", "main")
    if len(args) >= 2 and args[0] == "--agent":
        slot, args = args[1], args[2:]
    if not re.fullmatch(r"[a-zA-Z0-9][a-zA-Z0-9_-]{0,35}", slot):
        raise ValueError("Use a short agent slot such as terrain or props.")
    if not args or args[0] in ("--help", "-h", "help"):
        print(HELP)
        return
    host = installation()
    command, *rest = args
    if command in ("find", "show"):
        reply = run(host, ["catalogue", command, *rest])
    elif command == "status" and len(rest) <= 1:
        reply = status(host, *rest)
    elif command == "check" and not rest:
        current = status(host)
        reply = {key: current[key] for key in ("profile", "project", "source_snapshot",
                 "commit_revision", "active_documents", "max_active_documents", "publication")}
        reply["socket"] = host["socket"]
    elif command in ("connect", "start") and not rest:
        agent = connect(host, slot)
        # Authenticate a resumed session so it becomes visible in Follow.
        status(host, token=agent["token"])
        print("ElForge Follow: " + agent["name"], flush=True)
        if command == "start":
            os.chdir(ROOT)
            env = dict(os.environ, ELDORIA_STUDIO_AGENT=slot)
            env.pop("ELDORIA_FORGE_SESSION", None)
            os.execvpe("codex", ["codex"], env)
        return
    elif command == "route" and len(rest) == 3:
        steps = json.loads(Path(rest[2]).read_text())
        with Studio(slot) as client:
            reply = client.route(int(rest[0]), Path(rest[1]), steps)
    elif command == "views" and len(rest) >= 3:
        draft, folder, *names = rest
        preview = None
        if names[-1].startswith("preview_id="):
            preview = int(names.pop().split("=", 1)[1])
        with Studio(slot) as client:
            reply = client.views(draft, Path(folder), names, preview)
    elif command == "live":
        check_live(rest)
        agent = connect(host, slot)
        reply = run(host, ["live", *rest], agent["token"])
    else:
        raise ValueError(HELP)
    print(json.dumps(reply, ensure_ascii=False, separators=(",", ":")))


if __name__ == "__main__":
    try:
        main(sys.argv[1:])
    except ForgeFailure as error:
        print(json.dumps(error.reply, ensure_ascii=False))
        sys.exit(error.code)
    except (OSError, ValueError, KeyError, TypeError) as error:
        sys.exit(f"Studio: {error}")
