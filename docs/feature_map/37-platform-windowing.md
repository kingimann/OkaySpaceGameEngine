# 37. Platform & windowing (OkayPlatform)

How the engine meets the operating system. `engine/include/okay/Platform/*` is NOT a windowing layer: it holds the online-service
clients (accounts, friends, chat, Steam, PlayFab) and two OS helpers (`NativeHttp`, `GameIpc`). The window, DPI, focus, file dialog
and web shims live in the host programs (`player/PlayerRun.cpp`, `editor/main.cpp`, `launcher/main.cpp`, over `okay::platform`) plus `Core/DisplaySettings`,
`Core/Application`, `Input/Cursor` and `Graphics/TtfFont`. No engine window, DPI or thread API exists. Games copy and paste text through `Core/Clipboard` (`okay::platform` in the player and editor Play mode, a memory clipboard in tests). 37.9 maps the
online clients, which area 17 also describes. Nothing here is in an open PR.

## 37. Platform & windowing (OkayPlatform)

### 37.1 Window, fullscreen and display settings
- **System:** Display Settings
- **What:** The game player creates its window through `okay::platform` (size, resizable, borderless, fullscreen, start maximized, minimum size, icon, hidden until the splash is ready), is per-monitor DPI aware on Windows, and applies the Settings screen's monitor, display mode, resolution, refresh rate, vsync and quality. A shared helper (`shared/PlatformDisplays.cpp`) lists monitors and modes for the player and the editor.
- **Parts:**
  - 37.1.1 Window creation - `player/PlayerRun.cpp` - flags, centered position, minimum size, window icon PNG, hidden-then-reveal to avoid a black flash, optional boot splash
  - 37.1.2 High DPI - `player/PlayerRun.cpp`, `editor/main.cpp` - `Backend::SetPerMonitorDpiAware`, `WindowDesc::highDpi`; the editor scales its Game view by `DisplayFramebufferScale`
  - 37.1.3 Fullscreen, vsync and quality settings - `Core/DisplaySettings` - Prefs-backed window mode, resolution, refresh, monitor, `VSync`, `Quality`; hosts re-apply when `Generation()` moves; the player also toggles on Alt+Enter and F11 when Build Settings allows
  - 37.1.4 Build Settings window options - `editor/main.cpp` - run in background, mute when unfocused, fullscreen toggle, start maximized, minimum size, company and save-to-user-folder, read by the player from its config
  - 37.1.5 Console host loop - `Core/Application` - the terminal game loop (`Application::Run`) with console renderer, frame pacing and quit-on-Q; used by tests and headless demos
  - 37.1.6 GPU preference - `player/PlayerRun.cpp` - on Windows exports NVIDIA Optimus and AMD flags so hybrid laptops use the discrete GPU
  - 37.1.7 Monitors, modes and the confirm clock - `Core/DisplayModes`, `shared/PlatformDisplays.cpp` (through `okay::platform`; was `shared/SdlDisplays.cpp`) - list, filter and fall back; Apply then "Keep these settings?" for 10 seconds, restored on the next launch if the question was never answered
- **Code:** `player/PlayerRun.cpp`, `editor/main.cpp`, `launcher/main.cpp`, `Core/DisplaySettings`, `Core/DisplayModes`, `shared/PlatformDisplays.hpp`, `shared/PlatformDisplays.cpp`, `Core/Application`
- **API:** `DisplaySettings::SetMode`, `SetMonitorName`, `SetResolution`, `SetRefreshHz`, `BeginTrial`, `ResolveSaved`, `platformdisplay::ListMonitors`, `platformdisplay::Apply`, script `set_display_mode`, `set_monitor`, `begin_display_confirm`
- **Editor:** Build Settings (window and presentation options); the Settings screen in play uses the same helper on the editor window
- **Docs:** `docs/engine/display_settings.md`, `docs/release/packaging.md`, `docs/platform/web_mobile.md`
- **Tests:** `display_settings`, `display_screen`
- **Status:** Works for the choice itself (filtering, fallback, the 10-second revert, the Settings screen and the script nodes are tested). The player and the editor apply it through `okay::platform`. Each host still creates its own window. Since 2026-11-27 our own platform backend (`okay::platform`, `docs/platform/platform_layer.md`) is the only one (X11 on Linux, Win32 on Windows, the browser on the web; SDL2 left every program, the web player included): the launcher, editor and the OkayUI programs draw with our own OpenGL painter (`okay::platform::CreateGLPainter`, GLX / WGL; `OKAY_OWN_PAINTER=software` for the CPU painter), the player with the software painter. Linux checked under Xvfb; Windows compiled with MinGW only.
- **Open:** no single window class shared by the player, editor and launcher (each still creates its own); the own backend and its OpenGL painter never run on real Windows or a real GPU; no Linux or macOS DPI hint (the hint is Windows only)
- **Related:** 7.4, 8.4, 12.8, 12.9, 15.7, 18.1, 2.1
- **Words:** window, fullscreen, borderless, windowed, resolution, refresh rate, monitor, vsync, DPI, high DPI, HiDPI, scaling, Windows 11 125%, Alt+Enter, F11, start maximized, minimum size, window icon, DisplaySettings, PlatformDisplays, keep these settings, Application
- **Seen as:** the game looks blurry on a scaled display; the window flashes black at start; fullscreen does not toggle; the game window has the wrong icon or title; the Settings screen quality button changes nothing; the window cannot be resized
- **Ask me like:** "make the game window resizable with a minimum size"; "add a fullscreen toggle on F11 to my build"

### 37.2 Focus, cursor and clipboard
- **System:** Platform Layer
- **What:** How the game behaves when the window loses focus (keep running or pause, mute audio, release a locked cursor), the OS text-input event for typing, and the clipboard games and scripts use to copy and paste text.
- **Parts:**
  - 37.2.1 Focus handling - `player/PlayerRun.cpp` - `runInBackground`, `muteOnFocusLoss` (sets `AudioMixer::focusMuted`), focus loss releases a locked cursor until the next click
  - 37.2.2 Cursor lock and visibility - `Input/Cursor` - gameplay sets the wish, the player applies it with `okay::platform` relative mouse mode (see 8.4)
  - 37.2.3 Text input - `player/PlayerRun.cpp`, `Input/Input` - `Backend::StartTextInput` and `Input::FeedText` carry real typed characters (see 8.1)
  - 37.2.4 Clipboard - `Core/Clipboard`, `shared/PlatformClipboard.hpp`, `player/PlayerRun.cpp`, `editor/main.cpp` - `GetClipboardText` / `SetClipboardText`; the player and editor Play mode install the `okay::platform` clipboard; tests use the memory clipboard; a focused input field copies, cuts and pastes with Ctrl or Command; `get_clipboard_text` / `set_clipboard_text` and the visual-script nodes Get Clipboard Text and Set Clipboard Text. The editor's own copy buttons still call `ImGui::SetClipboardText` (Dear ImGui's names, served by OkayUI), and the node editors keep an internal clipboard for nodes
- **Code:** `Core/Clipboard`, `shared/PlatformClipboard.hpp`, `player/PlayerRun.cpp`, `editor/main.cpp`, `Components/UIInputField`, `Input/Cursor`
- **API:** `GetClipboardText`, `SetClipboardText`, `get_clipboard_text`, `set_clipboard_text`, `Cursor::Capture`, `AudioMixer::focusMuted`, `Input::TypedText`, Build Settings "run in background" and "mute when unfocused"
- **Editor:** Build Settings; Play mode uses the same clipboard as a built game; Console panel Copy buttons
- **Docs:** `docs/ui/in_game_ui.md` (text fields), `docs/scripting/scripting.md`, `docs/audio/audio.md` (mute when unfocused), `docs/engine/input.md`
- **Tests:** `tests/test_clipboard.cpp` (sanitize, field copy/cut/paste, script and visual-script functions)
- **Status:** Works - a focused game text field and scripts can copy and paste text; the player and editor Play mode use `okay::platform`; tests never write the operating-system clipboard
- **Open:** the input field has no caret selection, so there is no select-all shortcut; node editor copy and paste stays inside each window; IME composition through `okay::platform`'s TextEditing event (own Windows backend; unverified on Windows)
- **Related:** 7.4, 8.1, 8.4, 12.3
- **Words:** clipboard, copy, paste, Ctrl+V, focus, alt-tab, background, run in background, mute when unfocused, IME, text input, cursor release, SetClipboardText
- **Seen as:** the sound keeps playing when the window loses focus; the mouse stays captured after alt-tab; the game pauses (or does not) when minimized
- **Ask me like:** "let players paste into the chat box"; "pause the game when the window loses focus"

### 37.3 File dialogs
- **System:** Platform Layer
- **What:** Open, save and choose-folder dialogs in the editor (animation clips, dialogue, quests, sequences, behavior trees, fonts, CSV, assets, scenes, build settings) and the launcher (chat attachments, project folders, marketplace files), written for OkaySpace in `shared/FileDialog.*` (no third-party library). The system's own dialog is used when there is one; otherwise a built-in browser (drawn by OkayUI) opens, so picking a file never needs an outside tool. The shipped game has no file dialog.
- **Parts:**
  - 37.3.1 Dialog API - `shared/FileDialog.hpp`, `shared/FileDialog.cpp` - `okay::filedialog::Open`, `Save`, `Folder` (and the `*One` forms) with a callback, filters, multi-select, extension enforcing on save; path, glob and result-parsing helpers
  - 37.3.2 System backends - `shared/FileDialog.cpp` - Windows: IFileOpenDialog / IFileSaveDialog (Unicode paths); Linux: zenity, then kdialog (argument vector, no shell); macOS: osascript; `OKAY_FILE_DIALOG=builtin` forces the built-in browser
  - 37.3.3 Built-in browser - `shared/FileDialogUI.cpp`, `BrowserModel` in `shared/FileDialog.cpp` - modal window in Dear ImGui's names, drawn by OkayUI (places, folder list, name field, filter box, replace prompt); shows in the UI context that asked (the launcher's chat has its own window)
  - 37.3.4 Callers - `editor/main.cpp`, `editor/TimelineWindow.*`, `editor/DialogueWindow.*`, `editor/BehaviorTreeWindow.*`, `editor/LocalizationWindow.*`, `editor/AnimatorWindow.*`, `launcher/main.cpp`
- **Code:** `shared/FileDialog.hpp`, `shared/FileDialog.cpp`, `shared/FileDialogUI.cpp`
- **API:** `okay::filedialog::Open`, `OpenOne`, `Save`, `SaveOne`, `Folder`, `FolderOne`, `DrawBuiltin` (editor and launcher only; no engine wrapper)
- **Editor:** each window's New, Open, Save As and Pick buttons; File > Open Project Folder, Save Scene As, Import
- **Docs:** `docs/editor/editor.md`
- **Tests:** `tests/test_file_dialog.cpp` (helpers, argument lists, browser model, queue, fake helper programs)
- **Status:** Works in the editor and launcher (built-in browser and zenity/kdialog argument handling tested on Linux); not available to games. NOT YET TESTED ON WINDOWS OR MACOS: the Windows IFileOpenDialog / IFileSaveDialog path is compile-checked only (MinGW cross-compile), and the macOS osascript path was never run. Test both on real machines
- **Open:** no remembered last folder; no dialog from scripts or the player (a game cannot ask the user for a file)
- **Related:** 15.4, 15.5, 10.1, 10.2, 9.4, 31
- **Words:** file dialog, open file, save as, FileDialog, file browser, zenity, file picker, browse, choose file, native dialog
- **Seen as:** the Open button does nothing; the dialog opens in the wrong folder; the file filter hides my files
- **Ask me like:** "remember the last folder in file dialogs"; "let a script open a file picker"

### 37.4 System fonts
- **System:** Fonts and Images
- **What:** When the chosen UI font lacks the characters a text needs (accents, Cyrillic, Japanese, Korean, Chinese), the engine finds installed OS fonts by well-known paths and draws the text with one of them.
- **Parts:**
  - 37.4.1 Installed font list - `Graphics/TtfFont` - `SystemFallbackFonts` checks Windows, macOS and Linux candidate paths and keeps the ones that exist
  - 37.4.2 Font choice for a text - `Graphics/TtfFont` - `FontForText` tries the language font, the built-in UI font, then the installed fonts and logs the switch once
  - 37.4.3 Editor font preview - `editor/LocalizationWindow.*` - lists the installed fallback fonts for a language
- **Code:** `Graphics/TtfFont`, `editor/LocalizationWindow.*`
- **API:** `SystemFallbackFonts`, `FontForText`, `Localization::LanguageFont`
- **Editor:** Localization window font picker
- **Docs:** `docs/engine/localization.md`
- **Tests:** `localization`, `ttf`
- **Status:** Works - the candidate list and `FontForText` fallback chain read in TtfFont.cpp; `FontForText` is exercised in `localization`; the path list itself is not tested
- **Open:** fixed path lists only, no OS font enumeration API, so a font in a non-standard folder is not found; the fonts are not bundled, so a Linux machine without them shows missing glyphs; owned by 2.9 and 1.8 (listed here for the OS side)
- **Related:** 2.9, 1.8, 31.2
- **Words:** system font, fallback font, glyph fallback, CJK, missing characters, tofu boxes, segoeui, Noto Sans, DejaVu, SystemFallbackFonts
- **Seen as:** boxes or question marks instead of Japanese, Chinese or Korean text; the font looks different on another machine
- **Ask me like:** "bundle a CJK font so every platform looks the same"; "text shows boxes on Linux"

### 37.5 Web and mobile shims
- **System:** Platform Layer
- **What:** The same player compiles for the browser through Emscripten (frame callback loop, our own web backend; no SDL2 since 2026-11-27); Android and iOS are documented only with the old SDL2 templates, which no longer apply; platform differences are `#ifdef` blocks in the player.
- **Parts:**
  - 37.5.1 Web build - `scripts/build-web.sh`, `player/PlayerRun.cpp` - `emscripten_set_main_loop`, no hidden window, no UDP networking in the browser; the game's files are packed beside the player by `scripts/web_package.py` (18.2), not baked in
  - 37.5.2 Mobile setup - `docs/platform/web_mobile.md` - the old SDL2 steps are gone; the shared mobile layer is 37.10 (Mobile), the Android backend lives in `platform/android/` and the iOS code in `platform/ios/` (other branches)
  - 37.5.3 Touch feed - `player/PlayerRun.cpp`, `editor/main.cpp` - the platform's `FingerDown` / `FingerMotion` / `FingerUp` events (web and Xbox UWP backends only) into `Input::FeedTouch` (see 8.4)
- **Code:** `scripts/build-web.sh`, `player/PlayerRun.cpp`, `docs/platform/web_mobile.md`
- **API:** `scripts/build-web.sh <scene>`; `__EMSCRIPTEN__` blocks in the player
- **Editor:** Build Settings export targets
- **Docs:** `docs/platform/web_mobile.md`
- **Tests:** -
- **Status:** Partial - web build script and the `__EMSCRIPTEN__` main loop exist (read); Android and iOS are instructions only; the WebGL CI job is covered in area 18.3
- **Open:** Android and iOS projects are not in the repo, and there is no Android or iOS platform backend; web has no networking. The player feeds the platform's finger events (sent only by the web and Xbox UWP backends), and gestures and on-screen controls are described in `docs/engine/input.md`
- **Related:** 18.2, 18.3, 8.4, 12.9
- **Words:** WebGL, Emscripten, WebAssembly, wasm, browser build, Android, iOS, mobile build, APK, touch, build-web.sh
- **Seen as:** the web build shows a blank page or freezes the tab; multiplayer does not connect in the browser; touch controls do not work on a phone; the mobile build has no project to open
- **Ask me like:** "export my game to the browser"; "set up an Android project for the player"

### 37.6 Native HTTP and the game-to-launcher link
- **System:** Platform Layer
- **What:** Two OS helpers: one HTTP seam for every download and request (`Platform/NativeFetch`, #1186): WinHTTP with kept-alive connections on Windows; our own HTTP/1.1 client with the system OpenSSL loaded at run time on Linux; no curl anywhere (`claude/no-curl-1`), and no client on macOS, UWP or the web; and a file-based link between a running game and the launcher (presence, invites, join requests, recently played with).
- **Parts:**
  - 37.6.1 Native HTTP - `Platform/NativeHttp` - `okay::http::Request` uses WinHTTP on Windows and our own client on Linux (built in with `-DOKAY_OWN_HTTP=ON`, the default; no run-time switch); with no client (macOS, UWP, web) it returns `reached` false and `NoClientReason()`; `RequestEx` (WinHTTP and our own client, since #1186) adds progress, cancel, Range resume with an `If-Range` check, a size cap and a redirect limit, and `Request` takes a `timeoutMs`; the own client also has keep-alive (per thread), HEAD, conditional requests and an opt-in per-call cookie jar, and `Platform/NativeFetch` is the one seam every runtime caller uses (`FetchToFile`, `HeadDump`, `FetchPrefix`, `Send`; launcher downloads and size probes, link previews, the Versions page, the editor update download, `AccountService`, PlayFab); nothing starts curl, wget or PowerShell, and the `no_curl_spawn` test fails if anything does (readiness: `docs/platform/own_http.md`); thread safe
  - 37.6.2 Game and launcher link - `Platform/GameIpc` - small files in the per-user config folder keyed by process id: presence, invite request, join link, `played-with.tsv`
  - 37.6.3 Phone clients - `Platform/NativeHttp` (`PlatformClient`, `SetPlatformClient`), `platform/android/native/AndroidHttp.cpp`, `platform/ios/app/IosServices.mm` - a phone installs its own HTTPS stack at start and it answers every seam call (`Request`, `RequestEx`, `Send`, `FetchToFile` through the same resumable loop as WinHTTP, `HeadDump`, `FetchPrefix`): Android's `HttpURLConnection` through JNI (a worker thread attaches to the Java VM for the call), iOS's `NSURLSession` with a delegate per task, waited on with a semaphore; the platform's certificate checks are never changed; downloads ask for `Accept-Encoding: identity` so ranges are the file's bytes
  - 37.6.4 GET answer cache - `Platform/HttpCache` (`ResponseCache`) - an on-disk cache in front of `RequestEx`: fresh entries answered from disk, stale ones asked with `If-None-Match` / `If-Modified-Since` and kept on a 304, `Cache-Control` max-age / no-cache / no-store, an expired copy when offline (marked stale), a size cap that drops the least recently used first, a key per address and header lines (two users never share an entry), owner-only files (RFC 9111, RFC 7232)
- **Code:** `Platform/NativeHttp`, `Platform/NativeFetch`, `Platform/HttpCache`, `Platform/GameIpc`, `platform/android/native/AndroidHttp.cpp`, `platform/ios/app/IosServices.mm`
- **API:** `okay::http::Request`, `okay::http::NativeAvailable`, `okay::http::SetPlatformClient`, `okay::http::ResponseCache::Get`, `GameIpc::WritePresence`, `GameIpc::TakeJoin`, `GameIpc::RequestInvite`, `GameIpc::RecordPlayedWith`
- **Editor:** none
- **Docs:** `docs/online/multiplayer.md`, `docs/online/accounts.md`, `docs/platform/own_http.md`, `docs/platform/own_http.md`
- **Tests:** `launcher_join`, `match_results`, `own_http`, `own_http_net`, `launcher_download_own`, `native_fetch` (the platform client seam with a fake client too), `http_cache`, `no_curl_spawn`, `playfab_own`, `winhttp_loopback` (Windows only)
- **Status:** Works - both headers read; the player calls GameIpc (presence, join, invite) and the launcher and AccountService use NativeHttp (call sites read); `launcher_join` covers the link
- **Open:** the Android and iOS clients have not run on a device (Android compiles and links with the NDK; iOS is not compiled here); macOS, UWP and the web have no HTTP client (calls fail); nothing uses `ResponseCache` yet (a caller picks it); Windows has no second route when WinHTTP cannot answer (a proxy that wants a password); file-based IPC polls with a 30 s presence age rather than a socket; the WinHTTP path is tested only by `winhttp_loopback`, which runs only on Windows
- **Related:** 17.1, 17.3, 17.2, 16.4, 18.1
- **Words:** NativeHttp, WinHTTP, HTTPS client, curl, GameIpc, launcher link, presence, join link, invite friends, played with, ipc folder
- **Seen as:** launcher is slow to fill in at start; invites do not reach the running game; friends do not see what I am playing; account calls fail behind a proxy
- **Ask me like:** "why does the launcher take a second to load the friend list?"; "add a Linux in-process HTTP client"

### 37.7 Steam backend
- **System:** Steam Integration
- **What:** One Steam interface with two backends: an in-memory simulation (default, no SDK needed) and the real Steamworks backend when built with `OKAY_WITH_STEAM`; covers achievements, stats, leaderboards, cloud files, Workshop, friends, lobbies and overlay.
- **Parts:**
  - 37.7.1 Interface - `Platform/Steam/SteamService` - `ISteamService`, `SteamConfig`, leaderboard, Workshop and lobby structs with harmless defaults
  - 37.7.2 Accessor - `Platform/Steam/Steam` - `Steam::Get()` creates and initializes the best available service
  - 37.7.3 Simulation backend - `engine/src/Platform/Steam/NullSteamService.cpp` - in-memory achievements, stats, cloud and lobbies
  - 37.7.4 Real backend - `engine/src/Platform/Steam/SteamworksService.cpp` - compiled only with the SDK; CMake option in `engine/CMakeLists.txt`
  - 37.7.5 Scene component - `Components/SteamManager` - a component wrapper for games
- **Code:** `Platform/Steam/Steam`, `Platform/Steam/SteamService`, `engine/src/Platform/Steam/NullSteamService.cpp`, `engine/src/Platform/Steam/SteamworksService.cpp`, `engine/src/Platform/Steam/Steam.cpp`, `Components/SteamManager`
- **API:** `ISteamService`, `Steam::Get`, `SteamConfig`, `UnlockAchievement`, `SetStat`, `UploadLeaderboardScore`, `CloudWrite`, `WorkshopPublish`, `CreateLobby`, script `steam_*` builtins
- **Editor:** the Services window, Steam section (`DrawServices` in editor/ProjectWindows.cpp)
- **Docs:** `docs/release/steam_release.md`
- **Tests:** `steam`, `steam_script`
- **Status:** Works for the simulation backend (headers and Steam.cpp read; covered by `steam` and `steam_script`); the real Steamworks backend is compiled only with the SDK and is untested in CI
- **Open:** the real backend cannot be tested without the SDK and a running Steam client; no Steam Input or rich presence beyond the interface; same ground as area 17.10 (this page covers the OS side)
- **Related:** 17.10, 17.7, 18.1
- **Words:** Steam, Steamworks, ISteamService, achievements, leaderboard, cloud saves, Steam Workshop, lobby, overlay, OKAY_WITH_STEAM, SteamManager, App ID 480
- **Seen as:** achievements never unlock on Steam; the Steam overlay does not appear; cloud saves do not sync; the game runs but Steam says "not running"
- **Ask me like:** "unlock a Steam achievement when the boss dies"; "ship my game on Steam"

### 37.8 Per-user folders
- **System:** Platform Layer
- **What:** Where per-user data goes: saves in the user's app folder (via `okay::platform`), launcher data under the OS config folder, and achievements in a folder shared by games and the launcher.
- **Parts:**
  - 37.8.1 Save folder - `player/PlayerRun.cpp` - `Backend::PrefPath(company, app)` when "save to user folder" is on
  - 37.8.2 Launcher config folder - `Platform/Account/AccountService` - `%APPDATA%/OkaySpace` on Windows, `$XDG_CONFIG_HOME` or `~/.config/OkaySpace` elsewhere; the IPC folder in 37.6 lives under it
  - 37.8.3 Achievements folder - `Platform/Achievements` - `%LOCALAPPDATA%\OkaySpace` on Windows, `~/.okayspace` elsewhere
- **Code:** `player/PlayerRun.cpp`, `Platform/Account/AccountService`, `Platform/Achievements`
- **API:** Build Settings "save to user folder", `company`; `okay::account::DefaultConfigDir`
- **Editor:** Build Settings
- **Docs:** `docs/engine/save_games.md`, `docs/release/packaging.md`
- **Tests:** -
- **Status:** Basic - the three folder rules read in code; three separate implementations, no shared path helper
- **Open:** achievements and launcher data use different base folders (LOCALAPPDATA versus APPDATA); a shared `Core/Paths` helper (per-platform data, config, cache and log folders, 1.18.2) is on main since #571 but nothing outside `engine/src/Core/Paths.cpp` calls it yet (grep), so those folders were not unified; the helper does compute the macOS Application Support folder
- **Related:** 1.7, 35, 17.1, 18.1
- **Words:** persistent data path, save folder, AppData, LOCALAPPDATA, APPDATA, XDG_CONFIG_HOME, SDL_GetPrefPath, per-user folder, user directory, company name
- **Seen as:** saves are lost after an update; saves land next to the exe; two games share or overwrite saves
- **Ask me like:** "where do my saves go on Linux?"; "put saves in the Documents folder"

### 37.9 Online service clients (shared with area 17)
- **System:** Accounts
- **What:** Header-only clients for the online services: a local or remote account service, local-first achievements, friends, parties, direct messages and servers, forums, Workshop, public profiles, admin tools and PlayFab. They all drive one `AccountService` and no-op when offline or signed out.
- **Parts:**
  - 37.9.1 Accounts - `Platform/Account/Account`, `Platform/Account/AccountService`, `engine/src/Platform/Account/Account.cpp` - sign in, register, session, local on-disk or Supabase backend, `account_*` script builtins
  - 37.9.2 Achievements - `Platform/Achievements` - per-user local achievements shared by game and launcher
  - 37.9.3 Friends and parties - `Platform/Friends`, `Platform/Parties` - friend codes, requests, activity; party leader's session followed by members
  - 37.9.4 Chat and servers - `Platform/Messages`, `Platform/Servers` - direct messages and Discord-style servers and channels
  - 37.9.5 Forums and Workshop - `Platform/Forums`, `Platform/Workshop` - threads and posts; shared games and templates with download URLs
  - 37.9.6 Profiles - `Platform/Profiles` - public player profiles, showcase picks, mirrored achievements
  - 37.9.7 Admin - `Platform/Admin` - roles, site bans, audit log, dashboard numbers
  - 37.9.8 PlayFab - `Platform/PlayFab/PlayFab` - PlayFab Client REST (login, stats, leaderboards, cloud data) through the HTTP seam, no SDK
- **Code:** `Platform/Account/Account`, `Platform/Account/AccountService`, `engine/src/Platform/Account/Account.cpp`, `Platform/Achievements`, `Platform/Friends`, `Platform/Parties`, `Platform/Messages`, `Platform/Servers`, `Platform/Forums`, `Platform/Workshop`, `Platform/Profiles`, `Platform/Admin`, `Platform/PlayFab/PlayFab`
- **API:** `Account::Get`, `okay::account::AccountService`, `Friends`, `Parties`, `Messages`, `Servers`, `Forums`, `Workshop`, `Profiles`, `Admin`, `PlayFab::Get`, script `account_*`
- **Editor:** none in the engine; the launcher shows these pages (area 17)
- **Docs:** `docs/online/accounts.md`, `docs/online/supabase-backend.md`, `docs/online/multiplayer.md`, `docs/online/photon.md`
- **Tests:** `account`, `account_script`, `friends_json`, `chat_json`
- **Status:** Works for accounts, friends and chat JSON handling (headers read in outline; covered by `account`, `account_script`, `friends_json` and `chat_json`); the remote paths need a live Supabase and are not covered by tests
- **Open:** no tests for forums, Workshop, profiles, admin, parties or PlayFab; PlayFab and accounts go through the HTTP seam (WinHTTP on Windows, our own client on Linux; no client on macOS); ownership of these files should be settled with area 17, which lists them as 17.2-17.10
- **Related:** 17.2, 17.3, 17.4, 17.5, 17.6, 17.7, 17.9, 17.10
- **Words:** account, sign in, Supabase, friends, party, messages, chat, servers, channels, forums, Workshop, marketplace, profile, achievements, admin, PlayFab, leaderboard, offline mode
- **Seen as:** cannot sign in; the friends list is empty; messages do not arrive; achievements are not shared with the launcher; an admin page is empty for a normal user
- **Ask me like:** "add a sign-in button to my game"; "post a score to the PlayFab leaderboard"

### 37.10 Mobile (the shared phone and tablet layer)
- **System:** Mobile - The part of phone and tablet games every platform shares: the app's suspend and resume, vibration, permissions, orientation, safe area, battery saving and the Android and iOS project settings.
  Home: `engine/include/okay/Platform/Mobile*.hpp`, `engine/src/Platform/Mobile*.cpp`. Entry: `engine/include/okay/Platform/Mobile.hpp`. Doc: `docs/platform/web_mobile.md`. Also called: okay::mobile, mobile layer, mobile environment provider, Services, DesktopServices, OKAY_PLATFORM_IOS.
- **What:** One layer the Android backend, the iOS code and the editor's device simulator all plug into, with desktop defaults so nothing changes on a PC. It keeps one copy of each fact by using what exists: battery and the app-paused flag are `okay::device::Status` (Core/DeviceStatus), the pause and low-memory script events are `on_application_pause` / `on_low_memory` (Scene/SceneDeviceEvents), screen and orientation are `UICanvas`, safe-area insets `UISafeInsets`, device model, memory, cores, GPU class, screen, notch, heat and low power are `okay::hw`, and the Low / Medium / High tier is Hardware's one quality pick (phones by its phone rule). New are the things the OS does when asked (vibrate, ask for a permission, lock the orientation, keep the screen on, open the app's settings page, share text) behind one seam, `okay::mobile::Services`.
- **Parts:**
  - 37.10.1 App lifecycle - `Platform/Lifecycle`, `Platform/SuspendSave` - one pure state machine for every platform that suspends an app (moved up from the Xbox app, which uses it now): the platform events AppWillSuspend, AppSuspended, AppWillResume, AppResumed, AppLowMemory, AppTerminating, SafeAreaChanged, OrientationChanged; `AppRunState` tells the player to pause time and sound, save on suspend and draw nothing in the background; the deadline-budgeted suspend save and pending saves
  - 37.10.2 Events into the shared facts - `Platform/Mobile` (`OnPlatformEvent`) - pause, resume and low memory set `device::Status::appPaused` and post the existing script events once; OrientationChanged sets `UICanvas::Orientation`; a permission answer posts `on_permission_result("camera:granted")`
  - 37.10.3 Services seam - `Platform/Mobile` - `Services` (Vibrate, GetPermission, RequestPermission, ShouldShowRationale, SetAllowedOrientations, SetKeepScreenOn, OpenAppSettings, ShareText); `DesktopServices` answers like a desktop and logs every request, which the simulator subclasses
  - 37.10.4 Rules - `Platform/Mobile` - orientation names, allow-lists and the choice of the drawn orientation; permission names and statuses; vibration patterns cut to 5 s and 64 steps; the safe-area rectangle from inset fractions
  - 37.10.5 Device facts and tier - `Platform/Hardware` (extended) - `DeviceInfo` (form, maker, model, screen, density, notch, GPU class, Android API level), `PowerInfo` (heat, low power), `GpuClassFromName`, `PickMobileProfile` used by `PickProfile` for phones and tablets, `SetPlatformProbe` for the Android and iOS backends, `SetPower`
  - 37.10.6 Mobile settings - `Platform/MobileSettings` - orientation, safe-area mode, default touch controls, battery mode, quality per tier, Android (package id, version code and name, min and target SDK, icon, keystore and alias; passwords only from environment variables) and iOS (bundle id, team id, version, build, deployment target, usage text per permission, icon, launch colour, signing style and profile); `mobile_*` lines in project.okayproj and game.okayconfig; validation with plain sentences
  - 37.10.7 Battery rule - `Platform/MobilePower` - `DecidePower`: frame cap and quality from the battery, charging, low power mode, heat and idle time; the player applies it on a phone or tablet only
  - 37.10.8 Phone folders and packaged files - `Core/Paths` (extended) - `Paths::Platform::Android` and `IOS` with their app-private folders; `Paths::AssetReader` (FileAssetReader on a desktop) for an APK's or app bundle's files
  - 37.10.9 Script calls - `engine/src/Platform/MobileScriptApi.cpp` - in the shared script table under `Device`: Vibrate, VibratePattern, CancelVibration, PermissionStatus, RequestPermission, PermissionRationale, ShouldShowPermissionRationale, LockOrientation, AllowOrientations, allowedOrientations, KeepScreenOn, OpenAppSettings, ShareText, thermalState, lowPowerMode, qualityTier, model, kind (OkayScript snake_case names: `device_vibrate` ...)
  - 37.10.10 The simulator as a phone - `editor/DeviceEmulator.cpp`, `editor/DeviceEmulatorModel.hpp` (12.9.5) - the Simulator window installs its own services: a vibration shakes the frame and is logged, a permission request shows an iOS- or Android-style dialog with the project's usage text, a Permissions panel resets, grants or denies each one, the project's orientations and a script's lock decide which turns are allowed, a turn raises OrientationChanged, the home button, a call and low memory raise the lifecycle events and run the suspend save, the heat and Low Power Mode switches and the battery feed the battery rule (cap and quality shown), the device's memory and speed class give its tier through `okay::hw`, and keep-screen-on, settings and share requests show in the event log
  - 37.10.12 Device table - `editor/DeviceEmulatorModel.cpp` (12.9.4) - 158 devices from 2017 to 2025 (iPhone 8 to iPhone 17 and Air, iPads, Pixel 3 to 10, Galaxy S10 to S25, Note10/20, Z Fold and Flip, A-series, OnePlus, Xiaomi and Redmi, Motorola, Nothing, Sony, tablets) with maker, release month, screen size, OS at launch and which values are estimates; the picker is grouped by maker, newest first, with a search box (`PickerOrder`)
  - 37.10.13 Visual Script and handler names - `editor/VisualScriptModel.hpp`, `engine/src/VisualScript/NodeGraph.cpp`, `engine/src/Scripting/OkayScriptVM.cpp` - event nodes On App Paused or Resumed, On Low Memory, On Device Button, On Permission Answered, On Screen Turned, On Safe Area Changed (Game Events > Device & App); the Device.* calls in Window & Display > Phone & Device and Vibration & Permissions; PascalCase handlers OnApplicationPause, OnLowMemory, OnDeviceButton, OnPermissionResult, OnOrientationChanged, OnSafeAreaChanged
  - 37.10.14 Build - `editor/BuildGame.cpp` (`MobileConfigLines`) - game.okayconfig gets the run-time Mobile lines (`WriteRuntimeSettings`: no ids, versions or keystore path in a shipped game)
  - 37.10.11 Project Settings page - `editor/MobileSettingsPanel.cpp` - Edit > Project Settings > Mobile draws every setting and lists the checks (errors and notes) as they change; saved with the project
  - 37.10.15 Local notifications and links - `Platform/Mobile` (`Notification`, `CheckNotification`, `PostNotification`, `ScheduleNotification`, `CancelNotification`, `PostNotificationOpened`, `CheckOpenUrl`, `OpenUrl`), `platform/android/native/AndroidJni.cpp`, `platform/ios/IosServices.hpp`, `platform/ios/app/IosServices.mm` - post now, schedule after N seconds, cancel, with a channel, title, text and a small payload; a tap opens the game and posts `on_notification_opened(payload)`; Android: NotificationChannel, Notification.Builder, a PendingIntent that opens the app like its launcher icon, POST_NOTIFICATIONS asked on Android 13+; iOS: UNUserNotificationCenter with a time-interval trigger and a delegate for taps; links: web and mail only (ACTION_VIEW, `openURL`); script `Device.Notify`, `NotifyLater`, `CancelNotification`, `OpenUrl`
  - 37.10.16 Saved sign-in on a phone - `Platform/Account/AccountDetail` (`PlatformSecretStore`, `SetPlatformSecretStore`, `RemoveSecretFile`) - Android seals `session.txt` and the other secret files with an AES-256-GCM key held in the AndroidKeyStore (the file has the IV and ciphertext); iOS keeps the secret in a Keychain item (`kSecAttrAccessibleAfterFirstUnlockThisDeviceOnly`) and the file only names it, and the old item is deleted when a new one is saved or on sign-out; no cipher of our own (rule 18); desktop unchanged (DPAPI, owner-only files)
  - 37.10.17 INTERNET in the manifest - `MobileSettings` (`android.internet`, line `android_internet`), `editor/AndroidBuildModel.hpp` - on by default (the sign-in and online services need it); an offline game turns it off
- **Code:** `engine/include/okay/Platform/Mobile.hpp`, `engine/include/okay/Platform/MobileSettings.hpp`, `engine/include/okay/Platform/MobilePower.hpp`, `engine/include/okay/Platform/Lifecycle.hpp`, `engine/include/okay/Platform/SuspendSave.hpp`, `engine/src/Platform/Mobile.cpp`, `engine/src/Platform/MobileSettings.cpp`, `engine/src/Platform/MobileScriptApi.cpp`, `engine/include/okay/Platform/Hardware.hpp`, `engine/include/okay/Core/Paths.hpp`, `player/PlayerRun.cpp`, `editor/ProjectState.hpp`
- **API:** `okay::mobile::Vibrate`, `RequestPermission`, `GetPermission`, `LockOrientation`, `SetAllowedOrientations`, `CurrentSafeArea`, `Tier`, `Thermal`, `KeepScreenOn`, `OpenAppSettings`, `ShareText`, `SetServices`, `OnPlatformEvent`, `DecidePower`, `Validate`, `okay::platform::Lifecycle`, `AppRunState`, `hw::SetPlatformProbe`, `Paths::SetAssetReader`; script `Device.Vibrate(ms, strength)`, `Device.RequestPermission("camera")`, `on_permission_result(r)`
- **Editor:** Edit > Project Settings > Mobile (`editor/MobileSettingsPanel.cpp`: every setting, with the checks shown as you type); View > Simulator (12.9.5): Permissions, Heat, power and tier, and Event log panels
- **Docs:** `docs/platform/web_mobile.md`, `docs/engine/hardware_detection.md`
- **Tests:** `mobile`, `device_emulator`, `xbox_uwp_runtime`, `xbox_uwp_pieces`, `project_state`, `script_api_parity`, `saved_secrets` (the phone store with fakes), `ios` (notifications through the iOS services), `build_settings` (INTERNET in the manifest)
- **Status:** Partial - the shared layer, its rules, the settings, the battery rule, the player's handling of the lifecycle events and the simulator's use of it are built and tested on Linux; no Android or iOS backend sends the events yet (other branches), so nothing has run on a phone
- **Open:** Android cannot schedule a notification (it needs AlarmManager and a BroadcastReceiver, which is Java code; the app has none) and a tap on a notification while the game is still running brings it forward without the payload (NativeActivity does not pass the new intent's extras); the iOS app delegate should call `InstallNotificationDelegate` in didFinishLaunching (claude/ios-pipeline) so a tap that launches the app is not missed; the default touch controls are a setting only (no scene gets them); nothing run on a device or on Windows; the device table's figures were typed from the makers' published specifications and checked for consistency (size against pixels and density), not re-checked one by one against the makers' pages; the network bandwidth limit is not done
- **Related:** 37.5, 12.9, 18.2, 18.10, 17.21, 8.4
- **Words:** mobile, phone, tablet, Android, iOS, iPhone, iPad, notification, local notification, push, open link, open URL, Keychain, AndroidKeyStore, HttpURLConnection, NSURLSession, vibrate, haptics, permission, camera permission, orientation lock, portrait, landscape, safe area, notch, battery, low power mode, thermal, keep screen on, share, suspend, resume, background, low memory, package id, bundle id, keystore, provisioning profile
- **Seen as:** the game keeps running and playing sound in the background; the phone gets hot and the battery drains; the HUD is under the notch; the game asks for the camera and the App Store refuses the build; the screen turns although the game is landscape-only
- **Ask me like:** "vibrate the phone when the player is hit"; "ask for the microphone before voice chat"; "lock my game to landscape"; "save when the app goes to the background"

