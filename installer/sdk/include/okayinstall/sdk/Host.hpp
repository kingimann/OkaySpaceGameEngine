#pragma once
// The real system for the providers (Providers.hpp): this machine's registry (installer/windows RegistryWin32), folders,
// PATH, environment and vswhere (platform/xbox_uwp/XboxSdkProbe.hpp ProbeThisPc, reused: one call with a 5 second limit and
// the editor's cache). Off Windows there is no registry and no vswhere, so the Windows rows say Missing.
//
// OpenInBrowser: "Get it" opens the vendor's page with the system's browser (Windows: ShellExecuteW "open", Microsoft's
// ShellExecute documentation; elsewhere xdg-open started with posix_spawnp, no shell). https only. Nothing is downloaded,
// installed or recorded.
#include <filesystem>
#include <memory>
#include <string>

#include "okayinstall/sdk/Providers.hpp"

namespace okayinstall::sdk {

struct HostView {
    HostView();
    ~HostView();
    SystemView view;
    std::unique_ptr<win::Registry> registry;
};

/// This machine. `userData` is Platform::Paths().userData. Runs vswhere on Windows (at most 5 seconds): call it off the
/// UI thread, or accept a short wait.
std::unique_ptr<HostView> MakeHostView(const std::filesystem::path& userData);

/// Open an https page in the browser. False with a reason (not https, no browser).
bool OpenInBrowser(const std::string& url, std::string& err);

/// <userData>/OkayInstaller/dev_targets.json
std::filesystem::path TargetsFilePath(const std::filesystem::path& userData);
/// The saved choice, or kDefaultTargets.
unsigned LoadTargets(const std::filesystem::path& userData);
bool SaveTargets(const std::filesystem::path& userData, unsigned targets, std::string& err);

}  // namespace okayinstall::sdk
