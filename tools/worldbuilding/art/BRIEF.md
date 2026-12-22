# Birch Bend · Woodland approach

Use this brief when the owner requests the study. Begin with the Studio AGENTS.md. This trial concentrates on terrain and silhouettes. Keep the result editable and observe the project's agreed commit policy. Leave gameplay and the original cache alone.

## What should read in one view?

A traveler enters under dark boughs, sees a tilted shelter framed by rock, then reaches a bright clearing. Aim for the strong silhouettes, economical color groups and lively asymmetry of modern old-school fantasy art. Make an original place. Design the route before decorating its edges.

## Work in passes

1. **Look first.** Run `python3 art/board.py find forest` and check prior decisions. Look at two relevant authorized images and one representative environment capture if available. Record one proportion, one spacing choice and one palette relationship worth trying. If evidence is missing, flag your assumptions.
2. **Shape the route.** Work in a 24 × 24 patch on an independent map with an untouched outer margin. Place an off-center shoulder, a depression and a winding trail. Look at the path from the start and from the clearing. Keep sight lines open to the shelter.
3. **Compare edges.** Capture the whole-tile version. Undo only your own paint, verify a clean overlay, then use contour.py on a copy of the example adapted to your chosen area and floor. Match the original view. Keep the version that best conveys a walked path. Inspect real surfaces, collision and seam walkability.
4. **Model two alternatives.** Try a lean-to with angled posts and a deeper shelter under a flared roof. Give each a visible underside and uneven eaves. Leave air between supports. Spend triangles on the ridge, overhang and dominant silhouette. Keep broad planes readable. Check exterior winding, scale and ground contact before adding texture.
5. **Dress the scene.** Use loft.py to explore tapered silhouettes. Cluster trees by slope and soil. Vary gaps, sizes and dominant direction. Let exposed rocks emerge in groups. Keep one side of the trail quiet. Compare at normal follow distance before close-up shots.
6. **Inspect and improve.** Open actual captures from two approaches and overhead. Verify that the focal point reads without labels and that the terrain transitions hold up at the intended scale. Revise one weak area, then render the same camera. Preserve both versions with board.py add and --variant. Record the reason for each decision with review. Check native validation, conversion loss and paths independently.

Save the editable recipes, seeds and captures under a fresh study folder. Report matched before/after views, draft names and revisions, the active profile, verified routes and what remains untested. Distinguish isolated model previews from scenery placed in the world. If the tool cannot show a dependency before commit, follow the agreed commit policy and report the limitation.
