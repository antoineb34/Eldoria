# Private consolidation review

Run from the Engineering checkout. The launcher verifies the packaged executables, animation bindings and the cache used by the selected mode. Start on the authorized private host with a local X11 display and isolated loopback. The default, melee and skilling selections remain available as controls.

```bash
tools/review/consolidation/run.sh --verify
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
3. Take a two-tile walk, quickly click a perpendicular replacement in the viewport, then repeat through the minimap. Observe that the avatar finishes the current step first. Include an impassable destination and capture the walk flag. Chop the Oakwatch tree and exercise Drop and Take; its logs are usable by Firemaking in the combined profile.
4. Walk to southeast Varrock at (3286,3361,0) in short destinations. Mine a ready Copper node with the starter Bronze pickaxe. Observe depletion and respawn from both views and owner-only reward. Confirm a decorative rock offers no Mine. Near the pit, walk to clear ground, right-click Tinderbox, choose **Use**, then click Logs. Confirm the optional west step and the flame staying on the ignition tile. Record both recipient streams through exact expiry and contested Ashes Take.
5. In the disposable Alderfall editor copy, paint a native terrain cell and edit a scenery group. Undo and redo both, save one child, then reopen the new child cold. Test exits through F9 and ImGui separately while an Edit input is held. Require no leaked movement and a minimap on the first eligible Play frame after each exit. Separately open ordinary offline, press F9 and verify the pinned hashes again. In ElForge, browse a registered native location and model and close the tool.
6. Retain matched Classic and Enhanced Classic captures and the paired logs. The two-client process launcher captures application logs. Use a private host packet probe for assertions about exact sends or recipient streams.

## Technical regressions

Configure and build through the Engineering helper with the retained Graphics fixtures and existing shared cache.

```bash
helper=/home/clizard34/.local/share/eldoria-architect/telegram/development.py
python3 -B "$helper" engineering configure -DCMAKE_BUILD_TYPE=Release \
  -DELDORIA_CONSOLIDATION_REVIEW=ON -DPython3_EXECUTABLE=/usr/bin/python3 \
  -DCMAKE_PROJECT_Eldoria_INCLUDE="$PWD/exports/combined-combat-qualification/offline-fixtures.cmake"
python3 -B "$helper" engineering build --target all
tools/review/consolidation/regressions.sh offline
```

On the authorized isolated loopback host, use `tools/review/consolidation/regressions.sh host` at the exact build checkpoint. That runs the full suite, stages a fresh disposable World 005 Save fixture, and applies the existing 109-name checker to the resulting CTest log. The offline invocation excludes socket tests and logs discovered tests separately. Host play, artistic decisions, and release approval are separate.
