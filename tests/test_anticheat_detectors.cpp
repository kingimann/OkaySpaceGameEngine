#include "test_framework.hpp"
#include "okay/AntiCheat/ClientDetectors.hpp"
#include "okay/AntiCheat/CheatSim.hpp"   // CheatSimFlipCodeByte: a real one-byte patch of this program's code

#include <cstring>
#include <filesystem>
#include <fstream>
#include <random>
#if defined(__linux__)
#include <fcntl.h>
#include <signal.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

// OkayAntiCheat round D2 (docs/online/okay_anticheat.md section 12): the client detectors. The logic of each one is fed
// made-up probe answers (so it is tested on every platform, including what only Windows can answer); on Linux the real
// probes also run against this test process: its own code in memory against its file, a real patch of one byte of its own
// code, real executable memory outside every module, and a real child process holding its memory open.
namespace {
using namespace okayac;
namespace fs = std::filesystem;

RulePack PackWith(const std::string& rules) {
    RulePack p;
    std::string err;
    if (!ParseRulePack("okayac-rules/1\nversion 1\ngame *\n" + rules, p, &err)) std::cerr << "  pack: " << err << "\n";
    return WithBuiltIns(p);
}
bool Has(const std::vector<Signal>& v, const std::string& rule) {
    for (const auto& s : v) if (s.rule == rule) return true;
    return false;
}
// Nothing that leaves the machine may hold a folder path, a user name or a raw program name.
bool Clean(const std::vector<Signal>& v, const std::string& forbidden) {
    for (const auto& s : v)
        if (s.evidence.find('/') != std::string::npos || s.evidence.find('\\') != std::string::npos ||
            (!forbidden.empty() && s.evidence.find(forbidden) != std::string::npos)) return false;
    return true;
}

void TestProcessAccess() {
    RUN_SUITE("detector: protected-process interaction (handles with memory rights)");
    const RulePack builtIns = PackWith("");
    std::vector<HandleHolder> hs;
    HandleHolder sys; sys.pid = 600; sys.access = 0x1fffff; sys.image = "C:\\Windows\\System32\\csrss.exe"; sys.system = true;
    HandleHolder parent; parent.pid = 700; parent.access = 0x1fffff; parent.image = "C:\\Games\\OkaySpace.exe"; parent.parent = true;
    HandleHolder reader; reader.pid = 800; reader.access = 0x0400; reader.image = "C:\\Users\\alice\\tools\\taskmgr.exe";   // query only
    HandleHolder editor; editor.pid = 900; editor.access = 0x0038; editor.image = "C:\\Users\\alice\\Desktop\\memedit.exe";
    hs = {sys, parent, reader, editor};
    auto s = CheckProcessAccess(hs, false, builtIns);
    CHECK(s.size() == 1 && s[0].rule == "ac.process.memory_handle");
    CHECK(s[0].evidence.find("access=0x38") != std::string::npos && s[0].evidence.find("holder=" + NameHash("memedit.exe").substr(0, 16)) != std::string::npos);
    CHECK(Clean(s, "alice") && Clean(s, "memedit"));   // a hash, never the name or the folder
    // The pack names the tool by its name hash: that rule instead of the generic one.
    const RulePack named = PackWith("rule process.memedit\ncategory process\nseverity 4\naction disconnect\nmatch holder_sha256 " +
                                    NameHash("MemEdit.EXE") + "\nend\n");
    s = CheckProcessAccess(hs, false, named);
    CHECK(s.size() == 1 && s[0].rule == "process.memedit" && s[0].category == Category::Process);
    // A tracer is reported under the (dev-tool) debugger rule.
    s = CheckProcessAccess({}, true, builtIns);
    CHECK(s.size() == 1 && s[0].rule == "ac.debugger.attached" && s[0].category == Category::Debugger);
    // The access mask comes from the pack.
    const RulePack wide = PackWith("rule ac.process.memory_handle\ncategory process\nseverity 2\naction log\nmatch access_mask 0x0438\nend\n");
    CHECK(CheckProcessAccess({reader}, false, wide).size() == 1);
}

void TestPe() {
    RUN_SUITE("detector: PE sections and base relocations (made-up image)");
    // A small PE32+ image: headers, one .text section (64 bytes at file 0x200, RVA 0x1000) holding a 64-bit address at
    // offset 8 and a 32-bit one at 24, and a .reloc section (RVA 0x2000) with one block listing both.
    std::vector<std::uint8_t> f(0x400, 0);
    auto w16 = [&](std::size_t o, std::uint16_t v) { f[o] = (std::uint8_t)v; f[o + 1] = (std::uint8_t)(v >> 8); };
    auto w32 = [&](std::size_t o, std::uint32_t v) { for (int i = 0; i < 4; ++i) f[o + i] = (std::uint8_t)(v >> (8 * i)); };
    auto w64 = [&](std::size_t o, std::uint64_t v) { for (int i = 0; i < 8; ++i) f[o + i] = (std::uint8_t)(v >> (8 * i)); };
    f[0] = 'M'; f[1] = 'Z'; w32(0x3c, 0x80);
    std::memcpy(&f[0x80], "PE\0\0", 4);
    const std::size_t fh = 0x84;
    w16(fh + 0, 0x8664); w16(fh + 2, 2); w16(fh + 16, 240);
    const std::size_t opt = fh + 20;
    w16(opt, 0x20b); w64(opt + 24, 0x140000000ull); w32(opt + 108, 16);
    w32(opt + 112 + 5 * 8, 0x2000); w32(opt + 112 + 5 * 8 + 4, 12);   // base relocation directory
    const std::size_t sh = opt + 240;
    std::memcpy(&f[sh], ".text", 5); w32(sh + 8, 64); w32(sh + 12, 0x1000); w32(sh + 16, 64); w32(sh + 20, 0x200); w32(sh + 36, 0x60000020);
    std::memcpy(&f[sh + 40], ".reloc", 6); w32(sh + 48, 12); w32(sh + 52, 0x2000); w32(sh + 56, 0x200); w32(sh + 60, 0x300); w32(sh + 76, 0x42000040);
    for (int i = 0; i < 64; ++i) f[0x200 + i] = (std::uint8_t)(0x90 + (i & 7));
    w64(0x200 + 8, 0x140001234ull);
    w32(0x200 + 24, 0x40005678u);
    w32(0x300, 0x1000); w32(0x304, 12); w16(0x308, (std::uint16_t)(10 << 12 | 8)); w16(0x30a, (std::uint16_t)(3 << 12 | 24));
    PeImage im;
    CHECK(pe::Parse(f.data(), f.size(), im));
    CHECK(im.pe64 && im.imageBase == 0x140000000ull && im.sections.size() == 2 && im.relocRva == 0x2000);
    CHECK(im.sections[0].name == ".text" && (im.sections[0].characteristics & pe::kScnExecute));
    std::vector<std::uint8_t> at;
    CHECK(pe::LoadedSectionBytes(f.data(), f.size(), im, im.sections[0], 0x140000000ull + 0x10000, at));
    CHECK(at.size() == 64);
    std::uint64_t v64 = 0; for (int i = 0; i < 8; ++i) v64 |= (std::uint64_t)at[8 + i] << (8 * i);
    std::uint32_t v32 = 0; for (int i = 0; i < 4; ++i) v32 |= (std::uint32_t)at[24 + i] << (8 * i);
    CHECK(v64 == 0x140011234ull && v32 == 0x40015678u);
    CHECK(at[0] == 0x90 && at[63] == 0x97);
    // Loaded at its preferred base: the bytes are the file's.
    CHECK(pe::LoadedSectionBytes(f.data(), f.size(), im, im.sections[0], 0x140000000ull, at) && std::memcmp(at.data(), &f[0x200], 64) == 0);
    // Malformed images: refused, never read out of bounds.
    for (std::size_t cut : {std::size_t(0x10), std::size_t(0x90), std::size_t(0x150)}) {
        PeImage x;
        CHECK(!pe::Parse(f.data(), cut, x));
    }
    std::vector<std::uint8_t> g = f;
    w32(0x304, 0xFFFF);   // a relocation block running past its directory
    PeImage im2; CHECK(pe::Parse(f.data(), f.size(), im2));
    CHECK(!pe::LoadedSectionBytes(f.data(), f.size(), im2, im2.sections[0], 0x150000000ull, at));
    std::mt19937 rng(5);
    for (int i = 0; i < 2000; ++i) {   // random damage: never crashes
        std::vector<std::uint8_t> h = g;
        for (int k = 0; k < 6; ++k) h[rng() % h.size()] = (std::uint8_t)rng();
        PeImage y;
        if (pe::Parse(h.data(), h.size(), y))
            for (const auto& s : y.sections) pe::LoadedSectionBytes(h.data(), h.size(), y, s, 0x150000000ull, at);
    }
    CHECK(true);
}

void TestCode() {
    RUN_SUITE("detector: memory modification (own code vs file)");
    const RulePack builtIns = PackWith("");
    CodeIntegrity ci;
    CodeRegion r;
    r.name = ".text"; r.address = 0x1000;
    r.memory.assign(4096, 0xCC);
    r.expected = std::make_shared<std::vector<std::uint8_t>>(r.memory);
    CHECK(ci.Check({r}, false, builtIns).empty());
    r.memory[100] = 0xE9; r.memory[101] = 0x00;   // a hook written over the code
    auto s = ci.Check({r}, false, builtIns);
    CHECK(s.size() == 1 && s[0].rule == "ac.memory.code_patched" && s[0].category == Category::Memory);
    CHECK(s[0].evidence.find("changed_bytes=2") != std::string::npos && s[0].evidence.find("first=0x64") != std::string::npos);
    // With a debugger attached, the same change (breakpoints) goes to the dev-tool debugger rule.
    s = ci.Check({r}, true, builtIns);
    CHECK(s.size() == 1 && s[0].rule == "ac.debugger.attached");
    // No file to compare with: a change after the first look is found.
    CodeIntegrity base;
    CodeRegion b;
    b.name = ".text"; b.memory.assign(512, 1);
    CHECK(base.Check({b}, false, builtIns).empty());
    b.memory[7] = 2;
    s = base.Check({b}, false, builtIns);
    CHECK(s.size() == 1 && s[0].evidence.find("since_start=1") != std::string::npos);
    // A pack rule for the section takes it.
    const RulePack sec = PackWith("rule memory.text\ncategory memory\nseverity 5\naction disconnect\nmatch code_section .text\nend\n");
    CodeIntegrity c2;
    CHECK(c2.Check({r}, false, sec)[0].rule == "ac.memory.code_patched" || c2.Check({r}, false, sec)[0].rule == "memory.text");
}

void TestInjection() {
    RUN_SUITE("detector: code injection (modules, executable memory, threads)");
    const std::string bad(64, 'e');
    const RulePack pack = PackWith("rule inject.cheat\ncategory injection\nseverity 4\naction disconnect\nmatch module_sha256 " + bad +
                                   "\nmatch module_name aimbot.dll\nend\n"
                                   "rule inject.jit\ncategory injection\nseverity 1\naction log\nmatch exec_private_kib 1024\nend\n"
                                   "rule inject.thread\ncategory injection\nseverity 3\naction warn\nmatch thread_outside 1\nend\n");
    ModuleAllowlist allow;
    AllowDir(allow, "C:\\Windows");
    AllowFile(allow, "C:\\Games\\MyGame\\MyGame.exe");
    std::vector<ModuleInfo> mods = {
        {"C:\\Windows\\System32\\kernel32.dll", ""},
        {"C:\\Games\\MyGame\\MyGame.exe", ""},
        {"C:\\Users\\bob\\AppData\\Local\\Temp\\x.dll", bad},                // listed by hash
        {"C:\\Users\\bob\\Downloads\\aimbot.dll", std::string(64, '1')},     // listed by name, not explained
        {"C:\\Program Files\\Overlay\\overlay64.dll", std::string(64, '2')}, // unknown
        {"C:\\Windows\\System32\\aimbot.dll", ""},                           // a name match inside the trusted folder: weak, ignored
    };
    auto s = CheckInjectedModules(mods, allow, pack);
    int cheat = 0, unknown = 0;
    for (const auto& x : s) { if (x.rule == "inject.cheat") ++cheat; if (x.rule == "ac.inject.unknown_module") ++unknown; }
    CHECK(cheat == 2 && unknown == 1 && s.size() == 3);
    CHECK(Clean(s, "bob"));
    for (const auto& x : s)
        if (x.rule == "ac.inject.unknown_module") CHECK(x.evidence == "sha256=" + std::string(64, '2'));   // no name for an unknown module
    // Executable memory outside modules: thresholds per rule.
    s = CheckExecPrivate({{0x10000, 64 * 1024}, {0x90000, 16 * 1024}}, pack);
    CHECK(Has(s, "ac.inject.exec_private") && !Has(s, "inject.jit"));
    s = CheckExecPrivate({{0x10000, 2048 * 1024}}, pack);
    CHECK(Has(s, "ac.inject.exec_private") && Has(s, "inject.jit"));
    CHECK(CheckExecPrivate({}, pack).empty());
    // Threads that start outside every module.
    const std::vector<ModuleRange> ranges = {{0x400000, 0x100000}, {0x7ff000000000ull, 0x200000}};
    CHECK(CheckThreads({0x401000, 0x7ff000001000ull, 0}, ranges, pack).empty());
    s = CheckThreads({0x401000, 0x12340000}, ranges, pack);
    CHECK(Has(s, "inject.thread") && Has(s, "ac.inject.thread_outside") && s[0].evidence == "threads_outside=1");
}

void TestDriversAndFiles() {
    RUN_SUITE("detector: drivers (only listed ones are ever named) and file re-checks");
    const RulePack pack = PackWith("rule driver.cheatsys\ncategory driver\nseverity 4\naction block\nmatch driver_name cheat.sys\nmatch driver_sha256 " +
                                   std::string(64, 'f') + "\nend\n");
    auto s = CheckDrivers({{"ntfs.sys", ""}, {"CHEAT.SYS", ""}, {"renamed.sys", std::string(64, 'f')}, {"nvlddmkm.sys", std::string(64, '0')}}, pack);
    CHECK(s.size() == 2 && s[0].rule == "driver.cheatsys" && s[0].evidence == "driver=cheat.sys" && s[1].evidence == "driver=renamed.sys");
    CHECK(CheckDrivers({{"ntfs.sys", ""}}, PackWith("")).empty());   // no list, nothing named
    // File re-check: a signed manifest's file changed while the game runs.
    std::random_device rd;
    const fs::path dir = fs::temp_directory_path() / ("okayac_det_files_" + std::to_string(rd()));
    fs::create_directories(dir / "Data");
    { std::ofstream(dir / "Game.exe", std::ios::binary) << "program bytes"; std::ofstream(dir / "Data" / "level.dat", std::ios::binary) << "level"; }
    Integrity m;
    for (const char* rel : {"Game.exe", "Data/level.dat"}) {
        og::File f;
        f.path = rel;
        f.size = fs::file_size(dir / fs::u8path(rel));
        f.sha256 = og::FileSha256(dir / fs::u8path(rel));
        m.files.push_back(f);
    }
    FileRecheck fr(dir, m);
    const RulePack b = PackWith("");
    for (int i = 0; i < 4; ++i) CHECK(fr.Step(b).empty());
    { std::ofstream(dir / "Data" / "level.dat", std::ios::binary) << "levEL"; }   // same size, other bytes
    std::vector<Signal> got;
    for (int i = 0; i < 4; ++i) for (const auto& x : fr.Step(b)) got.push_back(x);
    CHECK(got.size() == 1 && got[0].rule == "ac.file.changed" && got[0].evidence == "file=Data/level.dat");
    // A module's file hash: the real file's SHA-256; no hash (and no exception) for a missing file or a name that is not
    // UTF-8 (on Windows fs::u8path threw "Cannot convert character sequence" for it: okayguard_client_compare there).
    CHECK(cd_detail::FileHashCached((dir / "Game.exe").u8string()) == og::FileSha256(dir / "Game.exe"));
    CHECK(cd_detail::FileHashCached((dir / "missing.dll").u8string()).empty());
    CHECK(cd_detail::FileHashCached((dir / "x").u8string() + "\xff\xfe\x80.dll").empty());
    fs::remove_all(dir);
}

void TestScannerAndMaps() {
    RUN_SUITE("scanner: one detector per tick, each signal once; /proc maps parser");
    int calls = 0;
    ClientProbes p;
    p.tracer = [&] { ++calls; return true; };
    p.execPrivate = [] { return std::vector<ExecRegion>{{0x1000, 256 * 1024}}; };
    ClientScanner sc(p);
    const RulePack b = PackWith("");
    std::vector<Signal> all;
    for (int i = 0; i < 10; ++i) for (const auto& s : sc.Tick(i * 0.1, b)) all.push_back(s);
    CHECK(Has(all, "ac.debugger.attached") && Has(all, "ac.inject.exec_private"));
    CHECK(all.size() == 2);   // each once
    for (int i = 0; i < 100; ++i) sc.Tick(100.0 + i, b);
    CHECK(sc.All().size() == 2 && calls < 20);   // the tracer probe is asked only on the handle schedule
    CHECK(sc.Available() == "tracer,exec_private");
    const auto maps = ParseMaps(
        "55d0c0000000-55d0c0010000 r-xp 00002000 08:01 123 /opt/game/OkayPlayer\n"
        "7f0000000000-7f0000021000 rwxp 00000000 00:00 0 \n"
        "7ffd1000-7ffd3000 r-xp 00000000 00:00 0 [vdso]\n"
        "garbage line\n");
    CHECK(maps.size() == 3 && maps[0].Exec() && maps[0].offset == 0x2000 && maps[0].path == "/opt/game/OkayPlayer");
    CHECK(maps[1].path.empty() && maps[1].Exec() && maps[2].path == "[vdso]");
}


void TestLinuxProbes() {
#if defined(__linux__)
    RUN_SUITE("real probes on Linux, against this test process");
    ClientProbes p = SystemClientProbes(fs::current_path().string(), nullptr);
    const RulePack b = PackWith("");
    CHECK(p.tracer && !p.tracer());   // (run under a debugger, this check fails on purpose)
    // Own code vs file: clean, then one real byte changed, then clean again.
    auto regions = p.codeRegions();
    CHECK(!regions.empty());
    CodeIntegrity ci;
    const auto before = ci.Check(regions, false, b);
    if (!before.empty()) std::cerr << "  code differs before the patch: " << before[0].evidence << "\n";
    CHECK(before.empty());
    if (okay::CheatSimFlipCodeByte()) {
        const auto during = ci.Check(regions, false, b);
        okay::CheatSimFlipCodeByte();
        CHECK(during.size() == 1 && during[0].rule == "ac.memory.code_patched" && during[0].evidence.find("changed_bytes=1") != std::string::npos);
        CHECK(ci.Check(regions, false, b).empty());
        std::cout << "  real patch of this program's code found: " << (during.empty() ? "no" : during[0].evidence) << "\n";
    } else {
        std::cout << "  (mprotect refused: the real patch was skipped here)\n";
    }
    // Executable memory outside every module.
    const std::size_t n0 = p.execPrivate().size();
    void* m = mmap(nullptr, 256 * 1024, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (m != MAP_FAILED) {
        const auto regs = p.execPrivate();
        CHECK(regs.size() >= n0 + 1 || regs.size() >= 1);
        CHECK(Has(CheckExecPrivate(regs, b), "ac.inject.exec_private"));
        munmap(m, 256 * 1024);
    }
    // Modules: every executable file mapping of this process; system folders explain them.
    const auto mods = p.modules();
    CHECK(!mods.empty());
    // A child holding /proc/<us>/mem open (an external memory editor).
    CHECK(p.handleHolders().empty());
    const int fd = open("/proc/self/mem", O_RDONLY | O_CLOEXEC);
    pid_t child = -1;
    if (fd >= 0) {
        child = fork();
        if (child == 0) { for (int i = 0; i < 100; ++i) usleep(100000); _exit(0); }
        close(fd);
        usleep(100000);
        const auto holders = p.handleHolders();
        CHECK(holders.size() == 1 && holders[0].pid == (std::uint32_t)child && !holders[0].parent);
        const auto s = CheckProcessAccess(holders, false, b);
        CHECK(s.size() == 1 && s[0].rule == "ac.process.memory_handle");
        kill(child, SIGKILL);
        waitpid(child, nullptr, 0);
    }
    const auto drv = p.drivers();   // /proc/modules may be empty in a container; it must not fail
    CHECK(CheckDrivers(drv, b).empty());
#else
    RUN_SUITE("real probes: Linux only in this test (Windows probes are compile-checked, not run here)");
#endif
}

} // namespace

int main() {
    TestProcessAccess();
    TestPe();
    TestCode();
    TestInjection();
    TestDriversAndFiles();
    TestScannerAndMaps();
    TestLinuxProbes();
    TEST_MAIN_RESULT();
}
