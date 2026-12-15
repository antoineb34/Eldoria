# Confirmed combat damage numbers

Hitsplats are part of the Classic canvas in both world presets. Complete combat ticks supply the swing serial, target kind, ID, life generation and applied damage. A positive confirmed hit draws the red frame from the native `hitmarks.dat` media group with the applied amount in the small white cache face. An accurate zero and a miss retain their existing chat semantics without a number. The same serial cannot start a second number. Hitsplats expire after 850 ms.

The overlay resolves the current animated scene object each frame. NPC lookup matches the confirmed generation, and player lookup uses the current combat roster and scene slot. Invisible or unavailable models have no anchor. The anchor is the current drawable position returned by Graphics’ scene lookup at `1111d56f79b5f6594db9809e91a853203bc90843`. Classic and Enhanced Classic use the same lit-world camera to project it and the same drawable-to-canvas conversion. An older number never moves to a respawned life.

## Private replay

Build from the recorded review commit with the approved helper. Use the same build, Oakwatch cache, and matching preset on both clients. Retain a matched 765×503 and 1670×1077 drawable run in each preset. Hold camera, actor position, and target life fixed for the scale comparison.

- Attack a living Goblin and match a positive combat event's serial, applied damage and generation to the displayed number and existing chat. Include a miss and an accurate zero. Both keep their normal chat.
- Watch a Goblin hit a player. Verify the number follows the player. Both clients may see numbers for visible combat, while chat and XP continue to follow their existing recipient rules.
- Capture a lethal hit on the old model, its disappearance, and the new life. Old numbers must never appear on the replacement.
- Rotate the camera while a number is visible and verify alignment at both scales. Confirm the numbers stay inside the world viewport and the context menu draws above them.

Automated checks exercise event mapping, anchor visibility, generation matching, repeated delivery, expiry, and native and letterboxed canvas coordinates. Private matched captures are a separate visual check.
