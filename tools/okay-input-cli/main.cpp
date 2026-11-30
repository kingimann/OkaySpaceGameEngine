// okay-input-cli: the test tool for OkayInput's virtual output (stage 6, docs/engine/input_plan.md section 13.5), until
// stage 7's OkayInput.exe exists. It runs a remapping profile (.okayremap) on the controllers that are plugged in (or a
// capture file) and prints every key and mouse event it sends.
//
//   okay-input-cli --map <profile.okayremap> [--virtual-output] [--replay <capture.okaypadcap>] [--seconds N] [--quiet]
//   okay-input-cli --keys        every key name with its Windows scan code and virtual-key code
//   okay-input-cli --help
//
// Off by default: without --virtual-output (or the setting OKAY_INPUT_VIRTUAL_OUTPUT=1) it is a dry run that only prints
// what it would send. With it, on Windows, the events go to every program through SendInput, the low-level keyboard and
// mouse hooks run (for keyboard-map / keyboard-block lines and the panic hotkey), and Ctrl+Alt+Pause turns everything off
// at once. The Linux build never sends anything system-wide: it always uses the fake sink and prints.
//
// Our own program, written from our own headers (okay/Input/VirtualOutput.hpp, PadRemap.hpp, PadCapture.hpp,
// PlatformGamepad.hpp) and okay::platform's controller interface.
#include "okay/Input/InputHost.hpp"
#include "okay/Input/PadCapture.hpp"
#include "okay/Input/PadRemap.hpp"
#include "okay/Input/PlatformGamepad.hpp"
#include "okay/Input/VirtualOutput.hpp"
#include "okay/Platform/Platform.hpp"
#ifdef _WIN32
#include "../../okayinput/os/win32/Win32VirtualOutput.hpp"
#endif
#include <atomic>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

using namespace okay;
namespace pf = okay::platform;

namespace {

std::atomic<bool> g_stop{false};
void OnSignal(int) { g_stop.store(true); }

/// Controllers from okay::platform (as the engine's own adapter does, engine/src/Input/EngineInputHost.cpp).
class PlatformDevices final : public okayinput::DeviceBackend {
public:
    explicit PlatformDevices(pf::Backend* b) : m_b(b) {}
    int GamepadDeviceCount() override { return m_b ? m_b->GamepadDeviceCount() : 0; }
    bool IsGamepad(int i) override { return m_b && m_b->IsGamepad(i); }
    std::unique_ptr<pf::Gamepad> OpenGamepad(int i) override { return m_b ? m_b->OpenGamepad(i) : nullptr; }
    std::uint64_t TicksMs() override { return m_b ? m_b->TicksMs() : 0; }
private:
    pf::Backend* m_b;
};

/// Prints each event (with the time) and passes it on.
class PrintingSink final : public vout::OutputSink {
public:
    PrintingSink(vout::OutputSink* next, pf::Backend* clock, bool quiet, const char* prefix)
        : m_next(next), m_clock(clock), m_quiet(quiet), m_prefix(prefix) {}
    bool Send(const vout::OutEvent* ev, std::size_t n) override {
        if (!m_quiet)
            for (std::size_t i = 0; i < n; ++i) {
                const unsigned long long t = m_clock ? (unsigned long long)m_clock->TicksMs() : 0ull;
                std::printf("%8llu ms  %s%s\n", t, m_prefix, vout::Describe(ev[i]).c_str());
            }
        m_count += n;
        std::fflush(stdout);
        return m_next ? m_next->Send(ev, n) : true;
    }
    const char* Name() const override { return m_next ? m_next->Name() : "printing only"; }
    std::size_t Count() const { return m_count; }
private:
    vout::OutputSink* m_next;
    pf::Backend* m_clock;
    bool m_quiet;
    const char* m_prefix;
    std::size_t m_count = 0;
};

void Usage() {
    std::printf(
        "okay-input-cli: try an OkayInput remapping profile with keyboard and mouse virtual output (stage 6).\n\n"
        "  okay-input-cli --map <profile.okayremap> [--virtual-output] [--replay <capture.okaypadcap>] [--seconds N] [--quiet]\n"
        "  okay-input-cli --keys     list key names with their Windows scan and virtual-key codes\n\n"
        "Without --virtual-output (or the setting OKAY_INPUT_VIRTUAL_OUTPUT=1) nothing is sent: a dry run that prints\n"
        "what would be sent. With it, on Windows, keys and mouse go to every program; Ctrl+Alt+Pause turns it off at once\n"
        "and releases every key. Ctrl+C ends the tool (everything is released). The Linux build only prints.\n"
        "Limits: games with anti-cheat may ignore or flag injected input (Windows marks it injected; we do not hide it);\n"
        "programs running as administrator do not get it (no elevation, no UIAccess, no driver).\n");
}

void ListKeys() {
    std::printf("%-14s %-10s %s\n", "key", "scan", "vk");
    for (int c = 1; c < 256; ++c) {
        const char k = (char)c;
        if (k >= 'A' && k <= 'Z') continue;
        vout::WinKey wk;
        if (vout::Canon(k) != k || !vout::WinKeyFor(k, wk)) continue;
        char scan[16];
        if (wk.scan) std::snprintf(scan, sizeof scan, "%s0x%02X", wk.extended ? "E0 " : "", wk.scan);
        else std::snprintf(scan, sizeof scan, "-");
        std::printf("%-14s %-10s 0x%02X\n", KeyToken(k).c_str(), scan, wk.vk);
    }
}

bool ReadFile(const std::string& path, std::string& out) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    std::ostringstream s;
    s << f.rdbuf();
    out = s.str();
    return true;
}

} // namespace

int main(int argc, char** argv) {
    std::vector<std::string> args(argv + 1, argv + argc);
    std::string mapPath, replayPath;
    double seconds = 0;
    bool quiet = false;
    for (std::size_t i = 0; i < args.size(); ++i) {
        const std::string& a = args[i];
        auto next = [&](std::string& v) { if (i + 1 >= args.size()) return false; v = args[++i]; return true; };
        if (a == "--help" || a == "-h") { Usage(); return 0; }
        if (a == "--keys") { ListKeys(); return 0; }
        if (a == "--map") { if (!next(mapPath)) { Usage(); return 2; } }
        else if (a == "--replay") { if (!next(replayPath)) { Usage(); return 2; } }
        else if (a == "--seconds") { std::string v; if (!next(v)) { Usage(); return 2; } seconds = std::atof(v.c_str()); }
        else if (a == "--quiet") quiet = true;
        else if (a == vout::kFlag) {}
        else { std::printf("unknown argument: %s\n\n", a.c_str()); Usage(); return 2; }
    }
    if (mapPath.empty()) { Usage(); return 2; }

    // The profile.
    std::string text, err;
    if (!ReadFile(mapPath, text)) { std::printf("cannot read %s\n", mapPath.c_str()); return 2; }
    PadRemapProfile profile;
    std::vector<std::string> warnings;
    if (!ParsePadRemap(text, profile, &err, &warnings)) { std::printf("%s: %s\n", mapPath.c_str(), err.c_str()); return 2; }
    for (const std::string& w : warnings) std::printf("%s: %s\n", mapPath.c_str(), w.c_str());
    const std::string profileName = profile.name.empty() ? mapPath : profile.name;
    std::printf("profile \"%s\": %zu device block(s), %zu keyboard line(s)\n", profileName.c_str(), profile.entries.size(), profile.keyboard.size());
    for (const KeyboardRule& r : profile.keyboard)
        std::printf("  real key %s -> %s\n", KeyToken(r.from).c_str(), r.to ? KeyToken(r.to).c_str() : "(blocked)");
    PadRemaps::Reset();
    PadRemaps::Set(PadRemaps::User, profile);

    // The switch. Off unless asked for.
    std::string why;
    const bool requested = vout::OutputRequested(args, std::getenv(vout::kEnvVar), &why);

    pf::Backend* be = pf::Get(pf::BackendKind::Own);
    if (be) {
        pf::InitFlags fl;
        fl.video = false; fl.audio = false; fl.gamepad = true;
        if (!be->Init(fl)) std::printf("controllers: the platform did not start (%s); only --replay works\n", be->LastError().c_str());
    }
    PlatformDevices devices(be);
    okayinput::SetDeviceBackend(&devices);

    vout::FakeSink fake;
#ifdef _WIN32
    vout::win32::SendInputSink real;
    vout::OutputSink* target = requested ? static_cast<vout::OutputSink*>(&real) : &fake;
    const bool system = requested;
#else
    vout::OutputSink* target = &fake;
    const bool system = false;
#endif
    PrintingSink printer(target, be, quiet, system ? "sent: " : "would send: ");
    vout::VirtualOutput vo(&printer);
    auto printLog = [](const std::string& s) { std::printf("%s\n", s.c_str()); std::fflush(stdout); };
    vo.SetLog(printLog);
    vo.SetRules(vout::KeyboardRules::From(profile), profileName);
    if (!requested) {
        std::printf("Dry run: virtual output is OFF, nothing is sent to other programs and no keyboard hook runs (so the\n"
                    "keyboard lines do nothing). The pad's events below are only printed. Add %s (or set %s=1)\n"
                    "to send them.\n", vout::kFlag, vout::kEnvVar);
        vo.SetLog(nullptr);   // the controller runs to print; its "ON" line would only confuse
        vo.Enable("dry run");
        vo.SetLog(printLog);
    } else if (!system) {
        std::printf("Linux build: the fake sink is used, nothing is sent outside this program (no uinput, nothing system-wide).\n");
        vo.Enable(why + ", fake sink on Linux");
    } else {
        vo.Enable(why);
    }

#ifdef _WIN32
    vout::win32::Hooks hooks;
    if (system) {
        vout::win32::InstallCrashRelease(&vo);
        std::string herr;
        if (!hooks.Start(vo, &herr)) {
            vo.Disable("the keyboard hook could not start, so the panic hotkey would not work");
            std::printf("%s\n", herr.c_str());
            return 1;
        }
        std::printf("Keyboard and mouse hooks on (they read keys for keyboard lines and the panic hotkey %s).\n", vout::kPanicName);
    }
#endif
    std::signal(SIGINT, OnSignal);
    std::signal(SIGTERM, OnSignal);
#ifdef SIGBREAK
    std::signal(SIGBREAK, OnSignal);   // Ctrl+Break, which the console may also see when Ctrl+Alt+Pause is pressed in it
#endif

    PadSet pads;
    PadStreamSession replay;
    if (!replayPath.empty()) {
        if (!replay.BeginReplay(replayPath, &err)) { std::printf("%s: %s\n", replayPath.c_str(), err.c_str()); vo.Disable("bad capture"); return 2; }
        std::printf("replaying %s\n", replayPath.c_str());
    } else {
        pads.OpenAll();
        int n = 0;
        for (int p = 0; p < Input::kMaxGamepads; ++p) if (pads.Pad(p)) { ++n; std::printf("controller %d: %s\n", p + 1, pads.Pad(p)->Name()); }
        if (!n) std::printf("no controller yet; plug one in\n");
    }
    std::printf("Running%s. Ctrl+C ends it.\n", seconds > 0 ? (" for " + std::to_string((int)seconds) + " s").c_str() : "");
    std::fflush(stdout);

    const std::uint64_t start = devices.TicksMs();
    const float dt = 1.0f / 120.0f;
    std::vector<char> gameKeys;   // the pad's own stand-in keys for a game: not virtual output, ignored here
    int exitCode = 0;
    while (!g_stop.load()) {
        if (be) {
            pf::Event e;
            while (be->PollEvent(e)) {
                if (replay.Replaying()) continue;
                if (e.type == pf::EventType::GamepadAdded) {
                    const int p = pads.Add(e.deviceId);
                    if (p >= 0 && pads.Pad(p)) std::printf("controller %d connected: %s\n", p + 1, pads.Pad(p)->Name());
                } else if (e.type == pf::EventType::GamepadRemoved) {
                    const int p = pads.Remove(e.deviceId);
                    if (p >= 0) { std::printf("controller %d disconnected\n", p + 1); vo.ReleaseAll("a controller was unplugged"); }
                }
            }
        }
        if (replay.Replaying()) replay.Frame(pads, dt);
        gameKeys.clear();
        pads.Feed(gameKeys, dt);
        vo.ApplyPadFrame(PadOutputs::Keys(), PadOutputs::MouseButtons(), PadOutputs::TakeMouseMove());
        vo.Pump();
        if (!vo.Enabled()) { std::printf("virtual output is off; okay-input-cli stops.\n"); break; }
        if (replay.Replaying() && replay.ReplayFinished()) { std::printf("the capture ended\n"); break; }
        if (seconds > 0 && (double)(devices.TicksMs() - start) >= seconds * 1000.0) break;
        if (be) be->DelayMs(8);
    }
#ifdef _WIN32
    hooks.Stop();
#endif
    if (!requested) vo.SetLog(nullptr);
    vo.Disable(g_stop.load() ? "Ctrl+C" : "okay-input-cli finished");
#ifdef _WIN32
    vout::win32::InstallCrashRelease(nullptr);
    if (system && real.Refused())
        std::printf("Windows refused %lu event(s) (a program running as administrator in front, or input blocked).\n", real.Refused());
#endif
    const vout::HookCounts c = vo.Counts();
    std::printf("events %s: %zu; hook: %llu real keys, %llu of ours ignored (loop guard), %llu injected by others, %llu swallowed, "
                "%llu mouse events of ours ignored, %llu panic\n",
                system ? "sent" : "printed", printer.Count(), (unsigned long long)c.realKeys, (unsigned long long)c.ourKeys,
                (unsigned long long)c.otherInjectedKeys, (unsigned long long)c.swallowed, (unsigned long long)c.ourMouse,
                (unsigned long long)c.panics);
    pads.CloseAll();
    okayinput::SetDeviceBackend(nullptr);
    return exitCode;
}
