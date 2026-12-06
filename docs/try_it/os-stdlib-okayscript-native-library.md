---
id: os-stdlib
row: | os-stdlib | OkayScript native compiler: buffered reading and writing (`okay.io`), seek and reads at an offset, environment changes, a working folder for a started program; `Once`, `WaitGroup`, `Condition`, read-write locks, timed waits and `thread.Pool` | Test build only: `Tools\okayscript.exe run okayscript\native\tests\run\io_buffered.okay` (needs the repository's test files); section os-stdlib below | Not in a release: the release's `okayscript.exe` is the script runner; test builds carry the native compiler. Tested on Linux (linux-x64, linux-arm64 in our simulator, windows-x64 on our stand-ins); real Windows unverified |
---
## os-stdlib. OkayScript native standard library: `okay.io`, seek, environment, working folder, threads

**Read this first: the release zip does not have the native compiler.** The release's `Tools\okayscript.exe` is the
script runner. A test build (Versions page, "Get test builds") replaces it with the native compiler, which has
`okayscript run`. Nothing of this was run on a real Windows machine (unverified); it was run on Linux, for windows-x64
on our stand-ins of the Windows functions.

1. Get a test build that has branch `claude2/okayscript-stdlib-gaps` merged, and a copy of the repository's
   `okayscript\native\tests\run` folder.
2. `Tools\okayscript.exe run io_buffered.okay` writes and reads files through a Reader and a Writer (lines with
   "\r\n", a 70000-byte line, ReadBytes, appending) and prints 20 lines; they must be the same as `io_buffered.out`
   next to it (first line `278913`, last lines `OpenReader missing: no such file or folder` and `false`).
3. `Tools\okayscript.exe run fs_seek.okay` prints the file size and position after Seek, ReadAt and WriteAt
   (compare with `fs_seek.out` next to it).
4. `Tools\okayscript.exe run os_env_change.okay` sets and unsets a variable and starts itself in another folder
   (compare with `os_env_change.out`).
5. For your own program: `import okay.io as io`, then `var r = io.Stdin()` and `try r.ReadLine(line)` in a loop;
   `var w = io.Stdout()`, `try w.WriteLine("...")`, `try w.Flush()`.
6. `Tools\okayscript.exe run thread_pool.okay`, `thread_rwlock.okay`, `thread_once_waitgroup.okay` and
   `thread_timed_waits.okay` print what their `.out` files next to them say (for example `thread_pool.okay` starts
   with `4`, `10`, `81`, `285`).
