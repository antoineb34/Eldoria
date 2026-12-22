# Worldbuilding art tools

Start in the external Studio folder. These tools need Python 3.10+ on Linux and no cache or network access. They create ordinary files. Forge still owns live authoring, validation, history, commits and release. See [the woodland brief](BRIEF.md) for a first art exercise.

## Keep a visual reference library

```sh
python3 art/board.py build
xdg-open work/board.html
python3 art/board.py find terrain
python3 art/board.py show fir
```

Click any image for its full view, camera, attribution, asset key, recipe and review history. Choose **Compare** on two images or **View pair** on a variant. Different camera labels are flagged. Matching labels do not guarantee matching pixels. Compare the same viewport, lighting, explicit camera and scene scale. A preview auto-fitted to bounds can hide size differences.

Run the following with an actual PNG capture. Use a fresh name for every capture. Record the profile, asset ID or draft revision and source. For an external reference, record permission and the allowed purpose. The tool copies the image into your private library. The recipe is a workspace-relative path, so keep the original recipe and inputs.

```sh
python3 art/board.py add captures/fir-r2.png \
  --title 'Alder Run fir' --source 'Original Eldoria study' \
  --tags forest,fir,shore --variant fir --asset '317 draft:alder-fir r2' \
  --camera 'W approach, 12 tiles, Classic, 960x540' \
  --recipe work/pines/fir.forge.json \
  --notes 'Layer gaps read at normal scale. Check the trunk on the ridge.'
```

Use the returned ID in place of REF_ID. Save design choices and what to try next. Only mark approved when the art decision is actually made. Board status does not validate an asset, grant rights, commit or publish.

```sh
python3 art/board.py review REF_ID --status revision --notes 'Shorten the lowest tier.'
python3 art/board.py find fir --status revision --limit 10 --offset 0
```

Every add or review refreshes work/board.html. Reload it to see changes. The page displays local files from references/board/images/ and needs that folder to stay with it. It does not send anything over the network. Tags, camera notes, variants, sources and review entries live in references/board/index.json. Keep that folder private and back it up with work/, recipes/ and captures/. Do not include secrets in titles, notes or screenshots. PNG, JPEG and WebP up to 32 MiB are accepted by signature. The browser handles decoding and thumbnail display. If the page was lost or a write failed, inspect the index using find, then run build again. The page is generated, so put personal notes in the index via review.

## Fit native surface contours

```sh
python3 art/contour.py art/examples/footpath.json work/path-01
python3 art/contour.py art/examples/bank.json work/bank-01
xdg-open work/path-01/preview.html
```

Treat the example coordinates and IDs as synthetic. Copy the chosen JSON into work/ and change it for the intended draft. Use a fresh output directory per run. The area uses absolute east, north, width, height and source plane. Points are **relative to its southwest corner** in tiles. Path points include half-width. Polygon points are pairs without a repeated closing point. The overlay uses a zero-based floor ID. Confirm its availability and actual appearance first.

The fitter tests 8 × 8 subpoints per tile against the 12 stored overlay shapes and their rotations. It reduces edge mismatch between neighboring tiles and emits ordinary north-up Forge selections named maplab_*. The atlas in preview.html shows coverage. Fine features can still break up. Review the visual result after applying it. Limit a study to 128 × 128 tiles and 64 control points. Profile-specific shape boundaries follow 317 TerrainShape.cpp.

**Use a fresh overlay with zero shape and rotation and an existing underlay.** Rotations are relative. The batch leaves other tiles untouched, does not erase earlier overlays, and does not grade or set collision. Check summary.json against the map claims, inspect batch.json, then apply once as an undoable transaction. Replace MAP and REV with the intended draft and observed edit revision.

```sh
python3 studio.py live batch MAP REV work/path-01/batch.json
python3 studio.py live inspect MAP validate
```

Undo that exact revision before retrying on the same tiles. Check playable routes and protected areas separately. A path drawn on an overlay does not guarantee access.

## Create original cross-section models

```sh
python3 art/loft.py work/pines --seed 89
python3 studio.py live asset import UNIQUE family=model file=work/pines/fir.obj
python3 studio.py live batch UNIQUE REV work/pines/fir.paint.json
python3 studio.py live inspect UNIQUE model_native quantize_colour=true
```

Replace UNIQUE and REV with your new model draft name and the revision returned by import. The outcrop uses equivalent filenames. Both models have integral, flat-shaded, named closed parts with clockwise visible faces. Some other OBJ viewers show the reverse. X points east, Y up, Z south and 128 model units span a tile. The bases extend below ground to avoid small gaps. Check overlap, slopes and footprint in the actual scene. Review color conversion loss. The corresponding *.forge.json file is a standalone recipe, not the array expected by live batch. Keep the OBJ beside it.

The board starts with two original compiled 317 software previews from seed 89 and two coverage diagrams of the supplied trail. No source game imagery is included. Use these as examples of technique, not as approved visual targets. To try new profiles, copy loft.py under work/ before editing. Changes to the installed art/ files block safe upgrades.

Run `python3 -B art/test_art.py` to check the reference library, terrain fitting and 128 seeds per model. Native validation and gameplay-camera approval remain separate.
