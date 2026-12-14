# Classic minimap personal acceptance

The review branch `interface/classic-minimap` is based on Engineering's
`d27cb5e` woodcutting checkpoint. The minimap uses the same Oakwatch cache,
World regions, camera and walk path as the playable client.

## Play

From this worktree, with the Oakwatch cache at `cache/` and ElClient and
ElServer built:

```sh
env LIBGL_ALWAYS_SOFTWARE=1 GALLIUM_DRIVER=llvmpipe ./build/bin/elclient --offline
./tools/run-multiplayer-demo.sh --woodcutting --software-gl
```

Left-click visible minimap terrain to walk. Middle-drag in the world viewport
or use the left and right arrow keys to orbit. Press F6 to compare the rendering
presets. A 1670×1077 window presents the whole classic frame at 2× with
70-pixel side margins. The white dot marks your displayed position. The native
icons show scenery and places from the cache. The native red flag marks
the final tile of the current viewport or minimap walk. Online Inventory
and Skills continue to show the server-confirmed view.

To rebuild from source, configure the checkout with the project's standard
dependencies, then run `cmake --build build --target elclient elserver`.
The software OpenGL option on the multiplayer launcher matches the private
X11 environment used to capture this packet.

## Review captures

| Capture | Scenario |
| --- | --- |
| [Classic](screenshots/01-classic.png) | Native 765×503, offline Oakwatch at arrival. |
| [Enhanced Classic](screenshots/02-enhanced.png) | Matched offline arrival view with the same minimap pixels. |
| [Menu priority](screenshots/03-menu-priority.png) | Open world menu before a minimap click dismissed it without walking. |
| [Camera facing west](screenshots/04-camera-west.png) | Live client with the map and compass rotated. |
| [2× scaled multiplayer](screenshots/05-scaled-online.png) | Live confirmed inventory and the letterboxed minimap before a scaled click. |
| [After a region transition](screenshots/06-after-region-transition.png) | Live client after crossing from region (50,50) into (49,50). |

## Verification

The offline app and multiplayer clients use the production renderer and
movement entry points. The local acceptance harness operated SDL windows on
a private X11 display and observed complete gameplay ticks on loopback.

All 74 CTest cases passed with the cache-backed minimap and OpenGL fixtures
enabled. The minimap cases cover projection and tile rounding, aperture and
DPI hit testing, region seams, bridge decks, native scenery and confirmed
placement changes.

- Offline, the minimap click and a viewport click on the same north tile
  each moved from `(3232,3232,0)` to `(3232,3233,0)`. The menu dismissal,
  compass, rim and secondary clicks were consumed without walking.
- The Classic and Enhanced minimap crops matched byte for byte at arrival.
  A separate baseline capture matched the approved frame pixel-for-pixel
  outside the world and minimap rectangles.
- Online, both client streams confirmed the three destinations below. The client
  logged the switch to region `(49,50)` and reloaded the corresponding map area.
  The 1670×1077 capture has exact 2×2 pixel blocks across the minimap.
- SDL high DPI is simulated in the automated canvas and hit tests. The GUI run
  uses a real X11 resize and a software OpenGL context.

| Start | Destination | Input | Server steps |
| --- | --- | --- | ---: |
| (3232,3232,0) | (3220,3237,0) | Native size, camera facing west | 12 |
| (3220,3237,0) | (3208,3237,0) | 2× letterboxed | 12 |
| (3208,3237,0) | (3197,3228,0) | 2× letterboxed, across the western seam | 15 |

## Destination flag follow-up

- [Viewport walk](screenshots/07-viewport-destination-flag.png) and
  [arrival](screenshots/08-destination-reached.png) show the native sprite
  appearing at the route endpoint and clearing on completion.
- The existing multiplayer correction fixture blocks an edge on the server.
  [Pending minimap walk](screenshots/09-rejection-pending.png) shows the
  flag before the reply. [Rejected walk](screenshots/10-rejected-destination-cleared.png)
  shows the same player tile with the flag cleared after rejection.
- [Rotated map](screenshots/11-rotated-destination-flag.png) and
  [western region seam](screenshots/12-flag-across-region-seam.png) show
  the flag while a walk is still in progress. The route clears after
  [the server confirms the destination](screenshots/13-online-destination-reached.png).

## Performance

Graphics and Interface use the [agreed map and projection boundary](architecture.md).
Graphics bakes imagery when the world, active plane, loaded regions or visible
scenery changes. The HUD keeps one native-size texture and skips regenerating
and uploading the panel when the local position and camera heading are steady.
The nine-region Oakwatch image is 768×768 RGBA (2.25 MiB). The native panel is
172×156 RGBA (105 KiB).

Release CPU wall-clock timings on an Intel Core i7-1185G7, using the
actual nine-region Oakwatch cache and the same raster and compositor
as ElClient. Measurements exclude 3D drawing and GPU texture transfer.

| Operation | Samples | Median | 95th percentile |
| --- | ---: | ---: | ---: |
| First map bake with loaded terrain | 1 | 14.07 ms | |
| Warm full map bake | 24 | 11.06 ms | 13.24 ms |
| Recompose while moving and rotating | 700 | 0.66 ms | 0.80 ms |
| Idle presentation check | 3,000 | 0.09 µs | 0.10 µs |

All 700 changing poses refreshed the small panel. None of the 3,000 idle
checks recomposed or requested a texture update.

NPC and other player dots remain future extensions.
