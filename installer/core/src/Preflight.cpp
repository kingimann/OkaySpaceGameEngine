// OkayInstaller core: checks before an install (Preflight.hpp). Our own code on std::filesystem::space; the nearest
// existing folder is okayproj::NearestExisting (shared/ProjectCreate.hpp).
#include "okayinstall/Preflight.hpp"

#include <system_error>

#include "ProjectCreate.hpp"   // okayproj::NearestExisting

namespace okayinstall {

bool FreeSpace(const fs::path& path, std::uint64_t& freeBytes) {
    std::error_code ec;
    const fs::path at = okayproj::NearestExisting(path);
    if (at.empty()) return false;
    const fs::space_info s = fs::space(at, ec);
    if (ec) return false;
    freeBytes = s.available;
    return true;
}

namespace {
void Add(PreflightReport& r, Severity s, std::string what) {
    if (s == Severity::Block) r.ok = false;
    r.findings.push_back({s, std::move(what)});
}
bool VersionBelow(const SystemFacts& f, const Requirements& q) {
    if (f.osMajor != q.minMajor) return f.osMajor < q.minMajor;
    if (f.osMinor != q.minMinor) return f.osMinor < q.minMinor;
    return f.osBuild < q.minBuild;
}
}  // namespace

PreflightReport Preflight(const Requirements& req, const SystemFacts& facts, const fs::path& target,
                          std::uint64_t bytesToWrite, const FreeSpaceFn& freeSpace) {
    PreflightReport r;
    r.needBytes = bytesToWrite + req.reserveBytes;
    std::uint64_t freeBytes = 0;
    if (freeSpace && freeSpace(target, freeBytes)) {
        r.freeBytes = freeBytes;
        if (freeBytes < r.needBytes)
            Add(r, Severity::Block, "Not enough free space: the install needs " + SizeText(bytesToWrite) + " plus " +
                                        SizeText(req.reserveBytes) + " to spare, and the drive has " + SizeText(freeBytes) + " free.");
    } else {
        Add(r, Severity::Warn, "Could not check the free space on the target drive.");
    }

    if (!req.osFamily.empty()) {
        if (facts.osFamily.empty()) Add(r, Severity::Warn, "Could not check the operating system.");
        else if (facts.osFamily != req.osFamily)
            Add(r, Severity::Block, "This is made for " + req.osFamily + "; this computer runs " + facts.osFamily + ".");
        else if ((req.minMajor || req.minMinor || req.minBuild) && facts.osMajor == 0)
            Add(r, Severity::Warn, "Could not check the operating system version.");
        else if ((req.minMajor || req.minMinor || req.minBuild) && VersionBelow(facts, req))
            Add(r, Severity::Block, "The operating system is too old: version " + std::to_string(req.minMajor) + "." +
                                        std::to_string(req.minMinor) + "." + std::to_string(req.minBuild) + " or newer is needed" +
                                        (facts.osName.empty() ? std::string(".") : ", this is " + facts.osName + "."));
    }
    if (req.needs64) {
        if (!facts.os64Known) Add(r, Severity::Warn, "Could not check whether the operating system is 64-bit.");
        else if (!facts.os64) Add(r, Severity::Block, "A 64-bit operating system is needed.");
    }
    if (req.minRamBytes) {
        if (!facts.ramBytes) Add(r, Severity::Warn, "Could not check the memory.");
        else if (facts.ramBytes < req.minRamBytes)
            Add(r, Severity::Block, "Not enough memory: " + SizeText(req.minRamBytes) + " is needed, this computer has " +
                                        SizeText(facts.ramBytes) + ".");
    }
    if (req.minLogicalCpus) {
        if (!facts.logicalCpus) Add(r, Severity::Warn, "Could not check the processor.");
        else if (facts.logicalCpus < req.minLogicalCpus)
            Add(r, Severity::Block, "The processor has " + std::to_string(facts.logicalCpus) + " threads; " +
                                        std::to_string(req.minLogicalCpus) + " are needed.");
    }
    return r;
}

}  // namespace okayinstall
