---
id: osnet
row: | osnet | OkayScript networking (`okay.net`): TCP, UDP, name lookup, a poller serving many connections from one thread | `Tools\okayscript.exe run examples\okayscript_net\net_echo.okay` (release or test build) | New on `claude2/okayscript-net`, not merged or released yet; tested on Linux (all three targets; Windows through our stand-ins of ws2_32); real Windows is unverified |
---
## osnet. OkayScript networking (`okay.net`)

What it is: OkayScript programs built with the native compiler can now open TCP connections, listen for them, send
UDP datagrams, look up names and serve many connections from one thread with `net.Poller`. Guide: the wiki's
Standard Library Reference, section `okay.net`.

Where: the release (from the first release after this is merged) and the test build from the "Dev build" workflow.
Both ship `Tools\okayscript.exe` with the native compiler and the example folder `examples\okayscript_net`.

Steps on Windows:
1. Open a Command Prompt in the folder where you unpacked the release or test build (the one with `OkaySpace.exe`).
2. Run `Tools\okayscript.exe run examples\okayscript_net\net_echo.okay`.
   This compiles the example to a Windows program and runs it. The program starts a small echo server on this
   computer (127.0.0.1 only), connects five clients to it, sends one UDP message between two sockets and looks up the
   name `localhost`.
3. The first time, **Windows Firewall may ask** whether to allow the program on networks. Everything stays on this
   computer, so it works either way: Cancel is fine (Allow makes no difference here).
4. You should see exactly these seven lines (the same as `examples\okayscript_net\net_echo.out`):
   ```
   echo: hello from client 0
   echo: hello from client 1
   echo: hello from client 2
   echo: hello from client 3
   echo: hello from client 4
   udp: udp ping (from the sender: true)
   localhost is 127.0.0.1
   ```
   If something fails, it prints `network error: ` and the reason instead (for example a refused connection).

What was checked: on Linux, the tests `okayscript/native/tests/run/net_*.okay` for linux-x64, linux-arm64 (our
simulator) and windows-x64 (our stand-ins of the Winsock functions), and the structure of the real `.exe` (it imports
`ws2_32.dll`, checked by `check_pe`). Not checked: a run on real Windows (so the steps above are unverified), a real
ARM64 machine, and IPv6 here (this machine has no IPv6; the test allows that and checks IPv6 where the machine has it).
