# Organic scenery in Forge and ElForge

Open a model draft and choose **+ Organic mesh**. The same `organic` command is
available through the Forge catalogue. Choose a tree, rock cluster, leaf crown
or sweep, adjust its shape and click **Create mesh**. The model tab retains
inputs. To try another silhouette, undo creation, change the seed or profile
and create again. Existing mesh edits never silently regenerate.

The generator creates an ordinary mesh with one node and editable flat faces.
Each rock, stem, limb and canopy is a closed shell. Connected selections can
isolate a component. Geometry shares vertices across face colours, while the
different parts of a cluster overlap without welding or Boolean fusion. The
command stores the parameters in the saved recipe and draft history. Reapply
that recipe in an empty model or assign a different unique mesh name.

## Seeded presets

In an installed Studio, choose fresh draft names and request IDs. Replace
sample revisions if the draft already has edits.

```sh
python3 studio.py show model.organic
python3 studio.py live --id alder-start asset new alder family=model
python3 studio.py live --id alder-grow apply alder 0 organic kind=tree name=Alder seed=89 count=5 sides=7 variation=0.68 sink=5 'size=[126,198,113]' 'color=[0.69,0.60,0.46]' 'leaves=[0.34,0.51,0.21]'
python3 studio.py live inspect alder model_native quantize_colour=true
python3 studio.py live capture alder captures/alder-test.png style=software_preview view=orbit
```

* Coordinates use model units. 128 units span a tile. X points east, Y up,
  Z south. `base` translates every section. `sink` lowers the entire mesh by
  0–256 units for ground contact. The model does not read terrain. Check the
  actual slope, scale and footprint when placing the resulting scenery.
* `seed` is 0–2147483647. `variation` is 0–1 and adjusts jitter in the ring
  profiles, bend, reach and phase. `sides` is 5–12. Thin lateral branches
  use five sides. `color` selects a base RGB triple in [0,1]. A tree also
  accepts a `leaves` RGB triple. Inspect native colour conversion before
  committing a preset.
* For trees, `size` starts at [64,96,64] with default [126,198,113].
  `count` controls 1–9 lateral branches. The tree also has a main leader.
* For `rock`, `size` controls the main stone and `count` gives the total of
  1–9 stones. For `crown`, `size` describes a single scalloped mass. Both
  accept sizes from [32,32,32]. Each axis is limited to 2048. These dimensions
  describe the generating profile. Offsets and asymmetric tips can extend
  beyond that box. Choose scenery collision dimensions by inspection.

## Bent profiles

A sweep takes 2–64 `sections` instead of a size. In **Sweep**, set the centre
and radii of each section, appending or removing end sections as needed.

```sh
python3 studio.py live --id bough-start asset new bough family=model
python3 studio.py live --id bough-create apply bough 0 organic kind=sweep name=Bough sides=6 seed=91 variation=0.25 'sections=[[0,0,0,12,9],[8,38,4,10,6],[42,58,9,5,4]]'
```

Each section is [X,Y,Z,radiusU,radiusV]. Centre and base components must be
within ±4096. Radii range from 2 to 1024. The first radial axis starts along
model X projected onto the section plane, or model Z near a horizontal
X-aligned stem. The generator projects that axis into successive planes to
follow the tangent without resetting the ring at each section. Keep adjacent
centres at least two units apart. Spread out tight bends to avoid intersecting
profiles. The generator rejects reversals and triangles collapsed by rounding.
It does not detect every self-intersection.

## Material inspection

In the UV controls, **Fit U to selection** sets the selected projection width
to one image. The vertical sampler still repeats at the specified number of
model units per tile. This option is `fit_u=true` on `project_uv`. Select
connected faces together, then inspect the projected surface. With projection
axis Y, U follows Z and V follows X. A zero-width selection requires a
different axis.

**Native conversion** and `inspect MODEL model_native` show the conversion
diagnostics. In the response, `conversion.u_clamped_triangles` counts triangles
with at least one U outside [0,1] beyond 0.00001. `first_u_clamped_face`
identifies an editable face, or is null when none are affected. The native
sampler clamps U and repeats V. Clamping is valid but can smear the edge of
a texture even at zero reported UV drift.

`max_uv_error_texels_64` and `max_uv_error_texels_128` convert the same maximum
normalized drift to two alternative texture sizes. Use the size of the actual
image. `max_colour_error_rgb8` gives the largest absolute untextured face
channel difference on a 0–255 scale. `worst_colour_face` identifies the
editable face. These measurements describe conversion before lighting.
