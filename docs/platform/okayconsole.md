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
  id wins). A write by one program between the other's read and write can still be lost (no lock across programs).
- Packaging: `OkayConsole.exe` sits beside `OkaySpace.exe` (`scripts/build-windows-dist.sh`, required); it finds the
  player in `Tools/`. Not yet in the Supabase publish or the launcher's updater.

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
keeps OkayConsole's own file, `okayconsole_notifications.cfg` (so two programs never write one file), saves after every
change, gives keys per kind (`download:`, `update:`, `friend-online:`, `achievement:`) so nothing shows twice, and queues
toasts one at a time (a toast whose notification was read or cleared meanwhile is skipped).

**Not done / unverified.** The OkayConsole program does not call this library yet. Nothing has run on Windows: the
library is cross-compiled with MinGW and linked into a probe program only (sign-in start, sleep and wake, the shutdown
privilege, `ShowDesktop` focus, a real pad's Guide hold are unverified). OkayInstaller has no option or uninstall step for
the Run value yet; it belongs beside its Start menu and desktop shortcut options once OkayConsole.exe is in the release,
and the uninstaller must remove the value. Task Manager's own "disabled" mark for startup programs is not read.
