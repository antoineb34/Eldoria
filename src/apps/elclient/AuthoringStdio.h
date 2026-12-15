#pragma once

#include <filesystem>
#include <iosfwd>
#include <optional>
#include <string>

#include "world/Position.h"

namespace eld::client {

class Client;

// The transport borrows the live offline client. Only the SDL thread uses it.
class AuthoringStdio {
public:
    AuthoringStdio(std::ostream& output, std::filesystem::path workspace, std::filesystem::path captures);

    void process(Client& client, bool& running);
    void positionCamera(Client& client) const;
    bool capturePending() const { return capture_.has_value(); }
    void captureFrame(const Client& client);

private:
    struct CameraPose {
        eld::world::WorldPosition position;
        float heading;
        float pitch;
    };

    struct Capture {
        std::string request;
        std::filesystem::path path;
    };

    std::optional<std::string> nextLine();
    void dispatch(Client& client, bool& running, const std::string& request,
                  std::istream& arguments, std::ostream& reply);
    void reply(const std::string& request, bool ok, const std::string& fields);

    std::ostream& output_;
    std::filesystem::path workspace_;
    std::filesystem::path captures_;
    std::string input_;
    bool eof_ = false;
    std::optional<CameraPose> cameraPose_;
    std::optional<Capture> capture_;
};

} // namespace eld::client
