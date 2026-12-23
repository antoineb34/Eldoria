#pragma once

namespace eld::client
{
    class GameplaySession
    {
    public:
        virtual ~GameplaySession() = default;

        virtual void update(float deltaTime) = 0;
    };
}
