# Classic interface visual review

[Current visual fidelity review and revision 317 comparisons](../classic-fidelity/README.md)

**Client in this earlier packet** `3d0ab3b` on `interface/client-interaction`.

The screenshots are full-window captures of ElClient running offline with the
worktree's native cache. The inventory, Woodcutting values, right-click tree
target and gameplay messages come from the review fixture. The world and the
Classic and Enhanced Classic rendering are the actual cache-backed client view.
There is no live authoritative gameplay state in this packet. The preview logs
selected gameplay intents locally without running gameplay or sending packets.

| Capture | Review focus |
| --- | --- |
| [01 · Classic Inventory](screenshots/01-fixture-classic-inventory.png) | Complete 765×503 frame with Inventory selected. Bronze and steel axes, logs, tools, a noted item, coins and runes show the native model icons. Coin stacks show the labels `1`, `9847`, `120K` and `12M`. |
| [02 · Classic Skills](screenshots/02-fixture-classic-skills.png) | Complete frame with Skills selected and the Woodcutting cell hovered. The fixture advances Woodcutting from level 15 to 16 and presents 2,763.9 XP. The message panel shows completion, a 25 XP gain, a level-up and an unavailable target. |
| [03 · World object menu](screenshots/03-fixture-classic-world-menu.png) | The scripted riverside tree offers Chop down, Walk here, Examine and Cancel in the full world viewport. |
| [04 · Inventory menu](screenshots/04-fixture-classic-inventory-menu.png) | Right-click on a coin stack shows Drop, Examine and Cancel. |
| [05 · Enhanced Classic Inventory](screenshots/05-fixture-enhanced-inventory.png) | Matched to 01 in the same process with the same cache, camera, viewport, selection and fixture state. F6 switches the preset with shadows enabled and pixel mipmaps. The interface pixels outside the world view match in both captures. Idle animation and Enhanced Classic water continue to advance. |
| [06 · Scaled Inventory](screenshots/06-fixture-classic-inventory-scaled.png) | A 1600×1006 window displays the canvas at 2×, with 35-pixel side margins and an open Inventory menu at the scaled slot position. |

The scaled screenshot demonstrates the resize and letterbox path on X11. The
automated DPI case separately exercises a 765×503 logical window with a
1530×1006 drawable. All four Interface tests passed for this packet. The build and capture are separate from any combined
gameplay, networking or scene-picking integration. [Interface tests](../../../tests/runtime/ClassicInterfaceTests.cpp)

## Launch the preview

From the Interface worktree root, with the same local cache and build
dependencies used by ElClient:

```sh
./docs/reviews/classic-interface/launch-preview.sh
```

The launcher uses a separate review build directory under `build/interface-review`.
Pass an alternate build directory as the first argument if needed. The fixture uses
the committed client sources and stays outside the production CMake targets.

Select either tab with the mouse. In the arrival view, right-click the
foreground riverside tree near window position `(354,184)` at 1×, or
right-click a populated Inventory slot. Press Escape to close a menu and F6
to switch presets. Resize the window to inspect the scaled canvas. Keep the
arrival camera in place when checking the scripted tree hotspot. The fixture
is for visual review and can be retired once these captures can be replayed
against the integrated authoritative session.

[Finalized integration handoff for Engineering, Networking and Graphics](integration-handoff.md)
