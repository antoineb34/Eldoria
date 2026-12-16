#pragma once

#include <functional>

#include <map>
#include <optional>
#include <span>
#include <vector>

#include "CombatEvent.h"
#include "Fire.h"
#include "GameplayContent.h"
#include "GroundItem.h"
#include "Player.h"
#include "world/collision/Pathfinder.h"
#include "world/World.h"

namespace eld::game
{
    class GameWorld
    {
    public:
        // When supplied, returns a roll in [0, upperExclusive).
        using RandomRoll = std::function<std::uint32_t(std::uint32_t upperExclusive)>;

        GameWorld(eld::world::World world, std::vector<eld::world::TilePosition> spawns,
                  std::size_t playerLimit, GameplayContent content = {}, RandomRoll random = {});

        std::optional<PlayerId> join();
        void leave(PlayerId id);
        std::vector<CommandOutcome> advanceTick(std::vector<PlayerCommand> commands = {});
        std::uint32_t tick() const noexcept { return tick_; }
        const std::map<PlayerId, Player>& players() const noexcept { return players_; }
        const std::map<WorldObjectId, WorldObject>& objects() const noexcept { return objects_; }
        const std::map<NpcId, Npc>& npcs() const noexcept { return npcs_; }
        const std::map<FireId, ActiveFire>& activeFires() const noexcept { return activeFires_; }
        std::span<const CombatEvent> combatEvents() const noexcept { return combatEvents_; }
        std::vector<GroundItemView> visibleGroundItems(PlayerId viewer) const;

    private:
        struct ChopEligibility
        {
            OutcomeCode code;
            const TreeDefinition* tree = nullptr;
            const ChopRate* rate = nullptr;
        };

        struct MineEligibility
        {
            OutcomeCode code;
            const RockDefinition* rock = nullptr;
        };

        using Outcomes = std::vector<CommandOutcome>;

        void processCommands(std::vector<PlayerCommand>& commands, Outcomes& outcomes);
        OutcomeCode equip(PlayerId id, Player& player, const EquipCommand& command, Outcomes& outcomes);
        OutcomeCode unequip(PlayerId id, Player& player, const UnequipCommand& command, Outcomes& outcomes);
        OutcomeCode startAttack(PlayerId id, Player& player, const AttackNpcCommand& command, Outcomes& outcomes);
        OutcomeCode startWalk(Player& player, WalkCommand& command);
        OutcomeCode startChop(PlayerId id, Player& player, const ChopCommand& command, Outcomes& outcomes);
        OutcomeCode startMine(PlayerId id, Player& player, const MineCommand& command, Outcomes& outcomes);
        OutcomeCode startLightLog(PlayerId id, Player& player, const LightLogCommand& command, Outcomes& outcomes);
        OutcomeCode drop(PlayerId id, Player& player, const DropCommand& command, Outcomes& outcomes);
        OutcomeCode startTake(PlayerId id, Player& player, const TakeCommand& command, Outcomes& outcomes);
        OutcomeCode cancel(PlayerId id, Player& player, const CancelCommand& command, Outcomes& outcomes);
        void startApproach(Player& player, CommandSequence sequence, InteractionTarget target, Approach approach);
        void finishInteraction(PlayerId id, Player& player, OutcomeCode code, Outcomes& outcomes);
        void finishTargetInteractions(InteractionTarget target, Outcomes& outcomes);
        void advanceMovement(Outcomes& outcomes);
        bool tryStepPlayer(Player& player, const world::TilePosition& destination);
        void advanceInteractions(Outcomes& outcomes);
        void advanceChop(PlayerId id, Player& player, Outcomes& outcomes);
        void advanceMine(PlayerId id, Player& player, Outcomes& outcomes);
        void advanceLightLog(PlayerId id, Player& player, Outcomes& outcomes);
        void advanceTake(PlayerId id, Player& player, Outcomes& outcomes);
        void restoreResources();
        void registerObject(ObjectPlacement placement, std::variant<TreeId, RockId> definition);
        void depleteResource(PlayerId id, Player& player, WorldObject& object, std::uint64_t deadline,
                             Outcomes& outcomes);
        void preparePlayerRespawn();
        void advancePlayerLifecycle();
        void defeatPlayer(PlayerRef ref, Player& player, Outcomes& outcomes);
        void spawnNpcs();
        void advanceNpcLifecycle();
        void advanceNpcMovement();
        bool advanceNpcPursuit(Npc& npc);
        void moveNpc(Npc& npc, const world::TilePosition& next);
        bool npcTileFree(const world::TilePosition& tile, NpcId except) const;
        void prepareMeleeApproaches(Outcomes& outcomes);
        void advanceCombat(Outcomes& outcomes);
        void playerSwing(PlayerId id, Player& player, Outcomes& outcomes);
        void npcSwing(Npc& npc, Outcomes& outcomes);
        Player* retaliationTarget(const Npc& npc);
        Npc* livingNpc(NpcRef ref);
        bool inMeleeRange(const world::TilePosition& from, const world::TilePosition& target) const;
        bool withinLeash(const Npc& npc, const world::TilePosition& tile) const;
        world::PathBounds npcLeash(const Npc& npc) const;
        std::optional<Approach> planMeleeApproach(const Npc& npc, const world::TilePosition& player,
                                                bool movingNpc) const;
        MeleeSwing rollSwing(ActorRef attacker, ActorRef target, ItemId weapon, std::uint32_t attackRoll,
                             std::uint32_t defenceRoll, std::uint16_t maxHit, const Health& health);
        void commitSwing(MeleeSwing swing, Health& target);
        void advanceFireLifecycle();
        void expireGroundItems(Outcomes& outcomes);
        ChopEligibility canChop(const Player& player, ObjectRef target) const;
        MineEligibility canMine(const Player& player, ObjectRef target) const;
        OutcomeCode canLightLog(const Player& player, const world::TilePosition& tile,
                                const LightLogAction& action) const;
        OutcomeCode canTake(PlayerId id, const Player& player, const GroundItem* groundItem) const;
        const GroundItem* findGroundItem(GroundItemId id) const;
        bool placeGroundItem(ItemStack stack, const world::TilePosition& tile,
                             std::optional<PlayerId> owner = std::nullopt);
        std::optional<Approach> planObjectApproach(const Player& player, const WorldObject& object) const;
        std::optional<world::PathResult> findApproachPath(
            const world::TilePosition& source, const world::TilePosition& destination,
            std::optional<world::PathBounds> bounds = std::nullopt) const;
        std::optional<world::TilePosition> reachableObjectEdge(
            const world::TilePosition& standing, const WorldObject& object) const;
        bool walkable(const world::TilePosition& tile) const;
        bool rollSkillingSuccess(std::uint8_t level, std::uint16_t low, std::uint16_t high);
        std::uint32_t roll(std::uint32_t upperExclusive);

        eld::world::World world_;
        std::vector<eld::world::TilePosition> spawns_;
        world::TilePosition playerRespawn_;
        std::size_t playerLimit_;
        GameplayContent content_;
        RandomRoll random_;
        Inventory startingInventory_;
        world::Pathfinder pathfinder_;
        PlayerId nextPlayerId_ = 1;
        std::uint32_t tick_ = 0;
        std::uint64_t nextInteractionOrder_ = 0;
        std::uint64_t nextSwingSerial_ = 1;
        std::uint32_t nextGroundItemId_ = 1;
        std::uint32_t nextFireId_ = 1;
        std::map<PlayerId, Player> players_;
        std::map<WorldObjectId, WorldObject> objects_;
        std::map<NpcId, Npc> npcs_;
        std::vector<CombatEvent> combatEvents_;
        std::map<GroundItemId, GroundItem> groundItems_;
        std::map<FireId, ActiveFire> activeFires_;
        std::map<FireId, world::TilePosition> pendingAshes_;
    };
}
