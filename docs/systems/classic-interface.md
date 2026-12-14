# Classic client interface

ElClient composes a 765×503 logical canvas. The first layout uses the
classic 512×334 world rectangle at (4, 4), the original sidebar and
chat regions, and a reserved minimap. The supplied cache provides the frame
seams, tab strips and glyphs, selection highlights, panel textures,
widget content, fonts and click feedback. Eldoria adds a tinted outer
frame and an inscribed rail. The parchment panel displays gameplay
feedback. The minimap and public chat remain reserved.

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
inventory slot or the world. Selecting a menu row dispatches one action.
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

## Pre-integration contracts

Gameplay owns the 28 private slots, inventory revision, Woodcutting
level, XP in tenths, active interaction and outcomes under the published
Gameplay contract. `Client::applyGameplayUpdate` accepts one complete
post-tick view and its ordered outcomes on the SDL thread. Inventory and
skills update before messages. The first view initializes the display,
with XP gain and level-up feedback starting on later confirmed views.
A disconnect clears the confirmed private view and closes the menu.

The Graphics adapter supplies a visible exact object reference with
its current revision or a ground-pile ID. It receives the active scene,
origin and viewport-local drawable pixel. Walking continues through
the existing shared terrain picker. Object and pile selection use the
Graphics adapter when it is connected, with no alternate object-picking
implementation in Interface.

The Networking adapter provides the Gameplay input sink and delivers
confirmed views. Interface sends typed Chop, Take, Drop and Cancel
intents, with command sequences allocated by the session. The adapter maps gameplay content to cache item and location
definitions for the active client presentation. Examine
presents cache descriptions locally and Walk here uses the existing
walk path. Protocol v2 supplies movement only. Combined integration
will connect the owners' adapters and choose the wire schema.

For the integration handoff, assemble each update from Networking's completed
`GameplayTick`. Use the private `OwnerState` to populate the confirmed slots,
revision, skill values and active sequence, and translate the tick's command
receipts and terminal outcomes to presentation outcomes. Convert the typed
intents to the matching Networking requests and assign sequences in the session.
The object and inventory revisions retain all 64 bits at this boundary.
Resolve `WorldScene::pickScenery` through Graphics' placement and pile identity
mapping before building a world menu.

## Visual review

The current review packet contains the full-frame fixture captures, the
revision 317 comparisons and the local preview command.
[Classic interface fidelity review](../reviews/classic-fidelity/README.md)

[Integration handoff for Engineering, Networking and Graphics](../reviews/classic-interface/integration-handoff.md)
