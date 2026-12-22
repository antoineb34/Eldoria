#include "inspection/CacheProfilePanel.h"

#include <algorithm>
#include <chrono>
#include <exception>
#include <string_view>

#include <imgui.h>

#include "inspection/CacheProfile.h"
#include "ui/ElForgeTheme.h"

namespace eld::elforge {
namespace {
using nlohmann::json;
constexpr auto TableFlags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH |
    ImGuiTableFlags_ScrollX | ImGuiTableFlags_ScrollY | ImGuiTableFlags_SizingStretchProp;

void cell(const std::string& text) {
    ImGui::TableNextColumn();
    ImGui::TextWrapped("%s", text.c_str());
}

void issues(const json& entries, std::string_view summary = {}) {
    for (const auto& issue : entries) {
        std::string label = issue.at("code");
        for (const char* key : {"index", "file", "sector"})
            if (issue.contains(key) && !issue.at(key).is_null())
                label += "    " + std::string(key) + " " + issue.at(key).dump();
        ImGui::TextColored(ui::themePalette().danger, "%s", label.c_str());
        const auto& message = issue.at("message").get_ref<const std::string&>();
        if (message != summary) ImGui::TextWrapped("%s", message.c_str());
    }
}

void storage(const json& report) {
    const auto& integrity = report.at("integrity");
    issues(report.at("issues"), report.at("summary").get_ref<const std::string&>());
    if (!integrity.is_null()) {
        const auto& counts = integrity.at("totals");
        const auto& findings = integrity.at("issues");
        const auto total = counts.at("issue_count").get<std::size_t>();
        const bool valid = integrity.at("valid");
        const auto& palette = ui::themePalette();
        ImGui::TextColored(valid ? palette.positive : palette.danger,
            "%s    %s files    %s sectors    %zu issues",
            valid ? "Storage passed" : "Storage failed", counts.at("files").dump().c_str(),
            counts.at("sectors").dump().c_str(), total);
        if (findings.size() < total)
            ImGui::TextDisabled("Showing the first %zu findings.", findings.size());
        issues(findings);
    }
    if (!report.at("source_snapshot").is_null())
        ImGui::TextWrapped("Snapshot    %s", report.at("source_snapshot").get_ref<const std::string&>().c_str());

    const float unit = ImGui::GetFontSize();
    if (!ImGui::BeginTable("Files", 6, TableFlags, {0, unit * 13}, unit * 42)) return;
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("Source file", 0, 3.f);
    ImGui::TableSetupColumn("Bytes", 0, 1.7f);
    for (const char* header : {"Slots", "Files", "Sectors", "Issues"})
        ImGui::TableSetupColumn(header, 0, 1.f);
    ImGui::TableHeadersRow();
    for (const auto& file : report.at("files")) {
        ImGui::TableNextRow();
        cell(file.at("name"));
        for (const auto* key : {"bytes", "slots"})
            cell(file.at(key).is_null() ? "-" : file.at(key).dump());
        const json* counts = nullptr;
        if (!integrity.is_null() && !file.at("index").is_null())
            for (const auto& index : integrity.at("indexes"))
                if (index.at("index") == file.at("index")) counts = &index.at("counts");
        for (const char* key : {"files", "sectors", "issue_count"})
            cell(counts ? counts->at(key).dump() : "-");
    }
    ImGui::EndTable();
}

void capabilities(const json& entries) {
    if (entries.empty()) {
        ImGui::TextWrapped("No asset codec was selected. Check the storage findings before trying again.");
        return;
    }
    ImGui::TextWrapped("These tools apply to the selected codec. Individual assets may still fail decoding or validation.");
    const float unit = ImGui::GetFontSize();
    if (!ImGui::BeginTable("Families", 5, TableFlags, {0, std::max(unit * 8, ImGui::GetContentRegionAvail().y)}, unit * 46)) return;
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("Asset", 0, 1.45f);
    ImGui::TableSetupColumn("Preview", 0, 1.1f);
    ImGui::TableSetupColumn("Project operations", 0, 1.9f);
    ImGui::TableSetupColumn("Export", 0, 1.f);
    ImGui::TableSetupColumn("Limits", 0, 2.6f);
    ImGui::TableHeadersRow();
    for (const auto& [name, entry] : entries.items()) {
        ImGui::TableNextRow();
        auto label = name;
        std::replace(label.begin(), label.end(), '_', ' ');
        cell(label);
        cell(entry.at("preview"));
        std::string actions;
        for (const char* key : {"edit", "create", "copy", "import", "project_commit"}) {
            if (!entry.at(key).get<bool>()) continue;
            if (!actions.empty()) actions += ", ";
            actions += std::string_view(key) == "project_commit" ? "commit" : key;
        }
        cell(actions.empty() ? "-" : actions);
        auto formats = entry.value("export", "");
        std::replace(formats.begin(), formats.end(), '|', ' ');
        cell(formats.empty() ? "-" : formats);
        cell(entry.at("limitation"));
    }
    ImGui::EndTable();
}

void details(const json& report) {
    const auto& profile = report.at("profile");
    const auto& status = report.at("status").get_ref<const std::string&>();
    const auto& palette = ui::themePalette();
    ImGui::TextColored(status == "compatible" ? palette.primary : palette.warning,
        "%s    /    %s    /    %s", report.value("layout", "").c_str(),
        profile.is_null() ? "No codec selected" : ("Codec " + profile.get<std::string>()).c_str(), status.c_str());
    ImGui::TextWrapped("%s", report.at("summary").get_ref<const std::string&>().c_str());
    if (ImGui::BeginTabBar("Cache information")) {
        if (ImGui::BeginTabItem("Storage")) {
            storage(report);
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Capabilities")) {
            capabilities(report.at("capabilities"));
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
}
} // namespace

void CacheProfilePanel::inspect(bool verify) {
    if (pending_.valid()) return;
    error_.clear();
    report_ = nullptr;
    verifying_ = verify;
    try {
        // The worker owns its path and touches neither the live workspace nor ImGui.
        const auto path = directory_[0] ? std::filesystem::path(directory_.data()) : source_;
        pending_ = std::async(std::launch::async, forge::inspectCacheProfile, path, verify);
    } catch (const std::exception& error) {
        error_ = error.what();
    }
}

void CacheProfilePanel::renderMenu() {
    if (ImGui::MenuItem("Cache profile", nullptr, open_)) {
        open_ = !open_;
        if (open_) inspect(false);
    }
}

void CacheProfilePanel::renderUi() {
    if (!open_) return;
    if (pending_.valid() && pending_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        try {
            report_ = pending_.get();
        } catch (const std::exception& error) {
            error_ = error.what();
        }
    }

    const auto* viewport = ImGui::GetMainViewport();
    const auto area = viewport->WorkSize;
    ImGui::SetNextWindowPos(viewport->GetWorkCenter(), ImGuiCond_FirstUseEver, {0.5f, 0.5f});
    ImGui::SetNextWindowSize({std::min(910.f, area.x), std::min(550.f, area.y)}, ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSizeConstraints({std::min(420.f, area.x), std::min(300.f, area.y)}, area);
    if (ImGui::Begin("Cache profile", &open_, ImGuiWindowFlags_NoCollapse)) {
        ImGui::TextWrapped("Editor source    %s", source_.string().c_str());
        // A different inspection path never changes the editor or live workspace.
        // Keep it pinned until this request finishes, then invalidate on any edit.
        ImGui::BeginDisabled(pending_.valid());
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("Inspect");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(-1);
        const bool submitted = ImGui::InputTextWithHint("##CacheDirectory",
            "Inspect another cache folder without switching projects", directory_.data(), directory_.size(),
            ImGuiInputTextFlags_EnterReturnsTrue);
        if (ImGui::IsItemEdited()) {
            report_ = nullptr;
            error_.clear();
        }
        if (ImGui::Button("Refresh") || submitted) inspect(false);
        ImGui::SameLine();
        ImGui::BeginDisabled(report_.is_null() || report_.at("profile").is_null());
        if (ImGui::Button("Verify storage")) inspect(true);
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(!directory_[0]);
        if (ImGui::Button("Use source")) {
            directory_[0] = 0;
            inspect(false);
        }
        ImGui::EndDisabled();
        ImGui::EndDisabled();
        if (pending_.valid())
            ImGui::TextWrapped("%s", verifying_ ? "Checking sector chains and fingerprinting the cache..." : "Reading layout...");
        else if (!error_.empty())
            ImGui::TextWrapped("%s", error_.c_str());
        else if (!report_.is_null())
            details(report_);
        else
            ImGui::TextDisabled("Press Enter or Refresh to inspect the folder.");
    }
    ImGui::End();
}

}
