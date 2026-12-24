"""Compare a built Forge catalogue with the pre-migration inventory and CLI dispatch."""

import argparse
import json
from pathlib import Path
import re
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
BASELINE = Path(__file__).with_name("catalogue_baseline.json")
NODE_FAMILIES = {
    "Root": None, "DefinitionGroup": None, "Index": "binary", "Archive": "binary",
    "File": "binary", "ArchiveFile": "binary", "Model": "model", "Animation": "frame_set",
    "Texture": "texture", "Sprite": "sprite", "SpriteFrame": "sprite", "Image": "title",
    "Font": "font", "Floor": "floor", "IdentityKit": "identity_kit", "Location": "location",
    "Npc": "npc", "Item": "item", "Sequence": "sequence", "SpotAnimation": "spot_animation",
    "Varp": "varp", "Varbit": "varbit", "Parameter": "parameter", "Message": "message",
    "MessageAnimation": "message_animation", "Widget": "widget", "Midi": "midi", "MapRegion": "region",
}
LIVE_ADDITIONS = {
    "reset_definition": ["[fields=ARRAY]", "[basis=draft|source]"],
    "take_over": ["generation", "[assignee=STRING]", "[region=INTEGER]"],
    "request_handoff": ["generation"],
    "abandon_document": [],
    "undo": [], "redo": [], "history_policy": ["policy=STRING"],
    "expand_world": ["regions=ARRAY"], "reservations": ["enabled=BOOLEAN"],
    "reserve_region": ["region=INTEGER", "assignee=STRING|null"],
}
PROJECT_ACTIONS = {
    "live deliver": ("project", ["draft", "revision", "[key=JSON...]"]),
    "live stream": ("session", []),
    "live preview_set": ("inspect", ["commit_revision", "members_file"]),
    "live preview_clear": ("session", ["preview_id"]),
    "live commit_set": ("project", ["commit_revision", "members_file"]),
    "live compensate": ("project", ["commit_revision"]),
    "live prepare_release": ("review", ["commit_revision"]),
}
ASSET_PARAMETERS = ["new|copy|import|export", "draft|-", "family=STRING", "[key=JSON...]"]
NPC_MODEL_PARAMETERS = [
    "draft", "id=INTEGER", "part=body|head", "slot=INTEGER", "model=INTEGER",
    "project_revision=INTEGER", "[scope=private|shared]", "[key=JSON...]",
]
DISABLED = {"commit", "duplicate", "publish-plan"}
# Exceptions are reviewed here so a new direct write cannot disappear in a count.
STANDALONE = {"adopt-registration": "Advances the world workspace head with a staged registration"}
PROTOCOL = {
    "diagnostics-location": "Service lookup used internally by forge diagnostics",
}
DOCUMENT_CASES = {"live " + name for name in (
    "serve", "join", "open", "batch", "apply", "inspect", "undo", "redo",
    "save_document", "discard_document", "abandon_document", "history_policy",
)}
REGION_PERMISSIONS = {"live reservations", "live reserve_region"}


def evidence(name):
    if name == "profile":
        return {"test": "CacheProfileTests.cpp, IntegrityCheckTests.cpp, cache_profile.py and cache_profiles_review.py",
                "gap": "DAT2 inventory only. Physical validation cannot establish game revision or asset codecs."}
    if name == "aliases":
        return {"test": "AliasTests.cpp and live_specialists.py", "gap": "Cache-local metadata only"}
    if name == "live reset_definition":
        return {"test": "live_project.py", "gap": None}
    if name == "diagnostics":
        return {"test": "DiagnosticsTests.cpp", "gap": "Desktop panel state is local"}
    if name == "catalogue":
        return {"test": "catalogue_coverage.py", "gap": None}
    if name == "live request_handoff":
        return {"test": "StagedRegionTests.cpp and live_map_documents.py", "gap": "Requests are transient; desktop approval requires a live editor"}
    if name == "live take_over":
        return {"test": "live_handoff.py, HandoffTests.cpp and ProjectWorldTests.cpp", "gap": None}
    if name == "live asset":
        return {"test": "live_assets.py and live_specialists.py", "gap": None}
    if name == "live gameplay":
        return {"test": "live_gameplay.py", "gap": "Runtime checks run separately on a pinned playtest"}
    if name == "live playtest":
        return {"test": "live_playtest.py", "gap": "A running hosted editor is required to drive a real player"}
    if name == "live npc_model":
        return {"test": "live_npc.py", "gap": None}
    if name == "live inspect":
        return {"test": "live_shared_documents.py, live_npc.py, live_tools.py, live_project.py and live_world_tools.py", "gap": None}
    if name in DOCUMENT_CASES:
        return {"test": "live_shared_documents.py", "gap": None}
    if name == "live project":
        return {"test": "ProjectViewTests.cpp, live_project.py, live_npc.py and live_specialists.py", "gap": "Bounded reverse references only"}
    if name in DISABLED:
        return {"test": "live_commit.py (refusal)", "gap": None}
    if name == "live deliver":
        return {"test": "live_forge.py, live_world_tools.py and live_shared_documents.py", "gap": None}
    if name in {"live stream", "live preview_set", "live preview_clear"}:
        return {"test": "live_scenes.py", "gap": "Desktop playtest requires an editor"}
    if name in PROJECT_ACTIONS:
        gap = "Publisher authorization requires separate verification" if name == "live prepare_release" else None
        return {"test": "live_commit.py", "gap": gap}
    if name == "live expand_world":
        return {"test": "ProjectWorldTests.cpp and live_shared_documents.py", "gap": None}
    if name in REGION_PERMISSIONS:
        return {"test": "live_world_tools.py, WorldAuthorityTests.cpp, live_shared_documents.py (refusals)", "gap": None}
    return {"test": None, "gap": "No behavioral test linked in this inventory"}


def compare(label, actual, expected):
    actual, expected = set(actual), set(expected)
    if actual != expected:
        raise ValueError(f"{label} unexpected {sorted(actual - expected)}, missing {sorted(expected - actual)}")


def dispatch(path, variable):
    # Literal comparisons in the current CLI and workspace dispatchers. A change
    # to table-driven dispatch must update this scan alongside the new routing.
    text = path.read_text(encoding="utf-8")
    return set(re.findall(r'\b' + variable + r'\s*[!=]=\s*"([\w-]+)"', text))


def check_routes(actions):
    cli = ROOT / "src/apps/editor/forge/cli"
    service = ROOT / "src/apps/editor/forge/live"
    live = dispatch(cli / "LiveCommands.cpp", "action")
    compare("live CLI", live, (k[5:] for k in actions if k.startswith("live ")))
    ops = set().union(*(dispatch(file, "op") for file in service.glob("*.cpp")))
    # serve starts the host and batch sends an apply request.
    compare("service and workspace", ops, (live - {"serve", "batch", "stream"}) | PROTOCOL.keys())

    main = (cli / "main.cpp").read_text(encoding="utf-8")
    root = set(re.findall(r'std::string_view\(argv\[1\]\)\s*==\s*"([\w-]+)"', main))
    compare("top-level dispatch", root, {"live", "catalogue", "diagnostics"})
    regular = root - {"live"}
    for file in cli.glob("*.cpp"):
        if file.name in {"LiveCommands.cpp", "DiagnosticsCommands.cpp"}:
            continue
        values = dispatch(file, "action")
        if file.name == "InspectionCommands.cpp":
            values -= {"regions", "tile", "path", "measure", "placements"}  # world-query arguments
        regular.update(values)
    compare("cache and standalone CLI", regular,
            {name for name in actions if not name.startswith("live ")} | STANDALONE.keys())
    compare("diagnostics views", dispatch(cli / "DiagnosticsCommands.cpp", "action"),
            {"agent", "export", "status", "summary", "report", "timeline", "errors", "performance"})


def check(data):
    base = json.loads(BASELINE.read_text(encoding="utf-8"))
    if data["format"] != "eldoria.forge.catalogue" or data["version"] != 1:
        raise ValueError("Expected a Forge v1 catalogue")
    keys = [(c["family"], c["name"]) for c in data["commands"]]
    if len(keys) != len(set(keys)):
        raise ValueError("Duplicate recipe command")
    recipes = {(f, k) for f, names in base["commands"].items() for k in names}
    recipes.update(("image", op) for op in ("pencil", "erase", "connected_fill", "select_frame"))
    compare("recipe commands", keys, recipes)
    if data["targets"] != base["targets"]:
        raise ValueError("Review target family changes")
    policies = data["live_draft_capabilities"]
    compare("draft policies", policies, data["targets"])
    for family, policy in policies.items():
        if policy != {"shared": True, "document": True}:
            raise ValueError(f"Review shared/document policy for {family}")

    fields = data["definition_fields"]
    compare("definition families", fields, base["definition_fields"])
    field_names = {}
    for family, defaults in fields.items():
        names = [k + ("[]" if isinstance(v, list) else "") for k, v in defaults.items()]
        compare(f"{family} fields", names, base["definition_fields"][family])
        field_names[family] = names

    tree = (ROOT / "src/apps/elforge/explorer/tree/CacheTreeNode.h").read_text(encoding="utf-8")
    nodes = re.search(r"enum class CacheTreeNodeType\s*\{([^}]+)\}", tree)
    if not nodes:
        raise ValueError("Cannot find the ElForge tree node enum")
    compare("ElForge nodes", re.findall(r"\w+", nodes[1]), NODE_FAMILIES)
    caps = data["asset_capabilities"]
    compare("tree capabilities", caps, set(NODE_FAMILIES.values()) - {None})
    if data["native_profile"] != "317":
        raise ValueError("Review native profile qualification")
    editable = {k for k, v in fields.items() if v} | {"model", "texture", "sprite", "region", "frame_set"}
    for key in ("edit", "create", "project_commit", "copy", "import"):
        expected = editable
        if key == "copy":
            expected = editable | {"title"}
        if key == "import":
            expected = {"model", "texture", "sprite", "region"}
        compare(key, (k for k, v in caps.items() if v[key]), expected)
    for family, info in caps.items():
        if not info["preview"] or (family not in editable and not info["limitation"]):
            raise ValueError(f"Missing preview or restriction for {family}")
        names = {"binary": [], "title": ["title_background"], "sprite": ["media_sprite", "title_sprite"]}
        compare(f"{family} inspection", info["inspect_as"], names.get(family, [family]))

    actions = data["actions"]
    expected = {k: effect for effect, names in base["actions_by_effect"].items() for k in names}
    compare("legacy direct writes", base["actions_by_effect"]["publish"], DISABLED)
    expected.update({name: "disabled" for name in DISABLED})
    expected.update({name: effect for name, (effect, _) in PROJECT_ACTIONS.items()})
    expected["profile"] = "inspect"
    if (actions["profile"]["parameters"] != ["[verify]"] or not actions["profile"].get("example")
            or not actions["profile"].get("constraints")):
        raise ValueError("Review layout inspection and verification parameters")
    expected["aliases"] = "metadata"
    expected["live project"] = "inspect"
    expected["live gameplay"] = "draft"
    expected["live playtest"] = "session"
    item_commands = actions["live gameplay"]["item_commands"]
    compare("gameplay items", item_commands, {"item.upsert", "starter.set", "npc.loot", "item.remove"})
    for name, entry in item_commands.items():
        if not entry["effect"] or entry["example"]["type"] != name:
            raise ValueError(f"Review gameplay command {name}")
    camera = actions["live capture"]["camera"]
    if not {"orbit", "explicit", "bookmark", "model_example"} <= camera.keys() or "orbit" not in camera["view"]:
        raise ValueError("Missing capture camera documentation")
    play = actions["live playtest"]["operations"]
    compare("playtest actions", play, {"list", "start", "focus", "inspect", "events", "wait", "capture", "camera",
                                       "walk", "equip", "unequip", "drop", "attack", "loot", "chop",
                                       "mine", "light", "cancel", "release", "close"})
    for name, entry in play.items():
        if (not isinstance(entry["parameters"], list) or not entry["constraints"]
                or not entry["example"].startswith("forge live playtest " + name)
                or entry["effect"] not in {"session", "inspect", "capture"}):
            raise ValueError(f"Incomplete playtest descriptor for {name}")
    expected["live asset"] = "draft"
    expected["live npc_model"] = "draft"
    expected.update({"live " + name: "draft" for name in LIVE_ADDITIONS})
    compare("action effects", ((k, v["effect"]) for k, v in actions.items()), expected.items())
    for name, value in actions.items():
        if name not in DISABLED and not value.get("example"):
            raise ValueError(f"Missing example for {name}")
        if not isinstance(value["parameters"], list) or not value["output"]:
            raise ValueError(f"Incomplete descriptor for {name}")
    for name, args in LIVE_ADDITIONS.items():
        entry = actions["live " + name]
        if entry["parameters"] != ["draft", "revision", *args] or not entry["constraints"]:
            raise ValueError(f"Review parameters or permissions for live {name}")
    generation_actions = {"live " + name for name in (
        "asset", "apply", "batch", "deliver", "reset_definition", "undo", "redo", "history_policy", "expand_world",
        "reservations", "reserve_region", "save_document", "discard_document", "abandon_document",
    )}
    compare("generation-aware writes",
            (name for name, entry in actions.items() if entry.get("generation_flag") == "--generation"),
            generation_actions)
    if not data["live_authority"]["example"] or not actions["live take_over"]["example"]:
        raise ValueError("Missing authority usage example")
    asset = actions["live asset"]
    if asset["parameters"] != ASSET_PARAMETERS or not asset["constraints"]:
        raise ValueError("Review shared asset parameters")
    compare("asset actions", asset["operations"], {"new", "copy", "import", "export"})
    for name, value in asset["operations"].items():
        if value["effect"] != ("export" if name == "export" else "draft"):
            raise ValueError(f"Review effect for asset {name}")
        if not value["parameters"] or not value["constraints"] or not value["example"]:
            raise ValueError(f"Incomplete descriptor for asset {name}")
    staged = data["staged_input"]
    formats = asset["operations"]["import"]["formats"]
    compare("staged formats", staged["format"], (f for group in formats.values() for f in group))
    if staged["decoder_version"] != 1 or staged["options"] != {} or staged["max_bytes"] != 6 * 1024 * 1024:
        raise ValueError("Review staged input version or limits")
    export = asset["operations"]["export"]
    if export["max_file_bytes"] != staged["max_bytes"] or export["max_recipe_bytes"] != 16 * 1024 * 1024:
        raise ValueError("Review asset export limits")
    link = actions["live npc_model"]
    if link["parameters"] != NPC_MODEL_PARAMETERS or not link["constraints"] or not link["example"]:
        raise ValueError("Review linked NPC model permissions or parameters")
    if data["target_details"]["new_model"]["optional"] != ["source_native"]:
        raise ValueError("Missing native copy descriptor")
    for action, query in (("live project", "asset"), ("live project", "binary"),
                          ("live project", "npc"), ("live inspect", "definition_original"),
                          ("live inspect", "model_native"),
                          ("live inspect", "geometry"), ("live inspect", "pixels"),
                          ("live inspect", "palette"), ("live inspect", "image_native"),
                          ("live inspect", "regions"), ("live inspect", "tile"),
                          ("live inspect", "path"), ("live inspect", "placements")):
        details = actions[action]["queries"][query]
        if not details["parameters"] or not details["output"] or not details["example"]:
            raise ValueError(f"Incomplete descriptor for {action} {query}")
    for name, (_, args) in PROJECT_ACTIONS.items():
        entry = actions[name]
        if entry["parameters"] != args or not entry["constraints"]:
            raise ValueError(f"Review parameters or permissions for {name}")
    for name in DISABLED:
        if actions[name].get("enabled") is not False or not actions[name]["constraints"]:
            raise ValueError(f"Direct cache write {name} must be explicitly disabled")
    check_routes(actions)
    return {
        "scope": "Catalogue membership and literal dispatch only. Test references do not assert execution.",
        "recipes": {"/".join(key): "[forge-catalogue] parser and writer" for key in sorted(keys)},
        "live_authority": data["live_authority"],
        "live_asset": asset, "staged_input": staged,
        "npc_model": link,
        "npc_inspection": actions["live project"]["queries"]["npc"],
        "tool_inspection": actions["live inspect"]["queries"],
        "model_native": actions["live inspect"]["queries"]["model_native"],
        "targets": data["targets"], "live_draft_capabilities": policies,
        "profile_inspection": actions["profile"],
        "native_profile": data["native_profile"], "tree_nodes": NODE_FAMILIES, "asset_capabilities": caps,
        "project_queries": actions["live project"]["queries"],
        "definition_fields": field_names,
        "definition_coverage": "[] denotes an array. See [definition-parity] for non-default field edits, "
                               "undo, redo, replay and native round trips on synthetic 317 records.",
        "actions": {name: {"effect": entry["effect"], **evidence(name)} for name, entry in actions.items()},
        "disabled_cache_writes": sorted(DISABLED),
        "direct_cache_writes": sorted(k for k, v in actions.items() if v["effect"] == "publish"),
        "standalone": STANDALONE, "protocol_only": PROTOCOL,
    }


def check_discovery(forge, data):
    """Search uses the local executable with no cache or workspace."""
    def catalogue(*args):
        return json.loads(subprocess.check_output([forge, "catalogue", *args], timeout=10))

    def keys(page):
        if not all(row["summary"] for row in page["matches"]):
            raise ValueError("Discovery results require summaries")
        return [row["key"] for row in page["matches"]]

    for term, key in (("river bank", "world.set_shape"), ("Taper", "model.deform"),
                      ("collision", "live.inspect.path"), ("create map", "live.asset.new"),
                      ("trees", "live.project.list"), ("ownership", "live.request_handoff")):
        if key not in keys(catalogue("find", *term.split()))[:5]:
            raise ValueError(f"Discovery missed {key} for {term}")
    page = catalogue("find", "live")
    following = catalogue("find", "live", "--offset", str(page["next_offset"]))
    if (not keys(following) or len(keys(page)) != 16 or set(keys(page)) & set(keys(following))
            or page["total"] != following["total"]):
        raise ValueError("Unexpected discovery page boundary")
    if keys(catalogue("find", "nonsensewordzzz")) or "cli.commit" in keys(catalogue("find", "commit")):
        raise ValueError("Unexpected missing or disabled command in search results")

    actions = data["actions"]
    shape = next(c for c in data["commands"] if (c["family"], c["name"]) == ("world", "set_shape"))
    for key, descriptor in (
        ("world.set_shape", shape), ("cli.catalogue", actions["catalogue"]),
        ("live.asset", actions["live asset"]), ("live.asset.new", actions["live asset"]["operations"]["new"]),
        ("live.inspect.model_native", actions["live inspect"]["queries"]["model_native"]),
        ("fields.location", data["definition_fields"]["location"]),
        ("capability.region", data["asset_capabilities"]["region"]),
    ):
        if catalogue("show", key) != descriptor:
            raise ValueError(f"Scoped descriptor {key} drifted from the full catalogue")
    if ("document=true" not in actions["live asset"]["operations"]["new"]["map_document"]
            or "value" not in shape["example"]["commands"][0]):
        raise ValueError("Missing independent map or surface example")
    for args in (("catalogue", "show", "unknown"), ("catalogue", "find"),
                 ("catalogue", "find", "river", "--offset", "-1"), ("live", "status", "--compact", "draft=")):
        run = subprocess.run([forge, *args], capture_output=True, timeout=10)
        if run.returncode == 0 or json.loads(run.stderr).get("category") != "recipe":
            raise ValueError(f"Expected a local recipe error for {args}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("forge", type=Path)
    parser.add_argument("--report", type=Path, help="write the checked JSON inventory")
    args = parser.parse_args()
    data = json.loads(subprocess.check_output([str(args.forge.resolve()), "catalogue"], timeout=30))
    report = check(data)
    check_discovery(str(args.forge.resolve()), data)
    if args.report:
        args.report.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    print(f"Checked {len(report['recipes'])} recipe keys, {len(report['actions'])} actions, "
          f"{sum(map(len, report['definition_fields'].values()))} definition fields")


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, TypeError, KeyError, subprocess.SubprocessError) as exc:
        sys.exit(f"Forge catalogue inventory failed: {exc}")
