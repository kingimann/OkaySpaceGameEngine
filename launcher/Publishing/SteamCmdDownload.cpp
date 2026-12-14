// Publishing Manager, Steam: the launcher's own download and unpack for InstallSteamCmd (SteamCmd.hpp), on the launcher's
// one download path (shared/DownloadQueue.hpp: okaydl::DefaultFetch over the engine's HTTP client, okaydl::ExtractZip).
// Our own code.
#include "SteamCmd.hpp"
#include "DownloadQueue.hpp"

namespace okaypub::steam {

FetchFn LauncherFetch() {
    const okaydl::Fetch f = okaydl::DefaultFetch();
    return [f](const std::string& url, const fs::path& dest, const std::function<void(long long, long long)>& progress,
               const std::function<bool()>& stop) { return f(url, dest, progress, stop); };
}

ExtractFn LauncherExtract() {
    return [](const std::string& archive, const std::string& destDir) { return okaydl::ExtractZip(archive, destDir); };
}

}  // namespace okaypub::steam
