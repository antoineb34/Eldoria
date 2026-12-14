# Classic client interface

ElClient composes a 765×503 logical canvas. The first layout uses the
classic 512×334 world rectangle at (4, 4), the original sidebar and
chat regions, and the minimap. The supplied cache provides the frame
seams, tab strips and glyphs, selection highlights, panel textures,
widget content, fonts and click feedback. Eldoria adds a tinted outer
frame and an inscribed rail. The parchment panel displays gameplay
feedback. The public chat area remains reserved.

## Drawing and input

`ClassicLayout` supplies logical rectangles and `CanvasTransform` places
them on the drawable. The compositor centers the canvas at the largest whole
scale that fits. A drawable smaller than 765×503 uses fractional fit. SDL
logical mouse positions convert to drawable pixels once. The same rounded rectangle supplies the world framebuffer
dimensions, the compositor destination and the bounds and origin for
viewport-local picking. The compositor flips the world framebuffer
vertically at presentation. It uses the existing OpenGL world renderer
and its current Classic or Enhanced Classic options. The render-space
and absolute-world conversions follow the [coordinate guide](coordinate-system.md).

`ClassicInterface` routes clicks to an open menu first, then to a tab,
inventory slot, the minimap or the world. Selecting a menu row dispatches one action.
An outside click dismisses the menu and is consumed. The event queue
keeps pointer and dismissal order. Context menus capture their target
when opened. A Drop captures the inventory revision and exact confirmed
quantity and checks that revision before dispatch. ElServer still
validates the request.

The Inventory grid uses the cache widget tree for slot positions.
The Skills tab uses the native sprite and text widgets and binds
Woodcutting levels and XP to the confirmed player view. Other skill
levels are shown as unavailable in this milestone. The initial mapping
for the Inventory and Skills roots, font faces and Woodcutting widgets
is private to the classic presentation. The interface owns its active
tab, menus and bounded message history. Those values are client-local.

Item icons use the same inventory mesh preparation as ElForge and
the existing software rasterizer. The client applies the classic item
pose to a positive-depth 32×32 camera, adds an outline and shadow,
and resolves stack and noted-item variants. Texture keys use the
visual item variant. Quantity text comes from the confirmed slot and uses the small cache
font with the original yellow and black treatment. Icon lighting uses the
shared model colors with a per-vertex approximation of the 317 lighting.

## Minimap

Graphics bakes a north-up colour image at four pixels per tile from the
streamed World regions and cache assets. The terrain pass uses the active
effective plane and paints higher eligible source layers over lower
surfaces at bridges. The scenery pass paints native wall marks and
`mapscene` sprites after all terrain, including at region seams.
`WorldScene` supplies any visible replacements for authored gameplay
placements. `mapfunction` anchors draw their native glyphs upright over
the rotating terrain.

ElClient keeps the baked image across player motion and camera orbit.
It refreshes the image after a world reset, loaded-region change,
effective-plane change or visible scenery replacement. The Classic
Interface rotates and clips the map and compass using the two transparent
openings in `mapback.dat`. The local player is centered at the interpolated
world position. A single native-size texture is refreshed when the
projection or imagery changes. Both world-rendering presets use that
texture through the same canvas transform.

A primary minimap click uses the last displayed projection, including
the displayed player's tile-local offset, and selects the same native
texel used in the drawn image. Stone, the compass and uncovered terrain
consume no walk action. An open context menu receives the click first.
The result is an absolute tile on the current effective plane and enters
the shared `Client::walkPlayerTo` path for both offline and online play.
The native red flag uses the route endpoint exposed by the offline
controller or online movement reconciler. It rotates around the player
with the map while its sprite stays upright. Completion, interruption,
or rejected prediction removes the endpoint and clears the flag.
[Minimap acceptance packet](../reviews/classic-minimap/README.md)

## Online gameplay

Gameplay owns the inventory, its revision, Woodcutting level and XP,
active interaction, and outcomes. The client applies each complete
protocol-v3 gameplay tick on the SDL thread. The adapter fills the
confirmed player view from the recipient's private state and presents
the ordered command receipts and outcomes. Inventory and Skills update
before gameplay feedback. The first view initializes the display.
Disconnect clears the confirmed private view and closes the menu.

The Graphics adapter passes a viewport-local drawable pixel to
`WorldScene::pickTarget`. It resolves the rendered hit to a confirmed
object reference or visible pile ID. Walk here uses the shared terrain
picker. Examine displays the cache description locally.

Interface sends typed Chop, Take, Drop and Cancel intents. The session
assigns command sequences from the same allocator as Walk. The
application translates semantic gameplay item IDs to their cache
definitions for display and preserves the full 64-bit object and
inventory revisions. [Gameplay protocol](multiplayer.md#gameplay-protocol)

## Visual review

The current review packet contains the full-frame fixture captures, the
revision 317 comparisons and the local preview command.
[Classic interface fidelity review](../reviews/classic-fidelity/README.md)

[Integration handoff for Engineering, Networking and Graphics](../reviews/classic-interface/integration-handoff.md)
