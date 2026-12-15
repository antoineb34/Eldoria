# Private consolidation review

Run from your checkout with `ELDORIA_REVIEW_FIXTURES` set to the absolute path of the private fixture directory. Set `ELDORIA_REVIEW_BUILD` to your CMake build directory for current binaries. Leaving it unset uses the manifest-verified stock binaries. Both selections use the verified cache fixture. Use a local X11 display and isolated loopback. The default, melee and skilling selections remain available as controls. Disposable workspaces and recorded sessions go to the checkout's `exports/consolidation-sessions` unless `ELDORIA_REVIEW_OUTPUT` specifies another directory. See [developer setup](../../../docs/development-setup.md) for dependencies and a clean build.

```bash
tools/review/consolidation/run.sh --verify
export ELDORIA_REVIEW_BUILD=build
tools/review/consolidation/run.sh software offline
tools/review/consolidation/run.sh software edit
tools/review/consolidation/run.sh software pair combined
tools/review/consolidation/run.sh software elforge
tools/review/consolidation/run.sh hardware offline --dry-run
tools/review/consolidation/run.sh hardware pair --dry-run
```

Offline opens World’s `revision-000011` at the recorded spawn without creating an editor workspace. Edit opens `revision-000018` from a new disposable workspace. Its source is the same World lineage with seven additional registered scenery packages. The registrations add native definitions without placing them. ElForge receives a fresh copy of the World revision and opens its native cache. Hardware context testing follows the separate maintenance procedure.

The pair command starts a fresh loopback server and waits for two clients titled **Eldoria Review A** and **Eldoria Review B**. It keeps separate logs in the printed session directory, ends when either client closes, and has a 15-minute review limit. For external capture tools, start `software server combined 43594` and use `software client combined PORT TITLE` in separate terminals, where PORT is the verified local relay port. Keep the server and relay listeners on 127.0.0.1. Use the saved traces and fixture assertions from the existing standalone melee and skilling reviews as replay controls.

## Host walkthrough

1. Run a fresh pair in Classic, then a fresh pair with F6 pressed once in both clients for Enhanced Classic. Record the checkpoint, profile, both player IDs and preset with each run.
2. At Oakwatch, wield and remove the Bronze sword, then wield it again. Have A hold a Goblin Attack menu open while B defeats the current life. After the Goblin respawns, capture A dismissing the old menu with zero Attack sends and issuing exactly one Attack with the new generation. Capture confirmed hitsplats over their actor and compare owner XP with B’s observer view. Contest the Bones Take and check the single award.
3. Take a two-tile route, quickly click a perpendicular replacement in the viewport, then repeat through the minimap. Observe the avatar finish the current step first. Include an impassable destination and capture the destination flag. Chop the Oakwatch tree and exercise Drop and Take. In the combined profile, use a Tinderbox with Logs on clear ground near Oakwatch arrival and check for a fire and 40 Firemaking XP.
4. Walk to southeast Varrock at (3286,3361,0) in short destinations. Mine a ready Copper node with the starter Bronze pickaxe. Observe depletion and respawn from both views and owner-only reward. Confirm a decorative rock offers no Mine. Near the pit, walk to clear ground, right-click Tinderbox, choose **Use**, then click Logs. Confirm the optional west step and the flame staying on the ignition tile. Record both recipient streams through exact expiry and contested Ashes Take.
5. In the disposable Alderfall editor copy, paint a native terrain cell and edit a scenery group. Undo and redo both, save one child, then reopen the new child cold. Test exits through F9 and ImGui separately while an Edit input is held. Require no leaked movement and a minimap on the first eligible Play frame after each exit. Separately open ordinary offline, press F9 and verify the pinned hashes again. In ElForge, browse a registered native location and model and close the tool.
6. Retain matched Classic and Enhanced Classic captures and the paired logs. The two-client process launcher captures application logs. Use a private host packet probe for assertions about exact sends or recipient streams.

## Technical regressions

The private fixtures directory provides the renderer CMake include and C++ fixtures in `renderer/`, the native caches and stock launcher inputs in `consolidation-milestone/`, the registration and cold readback inputs in `world005/`, and the source test logs for the 109-case gate in `baselines/`. Set `ELDORIA_REVIEW_FIXTURES` in each session. Use a separate local build directory per checkout.

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON \
  -DELDORIA_CONSOLIDATION_REVIEW=ON \
  -DCMAKE_PROJECT_Eldoria_INCLUDE="$ELDORIA_REVIEW_FIXTURES/renderer/offline-fixtures.cmake"
tools/dev-heavy.sh build build
tools/review/consolidation/regressions.sh offline build
```

With isolated loopback available, run `tools/review/consolidation/regressions.sh host build` at the exact build checkpoint. That runs the full suite and applies the 109-name checker to the CTest log. Both modes stage a disposable World 005 Save fixture, validate its cold readback and write evidence under the checkout's `exports/`. The offline invocation excludes socket tests.
