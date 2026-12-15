# External asset pipeline pilot

Stages an author-supplied static prop against a known Eldoria cache and verifies it with the stock asset loaders and ElClient. It accepts a triangulated OBJ/MTL package or an indexed triangle export with explicit texture bases. Both paths accept externally produced files. The tool finds the inputs from a manifest, preserves their bytes, allocates native records and uses a data-only placement. The original authoring program can remain offline during staging.

Use the [Eldoria asset production workflow](../../docs/systems/asset-production.md) for milestone intake, artistic review, release identity and handoff into a development world.

## Run from the repository root

Use a CMake build from the same checkout as the standalone bridge, which links the cache, asset and runtime libraries. Requirements are a C++20 compiler, Python 3.10 or later with Pillow, SDL3 development headers, OpenGL and a software-capable graphics driver.

```sh
tool=tools/asset_pipeline
build=/path/to/baseline-build
stock=/path/to/stock/cache
package=/path/to/asset-package
work=$(mktemp -d)
"$tool/build_bridge.sh" "$build" "$work/cache-bridge"
python3 -B "$tool/pipeline.py" fingerprint --cache "$stock"
python3 -B "$tool/pipeline.py" plan --manifest "$package/manifest.json" \
  --bridge "$work/cache-bridge" --cache "$stock"
python3 -B "$tool/pipeline.py" stage --manifest "$package/manifest.json" \
  --bridge "$work/cache-bridge" --cache "$stock" --output "$work/staged"
python3 -B "$tool/capture.py" --client "$build/bin/elclient" --baseline "$stock" \
  --stage "$work/staged" --views "$package/views.json" --output "$work/frames"
PYTHONDONTWRITEBYTECODE=1 python3 -m unittest discover -s "$tool/tests" -v
```

The fingerprint command supplies the exact base-cache must-match value for a package. Use `plan` to inspect proposed IDs, format losses and placement before copying. `stage` writes a new output directory after validation. A failed attempt keeps its partial cache private. The stock cache and alternate stage directories can coexist. Re-stage from the copied `source/manifest.json` to test independent replay. The tool copies all cache files byte for byte. The native writer validates any short final DAT sector against its owning index before extending the copy. Staging and registration use `Store::create` with `FileIdAllocationPolicy::Append`, which places the new model after the last index slot and preserves existing records and gaps. Creation defaults to `Reuse` for other callers and fills the first empty slot when one exists.

The bridge writes native archives, indexed location definitions, and location
placement streams through ArchiveWriter, LocationEncoder and DefinitionWriter,
and LocationSpawnEncoder. Python assembles the converted inputs and checks
native readback. The texture archive exchange keeps base member IDs and hashes
in order, including duplicate hashes.

## Package contract

```json
{
  "schema": 1,
  "asset": {
    "id": "field-marker",
    "label": "Field marker",
    "revision": "reference-1",
    "author": "Author or team",
    "provenance": "Original source and revision or acquisition",
    "rights": "Project retention and use terms",
    "editable_sources": ["marker.blend", "marker.png"],
    "style_brief": "style.md"
  },
  "target": {
    "format": "classic-cache-static-v1",
    "client_commit": "719d76a8e260148235e3a8e070d7e70837fe25cd",
    "cache_fingerprint": "<output of fingerprint against source cache>",
    "allowed_losses": {
      "grid_faces": 0,
      "uv_texels": 1.0,
      "accept_mesh_notices": false
    }
  },
  "geometry": {
    "format": "wavefront-triangles",
    "file": "marker.obj",
    "materials": {"marker.mtl": "marker.mtl"},
    "textures": {"marker.png": "marker.png"}
  },
  "coordinates": {
    "basis": "east-north-up",
    "front": "-y",
    "pivot": [0, 0, 0],
    "tiles_per_unit": 1
  },
  "placement": {
    "region": 12850,
    "plane": 0,
    "tile": [31, 34],
    "footprint": [1, 2],
    "turn": 1,
    "solid": false,
    "offset_tiles": [0, 0, 0]
  }
}
```

- **Source.** Every referenced file belongs to the package. The source copy retains the editable model, material and textures, style brief and exact export. An intentionally separate capture recipe can be archived with the results. The brief is free-form and selected by the artist.
- **OBJ.** Export XYZ positions, triangles, smoothing flags and optional UVs. Use `Kd` for diffuse RGB and `map_Kd` for one opaque or cutout image per material. Declare the exact `mtllib` names and texture labels from the file. UV V is interpreted upward in OBJ and converted to the native image orientation. The tool solves one affine projection per distinct face mapping. Bake UV options, n-gons and unsupported opacity first. Artistic material tints over a texture, custom normals, smoothing splits and extra MTL properties cannot be represented exactly. The report records such notices and requires an explicit acknowledgement where it detects them.
- **Indexed triangles.** Use `indexed-mesh-v1` in place of `wavefront-triangles`. The JSON has `vertices` as XYZ triples, `triangles` as `[a,b,c,packedHsl,flatFlag,textureLabel,basisIndex]`, and `mappings` as three vertex indices per affine texture basis. An untextured face uses `null` for the texture and `-1` for the basis. The supplied label resolves in `geometry.textures`. Indices are zero-based. Optional historic face-group labels are preserved with source and produce a static-target notice.
- **Coordinates.** Use `east-north-up` for default Blender XYZ and `east-up-south` for the documented Y-up OBJ convention. Declare the actual source front axis, origin and tiles per source unit. The front is descriptive and the placement turn controls rotation. The world basis, native signs and 128-unit grid follow the approved [coordinate guide](../../docs/systems/coordinate-system.md#transform-boundary-rules). Placement uses map-local X east and Y north. Offsets are east, north, up in tiles. Footprint is declared before the native turn. Turns 1 and 3 swap its dimensions.
- **Native target.** Static shape-10 placements on source plane 0, packed HSL faces and up to 64 explicit texture bases per model. The pilot accepts 64 or 128 pixel square indexed-compatible PNGs. Colour index zero is reserved for transparency. The native palette has at most 254 opaque colours. Alpha is binary; sources with partial alpha need a declared `cutout_threshold` or an already-baked cutout. Excess palette size, unsupported opacity, invalid indices, singular bases and empty assets fail preflight. Applied cutout thresholds, all dropped face indices and maximum texture-coordinate drift are recorded. Open edges and nonmanifold indexed joins are reported for artistic interpretation. The initial scope leaves rigging and inventory authoring to later target profiles.
- **Visual check.** A recipe is a JSON array of `{"name":"gameplay","camera":[0,31.51268,12],"roi":[520,160,860,540],"min_changed_pixels":2500}` entries. Camera is absolute yaw and elevation in degrees and follow distance in tiles. The ROI is a rectangle in actual viewport pixels. Prefer a region around the prop that excludes the idle player. Capture uses the stock client’s offline entry point and normal orbit events, then reads the back buffer. It verifies a repeat-stable visual difference in the specified region and preserves full frames. Place the location within reach of the stock startup camera. Visibility elsewhere requires a separate camera or travel fixture.
- **Acceptance.** `technical-report.json` covers source fingerprints, conversion, ID registration and readback. `visual-verification.json` adds framebuffer checks and the exact executable SHA. It records the declared target and actual executable fingerprint separately. Complete `artistic-review.md` from the gameplay and close frames. Use the separate artistic report to judge fit, readability and style.

## Woodcutting milestone probes

`build_woodcutting_probe.sh BUILD_DIR OUTPUT` builds a separate read-only probe. Run it with `CACHE REGION AXE_ID [AXE_ID ...]`. It lists native chop-capable scenery, named stump candidates, ready placements and existing ElForge Woodcut preset bindings. It checks inventory and equipped models, resolves all clip frames and requires changing axe geometry in male and female avatar previews. Item, location, model and sequence IDs are distinct namespaces.

`compare_locations.py --cache CACHE --bridge BRIDGE --region REGION --plane PLANE --tile X Y --ready LOCATION_ID --replacement LOCATION_ID --output OUTPUT` substitutes exactly one existing native spawn in a new disposable cache. It reports the old and new resolved footprint and blocked tile count, preserves turn and verifies the full edited location stream. Its output works with `capture.py` for a matched ready/depleted render. The fixture demonstrates static stage presentation and stock decode. Server interaction, state replication, authoritative clip timing and client stage transitions require a gameplay milestone integration run.

## Register approved static scenery in an editor workspace

Use the same bridge and pilot with a build that includes the scenery editor
publisher. The [shared scenery registry](../../content/scenery/registry.json)
records approved package identities. Keep the approved editable sources at
their retained artifact location.

```sh
tools/asset_pipeline/build_bridge.sh build "$work/cache-bridge"

# Print the digest to review when approving an immutable registry revision.
python3 -B "$tool/pipeline.py" package-digest --manifest "$package/manifest.json"

# Run once with --plan to inspect the allocation without creating a workspace
# revision. Omit it to register. --spawn is required for a new workspace.
python3 -B "$tool/pipeline.py" register --registry content/scenery/registry.json \
  --manifest "$package/manifest.json" --bridge "$work/cache-bridge" \
  --editor "$PWD/build/bin/elclient" --cache "$stock" \
  --workspace "$work/alderfall" --spawn 5214 5174

build/bin/elclient --offline --cache "$stock" --editor-workspace "$work/alderfall"
```

In Edit (F9), search for the asset's native label. Pick shape 10, place it,
save, and use F9 to play. The saved cache can also open directly through
`--offline --cache <workspace>/revision-NNNNNN/cache --spawn X Y`.

A registration manifest can replace the review `placement` object with
`scenery` containing `footprint`, `solid` and `offset_tiles`. The registration
digest covers the native definition, geometry, source files, style brief,
coordinates and target capabilities. It is independent of the test instance
and destination cache. The original `stage` command still accepts a review
placement and requires its original target cache fingerprint.

Registry revisions are immutable. The registry's `current` entry is the
preferred approved revision. Select a historical approved revision by supplying
its exact package. In the same workspace, an exact repeat validates its
installed native references and returns `already-registered`. An approved new
revision appends new native IDs and retains earlier bindings and placements.
Use the same editor workspace when continuing the same lineage.

Registration encodes the same model, texture and location payloads as the
pilot. It updates model version and CRC metadata and leaves map payloads
byte-identical. The editor adopts the private staged cache under its existing
workspace lock and publishes a native cache plus a sealed binding sidecar.
The unchanged placement and group identities and the prior spawn are carried
forward. Regular editor saves inherit the binding sidecar. Concurrent plans
can conflict and should be retried against the new head. The publisher
rejects a stale parent, invalid dependencies or different staged fingerprint
before advancing the workspace head.

To run the native registration tests, set `ELDORIA_SCENERY_BASE` to the World
005 2× cache directory, `ELDORIA_SCENERY_FIXTURE` to the retained source
package, `ELDORIA_SCENERY_BRIDGE` to the compiled bridge and
`ELDORIA_SCENERY_EDITOR` to the built ElClient, then run the unit test
discovery command above. The suite uses fresh workspaces and covers repeated
registration, a new immutable revision, invalid approval, failure after
staging, and two publishers competing for one head.
