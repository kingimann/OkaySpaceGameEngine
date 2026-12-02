// OkayInstaller core: durable writes (Durable.hpp). Written from the POSIX open(2) / write(2) / fsync(2) / rename(2)
// pages and Microsoft's CreateFileW / WriteFile / FlushFileBuffers / MoveFileExW pages. Windows half: compiled with
// MinGW, not run on Windows (unverified).
#include "okayinstall/Durable.hpp"
#include "okayinstall/LongPath.hpp"
#include "LongPathForm.hpp"   // ListDir / WalkTree / RemoveAll / IsEmptyDir: folder walks safe past MAX_PATH (stage 8)

#include <algorithm>
#include <fstream>
#include <system_error>
#include <vector>

#if defined(_WIN32)
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <windows.h>
#else
#  include <cerrno>
#  include <fcntl.h>
#  include <unistd.h>
#endif

namespace okayinstall {

namespace {

bool Say(std::string& err, std::string why) { err = std::move(why); return false; }

#if defined(_WIN32)
bool WriteAndFlush(const fs::path& tmp, std::string_view bytes, std::string& err) {
    HANDLE h = CreateFileW(SysPath(tmp).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return Say(err, "cannot create " + PathText(tmp));
    bool ok = true;
    std::size_t done = 0;
    while (ok && done < bytes.size()) {
        const DWORD want = DWORD(std::min<std::size_t>(bytes.size() - done, 1u << 30));
        DWORD wrote = 0;
        ok = WriteFile(h, bytes.data() + done, want, &wrote, nullptr) && wrote > 0;
        done += wrote;
    }
    if (ok) ok = FlushFileBuffers(h) != 0;
    CloseHandle(h);
    if (!ok) return Say(err, "cannot write " + PathText(tmp) + " (is the disk full?)");
    return true;
}
#else
bool WriteAndFlush(const fs::path& tmp, std::string_view bytes, std::string& err) {
    const int fd = ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0644);
    if (fd < 0) return Say(err, "cannot create " + PathText(tmp));
    bool ok = true;
    std::size_t done = 0;
    while (ok && done < bytes.size()) {
        const ssize_t n = ::write(fd, bytes.data() + done, bytes.size() - done);
        if (n < 0) { if (errno == EINTR) continue; ok = false; break; }
        done += std::size_t(n);
    }
    if (ok) ok = ::fsync(fd) == 0;
    if (::close(fd) != 0) ok = false;
    if (!ok) return Say(err, "cannot write " + PathText(tmp) + " (is the disk full?)");
    return true;
}
#endif

}  // namespace

bool SyncFolder(const fs::path& dir) {
#if defined(_WIN32)
    (void)dir;   // MoveFileExW with MOVEFILE_WRITE_THROUGH returns after the move is on the disk
    return true;
#else
    const int fd = ::open(dir.empty() ? "." : dir.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (fd < 0) return false;
    const bool ok = ::fsync(fd) == 0 || errno == EINVAL;   // some file systems cannot fsync a folder: nothing more to do
    ::close(fd);
    return ok;
#endif
}

bool MoveDurable(const fs::path& from, const fs::path& to, std::string& err) {
#if defined(_WIN32)
    if (!MoveFileExW(SysPath(from).c_str(), SysPath(to).c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        return Say(err, "cannot move " + PathText(from) + " to " + PathText(to) + " (error " + std::to_string(GetLastError()) + ")");
    return true;
#else
    if (::rename(from.c_str(), to.c_str()) != 0)
        return Say(err, "cannot move " + PathText(from) + " to " + PathText(to) + " (errno " + std::to_string(errno) + ")");
    SyncFolder(to.parent_path());
    if (from.parent_path() != to.parent_path()) SyncFolder(from.parent_path());
    return true;
#endif
}

bool RenameFolderDurable(const fs::path& from, const fs::path& to, std::string& err) {
    std::error_code ec;
    if (fs::exists(SysPath(to), ec)) return Say(err, PathText(to) + " is already there");
#if defined(_WIN32)
    // No MOVEFILE_REPLACE_EXISTING: it cannot replace a folder, and `to` is new. MOVEFILE_WRITE_THROUGH: on the disk on return.
    if (!MoveFileExW(SysPath(from).c_str(), SysPath(to).c_str(), MOVEFILE_WRITE_THROUGH))
        return Say(err, "cannot rename " + PathText(from) + " to " + PathText(to) + " (error " + std::to_string(GetLastError()) + ")");
    return true;
#else
    if (::rename(from.c_str(), to.c_str()) != 0)
        return Say(err, "cannot rename " + PathText(from) + " to " + PathText(to) + " (errno " + std::to_string(errno) + ")");
    SyncFolder(to.parent_path());
    if (from.parent_path() != to.parent_path()) SyncFolder(from.parent_path());
    return true;
#endif
}

bool WriteDurable(const fs::path& path, std::string_view bytes, std::string& err) {
    std::error_code ec;
    if (path.has_parent_path()) MakeDirs(path.parent_path(), ec);
    const fs::path tmp = path.parent_path() / (path.filename().u8string() + "." + RandomTag() + kTempSuffix);
    if (!WriteAndFlush(tmp, bytes, err)) { fs::remove(SysPath(tmp), ec); return false; }
    if (!MoveDurable(tmp, path, err)) { fs::remove(SysPath(tmp), ec); return false; }
    return true;
}

bool ReadSmallFile(const fs::path& path, std::string& out, std::size_t maxBytes, std::string& err) {
    out.clear();
    std::error_code ec;
    const auto size = fs::file_size(SysPath(path), ec);
    if (ec) return Say(err, "cannot read " + PathText(path));
    if (size > maxBytes) return Say(err, PathText(path) + " is too large");
    std::ifstream in(SysPath(path), std::ios::binary);
    if (!in) return Say(err, "cannot open " + PathText(path));
    out.resize(std::size_t(size));
    if (size) in.read(&out[0], std::streamsize(size));
    if (std::size_t(in.gcount()) != size) return Say(err, "cannot read all of " + PathText(path));
    return true;
}

int RemoveTempLeftovers(const fs::path& dir) {
    int n = 0;
    std::error_code ec;
    const std::string suffix = kTempSuffix;
    std::vector<fs::path> found;
    std::vector<okaylongpath::DirEntry> entries;
    okaylongpath::ListDir(dir, entries, ec);
    for (const okaylongpath::DirEntry& e : entries) {
        const std::string name = e.path.filename().u8string();
        if (name.size() > suffix.size() && name.compare(name.size() - suffix.size(), suffix.size(), suffix) == 0)
            found.push_back(e.path);
    }
    for (const fs::path& p : found) {
        std::error_code e2;
        if (fs::remove(SysPath(p), e2)) ++n;
    }
    return n;
}

}  // namespace okayinstall
