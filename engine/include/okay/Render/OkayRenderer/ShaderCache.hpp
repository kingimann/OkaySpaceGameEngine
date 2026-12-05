#pragma once
// ---------------------------------------------------------------------------
// OkayRenderer shader cache and hot reload.
//
// ShaderCache keeps compiled programs on disk, one file per program and target, named by a key: the engine string hash (FNV-1a 64) of
// the compiler version, the target, the defines (sorted) and the program and surface texts. Same inputs, same file; any
// change to the text, a define or the compiler version is a new key, so a stale entry is never used. A project keeps
// its cache in <project>/ShaderCache (kProjectShaderCacheFolder); an exported game carries that folder read-only, so it
// needs no compiler at all for the programs that were precompiled (Precompile), which matters for Direct3D: its
// bytecode can only be made on Windows. An entry also holds the program's properties and textures (ProgramInfo), so a
// hit needs no compile. Every entry ends with a hash of its bytes and both shader containers are read back before an
// entry is used: a damaged file is a miss, never a crash.
//
// ShaderLibrary is the hot-reload side: it loads programs by file (through the cache), notices when a program or its
// surface file changes on disk (Poll), compiles it again and hands the new binaries to OnSwap, where the renderer makes
// the new bgfx program and frees the old one. An edit that does not compile keeps the last good program running and
// records the error (shown once in the log), so a half-typed edit never blanks the scene.
// Written by us; the hash is the engine's StringId::HashOf.
// ---------------------------------------------------------------------------
#include "okay/Render/OkayRenderer/ShaderCompile.hpp"

#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace okay {
namespace okr {

/// Part of every key: bump it whenever the compiler's output for the same source changes.
constexpr const char* kShaderCompilerVersion = "okayshader-bgfx-1";
/// Where a project keeps its shader cache, relative to the project folder.
constexpr const char* kProjectShaderCacheFolder = "ShaderCache";

/// A program to load: its file, an optional surface file spliced into it, and its defines.
struct ProgramRequest {
    std::string path;
    std::string surfacePath;
    std::vector<std::pair<std::string, float>> defines;
};

class ShaderCache {
public:
    /// `dir` is created on the first store (not when readOnly).
    explicit ShaderCache(std::string dir, bool readOnly = false);

    static std::uint64_t Key(const std::string& source, const oshader::ProgramOptions& options, ShaderTarget target);
    std::string PathFor(std::uint64_t key, ShaderTarget target) const;

    /// The entry for `key`, checked (its hash, both containers). False on a miss or a damaged entry.
    bool Load(std::uint64_t key, ShaderTarget target, ProgramBinaries& out) const;
    /// Write an entry (a temporary file renamed into place, so a reader never sees half a file). False when read-only or
    /// the write fails.
    bool Store(std::uint64_t key, const ProgramBinaries& b) const;
    /// A hit, or compile + store on a miss. A source that does not compile is never stored.
    ProgramBinaries Build(const std::string& source, const oshader::ProgramOptions& options, ShaderTarget target,
                          const std::string& file = std::string());

    int Hits() const { return m_hits; }
    int Misses() const { return m_misses; }
    const std::string& Dir() const { return m_dir; }
    bool ReadOnly() const { return m_readOnly; }

private:
    std::string m_dir;
    bool m_readOnly = false;
    int m_hits = 0, m_misses = 0;
};

/// Read a request's files and fill `options` (the surface text and the defines). False and `error` set when a file
/// cannot be read.
bool ReadRequest(const ProgramRequest& req, std::string& source, oshader::ProgramOptions& options, std::string& error);

/// Compile every request for every target into the cache (an export step: the game then ships the cache folder).
/// Targets this machine cannot compile (Dxbc off Windows) are skipped and named in `skipped`. Returns how many entries
/// the cache now holds for these requests; `errors` gets one line per program that did not compile.
int Precompile(ShaderCache& cache, const std::vector<ProgramRequest>& programs, const std::vector<ShaderTarget>& targets,
               std::vector<std::string>* errors = nullptr, std::vector<std::string>* skipped = nullptr);

/// The cache every BuildProgram call reads first (ShaderCompile.hpp): the player sets the game's shipped
/// <data>/ShaderCache (read-only), so the programs the exporter precompiled are never compiled again; the editor may set
/// the project's (written on a miss). Empty `dir`: none (the default).
void SetRuntimeShaderCache(const std::string& dir, bool readOnly);
ShaderCache* RuntimeShaderCache();

class ShaderLibrary {
public:
    struct Program {
        ProgramRequest request;
        ProgramBinaries binaries;      ///< the last good build (binaries.ok false only if it never compiled)
        std::uint64_t generation = 0;  ///< +1 each time new binaries arrive (0: never compiled)
        std::string error;             ///< the latest build's problem ("" when it compiled)
        std::uint64_t stamp = 0;       ///< hash of the files' texts the binaries were built from
    };
    using SwapFn = std::function<void(int id, const Program& program)>;

    explicit ShaderLibrary(ShaderTarget target, ShaderCache* cache = nullptr);

    /// Called after a program got new binaries (the first build and every successful reload).
    void OnSwap(SwapFn fn) { m_onSwap = std::move(fn); }
    /// Load (and build) a program; returns its id. The same request twice gives the same id.
    int Load(const ProgramRequest& request);
    const Program* Get(int id) const;
    int Count() const { return (int)m_programs.size(); }
    /// Look at the files (at most every `recheckMs` milliseconds; 0 = now) and rebuild the programs whose text changed.
    /// Returns how many got new binaries.
    int Poll(int recheckMs = 250);
    ShaderTarget Target() const { return m_target; }

private:
    bool Rebuild(int id, bool force);
    ShaderTarget m_target;
    ShaderCache* m_cache;
    std::vector<Program> m_programs;
    SwapFn m_onSwap;
    std::int64_t m_lastPollMs = -1;
};

} // namespace okr
} // namespace okay
