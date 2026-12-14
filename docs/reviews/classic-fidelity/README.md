# Classic interface fidelity review

The offline ElClient fixture uses Eldoria’s supplied cache, the real client
compositor and the real world renderer. The Inventory, Woodcutting level and XP,
gameplay feedback and right-click tree target come from the fixture. The preview
prints typed action requests locally. Live authoritative validation belongs to
combined integration after visual approval.

[Open the side-by-side comparisons](comparison.html) for the Inventory frame,
Skills grid and previous Eldoria packet. The historical images load from the
source hosts. The published 317 community captures show the original frame art in
use. The 2005 archive provides the revision and date. [Original 317 cache thread](https://rune-server.org/threads/317-client-loading-original-317-cache-reupload.450683/) · [317refactor capture](https://rune-server.org/threads/317refactor-the-most-usable-317-client.575179/) · [June 13, 2005 cache archive](https://archive2.lostcity.rs/caches/20)

| Review image | Fixture content |
| --- | --- |
| [Classic Inventory](screenshots/01-fixture-classic-inventory.png) | Full 765×503 frame with axes, logs, coins, runes, a noted item and stack quantities. |
| [Classic Skills](screenshots/02-fixture-classic-skills.png) | Full 765×503 frame, with Woodcutting at level 16 and 2,763.9 XP on hover. The chat history shows the completion, XP gain, level-up and unavailable-target feedback. |
| [World context menu](screenshots/03-fixture-classic-world-menu.png) | Scripted tree with Chop down, Walk here, Examine and Cancel. |
| [Inventory context menu](screenshots/04-fixture-classic-inventory-menu.png) | Coin stack with Drop, Examine and Cancel. |
| [Enhanced Classic Inventory](screenshots/05-fixture-enhanced-inventory.png) | The same world, camera, character and fixture as Classic Inventory. Idle animation and water may advance between captures. |
| [2× Inventory](screenshots/06-fixture-classic-inventory-scaled.png) | 1670×1077 X11 window with a 1530×1006 canvas, 70-pixel side margins, and a context menu on the same inventory stack. |

## Findings

| Area | Reference comparison |
| --- | --- |
| Frame and tabs | The supplied cache contains all of the stone seams, both tab strips, the parchment and chat controls, the inventory recess, the map surround, the 13 tab glyphs, and the redstone highlights. ElClient reuses that art at native size. It keeps an Eldoria nameplate and a subdued stone tint. Both tab rows are visible, including the original empty position on the lower strip. Inactive tab icons use a dimmer tint. |
| Inventory | The positions come from the native 4×7 widget grid, with transparent icon surroundings over a continuous backing. The period inventory shows that same unboxed layout. Stack labels start at the icon’s top-left, with yellow glyphs, a black shadow, and the original 100K and 10M abbreviation thresholds. The software icon lighting approximates the 317 light using the cache item parameters. [Period Inventory screenshot](https://www.tip.it/runescape/times/view/340-major-bugs-rareor-are-they---part-2) · [317 stack labels](https://github.com/Jameskmonger/317refactor/blob/master/src/com/jagex/runescape/Client.java#L4059) · [317 icon lighting](https://github.com/Jameskmonger/317refactor/blob/master/src/com/jagex/runescape/definition/ItemDefinition.java) |
| Context menus | ElClient uses the 317 brown panel, inset black title, native bold glyphs and 15-pixel rows. White action text turns yellow on hover. Objects use cyan names and items use orange. Menu dismissal and typed actions follow the existing contract. [317 context menu renderer](https://github.com/Jameskmonger/317refactor/blob/master/src/com/jagex/runescape/Client.java#L4286) |
| Skills | The cached widget tree gives the grid, icons, text and hover layout. Woodcutting values come from the confirmed-state view. The other skill cells and summary values lack data in this milestone. |
| Chat and map | The native parchment and scrollbar arrows frame the gameplay feedback. The composer and chat controls are reserved, with muted control labels. The cache compass sits north-up on the native surround, above an empty map aperture. The references show a live map and compass, a chat composer and channel status text. |

## Verification

The first comparison exposed empty compass and chat-control recesses. A second
capture added the cache compass and muted labels and confirmed their placement,
along with the native Woodcutting hover widget and colored menu targets.

ElClient and the preview launcher built successfully. All 33 CTest cases passed,
including the simulated high-DPI drawable, viewport boundaries, consumed menu
dismissals and stale Drop selection. Pixel comparisons confirmed that the HUD
matches across Classic and Enhanced Classic outside the world viewport. The
1670×1077 capture uses nearest-neighbor 2× scaling on the HUD, with 35 pixels
above and 36 below the canvas. Physical high-DPI hardware and live gameplay
were outside this fixture run.

## Run the fixture

From the Interface worktree with the local client cache and normal build dependencies:

```sh
./docs/reviews/classic-interface/launch-preview.sh
```

Select Inventory or Skills by clicking the top row. Hover Woodcutting in Skills.
Right-click a populated inventory slot or the foreground tree near `(354,184)`
in the unscaled arrival view. Press Escape to close the menu. Press F6 to switch
between Classic and Enhanced Classic. Resize the window to inspect integer
letterboxing.

[Engineering, Networking and Graphics handoff](../classic-interface/integration-handoff.md)
