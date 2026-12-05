// OkayInput.exe's held file, watchdog loop and sleep / lock classification (Watchdog.hpp). Pure; our own code.
#include "Watchdog.hpp"
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <system_error>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#  define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#  define NOMINMAX
#endif
#include <windows.h>
#endif

namespace okay::inputapp {

namespace {
const char kHeader[] = "okayinput-held 1";

std::string Hex(unsigned v) {
    char b[16];
    std::snprintf(b, sizeof b, "%x", v);
    return b;
}
bool ParseHex(const std::string& s, unsigned& out) {
    if (s.empty() || s.size() > 8) return false;
    unsigned v = 0;
    for (char c : s) {
        unsigned d;
        if (c >= '0' && c <= '9') d = (unsigned)(c - '0');
        else if (c >= 'a' && c <= 'f') d = (unsigned)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') d = (unsigned)(c - 'A' + 10);
        else return false;
        v = v * 16 + d;
    }
    out = v;
    return true;
}
} // namespace

HeldSnapshot SnapshotOf(const vout::VirtualOutput& vo) {
    HeldSnapshot s;
    for (int k = 1; k < 256; ++k)
        if (vo.KeyDown((char)k)) s.keys.push_back((char)k);
    s.buttons = vo.MouseDown() & 0x1Fu;
    return s;
}

std::string EncodeHeld(const HeldSnapshot& s) {
    std::string t = kHeader;
    t += "\nkeys";
    for (char k : s.keys) t += " " + Hex((unsigned char)k);
    t += "\nbuttons " + Hex(s.buttons & 0x1Fu) + "\n";
    return t;
}

bool DecodeHeld(const std::string& text, HeldSnapshot& out) {
    out = HeldSnapshot();
    std::istringstream in(text);
    std::string line;
    if (!std::getline(in, line)) return false;
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (line != kHeader) return false;
    bool seen[256] = {};
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::istringstream ls(line);
        std::string word;
        ls >> word;
        if (word == "keys") {
            std::string h;
            while (ls >> h) {
                unsigned v = 0;
                if (!ParseHex(h, v) || v == 0 || v > 255) continue;   // a bad code is skipped, the rest still released
                if (seen[v]) continue;
                seen[v] = true;
                out.keys.push_back((char)v);
            }
        } else if (word == "buttons") {
            std::string h;
            unsigned v = 0;
            if (ls >> h && ParseHex(h, v)) out.buttons = v & 0x1Fu;
        }
    }
    return true;
}

std::vector<vout::OutEvent> ReleaseEvents(const HeldSnapshot& s) {
    std::vector<vout::OutEvent> ev;
    for (char k : s.keys) ev.push_back(vout::OutEvent::Key(k, false));
    for (int b = 0; b < 5; ++b)
        if (s.buttons & (1u << b)) ev.push_back(vout::OutEvent::Button(b, false));
    return ev;
}

bool WriteHeldFile(const std::string& path, const HeldSnapshot& s) {
    namespace fs = std::filesystem;
    const fs::path p = fs::u8path(path);
    fs::path tmp = p;
    tmp += ".tmp";
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        if (!f) return false;
        f << EncodeHeld(s);
        if (!f.flush()) return false;
    }
    std::error_code ec;
#ifdef _WIN32
    // Replace the old file in one step (std::filesystem::rename does not replace an existing file with every MinGW runtime).
    if (!MoveFileExW(tmp.wstring().c_str(), p.wstring().c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        fs::remove(tmp, ec);
        return false;
    }
#else
    fs::rename(tmp, p, ec);   // rename(2) replaces the old file atomically
    if (ec) { fs::remove(tmp, ec); return false; }
#endif
    return true;
}

bool ReadHeldFile(const std::string& path, HeldSnapshot& out) {
    std::ifstream f(std::filesystem::u8path(path), std::ios::binary);
    if (!f) return false;
    std::ostringstream s;
    s << f.rdbuf();
    return DecodeHeld(s.str(), out);
}

WatchdogResult RunWatchdog(WatchdogEnv& env, int stepMs, long long maxWaitMs) {
    WatchdogResult r;
    long long waited = 0;
    if (stepMs < 1) stepMs = 1;
    while (!env.WaitParentEnded(stepMs)) {
        waited += stepMs;
        if (maxWaitMs >= 0 && waited >= maxWaitMs) return r;
    }
    r.parentEnded = true;
    std::string text;
    if (!env.ReadHeld(text)) { r.cleanExit = true; return r; }
    HeldSnapshot s;
    if (!DecodeHeld(text, s)) {
        env.Log("[okayinput-watchdog] the held file is not one this version reads; nothing released");
        env.RemoveHeld();
        return r;
    }
    const std::vector<vout::OutEvent> ev = ReleaseEvents(s);
    if (!ev.empty()) {
        env.Sink().Send(ev.data(), ev.size());
        for (const vout::OutEvent& e : ev) env.Log("[okayinput-watchdog] released " + vout::Describe(e));
    }
    r.released = (int)ev.size();
    env.Log("[okayinput-watchdog] OkayInput ended without closing; released " + std::to_string(r.released) +
            " key(s) and button(s)");
    env.RemoveHeld();
    return r;
}

std::vector<std::string> WatchdogArgs(unsigned long pid, const std::string& heldFile) {
    return {kWatchdogFlag, std::to_string(pid), heldFile};
}

bool ParseWatchdogArgs(const std::vector<std::string>& args, unsigned long& pid, std::string& heldFile) {
    for (size_t i = 0; i < args.size(); ++i) {
        if (args[i] != kWatchdogFlag) continue;
        if (i + 2 >= args.size()) return false;   // the pid and the file must follow
        const std::string& p = args[i + 1];
        if (p.empty() || p.size() > 10) return false;
        unsigned long v = 0;
        for (char c : p) {
            if (c < '0' || c > '9') return false;
            v = v * 10 + (unsigned long)(c - '0');
        }
        if (v == 0 || args[i + 2].empty()) return false;
        pid = v;
        heldFile = args[i + 2];
        return true;
    }
    return false;
}

SystemEvent ClassifySystemMessage(unsigned msg, std::uint64_t wParam) {
    using namespace sysmsg;
    if (msg == WmPowerBroadcast) {
        if (wParam == PbtApmSuspend) return SystemEvent::Sleep;
        if (wParam == PbtApmResumeSuspend || wParam == PbtApmResumeAutomatic) return SystemEvent::Resume;
        return SystemEvent::None;
    }
    if (msg == WmWtsSessionChange) {
        switch ((unsigned)wParam) {
            case WtsSessionLock:       return SystemEvent::Lock;
            case WtsSessionUnlock:     return SystemEvent::Unlock;
            case WtsConsoleDisconnect:
            case WtsRemoteDisconnect:  return SystemEvent::Disconnect;
            case WtsSessionLogoff:     return SystemEvent::SignOut;
            default:                   return SystemEvent::None;
        }
    }
    if (msg == WmEndSession) return wParam ? SystemEvent::SignOut : SystemEvent::None;   // FALSE: the end was cancelled
    return SystemEvent::None;
}

bool ReleasesOn(SystemEvent e) {
    return e == SystemEvent::Sleep || e == SystemEvent::Lock || e == SystemEvent::Disconnect || e == SystemEvent::SignOut;
}

const char* SystemEventText(SystemEvent e) {
    switch (e) {
        case SystemEvent::Sleep:      return "the computer went to sleep";
        case SystemEvent::Resume:     return "the computer woke up";
        case SystemEvent::Lock:       return "the session was locked";
        case SystemEvent::Unlock:     return "the session was unlocked";
        case SystemEvent::Disconnect: return "the session was disconnected";
        case SystemEvent::SignOut:    return "Windows is signing out or shutting down";
        default:                      return "";
    }
}

} // namespace okay::inputapp
