---
id: osasyncio
row: | osasyncio | OkayScript async I/O: `async` code awaits sockets (`ReadAsync`, `WriteAsync`, `AcceptAsync`, `ConnectAsync`), files (`async.ReadFile`, `WriteFile`, `AppendFile`) and other programs (`okay.process`) without a thread per waiting task | `Tools\okayscript.exe run examples\okayscript_async\async_echo_server.okay demo` | New on `claude2/okayscript-async-io`, not merged or released; tested on Linux (all three targets; Windows through our stand-ins); real Windows is unverified |
---
## osasyncio. OkayScript async I/O: awaiting sockets, files and programs (design note 73.7, branch `claude2/okayscript-async-io`, not merged or released yet)

An `async` function can now wait for a socket, a file or another program with `await`. A waiting task holds no thread:
sockets are watched by one reactor thread (epoll on Linux, `WSAPoll` on Windows); files and programs wait on a small
pool of blocking threads (`async.Offload`; Windows has no IOCP backend yet, Linux no io_uring). `okay.process` starts a
program without waiting for it: write to its input, read its output and errors as they come, wait with a time limit,
`Kill` it, or `await p.WaitAsync()`. No TLS (encryption stays with libsodium, rule 18). Guides:
[Multithreading and Async](../wiki/okayscript/Multithreading-and-Async.md#waiting-on-sockets-files-and-programs) and
[Standard Library Reference](../wiki/okayscript/Standard-Library-Reference.md#okayprocess).

1. Open a Command Prompt in the install folder and run
   `Tools\okayscript.exe run examples\okayscript_async\async_echo_server.okay demo`. You should see
   `demo: 60 of 60 lines came back` and then `server stopped: 21 clients served, 60 lines echoed`. (The server and 20
   client tasks run in one program; no thread waits for a socket.)
2. Two windows: in the first run `Tools\okayscript.exe run examples\okayscript_async\async_echo_server.okay`. It
   prints `echo server on 127.0.0.1:7878: waiting for clients (stop it with async_echo_client.okay, or Ctrl+C)`.
   Windows may ask whether to allow network access; loopback works either way.
3. In the second window run `Tools\okayscript.exe run examples\okayscript_async\async_echo_client.okay`. You should
   see `50 clients, 150 of 150 lines came back (N ms)` and `server said: bye`; the first window then prints
   `server stopped: 51 clients served, 150 lines echoed` and ends.
4. Without the server running, step 3 prints `client: connection refused (is async_echo_server.okay running?)`.
   (Windows before 10 version 2004 may report this differently: unverified.)
5. Files and programs: the runnable examples on the guide page above (a file written and read back with `await`, a
   child program started with `okay.process.Start` and read through a pipe) can be pasted into a file and run with
   `Tools\okayscript.exe run`.

Verified: all of the above on Linux (steps 1 to 3 run by hand with the compiler built here; step 1 is also in
`okayscript/native/tests/shipped_examples.sh`); the native tests `run/async_net`, `run/async_files`,
`run/async_process` and `run/thread_async_echo` pass on linux-x64, on linux-arm64 in our simulator and on windows-x64
through our stand-ins of the Windows calls (the echo test 1000 times on each). Unverified: a real Windows PC (`WSAPoll`,
non-blocking sockets, `CreateProcessW` pipes, `TerminateProcess`), real ARM64 hardware, and that the release copies
the two new example files (`examples/okayscript_async` is in `EXAMPLE_DIRS` of `scripts/build-windows-dist.sh`).
