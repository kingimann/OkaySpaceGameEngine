#pragma once
// ---------------------------------------------------------------------------
// ClientDetectors.hpp : OkayAntiCheat's client detectors, driven by the rule pack (docs/online/okay_anticheat.md,
// section 12, round D2).
//
// Every detector works in the game's OWN process with the player's own rights: no kernel driver, no admin rights, no
// reading or hooking of other programs' memory, and no detection that rests only on a program's name or a process list.
// Each one is split in two:
//   * plain logic that takes the probe answers as data and returns Signals (tested on every platform with made-up input);
//   * the system probes (SystemClientProbes) that ask Windows or Linux, each empty where the platform cannot answer.
//
//   detector               Windows probe (documented user-mode API)                  Linux probe
//   memory handles         NtQuerySystemInformation handle table (class 64, best       /proc/self/status TracerPid; other
//                          effort), handles to OUR process object with VM rights      processes' open /proc/<us>/mem
//   debugger / tracer      IsDebuggerPresent, CheckRemoteDebuggerPresent              TracerPid
//   code patched           our .exe's executable sections in memory vs the file,      our executable's r-x mappings vs the
//                          with base relocations applied (PE/COFF spec)               same bytes of the file (/proc/self/maps)
//   injected modules       Toolhelp module list vs the signed manifest + allowlist,   /proc/self/maps file mappings
//                          module file SHA-256 vs the pack
//   executable memory      VirtualQuery: committed private pages with execute rights  /proc/self/maps anonymous x mappings
//   threads outside        Toolhelp threads + NtQueryInformationThread start address  (not available: no start address)
//   file tampering         the signed manifest, re-checked one file at a time         the same
//   drivers                EnumDeviceDrivers / GetDeviceDriverBaseName (psapi)        /proc/modules
//
// What leaves the machine (Signal::evidence) is minimal: a rule id and a few numbers and hashes. Never a process list,
// window title, file path outside the game, user name or machine name. Program and module names are hashed (SHA-256 of
// the lower-case file name) unless the rule pack itself names them. See the privacy table in okay_anticheat.md 12.4.
//
// Written for OkayAntiCheat from Microsoft's Win32 / PE-COFF documentation and the Linux proc(5) manual page; no outside
// code.
// ---------------------------------------------------------------------------
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <exception>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "AntiCheatChecks.hpp"   // ModuleAllowlist, ModuleAllowed, NormalizeModulePath, DebuggerProbes, Integrity
#include "RulePack.hpp"
#include "okay/Crypto/Sha256.hpp"

#if defined(_WIN32)
#include <windows.h>
#include <tlhelp32.h>
#elif defined(__linux__)
#include <dirent.h>
#include <sys/types.h>
#include <unistd.h>
#endif

namespace okayac {

// One thing a detector found, ready for the enforcement policy and the evidence log.
struct Signal {
    std::string rule;       // rule id from the pack (or a built-in rule)
    Category category = Category::Other;
    std::string evidence;   // short "key=value" pairs, no paths outside the game, no names unless the pack names them
};

// The hash a rule pack uses for a program or module NAME: SHA-256 of the lower-case file name (no folder).
inline std::string NameHash(const std::string& pathOrName) {
    std::string n = NormalizeModulePath(pathOrName);
    const std::size_t s = n.find_last_of('/');
    if (s != std::string::npos) n = n.substr(s + 1);
    return Sha256Hex(n);
}
inline std::string FileNameOf(const std::string& path) {
    const std::string n = NormalizeModulePath(path);
    const std::size_t s = n.find_last_of('/');
    return s == std::string::npos ? n : n.substr(s + 1);
}
inline std::string HexU64(std::uint64_t v) {
    char b[24];
    std::snprintf(b, sizeof b, "0x%llx", (unsigned long long)v);
    return b;
}

namespace cd_detail {
inline Category CategoryOf(const RulePack& p, const std::string& id, Category fallback) {
    const Rule* r = p.Find(id);
    return r ? r->category : fallback;
}
// The first rule with a match of `k` (the built-in one unless a pack adds more); "" when none.
inline std::string RuleWith(const RulePack& p, MatchKind k, const std::string& fallback) {
    for (const auto& rm : p.OfKind(k)) return rm.first->id;
    return fallback;
}
} // namespace cd_detail

// ---- 1. Protected-process interaction: who holds a handle to the game that can read or write its memory ----------------
struct HandleHolder {
    std::uint32_t pid = 0;
    std::uint32_t access = 0;      // the handle's granted rights (Windows process rights; Linux: 0x38 for an open /proc/<us>/mem)
    std::string image;             // the holder's program path or file name (used here, never sent: only its name hash is)
    bool system = false;           // a part of the operating system (csrss, lsass ...): ignored
    bool parent = false;           // the program that started the game (a launcher keeps a handle): ignored
};

inline std::vector<Signal> CheckProcessAccess(const std::vector<HandleHolder>& holders, bool tracer, const RulePack& pack) {
    std::vector<Signal> out;
    if (tracer) {
        const std::string id = cd_detail::RuleWith(pack, MatchKind::Tracer, "ac.debugger.attached");
        out.push_back({id, cd_detail::CategoryOf(pack, id, Category::Debugger), "tracer=1"});
    }
    // The rights that count: every access_mask match in the pack, or VM_OPERATION|VM_READ|VM_WRITE (0x8|0x10|0x20).
    std::uint32_t mask = 0;
    for (const auto& rm : pack.OfKind(MatchKind::AccessMask)) mask |= (std::uint32_t)std::strtoul(rm.second->value.c_str(), nullptr, 16);
    if (!mask) mask = 0x38;
    const std::string generic = cd_detail::RuleWith(pack, MatchKind::AccessMask, "ac.process.memory_handle");
    for (const HandleHolder& h : holders) {
        if (h.system || h.parent || !(h.access & mask)) continue;
        const std::string nh = NameHash(h.image.empty() ? std::string("?") : h.image);
        const std::string ev = "access=" + HexU64(h.access) + " holder=" + nh.substr(0, 16);
        const auto named = pack.Matching(MatchKind::HolderSha256, nh);
        if (!named.empty()) {
            for (const Rule* r : named) out.push_back({r->id, r->category, ev});
        } else {
            out.push_back({generic, cd_detail::CategoryOf(pack, generic, Category::Process), ev});
        }
    }
    return out;
}

// ---- 2. Memory modification: the game's own code in memory against the program file ----------------------------------
struct CodeRegion {
    std::string name;                  // ".text" (Windows section) or ".text" for every r-x segment of the program (Linux)
    std::uint64_t address = 0;         // an offset into OUR program (for the evidence), not an address
    const std::uint8_t* live = nullptr;// the code in memory (read in place, never copied) ...
    std::size_t liveLen = 0;
    std::vector<std::uint8_t> memory;  // ... or a copy (tests)
    std::shared_ptr<const std::vector<std::uint8_t>> expected;   // what the file says (relocated); null = unknown (baseline only)
    const std::uint8_t* Mem() const { return live ? live : memory.data(); }
    std::size_t MemLen() const { return live ? liveLen : memory.size(); }
};

// Compares each region with the file, and with the first hash this run saw (so a change after start is found even where
// the file cannot be read). With a debugger attached a change is reported under the debugger rule instead (breakpoints
// write into code), so a developer is never treated as a code patcher.
class CodeIntegrity {
public:
    std::vector<Signal> Check(const std::vector<CodeRegion>& regions, bool debuggerAttached, const RulePack& pack) {
        std::vector<Signal> out;
        for (const CodeRegion& r : regions) {
            const std::uint8_t* mem = r.Mem();
            const std::size_t len = r.MemLen();
            std::size_t changed = 0, first = (std::size_t)-1;
            bool vsFile = false, vsStart = false;
            if (r.expected && !r.expected->empty()) {
                vsFile = true;
                const std::vector<std::uint8_t>& e = *r.expected;
                const std::size_t n = std::min(len, e.size());
                if (std::memcmp(mem, e.data(), n) != 0)
                    for (std::size_t i = 0; i < n; ++i)
                        if (mem[i] != e[i]) { if (first == (std::size_t)-1) first = i; ++changed; }
                if (len != e.size()) ++changed;
            } else {
                // No file to compare with: compare with the first hash this run saw.
                const std::string h = Sha256Hex(mem, len);
                auto base = baseline_.find(r.name + "@" + std::to_string(r.address));
                if (base == baseline_.end()) baseline_[r.name + "@" + std::to_string(r.address)] = h;
                else vsStart = base->second != h;
            }
            if (!changed && !vsStart) continue;
            std::string id;
            for (const auto& rm : pack.OfKind(MatchKind::CodeSection))
                if (rm.second->value == r.name) { id = rm.first->id; break; }
            if (id.empty()) id = "ac.memory.code_patched";
            std::string ev = "section=" + r.name + (vsFile ? " changed_bytes=" + std::to_string(changed) : std::string()) +
                             (first != (std::size_t)-1 ? " first=" + HexU64(first) : std::string()) +
                             (vsStart ? " since_start=1" : std::string());
            if (debuggerAttached) {
                const std::string dbg = cd_detail::RuleWith(pack, MatchKind::Tracer, "ac.debugger.attached");
                out.push_back({dbg, cd_detail::CategoryOf(pack, dbg, Category::Debugger), ev + " debugger=1"});
            } else {
                out.push_back({id, cd_detail::CategoryOf(pack, id, Category::Memory), ev});
            }
        }
        return out;
    }
    void ResetBaseline() { baseline_.clear(); }

private:
    std::map<std::string, std::string> baseline_;
};

// PE/COFF (Microsoft's "PE Format" specification): the executable sections of an image and the bytes the file says they
// hold once the loader has applied the base relocations for `actualBase`. Bounds-checked: a malformed file gives false.
struct PeSection {
    std::string name;
    std::uint32_t rva = 0, virtualSize = 0, rawOffset = 0, rawSize = 0, characteristics = 0;
};
struct PeImage {
    bool pe64 = false;
    std::uint64_t imageBase = 0;
    std::uint32_t relocRva = 0, relocSize = 0;
    std::vector<PeSection> sections;
};
namespace pe {
inline std::uint16_t U16(const std::uint8_t* p) { return (std::uint16_t)(p[0] | p[1] << 8); }
inline std::uint32_t U32(const std::uint8_t* p) { return (std::uint32_t)p[0] | (std::uint32_t)p[1] << 8 | (std::uint32_t)p[2] << 16 | (std::uint32_t)p[3] << 24; }
inline std::uint64_t U64(const std::uint8_t* p) { return (std::uint64_t)U32(p) | (std::uint64_t)U32(p + 4) << 32; }
constexpr std::uint32_t kScnExecute = 0x20000000, kScnCode = 0x00000020;

inline bool Parse(const std::uint8_t* d, std::size_t n, PeImage& out) {
    if (n < 0x40 || d[0] != 'M' || d[1] != 'Z') return false;
    const std::uint32_t nt = U32(d + 0x3c);
    if (nt > n || n - nt < 24 || std::memcmp(d + nt, "PE\0\0", 4) != 0) return false;
    const std::uint8_t* fh = d + nt + 4;
    const std::uint16_t nsec = U16(fh + 2), optSize = U16(fh + 16);
    const std::size_t opt = nt + 24;
    if (nsec > 96 || optSize < 2 || opt + optSize > n) return false;
    const std::uint16_t magic = U16(d + opt);
    PeImage im;
    std::size_t ddir = 0, ndd = 0;
    if (magic == 0x20b) {   // PE32+
        if (optSize < 112) return false;
        im.pe64 = true; im.imageBase = U64(d + opt + 24); ndd = U32(d + opt + 108); ddir = opt + 112;
    } else if (magic == 0x10b) {   // PE32
        if (optSize < 96) return false;
        im.imageBase = U32(d + opt + 28); ndd = U32(d + opt + 92); ddir = opt + 96;
    } else {
        return false;
    }
    if (ndd > 5 && ddir + 6 * 8 <= opt + optSize) { im.relocRva = U32(d + ddir + 5 * 8); im.relocSize = U32(d + ddir + 5 * 8 + 4); }
    const std::size_t sh = opt + optSize;
    if (sh + (std::size_t)nsec * 40 > n) return false;
    for (std::uint16_t i = 0; i < nsec; ++i) {
        const std::uint8_t* s = d + sh + i * 40;
        PeSection ps;
        char nm[9] = {0};
        std::memcpy(nm, s, 8);
        ps.name = nm;
        ps.virtualSize = U32(s + 8); ps.rva = U32(s + 12); ps.rawSize = U32(s + 16); ps.rawOffset = U32(s + 20);
        ps.characteristics = U32(s + 36);
        im.sections.push_back(ps);
    }
    out = std::move(im);
    return true;
}
// File offset of an RVA, or false.
inline bool RvaToOffset(const PeImage& im, std::uint32_t rva, std::uint32_t& off) {
    for (const PeSection& s : im.sections)
        if (rva >= s.rva && rva - s.rva < std::max(s.rawSize, s.virtualSize) && rva - s.rva < s.rawSize) {
            off = s.rawOffset + (rva - s.rva);
            return true;
        }
    return false;
}
// The bytes of section `s` as the loader leaves them at `actualBase`: the raw data (zero-filled past it, up to the
// smaller of VirtualSize and the compared length) with DIR64 (10) and HIGHLOW (3) relocations that fall inside applied.
inline bool LoadedSectionBytes(const std::uint8_t* d, std::size_t n, const PeImage& im, const PeSection& s,
                               std::uint64_t actualBase, std::vector<std::uint8_t>& out) {
    const std::uint32_t len = s.virtualSize ? s.virtualSize : s.rawSize;
    if (len == 0 || len > (256u << 20)) return false;
    out.assign(len, 0);
    const std::uint32_t copy = std::min(len, s.rawSize);
    if (copy) {
        if (s.rawOffset > n || n - s.rawOffset < copy) return false;
        std::memcpy(out.data(), d + s.rawOffset, copy);
    }
    const std::uint64_t delta = actualBase - im.imageBase;
    if (delta == 0 || im.relocRva == 0 || im.relocSize == 0) return true;
    std::uint32_t ro = 0;
    if (!RvaToOffset(im, im.relocRva, ro) || ro > n || n - ro < im.relocSize) return false;
    std::size_t p = ro;
    const std::size_t end = ro + im.relocSize;
    while (p + 8 <= end) {
        const std::uint32_t page = U32(d + p), blockSize = U32(d + p + 4);
        if (blockSize < 8 || p + blockSize > end) return false;
        for (std::size_t e = p + 8; e + 2 <= p + blockSize; e += 2) {
            const std::uint16_t ent = U16(d + e);
            const int type = ent >> 12;
            const std::uint64_t rva = (std::uint64_t)page + (ent & 0xfff);
            if (type == 0) continue;
            const int width = type == 10 ? 8 : type == 3 ? 4 : 0;
            if (!width) continue;   // other kinds are not used on x86 / x64 images
            if (rva < s.rva || rva + width > (std::uint64_t)s.rva + len) continue;
            std::uint8_t* at = out.data() + (rva - s.rva);
            if (width == 8) {
                const std::uint64_t v = U64(at) + delta;
                for (int i = 0; i < 8; ++i) at[i] = (std::uint8_t)(v >> (8 * i));
            } else {
                const std::uint32_t v = U32(at) + (std::uint32_t)delta;
                for (int i = 0; i < 4; ++i) at[i] = (std::uint8_t)(v >> (8 * i));
            }
        }
        p += blockSize;
    }
    return true;
}
} // namespace pe

// Linux /proc/<pid>/maps (proc(5)): one mapping per line, "start-end perms offset dev inode path".
struct MapEntry {
    std::uint64_t start = 0, end = 0, offset = 0;
    std::string perms, path;
    bool Exec() const { return perms.size() >= 3 && perms[2] == 'x'; }
};
namespace maps_scan {
// sscanf's rules for "%llx" and "%s", written out so the result does not depend on the C library: glibc 2.39 reads a
// "0x" with no digits after it as 0, newer ones (Ubuntu 26.04's) reject it, and the OkayScript port
// (okayscript/engine/okayguard/client_detect.okay, ParseMaps) follows the first reading.
inline bool Space(unsigned char c) { return c == ' ' || (c >= 9 && c <= 13); }
inline int HexDigit(unsigned char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}
// White space, a sign, a "0x" after a leading 0, hex digits; the value as strtoull gives it (too large: the largest value;
// a minus wraps). False when no digit came.
inline bool Hex(const std::string& s, std::size_t& i, std::uint64_t& out) {
    while (i < s.size() && Space((unsigned char)s[i])) ++i;
    bool negative = false;
    if (i < s.size() && (s[i] == '+' || s[i] == '-')) negative = s[i++] == '-';
    bool any = false, over = false;
    std::uint64_t v = 0;
    if (i < s.size() && s[i] == '0') {
        any = true;
        ++i;
        if (i < s.size() && (s[i] == 'x' || s[i] == 'X')) ++i;
    }
    for (; i < s.size() && HexDigit((unsigned char)s[i]) >= 0; ++i) {
        any = true;
        if (v > 0x0fffffffffffffffull) over = true;
        else v = v * 16 + (std::uint64_t)HexDigit((unsigned char)s[i]);
    }
    if (!any) return false;
    out = over ? ~0ull : negative ? 0 - v : v;
    return true;
}
// White space, then up to `max` bytes that are not white space (0: no limit). False at the end.
inline bool Word(const std::string& s, std::size_t& i, std::size_t max, std::string& out) {
    while (i < s.size() && Space((unsigned char)s[i])) ++i;
    if (i >= s.size()) return false;
    const std::size_t from = i;
    while (i < s.size() && !Space((unsigned char)s[i]) && (max == 0 || i - from < max)) ++i;
    out = s.substr(from, i - from);
    return true;
}
} // namespace maps_scan

// Read as sscanf(line, "%llx-%llx %7s %llx %*s %*s%n") reads it: a line with fewer than four fields is skipped; the path
// (trimmed) only when both fields after the offset are there.
inline std::vector<MapEntry> ParseMaps(const std::string& text) {
    std::vector<MapEntry> out;
    std::size_t pos = 0;
    while (pos < text.size() && out.size() < 65536) {
        std::size_t nl = text.find('\n', pos);
        if (nl == std::string::npos) nl = text.size();
        const std::string line = text.substr(pos, nl - pos);
        pos = nl + 1;
        const std::string c = line.substr(0, line.find('\0'));   // sscanf sees the line up to its first zero byte
        std::size_t i = 0;
        MapEntry m;
        std::string skip;
        if (!maps_scan::Hex(c, i, m.start) || i >= c.size() || c[i] != '-') continue;
        ++i;
        if (!maps_scan::Hex(c, i, m.end) || !maps_scan::Word(c, i, 7, m.perms) || !maps_scan::Hex(c, i, m.offset)) continue;
        std::size_t consumed = 0;
        if (maps_scan::Word(c, i, 0, skip) && maps_scan::Word(c, i, 0, skip)) consumed = i;
        if (consumed > 0 && consumed < line.size()) m.path = og::Trim(line.substr(consumed));
        out.push_back(m);
    }
    return out;
}

// ---- 3. Code injection --------------------------------------------------------------------------------------------------
// Modules: anything the signed manifest and allowlist do not explain. A module whose file hash (or name) a pack rule lists
// is reported under that rule; any other unexplained module under ac.inject.unknown_module with its file hash only.
struct ModuleInfo {
    std::string path;      // used here only (allowlist, hashing); never sent
    std::string sha256;    // of the file ("" = not hashed / unreadable)
};
inline std::vector<Signal> CheckInjectedModules(const std::vector<ModuleInfo>& mods, const ModuleAllowlist& allow, const RulePack& pack) {
    std::vector<Signal> out;
    for (const ModuleInfo& m : mods) {
        const std::string name = FileNameOf(m.path);
        std::vector<const Rule*> hits;
        if (!m.sha256.empty()) hits = pack.Matching(MatchKind::ModuleSha256, og::Lower(m.sha256));
        // A name alone is weak: a name rule counts only for a module the manifest and allowlist do not explain.
        const bool allowed = ModuleAllowed(allow, m.path);
        if (!allowed)
            for (const Rule* r : pack.Matching(MatchKind::ModuleName, name))
                if (std::find(hits.begin(), hits.end(), r) == hits.end()) hits.push_back(r);
        if (!hits.empty()) {
            for (const Rule* r : hits) out.push_back({r->id, r->category, "module=" + name + (m.sha256.empty() ? "" : " sha256=" + m.sha256)});
        } else if (!allowed) {
            out.push_back({"ac.inject.unknown_module", cd_detail::CategoryOf(pack, "ac.inject.unknown_module", Category::Injection),
                           m.sha256.empty() ? "name_hash=" + NameHash(name).substr(0, 16) : "sha256=" + m.sha256});
        }
    }
    return out;
}

// Executable memory outside every module (code written at run time: shellcode, manual mapping; also JIT compilers).
struct ExecRegion { std::uint64_t base = 0, size = 0; };
inline std::vector<Signal> CheckExecPrivate(const std::vector<ExecRegion>& regions, const RulePack& pack) {
    std::vector<Signal> out;
    std::uint64_t total = 0;
    for (const ExecRegion& r : regions) total += r.size;
    const std::uint64_t kib = total / 1024;
    if (regions.empty()) return out;
    for (const auto& rm : pack.OfKind(MatchKind::ExecPrivateKib)) {
        const std::uint64_t need = std::strtoull(rm.second->value.c_str(), nullptr, 10);
        if (kib >= need) out.push_back({rm.first->id, rm.first->category, "kib=" + std::to_string(kib) + " regions=" + std::to_string(regions.size())});
    }
    return out;
}

// Threads that start outside every module (a thread created on injected code). Windows only.
struct ModuleRange { std::uint64_t base = 0, size = 0; };
inline std::vector<Signal> CheckThreads(const std::vector<std::uint64_t>& starts, const std::vector<ModuleRange>& modules, const RulePack& pack) {
    std::vector<Signal> out;
    int outside = 0;
    for (std::uint64_t s : starts) {
        if (s == 0) continue;   // not readable
        bool in = false;
        for (const ModuleRange& m : modules) if (s >= m.base && s - m.base < m.size) { in = true; break; }
        if (!in) ++outside;
    }
    if (!outside) return out;
    for (const auto& rm : pack.OfKind(MatchKind::ThreadOutside))
        out.push_back({rm.first->id, rm.first->category, "threads_outside=" + std::to_string(outside)});
    return out;
}

// ---- 4. File tampering: the signed manifest, re-checked while the game runs (one file a step) ------------------------
class FileRecheck {
public:
    FileRecheck() = default;
    FileRecheck(fs::path root, Integrity manifest) : root_(std::move(root)), m_(std::move(manifest)) {}
    bool Active() const { return !m_.files.empty(); }
    // Check the next file; a signal when it differs from the manifest (once per file).
    std::vector<Signal> Step(const RulePack& pack) {
        std::vector<Signal> out;
        if (m_.files.empty()) return out;
        const og::File& f = m_.files[next_++ % m_.files.size()];
        if (reported_.count(f.path)) return out;
        const fs::path p = og::ResolveInside(root_, f.path);
        if (p.empty() || !og::Verify(p, f)) {
            reported_.insert(f.path);
            const std::string id = cd_detail::RuleWith(pack, MatchKind::FileChanged, "ac.file.changed");
            out.push_back({id, cd_detail::CategoryOf(pack, id, Category::File), "file=" + f.path});   // a path inside the game
        }
        return out;
    }
    std::size_t Checked() const { return next_; }

private:
    fs::path root_;
    Integrity m_;
    std::size_t next_ = 0;
    std::set<std::string> reported_;
};

// ---- 5. Suspicious drivers: only drivers the rule pack lists are ever named ---------------------------------------------
struct DriverInfo {
    std::string name;     // file name ("x.sys"; Linux: the module name)
    std::string sha256;   // of the file ("" = not hashed)
};
inline std::vector<Signal> CheckDrivers(const std::vector<DriverInfo>& drivers, const RulePack& pack) {
    std::vector<Signal> out;
    for (const DriverInfo& d : drivers) {
        const std::string n = og::Lower(d.name);
        std::vector<const Rule*> hits = pack.Matching(MatchKind::DriverName, n);
        if (!d.sha256.empty())
            for (const Rule* r : pack.Matching(MatchKind::DriverSha256, og::Lower(d.sha256)))
                if (std::find(hits.begin(), hits.end(), r) == hits.end()) hits.push_back(r);
        for (const Rule* r : hits) out.push_back({r->id, r->category, "driver=" + n});   // the pack names it: not personal
    }
    return out;
}

// ---- The probes ---------------------------------------------------------------------------------------------------------
// Empty function = not available here (the detector is skipped, never "clean by default" in the report).
struct ClientProbes {
    std::function<std::vector<HandleHolder>()> handleHolders;
    std::function<bool()> tracer;                              // a debugger / tracer is attached
    std::function<std::vector<CodeRegion>()> codeRegions;
    std::function<std::vector<ModuleInfo>()> modules;
    std::function<std::vector<ExecRegion>()> execPrivate;
    std::function<std::vector<std::uint64_t>()> threadStarts;
    std::function<std::vector<ModuleRange>()> moduleRanges;
    std::function<std::vector<DriverInfo>()> drivers;
    ModuleAllowlist allowlist;
};

namespace cd_detail {
inline bool ReadWhole(const std::string& path, std::vector<std::uint8_t>& out, std::size_t cap) {
    std::FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    out.clear();
    std::uint8_t buf[65536];
    std::size_t n;
    while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) {
        if (out.size() + n > cap) { std::fclose(f); return false; }
        out.insert(out.end(), buf, buf + n);
    }
    std::fclose(f);
    return true;
}
inline std::string FileHashCached(const std::string& path) {
    static std::map<std::string, std::string> cache;   // per run: a module file does not change under a loaded module
    auto it = cache.find(path);
    if (it != cache.end()) return it->second;
    // fs::u8path converts to UTF-16 on Windows and throws on bytes that are not UTF-8 (MinGW: "Cannot convert character
    // sequence"). Such a text names no file there (module paths come from UTF-16 names), so it has no hash, like a file
    // that can't be read. On Linux and macOS a path is plain bytes and nothing is converted, so nothing changes there.
    fs::path p;
    try { p = fs::u8path(path); } catch (const std::exception&) { p.clear(); }
    const std::string h = p.empty() ? std::string() : og::FileSha256(p);
    if (cache.size() < 4096) cache[path] = h;
    return h;
}
#if defined(_WIN32)
inline std::string Utf8(const wchar_t* w) {
    char buf[MAX_PATH * 4];
    const int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, buf, (int)sizeof(buf), nullptr, nullptr);
    return n > 1 ? std::string(buf, (std::size_t)(n - 1)) : std::string();
}
inline FARPROC NtFn(const char* name) {
    static const HMODULE nt = GetModuleHandleW(L"ntdll.dll");
    return nt ? GetProcAddress(nt, name) : nullptr;
}
#endif
} // namespace cd_detail

// The real probes for this process. `gameRoot` and `manifest` feed the module allowlist (as RuntimeGuard does).
inline ClientProbes SystemClientProbes(const std::string& gameRoot, const Integrity* manifest) {
    ClientProbes p;
#if defined(_WIN32) && !defined(OKAY_XBOX_UWP)
    p.allowlist = SystemGuardProbes(gameRoot, manifest).allowlist;
    p.tracer = [] {
        BOOL remote = FALSE;
        return IsDebuggerPresent() != FALSE || (CheckRemoteDebuggerPresent(GetCurrentProcess(), &remote) && remote);
    };
    // Handles to our process object held by other processes. The handle table (NtQuerySystemInformation, information
    // class 64, "extended handle information") is read best effort: if Windows refuses it, or hides object addresses
    // from a program without the debug privilege (newer Windows 11), the list is empty and the check says nothing.
    p.handleHolders = [] {
        std::vector<HandleHolder> out;
        struct Entry { void* object; ULONG_PTR pid; ULONG_PTR handle; ULONG access; USHORT backtrace; USHORT type; ULONG attrs; ULONG reserved; };
        struct Table { ULONG_PTR count; ULONG_PTR reserved; Entry e[1]; };
        typedef LONG(NTAPI * QsiFn)(ULONG, PVOID, ULONG, PULONG);
        typedef LONG(NTAPI * QipFn)(HANDLE, ULONG, PVOID, ULONG, PULONG);
        const QsiFn qsi = reinterpret_cast<QsiFn>(reinterpret_cast<void*>(cd_detail::NtFn("NtQuerySystemInformation")));
        const QipFn qip = reinterpret_cast<QipFn>(reinterpret_cast<void*>(cd_detail::NtFn("NtQueryInformationProcess")));
        if (!qsi) return out;
        const DWORD self = GetCurrentProcessId();
        HANDLE me = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, self);
        if (!me) return out;
        // Our parent (ProcessBasicInformation, documented in winternl.h): a launcher keeps the handle CreateProcess gave it.
        ULONG_PTR parent = 0;
        if (qip) {
            struct Pbi { LONG exitStatus; PVOID peb; ULONG_PTR affinity; LONG basePriority; ULONG_PTR pid; ULONG_PTR parentPid; } pbi{};
            if (qip(GetCurrentProcess(), 0, &pbi, sizeof pbi, nullptr) >= 0) parent = pbi.parentPid;
        }
        std::vector<std::uint8_t> buf(1 << 20);
        LONG st = 0;
        for (int tries = 0; tries < 6; ++tries) {
            ULONG need = 0;
            st = qsi(64, buf.data(), (ULONG)buf.size(), &need);
            if (st != (LONG)0xC0000004L) break;   // STATUS_INFO_LENGTH_MISMATCH: grow and try again
            if (buf.size() >= (64u << 20)) break;
            buf.resize(std::max<std::size_t>(buf.size() * 2, (std::size_t)need + 65536));
        }
        if (st < 0) { CloseHandle(me); return out; }
        const Table* t = reinterpret_cast<const Table*>(buf.data());
        const std::size_t maxEntries = (buf.size() - offsetof(Table, e)) / sizeof(Entry);
        const std::size_t n = std::min<std::size_t>(t->count, maxEntries);
        void* ourObject = nullptr;
        for (std::size_t i = 0; i < n; ++i)
            if (t->e[i].pid == self && t->e[i].handle == (ULONG_PTR)me) { ourObject = t->e[i].object; break; }
        CloseHandle(me);
        if (!ourObject) return out;   // object addresses hidden: cannot tell which handles are ours
        wchar_t wdir[MAX_PATH] = L"";
        GetWindowsDirectoryW(wdir, MAX_PATH);
        const std::string windir = NormalizeModulePath(cd_detail::Utf8(wdir)) + "/";
        std::map<ULONG_PTR, std::uint32_t> byPid;
        for (std::size_t i = 0; i < n; ++i)
            if (t->e[i].object == ourObject && t->e[i].pid != self) byPid[t->e[i].pid] |= t->e[i].access;
        for (const auto& [pid, access] : byPid) {
            HandleHolder h;
            h.pid = (std::uint32_t)pid;
            h.access = access;
            h.parent = pid == parent;
            if (HANDLE ph = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, (DWORD)pid)) {
                wchar_t img[MAX_PATH * 2];
                DWORD len = MAX_PATH * 2;
                if (QueryFullProcessImageNameW(ph, 0, img, &len)) h.image = cd_detail::Utf8(img);
                CloseHandle(ph);
            }
            const std::string norm = NormalizeModulePath(h.image);
            h.system = pid <= 4 || (!windir.empty() && norm.rfind(windir, 0) == 0);   // the System process, or under Windows
            out.push_back(h);
        }
        return out;
    };
    // Our program's executable sections, in memory and as the file says (relocated to where Windows loaded us). The file is
    // read once; later scans compare memory in place with those bytes.
    p.codeRegions = [] {
        static std::vector<CodeRegion> cached;
        static bool tried = false;
        const HMODULE self = GetModuleHandleW(nullptr);
        const std::uint8_t* base = reinterpret_cast<const std::uint8_t*>(self);
        if (!tried) {
            tried = true;
            wchar_t path[MAX_PATH * 2];
            const DWORD pl = GetModuleFileNameW(self, path, MAX_PATH * 2);
            if (!self || pl == 0 || pl >= MAX_PATH * 2) return cached;
            std::vector<std::uint8_t> file;
            FILE* f = _wfopen(path, L"rb");
            if (!f) return cached;
            std::uint8_t b[65536];
            std::size_t r;
            while ((r = std::fread(b, 1, sizeof b, f)) > 0 && file.size() < (512u << 20)) file.insert(file.end(), b, b + r);
            std::fclose(f);
            PeImage im;
            if (!pe::Parse(file.data(), file.size(), im)) return cached;
            for (const PeSection& s : im.sections) {
                if (!(s.characteristics & pe::kScnExecute)) continue;
                CodeRegion cr;
                cr.name = s.name;
                cr.address = (std::uint64_t)s.rva;
                auto e = std::make_shared<std::vector<std::uint8_t>>();
                if (pe::LoadedSectionBytes(file.data(), file.size(), im, s, (std::uint64_t)(ULONG_PTR)base, *e)) cr.expected = e;
                cr.live = base + s.rva;
                cr.liveLen = s.virtualSize ? s.virtualSize : s.rawSize;
                cached.push_back(std::move(cr));
            }
        }
        return cached;
    };
    p.modules = [] {
        std::vector<ModuleInfo> out;
        for (const std::string& m : LoadedModules()) out.push_back({m, std::string()});
        return out;
    };
    p.moduleRanges = [] {
        std::vector<ModuleRange> out;
        HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, GetCurrentProcessId());
        if (snap == INVALID_HANDLE_VALUE) return out;
        MODULEENTRY32W me;
        me.dwSize = sizeof(me);
        if (Module32FirstW(snap, &me))
            do out.push_back({(std::uint64_t)(ULONG_PTR)me.modBaseAddr, (std::uint64_t)me.modBaseSize}); while (Module32NextW(snap, &me));
        CloseHandle(snap);
        return out;
    };
    p.execPrivate = [] {
        std::vector<ExecRegion> out;
        SYSTEM_INFO si;
        GetSystemInfo(&si);
        const std::uint8_t* a = reinterpret_cast<const std::uint8_t*>(si.lpMinimumApplicationAddress);
        const std::uint8_t* end = reinterpret_cast<const std::uint8_t*>(si.lpMaximumApplicationAddress);
        MEMORY_BASIC_INFORMATION mbi;
        const DWORD exec = PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
        while (a < end && VirtualQuery(a, &mbi, sizeof mbi) == sizeof mbi) {
            if (mbi.State == MEM_COMMIT && mbi.Type == MEM_PRIVATE && (mbi.Protect & exec) && !(mbi.Protect & PAGE_GUARD))
                out.push_back({(std::uint64_t)(ULONG_PTR)mbi.BaseAddress, (std::uint64_t)mbi.RegionSize});
            const std::uint8_t* next = reinterpret_cast<const std::uint8_t*>(mbi.BaseAddress) + mbi.RegionSize;
            if (next <= a || out.size() > 100000) break;
            a = next;
        }
        return out;
    };
    p.threadStarts = [] {
        std::vector<std::uint64_t> out;
        typedef LONG(NTAPI * QitFn)(HANDLE, ULONG, PVOID, ULONG, PULONG);
        const QitFn qit = reinterpret_cast<QitFn>(reinterpret_cast<void*>(cd_detail::NtFn("NtQueryInformationThread")));
        if (!qit) return out;
        HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
        if (snap == INVALID_HANDLE_VALUE) return out;
        THREADENTRY32 te;
        te.dwSize = sizeof(te);
        const DWORD self = GetCurrentProcessId();
        if (Thread32First(snap, &te)) {
            do {
                if (te.th32OwnerProcessID != self) continue;   // our own threads only
                HANDLE th = OpenThread(THREAD_QUERY_LIMITED_INFORMATION, FALSE, te.th32ThreadID);
                if (!th) continue;
                PVOID start = nullptr;
                if (qit(th, 9 /* ThreadQuerySetWin32StartAddress */, &start, sizeof start, nullptr) >= 0) out.push_back((std::uint64_t)(ULONG_PTR)start);
                CloseHandle(th);
            } while (Thread32Next(snap, &te));
        }
        CloseHandle(snap);
        return out;
    };
    p.drivers = [] {
        std::vector<DriverInfo> out;
        typedef BOOL(WINAPI * EnumFn)(LPVOID*, DWORD, LPDWORD);
        typedef DWORD(WINAPI * NameFn)(LPVOID, LPWSTR, DWORD);
        static const HMODULE k32 = GetModuleHandleW(L"kernel32.dll");
        const EnumFn en = reinterpret_cast<EnumFn>(reinterpret_cast<void*>(GetProcAddress(k32, "K32EnumDeviceDrivers")));
        const NameFn nm = reinterpret_cast<NameFn>(reinterpret_cast<void*>(GetProcAddress(k32, "K32GetDeviceDriverBaseNameW")));
        if (!en || !nm) return out;
        std::vector<LPVOID> bases(2048);
        DWORD need = 0;
        if (!en(bases.data(), (DWORD)(bases.size() * sizeof(LPVOID)), &need)) return out;
        const std::size_t n = std::min<std::size_t>(bases.size(), need / sizeof(LPVOID));
        for (std::size_t i = 0; i < n; ++i) {
            wchar_t w[MAX_PATH];
            if (nm(bases[i], w, MAX_PATH)) out.push_back({og::Lower(cd_detail::Utf8(w)), std::string()});
        }
        return out;
    };
#elif defined(__linux__)
    (void)manifest;
    std::string root = NormalizeModulePath(gameRoot);
    if (!root.empty() && root.back() != '/') root += '/';
    AllowDir(p.allowlist, "/usr/");
    AllowDir(p.allowlist, "/lib/");
    AllowDir(p.allowlist, "/lib64/");
    AllowDir(p.allowlist, "/opt/");
    if (!root.empty()) AllowDir(p.allowlist, root);
    p.tracer = [] {
        std::string s;
        if (!og::ReadText("/proc/self/status", s, 1 << 16)) return false;
        const std::size_t at = s.find("TracerPid:");
        return at != std::string::npos && std::atoi(s.c_str() + at + 10) != 0;
    };
    // Other processes (of the same user: the only ones Linux lets us look at) with our /proc/<pid>/mem open.
    p.handleHolders = [] {
        std::vector<HandleHolder> out;
        const std::string target = "/proc/" + std::to_string(getpid()) + "/mem";
        const pid_t self = getpid(), parent = getppid();
        DIR* d = opendir("/proc");
        if (!d) return out;
        int scanned = 0;
        while (dirent* e = readdir(d)) {
            const pid_t pid = (pid_t)std::atoi(e->d_name);
            if (pid <= 0 || pid == self || ++scanned > 4096) continue;
            const std::string fdDir = "/proc/" + std::string(e->d_name) + "/fd";
            DIR* fd = opendir(fdDir.c_str());
            if (!fd) continue;   // another user's process: not ours to look at
            int fds = 0;
            while (dirent* f = readdir(fd)) {
                if (f->d_name[0] == '.' || ++fds > 4096) continue;
                char link[512];
                const ssize_t n = readlink((fdDir + "/" + f->d_name).c_str(), link, sizeof link - 1);
                if (n <= 0) continue;
                link[n] = 0;
                if (target == link) {
                    HandleHolder h;
                    h.pid = (std::uint32_t)pid;
                    h.access = 0x38;
                    h.parent = pid == parent;
                    std::string comm;
                    if (og::ReadText("/proc/" + std::string(e->d_name) + "/comm", comm, 256)) h.image = og::Trim(comm);
                    out.push_back(h);
                    break;
                }
            }
            closedir(fd);
        }
        closedir(d);
        return out;
    };
    // Our program's r-x mappings against the same bytes of the program file (a position-independent program has no
    // relocations in its code pages, so they match byte for byte). The file bytes are read once (only the mapped ranges).
    p.codeRegions = [] {
        static std::vector<CodeRegion> cached;
        static bool tried = false;
        if (tried) return cached;
        tried = true;
        char exe[1024];
        const ssize_t el = readlink("/proc/self/exe", exe, sizeof exe - 1);
        if (el <= 0) return cached;
        exe[el] = 0;
        std::string maps;
        if (!og::ReadText("/proc/self/maps", maps, 8u << 20)) return cached;
        std::FILE* f = std::fopen(exe, "rb");
        if (!f) return cached;
        std::fseek(f, 0, SEEK_END);
        const long fileSize = std::ftell(f);
        for (const MapEntry& m : ParseMaps(maps)) {
            if (!m.Exec() || m.path != exe || m.end <= m.start || m.end - m.start > (256u << 20)) continue;
            if (fileSize <= 0 || m.offset >= (std::uint64_t)fileSize) continue;
            // Past the end of the file the page is zero-filled: compare only what the file holds.
            const std::uint64_t len = std::min<std::uint64_t>(m.end - m.start, (std::uint64_t)fileSize - m.offset);
            auto e = std::make_shared<std::vector<std::uint8_t>>((std::size_t)len);
            if (std::fseek(f, (long)m.offset, SEEK_SET) != 0 || std::fread(e->data(), 1, e->size(), f) != e->size()) continue;
            CodeRegion cr;
            cr.name = ".text";
            cr.address = m.offset;
            cr.live = reinterpret_cast<const std::uint8_t*>((std::uintptr_t)m.start);
            cr.liveLen = (std::size_t)len;
            cr.expected = e;
            cached.push_back(std::move(cr));
        }
        std::fclose(f);
        return cached;
    };
    p.modules = [] {
        std::vector<ModuleInfo> out;
        std::string maps;
        if (!og::ReadText("/proc/self/maps", maps, 8u << 20)) return out;
        std::set<std::string> seen;
        for (const MapEntry& m : ParseMaps(maps))
            if (m.Exec() && !m.path.empty() && m.path[0] == '/' && seen.insert(m.path).second) out.push_back({m.path, std::string()});
        return out;
    };
    p.execPrivate = [] {
        std::vector<ExecRegion> out;
        std::string maps;
        if (!og::ReadText("/proc/self/maps", maps, 8u << 20)) return out;
        for (const MapEntry& m : ParseMaps(maps)) {
            if (!m.Exec()) continue;
            const bool anon = m.path.empty() || m.path.rfind("[anon", 0) == 0 || m.path.rfind("/memfd:", 0) == 0 ||
                              m.path.find("(deleted)") != std::string::npos;
            if (anon) out.push_back({m.start, m.end - m.start});   // ([vdso] / [vsyscall] are the kernel's: not counted)
        }
        return out;
    };
    p.drivers = [] {
        std::vector<DriverInfo> out;
        std::string mods;
        if (!og::ReadText("/proc/modules", mods, 4u << 20)) return out;
        std::size_t pos = 0;
        while (pos < mods.size()) {
            std::size_t nl = mods.find('\n', pos);
            if (nl == std::string::npos) nl = mods.size();
            const std::string line = mods.substr(pos, nl - pos);
            pos = nl + 1;
            const std::size_t sp = line.find(' ');
            if (sp != std::string::npos && sp > 0) out.push_back({og::Lower(line.substr(0, sp)), std::string()});
        }
        return out;
    };
#else
    (void)gameRoot; (void)manifest;
#endif
    return p;
}

// ---- The scanner: runs the detectors on a schedule, one at a time, and hands out each new signal once ------------------
class ClientScanner {
public:
    struct Config {
        double handlesEvery = 15.0, codeEvery = 20.0, modulesEvery = 10.0, execEvery = 15.0, threadsEvery = 15.0,
               filesEvery = 0.5, driversEvery = 60.0;
        bool hashModules = true;    // hash unexplained modules' files (needed for module_sha256 rules)
    };
    ClientScanner() = default;
    explicit ClientScanner(ClientProbes probes) : p_(std::move(probes)) {}
    ClientScanner(ClientProbes probes, Config cfg) : p_(std::move(probes)), cfg_(cfg) {}
    void SetFiles(FileRecheck f) { files_ = std::move(f); }
    FileRecheck& Files() { return files_; }

    // Call once a frame with a monotonic clock in seconds. Runs at most one detector per call. Returns new signals only.
    std::vector<Signal> Tick(double now, const RulePack& pack) {
        std::vector<Signal> found;
        auto due = [&](double& next, double every) {
            if (now < next) return false;
            next = now + every;
            return true;
        };
        auto tracer = [&] { return p_.tracer && p_.tracer(); };   // asked only when a detector needs it
        if ((p_.handleHolders || p_.tracer) && due(nHandles_, cfg_.handlesEvery)) {
            found = CheckProcessAccess(p_.handleHolders ? p_.handleHolders() : std::vector<HandleHolder>{}, tracer(), pack);
        } else if (p_.codeRegions && due(nCode_, cfg_.codeEvery)) {
            found = code_.Check(p_.codeRegions(), tracer(), pack);
        } else if (p_.modules && due(nMods_, cfg_.modulesEvery)) {
            std::vector<ModuleInfo> mods = p_.modules();
            if (cfg_.hashModules)
                for (ModuleInfo& m : mods)
                    if (m.sha256.empty() && !ModuleAllowed(p_.allowlist, m.path)) m.sha256 = cd_detail::FileHashCached(m.path);
            found = CheckInjectedModules(mods, p_.allowlist, pack);
        } else if (p_.execPrivate && due(nExec_, cfg_.execEvery)) {
            found = CheckExecPrivate(p_.execPrivate(), pack);
        } else if (p_.threadStarts && p_.moduleRanges && due(nThreads_, cfg_.threadsEvery)) {
            found = CheckThreads(p_.threadStarts(), p_.moduleRanges(), pack);
        } else if (files_.Active() && due(nFiles_, cfg_.filesEvery)) {
            found = files_.Step(pack);
        } else if (p_.drivers && due(nDrivers_, cfg_.driversEvery)) {
            found = CheckDrivers(p_.drivers(), pack);
        }
        std::vector<Signal> fresh;
        for (const Signal& s : found)
            if (seen_.insert(s.rule + "|" + s.evidence).second && seen_.size() < 4096) fresh.push_back(s);
        for (const Signal& s : fresh) all_.push_back(s);
        if (all_.size() > 256) all_.erase(all_.begin(), all_.begin() + (std::ptrdiff_t)(all_.size() - 256));
        return fresh;
    }
    const std::vector<Signal>& All() const { return all_; }
    // Which detectors this platform can run (for the log and the docs' "what ran" line).
    std::string Available() const {
        std::string s;
        auto add = [&](bool on, const char* n) { if (on) s += (s.empty() ? "" : ",") + std::string(n); };
        add((bool)p_.handleHolders, "handles"); add((bool)p_.tracer, "tracer"); add((bool)p_.codeRegions, "code");
        add((bool)p_.modules, "modules"); add((bool)p_.execPrivate, "exec_private");
        add(p_.threadStarts && p_.moduleRanges, "threads"); add(files_.Active(), "files"); add((bool)p_.drivers, "drivers");
        return s;
    }

private:
    ClientProbes p_;
    Config cfg_;
    CodeIntegrity code_;
    FileRecheck files_;
    double nHandles_ = 0, nCode_ = 0, nMods_ = 0, nExec_ = 0, nThreads_ = 0, nFiles_ = 0, nDrivers_ = 0;
    std::set<std::string> seen_;
    std::vector<Signal> all_;
};

} // namespace okayac
