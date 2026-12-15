#include "TcpClient.h"

#include <stdexcept>
#include <utility>

namespace eld::network
{
    TcpClient::~TcpClient()
    {
        stop();
    }

    void TcpClient::setPacketHandler(TcpSession::PacketHandler handler)
    {
        packetHandler_ = std::move(handler);
    }

    void TcpClient::setCloseHandler(TcpSession::CloseHandler handler)
    {
        closeHandler_ = std::move(handler);
    }

    void TcpClient::connect(const std::string& host, std::uint16_t port)
    {
        if (session_ || io_.stopped()) {
            throw std::logic_error("TcpClient already used");
        }

        asio::ip::tcp::resolver resolver(io_);
        asio::ip::tcp::socket socket(io_);
        asio::connect(socket, resolver.resolve(host, std::to_string(port)));

        session_ = std::make_shared<TcpSession>(std::move(socket));
        session_->setPacketHandler(std::move(packetHandler_));
        session_->setCloseHandler([this](const std::string& reason) {
            connected_ = false;
            if (closeHandler_) {
                closeHandler_(reason);
            }
        });
        connected_ = true;
        session_->start();
        worker_ = std::thread([this] { io_.run(); });
    }

    bool TcpClient::send(std::vector<std::uint8_t> frame)
    {
        const auto size = frame.size();
        if (!connected() || size == 0 || size > TcpSession::MaxQueuedBytes) {
            return false;
        }

        if (postedBytes_.fetch_add(size) > TcpSession::MaxQueuedBytes - size) {
            postedBytes_.fetch_sub(size);
            if (connected_.exchange(false)) {
                asio::post(io_, [this] { session_->close("client send queue limit"); });
            }
            return false;
        }

        asio::post(io_, [this, frame = std::move(frame)]() mutable {
            postedBytes_.fetch_sub(frame.size());
            session_->send(std::move(frame));
        });
        return true;
    }

    bool TcpClient::connected() const noexcept
    {
        return connected_.load();
    }

    void TcpClient::stop()
    {
        connected_ = false;
        io_.stop();
        if (worker_.joinable()) {
            worker_.join();
        }
        if (session_) {
            session_->setCloseHandler({});
            session_->close("client shutdown");
        }
    }
}
