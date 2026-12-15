#include <array>
#include <cerrno>
#include <iostream>
#include <stdexcept>
#include <string_view>
#include <type_traits>
#include <unistd.h>

#include "GameplayTick.h"
#include "HelloPackets.h"
#include "Opcodes.h"
#include "PacketDecoder.h"
#include "ProtocolVersion.h"

namespace
{
    using namespace eld::protocol;

    template<class Range, class Write>
    void writeArray(std::ostream& out, const Range& values, Write write)
    {
        out << '[';
        const char* delimiter = "";
        for (const auto& value : values) {
            out << delimiter;
            write(value);
            delimiter = ",";
        }
        out << ']';
    }

    void writeTile(std::ostream& out, Tile tile)
    {
        out << '[' << tile.x << ',' << tile.y << ',' << +tile.plane << ']';
    }

    void writeSlots(std::ostream& out, const auto& slots)
    {
        writeArray(out, slots, [&](const auto& slot) {
            if (slot) {
                out << '[' << slot->itemId << ',' << slot->quantity << ']';
            } else {
                out << "null";
            }
        });
    }

    void writeActor(std::ostream& out, const CombatActorRef& actor)
    {
        out << '[' << static_cast<int>(actor.kind) << ',' << actor.id << ',' << actor.generation << ']';
    }

    void writeTick(std::ostream& out, const GameplayTick& tick)
    {
        const auto& owner = tick.owner;
        out << "{\"tick\":" << tick.world.tick << ",\"owner\":" << owner.playerId
            << ",\"inventory_revision\":" << owner.inventoryRevision << ",\"inventory\":";
        writeSlots(out, owner.inventory);
        out << ",\"woodcutting_xp\":" << owner.woodcuttingExperience
            << ",\"action\":[" << static_cast<int>(owner.action.kind) << ','
            << static_cast<int>(owner.action.phase) << ',' << owner.action.sequence << ']'
            << ",\"players\":";
        writeArray(out, tick.world.players, [&](const auto& player) {
            out << "{\"id\":" << player.playerId << ",\"tile\":";
            writeTile(out, player.tile);
            out << '}';
        });
        out << ",\"objects\":";
        writeArray(out, tick.objects, [&](const auto& object) {
            out << "{\"id\":" << object.ref.id << ",\"revision\":" << object.ref.revision
                << ",\"definition\":" << object.treeId << ",\"stage\":" << static_cast<int>(object.stage)
                << ",\"tile\":";
            writeTile(out, object.anchor);
            out << '}';
        });
        out << ",\"ground_items\":";
        writeArray(out, tick.groundItems, [&](const auto& pile) {
            out << "{\"id\":" << pile.groundItemId << ",\"item\":" << pile.stack.itemId
                << ",\"quantity\":" << pile.stack.quantity << ",\"tile\":";
            writeTile(out, pile.tile);
            out << '}';
        });
        out << ",\"events\":";
        writeArray(out, tick.events, [&](const auto& event) {
            std::visit([&](const auto& value) {
                if constexpr (std::is_same_v<std::decay_t<decltype(value)>, CommandReceipt>) {
                    out << "{\"receipt\":" << value.sequence << ',';
                } else {
                    out << '{';
                }
                out << "\"action_sequence\":" << value.actionSequence
                    << ",\"outcome\":" << static_cast<int>(value.outcome) << '}';
            }, event);
        });
        if (tick.combat) {
            const auto& combat = *tick.combat;
            out << ",\"equipment_revision\":" << combat.owner.equipmentRevision << ",\"equipment\":";
            writeSlots(out, combat.owner.equipment);
            out << ",\"health\":[" << combat.owner.health.current << ',' << combat.owner.health.maximum
                << "],\"combat_xp\":[" << combat.owner.attack.experience << ',' << combat.owner.strength.experience
                << ',' << combat.owner.defence.experience << ',' << combat.owner.hitpoints.experience << ']'
                << ",\"npcs\":";
            writeArray(out, combat.npcs, [&](const auto& npc) {
                out << "{\"id\":" << npc.ref.id << ",\"generation\":" << npc.ref.generation
                    << ",\"definition\":" << npc.definitionId << ",\"phase\":" << static_cast<int>(npc.phase)
                    << ",\"health\":[" << npc.health.current << ',' << npc.health.maximum << "],\"tile\":";
                writeTile(out, npc.tile);
                out << '}';
            });
            out << ",\"combat_events\":";
            writeArray(out, tick.combatEvents, [&](const auto& event) {
                std::visit([&](const auto& value) {
                    if constexpr (std::is_same_v<std::decay_t<decltype(value)>, MeleeSwing>) {
                        out << "{\"serial\":" << value.serial << ",\"attacker\":";
                        writeActor(out, value.attacker);
                        out << ",\"target\":";
                        writeActor(out, value.target);
                        out << ",\"weapon\":" << value.weaponItemId << ",\"damage\":" << value.appliedDamage
                            << ",\"health_after\":" << value.targetHealthAfter;
                    } else {
                        out << "{\"actor\":";
                        writeActor(out, value.actor);
                        out << ",\"phase\":" << static_cast<int>(value.phase) << ",\"tile\":";
                        writeTile(out, value.tile);
                    }
                    out << '}';
                }, event);
            });
        }
        out << '}' << std::endl;
    }

    void observe(bool skilling, bool live)
    {
        PacketDecoder frames;
        GameplayTickDecoder ticks(skilling);
        std::array<std::uint8_t, 4096> bytes{};
        bool greeted = false;
        std::uint32_t owner = 0;
        bool pendingTick = false;
        bool observedTick = false;

        for (;;) {
            const auto count = ::read(STDIN_FILENO, bytes.data(), bytes.size());
            if (count == 0) {
                break;
            }
            if (count < 0) {
                if (errno == EINTR) {
                    continue;
                }
                throw std::runtime_error("Could not read observed stream");
            }
            frames.append(std::span(bytes).first(static_cast<std::size_t>(count)));
            while (auto frame = frames.next()) {
                if (!greeted) {
                    const auto hello = decodeServerHello(*frame);
                    if (!hello.accepted || hello.protocolVersion != ProtocolVersion) {
                        throw std::runtime_error("Expected an accepted server hello for the current protocol");
                    }
                    greeted = true;
                } else if (owner == 0) {
                    owner = decodeWorldJoined(*frame).selfId;
                } else if (auto tick = ticks.accept(*frame)) {
                    if (tick->owner.playerId != owner) {
                        throw std::runtime_error("Completed tick has the wrong recipient");
                    }
                    pendingTick = false;
                    observedTick = true;
                    writeTick(std::cout, *tick);
                } else {
                    pendingTick = true;
                }
            }
        }
        // Closing a live relay can cut off the next tick. Every published tick
        // is still complete, and offline decoding keeps strict EOF validation.
        if ((!live || !observedTick) && (!owner || frames.hasPendingBytes() || pendingTick)) {
            throw std::runtime_error("Observed stream ended before admission or inside a gameplay tick");
        }
    }
}

int main(int argc, char** argv)
{
    bool skilling = false;
    bool live = false;
    for (int i = 1; i < argc; ++i) {
        const std::string_view option = argv[i];
        if (option == "--skilling" && !skilling) {
            skilling = true;
        } else if (option == "--live" && !live) {
            live = true;
        } else {
            std::cerr << "Usage: eldoria_review_ticks [--skilling] [--live] < server.stream\n";
            return 2;
        }
    }
    try {
        observe(skilling, live);
    } catch (const std::exception& error) {
        std::cerr << "Tick observer: " << error.what() << '\n';
        return 1;
    }
}
