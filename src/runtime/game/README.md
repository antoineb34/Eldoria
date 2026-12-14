# game

Eldoria::Game owns the authoritative simulation and reusable gameplay rules.
GameWorld owns the tick, players, and interactive trees and uses the shared
World for spatial data. The caller supplies the ordered PlayerCommand batch
to advanceTick. The tick restores due trees, applies commands, moves each
player by at most one step, then resolves arrivals and due actions. The
caller receives typed receipts and terminal outcomes from that tick.

A player owns its inventory, skill book, and foreground interaction. An
approach uses the existing Pathfinder and targets a cardinal edge of the
rotated footprint. An active chop stores its axe, pose start tick, and next
attempt. The tree ID persists through stage changes while its revision
invalidates clicks from an earlier stage. A successful attempt commits the
product, XP, and depletion together. Contenders resolve by server intake
order. A losing interaction on the same tree ends that tick.

GameplayContent supplies item stack limits, axe tiers and requirements,
tree products, XP, timing, and success rates, plus resolved tree placements
and a starting inventory. The constructor checks bindings against world
collision. Ready and depleted variants share the same static clipping for
this milestone. Tests inject rolls and drive ticks directly.

ElServer supplies the cadence, maps sessions to players, and serializes the
read-only state. The [gameplay contracts](../../../docs/systems/gameplay-contracts.md)
describe the integration planned for the woodcutting milestone.
The v2 ElServer entry point loads the movement world and supplies walk
commands. Headless callers currently supply the authored gameplay settings.

Game does not own static data loading, spatial world representation, packet language, rendering, app UI, persistence, or server sessions.

The module depends on Eldoria::World for spatial queries.

Authority rule: ElServer executes gameplay authoritatively online. ElClient may only use limited game logic for prediction or UI presentation when explicitly planned.
