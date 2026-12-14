#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <variant>
#include <vector>

#include "InteractionPackets.h"

namespace eld::elserver
{
    struct DuplicateCommand
    {
        std::uint32_t sequence = 0;
    };

    struct ReceivedCommand
    {
        std::uint32_t playerId = 0;
        std::variant<eld::protocol::GameplayRequest, DuplicateCommand> value;
    };

    // The server executor calls these methods in TCP receive order.
    class GameplayIngress
    {
    public:
        static constexpr std::size_t MaxPendingPerPlayer = 8;
        static constexpr std::size_t MaxPendingCommands = 128;

        enum class Result { Enqueued, InvalidSequence, Full };

        Result enqueue(std::uint32_t playerId, eld::protocol::GameplayRequest request);
        std::vector<ReceivedCommand> take();
        void discard(std::uint32_t playerId);

    private:
        struct PlayerQueue
        {
            std::uint32_t latestSequence = 0;
            std::size_t pending = 0;
        };

        std::map<std::uint32_t, PlayerQueue> players_;
        std::vector<ReceivedCommand> commands_;
    };
}
