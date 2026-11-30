#pragma once
// Checks before an install starts (owner request 2026-11-30: "verify available storage, operating system
// compatibility and hardware requirements"): free space on the target's drive, the OS family and version, 64-bit,
// memory and processor threads.
//
// The machine's facts come in through SystemFacts, so the core needs no hardware code of its own. The installer
// program fills them from okay::hw (engine/include/okay/Platform/Hardware.hpp, linked without the engine through the
// okayinstall_hw target: HardwareFacts.hpp); tests fill them by hand. A fact that is not known never blocks an install;
// it is reported as "could not check". Our own design.
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "okayinstall/Common.hpp"

namespace okayinstall {

struct SystemFacts {
    std::string osFamily;              ///< "Windows", "Linux", "macOS" ("" = unknown)
    std::string osName;                ///< for messages ("Windows 11 Pro 24H2")
    int osMajor = 0, osMinor = 0, osBuild = 0;   ///< Windows 10 and 11 are 10.0.<build>; 0 = unknown
    bool os64Known = false, os64 = false;
    std::uint64_t ramBytes = 0;        ///< 0 = unknown
    int logicalCpus = 0;               ///< 0 = unknown
};

struct Requirements {
    std::string osFamily;              ///< "" = any
    int minMajor = 0, minMinor = 0, minBuild = 0;
    bool needs64 = false;
    std::uint64_t minRamBytes = 0;
    int minLogicalCpus = 0;
    std::uint64_t reserveBytes = 256ull << 20;   ///< must stay free after the install (the launcher's kSpaceReserve)
};

enum class Severity { Block, Warn };
struct Finding {
    Severity severity = Severity::Warn;
    std::string what;                  ///< one plain sentence
};

struct PreflightReport {
    bool ok = true;                    ///< no Block finding
    std::vector<Finding> findings;
    std::uint64_t needBytes = 0, freeBytes = 0;
};

/// Free bytes for `path` (or the nearest folder above it that exists). False when it cannot be read.
using FreeSpaceFn = std::function<bool(const fs::path& path, std::uint64_t& freeBytes)>;
bool FreeSpace(const fs::path& path, std::uint64_t& freeBytes);   ///< std::filesystem::space

PreflightReport Preflight(const Requirements& req, const SystemFacts& facts, const fs::path& target,
                          std::uint64_t bytesToWrite, const FreeSpaceFn& freeSpace = FreeSpace);

}  // namespace okayinstall
