// OkayGuard's client checks (engine/include/okay/AntiCheat/AntiCheatChecks.hpp and ClientDetectors.hpp, their plain
// logic) against the OkayScript port (okayscript/engine/okayguard/client_detect.okay through client_detect_c.okay,
// compiled with `okayscript build --emit obj` and linked here).
// Module paths (odd case, backslashes, "\\?\" prefixes, any bytes), the allowlist built by random calls and by
// DefaultModuleAllowlist, CheckModules, CheckDebugger; random rule packs (the built-in rules and rules of every client
// match kind) with CheckProcessAccess, CodeIntegrity sessions (against the file and against the first hash seen, a
// debugger on and off), PE/COFF images (PE32 and PE32+, sections and relocation blocks, then damaged) through Parse,
// RvaToOffset and LoadedSectionBytes, /proc maps lines (real shapes, odd numbers, damaged), CheckInjectedModules,
// CheckExecPrivate, CheckThreads, CheckDrivers, FileRecheck over real files in a temporary folder, ClientScanner sessions
// with random probes and schedules, ClockHeartbeat sessions (honest and drifting clocks, forged, altered, unknown, late
// and replayed answers) and RuntimeGuard sessions. The hashes (NameHash, a file's SHA-256, the heartbeat's HMAC) are
// worked out by the C++ and handed to the port: they stay C++ (rule 18). Our own code.
#include "c_abi.hpp"

#include "okay/AntiCheat/ClientDetectors.hpp"

#include "compare_util.hpp"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <map>
#include <string>
#include <vector>

typedef const uint8_t* (OKAY_C* ProbeFn)(uint64_t user, int32_t kind, const uint8_t* in, uint64_t n, uint64_t* len);

extern "C" {
OKAY_C uint64_t okay_guard_client_new();
OKAY_C void okay_guard_client_free(uint64_t h);
OKAY_C bool okay_guard_client_pack(uint64_t h, const uint8_t* t, uint64_t n, bool builtIns);
OKAY_C void okay_guard_client_builtins(uint64_t h);
OKAY_C void okay_guard_client_allow_clear(uint64_t h);
OKAY_C void okay_guard_client_allow_dir(uint64_t h, const uint8_t* t, uint64_t n);
OKAY_C void okay_guard_client_allow_file(uint64_t h, const uint8_t* t, uint64_t n);
OKAY_C void okay_guard_client_allow_name(uint64_t h, const uint8_t* t, uint64_t n);
OKAY_C void okay_guard_client_allow_default(uint64_t h, const uint8_t* r, uint64_t nr, const uint8_t* w, uint64_t nw, bool hasManifest,
                                            const uint8_t* f, uint64_t nf);
OKAY_C bool okay_guard_client_allowed(uint64_t h, const uint8_t* t, uint64_t n);
OKAY_C uint64_t okay_guard_client_normalize(const uint8_t* t, uint64_t n, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_guard_client_file_name(const uint8_t* t, uint64_t n, uint8_t* out, uint64_t room);
OKAY_C bool okay_guard_client_is_code_file(const uint8_t* t, uint64_t n);
OKAY_C uint64_t okay_guard_client_modules(uint64_t h, const uint8_t* t, uint64_t n, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_guard_client_debugger(bool hl, bool l, bool hr, bool r, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_guard_client_access(uint64_t h, const uint8_t* t, uint64_t n, bool tracer, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_guard_client_code(uint64_t h, const uint8_t* t, uint64_t n, bool debugger, uint8_t* out, uint64_t room);
OKAY_C void okay_guard_client_code_reset(uint64_t h);
OKAY_C uint64_t okay_guard_client_pe(const uint8_t* t, uint64_t n, uint8_t* out, uint64_t room);
OKAY_C bool okay_guard_client_pe_rva(const uint8_t* t, uint64_t n, uint32_t rva, uint32_t* off);
OKAY_C uint64_t okay_guard_client_pe_section(const uint8_t* t, uint64_t n, uint64_t index, uint64_t base, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_guard_client_maps(const uint8_t* t, uint64_t n, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_guard_client_injected(uint64_t h, const uint8_t* t, uint64_t n, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_guard_client_exec(uint64_t h, const uint8_t* t, uint64_t n, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_guard_client_threads(uint64_t h, const uint8_t* s, uint64_t ns, const uint8_t* r, uint64_t nr, uint8_t* out,
                                          uint64_t room);
OKAY_C uint64_t okay_guard_client_drivers(uint64_t h, const uint8_t* t, uint64_t n, uint8_t* out, uint64_t room);
OKAY_C void okay_guard_client_files(uint64_t h, const uint8_t* t, uint64_t n);
OKAY_C uint64_t okay_guard_client_files_step(uint64_t h, ProbeFn fn, uint64_t user, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_guard_client_files_checked(uint64_t h);
OKAY_C void okay_guard_client_scan_new(uint64_t h, double handles, double code, double modules, double exec, double threads, double files,
                                       double drivers, bool hashModules);
OKAY_C uint64_t okay_guard_client_scan_tick(uint64_t h, uint32_t have, ProbeFn fn, uint64_t user, double now, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_guard_client_scan_all(uint64_t h, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_guard_client_scan_available(uint64_t h, uint32_t have, uint8_t* out, uint64_t room);
OKAY_C void okay_guard_client_hb_new(uint64_t h, double tol, uint64_t win, int32_t sustain);
OKAY_C uint32_t okay_guard_client_hb_issue(uint64_t h, uint64_t now, uint64_t nonce);
OKAY_C int32_t okay_guard_client_hb_accept(uint64_t h, uint64_t nonce, uint32_t seq, uint64_t clientMs, bool tagOk, uint64_t now);
OKAY_C uint64_t okay_guard_client_hb_state(uint64_t h, uint8_t* out, uint64_t room);
OKAY_C void okay_guard_client_hb_reset(uint64_t h);
OKAY_C void okay_guard_client_guard_new(uint64_t h, int32_t mode);
OKAY_C bool okay_guard_client_guard_tick(uint64_t h, uint32_t have, ProbeFn fn, uint64_t user);
OKAY_C uint64_t okay_guard_client_guard_log(uint64_t h, uint8_t* out, uint64_t room);
}

namespace {

using namespace okayac;

// ---- the answers as the port writes them

std::string SignalsText(const std::vector<Signal>& v) {
    std::string s;
    for (const Signal& x : v) s += x.rule + "|" + std::to_string((int)x.category) + "|" + x.evidence + "\n";
    return s;
}
std::string FindingsText(const std::vector<Finding>& v) {
    std::string s;
    for (const Finding& x : v) s += x.check + "|" + x.detail + "\n";
    return s;
}
// A C function's text: f(out, room) -> the whole length (a large buffer, then the exact size if it did not fit).
#define TEXT1(fn, a) RoomText([&](uint8_t* o, uint64_t r) { return fn(CBytes(a), (a).size(), o, r); })
#define HTEXT(fn, h, a) RoomText([&](uint8_t* o, uint64_t r) { return fn(h, CBytes(a), (a).size(), o, r); })

std::string Hex(const std::vector<uint8_t>& b) {
    static const char* d = "0123456789abcdef";
    std::string s;
    for (uint8_t c : b) { s += d[c >> 4]; s += d[c & 15]; }
    return s;
}
std::string HexText(InputRandom& r, size_t n) {
    std::string s;
    for (size_t i = 0; i < n; ++i) s += "0123456789abcdef"[r.Below(16)];
    return s;
}

int& compared = TextsCompared();
int& bad = CountedBad();

// ---- inputs

// No made-up path may name a real file on the machine that runs this: the scanner hashes the files its module paths name
// (cd_detail::FileHashCached), and a real C:\Windows\System32\kernel32.dll made the Windows run raise 7 more signals than
// Linux (its sha256 instead of a name hash). So "c:/windows/" is followed by a folder no system has; RealFileInputs()
// checks every undamaged combination before the run. Only MakeFiles' own files are real.
const char* kDirs[] = {"C:\\Windows\\", "c:/windows/okayguard-none/", "C:/Games/My Game/", "/usr/lib/", "/opt/game", "D:\\Steam\\steamapps\\",
                       "\\\\?\\C:\\Games\\X\\", "/home/p/.local/share/game/", "", "/"};
const char* kNames[] = {"x.dll", "Cheat.DLL", "kernel32.dll", "GameOverlayRenderer64.dll", "discordhook.dll", "speed.asi", "game.exe",
                        "libc.so.6", "inject.so", "a", ".dll", "x.DyLib", "drv.sys", "noext", "w.com", "z.Exe."};
std::string PathText(InputRandom& r) {
    std::string s = kDirs[r.Below(10)];
    if (r.Below(3) == 0) s += kDirs[r.Below(10)];
    s += kNames[r.Below(16)];
    if (r.Below(8) == 0) s = DamagedText(r, s, "\\/.?:aZ \x80", 9, true);
    for (char& c : s) if (c == '\n' || c == '\t') c = '?';   // the C interface's lists are lines of tab-separated fields
    return s;
}
std::string RelText(InputRandom& r) {   // a manifest path (forward slashes only: fs::path differs on Windows for '\')
    std::string s;
    const uint32_t n = r.Below(3);
    for (uint32_t i = 0; i < n; ++i) s += std::string(r.Below(2) ? "Data" : "bin") + "/";
    s += kNames[r.Below(16)];
    if (r.Below(10) == 0) s = r.Below(2) ? "." : "..";
    if (r.Below(10) == 0) s += r.Below(2) ? "/" : ".";
    return s;
}

// A random pack: rules of every client match kind (some values the inputs below will meet), as text; parsed by both.
struct PackGen {
    std::vector<std::string> holderHashes, moduleHashes, driverHashes, names, drivers, sections;
};
const char* kCats[] = {"injection", "memory", "process", "file", "automation", "driver", "debugger", "gameplay", "other"};
std::string PackText(InputRandom& r, const PackGen& g) {
    std::string s = "okayac-rules/1\nversion " + std::to_string(1 + r.Below(50)) + "\n";
    const uint32_t rules = r.Below(10);
    for (uint32_t i = 0; i < rules; ++i) {
        const uint32_t pick = r.Below(12);
        // sometimes a built-in rule's id (the pack's copy takes its place; each once), else a new one
        std::string id = pick == 0 ? "ac.inject.unknown_module" : pick == 1 ? "ac.memory.code_patched" : pick == 2 ? "ac.debugger.attached"
                       : "pk.rule" + std::to_string(i);
        if (s.find("rule " + id + "\n") != std::string::npos) id = "pk.rule" + std::to_string(i);
        const char* cat = kCats[r.Below(9)];
        const uint32_t severity = 1 + r.Below(5);
        s += "rule " + id + "\ncategory " + cat + "\nseverity " + std::to_string(severity) + "\n";
        const uint32_t matches = 1 + r.Below(3);
        for (uint32_t m = 0; m < matches; ++m) {
            const uint32_t k = r.Below(11);
            switch (k) {
            case 0: s += "match module_sha256 " + (r.Below(3) ? PickFrom(r, g.moduleHashes) : HexText(r, 64)) + "\n"; break;
            case 1: s += "match module_name " + PickFrom(r, g.names) + "\n"; break;
            case 2: s += "match driver_name " + PickFrom(r, g.drivers) + "\n"; break;
            case 3: s += "match driver_sha256 " + PickFrom(r, g.driverHashes) + "\n"; break;
            case 4: s += "match holder_sha256 " + PickFrom(r, g.holderHashes) + "\n"; break;
            case 5: s += std::string("match access_mask ") + PickFrom(r, std::vector<std::string>{"10", "0x20", "1F0FFF", "0008", "400"}) + "\n"; break;
            case 6: s += "match code_section " + PickFrom(r, g.sections) + "\n"; break;
            case 7: s += "match exec_private_kib " + std::to_string(r.Below(3) ? r.Below(200) : r.Below(20000)) + "\n"; break;
            case 8: s += "match thread_outside 1\n"; break;
            case 9: s += "match tracer 1\n"; break;
            default: s += "match file_changed 1\n"; break;
            }
        }
        s += "end\n";
    }
    return s;
}

// ---- the probes: two scripts with the same seeds, one for each side, each kind its own sequence

struct Files {   // real files in a temporary folder, for FileRecheck and the module hashes
    std::filesystem::path root;
    Integrity manifest;
    std::vector<std::string> modulePaths;   // absolute paths of real files (hashed by FileHashCached)
};

struct Script {
    uint64_t seed;
    std::map<int, InputRandom> gen;
    const PackGen* g = nullptr;
    const Files* files = nullptr;
    std::string text;   // the last answer given to the port
    explicit Script(uint64_t s) : seed(s) {}
    InputRandom& R(int kind) {
        auto it = gen.find(kind);
        if (it == gen.end()) it = gen.emplace(kind, InputRandom(seed * 1000003ull + (uint64_t)kind * 7919ull + 1)).first;
        return it->second;
    }
    std::vector<HandleHolder> Holders() {
        InputRandom& r = R(1);
        std::vector<HandleHolder> v(r.Below(4));
        for (HandleHolder& h : v) {
            const uint32_t a = r.Below(6);
            h.access = a == 0 ? 0x1000 : a == 1 ? 0x38 : a == 2 ? 0x10 : a == 3 ? 0x1fffff : a == 4 ? 0x400 : (uint32_t)r.Next();
            h.pid = r.Below(9000);
            h.system = r.Below(5) == 0;
            h.parent = r.Below(6) == 0;
            const uint32_t im = r.Below(6);
            h.image = im == 0 ? std::string() : std::string(kNames[r.Below(16)]);
            if (im == 1) h.image = "C:\\Tools\\" + h.image;
        }
        return v;
    }
    bool Tracer() { return R(2).Below(4) == 0; }
    std::vector<CodeRegion> Regions() {
        InputRandom& r = R(3);
        std::vector<CodeRegion> v(r.Below(3));
        for (CodeRegion& c : v) {
            c.name = PickFrom(r, g->sections);
            c.address = r.Below(4) * 4096;
            c.memory.resize(r.Below(40));
            for (uint8_t& b : c.memory) b = (uint8_t)r.Below(4);
            if (r.Below(3)) {
                auto e = std::make_shared<std::vector<uint8_t>>(c.memory);
                if (r.Below(2) && !e->empty()) (*e)[r.Below((uint32_t)e->size())] ^= 1;
                if (r.Below(8) == 0) e->push_back(7);
                if (r.Below(10) == 0) e->clear();
                c.expected = e;
            }
        }
        return v;
    }
    std::vector<ModuleInfo> Modules() {
        InputRandom& r = R(4);
        std::vector<ModuleInfo> v(r.Below(5));
        for (ModuleInfo& m : v) {
            m.path = r.Below(3) == 0 && !files->modulePaths.empty() ? PickFrom(r, files->modulePaths) : PathText(r);
            if (r.Below(4) == 0) m.sha256 = r.Below(2) ? PickFrom(r, g->moduleHashes) : HexText(r, 64);
        }
        return v;
    }
    std::vector<ExecRegion> Exec() {
        InputRandom& r = R(5);
        std::vector<ExecRegion> v(r.Below(4));
        for (ExecRegion& e : v) {
            e.base = r.Next();
            e.size = r.Below(10) == 0 ? r.Next() : (uint64_t)r.Below(300000);
        }
        return v;
    }
    std::vector<uint64_t> Starts() {
        InputRandom& r = R(6);
        std::vector<uint64_t> v(r.Below(6));
        for (uint64_t& s : v) s = r.Below(5) == 0 ? 0 : 0x10000 + (uint64_t)r.Below(0x40000);
        return v;
    }
    std::vector<ModuleRange> Ranges() {
        InputRandom& r = R(7);
        std::vector<ModuleRange> v(r.Below(4));
        for (ModuleRange& m : v) {
            m.base = 0x10000 + (uint64_t)r.Below(0x30000);
            m.size = r.Below(0x10000);
        }
        return v;
    }
    std::vector<DriverInfo> Drivers() {
        InputRandom& r = R(8);
        std::vector<DriverInfo> v(r.Below(4));
        for (DriverInfo& d : v) {
            d.name = PickFrom(r, g->drivers);
            if (r.Below(2)) for (char& c : d.name) if (r.Below(2)) c = (char)std::toupper((unsigned char)c);
            if (r.Below(3) == 0) d.sha256 = PickFrom(r, g->driverHashes);
            if (r.Below(6) == 0) for (char& c : d.sha256) c = (char)std::toupper((unsigned char)c);
        }
        return v;
    }
    // The guard's clocks: the verifier's clock ticks on; the game's runs at its own rate (sometimes a speed hack).
    uint64_t trusted = 1000000, game = 5000000;
    double rate = 1.0;
    uint64_t Trusted() {
        InputRandom& r = R(23);
        trusted += r.Below(10) == 0 ? r.Below(20000) : 100 + r.Below(1500);
        return trusted;
    }
    uint64_t Game() {
        InputRandom& r = R(24);
        if (r.Below(200) == 0) rate = r.Below(3) == 0 ? 1.0 : 0.5 + 0.1 * r.Below(12);
        game = (uint64_t)((double)trusted * rate) + (r.Below(30) == 0 ? r.Below(5000) : 0);
        return game;
    }
    bool Local() { return R(20).Below(30) == 0; }
    bool Remote() { return R(21).Below(40) == 0; }
    std::vector<std::string> GuardModules() {
        InputRandom& r = R(22);
        std::vector<std::string> v(r.Below(4));
        for (std::string& m : v) m = PathText(r);
        return v;
    }
};

std::string HoldersText(const std::vector<HandleHolder>& v) {
    std::string s;
    for (const HandleHolder& h : v)
        s += std::to_string(h.access) + "\t" + (h.system ? "1" : "0") + "\t" + (h.parent ? "1" : "0") + "\t" +
             NameHash(h.image.empty() ? std::string("?") : h.image) + "\n";
    return s;
}
std::string RegionsText(const std::vector<CodeRegion>& v) {
    std::string s;
    for (const CodeRegion& c : v)
        s += c.name + "\t" + std::to_string(c.address) + "\t" + (c.expected ? "1" : "0") + "\t" + Hex(c.memory) + "\t" +
             (c.expected ? Hex(*c.expected) : std::string()) + "\t" + Sha256Hex(c.Mem(), c.MemLen()) + "\n";
    return s;
}
std::string ModulesText(const std::vector<ModuleInfo>& v) {
    std::string s;
    for (const ModuleInfo& m : v) s += m.path + "\t" + m.sha256 + "\t" + NameHash(FileNameOf(m.path)) + "\n";
    return s;
}
template <class R>
std::string RangesText(const std::vector<R>& v) {
    std::string s;
    for (const R& m : v) s += std::to_string(m.base) + "\t" + std::to_string(m.size) + "\n";
    return s;
}
std::string StartsText(const std::vector<uint64_t>& v) {
    std::string s;
    for (uint64_t x : v) s += std::to_string(x) + "\n";
    return s;
}
std::string DriversText(const std::vector<DriverInfo>& v) {
    std::string s;
    for (const DriverInfo& d : v) s += d.name + "\t" + d.sha256 + "\n";
    return s;
}
bool FileOk(const Files& f, size_t index) {
    const og::File& e = f.manifest.files[index % f.manifest.files.size()];
    const fs::path p = og::ResolveInside(f.root, e.path);
    return !p.empty() && og::Verify(p, e);
}

// The port's side of the probes.
const uint8_t* OKAY_C PortProbe(uint64_t user, int32_t kind, const uint8_t* in, uint64_t n, uint64_t* len) {
    Script& s = *reinterpret_cast<Script*>(user);
    const std::string input(reinterpret_cast<const char*>(in), n);
    switch (kind) {
    case 1: s.text = HoldersText(s.Holders()); break;
    case 2: s.text = s.Tracer() ? "1" : "0"; break;
    case 3: s.text = RegionsText(s.Regions()); break;
    case 4: s.text = ModulesText(s.Modules()); break;
    case 5: s.text = RangesText(s.Exec()); break;
    case 6: s.text = StartsText(s.Starts()); break;
    case 7: s.text = RangesText(s.Ranges()); break;
    case 8: s.text = DriversText(s.Drivers()); break;
    case 9: s.text = cd_detail::FileHashCached(input); break;
    case 10: s.text = FileOk(*s.files, (size_t)std::stoull(input)) ? "1" : "0"; break;
    case 20: s.text = s.Local() ? "1" : "0"; break;
    case 21: s.text = s.Remote() ? "1" : "0"; break;
    case 22: {
        s.text.clear();
        for (const std::string& m : s.GuardModules()) s.text += m + "\n";
        break;
    }
    case 23: s.text = std::to_string(s.Trusted()); break;
    case 24: s.text = std::to_string(s.Game()); break;
    default: s.text.clear();
    }
    *len = s.text.size();
    return CBytes(s.text);
}

// ---- the tests

void Paths(InputRandom& r) {
    for (int i = 0; i < 20000; ++i) {
        const std::string p = PathText(r);
        SameTextCounted(NormalizeModulePath(p), TEXT1(okay_guard_client_normalize, p), "normalize", i);
        SameTextCounted(FileNameOf(p), TEXT1(okay_guard_client_file_name, p), "file name", i);
        const std::string rel = RelText(r);
        SameTextCounted(detail::IsCodeFile(rel) ? "1" : "0", okay_guard_client_is_code_file(CBytes(rel), rel.size()) ? "1" : "0", "code file", i);
    }
}

void Allowlists(InputRandom& r, uint64_t h) {
    for (int session = 0; session < 600; ++session) {
        ModuleAllowlist a;
        if (r.Below(3) == 0) {
            const std::string root = kDirs[r.Below(10)];
            const std::string win = r.Below(4) ? std::string(kDirs[r.Below(10)]) : std::string();
            const bool hasManifest = r.Below(3) != 0;
            Integrity m;
            std::string files;
            const uint32_t nf = r.Below(8);
            for (uint32_t k = 0; k < nf; ++k) {
                og::File f;
                f.path = RelText(r);
                files += f.path + "\n";
                m.files.push_back(f);
            }
            a = DefaultModuleAllowlist(root, win, hasManifest ? &m : nullptr);
            okay_guard_client_allow_default(h, CBytes(root), root.size(), CBytes(win), win.size(), hasManifest, CBytes(files), files.size());
        } else {
            okay_guard_client_allow_clear(h);
        }
        const uint32_t calls = r.Below(8);
        for (uint32_t k = 0; k < calls; ++k) {
            const uint32_t kind = r.Below(3);
            const std::string t = kind == 0 ? std::string(kDirs[r.Below(10)]) : kind == 1 ? PathText(r) : std::string(kNames[r.Below(16)]);
            if (kind == 0) { AllowDir(a, t); okay_guard_client_allow_dir(h, CBytes(t), t.size()); }
            else if (kind == 1) { AllowFile(a, t); okay_guard_client_allow_file(h, CBytes(t), t.size()); }
            else { AllowName(a, t); okay_guard_client_allow_name(h, CBytes(t), t.size()); }
        }
        std::vector<std::string> loaded;
        std::string lines;
        for (int k = 0; k < 12; ++k) {
            const std::string p = PathText(r);
            SameTextCounted(ModuleAllowed(a, p) ? "1" : "0", okay_guard_client_allowed(h, CBytes(p), p.size()) ? "1" : "0", "allowed", session * 12 + k);
            if (p.find('\n') == std::string::npos) { loaded.push_back(p); lines += p + "\n"; }
        }
        SameTextCounted(FindingsText(CheckModules(loaded, a)), HTEXT(okay_guard_client_modules, h, lines), "check modules", session);
    }
    for (int bits = 0; bits < 16; ++bits) {
        DebuggerProbes p;
        if (bits & 1) p.local = [bits] { return (bits & 2) != 0; };
        if (bits & 4) p.remote = [bits] { return (bits & 8) != 0; };
        SameTextCounted(FindingsText(CheckDebugger(p)), RoomText([&](uint8_t* o, uint64_t n) {
                  return okay_guard_client_debugger(bits & 1, bits & 2, bits & 4, bits & 8, o, n); }), "debugger", bits);
    }
}

PackGen MakeGen(InputRandom& r) {
    PackGen g;
    for (int i = 0; i < 6; ++i) g.holderHashes.push_back(NameHash(kNames[i * 2]));
    g.holderHashes.push_back(NameHash("?"));
    for (int i = 0; i < 4; ++i) g.moduleHashes.push_back(HexText(r, 64));
    for (int i = 0; i < 4; ++i) g.driverHashes.push_back(HexText(r, 64));
    g.names = {"x.dll", "cheat.dll", "speed.asi", "inject.so", "a", "drv.sys"};
    g.drivers = {"badcheat.sys", "kdmapper.sys", "x.sys", "vboxdrv", "rootkit.sys"};
    g.sections = {".text", ".code", "CODE", ".rx", "x"};
    return g;
}

struct Packs {
    std::vector<RulePack> cpp;
    std::vector<std::string> text;
};
// A pack for a check: parsed by both (merged over the built-in rules three times in four).
bool UsePack(InputRandom& r, uint64_t h, const PackGen& g, RulePack& out) {
    const std::string t = PackText(r, g);
    RulePack p;
    std::string err;
    const bool ok = ParseRulePack(t, p, &err);
    const bool builtIns = r.Below(4) != 0;
    if (!ok) { std::printf("  a test pack did not parse: %s\n", err.c_str()); ++bad; return false; }
    out = builtIns ? WithBuiltIns(p) : p;
    if (!okay_guard_client_pack(h, CBytes(t), t.size(), builtIns)) { std::printf("  the port refused a test pack\n"); ++bad; return false; }
    return true;
}

void Detectors(InputRandom& r, uint64_t h, const PackGen& g, Files& files) {
    Script s(r.Next());
    s.g = &g;
    s.files = &files;
    int n = 0;
    for (int round = 0; round < 1500; ++round) {
        RulePack pack;
        if (!UsePack(r, h, g, pack)) continue;
        for (int k = 0; k < 4; ++k, ++n) {
            const std::vector<HandleHolder> hs = s.Holders();
            const bool tracer = r.Below(4) == 0;
            const std::string ht = HoldersText(hs);
            SameTextCounted(SignalsText(CheckProcessAccess(hs, tracer, pack)), RoomText([&](uint8_t* o, uint64_t m) {
                      return okay_guard_client_access(h, CBytes(ht), ht.size(), tracer, o, m); }), "process access", n);
            const std::vector<ModuleInfo> ms = s.Modules();
            const std::string mt = ModulesText(ms);
            ModuleAllowlist a;
            okay_guard_client_allow_clear(h);
            if (r.Below(2)) { AllowDir(a, "c:/windows/"); okay_guard_client_allow_dir(h, CBytes(std::string("c:/windows/")), 11); }
            if (r.Below(2)) { AllowName(a, "x.dll"); okay_guard_client_allow_name(h, CBytes(std::string("x.dll")), 5); }
            SameTextCounted(SignalsText(CheckInjectedModules(ms, a, pack)), HTEXT(okay_guard_client_injected, h, mt), "injected", n);
            const std::vector<ExecRegion> ex = s.Exec();
            const std::string et = RangesText(ex);
            SameTextCounted(SignalsText(CheckExecPrivate(ex, pack)), HTEXT(okay_guard_client_exec, h, et), "exec private", n);
            const std::vector<uint64_t> st = s.Starts();
            const std::vector<ModuleRange> rg = s.Ranges();
            const std::string stt = StartsText(st), rgt = RangesText(rg);
            SameTextCounted(SignalsText(CheckThreads(st, rg, pack)), RoomText([&](uint8_t* o, uint64_t m) {
                      return okay_guard_client_threads(h, CBytes(stt), stt.size(), CBytes(rgt), rgt.size(), o, m); }), "threads", n);
            const std::vector<DriverInfo> dv = s.Drivers();
            const std::string dt = DriversText(dv);
            SameTextCounted(SignalsText(CheckDrivers(dv, pack)), HTEXT(okay_guard_client_drivers, h, dt), "drivers", n);
        }
        // a code integrity session on this pack
        CodeIntegrity ci;
        okay_guard_client_code_reset(h);
        for (int k = 0; k < 6; ++k) {
            if (r.Below(12) == 0) { ci.ResetBaseline(); okay_guard_client_code_reset(h); }
            const std::vector<CodeRegion> regs = s.Regions();
            const bool dbg = r.Below(4) == 0;
            const std::string rt = RegionsText(regs);
            SameTextCounted(SignalsText(ci.Check(regs, dbg, pack)), RoomText([&](uint8_t* o, uint64_t m) {
                      return okay_guard_client_code(h, CBytes(rt), rt.size(), dbg, o, m); }), "code", round * 6 + k);
        }
    }
}

// ---- PE images

void Put16(std::vector<uint8_t>& d, size_t at, uint32_t v) { if (at + 2 <= d.size()) { d[at] = (uint8_t)v; d[at + 1] = (uint8_t)(v >> 8); } }
void Put32(std::vector<uint8_t>& d, size_t at, uint32_t v) { for (int i = 0; i < 4; ++i) if (at + i < d.size()) d[at + i] = (uint8_t)(v >> (8 * i)); }
void Put64(std::vector<uint8_t>& d, size_t at, uint64_t v) { Put32(d, at, (uint32_t)v); Put32(d, at + 4, (uint32_t)(v >> 32)); }

std::vector<uint8_t> PeImageBytes(InputRandom& r) {
    const bool pe64 = r.Below(2) == 0;
    const uint32_t nt = 0x40 + 8 * r.Below(8);
    const uint32_t optSize = pe64 ? 240 : 224;
    const uint32_t nsec = 1 + r.Below(4);
    const uint32_t sh = nt + 24 + optSize;
    uint32_t raw = (sh + nsec * 40 + 511) & ~511u;
    std::vector<uint8_t> d(raw, 0);
    d[0] = 'M'; d[1] = 'Z';
    Put32(d, 0x3c, nt);
    d[nt] = 'P'; d[nt + 1] = 'E';
    Put16(d, nt + 4, pe64 ? 0x8664 : 0x14c);
    Put16(d, nt + 6, nsec);
    Put16(d, nt + 20, optSize);
    const uint32_t opt = nt + 24;
    Put16(d, opt, pe64 ? 0x20b : 0x10b);
    const uint64_t base = pe64 ? 0x140000000ull : 0x400000ull;
    if (pe64) { Put64(d, opt + 24, base); Put32(d, opt + 108, 16); }
    else { Put32(d, opt + 28, (uint32_t)base); Put32(d, opt + 92, 16); }
    const uint32_t ddir = opt + (pe64 ? 112 : 96);
    // sections: code ones and a .reloc last
    std::vector<std::vector<uint8_t>> data;
    uint32_t rva = 0x1000;
    uint32_t relocIndex = nsec - 1;
    for (uint32_t i = 0; i < nsec; ++i) {
        const size_t s = sh + i * 40;
        const bool reloc = i == relocIndex && nsec > 1;
        const char* name = reloc ? ".reloc" : i == 0 ? ".text" : ".data";
        std::memcpy(&d[s], name, std::strlen(name));
        std::vector<uint8_t> body;
        if (reloc) {
            // one or two blocks over the first section's pages
            const uint32_t blocks = 1 + r.Below(2);
            for (uint32_t b = 0; b < blocks; ++b) {
                const uint32_t entries = r.Below(12);
                const size_t at = body.size();
                body.resize(at + 8 + entries * 2, 0);
                Put32(body, at, 0x1000 + 0x1000 * r.Below(2));
                Put32(body, at + 4, 8 + entries * 2);
                for (uint32_t e = 0; e < entries; ++e) {
                    const uint32_t kinds[] = {0, 3, 10, 10, 3, 1, 10};
                    const uint32_t kind = kinds[r.Below(7)];
                    Put16(body, at + 8 + e * 2, (kind << 12) | r.Below(0x1000));
                }
            }
            Put32(d, ddir + 40, rva);
            Put32(d, ddir + 44, (uint32_t)body.size());
        } else {
            body.resize(r.Below(4) == 0 ? r.Below(64) : 0x200 + r.Below(0x1200));
            for (uint8_t& b : body) b = (uint8_t)r.Next();
        }
        const uint32_t vsize = r.Below(5) == 0 ? 0 : (uint32_t)body.size() + (r.Below(3) == 0 ? r.Below(0x800) : 0);
        Put32(d, s + 8, vsize);
        Put32(d, s + 12, rva);
        Put32(d, s + 16, (uint32_t)body.size());
        Put32(d, s + 20, raw);
        Put32(d, s + 36, i == 0 ? pe::kScnExecute | pe::kScnCode : 0x40000040);
        d.insert(d.end(), body.begin(), body.end());
        raw += (uint32_t)body.size();
        rva += 0x1000 * (1 + (uint32_t)(body.size() / 0x1000) + (vsize / 0x1000));
    }
    return d;
}

void Pe(InputRandom& r) {
    int n = 0, parsed = 0, sections = 0, rvas = 0;
    for (int i = 0; i < 4000; ++i) {
        std::vector<uint8_t> d = PeImageBytes(r);
        const uint32_t damage = r.Below(4);
        const uint32_t times = damage * (1 + r.Below(3));
        for (uint32_t k = 0; k < times; ++k) {
            const uint32_t at = r.Below((uint32_t)std::min<size_t>(d.size(), r.Below(3) ? 0x200 : d.size()));
            d[at] = (uint8_t)r.Next();
        }
        if (r.Below(20) == 0) d.resize(r.Below((uint32_t)d.size() + 1));
        PeImage im;
        const bool ok = pe::Parse(d.data(), d.size(), im);
        std::string want = "0";
        if (ok) {
            ++parsed;
            want = std::string("1 ") + (im.pe64 ? "1 " : "0 ") + std::to_string(im.imageBase) + " " + std::to_string(im.relocRva) + " " +
                   std::to_string(im.relocSize) + "\n";
            for (const PeSection& s : im.sections)
                want += s.name + "\t" + std::to_string(s.rva) + "\t" + std::to_string(s.virtualSize) + "\t" + std::to_string(s.rawOffset) + "\t" +
                        std::to_string(s.rawSize) + "\t" + std::to_string(s.characteristics) + "\n";
        }
        const std::string bytes(d.begin(), d.end());
        SameTextCounted(want, TEXT1(okay_guard_client_pe, bytes), "pe parse", n++);
        if (!ok) continue;
        for (int k = 0; k < 6; ++k) {
            const uint32_t rva = r.Below(3) ? 0x1000 + r.Below(0x4000) : (uint32_t)r.Next();
            uint32_t a = 0, b = 0;
            const bool x = pe::RvaToOffset(im, rva, a);
            const bool y = okay_guard_client_pe_rva(CBytes(bytes), bytes.size(), rva, &b);
            ++rvas;
            SameTextCounted(x ? std::to_string(a) : "-", y ? std::to_string(b) : "-", "rva to offset", n++);
        }
        for (size_t si = 0; si < im.sections.size(); ++si) {
            const PeSection& s = im.sections[si];
            const uint32_t len = s.virtualSize ? s.virtualSize : s.rawSize;
            if (len > (64u << 10) && len <= (256u << 20)) continue;   // a damaged size: not built twice here (both refuse past 256 MiB)
            uint64_t base = im.imageBase;
            const uint32_t pick = r.Below(4);
            if (pick == 1) base += 0x10000ull * (1 + r.Below(1000));
            if (pick == 2) base -= 0x10000ull * (1 + r.Below(1000));
            if (pick == 3) base = r.Next();
            std::vector<uint8_t> out;
            const bool sok = pe::LoadedSectionBytes(d.data(), d.size(), im, s, base, out);
            std::string got(std::min<uint32_t>(len, 64u << 10) + 16, '\0');   // (a refused size gets no room)
            const uint64_t gl = okay_guard_client_pe_section(CBytes(bytes), bytes.size(), si, base, reinterpret_cast<uint8_t*>(&got[0]), got.size());
            const std::string want2 = sok ? std::string(out.begin(), out.end()) : std::string("(refused)");
            const std::string got2 = gl == (1ull << 63) ? std::string("(refused)") : got.substr(0, (size_t)gl);
            ++sections;
            SameTextCounted(Hex(std::vector<uint8_t>(want2.begin(), want2.end())), Hex(std::vector<uint8_t>(got2.begin(), got2.end())), "section bytes", n++);
        }
    }
    std::printf("pe images parsed: %d of 4000, %d offsets, %d sections loaded\n", parsed, rvas, sections);
}

// ---- /proc maps

std::string MapsLine(InputRandom& r) {
    char b[200];
    const uint64_t a = 0x400000ull + 0x1000ull * r.Below(100000);
    const uint64_t e = a + 0x1000ull * (1 + r.Below(1000));
    const char* perms[] = {"r-xp", "rw-p", "r--p", "rwxp", "---p", "r-xs", "rwxpxyzw", "x", "r-x"};
    const char* paths[] = {"/usr/lib/libc.so.6", "", "[heap]", "[stack]", "[anon:jit]", "/memfd:x (deleted)", "/home/p/game  ", "[vdso]",
                           "/opt/x y/z.so"};
    const char* perm = perms[r.Below(9)];
    const uint64_t off = 0x1000ull * r.Below(50);
    const uint32_t major = r.Below(256);
    const uint32_t minor = r.Below(256);
    const uint32_t inode = r.Below(2000000);
    std::snprintf(b, sizeof b, "%llx-%llx %s %08llx %02x:%02x %u", (unsigned long long)a, (unsigned long long)e, perm, (unsigned long long)off,
                  major, minor, inode);
    std::string s = b;
    const uint32_t p = r.Below(9);
    if (p) s += std::string(r.Below(3) ? "                          " : "\t") + paths[p];
    const uint32_t odd = r.Below(12);
    if (odd == 0) s = DamagedText(r, s, "-x 0:\t\r", 7, true);
    if (odd == 1) s = "ffffffffffffffffff-1 r-xp 0 0 0 /x";       // past 64 bits
    if (odd == 2) s = "-10-0x20 r-xp +5 a b";                     // signs, a 0x prefix
    if (odd == 3) s = "0x-0 r-xp 0x 0 0";                           // "0x" with no digits after
    if (odd == 4) s = "10-20 r-xp 0";                               // too few fields after the offset
    if (odd == 5) s = "10-20 r-xp 0 dev";
    if (odd == 6) s = std::string("10-20 r-xp 0 1 2 /a\0b", 21);
    if (odd == 7) s = "  10 -20 r-xp 0 1 2 /x";
    return s;
}
void Maps(InputRandom& r) {
    int entries = 0;
    for (int i = 0; i < 6000; ++i) {
        std::string text;
        const uint32_t lines = r.Below(12);
        for (uint32_t k = 0; k < lines; ++k) {
            // Two draws, one per statement: the operands of `+` have no set order in C++. g++ on x86-64 drew the
            // newline first and on AArch64 the line first, so the ARM64 run read other maps texts (and every later
            // section other inputs). This is the x86-64 order, which the expected output was written from.
            const bool newline = k + 1 < lines || r.Below(2);
            const std::string line = MapsLine(r);
            text += line + (newline ? "\n" : "");
        }
        std::string want;
        for (const MapEntry& m : ParseMaps(text)) {
            ++entries;
            want += std::to_string(m.start) + " " + std::to_string(m.end) + " " + std::to_string(m.offset) + (m.Exec() ? " x " : " - ") + m.perms +
                    "|" + m.path + "\n";
        }
        SameTextCounted(want, TEXT1(okay_guard_client_maps, text), "maps", i);
    }
    std::printf("maps lines read: %d\n", entries);
}

// ---- files: a temporary folder with real files and a manifest (some files right, some changed, missing or unsafe)

Files MakeFiles(InputRandom& r) {
    Files f;
    f.root = std::filesystem::temp_directory_path() / ("okayguard_client_compare_" + std::to_string(r.Next() % 1000000));
    std::filesystem::create_directories(f.root / "Data");
    for (int i = 0; i < 12; ++i) {
        const std::string rel = (i % 2 ? "Data/f" : "f") + std::to_string(i) + ".bin";
        std::string body;
        const uint32_t len = r.Below(300);
        for (uint32_t k = 0; k < len; ++k) body += (char)r.Next();
        { std::ofstream o(f.root / rel, std::ios::binary); o << body; }
        og::File e;
        e.path = rel;
        e.size = body.size();
        e.sha256 = og::FileSha256(f.root / rel);
        const uint32_t kind = r.Below(6);
        if (kind == 0) e.size += 1;                           // changed size
        if (kind == 1) e.sha256[3] = e.sha256[3] == 'a' ? 'b' : 'a';   // changed bytes
        if (kind == 2) e.path = "Data/missing" + std::to_string(i);
        if (kind == 3 && r.Below(2)) e.path = "../outside" + std::to_string(i);
        f.manifest.files.push_back(e);
        f.modulePaths.push_back((f.root / rel).string());
    }
    return f;
}
void Recheck(InputRandom& r, uint64_t h, Files& files) {
    Script s(r.Next());
    s.files = &files;
    std::string lines;
    for (const og::File& e : files.manifest.files) lines += e.path + "\n";
    for (int session = 0; session < 40; ++session) {
        RulePack pack = WithBuiltIns(RulePack());
        okay_guard_client_builtins(h);
        FileRecheck fr(files.root, files.manifest);
        okay_guard_client_files(h, CBytes(lines), lines.size());
        const int steps = 1 + (int)r.Below(40);
        for (int k = 0; k < steps; ++k) {
            SameTextCounted(SignalsText(fr.Step(pack)), RoomText([&](uint8_t* o, uint64_t m) {
                      return okay_guard_client_files_step(h, PortProbe, reinterpret_cast<uint64_t>(&s), o, m); }), "file recheck", session * 100 + k);
            SameTextCounted(std::to_string(fr.Checked()), std::to_string(okay_guard_client_files_checked(h)), "files checked", session * 100 + k);
        }
    }
}

// ---- the scanner

void Scanner(InputRandom& r, uint64_t h, const PackGen& g, Files& files) {
    int ticks = 0, signals = 0;
    for (int session = 0; session < 400; ++session) {
        RulePack pack;
        if (!UsePack(r, h, g, pack)) continue;
        const uint64_t seed = r.Next();
        Script a(seed), b(seed);
        a.g = b.g = &g;
        a.files = b.files = &files;
        const uint32_t have = r.Below(256);
        ClientProbes p;
        if (have & 1) p.handleHolders = [&a] { return a.Holders(); };
        if (have & 2) p.tracer = [&a] { return a.Tracer(); };
        if (have & 4) p.codeRegions = [&a] { return a.Regions(); };
        if (have & 8) p.modules = [&a] { return a.Modules(); };
        if (have & 16) p.execPrivate = [&a] { return a.Exec(); };
        if (have & 32) p.threadStarts = [&a] { return a.Starts(); };
        if (have & 64) p.moduleRanges = [&a] { return a.Ranges(); };
        if (have & 128) p.drivers = [&a] { return a.Drivers(); };
        okay_guard_client_allow_clear(h);
        if (r.Below(2)) { AllowDir(p.allowlist, "c:/windows/"); okay_guard_client_allow_dir(h, CBytes(std::string("c:/windows/")), 11); }
        if (r.Below(2)) { AllowName(p.allowlist, "x.dll"); okay_guard_client_allow_name(h, CBytes(std::string("x.dll")), 5); }
        ClientScanner::Config cfg;
        if (r.Below(2)) {
            cfg.handlesEvery = 0.5 * r.Below(40);
            cfg.codeEvery = 0.5 * r.Below(40);
            cfg.modulesEvery = 0.5 * r.Below(40);
            cfg.execEvery = 0.5 * r.Below(40);
            cfg.threadsEvery = 0.5 * r.Below(40);
            cfg.filesEvery = 0.25 * r.Below(8);
            cfg.driversEvery = 0.5 * r.Below(120);
            cfg.hashModules = r.Below(3) != 0;
        }
        ClientScanner sc(p, cfg);
        const bool withFiles = r.Below(2) == 0;
        std::string lines;
        if (withFiles) {
            sc.SetFiles(FileRecheck(files.root, files.manifest));
            for (const og::File& e : files.manifest.files) lines += e.path + "\n";
        }
        okay_guard_client_files(h, CBytes(lines), lines.size());
        okay_guard_client_scan_new(h, cfg.handlesEvery, cfg.codeEvery, cfg.modulesEvery, cfg.execEvery, cfg.threadsEvery, cfg.filesEvery,
                                   cfg.driversEvery, cfg.hashModules);
        SameTextCounted(sc.Available(), RoomText([&](uint8_t* o, uint64_t m) { return okay_guard_client_scan_available(h, have, o, m); }), "available", session);
        double now = r.Below(4) == 0 ? 0.0 : 0.25 * r.Below(100);
        const int count = 20 + (int)r.Below(200);
        for (int k = 0; k < count; ++k, ++ticks) {
            const uint32_t step = r.Below(10);
            now += step == 0 ? 0.0 : step < 6 ? 0.25 * r.Below(8) : 0.5 * r.Below(60);
            const std::vector<Signal> fresh = sc.Tick(now, pack);
            signals += (int)fresh.size();
            SameTextCounted(SignalsText(fresh), RoomText([&](uint8_t* o, uint64_t m) {
                      return okay_guard_client_scan_tick(h, have, PortProbe, reinterpret_cast<uint64_t>(&b), now, o, m); }), "scanner tick", ticks);
        }
        SameTextCounted(SignalsText(sc.All()), RoomText([&](uint8_t* o, uint64_t m) { return okay_guard_client_scan_all(h, o, m); }), "scanner all", session);
    }
    std::printf("scanner: %d ticks, %d new signals\n", ticks, signals);
}

// ---- the clock heartbeat

std::string HbState(const ClockHeartbeat& hb) {
    char b[80];
    const double d = hb.LastDrift();
    uint64_t bits;
    std::memcpy(&bits, &d, 8);
    std::snprintf(b, sizeof b, "%016llx %d %d %zu", (unsigned long long)bits, hb.Flags(), hb.BadResponses(), hb.Outstanding());
    return b;
}
void Heartbeats(InputRandom& r, uint64_t h) {
    int answers = 0, drift = 0;
    const char* names[] = {"pending", "ok", "drift", "bad"};
    for (int session = 0; session < 1500; ++session) {
        const std::string key = HexText(r, 32);
        const double tol = r.Below(3) ? kClockTolerance : 0.01 * r.Below(20);
        const uint64_t win = r.Below(3) ? 2000 : 500 + 500 * r.Below(10);
        const int sustain = (int)r.Below(5);
        ClockHeartbeat hb(key, tol, win, sustain);
        okay_guard_client_hb_new(h, tol, win, sustain);
        uint64_t now = r.Below(5) == 0 ? (std::numeric_limits<uint64_t>::max() - 40000) : 1000 + r.Below(1u << 30);
        double client = (double)r.Below(1u << 30);
        double rate = r.Below(3) ? 1.0 : 0.6 + 0.1 * r.Below(9);
        std::vector<ClockChallenge> open;
        const int steps = 30 + (int)r.Below(150);
        for (int k = 0; k < steps; ++k) {
            const uint32_t what = r.Below(10);
            if (what < 4 || open.empty()) {
                const ClockChallenge c = hb.Issue(now);
                const uint32_t seq = okay_guard_client_hb_issue(h, now, c.nonce);
                SameTextCounted(std::to_string(c.seq), std::to_string(seq), "heartbeat seq", answers);
                open.push_back(c);
                if (open.size() > 24) open.erase(open.begin());
            } else {
                const ClockChallenge c = open[r.Below((uint32_t)open.size())];
                uint64_t clientMs = (uint64_t)client;
                std::string usedKey = key;
                uint64_t nonce = c.nonce;
                uint32_t seq = c.seq;
                const uint32_t forge = r.Below(14);
                if (forge == 0) usedKey = HexText(r, 32);
                if (forge == 1) nonce ^= 1;
                if (forge == 2) seq += 1;
                ClockResponse resp = AnswerChallenge(ClockChallenge{nonce, seq}, clientMs, usedKey);
                if (forge == 3) resp.clientMs += 5;   // altered after it was tagged
                uint64_t at = now;
                if (forge == 4 && now > 100) at = now - 100;
                const bool tagOk = okay::account::detail::SecureEquals(resp.tag, detail::ClockTag(key, resp.nonce, resp.seq, resp.clientMs));
                const auto v = hb.Accept(resp, at);
                const int pv = okay_guard_client_hb_accept(h, resp.nonce, resp.seq, resp.clientMs, tagOk, at);
                drift += v == ClockHeartbeat::Verdict::Drift;
                SameTextCounted(names[(int)v], pv >= 0 && pv < 4 ? names[pv] : "?", "heartbeat verdict", answers);
                SameTextCounted(HbState(hb), RoomText([&](uint8_t* o, uint64_t m) { return okay_guard_client_hb_state(h, o, m); }), "heartbeat state", answers);
                ++answers;
            }
            const uint32_t dt = r.Below(8) == 0 ? r.Below(40000) : r.Below(1500);
            now += dt;
            client += dt * rate + (r.Below(40) == 0 ? (double)r.Below(3000) : 0.0);
            if (r.Below(60) == 0) rate = r.Below(2) ? 1.0 : 0.6 + 0.1 * r.Below(9);
            if (r.Below(150) == 0) { hb.Reset(); okay_guard_client_hb_reset(h); }
        }
    }
    std::printf("heartbeat: %d answers, %d drift verdicts\n", answers, drift);
}

// ---- the runtime guard

void Guards(InputRandom& r, uint64_t h) {
    int ticks = 0, quits = 0, lines = 0;
    for (int session = 0; session < 300; ++session) {
        const uint64_t seed = r.Next();
        Script a(seed), b(seed);
        const uint32_t have = r.Below(32);
        GuardProbes p;
        if (have & 1) p.debugger.local = [&a] { return a.Local(); };
        if (have & 2) p.debugger.remote = [&a] { return a.Remote(); };
        if (have & 4) p.modules = [&a] { return a.GuardModules(); };
        if (have & 8) p.trustedMs = [&a] { return a.Trusted(); };
        if (have & 16) p.gameMs = [&a] { return a.Game(); };
        okay_guard_client_allow_clear(h);
        if (r.Below(2)) { AllowDir(p.allowlist, "c:/windows/"); okay_guard_client_allow_dir(h, CBytes(std::string("c:/windows/")), 11); }
        const Mode mode = (Mode)r.Below(3);
        std::string log;
        RuntimeGuard g(mode, p, [&log](const std::string& l) { log += l + "\n"; });
        okay_guard_client_guard_new(h, (int)mode);
        const int count = 50 + (int)r.Below(400);
        for (int k = 0; k < count; ++k, ++ticks) {
            const bool x = g.Tick();
            const bool y = okay_guard_client_guard_tick(h, have, PortProbe, reinterpret_cast<uint64_t>(&b));
            quits += x;
            SameTextCounted(x ? "1" : "0", y ? "1" : "0", "guard tick", ticks);
        }
        lines += (int)g.Findings().size();
        SameTextCounted(log, RoomText([&](uint8_t* o, uint64_t m) { return okay_guard_client_guard_log(h, o, m); }), "guard log", session);
    }
    std::printf("guard: %d ticks, %d ended the game, %d findings\n", ticks, quits, lines);
}

// ---- speed (OKAY_INTEROP_TIMING=1)

void Timing(InputRandom& r, uint64_t h, const PackGen& g, const Files& files) {
    RulePack pack;
    if (!UsePack(r, h, g, pack)) return;
    Script s(5);
    s.g = &g;
    s.files = &files;
    std::vector<std::vector<ModuleInfo>> mods;
    std::vector<std::string> texts;
    for (int i = 0; i < 2000; ++i) { mods.push_back(s.Modules()); texts.push_back(ModulesText(mods.back())); }
    ModuleAllowlist a;
    okay_guard_client_allow_clear(h);
    size_t sink = 0;
    const double c = BestSeconds([&] { for (const auto& m : mods) sink += CheckInjectedModules(m, a, pack).size(); });
    const double o = BestSeconds([&] { for (const auto& t : texts) sink += HTEXT(okay_guard_client_injected, h, t).size(); });
    TimingLine("injected", c, o, 2000, "call");
    std::vector<std::string> maps;
    for (int i = 0; i < 500; ++i) {
        std::string t;
        for (int k = 0; k < 40; ++k) t += MapsLine(r) + "\n";
        maps.push_back(t);
    }
    const double c2 = BestSeconds([&] { for (const auto& t : maps) sink += ParseMaps(t).size(); });
    const double o2 = BestSeconds([&] { for (const auto& t : maps) sink += TEXT1(okay_guard_client_maps, t).size(); });
    TimingLine("maps (40 lines)", c2, o2, 500, "call");
    if (sink == 1) std::fprintf(stderr, "-\n");
}

} // namespace

// The made-up module paths that name a real file here (each printed); 0 is what the expected output needs.
int RealFileInputs() {
    int found = 0;
    for (const char* a : kDirs)
        for (const char* b : kDirs)
            for (const char* n : kNames)
                for (const std::string& p : {std::string(a) + n, std::string(a) + b + n})
                    if (!cd_detail::FileHashCached(p).empty()) { std::printf("input names a real file: %s\n", p.c_str()); ++found; }
    return found;
}

int main() {
    if (RealFileInputs() != 0) return 2;
    InputRandom r(0x0c11e47ull);
    const uint64_t h = okay_guard_client_new();
    Paths(r);
    ReportCount("paths", compared, bad);
    compared = bad = 0;
    Allowlists(r, h);
    ReportCount("allowlists", compared, bad);
    const PackGen g = MakeGen(r);
    Files files = MakeFiles(r);
    compared = bad = 0;
    Detectors(r, h, g, files);
    ReportCount("detectors", compared, bad);
    compared = bad = 0;
    Pe(r);
    ReportCount("pe", compared, bad);
    compared = bad = 0;
    Maps(r);
    ReportCount("maps", compared, bad);
    compared = bad = 0;
    Recheck(r, h, files);
    ReportCount("file recheck", compared, bad);
    compared = bad = 0;
    Scanner(r, h, g, files);
    ReportCount("scanner", compared, bad);
    compared = bad = 0;
    Heartbeats(r, h);
    ReportCount("heartbeat", compared, bad);
    compared = bad = 0;
    Guards(r, h);
    ReportCount("guard", compared, bad);
    if (TimingWanted()) Timing(r, h, g, files);
    okay_guard_client_free(h);
    std::error_code ec;
    std::filesystem::remove_all(files.root, ec);
    std::printf(DifferTotal() == 0 ? "identical\n" : "DIFFERENT\n");
    return DifferTotal() == 0 ? 0 : 1;
}
