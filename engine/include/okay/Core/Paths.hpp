#pragma once
#include <functional>
#include <string>
#include <vector>

namespace okay {

/// Where a game keeps its files, in one place: the per-user data / config / cache /
/// log folders for each platform, and the folder the game's assets are loaded from.
///
///   Windows   data   %APPDATA%/App          config %APPDATA%/App/config
///             cache  %LOCALAPPDATA%/App/cache   logs %LOCALAPPDATA%/App/logs
///   Linux     data   $XDG_DATA_HOME/App (~/.local/share)   config $XDG_CONFIG_HOME/App (~/.config)
///             cache  $XDG_CACHE_HOME/App (~/.cache)        logs   $XDG_STATE_HOME/App/logs (~/.local/state)
///   macOS     data   ~/Library/Application Support/App    config  .../Application Support/App/config
///             cache  ~/Library/Caches/App                  logs    ~/Library/Logs/App
///   Android   data   filesDir (Context.getFilesDir)       config  filesDir/config
///             cache  cacheDir (Context.getCacheDir)       logs    filesDir/logs       (no App folder: the app's own sandbox)
///   iOS       data   home/Library/Application Support      config  .../Application Support/config
///             cache  home/Library/Caches                   logs    home/Library/Caches/logs   (home = the app's sandbox)
///
/// The folders are only computed here; EnsureDir() creates one. Separators are
/// always '/', which every platform accepts.
class Paths {
public:
    enum class Platform { Windows, Linux, MacOS, Android, IOS };

    /// The environment the per-user folders are derived from. Current() reads the real one;
    /// tests (or a tool laying out another platform's folders) can fill their own.
    struct Env {
        std::string home, appData, localAppData;
        std::string xdgData, xdgConfig, xdgCache, xdgState;
        /// Android: Context.getFilesDir() and getCacheDir() (the backend fills them through SetEnvOverride); when empty, home + "/files"
        /// and home + "/cache". Unused elsewhere.
        std::string filesDir, cacheDir;
        static Env Current();
    };
    /// Make Env::Current() return `*e` instead of the process environment (nullptr = back to the real one). Used by the Xbox UWP app, whose
    /// folders come from ApplicationData, not from %APPDATA% (docs/platform/xbox_uwp.md). Nothing calls it on the desktop, so the desktop is unchanged.
    static void SetEnvOverride(const Env* e);

    static Platform CurrentPlatform();

    /// The name the per-user folders are filed under (default "OkaySpace"). Set it once
    /// at startup, before asking for a folder.
    static void SetAppName(const std::string& name);
    static const std::string& AppName();

    // ---- per-user folders (current platform, current app name) ----
    static std::string UserDataDir();
    static std::string ConfigDir();
    static std::string CacheDir();
    static std::string LogDir();

    // ---- the same for any platform / environment / app name (pure; for tests and tools) ----
    static std::string UserDataDirFor(Platform p, const Env& env, const std::string& app);
    static std::string ConfigDirFor(Platform p, const Env& env, const std::string& app);
    static std::string CacheDirFor(Platform p, const Env& env, const std::string& app);
    static std::string LogDirFor(Platform p, const Env& env, const std::string& app);

    /// Create `dir` and its parents. True if it exists afterwards.
    static bool EnsureDir(const std::string& dir);

    /// "a" + "b" -> "a/b" (no doubled or missing separator; an empty side is ignored).
    static std::string Join(const std::string& a, const std::string& b);

    // ---- the assets folder ----
    /// Where game data (scenes, data assets, saves-as-assets) is loaded from. One setting
    /// instead of a SetBaseDir per asset type: set it once, and anything that loads
    /// files can call Resolve(). Listeners (register the per-class SetBaseDir calls here)
    /// are told whenever it changes.
    static void SetAssetBaseDir(const std::string& dir);
    static const std::string& AssetBaseDir();
    /// `relative` under the asset folder; an absolute path (or one with a drive letter) is returned as is.
    static std::string Resolve(const std::string& relative);
    static bool IsAbsolute(const std::string& path);
    /// The StreamingAssets folder of a built game: files the game opens by name at run time, copied from the
    /// project's StreamingAssets/ folder as they are (<Name>_Data/StreamingAssets/). Empty when the game has none.
    /// The player sets it at startup; it ends in '/'.
    static void SetStreamingAssetsDir(const std::string& dir);
    static const std::string& StreamingAssetsDir();
    /// `relative` under StreamingAssets (the file may not exist); "" when the game has no StreamingAssets folder.
    static std::string StreamingPath(const std::string& relative);
    /// Call `fn(newDir)` now and on every later SetAssetBaseDir. Returns an id for RemoveAssetBaseDirListener.
    static int  AddAssetBaseDirListener(std::function<void(const std::string&)> fn);
    static void RemoveAssetBaseDirListener(int id);

    // ---- reading shipped game files through a platform's own store ----
    /// Read-only access to the game's shipped files. On a desktop they are plain files (FileAssetReader). A platform whose files
    /// sit inside its package installs its own: Android reads them from the APK's assets with AAssetManager, iOS from the app
    /// bundle. `relative` is relative to the asset folder ('/' separators); an absolute path is read as a plain file by every reader.
    class AssetReader {
    public:
        virtual ~AssetReader() = default;
        virtual const char* Name() const { return "files"; }
        virtual bool Exists(const std::string& relative) = 0;
        /// The whole file into `bytes` (cleared first). False when it is missing or cannot be read.
        virtual bool Read(const std::string& relative, std::string& bytes) = 0;
        /// The names (files and folders, no path) directly inside `folder`, sorted. False when the folder is missing.
        virtual bool List(const std::string& folder, std::vector<std::string>& names) { (void)folder; names.clear(); return false; }
    };
    /// The desktop reader: Resolve(relative) as a plain file, through std::filesystem (what every loader did before this seam).
    class FileAssetReader : public AssetReader {
    public:
        bool Exists(const std::string& relative) override;
        bool Read(const std::string& relative, std::string& bytes) override;
        bool List(const std::string& folder, std::vector<std::string>& names) override;
    };
    /// Install a platform's reader (null = back to the FileAssetReader). The caller keeps it alive.
    static void SetAssetReader(AssetReader* reader);
    static AssetReader& Assets();
    /// Shortcuts through Assets().
    static bool ReadAsset(const std::string& relative, std::string& bytes);
    static bool AssetExists(const std::string& relative);
};

} // namespace okay
