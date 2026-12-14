#include "session/GameplayIngress.h"

#include <utility>

namespace eld::elserver
{
    GameplayIngress::Result GameplayIngress::enqueue(
        std::uint32_t playerId, eld::protocol::GameplayRequest request)
    {
        const auto sequence = eld::protocol::commandSequence(request);
        if (playerId == 0 || sequence == 0) {
            return Result::InvalidSequence;
        }

        auto& player = players_[playerId];
        if (sequence > player.latestSequence && sequence - player.latestSequence != 1) {
            return Result::InvalidSequence;
        }
        if (player.pending == MaxPendingPerPlayer || commands_.size() == MaxPendingCommands) {
            return Result::Full;
        }

        if (sequence <= player.latestSequence) {
            commands_.push_back({playerId, DuplicateCommand{sequence}});
        } else {
            commands_.push_back({playerId, std::move(request)});
            player.latestSequence = sequence;
        }
        ++player.pending;
        return Result::Enqueued;
    }

    std::vector<ReceivedCommand> GameplayIngress::take()
    {
        for (const auto& command : commands_) {
            players_.at(command.playerId).pending = 0;
        }
        return std::exchange(commands_, {});
    }

    void GameplayIngress::discard(std::uint32_t playerId)
    {
        std::erase_if(commands_, [playerId](const auto& command) {
            return command.playerId == playerId;
        });
        players_.erase(playerId);
    }
}
