#pragma once

#include "live/LiveConnection.h"

namespace eld::forge::live {

class Descriptor {
public:
    explicit Descriptor(int value = -1) noexcept : value_(value) {}
    ~Descriptor();
    Descriptor(Descriptor&& other) noexcept;
    Descriptor(const Descriptor&) = delete;
    Descriptor& operator=(const Descriptor&) = delete;
    int get() const noexcept { return value_; }
    void interrupt() const noexcept;

private:
    int value_;
};

class Listener {
public:
    explicit Listener(std::filesystem::path path);
    ~Listener();
    Descriptor accept() const;

private:
    std::filesystem::path path_;
    Descriptor lock_;
    Descriptor socket_;
};

void requirePrivateDirectory(const std::filesystem::path& path);
LiveReply receive(int socket);
void send(int socket, const LiveReply& reply);

}
