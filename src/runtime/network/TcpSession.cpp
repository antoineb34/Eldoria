#include "TcpSession.h"

#include <chrono>
#include <span>
#include <utility>

namespace eld::network
{
    namespace
    {
        constexpr auto IoTimeout = std::chrono::seconds(5);
    }

    TcpSession::TcpSession(asio::ip::tcp::socket socket)
        : socket_(std::move(socket)),
          readDeadline_(socket_.get_executor()),
          writeDeadline_(socket_.get_executor())
    {
    }

    void TcpSession::setPacketHandler(PacketHandler handler)
    {
        packetHandler_ = std::move(handler);
    }

    void TcpSession::setCloseHandler(CloseHandler handler)
    {
        closeHandler_ = std::move(handler);
    }

    void TcpSession::start()
    {
        if (!closed_) {
            read();
        }
    }

    bool TcpSession::send(std::vector<std::uint8_t> frame)
    {
        if (closed_ || closeAfterWritesReason_) {
            return false;
        }
        if (frame.empty() || frame.size() > MaxQueuedBytes - queuedBytes_) {
            close("send queue limit");
            return false;
        }

        queuedBytes_ += frame.size();
        const bool idle = writeQueue_.empty();
        writeQueue_.push_back(std::move(frame));
        if (idle) {
            writeNext();
        }
        return true;
    }

    void TcpSession::close(std::string reason)
    {
        if (closed_) {
            return;
        }

        closed_ = true;
        readDeadline_.cancel();
        writeDeadline_.cancel();
        std::error_code ignored;
        socket_.close(ignored);

        // An outstanding async_write still refers to the front buffer.
        // Keep it alive with the session until the completion releases it.
        if (auto handler = std::move(closeHandler_)) {
            handler(reason);
        }
    }

    void TcpSession::closeAfterWrites(std::string reason)
    {
        if (closed_ || closeAfterWritesReason_) {
            return;
        }
        if (writeQueue_.empty()) {
            close(std::move(reason));
            return;
        }
        closeAfterWritesReason_ = std::move(reason);
        readDeadline_.cancel();
    }

    void TcpSession::writeNext()
    {
        auto self = shared_from_this();
        writeDeadline_.expires_after(IoTimeout);
        writeDeadline_.async_wait([self](const std::error_code& error) {
            if (!error && !self->writeQueue_.empty() &&
                self->writeDeadline_.expiry() <= std::chrono::steady_clock::now()) {
                self->close("write timed out");
            }
        });

        asio::async_write(socket_, asio::buffer(writeQueue_.front()),
            [self](const std::error_code& error, std::size_t) {
                if (self->closed_) {
                    return;
                }
                self->writeDeadline_.cancel();
                if (error) {
                    self->close("write: " + error.message());
                    return;
                }

                self->queuedBytes_ -= self->writeQueue_.front().size();
                self->writeQueue_.pop_front();
                if (!self->writeQueue_.empty()) {
                    self->writeNext();
                } else if (self->closeAfterWritesReason_) {
                    self->close(std::move(*self->closeAfterWritesReason_));
                }
            });
    }

    void TcpSession::updateReadDeadline(bool completedFrame)
    {
        const bool pending = decoder_.hasPendingBytes();
        if (readDeadlineArmed_ && (!pending || completedFrame)) {
            readDeadline_.cancel();
            readDeadlineArmed_ = false;
        }
        if (pending && !readDeadlineArmed_) {
            readDeadlineArmed_ = true;
            readDeadline_.expires_after(IoTimeout);
            readDeadline_.async_wait([self = shared_from_this()](const std::error_code& error) {
                if (!error && self->readDeadlineArmed_ && !self->closeAfterWritesReason_ &&
                    self->readDeadline_.expiry() <= std::chrono::steady_clock::now()) {
                    self->close("incomplete frame timed out");
                }
            });
        }
    }

    void TcpSession::read()
    {
        socket_.async_read_some(asio::buffer(readBuffer_),
            [self = shared_from_this()](const std::error_code& error, std::size_t bytesRead) {
                if (self->closed_ || self->closeAfterWritesReason_) {
                    return;
                }
                if (error) {
                    self->close(self->decoder_.hasPendingBytes()
                        ? "read ended with an incomplete frame"
                        : "read: " + error.message());
                    return;
                }
                try {
                    self->decoder_.append(std::span(self->readBuffer_).first(bytesRead));
                    bool completedFrame = false;
                    while (auto packet = self->decoder_.next()) {
                        completedFrame = true;
                        if (self->packetHandler_) {
                            self->packetHandler_(*packet);
                        }
                        if (self->closed_ || self->closeAfterWritesReason_) {
                            return;
                        }
                    }
                    self->updateReadDeadline(completedFrame);
                } catch (const std::exception& exception) {
                    self->close("protocol: " + std::string(exception.what()));
                    return;
                }
                self->read();
            });
    }
}
