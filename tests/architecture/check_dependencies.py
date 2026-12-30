#!/usr/bin/env python3
"""Check compiled source imports and configured engine target link paths."""

import collections
import json
from pathlib import Path
import re
import shlex
import sys

DIRECT = {
    # Optional, dependency-free timing hooks. The collector remains in Forge.
    "diagnostics": set(),
    "binary": set(),
    "math": set(),
    "storage": {"diagnostics", "binary", "math"},
    "assets": {"diagnostics", "storage", "binary", "math"},
    "world": {"diagnostics", "assets", "binary", "math"},
    # Shared value types and readers have no access to live game or application state.
    "rules": {"world"},
    "manifest": {"rules", "world"},
    "platform": {"math"},
    "platform-ui": {"platform"},
    "render": {"math", "platform"},
    "render-ui": {"render", "platform", "platform-ui"},
    "graphics": {"diagnostics", "assets", "world", "render", "binary", "math"},
    "forge": {"rules", "manifest", "diagnostics", "assets", "graphics", "world", "render", "storage", "binary", "math"},
    "audio": {"assets", "binary", "math"},
    "game": {"rules", "world", "assets", "binary", "math"},
    "app-content": {"manifest", "world", "assets"},
    "protocol": {"binary"},
    "network": {"protocol", "binary"},
    "gameplay-session": {"world"},
    "runtime": {"gameplay-session", "platform", "render", "assets", "graphics", "world", "math"},
    "runtime-network": {"gameplay-session", "network", "protocol", "world"},
    "runtime-offline": {"gameplay-session", "world"},
    "client": {"render", "platform-ui", "runtime", "runtime-network", "platform", "assets"},
    "editor": {"render-ui", "platform-ui", "runtime", "runtime-offline", "platform", "render", "assets", "world", "forge"},
    "elclient": {
        "platform-ui", "app-content", "platform", "render", "assets",
        "graphics", "world", "network", "protocol",
        "math", "diagnostics", "binary", "storage", "audio",
    },
    # The editor owns the two endpoints of a private playtest.
    "elforge": {
        "platform-ui", "elserver", "elclient", "app-content", "forge", "platform",
        "render", "assets", "graphics", "world",
        "audio", "math", "diagnostics", "binary", "storage",
        "network", "protocol",
    },
    "elserver": {
        "manifest", "app-content", "network", "game", "assets",
        "world", "protocol", "binary", "math", "storage",
        "diagnostics",
    },
}
ALIASES = {
    "Eldoria::RenderCore": "eldoria_render_core",
    "Eldoria::RenderUI": "eldoria_render_ui",
    "Eldoria::PlatformUI": "eldoria_platform_ui",
    "Eldoria::RuntimeNetwork": "eldoria_runtime_network",
    "Eldoria::RuntimeOffline": "eldoria_runtime_offline",
}
TOKEN = re.compile(r"[\w]+(?:::[\w]+)*")
DIRECTIVES = re.compile(
    r'^[ \t]*#[ \t]*include[ \t]*(?:"(?P<quoted>[^"\n]+)"|<(?P<angled>[^>\n]+)>)'
    r'|//[^\n]*|/\*.*?\*/'
    r'|R"(?P<delimiter>[^ ()\\\t\n]{0,16})\(.*?\)(?P=delimiter)"'
    r'|"(?:\\.|[^"\\])*"|\'(?:\\.|[^\'\\])*\'',
    re.M | re.S,
)

def lower_layers(source):
    layers = set(DIRECT.get(source, set()))
    for dependency in DIRECT.get(source, set()):
        layers.update(lower_layers(dependency))
    return layers


TRANSITIVE = {owner: lower_layers(owner) for owner in DIRECT}


def forbidden(source, dependency, allowed):
    return source not in {"apps", dependency} and dependency not in allowed.get(source, set())


def layer(file, root):
    if not file.is_relative_to(root):
        return None
    parts = file.relative_to(root).parts
    if parts[:3] == ("src", "render", "ui") or parts[:5] == ("src", "render", "backend", "opengl", "ui"):
        return "render-ui"
    if parts[:3] == ("src", "platform", "ui"):
        return "platform-ui"
    if parts[:3] == ("src", "runtime", "session"):
        return {
            "GameplaySession": "gameplay-session",
            "NetworkSession": "runtime-network",
            "OfflineSession": "runtime-offline",
        }.get(file.stem, "runtime")
    if parts[:4] == ("src", "apps", "editor", "forge"):
        return "forge"
    if parts[:3] == ("src", "apps", "content"):
        return "app-content"

    if len(parts) >= 4 and parts[:2] == ("src", "apps"):
        if parts[2] in {"client", "editor", "elclient", "elforge", "elserver"}:
            return parts[2]
    return parts[1] if len(parts) >= 3 and parts[0] == "src" else None


def link_violations(graph):
    records = [row.split("\t", 2) for row in graph.read_text().splitlines()]
    modules = {target: owner for target, owner, _ in records}
    edges = {}
    for target, _, links in records:
        dependencies = set()
        for token in TOKEN.findall(links):
            candidate = ALIASES.get(token, token)
            if candidate.startswith("Eldoria::"):
                candidate = "eldoria_" + candidate.removeprefix("Eldoria::").lower()
            if candidate in modules:
                dependencies.add(candidate)
        edges[target] = sorted(dependencies)

    issues = set()
    for target, owner in modules.items():
        queue = collections.deque([(target,)])
        visited = {target}
        while queue:
            path = queue.popleft()
            for dependency in edges[path[-1]]:
                if dependency in visited:
                    continue
                visited.add(dependency)
                connection = (*path, dependency)
                if forbidden(owner, modules[dependency], DIRECT if len(connection) == 2 else TRANSITIVE):
                    issues.add("forbidden link " + " -> ".join(connection))
                queue.append(connection)
    return issues, len(modules)


def include_paths(command):
    args = iter(command.get("arguments") or shlex.split(command["command"]))
    paths = {flag: [] for flag in ("-iquote", "-I", "-isystem", "-idirafter")}
    for arg in args:
        for flag, destinations in paths.items():
            if arg.startswith(flag):
                value = arg[len(flag):] or next(args)
                destinations.append((Path(command["directory"]) / value).resolve())
                break
    return tuple(paths["-iquote"]), tuple(paths["-I"] + paths["-isystem"] + paths["-idirafter"])


def include_violations(commands, root):
    parsed = {}
    issues = set()
    visited = set()
    inspected = set()

    def imports(path):
        if path not in parsed:
            source = path.read_text(encoding="utf-8")
            parsed[path] = [
                (match["quoted"] or match["angled"], match["quoted"] is not None,
                 source.count("\n", 0, match.start()) + 1)
                for match in DIRECTIVES.finditer(source) if match["quoted"] or match["angled"]
            ]
        return parsed[path]

    def check(path, origin, paths, chain):
        key = (path, origin, paths)
        if key in visited:
            return
        visited.add(key)
        inspected.add(path)
        current = layer(path, root)
        quote_paths, ordinary_paths = paths
        for name, quoted, number in imports(path):
            search_paths = (path.parent, *quote_paths, *ordinary_paths) if quoted else ordinary_paths
            found = next((folder / name for folder in search_paths if (folder / name).is_file()), None)
            if not found:
                continue
            found = found.resolve()
            dependency = layer(found, root)
            if dependency is None:
                continue
            edge = f"{path.relative_to(root)}:{number} -> {found.relative_to(root)}"
            parts = found.relative_to(root).parts
            if (origin in {"runtime", "client", "editor"} and
                    parts[:2] == ("src", "render") and parts[2] == "backend"):
                issues.add(f"{origin} must use the public renderer API: " + edge)
            elif forbidden(current, dependency, DIRECT):
                issues.add("forbidden include " + edge)
            elif forbidden(origin, dependency, TRANSITIVE):
                issues.add(f"transitive forbidden include from {origin}: " + " -> ".join((*chain, edge)))
            else:
                check(found, origin, paths, (*chain, edge))

    for command in commands:
        source = (Path(command["directory"]) / command["file"]).resolve()
        owner = layer(source, root)
        if owner is not None:
            check(source, owner, include_paths(command), ())
    return issues, len(inspected)


def main():
    root, compile_commands, graph = (Path(arg).resolve() for arg in sys.argv[1:])
    links, targets = link_violations(graph)
    includes, sources = include_violations(json.loads(compile_commands.read_text()), root)
    for issue in sorted(links | includes):
        print(issue, file=sys.stderr)
    if not sources or not targets:
        print("Architecture check had no engine inputs", file=sys.stderr)
        return 1
    print(f"Checked {targets} configured engine targets and {sources} compiled source/header files")
    return bool(links or includes)


if __name__ == "__main__":
    sys.exit(main())
