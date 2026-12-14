# Classic interface integration handoff

**Review checkpoint** `3d0ab3b` on `interface/client-interaction`, based on the
approved `719d76a` checkpoint. The visual packet runs that client with an
offline review fixture. Combined integration remains behind the review gate.
The fixture launcher and its scripted input are review-only. [Visual review packet](README.md) · [Classic interface architecture](../../systems/classic-interface.md)

## Engineering

Visual approval is pending for the fidelity pass on
`interface/client-interaction`. Review the current branch head and capture
packet before scheduling combined integration. The pass uses the existing input
router, gameplay contracts and shared picking entry point. At 765×503 the
viewport still starts at `(4,4)` and measures `512×334`. For larger drawables,
size and position come from the same integer-scaled canvas transform that
provides the viewport-local picking origin. Use a matched camera and cache
for the Classic and Enhanced Classic compositor checks.
[Current frame comparison and captures](../classic-fidelity/README.md)

| Owner branch | Reviewed checkpoint | Available boundary |
| --- | --- | --- |
| `interface/client-interaction` | `3d0ab3b` | Classic canvas and real presenter, typed action sink, exact-target callback, confirmed-tick update entry point |
| `gameplay/authoritative-systems` | `8bcdcd2` | Server-side movement, Woodcutting, inventory, ground piles, XP, and ordered outcomes |
| `networking/gameplay-milestone` | `c711f43` | Typed codecs, complete-tick assembly, and ordered command ingress |
| `graphics/gameplay-milestone` | `03cba74` | Shared scene picking and batched scenery placement identity |

Use the checkpoints for the combined integration review and confirm the
content binding and handshake before enabling the gameplay session. Keep the
review fixture outside the production launch path. Build ElClient, ElServer
and ElForge, then run the interface, coordinate, rendering, gameplay and
transport suites on the integrated checkout. The Interface checkpoint passed
33 CTest cases. The fixture exercises presentation and input against sample
state. Live gameplay acceptance is pending. [Coordinate conventions](../../systems/coordinate-system.md)

## Networking

- Apply a completed `GameplayTick` once, on the SDL thread. Use the recipient's
  private `OwnerState` for all 28 slots, inventory revision, Woodcutting level
  and XP in tenths, and the initiating sequence of an active interaction.
  Preserve the tick's ordered receipts and terminal outcomes, translate codes
  explicitly, and feed the view to `Client::applyGameplayUpdate`. The
  presenter applies the view before displaying feedback.
- Connect `GameplayInput::submit` to the session. Translate the four typed
  intents to Chop, Take, Drop and CancelAction requests. The session assigns
  the contiguous command sequence shared with Walk. Keep object and inventory
  revisions at 64 bits and quantities at 32 bits. Drop carries the captured
  zero-based slot and inventory revision. Take carries the pile identity.
  Cancel carries the initiating action sequence.
- Resolve semantic item IDs to cache item IDs through the agreed compatibility
  binding. Keep Widget IDs and layout data in Interface. Reset the private view
  and close menus on disconnect. The existing v2 application path supplies
  movement while the gameplay session is pending. [Interface payloads](../../../src/apps/elclient/interface/GameplayPresentation.h) · [Client adapter boundary](../../../src/apps/elclient/Client.h)

## Graphics

- The composer supplies a top-left, viewport-local drawable pixel and the
  active rendered scene. Use the existing shared terrain picker for Walk here
  and the Graphics scene picker for rendered targets. Preserve Classic and
  Enhanced Classic, and use the same world rectangle for composition and picking
  after a resize.
- Resolve `WorldScene::pickScenery`'s region and location index through the
  current authored placement mapping. Supply the authoritative object ID and
  revision, cache definition, and whether chopping is currently available.
  Resolve hits on managed ground-pile geometry to the currently visible pile ID
  and its display item. Keep scene-slot and mesh identifiers inside Graphics.
  The fixture's tree hotspot is only for visual review. [Viewport transform](../../../src/apps/elclient/interface/ClassicLayout.h) · [Coordinate conventions](../../systems/coordinate-system.md)

## Combined acceptance after approval

1. Join two clients and verify that inventory, skill values and visible
   objects and piles arrive in the first complete view. Check late join and
   disconnect cleanup, including private inventory isolation.
2. Pick a rendered tree, start Chop down, and verify approach, a single
   confirmed reward, the Woodcutting update, and the feedback order. Verify
   depletion and Cancel. Have both clients target the same object and check
   stale-target feedback.
3. Drop a stack, verify the resulting pile and the private slot revision, then
   Take it. Keep an inventory menu open across a slot update and verify that a
   stale Drop is consumed without acting on the new stack. Also verify the
   server's stale-revision rejection.
4. Repeat viewport and menu-edge checks in Classic and Enhanced Classic at
   1× and a scaled drawable. Verify mesh occlusion, camera orbit, letterbox
   boundaries and that dismissing a menu does not walk into the world.
