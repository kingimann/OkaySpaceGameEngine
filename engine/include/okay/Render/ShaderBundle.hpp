#pragma once
// Pre-compiled shader bundle (pure logic, no Direct3D, no threads). Written from Microsoft's documentation of fxc.exe
// (`/T profile /E entry /Fo file`), the C++ standard, and the FNV-1a hash description (public algorithm).
//
// Why: a Universal Windows Platform app may not call D3DCompile at run time. The Xbox UWP build therefore compiles every
// entry point of the Direct3D 11 HLSL (D3D11Hlsl.hpp) to a .cso file at BUILD time (scripts/xbox-compile-shaders.ps1 with fxc.exe)
// and writes `shaders.manifest` next to them. At run time D3D11Renderer (when OKAY_XBOX_UWP is defined) reads the files through this
// header. The desktop build keeps what D3DCompile made in the same layout (CompileCache, at the end of this file).
//
// Manifest text format (one record per line, '#' starts a comment line):
//   okay-shaders 1
//   source <16 hex digits>        FNV-1a 64 of the HLSL text the .cso files were built from
//   <entry> <profile> <file> <size> <16 hex digits>   FNV-1a 64 of the .cso bytes
// UNVERIFIED on Windows: the .cso files have never been produced here (no fxc.exe on Linux); the logic below is tested on Linux.
//
// The RHI's shaders (round 4: the post chain, bloom, particles, the pixel blit) are in the same bundle. Each RHI program is two
// HLSL stages (VSMain / PSMain with the RHI's kHlslPrelude in front) made by the OkayShader compiler or written in the pass's
// file, so they cannot share the renderer's one text: each stage is its own small HLSL file, compiled by fxc on its own, and its
// bundle entry is named by the FNV-1a 64 of its whole text (RhiStageEntry: "rhi_vs_<hex>" / "rhi_ps_<hex>"). The RHI's Direct3D 11
// device computes the same name from the text it would compile and takes the bytecode from the bundle (OKAY_XBOX_UWP). The stage
// texts are one generated file, platform/xbox_uwp/shaders/rhi_stages.txt (format: WriteRhiStages), which scripts/xbox-compile-shaders.ps1
// hands to okay-shaders; the `rhi` test fails when it differs from what the engine's code makes now (rhi::BundleStagesText) and
// rewrites it with OKAY_RHI_STAGES_WRITE=1. The manifest's source hash covers the renderer's text AND that file (BundleIdentity).
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <string>
#include <vector>
#include <utility>
#include "okay/Core/StringUtil.hpp"   // str::SplitTrimmed

namespace okay { namespace shaderbundle {

// Every entry point D3D11Renderer compiles (8 entry points; the post chain is rhi::PostChain's since round 4) plus the 2 overlay shaders of the Xbox build, in the order Init() asks for them.
// `required` entries make the renderer fail to start when missing; the others only switch a feature off (as on desktop).
struct EntryReq { const char* entry; const char* profile; bool required; };
inline const std::vector<EntryReq>& Entries() {
    static const std::vector<EntryReq> k = {
        {"VSMain", "vs_4_0", true},      {"PSMain", "ps_4_0", true},
        {"VSDepth", "vs_4_0", false},    {"VSSkin", "vs_4_0", false},   {"VSDepthSkin", "vs_4_0", false},
        {"VSQuad", "vs_4_0", false},     {"PSSky", "ps_4_0", false},    {"PSAoDepth", "ps_4_0", false},
        {"VSOverlay", "vs_4_0", false}, {"PSOverlay", "ps_4_0", false},   // the Xbox UI overlay (D3D11OverlayHlsl.hpp); not used by the desktop renderer
    };
    return k;
}

inline std::uint64_t Fnv1a64(const void* data, std::size_t n) {
    const unsigned char* p = static_cast<const unsigned char*>(data);
    std::uint64_t h = 14695981039346656037ull;
    for (std::size_t i = 0; i < n; ++i) { h ^= p[i]; h *= 1099511628211ull; }
    return h;
}
inline std::string Hex64(std::uint64_t v) {
    char b[17]; std::snprintf(b, sizeof(b), "%016llx", (unsigned long long)v); return b;
}
inline bool ParseHex64(const std::string& s, std::uint64_t& out) {
    if (s.size() != 16) return false;
    std::uint64_t v = 0;
    for (char c : s) {
        int d = (c >= '0' && c <= '9') ? c - '0' : (c >= 'a' && c <= 'f') ? c - 'a' + 10 : (c >= 'A' && c <= 'F') ? c - 'A' + 10 : -1;
        if (d < 0) return false;
        v = (v << 4) | (std::uint64_t)d;
    }
    out = v; return true;
}

// File name of an entry's bytecode. Only letters, digits and '_' are accepted in an entry name (no path tricks).
inline bool ValidEntryName(const std::string& e) {
    if (e.empty() || e.size() > 48) return false;
    for (char c : e) if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_')) return false;
    return true;
}
inline std::string FileNameFor(const std::string& entry) { return "okay3d_" + entry + ".cso"; }

// ---- RHI stages (see the top of this file) ----
struct RhiStage {
    std::string entry;      ///< bundle entry: RhiStageEntry(text, vertex)
    std::string profile;    ///< vs_4_0 / ps_4_0
    std::string fxcEntry;   ///< the entry point inside the text: VSMain / PSMain
    std::string name;       ///< the program it belongs to (first one, when stages are shared), for people reading the file
    std::string text;       ///< the whole HLSL the stage is compiled from (kHlslPrelude + the stage)
};
/// The bundle entry of one RHI stage: its kind and the FNV-1a 64 of its whole text.
inline std::string RhiStageEntry(const std::string& text, bool vertex) {
    return std::string(vertex ? "rhi_vs_" : "rhi_ps_") + Hex64(Fnv1a64(text.data(), text.size()));
}
/// What the manifest's source hash covers: the renderer's HLSL, then the RHI stages file (none: the renderer's text alone).
inline std::string BundleIdentity(const std::string& rendererHlsl, const std::string& rhiStagesText) {
    return rhiStagesText.empty() ? rendererHlsl : rendererHlsl + "\n" + rhiStagesText;
}
/// The RHI stages file: a header, then per stage one line "stage <entry> <profile> <fxcEntry> <bytes> <name>" (the name one word) and exactly
/// <bytes> bytes of HLSL and a newline. Byte counts, not markers, so any HLSL text survives.
inline std::string WriteRhiStages(const std::vector<RhiStage>& stages) {
    std::string o = "# RHI shader stages for the Xbox shader bundle: generated by tests/test_rhi.cpp (OKAY_RHI_STAGES_WRITE=1), do not edit.\n"
                    "# Read by okay-shaders (platform/xbox_uwp/tool) through scripts/xbox-compile-shaders.ps1. Format: ShaderBundle.hpp.\n"
                    "okay-rhi-stages 1\n";
    for (const RhiStage& st : stages)
        o += "stage " + st.entry + " " + st.profile + " " + st.fxcEntry + " " + std::to_string((unsigned long long)st.text.size()) + " " +
             st.name + "\n" + st.text + "\n";
    return o;
}
/// Parse WriteRhiStages' text. False (and `err`) on anything malformed; never reads past the end; at most 4096 stages of 1 MB.
inline bool ParseRhiStages(const std::string& in, std::vector<RhiStage>& out, std::string* err = nullptr) {
    auto fail = [&](const std::string& m) { if (err) *err = m; out.clear(); return false; };
    out.clear();
    std::size_t pos = 0; bool header = false;
    while (pos < in.size()) {
        const std::size_t e = in.find('\n', pos);
        if (e == std::string::npos) return fail("a line without its newline");
        const std::string l = in.substr(pos, e - pos);
        pos = e + 1;
        if (l.empty() || l[0] == '#') continue;
        if (!header) { if (l != "okay-rhi-stages 1") return fail("not an okay-rhi-stages 1 file"); header = true; continue; }
        const std::vector<std::string> t = str::SplitTrimmed(l, ' ');   // stage, entry, profile, fxc entry, bytes, name (one word)
        if (t.size() < 5 || t.size() > 6 || t[0] != "stage") return fail("expected a stage line");
        RhiStage st; st.entry = t[1]; st.profile = t[2]; st.fxcEntry = t[3]; st.name = t.size() > 5 ? t[5] : std::string();
        if (!ValidEntryName(st.entry) || (st.profile != "vs_4_0" && st.profile != "ps_4_0") || (st.fxcEntry != "VSMain" && st.fxcEntry != "PSMain"))
            return fail("bad stage line: " + l);
        char* endp = nullptr;
        const unsigned long long n = std::strtoull(t[4].c_str(), &endp, 10);
        if (t[4].empty() || *endp != 0 || n == 0 || n > (1ull << 20)) return fail("bad stage size: " + t[4]);
        if (n > in.size() - pos || in.size() - pos - n < 1 || in[pos + n] != '\n') return fail("stage " + st.entry + " runs past the end");
        st.text = in.substr(pos, (std::size_t)n);
        pos += (std::size_t)n + 1;
        if (RhiStageEntry(st.text, st.profile == "vs_4_0") != st.entry) return fail("stage " + st.entry + ": the name is not its text's hash");
        if (out.size() >= 4096) return fail("too many stages");
        out.push_back(std::move(st));
    }
    if (!header) return fail("empty file");
    return true;
}

struct Record { std::string entry, profile, file; std::uint64_t size = 0, hash = 0; };
struct Manifest { std::uint64_t sourceHash = 0; bool hasSource = false; std::vector<Record> records;
    const Record* Find(const std::string& entry) const { for (const Record& r : records) if (r.entry == entry) return &r; return nullptr; } };

inline std::string WriteManifest(const Manifest& m) {
    std::string o = "okay-shaders 1\nsource " + Hex64(m.sourceHash) + "\n";
    for (const Record& r : m.records)
        o += r.entry + " " + r.profile + " " + r.file + " " + std::to_string((unsigned long long)r.size) + " " + Hex64(r.hash) + "\n";
    return o;
}

// Parse and validate. Returns false with `err` set on any problem; never reads outside the text.
inline bool ParseManifest(const std::string& text, Manifest& out, std::string* err = nullptr) {
    auto fail = [&](const std::string& m) { if (err) *err = m; return false; };
    out = Manifest();
    std::size_t pos = 0; int line = 0; bool header = false;
    while (pos <= text.size()) {
        std::size_t e = text.find('\n', pos); if (e == std::string::npos) e = text.size();
        std::string l = text.substr(pos, e - pos); pos = e + 1; ++line;
        while (!l.empty() && (l.back() == '\r' || l.back() == ' ' || l.back() == '\t')) l.pop_back();
        if (l.empty() || l[0] == '#') { if (pos > text.size()) break; continue; }
        const std::vector<std::string> t = str::SplitTrimmed(l, ' ');
        if (!header) { if (t.size() != 2 || t[0] != "okay-shaders" || t[1] != "1") return fail("line " + std::to_string(line) + ": not an okay-shaders version 1 manifest"); header = true; continue; }
        if (t[0] == "source") { if (t.size() != 2 || !ParseHex64(t[1], out.sourceHash)) return fail("line " + std::to_string(line) + ": bad source hash"); out.hasSource = true; continue; }
        if (t.size() != 5) return fail("line " + std::to_string(line) + ": expected 5 fields");
        Record r; r.entry = t[0]; r.profile = t[1]; r.file = t[2];
        if (!ValidEntryName(r.entry)) return fail("line " + std::to_string(line) + ": bad entry name");
        if (r.file != FileNameFor(r.entry)) return fail("line " + std::to_string(line) + ": file name must be " + FileNameFor(r.entry));
        char* endp = nullptr; unsigned long long sz = std::strtoull(t[3].c_str(), &endp, 10);
        if (t[3].empty() || *endp != 0 || sz == 0 || sz > (64ull << 20)) return fail("line " + std::to_string(line) + ": bad size");
        r.size = sz;
        if (!ParseHex64(t[4], r.hash)) return fail("line " + std::to_string(line) + ": bad hash");
        if (out.Find(r.entry)) return fail("line " + std::to_string(line) + ": duplicate entry " + r.entry);
        out.records.push_back(r);
        if (pos > text.size()) break;
    }
    if (!header) return fail("empty manifest");
    if (!out.hasSource) return fail("no source line");
    return true;
}

// Compare a manifest with the table of entries the renderer needs. Returns the list of problems (empty = fine).
// Missing optional entries are warnings (returned in `warnings`), missing required ones or a wrong profile are errors.
inline std::vector<std::string> CheckCoverage(const Manifest& m, std::vector<std::string>* warnings = nullptr) {
    std::vector<std::string> errs;
    for (const EntryReq& q : Entries()) {
        const Record* r = m.Find(q.entry);
        if (!r) { if (q.required) errs.push_back(std::string("required shader missing: ") + q.entry); else if (warnings) warnings->push_back(std::string("optional shader missing: ") + q.entry); continue; }
        if (r->profile != q.profile) errs.push_back(std::string("wrong profile for ") + q.entry + ": " + r->profile + ", expected " + q.profile);
    }
    return errs;
}

// The loaded bundle: entry name -> bytecode. `readFile(name, bytes)` reads one file from the shader folder (the caller decides how:
// std::ifstream inside the package folder on UWP, a map in tests).
class Bundle {
public:
    using ReadFn = std::function<bool(const std::string& name, std::vector<unsigned char>& bytes)>;
    // sourceText: the HLSL the program was built from now; when given, a manifest built from a different text is refused (stale bytecode
    // paired with a changed constant-buffer layout would draw garbage or crash the driver).
    bool Load(const ReadFn& readFile, const char* sourceText, std::string* err = nullptr) {
        auto fail = [&](const std::string& m) { if (err) *err = m; code_.clear(); return false; };
        code_.clear(); warnings_.clear();
        std::vector<unsigned char> mb;
        if (!readFile("shaders.manifest", mb)) return fail("shaders.manifest not found (run scripts/xbox-compile-shaders.ps1)");
        Manifest m; std::string pe;
        if (!ParseManifest(std::string(mb.begin(), mb.end()), m, &pe)) return fail("shaders.manifest: " + pe);
        if (sourceText && Hex64(Fnv1a64(sourceText, std::strlen(sourceText))) != Hex64(m.sourceHash))
            return fail("shaders.manifest was built from a different HLSL text than this program (rebuild the shaders)");
        std::vector<std::string> errs = CheckCoverage(m, &warnings_);
        if (!errs.empty()) return fail(errs[0]);
        for (const Record& r : m.records) {
            std::vector<unsigned char> b;
            if (!readFile(r.file, b)) { if (isRequired(r.entry)) return fail("cannot read " + r.file); warnings_.push_back("cannot read " + r.file); continue; }
            if (b.size() != r.size || Fnv1a64(b.data(), b.size()) != r.hash) { if (isRequired(r.entry)) return fail(r.file + " does not match the manifest (size or hash)"); warnings_.push_back(r.file + " does not match the manifest"); continue; }
            if (b.size() < 4 || std::memcmp(b.data(), "DXBC", 4) != 0) { if (isRequired(r.entry)) return fail(r.file + " is not DXBC bytecode"); warnings_.push_back(r.file + " is not DXBC bytecode"); continue; }
            code_[r.entry] = std::move(b);
        }
        return true;
    }
    const std::vector<unsigned char>* Find(const std::string& entry) const { auto it = code_.find(entry); return it == code_.end() ? nullptr : &it->second; }
    const std::vector<std::string>& Warnings() const { return warnings_; }
    std::size_t Count() const { return code_.size(); }
private:
    static bool isRequired(const std::string& e) { for (const EntryReq& q : Entries()) if (e == q.entry) return q.required; return false; }
    std::map<std::string, std::vector<unsigned char>> code_;
    std::vector<std::string> warnings_;
};

// Build time: make the manifest from the .cso files fxc wrote. `readFile` reads one file of the folder. Missing optional entries become
// warnings; a missing required one, an empty file or a file that is not DXBC is an error (so a failed fxc run cannot ship).
// `rhi`: the RHI stages (optional entries: a stage fxc could not compile only switches that RHI program off).
inline bool BuildManifest(const Bundle::ReadFn& readFile, const char* sourceText, Manifest& out, std::vector<std::string>& warnings, std::string* err = nullptr,
                          const std::vector<RhiStage>* rhi = nullptr) {
    out = Manifest(); out.hasSource = true; out.sourceHash = Fnv1a64(sourceText, std::strlen(sourceText));
    // One entry's .cso into the manifest. A missing file: an error when required, else a warning (`what` names it).
    auto add = [&](const std::string& entry, const std::string& profile, bool required, const std::string& what) {
        std::vector<unsigned char> b;
        const std::string file = FileNameFor(entry);
        if (!readFile(file, b) || b.empty()) {
            if (required) { if (err) *err = "required shader " + file + " is missing or empty"; return false; }
            warnings.push_back(what + " " + file + " is missing"); return true;
        }
        if (b.size() < 4 || std::memcmp(b.data(), "DXBC", 4) != 0) { if (err) *err = file + " is not DXBC bytecode"; return false; }
        Record r; r.entry = entry; r.profile = profile; r.file = file; r.size = b.size(); r.hash = Fnv1a64(b.data(), b.size());
        out.records.push_back(r);
        return true;
    };
    for (const EntryReq& q : Entries())
        if (!add(q.entry, q.profile, q.required, "optional shader")) return false;
    if (rhi)
        for (const RhiStage& st : *rhi)   // a stage two programs share is listed once
            if (!out.Find(st.entry) && !add(st.entry, st.profile, false, "RHI shader (" + st.name + ")")) return false;
    return true;
}

// Desktop run-time cache (D3D11Renderer::SetShaderCacheDir): the desktop build compiles its HLSL with D3DCompile when it starts, one
// call per entry point over the whole renderer text, and the owner's okay_editor_perf.log (2026-11-25) shows the first 3D frame at 7-9 s.
// The bytes D3DCompile made are kept in a folder in the same layout as the Xbox bundle (shaders.manifest + okay3d_<entry>.cso, checked
// by Bundle::Load above: the source text's hash, sizes, hashes, DXBC magic), so the next start compiles nothing until the HLSL changes.
// No Direct3D here: `compile` is D3DCompile on Windows and a stand-in in tests. UNVERIFIED on Windows (no D3D on the Linux machine).
class CompileCache {
public:
    using WriteFn = std::function<bool(const std::string& name, const std::vector<unsigned char>& bytes)>;
    using CompileFn = std::function<bool(const char* entry, const char* profile, std::vector<unsigned char>& bytes)>;
    /// `read` / `write` reach one file of the cache folder (either may fail: the cache then only saves nothing). A folder made from a
    /// different HLSL text, a damaged file or no folder at all simply means everything is compiled again (and stored).
    void Open(Bundle::ReadFn read, WriteFn write, const char* sourceText) {
        read_ = std::move(read); write_ = std::move(write); source_ = sourceText ? sourceText : "";
        std::string err;
        if (read_) bundle_.Load(read_, source_.c_str(), &err);   // failing is normal: the first start, or a changed HLSL text
    }
    /// The bytecode of `entry`: from the cache, else compiled now and stored. Null when it does not compile. Valid for this cache's life.
    const std::vector<unsigned char>* Get(const char* entry, const char* profile, const CompileFn& compile) {
        if (const std::vector<unsigned char>* b = bundle_.Find(entry)) { ++hits_; return b; }
        auto it = made_.find(entry);
        if (it != made_.end()) return &it->second;
        std::vector<unsigned char> bytes;
        if (!compile || !compile(entry, profile, bytes) || bytes.empty()) return nullptr;
        ++compiled_;
        const std::vector<unsigned char>& kept = made_[entry] = std::move(bytes);
        Store(entry, profile, kept);
        return &kept;
    }
    int Compiled() const { return compiled_; }   ///< entries compiled by this process
    int Hits() const { return hits_; }           ///< entries taken from the folder

private:
    void Store(const char* entry, const char* profile, const std::vector<unsigned char>& bytes) {
        bool listed = false;   // only the entries the bundle lists have a place in the manifest
        for (const EntryReq& q : Entries()) if (std::strcmp(q.entry, entry) == 0 && std::strcmp(q.profile, profile) == 0) listed = true;
        if (!listed || !write_ || !read_ || bytes.size() < 4 || std::memcmp(bytes.data(), "DXBC", 4) != 0) return;
        if (!write_(FileNameFor(entry), bytes)) return;
        Manifest m; std::vector<std::string> warnings; std::string err;
        if (!BuildManifest(read_, source_.c_str(), m, warnings, &err)) return;   // the required entries are not all there yet
        const std::string text = WriteManifest(m);
        write_("shaders.manifest", std::vector<unsigned char>(text.begin(), text.end()));
    }
    Bundle::ReadFn read_;
    WriteFn write_;
    std::string source_;
    Bundle bundle_;
    std::map<std::string, std::vector<unsigned char>> made_;
    int compiled_ = 0, hits_ = 0;
};

// ---- One folder on disk as the caches' read / write functions -----------------------------------------------------------------------
// `utf8Dir` is the folder (UTF-8). A write goes to "<name>.tmp" first and is renamed into place, so another editor reading the same
// folder never sees half a file; any failure is "not kept" (the caller compiles again next time).
inline Bundle::ReadFn FolderReader(const std::string& utf8Dir) {
    const std::filesystem::path dir = std::filesystem::u8path(utf8Dir);
    return [dir](const std::string& name, std::vector<unsigned char>& out) {
        std::ifstream in(dir / name, std::ios::binary);
        if (!in) return false;
        out.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
        return true;
    };
}
inline CompileCache::WriteFn FolderWriter(const std::string& utf8Dir) {
    const std::filesystem::path dir = std::filesystem::u8path(utf8Dir);
    return [dir](const std::string& name, const std::vector<unsigned char>& bytes) {
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        const std::filesystem::path tmp = dir / (name + ".tmp");
        {
            std::ofstream o(tmp, std::ios::binary | std::ios::trunc);
            if (!o) return false;
            o.write(reinterpret_cast<const char*>(bytes.data()), (std::streamsize)bytes.size());
            if (!o) return false;
        }
        std::filesystem::rename(tmp, dir / name, ec);
        if (ec) { std::filesystem::remove(tmp, ec); return false; }
        return true;
    };
}

// ---- Bytecode by text (TextCache) ---------------------------------------------------------------------------------------------------
// OkayRenderer's programs (okr::CompileHlsl: lit, shadow, their SKINNED and INSTANCED variants, the frame passes) and the RHI's stages
// (rhi::d3d::CompileStage) are HLSL that our own code writes at run time, so they are not in the renderer's one text above. The owner's
// okay_hang.txt (test build 2.904.0.925, Windows): the editor's main thread sat in D3DCompile on its first frame for over 5 seconds, at
// every start, and the editor's "not responding" question came up. TextCache keeps each compile's bytecode in one file named by the
// hash of everything D3DCompile is given (the HLSL text, its source name, the entry point, the profile and the flags): the same text is
// compiled once per machine, and a changed text is another file, so a stale entry can never be used.
// File: "OKHB", version 1 (u32), key (u64), byte count (u64), FNV-1a 64 of the bytes (u64), the bytes (all little-endian). A file whose
// header, key, size or hash does not match, or whose bytes are not DXBC, is a miss: compiled again and written over.
// D3DCompile itself is not in this header (tests pass a stand-in). UNVERIFIED on Windows: the real D3DCompile path has not run here.
class TextCache {
public:
    using CompileFn = std::function<bool(std::vector<unsigned char>& bytes, std::string& error)>;
    static constexpr std::uint32_t kVersion = 1;
    static constexpr std::size_t kHeader = 32;

    TextCache() = default;   // no folder: every Get compiles (and nothing is kept)
    TextCache(Bundle::ReadFn read, CompileCache::WriteFn write) : read_(std::move(read)), write_(std::move(write)) {}

    static std::uint64_t Key(const std::string& text, const char* sourceName, const char* entry, const char* profile, unsigned flags) {
        // Every field ends with a NUL, so "ab" + "c" is never "a" + "bc"; the text comes last. Hashed with this file's Fnv1a64.
        std::string all = "okay-hlsl-1";
        all.push_back('\0');
        for (const char* f : {sourceName, entry, profile}) { all += f ? f : ""; all.push_back('\0'); }
        all += std::to_string(flags);
        all.push_back('\0');
        all += text;
        return Fnv1a64(all.data(), all.size());
    }
    static std::string FileName(std::uint64_t key) { return "hlsl_" + Hex64(key) + ".dxbc"; }
    static bool IsDxbc(const std::vector<unsigned char>& b) { return b.size() >= 4 && std::memcmp(b.data(), "DXBC", 4) == 0; }

    static std::vector<unsigned char> Encode(std::uint64_t key, const std::vector<unsigned char>& bytes) {
        std::vector<unsigned char> f;
        f.reserve(kHeader + bytes.size());
        f.insert(f.end(), {'O', 'K', 'H', 'B'});
        auto put = [&f](std::uint64_t v, int n) { for (int i = 0; i < n; ++i) f.push_back((unsigned char)(v >> (8 * i))); };
        put(kVersion, 4); put(key, 8); put(bytes.size(), 8); put(Fnv1a64(bytes.data(), bytes.size()), 8);
        f.insert(f.end(), bytes.begin(), bytes.end());
        return f;
    }
    /// The bytecode in `file` when it is a whole, undamaged entry for `key`; false otherwise (`out` is then empty).
    static bool Decode(const std::vector<unsigned char>& file, std::uint64_t key, std::vector<unsigned char>& out) {
        out.clear();
        if (file.size() < kHeader || std::memcmp(file.data(), "OKHB", 4) != 0) return false;
        auto get = [&file](std::size_t at, int n) { std::uint64_t v = 0; for (int i = 0; i < n; ++i) v |= (std::uint64_t)file[at + i] << (8 * i); return v; };
        if (get(4, 4) != kVersion || get(8, 8) != key) return false;
        const std::uint64_t size = get(16, 8);
        if (size != (std::uint64_t)(file.size() - kHeader)) return false;
        if (Fnv1a64(file.data() + kHeader, (std::size_t)size) != get(24, 8)) return false;
        std::vector<unsigned char> b(file.begin() + (std::ptrdiff_t)kHeader, file.end());
        if (!IsDxbc(b)) return false;
        out = std::move(b);
        return true;
    }

    /// The bytecode for this text: from the folder when an entry for exactly these inputs is there, else `compile` (D3DCompile) and kept.
    /// False with `error` set when it does not compile (nothing is kept then).
    bool Get(const std::string& text, const char* sourceName, const char* entry, const char* profile, unsigned flags,
             const CompileFn& compile, std::vector<unsigned char>& out, std::string& error) {
        out.clear();
        const std::uint64_t key = Key(text, sourceName, entry, profile, flags);
        const std::string name = FileName(key);
        std::vector<unsigned char> file;
        if (read_ && read_(name, file)) {
            if (Decode(file, key, out)) { ++hits_; return true; }
            ++rejected_;
        }
        if (!compile || !compile(out, error) || out.empty()) { out.clear(); return false; }
        ++compiled_;
        if (write_ && IsDxbc(out)) write_(name, Encode(key, out));
        return true;
    }
    int Hits() const { return hits_; }             ///< taken from the folder
    int Compiled() const { return compiled_; }     ///< compiled by this process
    int Rejected() const { return rejected_; }     ///< a file was there but damaged or not this text's (compiled again)
    bool HasFolder() const { return static_cast<bool>(read_); }

private:
    Bundle::ReadFn read_;
    CompileCache::WriteFn write_;
    int hits_ = 0, compiled_ = 0, rejected_ = 0;
};

/// The one TextCache of the process (okr::CompileHlsl and rhi::d3d::CompileStage go through it). No folder until SetTextCacheDir.
inline TextCache& SharedTextCache() { static TextCache c; return c; }
/// Keep compiled bytecode in `utf8Dir` from now on (the editor: its per-user settings folder). Empty: keep nothing. Set it once at
/// start, before the first compile, from the thread that compiles (the cache takes no lock).
inline void SetTextCacheDir(const std::string& utf8Dir) {
    SharedTextCache() = utf8Dir.empty() ? TextCache() : TextCache(FolderReader(utf8Dir), FolderWriter(utf8Dir));
}

}} // namespace okay::shaderbundle
