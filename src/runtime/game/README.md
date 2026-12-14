# game

Eldoria::Game owns the authoritative simulation and reusable gameplay rules.
GameWorld owns the tick counter and player registry and uses the shared World
for spatial data. It validates requested walks and moves each player by at
most one tile on each simulation tick.

The game module is responsible for rules such as inventory, equipment, combat, skills, prayer, magic, item interactions, object interactions, NPC interactions, dialogue, shops, trade, bank, quests, and commands.

ElServer supplies the cadence, maps sessions to players, and serializes the
read-only state. The [gameplay contracts](../../../docs/systems/gameplay-contracts.md)
describe the integration planned for the woodcutting milestone.

Game does not own static data loading, spatial world representation, packet language, rendering, app UI, persistence, or server sessions.

The module depends on Eldoria::World for spatial queries.

Authority rule: ElServer executes gameplay authoritatively online. ElClient may only use limited game logic for prediction or UI presentation when explicitly planned.
