#include "diagnostics/DiagnosticsPanel.h"

#include <algorithm>
#include <chrono>

#include <imgui.h>

#include "live/LiveConnection.h"

namespace eld::elforge {
namespace {
using namespace std::chrono_literals;
namespace diag = forge::diagnostics;
using nlohmann::json;

void text(const std::string& value) { ImGui::TextUnformatted(value.c_str()); }

}

DiagnosticsPanel::DiagnosticsPanel(std::filesystem::path socket)
    : worker_([this,socket=std::move(socket)](std::stop_token stop) { run(stop,socket); }) {}

void DiagnosticsPanel::run(std::stop_token stop, const std::filesystem::path& socket) {
    while (!stop.stop_requested()) {
        diag::Filter filter;
        {
            std::unique_lock lock(mutex_);
            changed_.wait(lock, stop, [&] { return active_; });
            if (stop.stop_requested()) break;
            filter = filter_;
        }
        auto view = std::make_shared<View>();
        try {
            const auto location = forge::LiveConnection(socket,2s).request({{"op","diagnostics-location"}}).document;
            if (!location.value("enabled",false)) throw std::runtime_error("Live Forge diagnostics is unavailable");
            view->status = forge::LiveConnection(socket,2s).request({{"op","status"},{"client","elforge-observer"}}).document;
            view->dropped = location.value("dropped",std::uint64_t{});
            auto retention = diag::Retention::fromEnvironment();
            retention.hours = location.value("retention_hours",retention.hours);
            const auto snapshot = diag::EventStore::read(location.at("directory").get<std::string>(),retention);
            view->session = snapshot.session;
            auto events = diag::filterEvents(snapshot,filter);
            view->report = diag::analyze(events);
            constexpr std::size_t visible = 500;
            const auto first = events.size() > visible ? events.end() - visible : events.begin();
            view->timeline.assign(std::make_move_iterator(first),std::make_move_iterator(events.end()));
        } catch (const std::exception& error) {
            view->error = error.what();
        }
        {
            std::unique_lock lock(mutex_);
            latest_ = std::move(view);
            changed_.wait_for(lock,stop,2s,[&] { return !active_; });
        }
    }
}

void DiagnosticsPanel::refresh(bool active) {
    std::lock_guard lock(mutex_);
    if (active_ != active) {
        active_ = active;
        changed_.notify_all();
    }
    filter_.agent = agent_.data();
    filter_.target = target_.data();
    filter_.operation = operation_.data();
    filter_.category = category_.data();
    filter_.source = source_.data();
    filter_.status = status_.data();
    if (!paused_) displayed_ = latest_;
}

void DiagnosticsPanel::overview(const View& view) {
    const auto& report = view.report;
    text("Session " + view.session);
    ImGui::Text("%zu events  |  %zu operations  |  %zu failures  |  %zu incomplete",
        report.at("event_count").get<std::size_t>(), report.at("operations").get<std::size_t>(),
        report.at("failed_operations").get<std::size_t>(), report.at("incomplete_operations").size());
    if (view.dropped) ImGui::Text("%llu events dropped by the active service",
        static_cast<unsigned long long>(view.dropped));
    text("Sources " + report.at("by_source").dump());
    if (ImGui::CollapsingHeader("Connected agents",ImGuiTreeNodeFlags_DefaultOpen)) {
        for (const auto& agent : view.status.value("agents",json::array())) {
            const auto name = agent.value("agent","");
            auto line = name + (agent.value("connected",false) ? "  |  active" : "  |  away");
            const auto stats = report.at("agents").find(name);
            if (stats != report.at("agents").end() && (*stats)["last_reported_annotation"].is_object()) {
                const auto& annotation = (*stats)["last_reported_annotation"];
                line += "  |  reported " + annotation.value("kind","") + " " + annotation.value("code","");
            }
            text(line);
        }
    }
    if (ImGui::CollapsingHeader("Agent comparison",ImGuiTreeNodeFlags_DefaultOpen)) {
        for (const auto& [name,row] : report.at("agents").items()) {
            ImGui::Text("%s  |  %zu commands  |  %.1f%% failures  |  %zu inspections  |  %zu captures/picks",
                name.c_str(),row.at("commands").get<std::size_t>(),row.at("failure_rate").get<double>() * 100.0,
                row.at("inspections").get<std::size_t>(),row.at("captures_and_picks").get<std::size_t>());
        }
    }
    if (ImGui::CollapsingHeader("Draft progress",ImGuiTreeNodeFlags_DefaultOpen)) {
        const auto drafts = view.status.value("drafts",json::object());
        for (const auto& [name,draft] : drafts.items()) {
            text(name + "  |  " + draft.value("owner","") + "  |  revision " + draft.at("revision").dump() +
                 (draft.value("delivered",false) ? "  |  delivered" : ""));
        }
    }
    if (ImGui::CollapsingHeader("Command counts")) {
        for (const auto& [name,count] : report.at("commands").items()) text(name + "  |  " + count.dump());
    }
}

void DiagnosticsPanel::timeline(const View& view) {
    ImGui::BeginChild("Timeline",ImVec2(0,240),true);
    for (auto entry = view.timeline.rbegin(); entry != view.timeline.rend(); ++entry) {
        const auto& event = *entry;
        const auto label = event.at("timestamp_ms").dump() + "  " + event.value("status","") + "  " +
            event.value("agent",event.value("source","")) + "  " + event.value("command","") + "  " +
            event.value("target","") + (event.contains("duration_us") ? "  " + event.at("duration_us").dump() + " µs" : "");
        const auto index = static_cast<int>(entry - view.timeline.rbegin());
        ImGui::PushID(index);
        const auto id = event.value("operation_id","") + "/" + event.value("kind","") + "/" + event.value("status","");
        if (ImGui::Selectable(label.c_str(),selected_ == id)) {
            selected_ = id;
            selectedEvent_ = event;
        }
        ImGui::PopID();
    }
    ImGui::EndChild();
    if (!selectedEvent_.is_null()) text(selectedEvent_.dump(2));
}

void DiagnosticsPanel::renderUi() {
    if (ImGui::IsKeyPressed(ImGuiKey_F9,false)) open_ = !open_;
    if (!open_) {
        refresh(false);
        return;
    }
    ImGui::SetNextWindowSize(ImVec2(780,610),ImGuiCond_FirstUseEver);
    if (ImGui::Begin("Forge diagnostics",&open_)) {
        ImGui::Checkbox("Pause feed",&paused_);
        ImGui::SameLine();
        ImGui::TextDisabled("F9");
        ImGui::InputText("Agent",agent_.data(),agent_.size());
        ImGui::InputText("Draft target",target_.data(),target_.size());
        ImGui::InputText("Operation or command",operation_.data(),operation_.size());
        ImGui::InputText("Category",category_.data(),category_.size());
        ImGui::InputText("Source",source_.data(),source_.size());
        ImGui::InputText("Event status",status_.data(),status_.size());
        refresh(open_ && !paused_);
        if (!displayed_) text("Waiting for diagnostic data");
        else if (!displayed_->error.empty()) text(displayed_->error);
        else if (ImGui::BeginTabBar("Diagnostic views")) {
            if (ImGui::BeginTabItem("Session")) { overview(*displayed_); ImGui::EndTabItem(); }
            if (ImGui::BeginTabItem("Timeline")) { timeline(*displayed_); ImGui::EndTabItem(); }
            if (ImGui::BeginTabItem("Errors")) {
                for (auto entry = displayed_->timeline.rbegin(); entry != displayed_->timeline.rend(); ++entry) {
                    if (entry->value("status","") != "error") continue;
                    const auto error = entry->value("error",json{{"message","Socket communication failed"}});
                    text(entry->value("agent",entry->value("source","")) + "  |  " + entry->value("command","") +
                         "  |  " + error.value("message",""));
                }
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("Performance")) {
                const auto& perf = displayed_->report.at("performance");
                text("Process peak RSS " + perf.at("process_peak_rss_kib").dump() + " KiB");
                text("Region geometry cache " + perf.at("region_geometry_cache").dump());
                for (const auto& [name,row] : perf.at("stages").items()) {
                    text(name + "  |  " + row.at("count").dump() + " calls  |  " + row.at("total_us").dump() +
                         " µs total  |  " + row.at("max_us").dump() + " µs max");
                }
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("Findings")) {
                for (const auto& entry : displayed_->report.at("findings")) {
                    text(entry.at("code").get<std::string>() + "  |  " + entry.at("agent").get<std::string>() +
                         "  |  " + entry.at("target").get<std::string>() + "  |  " + entry.at("measured").dump() +
                         " " + entry.at("unit").get<std::string>() + " (threshold " + entry.at("threshold").dump() + ")");
                }
                ImGui::EndTabItem();
            }
            ImGui::EndTabBar();
        }
    } else refresh(false);
    ImGui::End();
}

}
