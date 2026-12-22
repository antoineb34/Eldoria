#!/usr/bin/env python3
"""Gate ElForge input changes on a reviewed inventory.

Run with --forge /path/to/forge to check catalogue membership as well.
When a control changes, assign it to a stable operation in the adjacent
registry. Record the limitation of every partial, gap or unknown group in
ui_action_limits.json. Never regenerate the registry from the source under test.
"""

import argparse
from collections import Counter
from dataclasses import dataclass
import json
from pathlib import Path
import re
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
UI = ROOT / "src/apps/elforge"
REGISTRY = Path(__file__).with_name("ui_action_inventory.txt")
LIMITS = Path(__file__).with_name("ui_action_limits.json")

# Tokenize just enough C++ to skip comments and strings and read a call's first
# argument across lines, including nested calls. Never use line numbers for IDs.
TOKEN = re.compile(r"""//[^\n]*|/\*.*?\*/|R"(\w*)\(.*?\)\1"|
    "(?:\\.|[^"\\])*"|'(?:\\.|[^'\\])*'|\w+|::|\S""", re.S | re.X)
WIDGET = re.compile(
    r"(?:\w*Button\w*|MenuItem|Selectable|Checkbox\w*|Combo|ListBox|"
    r"Begin(?:Combo|Menu|TabItem|Popup\w*|DragDropSource|ListBox)|(?:Accept|Set)DragDropPayload|"
    r"Drag(?:Float|Int|Scalar)\w*|(?:Input|Slider|VSlider)(?:Float|Int|Double|Text|Scalar)\w*|"
    r"Color(?:Edit|Picker)\w*|(?:SetNextItem)?Shortcut|TextLink\w*|IsKey\w*|IsMouse\w*|"
    r"IsItem(?:Clicked|Hovered|Active|Activated|Deactivated\w*)|GetMouseDragDelta|"
    r"CollapsingHeader|TreeNode\w*)"
)
# Also scan the named inputs to actions whose underlying widgets use a
# variable label. New helper implementations still trip their raw widget.
HELPER = re.compile(
    r"(?:\w+Button|nativeIdPicker|tool|item|toggle|mode|add|editRow|controlRow|"
    r"studioAnimationPicker|studioModelPicker|textField|integerField|optionalField|imageCanvas)"
)
INPUT_TOKEN = re.compile(
    r"(?:SDLK_\w+|SDL_(?:EVENT|BUTTON|SCANCODE|KMOD)_\w+|ImGui(?:Key|Mod)_\w+|"
    r"Key(?:Ctrl|Shift|Alt|Super)|MouseWheelH?|MouseDelta)"
)


def first_argument(tokens, start):
    depth = 0
    values = []
    for i in range(start, len(tokens)):
        value = tokens[i]
        if depth == 0 and value in (",", ")"):
            break
        depth += int(value in ("(", "[", "{")) - int(value in (")", "]", "}"))
        values.append(value)
    return "".join(values)


def scan(text):
    tokens = [m[0] for m in TOKEN.finditer(text) if not m[0].startswith(("//", "/*"))]
    has_add_helper = False
    for i, key in enumerate(tokens):
        if key == "add" and i and tokens[i - 1] == "auto" and tokens[i + 1:i + 3] == ["=", "["]:
            has_add_helper = True
        if INPUT_TOKEN.fullmatch(key) and key != "SDL_SCANCODE_COUNT":
            # IsKeyPressed(ImGuiKey_X) is one marker. Named keys passed to
            # toolbar helpers or motion bindings need their own marker.
            if not (i >= 2 and tokens[i - 1] == "(" and tokens[i - 2].startswith("IsKey")):
                yield key
        # CacheExplorer's primitive menu is populated from label/enum pairs.
        if key.startswith('"') and tokens[i + 1:i + 4] == [",", "P", "::"]:
            yield "primitive:" + key[1:-1].replace(" ", "_")
        if i + 1 == len(tokens) or tokens[i + 1] != "(":
            continue
        if WIDGET.fullmatch(key) and i >= 2 and tokens[i - 2:i] == ["ImGui", "::"]:
            arg = first_argument(tokens, i + 2)
        elif HELPER.fullmatch(key):
            # ModelViewPanel collects icon actions with add(). Other uses
            # (e.g. binary layout construction) do not create controls.
            if key == "add" and not has_add_helper:
                continue
            arg = first_argument(tokens, i + 2)
            if not arg.startswith('"') and (not key.endswith("Button") or arg.startswith("const")):
                continue
        else:
            continue
        if arg:
            label = arg[1:-1] if arg.startswith('"') and arg.count('"') == 2 else "$" + arg
            yield key + ":" + label.replace(" ", "_")
        else:
            yield key


def discover():
    result = {}
    for path in sorted(UI.rglob("*")):
        if path.suffix in {".h", ".hpp", ".hh", ".cpp", ".cc", ".cxx", ".inl"}:
            counts = Counter(scan(path.read_text(encoding="utf-8")))
            if counts:
                result[path.relative_to(UI).as_posix()] = counts
    return result


def check_detector():
    # Exercise positive and negative examples even when no current file uses
    # a particular kind of input API.
    sample = r'''
        // ImGui::Button("Ignored");
        /* SDL_EVENT_KEY_DOWN */ auto text = R"tag(ImGui::MenuItem("Ignored"))tag";
        ImGui::Button("Copy"); ImGui::
            Button("Copy", size);
        ImGui::BeginPopupContextItem("Options"); ImGui::MenuItem(label(a,b));
        ui::iconButton("Reset",icon);
        ImGui::IsKeyPressed(ImGuiKey_X, false); ImGui::Shortcut(binding);
        ImGui::IsMouseDragging(ImGuiMouseButton_Left);
        ImGui::AcceptDragDropPayload("Mesh");
        if (event.key.key == SDLK_F7) apply();
    '''
    expected = Counter([
        "Button:Copy", "Button:Copy", "BeginPopupContextItem:Options", "MenuItem:$label(a,b)",
        "iconButton:Reset", "IsKeyPressed:$ImGuiKey_X", "Shortcut:$binding",
        "IsMouseDragging:$ImGuiMouseButton_Left", "AcceptDragDropPayload:Mesh", "SDLK_F7",
    ])
    if Counter(scan(sample)) != expected:
        raise ValueError("Input detector failed its sample. Check the scanner before reviewing changes.")


STATUS = {
    "mapped": "A direct candidate exists. Behavioral equivalence still needs tests.",
    "partial": "Related route only. Some inputs, contexts or effects need review.",
    "gap": "No equivalent identified on the current agent surface.",
    "unknown": "Unresolved binding or dynamic action that needs manual review.",
    "local": "Presentation, navigation or other UI plumbing.",
    "policy": "Human decision to publish a cache. This classification does not enforce access.",
}


@dataclass(frozen=True)
class Operation:
    source: str
    name: str
    status: str
    routes: tuple
    markers: Counter


def read_registry(path):
    operations = []
    ids = set()
    source = None
    for number, line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
        if not line or line.startswith("#"):
            continue
        if line.startswith("[") and line.endswith("]"):
            source = line[1:-1]
            continue
        location = f"{path.name}:{number}"
        fields, _, markers = line.partition(" | ")
        if not source or len(fields.split()) != 3 or not markers.strip():
            raise ValueError(f"{location} expected operation, status, routes and input markers")
        name, status, route_field = fields.split()
        if name in ids or not re.fullmatch(r"[a-z][a-z0-9-]*\.[a-z][a-z0-9-]*", name):
            raise ValueError(f"{location} invalid or duplicate ID {name}")
        ids.add(name)
        routes = () if route_field == "-" else tuple(route_field.split(","))
        if status not in STATUS or bool(routes) != (status in {"mapped", "partial"}):
            raise ValueError(f"{location} invalid status or missing/unexpected routes for {name}")
        for route in routes:
            if not re.fullmatch(r"(?:target\.)?[a-z_]+\.[a-z0-9_-]+", route):
                raise ValueError(f"{location} invalid route {route}")
        counts = Counter()
        for token in markers.split():
            key, _, count = token.rpartition("~")
            key, count = (key, int(count)) if key and count.isdigit() else (token, 1)
            if key in counts or count < 1:
                raise ValueError(f"{location} duplicate or invalid marker {token}")
            counts[key] = count
        operations.append(Operation(source, name, status, routes, counts))
    if not operations:
        raise ValueError("Empty UI action inventory")
    return operations


def read_limits(operations, path=LIMITS):
    """Require exactly one explanation for each unresolved operation."""
    def unique_entries(pairs):
        result = {}
        for key, value in pairs:
            if key in result:
                raise ValueError(f"{path.name} duplicate operation ID {key}")
            result[key] = value
        return result

    limits = json.loads(path.read_text(encoding="utf-8"), object_pairs_hook=unique_entries)
    if not isinstance(limits, dict):
        raise ValueError(f"{path.name} expected an object keyed by operation ID")
    expected = {op.name for op in operations if op.status in {"partial", "gap", "unknown"}}
    missing = sorted(expected - limits.keys())
    stale = sorted(limits.keys() - expected)
    if missing or stale:
        raise ValueError(f"{path.name} missing explanations {missing}, stale explanations {stale}")
    for name, reason in limits.items():
        if not isinstance(reason, str) or not reason.strip() or len(reason.splitlines()) != 1:
            raise ValueError(f"{path.name} expected a single line of text for {name}")
    return limits


def check_sources(operations, found):
    expected = {}
    for op in operations:
        counts = expected.setdefault(op.source, Counter())
        repeated = counts.keys() & op.markers.keys()
        if repeated:
            raise ValueError(f"{op.source} duplicate assignment of {sorted(repeated)}")
        counts.update(op.markers)
    errors = []
    for source in sorted(found.keys() | expected.keys()):
        actual = found.get(source, Counter())
        known = expected.get(source, Counter())
        for reason, diff in (("unregistered", actual - known), ("stale", known - actual)):
            for key, count in diff.items():
                errors.append(f"{source} {reason} {key} ({count} occurrence(s))")
    if errors:
        raise ValueError("\n".join(errors + [f"Review and update {REGISTRY.name} for these controls."]))


def catalogue_routes(data):
    if (not isinstance(data, dict) or data.get("format") != "eldoria.forge.catalogue"
            or data.get("version") != 1 or not isinstance(data.get("commands"), list)
            or not isinstance(data.get("targets"), dict) or not isinstance(data.get("actions"), dict)):
        raise ValueError("Expected a Forge v1 catalogue with commands, targets and actions")
    routes = set()
    for command in data["commands"]:
        family, name = command["family"], command["name"]
        if not isinstance(family, str) or not isinstance(name, str):
            raise ValueError("Expected string command family and name")
        # The definition command already includes its family prefix.
        routes.add(name if family == "definition" and name == "definition.set" else f"{family}.{name}")
    for family, kinds in data["targets"].items():
        if not isinstance(kinds, list):
            raise ValueError(f"Invalid targets for {family}")
        routes.update(f"target.{family}.{kind}" for kind in kinds)
    for action in data["actions"]:
        routes.add(action.replace(" ", ".") if action.startswith("live ") else "cli." + action)
    return routes


def report(operations, checked, limits=None):
    if limits is None:
        limits = read_limits(operations)
    by_status = Counter(op.status for op in operations)
    files = len({op.source for op in operations})
    occurrences = sum(sum(op.markers.values()) for op in operations)
    route_count = len({route for op in operations for route in op.routes})
    lines = [
        "# ElForge UI action inventory", "",
        f"The source scan matched {occurrences} input markers across {files} files "
        f"to {len(operations)} operation groups.",
        (f"All {route_count} distinct route names were found in the supplied Forge catalogue."
         if checked else "**Catalogue membership was not checked.**"), "",
        "## Scope", "",
        "This static check scans ElForge C++ for ImGui controls, menus, keyboard and pointer "
        "input, drag and drop, SDL events and selected helper calls. Several markers may "
        "participate in one operation. Counts include repeated markers and input modifiers. "
        "A dynamic menu may expose multiple commands through a single marker.", "",
        "Handler changes behind the same control, generated bindings, new wrapper conventions "
        "and runtime behavior require separate review. The scan cannot measure functional parity.", "",
        "The checked-in registry at `tests/elforge/ui_action_inventory.txt` lists the exact "
        "markers relative to `src/apps/elforge`. A `~N` suffix counts repeats within a file. "
        "`tests/elforge/ui_action_limits.json` explains each partial, gap or unknown group.", "",
        "| Disposition | Groups | Meaning |", "|---|---:|---|",
    ]
    lines.extend(f"| {status} | {by_status[status]} | {meaning} |" for status, meaning in STATUS.items())
    for status, heading in (("gap", "Known gaps"), ("unknown", "Awaiting classification")):
        names = [f"`{op.name}`" for op in operations if op.status == status]
        if names:
            lines.extend(["", "## " + heading, "", ", ".join(names)])
    lines.extend([
        "", "## Bindings", "",
        "The `cli` and `live` prefixes refer to Forge actions. A `target` prefix identifies "
        "a target family and kind. Other routes identify recipe commands by family and name.",
    ])
    previous = None
    for op in operations:
        if op.source != previous:
            lines.extend(["", f"### `{op.source}`", "",
                          "| Operation | Disposition | Route candidates | Markers | Limitation |",
                          "|---|---|---|---:|---|"])
            previous = op.source
        routes = ", ".join(f"`{route}`" for route in op.routes) or "—"
        reason = limits.get(op.name, "—").replace("|", "&#124;")
        lines.append(f"| `{op.name}` | {op.status} | {routes} | {sum(op.markers.values())} | {reason} |")
    return "\n".join(lines) + "\n"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    source = parser.add_mutually_exclusive_group()
    source.add_argument("--catalogue", type=Path, help="check routes against Forge catalogue JSON")
    source.add_argument("--forge", type=Path, help="run this Forge binary to get the catalogue")
    parser.add_argument("--report", type=Path, help="write the Markdown inventory on success")
    args = parser.parse_args()
    check_detector()
    operations = read_registry(REGISTRY)
    limits = read_limits(operations)
    check_sources(operations, discover())
    checked = args.forge is not None or args.catalogue is not None
    if checked:
        if args.forge:
            data = subprocess.check_output([str(args.forge.resolve()), "catalogue"], timeout=30)
        else:
            data = args.catalogue.read_bytes()
        known = catalogue_routes(json.loads(data))
        missing = sorted({route for op in operations for route in op.routes} - known)
        if missing:
            raise ValueError("Missing from Forge catalogue: " + ", ".join(missing))
    if args.report:
        args.report.write_text(report(operations, checked, limits), encoding="utf-8")
    counts = Counter(op.status for op in operations)
    print(f"ElForge inventory: {len(operations)} operation groups, "
          + ", ".join(f"{counts[k]} {k}" for k in STATUS)
          + (". Catalogue names checked." if checked else ". Catalogue names unchecked."))


if __name__ == "__main__":
    try:
        main()
    except (ValueError, OSError, KeyError, TypeError, subprocess.SubprocessError) as exc:
        sys.exit(f"ElForge UI inventory failed: {exc}")
