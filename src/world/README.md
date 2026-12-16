# World

World owns the loaded regions and answers terrain, collision, and movement
queries in absolute tile coordinates.

```text
RegionStore -> assets::region::Region -> RegionLoader -> world::Region
```

`RegionLoader` takes decoded data from Assets. It reads neighboring regions
through the same Store for seam heights and collision and passes referenced
definitions to `LocationLoader`. Native cache decoding stays with Assets.
ElClient and ElForge send the resulting Region through the same graphics
RegionBuilder. ElForge retains the decoded native values for inspection.

Each Region has four source Planes. Each Plane has a Terrain with 64 × 64
Tiles and one 65 × 65 Corner grid. Tiles address their shared corners in
southwest, southeast, northeast, northwest order. At an eastern or northern
region edge, the loader samples the adjacent region when available and clamps
to the current region's edge otherwise. A Tile carries the effective plane
used by movement after bridge projection.

Each Location belongs to the Tile on its native source plane. Its effective
absolute tile, footprint, and ground samples are resolved by
`LocationLoader`. The Region indexes those tile-owned objects by native
placement ordinal so scenery and picking retain their order. Neighboring
placements contribute clipping across seams while their anchors stay in
their owning regions.

Each Location retains its shared, immutable native definition. Scenery and
minimap rendering use that definition on the placement. The client attaches
native NPC definitions to the live actors fed by confirmed snapshots. Those
actors retain their own interpolation and animation state.

`WorldStreamer` loads decoded data into World, which owns the Regions until
they leave the streaming window. The editor can supply draft terrain and
placement data to the same loader. It replaces the affected Regions after
preparing the changed scenery and terrain meshes.
