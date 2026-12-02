// "Verify files" on a worker thread: see VerifyFilesJob.hpp. Written for this repository.
#include "VerifyFilesJob.hpp"

#include <fstream>
#include <sstream>

#include "OkayThreads.hpp"   // our own threads and mutexes (the launcher uses no std::thread)
#include "SelfUpdate.hpp"    // okay::selfupdate::BackupPath: where the running launcher's previous file goes (the restart cleans it up)
#include "TestBuild.hpp"
#include "LongPathForm.hpp"   // SysPath / MakeDirs: install folders over 260 characters on Windows (stage 8)
#include "VersionsNet.hpp"   // the real download (WinHTTP / our own client)
#include "okayinstall/Verify.hpp"   // RecoverFolder: a repair that was cut off is put back before anything is checked
#include "okayinstall/Transaction.hpp"   // InspectJournal / SetAsideDamagedJournal / ClearFullCheckOwed (stage 7)

namespace okayverifyjob {
namespace fs = std::filesystem;
using namespace okayverify;

Job::~Job() {
    if (mu) okay::thr::DestroyMutex(mu);
}

namespace {

void SetStep(Job& j, const std::string& s) {
    okay::thr::LockMutex(j.mu);
    j.step = s;
    okay::thr::UnlockMutex(j.mu);
}

bool ReadAll(const fs::path& p, std::string& out, std::uint64_t cap) {
    std::error_code ec;
    const auto sz = fs::file_size(okaylongpath::SysPath(p), ec);
    if (ec || sz > cap) return false;
    std::ifstream in(okaylongpath::SysPath(p), std::ios::binary);
    if (!in) return false;
    std::ostringstream ss;
    ss << in.rdbuf();
    out = ss.str();
    return true;
}

bool SamePath(const fs::path& a, const fs::path& b) {
    if (a.empty() || b.empty()) return false;
    std::error_code e1, e2;
    const fs::path ca = fs::weakly_canonical(a, e1), cb = fs::weakly_canonical(b, e2);
    return !e1 && !e2 && ca == cb;
}

fs::path TempFile(const std::string& name) {
    std::error_code ec;
    return fs::temp_directory_path(ec) / name;
}

int VerifyWorker(void* p) {
    Job& j = *static_cast<Job*>(p);
    const Request& r = j.req;
    auto cancelled = [&j] { return j.cancel.load(); };
    SetStep(j, "Reading the version list");
    const bool test = okay::testbuild::IsTestVersion(r.version);
    const okayversions::Index index = test ? okayversions::LoadDevIndex(r.sources, r.fetchText) : okayversions::LoadIndex(r.sources, r.fetchText);
    if (!index.ok || index.signatureRefused || index.fallback) {
        j.error = index.signatureRefused ? index.error
                : !index.ok ? "The version list could not be read" + (index.error.empty() ? std::string(".") : " (" + index.error + ").") +
                              " Files are only checked against the published checksums: check your connection and try again."
                            : "The release server has no checksum list for this version, so its files cannot be checked.";
        j.done = true;
        return 0;
    }
    const okayversions::Entry* entry = index.Find(r.version);
    if (!entry) {
        j.error = okay::testbuild::DisplayVersion(r.version) + " is no longer in the version list (the download server keeps only the newest "
                  "versions), so there are no published checksums to check its files against. A version from the list below can be installed instead.";
        j.done = true;
        return 0;
    }
    j.bucketPath = index.bucketPath;
    j.inBucket = entry->inBucket;
    // Only an installer the version list names (with its checksum) is offered: test builds before 2026-11-30 and older releases have none,
    // and a made-up address would be a "not found" page.
    j.installerUrl = InstallerUrl(*entry, r.sideBySide, r.sources.bucketBase, index.bucketPath);
    // The per-file list (the launcher's own install only): downloaded, then checked against the SHA-256 the signed index lists for it.
    std::string manifestText, problem;
    bool haveManifest = false;
    if (!r.sideBySide) {
        const auto it = entry->files.find(kManifestName);
        if (it != entry->files.end() && it->second.sha256.size() == 64) {
            SetStep(j, "Downloading the list of files");
            const std::string url = FileUrl(r.sources.bucketBase, index.bucketPath, r.version, kManifestName);
            const fs::path tmp = TempFile("okayspace_verify_manifest.json");
            std::error_code ec;
            fs::remove(okaylongpath::SysPath(tmp), ec);
            const okayversions::DownloadResult d = url.empty() ? okayversions::DownloadResult{okayversions::DownloadStatus::Failed, "no address"}
                                                               : okayversions::net::DownloadFile(url, tmp, okayversions::kMaxIndexBytes, {}, cancelled);
            if (d.status == okayversions::DownloadStatus::Cancelled || cancelled()) { fs::remove(okaylongpath::SysPath(tmp), ec); j.report.cancelled = true; j.done = true; return 0; }
            if (d.status != okayversions::DownloadStatus::Ok) problem = "it could not be downloaded" + (d.error.empty() ? std::string() : " (" + d.error + ")");
            else if (const std::string why = okayversions::VerifyFile(tmp, it->second.size, it->second.sha256); !why.empty())
                problem = "the downloaded list is not the published one (" + why + ")";
            else if (!ReadAll(tmp, manifestText, okayversions::kMaxIndexBytes)) problem = "it could not be read";
            else haveManifest = true;
            fs::remove(okaylongpath::SysPath(tmp), ec);
        }
    }
    // A repair that was cut off (a crash, a power cut) left its journal in <root>/.okayinstall: put back first, so the check sees whole files.
    // A journal damaged beyond reading is never guessed at: only when the person asked for it, it is set aside (renamed, kept) and every file
    // is checked below (stage 7, follow-up 13).
    if (r.setAsideJournal && okayinstall::InspectJournal(r.root).damaged) {
        SetStep(j, "Setting the damaged journal aside");
        const okayinstall::SetAsideResult sa = okayinstall::SetAsideDamagedJournal(r.root);
        if (!sa.ok) {
            j.error = "The damaged journal could not be set aside: " + sa.error + ".";
            j.done = true;
            return 0;
        }
        j.setAsideTo = okayinstall::PathText(sa.movedTo);
    }
    SetStep(j, "Finishing an earlier repair");
    const okayinstall::RecoverResult recovered = okayinstall::RecoverFolder(r.root);
    if (recovered.outcome == okayinstall::Outcome::RollbackFailed) {
        if (recovered.damaged) {
            j.damagedJournal = okayinstall::PathText(recovered.journalFile);
            j.error = "An earlier repair or install of these files was cut off, and its journal (" + j.damagedJournal + ") is damaged and cannot be "
                      "read, so nothing can be undone from it. Set it aside and check all files: the journal is kept (renamed), then every file "
                      "is checked and the wrong ones are downloaded again.";
        } else {
            j.error = "An earlier repair of these files was cut off and could not be undone (" + recovered.error + "). Reinstall this version.";
        }
        j.done = true;
        return 0;
    }
    j.expected = ChooseExpected(*entry, r.sideBySide, r.root, haveManifest ? &manifestText : nullptr, problem);
    if (j.expected.files.empty()) {
        j.error = "The version list has no checksums for the files of v" + r.version + ", so they cannot be checked.";
        j.done = true;
        return 0;
    }
    ScanIO io;
    io.cancelled = cancelled;
    io.progress = [&j](const ScanProgress& pr) {
        j.index = (int)pr.index + 1;
        j.count = (int)pr.count;
        j.doneBytes = pr.doneBytes;
        j.totalBytes = pr.totalBytes;
        SetStep(j, "Checking " + pr.path);
    };
    j.report = Scan(r.root, j.expected, io);
    // Every file was right after a damaged journal was set aside: the full check it owed is done (only a complete list counts).
    if (!j.report.cancelled && j.report.bad.empty() && (j.expected.full || r.sideBySide)) okayinstall::ClearFullCheckOwed(r.root);
    j.done = true;
    return 0;
}

int RepairWorker(void* p) {
    Job& j = *static_cast<Job*>(p);
    const Request& r = j.req;
    auto cancelled = [&j] { return j.cancel.load(); };
    // The release zip is fetched at most once, and only when a file without a download of its own is bad.
    const fs::path zipFile = TempFile("okayspace_verify_release.zip");
    std::string zipBytes, zipError;
    bool zipTried = false;
    RepairIO io;
    io.cancelled = cancelled;
    // The bar covers every file of the repair (bytes of the files before this one, plus this one so far), not one file at a time.
    std::uint64_t allBytes = 0;
    for (const FileCheck& b : j.report.bad) if (b.index < j.expected.files.size()) allBytes += j.expected.files[b.index].size;
    std::uint64_t before = 0, current = 0;
    j.totalBytes = allBytes;
    io.progress = [&j, &before, &current](const RepairProgress& pr) {
        if ((int)pr.index + 1 != j.index.load()) { before += current; current = pr.fileTotal; }
        j.index = (int)pr.index + 1;
        j.count = (int)pr.count;
        j.doneBytes = before;
        SetStep(j, "Downloading " + pr.path);
    };
    io.fetch = [&](const ExpectedFile& f, const fs::path& dest, std::string& err) -> bool {
        if (!j.inBucket) { err = "this version can no longer be downloaded from the release server"; return false; }
        auto onBytes = [&j, &before](std::uint64_t n) { j.doneBytes = before + n; };
        if (!f.source.empty()) {
            const std::string url = FileUrl(r.sources.bucketBase, j.bucketPath, r.version, f.source);
            if (url.empty()) { err = "there is no release server address in this build"; return false; }
            const okayversions::DownloadResult d = okayversions::net::DownloadFile(url, dest, f.size, onBytes, cancelled);
            if (d.status == okayversions::DownloadStatus::Ok) return true;
            err = d.status == okayversions::DownloadStatus::DiskFull ? "the disk is full" : d.error;
            return false;
        }
        if (j.expected.package.empty()) { err = "this version has no release zip to take it from: reinstall it"; return false; }
        if (!zipTried) {
            zipTried = true;
            SetStep(j, "Downloading the release zip (" + j.expected.package + ")");
            const std::string url = FileUrl(r.sources.bucketBase, j.bucketPath, r.version, j.expected.package);
            std::error_code ec;
            fs::remove(okaylongpath::SysPath(zipFile), ec);
            const okayversions::DownloadResult d = url.empty() ? okayversions::DownloadResult{okayversions::DownloadStatus::Failed, "no address"}
                                                               : okayversions::net::DownloadFile(url, zipFile, 1024ull * okayversions::kMiB, onBytes, cancelled);
            if (d.status != okayversions::DownloadStatus::Ok) zipError = "the release zip could not be downloaded" + (d.error.empty() ? std::string() : " (" + d.error + ")");
            else if (!ReadAll(zipFile, zipBytes, 1024ull * okayversions::kMiB)) zipError = "the release zip could not be read";
            fs::remove(okaylongpath::SysPath(zipFile), ec);
        }
        if (!zipError.empty()) { err = zipError; return false; }
        std::string bytes;
        if (!ExtractFromZip(zipBytes, j.expected.packageRoot + f.path, bytes, err)) return false;
        std::ofstream out(okaylongpath::SysPath(dest), std::ios::binary | std::ios::trunc);
        out.write(bytes.data(), (std::streamsize)bytes.size());
        out.flush();
        if (!out) { err = "it could not be written (is the disk full?)"; return false; }
        return true;
    };
    const bool editorBusy = r.editorBusy;
    io.inUse = [editorBusy](const ExpectedFile& f) { return editorBusy && f.part == "editor"; };
    const fs::path self = r.sideBySide ? fs::path() : r.selfExe;
    io.backupFor = [self](const fs::path& f) { return SamePath(f, self) ? okay::selfupdate::BackupPath(f) : fs::path(); };
    io.keepBackup = [self](const fs::path& f) { return SamePath(f, self); };
    j.repair = Repair(r.root, j.expected, j.report, io);
    if (j.repair.ok() && (j.expected.full || r.sideBySide)) okayinstall::ClearFullCheckOwed(r.root);   // checked in full and repaired
    for (const std::string& rel : j.repair.repaired)
        if (SamePath(r.root / fs::u8path(rel), self)) j.launcherReplaced = true;
    // Check the same files again, so the result says whether the install is whole now (not just that downloads finished).
    if (!j.repair.cancelled && !cancelled()) {
        SetStep(j, "Checking the files again");
        ScanIO sio;
        sio.cancelled = cancelled;
        sio.progress = [&j](const ScanProgress& pr) {
            j.index = (int)pr.index + 1;
            j.count = (int)pr.count;
            j.doneBytes = pr.doneBytes;
            j.totalBytes = pr.totalBytes;
            SetStep(j, "Checking " + pr.path + " again");
        };
        j.recheck = Scan(r.root, j.expected, sio);
        j.rechecked = !j.recheck.cancelled;
    }
    j.done = true;
    return 0;
}

}  // namespace

std::unique_ptr<Job> StartVerify(const Request& req) {
    auto j = std::make_unique<Job>();
    j->req = req;
    j->mu = okay::thr::CreateMutex();
    j->th = okay::thr::CreateThread(VerifyWorker, "okay-verify", j.get());
    if (!j->th) return nullptr;
    return j;
}

std::unique_ptr<Job> StartRepair(std::unique_ptr<Job> checked, bool editorBusy, bool everything) {
    if (!checked) return nullptr;
    auto j = std::make_unique<Job>();
    j->req = checked->req;
    j->req.editorBusy = editorBusy;
    j->repairing = true;
    j->everything = everything;
    j->expected = std::move(checked->expected);
    j->report = everything ? AllAsBad(j->expected, checked->report) : std::move(checked->report);
    j->bucketPath = checked->bucketPath;
    j->inBucket = checked->inBucket;
    j->installerUrl = checked->installerUrl;
    j->mu = okay::thr::CreateMutex();
    j->th = okay::thr::CreateThread(RepairWorker, "okay-verify-repair", j.get());
    if (!j->th) return nullptr;
    return j;
}

void Join(Job& j) {
    if (j.th) okay::thr::WaitThread(j.th, nullptr);
    j.th = nullptr;
}

std::string Step(Job& j) {
    okay::thr::LockMutex(j.mu);
    std::string s = j.step;
    okay::thr::UnlockMutex(j.mu);
    return s;
}

}  // namespace okayverifyjob
