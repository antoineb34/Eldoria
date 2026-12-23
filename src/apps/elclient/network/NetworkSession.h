#pragma once

#include <cstdint>
#include <string>

#include "TcpClient.h"
#include "GameplaySession.h"

namespace eld::client
{
    class NetworkSession final : public GameplaySession
    {
    public:
        void connect(const std::string& host, std::uint16_t port);
        void update(float deltaTime) override;

    private:
        eld::network::TcpClient transport_;
    };
}
