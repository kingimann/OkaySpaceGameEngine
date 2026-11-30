#include "okay/Core/Paths.hpp"
#include <cstdlib>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <utility>
#include <vector>

namespace okay {

namespace {
std::string& AppNameRef() { static std::string n = "OkaySpace"; return n; }
std::string& AssetDirRef() { static std::string d; return d; }
struct Listener { int id; std::function<void(const std::string&)> fn; };
std::vector<Listener>& Listeners() { static std::vector<Listener> l; return l; }
int g_nextListener = 1;

std::string Env_(const char* name) { const char* v = std::getenv(name); return v ? v : ""; }

std::string Norm(std::string s) {
    for (char& c : s) if (c == '\\') c = '/';
    while (s.size() > 1 && s.back() == '/') s.pop_back();
    return s;
}
// `base` if set, else `fallbackRoot`/`fallbackSub`.
std::string Pick(const std::string& base, const std::string& home, const char* fallbackSub) {
    if (!base.empty()) return Norm(base);
    return Paths::Join(Norm(home), fallbackSub);
}
}

namespace { Paths::Env g_envOverride; bool g_envOverrideSet = false; }
void Paths::SetEnvOverride(const Env* e) { if (e) { g_envOverride = *e; g_envOverrideSet = true; } else g_envOverrideSet = false; }

Paths::Env Paths::Env::Current() {
    if (g_envOverrideSet) return g_envOverride;
    Env e;
    e.home = Env_("HOME");
    if (e.home.empty()) e.home = Env_("USERPROFILE");
    e.appData = Env_("APPDATA");
    e.localAppData = Env_("LOCALAPPDATA");
    e.xdgData = Env_("XDG_DATA_HOME");
    e.xdgConfig = Env_("XDG_CONFIG_HOME");
    e.xdgCache = Env_("XDG_CACHE_HOME");
    e.xdgState = Env_("XDG_STATE_HOME");
    return e;
}

Paths::Platform Paths::CurrentPlatform() {
#if defined(_WIN32)
    return Platform::Windows;
#elif defined(__ANDROID__)
    return Platform::Android;
#elif defined(__APPLE__) && defined(OKAY_PLATFORM_IOS)
    return Platform::IOS;   // the iOS platform code defines it (Apple's TargetConditionals TARGET_OS_IOS would need an Apple header here)
#elif defined(__APPLE__)
    return Platform::MacOS;
#else
    return Platform::Linux;
#endif
}

void Paths::SetAppName(const std::string& name) { if (!name.empty()) AppNameRef() = name; }
const std::string& Paths::AppName() { return AppNameRef(); }

std::string Paths::Join(const std::string& a, const std::string& b) {
    if (a.empty()) return b;
    if (b.empty()) return a;
    const bool aSep = a.back() == '/' || a.back() == '\\';
    const bool bSep = b.front() == '/' || b.front() == '\\';
    if (aSep && bSep) return a + b.substr(1);
    if (aSep || bSep) return a + b;
    return a + "/" + b;
}

namespace {
// Android: the app's private files and cache folders (no app-name folder: the sandbox is the app's own).
std::string AndroidFiles(const Paths::Env& e) { return e.filesDir.empty() ? Paths::Join(Norm(e.home), "files") : Norm(e.filesDir); }
std::string AndroidCache(const Paths::Env& e) { return e.cacheDir.empty() ? Paths::Join(Norm(e.home), "cache") : Norm(e.cacheDir); }
// iOS: inside the app's sandbox home (NSHomeDirectory).
std::string IosSupport(const Paths::Env& e) { return Paths::Join(Norm(e.home), "Library/Application Support"); }
std::string IosCaches(const Paths::Env& e) { return Paths::Join(Norm(e.home), "Library/Caches"); }
}

std::string Paths::UserDataDirFor(Platform p, const Env& e, const std::string& app) {
    switch (p) {
        case Platform::Android: return AndroidFiles(e);
        case Platform::IOS: return IosSupport(e);
        case Platform::Windows:
            return Join(Pick(e.appData, Join(Norm(e.home), "AppData/Roaming"), ""), app);
        case Platform::MacOS:
            return Join(Join(Norm(e.home), "Library/Application Support"), app);
        default:
            return Join(Pick(e.xdgData, e.home, ".local/share"), app);
    }
}
std::string Paths::ConfigDirFor(Platform p, const Env& e, const std::string& app) {
    switch (p) {
        case Platform::Windows: return Join(UserDataDirFor(p, e, app), "config");
        case Platform::MacOS:   return Join(UserDataDirFor(p, e, app), "config");
        case Platform::Android:
        case Platform::IOS:     return Join(UserDataDirFor(p, e, app), "config");
        default:                return Join(Pick(e.xdgConfig, e.home, ".config"), app);
    }
}
std::string Paths::CacheDirFor(Platform p, const Env& e, const std::string& app) {
    switch (p) {
        case Platform::Android: return AndroidCache(e);
        case Platform::IOS: return IosCaches(e);
        case Platform::Windows:
            return Join(Join(Pick(e.localAppData, Join(Norm(e.home), "AppData/Local"), ""), app), "cache");
        case Platform::MacOS:
            return Join(Join(Norm(e.home), "Library/Caches"), app);
        default:
            return Join(Pick(e.xdgCache, e.home, ".cache"), app);
    }
}
std::string Paths::LogDirFor(Platform p, const Env& e, const std::string& app) {
    switch (p) {
        case Platform::Android: return Join(AndroidFiles(e), "logs");
        case Platform::IOS: return Join(IosCaches(e), "logs");
        case Platform::Windows:
            return Join(Join(Pick(e.localAppData, Join(Norm(e.home), "AppData/Local"), ""), app), "logs");
        case Platform::MacOS:
            return Join(Join(Norm(e.home), "Library/Logs"), app);
        default:
            return Join(Join(Pick(e.xdgState, e.home, ".local/state"), app), "logs");
    }
}

std::string Paths::UserDataDir() { return UserDataDirFor(CurrentPlatform(), Env::Current(), AppName()); }
std::string Paths::ConfigDir()   { return ConfigDirFor(CurrentPlatform(), Env::Current(), AppName()); }
std::string Paths::CacheDir()    { return CacheDirFor(CurrentPlatform(), Env::Current(), AppName()); }
std::string Paths::LogDir()      { return LogDirFor(CurrentPlatform(), Env::Current(), AppName()); }

bool Paths::EnsureDir(const std::string& dir) {
    if (dir.empty()) return false;
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::u8path(dir), ec);
    return std::filesystem::is_directory(std::filesystem::u8path(dir), ec);
}

void Paths::SetAssetBaseDir(const std::string& dir) {
    AssetDirRef() = dir;
    const auto snapshot = Listeners();   // a listener may add/remove listeners
    for (const auto& l : snapshot) l.fn(dir);
}
const std::string& Paths::AssetBaseDir() { return AssetDirRef(); }

bool Paths::IsAbsolute(const std::string& p) {
    if (p.empty()) return false;
    if (p[0] == '/' || p[0] == '\\') return true;
    return p.size() >= 2 && p[1] == ':' &&
           ((p[0] >= 'a' && p[0] <= 'z') || (p[0] >= 'A' && p[0] <= 'Z'));
}
std::string Paths::Resolve(const std::string& relative) {
    if (IsAbsolute(relative)) return relative;
    return Join(AssetDirRef(), relative);
}

static std::string& StreamingDirRef() { static std::string d; return d; }
void Paths::SetStreamingAssetsDir(const std::string& dir) { StreamingDirRef() = dir; }
const std::string& Paths::StreamingAssetsDir() { return StreamingDirRef(); }
std::string Paths::StreamingPath(const std::string& relative) {
    const std::string& d = StreamingDirRef();
    return d.empty() ? std::string() : Join(d, relative);
}

int Paths::AddAssetBaseDirListener(std::function<void(const std::string&)> fn) {
    if (!fn) return 0;
    const int id = g_nextListener++;
    Listeners().push_back({id, fn});
    fn(AssetDirRef());
    return id;
}
void Paths::RemoveAssetBaseDirListener(int id) {
    auto& l = Listeners();
    for (auto it = l.begin(); it != l.end(); ++it) if (it->id == id) { l.erase(it); return; }
}

// ---- the asset reader seam ----
bool Paths::FileAssetReader::Exists(const std::string& relative) {
    std::error_code ec;
    return std::filesystem::is_regular_file(std::filesystem::u8path(Resolve(relative)), ec);
}
bool Paths::FileAssetReader::Read(const std::string& relative, std::string& bytes) {
    bytes.clear();
    std::ifstream f(std::filesystem::u8path(Resolve(relative)), std::ios::binary);
    if (!f) return false;
    bytes.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    return !f.bad();
}
bool Paths::FileAssetReader::List(const std::string& folder, std::vector<std::string>& names) {
    names.clear();
    std::error_code ec;
    const std::filesystem::path dir = std::filesystem::u8path(Resolve(folder));
    if (!std::filesystem::is_directory(dir, ec)) return false;
    for (std::filesystem::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) names.push_back(it->path().filename().u8string());
    std::sort(names.begin(), names.end());
    return true;
}

namespace { Paths::AssetReader* g_assetReader = nullptr; }
void Paths::SetAssetReader(AssetReader* reader) { g_assetReader = reader; }
Paths::AssetReader& Paths::Assets() {
    static FileAssetReader files;
    return g_assetReader ? *g_assetReader : static_cast<AssetReader&>(files);
}
bool Paths::ReadAsset(const std::string& relative, std::string& bytes) { return Assets().Read(relative, bytes); }
bool Paths::AssetExists(const std::string& relative) { return Assets().Exists(relative); }

} // namespace okay
