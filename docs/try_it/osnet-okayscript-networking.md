---
id: osnet
row: | osnet | OkayScript networking (`okay.net`): TCP, UDP, name lookup, a poller serving many connections from one thread | Test build only: `Tools\okayscript.exe run examples\okayscript_net\net_echo.okay` (the release's okayscript.exe has no native compiler yet) | New on `claude2/okayscript-net`, not merged or released; tested on Linux (all three targets; Windows through our stand-ins of ws2_32); real Windows is unverified |
---
## osnet. OkayScript networking (`okay.net`)

What it is: OkayScript programs built with the native compiler can now open TCP connections, listen for them, send
UDP datagrams, look up names and serve many connections from one thread with `net.Poller`. Guide: the wiki's
Standard Library Reference, section `okay.net`.

Can it be tried in the release? **Not yet.** The release's `Tools\okayscript.exe` is the script runner without the
native compiler (the native compiler is built outside releases for now). The **test build** from the "Dev build"
workflow carries the native `okayscript.exe`.

Steps with a test build on Windows:
1. Open a Command Prompt in the unpacked test build folder.
2. Run `Tools\okayscript.exe run examples\okayscript_net\net_echo.okay`.
3. You should see five lines `echo: hello from client 0` to `echo: hello from client 4`, then
   `udp: udp ping (from the sender: true)` and `localhost is 127.0.0.1` (as in `examples\okayscript_net\net_echo.out`).
   Windows Firewall should not ask: everything stays on 127.0.0.1.

What was checked: on Linux, the tests `okayscript/native/tests/run/net_*.okay` for linux-x64, linux-arm64 (our
simulator) and windows-x64 (our stand-ins of the Winsock functions), and the structure of the real `.exe` (it imports
`ws2_32.dll`, checked by `check_pe`). Not checked: a run on real Windows, a real ARM64 machine, and IPv6 here (this
machine has no IPv6; the test allows that and checks IPv6 where the machine has it).
