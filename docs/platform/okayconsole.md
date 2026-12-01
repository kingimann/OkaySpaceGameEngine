# OkayConsole

OkayConsole is a full-screen, controller-first program for playing on a TV (`OkayConsole.exe`, folder `console/`),
independent of the editor. This file is the internal design record. Its code namespace is `okay::console` (system
services: `okay::console::sys`). It is a different system from the editor's Console panel (the editor's log window),
whose frozen namespace is `okayconsole::` (`shared/ConsoleScriptLink.hpp`); the two share nothing but the word. The UI (Home, Library, guide panel) has its own
section, added by the UI work; this file starts with the system services.

## Stage 2: Friends, Messages, Store, the keyboard, sync

- Pages: `console/src/Pages.hpp` (models, layout; `okayconsole_pages`) and `PagesDraw.cpp`. Home's model gives a page every
  press while its body has the focus (`Cmd::Page`); the page answers `LeaveUp` (to the tabs) or `LeaveBack` (to Home).
- Data: `console/src/SocialSync.cpp`, one worker over `okay::Friends` / `okay::Messages` / `okay::Workshop` with an
  `AccountService` from the launcher's saved session. The friend rules are the launcher's (`launcher/FriendsList.hpp`).
- Keyboard: `shared/OnScreenKeyboard.hpp` (`okaykb::PadKeyboard`): A types, X deletes, Y space, LB shift (twice: caps),
  Start done, B cancel; the physical keyboard types too. The editor's phone keyboard uses the same rows.
- Downloads: `shared/DownloadQueue.cpp` (the launcher's queue, moved): two at once, pause / resume (from 0), cancel,
  retry; a finished .zip is unpacked into `community/<file>` (an update into the folder it is in).
- Sync files (both programs read and write): `launcher.cfg` `recent=` / `stat=` (OkayConsole rewrites only those lines;
  the launcher merges before it writes), `playtime.txt` (read, add, write), `chat_seen_<account>.cfg` (merged, newer
  id wins). Since "One experience" below, every one of these is written under the cross-program file lock.
- OkayConsole finds the player beside it or in `Tools/`.

## One experience (with the launcher)

Owner, 2026-11-30: "the console mode and launcher still more work to be able to work with each other seamlessly", and
"there is not option to exit the console mode". What makes the two programs one experience:

- **Where the data is.** OkayConsole.exe is installed in the launcher's `Tools/` folder. It reads and writes the
  launcher's folder (`okaylink::SharedDataFolder`: the parent of `Tools/`, or the folder itself when the launcher is
  beside it, as in a development build): `launcher.cfg`, `downloads/`, `notifications.cfg`, `chat_seen_*.cfg`,
  `news.cfg`, `community/`, `console.cfg`. (Before, from `Tools/` it looked for them in `Tools/` and found none.)
- **One copy of each, hand-off both ways** (`shared/ProgramLink.hpp`, system "Program link", moved out of
  `launcher/main.cpp` and `launcher/VersionsManager.cpp`; tested by `program_link`). Each program holds a
  single-instance lock (Windows: the named mutexes `Local\OkaySpaceLauncherSingleton`, as before, and
  `Local\OkayConsoleSingleton`; elsewhere a flock on a file in the temporary folder). A request for a running program is
  a line in its note file in the temporary folder (`okayspace_launcher_open.txt`, the launcher's old `--versions` file,
  same line format; `okayconsole_open.txt`), written and taken under the file lock; each program takes its notes a few
  times a second. Kinds: `show` (come forward), `console` (the launcher opens OkayConsole), `versions`. On Windows the
  asking program calls `AllowSetForegroundWindow(ASFW_ANY)` first and broadcasts the target's registered message (the
  launcher already listened for `OkaySpaceLauncherShowWindow`).
  - The launcher's Console mode (the button, `--console`, the pad's Guide button): OkayConsole running means `show` to
    it and the launcher minimises; not running means start it; not installed means the existing repair download.
    `OkaySpace --console` while a launcher runs leaves a `console` note for the running one.
  - A second OkayConsole start leaves `show` for the first and ends.
  - **Return to desktop** (menu, or the 3-second hold): OkayConsole minimises and keeps running; the launcher comes
    forward, started when it was not running; with no launcher, the desktop comes forward (console/system).
  - **Exit** (owner, 2026-11-30): an always-visible **Exit** button at the right end of the top bar (our own drawn mark,
    a door frame with an arrow; the pad reaches it past the last tab and the tabs wrap through it, the mouse clicks it),
    and **Exit OkayConsole** as the menu's last entry. OkayConsole ends and the launcher comes back (started when it was
    not running). The hint bar always starts with the Menu button, "Menu: exit and more".
  - **Closing the window** (Alt+F4, the close message) ends OkayConsole cleanly the same way as Exit. A power action
    starts nothing. A `--frames N` run starts nothing.
  - The decisions are pure functions (`DecideConsoleOpen`, `DecideStart`, `DecideLeave`).
- **One download queue** (`okaydl::Queue::Share`, `shared/DownloadQueue.hpp`). The simplest robust design: one program
  runs the downloads (the owner: it holds `downloads/queue_owner.lock`) and writes the whole list to
  `downloads/queue.txt` a few times a second; the other (a follower) shows that list and sends its Get / pause / resume /
  cancel / remove / first in line / clear as lines in `downloads/queue_requests.txt`, which the owner takes and carries
  out. Ids come from `downloads/queue_ids.txt` (both programs number the same way). Whichever program starts first is
  the owner. When it closes it writes the list with its running downloads put back in line and lets the lock go; the
  other program takes it within a second and carries on (a running download starts again from the beginning: the HTTP
  seam keeps no part file). An item can ask to be installed (a .zip unpacked into `community/<name>`, or into the
  folder an update belongs to) when it finishes; the owner does that, so it happens even after OkayConsole has closed.
  So a Get in OkayConsole shows in the launcher's Downloads page and the other way round, and nothing is downloaded
  twice.
- **The file lock** (`shared/FileLock.hpp`, `okayfile::FileLock` and `RewriteLocked`; OkayInstaller's
  `okayinstall::FileLock` is now this one). Read, merge, write under `<file>.lock`, through a temporary file and a
  rename: `launcher.cfg` (the launcher's `SavePrefs` folds in OkayConsole's plays inside the lock;
  `okaygames::RecordPlayInFile`), `playtime.txt` (`CreditPlaytime`), `chat_seen_*.cfg` (`okaychat::WriteSeen` merges the
  file's marks first), `notifications.cfg`, `console.cfg`, `news.cfg` and the queue's files. A lock not had in two
  seconds (a program hanging) does not stop the write.
- **Games start the same way** (`okaygames::CheckGameLaunch`, `BuiltGameRoot`, `AntiCheatModeOf` in
  `shared/GameLibrary.hpp`, moved out of the launcher's `AntiCheatAllowsSceneLaunch`): only exported games, and
  anti-cheat as Settings > Behavior in the launcher has it (report: a warning notification, enforce: refused with the
  reason). OkayConsole starts the player detached (`okaycli::Child::StartDetached`: its own session / process group, no
  pipes, no job object), still watched for playtime, so a game keeps running when OkayConsole closes. Not shared: the
  launcher's own "an update is installing" check (it lives in the launcher's updater).
- **Account state live.** OkayConsole watches `session.txt` (`AccountService::SessionFileStamp`, every 1.5 s): a sign-in
  or sign-out in the launcher is taken at once (`SyncSessionFromDisk`), the lists are read again, and on a sign-out
  nothing of the account stays on the screen. OkayConsole has no sign-in of its own (Settings > Account says who).
  Friends' presence is the same server data both programs read.
- **Notifications: one file.** OkayConsole uses the launcher's `notifications.cfg` (its old
  `okayconsole_notifications.cfg` is folded in once and removed). Both read, merge (`okay::feed::Feed::MergeFrom`: both
  programs' read and cleared marks, a newer text, and notifications only the other program has unless this one dropped
  them on purpose) and write under the lock, and look at the file again every two seconds, so reading or clearing in
  one shows in the other. OkayConsole's notifications carry no page number in the file (the launcher would read it as
  one of its tabs). The two programs post their own events under their own keys, so one event the launcher and
  OkayConsole both noticed can show twice.
- **News.** The Home cards show the launcher's release notes (`news.cfg`, format moved to `shared/NewsFeed.hpp`): up to
  three notes of the newest releases, then friends online and unread messages.

- **The loading screen** (owner, 2026-11-30: "adding a loading screen to console mode would be nice", then "i want the
  loading screen to actually do something"; model `console/src/Loading.hpp`, drawing `DrawLoading` in
  `console/src/PagesDraw.cpp`). Shown from the first frame (OkayConsole no longer scans before its first frame); it is
  where OkayConsole gets ready, every step real work with its own words, share of the bar and time limit, side by side:
  the sign-in checked with the server on the social worker (`AccountService::CheckSession`: renewed when it can; expired
  or unreachable becomes a notification, signing in stays the launcher's), the library and the installed programs
  (launcher, player, editor there and not empty; anything missing points to Versions > Verify files) on a worker thread
  of its own, the covers of Home's first 16 games decoded into textures two a frame (at most 96 MB of pixels), friends,
  messages and the Store list (the social worker's first round), updates for Store games from that list (queued in the
  shared download queue when Settings > Store > "Update games automatically" is on, which it is by default; the queue
  carries on what was downloading), and the controllers. The bar moves only by finished work and reaches 100% only
  when every step has finished, failed or run out of time; a failure is a notification, never a stuck screen. At the
  end a summary ("2 updates ready · 3 friends online · 1 new message") shows for 1.2 s, then the screen fades into Home
  (`okay::SplashFinish`, the splash's fade, moved with `SplashSteps` and the mark's shape `SplashCube` into
  `shared/SplashSteps.hpp`). Any press skips it; the steps carry on behind. The mark is the splash's own isometric cube.
- **Starting a game** (`GameStartScreen`, `DrawGameStart`): "Starting <game>…" over the game's cover until its window is
  up (`SystemHost::ProgramHasWindow`: EnumWindows on Windows) or 15 s (3 s where that cannot be told), then OkayConsole
  minimises; when the game ends OkayConsole comes back with a short "Welcome back" fade.

Not done for the loading screen: updates of OkayConsole itself and of the launcher are not checked there (the
launcher's updater does that); the library's files are read on the worker but the list is put together (export checks)
on the screen's thread when the scan has finished.

Not done / unverified: nothing of this has run on Windows (the named mutexes, `AllowSetForegroundWindow` and whether
Windows lets the other window take the focus, `MoveFileExW` over a file the other program is reading, a detached
player);
it is tested on Linux with two in-process "programs" on one temporary folder. A resumed or handed-over download starts
again from zero. OkayConsole's own message and friend notifications and the launcher's are separate events (keys).

## System services

Library `okayconsole_system` in `console/system/` (feature map 17.22). A pure core, tested on Linux
(`tests/test_okayconsole_system.cpp`, test `okayconsole_system`), and one Windows file behind `SystemHost`
(`src/SystemHostWin32.cpp`). It links nothing of the engine; it builds on OkayInstaller's Windows backend
(`okayinstall::win::Registry`, `JoinCommandLine`) and core (`WriteDurable`), and uses the header-only `okay::TapHold`
and `okay::feed::Feed`.

**Power.** `PowerMenu` is the confirmation step the UI shows. Lock goes at once. Restart, Shut down and Sign out always
ask, and Sleep asks while downloads run. The question says what closes or stops (the running game, the number of
downloads). A question left for 30 seconds is cancelled, so a stray press later cannot shut the PC down. Sleep is
refused with a reason on a PC that cannot sleep. `Perform` hands the action to the host: `SetSuspendState`,
`ExitWindowsEx` with `SE_SHUTDOWN_NAME` enabled first (restart, power off), `ExitWindowsEx(EWX_LOGOFF)`, `LockWorkStation`.

**Battery.** `FromWin32Fields` reads `GetSystemPowerStatus`'s fields (255 means unknown, BatteryFlag 128 means no
battery, 8 means charging). `BatteryIconFor` and `BatteryText` feed the top bar. `BatteryWarnings` warns once at 20% and once at
10% on battery; plugging in re-arms both.

**Idle and keep awake.** `IdleTimer` counts only while OkayConsole is in front and nothing plays: it dims after 5 minutes,
asks once for the controllers to turn off after 15 minutes, and stops holding the display after 30 minutes so Windows'
own display timeout works. Any input wakes it. `KeepAwake` calls `SetThreadExecutionState` (display and system required
while held, `ES_CONTINUOUS` alone to let go) only when the wanted value changes. Turning controllers off is only a
request: XInput has no call for it.

**Start at sign-in (off by default).** One per-user value `OkayConsole` in `HKCU\Software\Microsoft\Windows\CurrentVersion\Run`
holding `"<path>\OkayConsole.exe" --fullscreen --at-sign-in`. It is not a shell replacement: Explorer and the desktop
start as always. `SetStartup` reads the Run key and writes it back with every other program's value unchanged
(OkayInstaller's `Registry::Write` sets a key to exactly the values given); a key it cannot keep exactly is left alone
with a reason. `QueryStartup` says Off, On, OtherCommand (another copy or command line) or Unknown.

**Boot-loop guard.** `BootGuard` keeps `okayconsole_signin.txt` (`failed <n>` and `paused <0|1>`) in the data folder.
A start with `--at-sign-in` counts as failed until the program calls `MarkGood` (Home drawn and running a few seconds).
After three failed sign-in starts in a row the next one quits at once and the desktop stays, and so does every later one,
until a start by hand reaches `MarkGood`. A damaged file reads as a clean state, so it never blocks a start for ever.
This is the same idea as Live Updates' start-up guard (`BeginLaunch` / `MarkLaunchGood` in `shared/ContentSync.hpp`),
which is tied to content versions and roll-back, so it is not shared.

**Return to the desktop.** `EscapeDetector` takes every pad's buttons OR-ed together and whether Esc is down, with the
frame time. A short Guide press is the guide panel. Holding Guide, or Back + Start together (for pads whose Guide the
system keeps), or Esc, for 3 seconds returns to the desktop, once per hold; `Progress` gives the "keep holding" ring.
The timing is `okay::TapHold` (`engine/include/okay/Input/TapHold.hpp`, moved from the vehicle scheme's enter key).
`SystemHost::ShowDesktop` minimises OkayConsole's own windows and brings the shell's desktop window forward; OkayConsole
keeps running.

**Notifications.** The bell's list is the launcher's feed, moved out of `launcher/main.cpp` into
`shared/NotificationFeed.hpp` (`okay::feed::Feed`) so both programs use one feed and one file format. `Notifications`
uses the launcher's own `notifications.cfg` (since "One experience": read, merged and written under the file lock, read
again when the launcher changed it), saves after every change, gives keys per kind (`download:`, `update:`, `friend-online:`, `achievement:`) so nothing shows twice, and queues
toasts one at a time (a toast whose notification was read or cleared meanwhile is skipped).

**Not done / unverified.** The OkayConsole program does not call this library yet. Nothing has run on Windows: the
library is cross-compiled with MinGW and linked into a probe program only (sign-in start, sleep and wake, the shutdown
privilege, `ShowDesktop` focus, a real pad's Guide hold are unverified). OkayInstaller has no option or uninstall step for
the Run value yet; it belongs beside its Start menu and desktop shortcut options once OkayConsole.exe is in the release,
and the uninstaller must remove the value. Task Manager's own "disabled" mark for startup programs is not read.
