#include "Publisher.h"

#include <array>
#include <iostream>
#include <sys/random.h>
#include <termios.h>

namespace {
using namespace eld::publisher;

// Read and write the controlling terminal only. The account and filesystem
// checks are the authority boundary. This prompt records intent for one review.
void confirm(const Json& review) {
    Descriptor terminal(::open("/dev/tty", O_RDWR | O_NOCTTY | O_CLOEXEC | O_NOFOLLOW));
    const int tty = terminal.get();
    termios attributes{};
    require(tty >= 0 && ::tcgetpgrp(tty) == ::getpgrp() && ::tcgetattr(tty, &attributes) == 0 &&
            (attributes.c_lflag & ICANON), "Publish from the foreground of your own terminal");

    std::array<char, 16> nonce{};
    require(::getrandom(nonce.data(), nonce.size(), 0) == sizeof(nonce), "Unable to create confirmation");
    const auto details = review.dump(2, ' ', true);
    const auto answer = "publish " + eld::forge::contentFingerprint(
        details + std::string(nonce.data(), nonce.size())).substr(0, 12);
    const auto text = "\nReview this committed cache release\n" + details +
        "\nType " + answer + " to install this release, or press Enter to cancel.\n> ";
    require(::tcflush(tty, TCIFLUSH) == 0, "Cannot clear terminal input");
    for (std::size_t offset = 0; offset < text.size();) {
        const auto written = ::write(tty, text.data() + offset, text.size() - offset);
        if (written < 0 && errno == EINTR) continue;
        require(written > 0, "Cannot show release review");
        offset += written;
    }
    std::array<char, 128> response{};
    const auto count = ::read(tty, response.data(), response.size());
    require(count > 0 && std::string_view(response.data(), count) == answer + "\n", "Publication cancelled");
}

void publish(std::string_view name) {
    constexpr auto policy = "/etc/eldoria/publisher.json";
    constexpr off_t maxPolicy = 16384;
    constexpr off_t maxRequest = 16 * 1024 * 1024 + 4096;

    trustedDirectory("/etc/eldoria", 0);
    const LockedFile config(policy, 0, maxPolicy);
    const auto options = settings(parseDocument(config.bytes()));
    const auto target = destination(options.releaseRoot, name);
    const auto path = options.project / ".forge-release.json";
    const LockedFile request(path, options.author, maxRequest);
    request.unlock();

    Candidate candidate(options.releaseRoot);
    const auto review = candidate.build(options.source, parseDocument(request.bytes()), target);
    confirm(review);

    trustedDirectory("/etc/eldoria", 0);
    const LockedFile currentPolicy(policy, 0, maxPolicy);
    currentPolicy.checkSame(config);
    settings(parseDocument(currentPolicy.bytes()));
    const LockedFile current(path, options.author, maxRequest);
    current.checkSame(request);
    candidate.promote(options.source, review, current);
    std::cout << "Installed " << review.at("destination").dump(-1, ' ', true) << '\n';
}
}

int main(int argc, char** argv) {
    ::umask(0077);
    try {
        if (argc != 2) throw std::runtime_error("Usage: elforge-publish RELEASE_NAME");
        publish(argv[1]);
        return 0;
    } catch (const std::exception& error) {
        // A plan may include author-supplied error text. Escape terminal controls.
        std::cerr << "ElForge publisher: " <<
            nlohmann::json(error.what()).dump(-1, ' ', true, nlohmann::json::error_handler_t::replace) << '\n';
        return 1;
    }
}
