// The Development tools page as plain state (ToolsModel.hpp). Our own design.
#include "okayinstall/app/ToolsModel.hpp"

#include "okayinstall/sdk/Host.hpp"

namespace okayinstall::app {

void ToolsModel::Start(const std::filesystem::path& userData) {
    userData_ = userData;
    targets_ = userData.empty() ? sdk::kDefaultTargets : sdk::LoadTargets(userData);
    wantsCheck_ = true;
    hasReport_ = false;
    report_ = sdk::Report();
}

bool ToolsModel::SetTarget(unsigned t, bool on, std::string& why) {
    const unsigned before = targets_;
    targets_ = on ? (targets_ | t) : (targets_ & ~t);
    if (targets_ == before) return true;
    wantsCheck_ = true;
    if (userData_.empty()) return true;
    std::string err;
    if (!sdk::SaveTargets(userData_, targets_, err)) {
        why = "Your choice could not be saved (" + err + "); it applies until the installer closes.";
        return false;
    }
    return true;
}

unsigned ToolsModel::TakeCheck() {
    wantsCheck_ = false;
    return targets_;
}

void ToolsModel::SetReport(const sdk::Report& r) {
    report_ = r;
    hasReport_ = true;
}

std::string ToolsModel::StateText(const sdk::Row& r) {
    const sdk::Sdk& b = r.best;
    if (!b.managedBy.empty()) return "Managed by the Android tools";
    if (r.id == "gdk") return b.state == sdk::State::Found ? "Detected " + b.version : "Not detected";
    std::string s = sdk::StateWords(b.state);
    if (!b.version.empty()) s += b.state == sdk::State::Found ? " " + b.version : " (" + b.version + ")";
    return s;
}

int ToolsModel::Tone(const sdk::Row& r) {
    if (!r.best.managedBy.empty()) return 2;
    if (r.best.state == sdk::State::Found || r.id == "gdk") return 0;
    return r.required ? 1 : 0;
}

std::string ToolsModel::GetLabel(const sdk::Row& r) {
    if (r.best.getUrl.empty()) return "";
    if (r.id == "gdk") return "Official page";
    return r.best.state == sdk::State::Found ? "" : "Get it";
}

std::string ToolsModel::TargetLine(const sdk::TargetResult& t) { return std::string(sdk::TargetTitle(t.target)) + ": " + t.summary; }

}  // namespace okayinstall::app
