#include "live/LiveService.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <csignal>
#include <deque>
#include <iostream>
#include <mutex>
#include <stdexcept>
#include <thread>

#include <poll.h>

#include "diagnostics/Telemetry.h"
#include "image/PngWriter.h"
#include "live/LiveWorkspace.h"
#include "live/PlaytestBridge.h"
#include "session/Validation.h"

namespace eld::forge {
namespace {
using Json = nlohmann::json;
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;
namespace diag = diagnostics;

diag::Source source(const Json& request) {
    if (request.is_object() && !request.contains("session") &&
        request.contains("client") && request["client"] == "elforge-observer") return diag::Source::Observer;
    return diag::Source::Unattributed;
}

bool suppressDiagnostic(const Json& request) {
    if (!request.is_object() || !request.contains("op")) return false;
    const auto& op = request["op"];
    return op == "diagnostics-location" || ((op == "events" || op == "status") && source(request) == diag::Source::Observer) ||
        (op == "wait" && (source(request) == diag::Source::Observer ||
                          (request.contains("client") && request["client"] == "forge-auto-wait")));
}

std::unique_ptr<live::Workspace> openWorkspace(const LiveServiceOptions& options, diag::Telemetry& telemetry) {
    const auto id = telemetry.identify();
    diag::Operation diagnostic(telemetry, id, diag::Source::Service, {{"op","start"}});
    try {
        auto workspace = std::make_unique<live::Workspace>(options);
        if (diagnostic.active()) {
            diagnostic.result("build", diag::buildInformation());
            diagnostic.result("source_snapshot", workspace->status().at("source_snapshot"));
            diagnostic.result("project_configured", !options.project.empty());
        }
        diagnostic.finish({{"ok",true}});
        return workspace;
    } catch (...) {
        diagnostic.failure("io");
        throw;
    }
}

volatile std::sig_atomic_t interrupted = 0;

void interrupt(int) { interrupted = 1; }

class SignalHandlers {
public:
    SignalHandlers() {
        interrupted = 0;
        struct sigaction action{};
        action.sa_handler = interrupt;
        ::sigemptyset(&action.sa_mask);
        ::sigaction(SIGINT, &action, &previousInterrupt_);
        ::sigaction(SIGTERM, &action, &previousTerminate_);
    }
    ~SignalHandlers() {
        ::sigaction(SIGINT, &previousInterrupt_, nullptr);
        ::sigaction(SIGTERM, &previousTerminate_, nullptr);
    }

private:
    struct sigaction previousInterrupt_{};
    struct sigaction previousTerminate_{};
};

template<class Function>
LiveReply replyTo(Function&& action) {
    try {
        return action();
    } catch (const ForgeError& error) {
        std::string_view kind = "operation";
        if (error.kind() == ErrorKind::Conflict) kind = "conflict";
        else if (error.kind() == ErrorKind::Target) kind = "target";
        else if (error.kind() == ErrorKind::Recipe) kind = "recipe";
        else if (error.kind() == ErrorKind::Compilation) kind = "compilation";
        else if (error.kind() == ErrorKind::Publication) kind = "publication";
        return {{{"ok",false},{"category",kind},{"message",error.what()}}, {}};
    } catch (const Json::exception& error) {
        return {{{"ok",false},{"category","recipe"},{"message",error.what()}}, {}};
    } catch (const std::exception& error) {
        return {{{"ok",false},{"category","operation"},{"message",error.what()}}, {}};
    }
}

class Service {
public:
    explicit Service(const LiveServiceOptions& options, bool signals = false)
        : listener_(options.socket), telemetry_(options.state / "diagnostics"),
          workspace_(openWorkspace(options, telemetry_)), status_(workspace_->status()), signals_(signals) {}

    void serve(std::stop_token token = {}) {
        if (started_.exchange(true)) throw std::logic_error("Forge host is single-use");
        const std::stop_callback shutdown(token, [this] { stop(); });
        {
            std::jthread receiver([this] { receive(); });
            std::jthread validator([this] { work(false); });
            try {
                work(true);
            } catch (...) {
                stop();
                throw;
            }
            stop();
        }
        diag::Operation diagnostic(telemetry_, telemetry_.identify(), diag::Source::Service, {{"op","stop"}});
        if (const auto* store = telemetry_.store()) diagnostic.result("dropped", store->dropped());
        diagnostic.finish({{"ok",true}});
    }

    void requestStop() noexcept { stop(); }

    void setPlaytestHandler(LiveServiceHost::PlaytestHandler handler) {
        if (started_) throw std::logic_error("Register playtests before starting the Forge host");
        playtests_.setHandler(std::move(handler));
    }

    void pumpPlaytest() { playtests_.pump(); }

    bool access(const std::function<void(live::Workspace&)>& action, bool nonblocking) {
        std::unique_lock lock(workspaceLock_, std::defer_lock);
        if (nonblocking) {
            if (!lock.try_lock()) return false;
        } else lock.lock();
        if (closing_) throw std::runtime_error("Forge host is stopping");
        try {
            action(*workspace_);
        } catch (...) {
            // A callback may have accepted a mutation before throwing.
            try { updateStatus(true); } catch (...) {}
            throw;
        }
        updateStatus(true);
        return true;
    }

private:
    struct Operation {
        std::uint64_t id;
        Json request;
        std::string state = "queued";
        std::shared_ptr<const LiveReply> reply;
        diag::OperationIdentity identity;
        Clock::time_point queued;
        diag::Source source;
    };

    struct Client {
        std::shared_ptr<std::atomic_bool> done;
        std::jthread thread;
    };

    void stop() noexcept {
        closing_ = true;
        playtests_.stop();
        changed_.notify_all();
    }

    void receive() {
        std::vector<Client> clients;
        try {
            while (!closing_ && !(signals_ && interrupted)) {
                std::erase_if(clients, [](const auto& client) { return client.done->load(); });
                auto socket = listenerReady();
                if (socket.get() == -1) continue;
                if (clients.size() >= 32) {
                    diag::Operation diagnostic(telemetry_, telemetry_.identify(), diag::Source::Service, {{"op","request"}});
                    diagnostic.failure("busy","Forge connection limit reached");
                    live::send(socket.get(), {{{"ok",false},{"category","busy"},{"message","Forge connection limit reached"}},{}});
                    continue;
                }
                auto done = std::make_shared<std::atomic_bool>(false);
                clients.push_back({done, std::jthread([this, done, socket = std::move(socket)](std::stop_token stop) {
                    const std::stop_callback interruptRead(stop, [&socket] { socket.interrupt(); });
                    try {

                        while (!stop.stop_requested() && !closing_) {
                            if (!serveClient(socket.get())) break;
                        }
                    } catch (const std::exception&) {
                        // Keep the request failure local to this client thread.
                    }
                    *done = true;
                })});
            }
        } catch (const std::exception& error) {
            std::cerr << "Forge listener: " << error.what() << '\n';
        }
        stop();
    }

    bool serveClient(int socket) {
        eld::diagnostics::Profile transport;
        LiveReply input;
        try {
            const eld::diagnostics::ProfileBinding binding(telemetry_.store() ? &transport : nullptr);
            input = live::receive(socket);
        } catch (const std::exception&) {
            return false;
        }

        const auto id = suppressDiagnostic(input.document) ? diag::OperationIdentity{} : telemetry_.identify();
        diag::Operation diagnostic(telemetry_, id, source(input.document), input.document);
        const auto reply = replyTo([&] {
            if (!input.attachment.empty()) throw ForgeError(ErrorKind::Recipe,"Forge requests do not accept attachments");
            return dispatch(input.document, diagnostic, id);
        });
        const bool queued = reply.document.value("state","") == "queued" &&
            (!input.document.contains("op") || input.document["op"] != "wait");
        if (queued) diagnostic.defer();
        else diagnostic.finish(reply.document, reply.attachment.size());
        bool failed = false;
        try {
            const eld::diagnostics::ProfileBinding binding(diagnostic.active() ? &transport : nullptr);
            live::send(socket, reply);
        } catch (const std::exception&) {
            // A disconnected client may retry its journalled mutation.
            failed = true;
        }
        diagnostic.transport(transport, failed);
        return !failed;
    }

    live::Descriptor listenerReady() {
        return listener_.accept();
    }

    void event(Json event) {
        event["event"] = ++event_;
        events_.push_back(std::move(event));
        if (events_.size() > 128) events_.pop_front();
        changed_.notify_all();
    }

    Json operationStatus(const Operation& operation) const {
        auto result = Json{{"operation",operation.id},{"kind",operation.request.at("op")},
            {"draft",operation.request.value("draft","")},{"state",operation.state}};
        if (operation.reply) {
            result["ok"] = operation.reply->document.value("ok",false);
            result["operation_duration_us"] = operation.reply->document.at("operation_duration_us");
            if (auto message = operation.reply->document.find("message"); message != operation.reply->document.end()) {
                result["message"] = *message;
            }
        }
        return result;
    }

    void updateStatus(bool announce) {
        auto status = workspace_->status();
        std::lock_guard lock(mutex_);
        if (announce && status.at("change") != status_.at("change")) {
            for (const auto& agent : status.at("agents")) {
                const auto& notice = agent.at("last_handoff");
                if (notice.is_object() && notice.at("change") > status_.at("change")) {
                    auto message = notice;
                    message["type"] = "handoff";
                    event(std::move(message));
                }
            }
            event({{"type","workspace"},{"change",status.at("change")},{"world",status.at("world")}});
        }
        status_.swap(status);
    }

    LiveReply dispatch(const Json& input, diag::Operation& diagnostic, const diag::OperationIdentity& identity) {
        const auto op = input.at("op").get<std::string>();
        if (op == "playtest") {
            diagnostic.started();
            std::string agent;
            {
                // Brief UI refreshes also read the workspace every frame.
                // Give those readers a chance to finish before reporting busy.
                std::unique_lock lock(workspaceLock_, 200ms);
                if (!lock) throw ForgeError(ErrorKind::Conflict, "Workspace busy. Retry the playtest request");
                agent = workspace_->playtestAgent(input);
            }
            // Only the requesting connection waits. The editor may need to
            // acquire the workspace again while pinning a launch snapshot.
            return playtests_.request(agent, input);
        }
        if (op == "diagnostics-location") {
            const auto* store = telemetry_.store();
            return {{{"ok",true},{"enabled",store != nullptr},
                     {"directory",store ? store->directory().string() : ""},
                     {"dropped",store ? store->dropped() : 0},
                     {"retention_hours",diag::Retention::fromEnvironment().hours}}, {}};
        }
        if (op == "status" || op == "events") {
            if (std::unique_lock lock(workspaceLock_, std::try_to_lock); lock.owns_lock()) {
                if (input.contains("session")) workspace_->run({{"op","status"},{"session",input.at("session")}});
                updateStatus(false);
            }
            std::unique_lock lock(mutex_);
            const auto after = input.value("after",std::uint64_t{0});
            if (op == "events" && after == event_) {
                const auto timeout = std::min(input.value("timeout_ms",0u), 20000u);
                changed_.wait_for(lock, std::chrono::milliseconds(timeout), [&] { return event_ != after || closing_; });
            }
            if (op == "status" && (input.value("compact", false) || input.contains("draft"))) {
                auto status = live::compactStatus(status_, input);
                status["event"] = event_;
                return {std::move(status), {}};
            }
            auto status = status_;
            status["event"] = event_;
            status["events"] = Json::array();
            status["errors"] = Json::array();
            status["operations"] = Json::array();
            for (const auto& event : events_) {
                if (event.at("event").get<std::uint64_t>() > after) status["events"].push_back(event);
                if (event.at("type") == "error") status["errors"].push_back(event);
            }
            for (const auto& operation : operations_) status["operations"].push_back(operationStatus(*operation));
            return {std::move(status),{}};
        }
        if (op == "wait") {
            std::unique_lock lock(mutex_);
            const auto id = input.at("operation").get<std::uint64_t>();
            const auto found = std::ranges::find(operations_, id, [](const auto& operation) { return operation->id; });
            if (found == operations_.end()) throw ForgeError(ErrorKind::Target,"Forge operation is absent or has expired");
            const auto operation = *found;
            diagnostic.correlate(operation->identity.correlation);
            const auto timeout = std::min(input.value("timeout_ms",0u), 20000u);
            changed_.wait_for(lock, std::chrono::milliseconds(timeout), [&] { return operation->reply || closing_; });
            if (operation->reply) return *operation->reply;
            return {{{"ok",true},{"state",operation->state},{"operation",id}},{}};
        }
        if (op == "capture" || op == "pick" || op == "deliver" ||
            op == "preview_set" || op == "commit_set" || op == "compensate" || op == "prepare_release" ||
            (op == "inspect" && input.value("query","") == "validate")) {
            std::lock_guard lock(mutex_);
            while (operations_.size() >= 16) {
                const auto finished = std::ranges::find_if(operations_, [](const auto& job) { return job->reply != nullptr; });
                if (finished == operations_.end()) throw ForgeError(ErrorKind::Operation,"Forge operation queue is full");
                operations_.erase(finished);
            }
            auto operation = std::make_shared<Operation>(Operation{
                .id=++operation_, .request=input, .identity=identity, .queued=Clock::now(), .source=source(input)});
            diagnostic.queue("queued", operation->id, std::ranges::count_if(operations_, [](const auto& entry) {
                return entry->state == "queued";
            }) + 1);
            operations_.push_back(operation);
            event({{"type","operation"},{"operation",operationStatus(*operation)}});
            return {{{"ok",true},{"state","queued"},{"operation",operation->id}},{}};
        }
        const auto queued = Clock::now();
        std::lock_guard lock(workspaceLock_);
        const auto started = Clock::now();
        diagnostic.started();
        auto document = workspace_->run(input);
        const auto executed = Clock::now();
        // Reads have no journal effects. A preview read can rebuild a dirty scene.
        if ((op != "inspect" && op != "project") ||
            (input.contains("arguments") && input.at("arguments").contains("preview_id")))
            updateStatus(true);
        if (op == "inspect" || op == "project") {
            using Us = std::chrono::microseconds;
            document["timing_us"] = {{"workspace_wait",std::chrono::duration_cast<Us>(started-queued).count()},
                {"read",std::chrono::duration_cast<Us>(executed-started).count()},
                {"status",std::chrono::duration_cast<Us>(Clock::now()-executed).count()}};
        }
        if (!document.value("ok",false)) {
            std::lock_guard eventsLock(mutex_);
            event({{"type","error"},{"agent",document.value("agent","")},{"message",document.at("message")}});
        }
        if (op == "project" && document.contains("result") && document.at("result").contains("png")) {
            auto& result = document.at("result");
            auto bytes = std::move(result.at("png").get_binary());
            result.erase("png");
            return {std::move(document),std::move(bytes)};
        }
        return {std::move(document),{}};
    }

    void work(bool render) {
        std::optional<CaptureRenderer> renderer;
        while (!closing_ && !(signals_ && interrupted)) {
            std::shared_ptr<Operation> operation;
            std::size_t depth = 0;
            {
                std::unique_lock lock(mutex_);
                changed_.wait_for(lock, 100ms, [&] {
                    for (auto& pending : operations_) {
                        if (pending->state != "queued") continue;
                        const auto op = pending->request.at("op");
                        if ((op == "capture" || op == "pick") != render) continue;
                        operation = pending;
                        return true;
                    }
                    return closing_.load();
                });
                if (!operation) continue;
                operation->state = "running";
                depth = std::ranges::count_if(operations_, [](const auto& entry) { return entry->state == "queued"; });
                event({{"type","operation"},{"operation",operationStatus(*operation)}});
            }
            const auto started = Clock::now();
            diag::Operation diagnostic(telemetry_, operation->identity, operation->source, operation->request, operation->queued);
            diagnostic.queue("running", operation->id, depth);
            auto result = replyTo([&] {
                if (!render) {
                    std::lock_guard lock(workspaceLock_);
                    if (diagnostic.active()) diag::Operation::count("workspace_wait_us",
                        std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - started).count());
                    auto document = workspace_->run(operation->request);
                    updateStatus(true);
                    return LiveReply{std::move(document),{}};
                }
                if (!renderer) renderer.emplace();
                return captureOperation(operation->request, *renderer);
            });
            result.document["operation"] = operation->id;
            result.document["state"] = result.document.value("ok",false) ? "completed" : "failed";
            result.document["operation_duration_us"] =
                std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - started).count();
            diagnostic.finish(result.document, result.attachment.size());
            {
                std::lock_guard lock(mutex_);
                operation->state = result.document.at("state").get<std::string>();
                operation->reply = std::make_shared<const LiveReply>(std::move(result));
                operation->request.erase("session");
                event({{"type","operation"},{"operation",operationStatus(*operation)}});
            }
        }
    }

    LiveReply captureOperation(const Json& request, CaptureRenderer& renderer) {
        const auto start = Clock::now();
        std::optional<std::pair<graphics::RgbaImage, std::uint64_t>> image;
        std::optional<std::pair<CaptureScene, CaptureRequest>> snapshot;
        std::uint64_t projectRevision = 0;
        {
            std::lock_guard lock(workspaceLock_);
            if (diag::Operation::enabled()) {
                diag::Operation::count("workspace_wait_us",
                    std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - start).count());
                workspace_->observeCapture(request);
            }
            const diag::Scope prepare(diag::Stage::ScenePreparation);
            const auto op = request.at("op");
            if (op == "capture") image = workspace_->imageCapture(request);
            if (!image) snapshot = workspace_->prepareCapture(request);
            projectRevision = workspace_->projectRevision();
        }
        const auto prepared = Clock::now();
        Json meta{{"ok",true},{"project_revision",projectRevision}};
        if (request.at("op") == "pick") {
            meta["result"] = pickCapture(snapshot->first, snapshot->second,
                                         request.at("x").get<float>(), request.at("y").get<float>());
            return {std::move(meta),{}};
        }
        graphics::RgbaImage color;
        if (image) {
            meta["revision"] = image->second;
            color = std::move(image->first);
        } else {
            auto result = renderer.render(snapshot->first, snapshot->second);
            meta["capture"] = captureMetadata(snapshot->first,snapshot->second,result);
            if (snapshot->first.origin) {
                const auto focus = snapshot->second.focus.value_or(snapshot->first.focus.value());
                meta["focus"] = {focus.x,focus.y,focus.z};
            }
            color = std::move(result.color);
        }
        const auto rendered = Clock::now();
        auto png = graphics::PngWriter{}.encode(color);
        meta["scene_us"] = std::chrono::duration_cast<std::chrono::microseconds>(prepared - start).count();
        meta["render_us"] = std::chrono::duration_cast<std::chrono::microseconds>(rendered - prepared).count();
        meta["png_us"] = std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - rendered).count();
        if (diag::Operation::enabled()) {
            try {
                diag::Operation::capture(meta.value("capture",Json::object()),color.bytes());
            } catch (...) {}
        }
        return {std::move(meta), std::move(png)};
    }

    live::PlaytestBridge playtests_;
    live::Listener listener_;
    diag::Telemetry telemetry_;
    std::unique_ptr<live::Workspace> workspace_;
    std::timed_mutex workspaceLock_;
    std::mutex mutex_;
    std::condition_variable changed_;
    std::atomic_bool closing_ = false;
    Json status_;
    bool signals_ = false;
    std::atomic_bool started_ = false;
    std::uint64_t event_ = 0;
    std::uint64_t operation_ = 0;
    std::deque<Json> events_;
    std::deque<std::shared_ptr<Operation>> operations_;
};

}

namespace {
LiveServiceOptions validatedOptions(const LiveServiceOptions& options) {
    const auto source = std::filesystem::canonical(options.cache);
    for (const auto& path : {options.state, options.socket}) {
        const auto location = std::filesystem::weakly_canonical(path);
        const auto relative = location.lexically_relative(source);
        if (!relative.empty() && *relative.begin() != "..") {
            throw std::invalid_argument("Keep live Forge journal and socket outside the native source cache");
        }
    }
    live::requirePrivateDirectory(options.state);
    return options;
}
}

struct LiveServiceHost::Impl {
    explicit Impl(const LiveServiceOptions& options) : service(validatedOptions(options)) {}
    Service service;
};
LiveServiceHost::LiveServiceHost(const LiveServiceOptions& options)
    : impl_(std::make_unique<Impl>(options)) {}
LiveServiceHost::~LiveServiceHost() = default;
void LiveServiceHost::run(std::stop_token token) { impl_->service.serve(token); }
void LiveServiceHost::stop() noexcept { impl_->service.requestStop(); }
void LiveServiceHost::setPlaytestHandler(PlaytestHandler handler) {
    impl_->service.setPlaytestHandler(std::move(handler));
}
void LiveServiceHost::pumpPlaytest() { impl_->service.pumpPlaytest(); }
void LiveServiceHost::access(const std::function<void(live::Workspace&)>& action) {
    impl_->service.access(action, false);
}
bool LiveServiceHost::tryAccess(const std::function<void(live::Workspace&)>& action) {
    return impl_->service.access(action, true);
}

void serveLiveForge(const LiveServiceOptions& options) {
    const SignalHandlers handlers;
    Service service(validatedOptions(options), true);
    std::cout << "Forge listening at " << options.socket.string() << std::endl;
    service.serve();
}

}
