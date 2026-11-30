// The std::filesystem operations of okay-ms's runtime (Round 42): the functions <filesystem> (tools/okayms/stdinc) only
// declares, defined here on the Win32 file functions. A file of its own, compiled by okay-cl as C++, so only a program
// that calls one of them imports these kernel32 functions.
// Written from ISO/IEC 14882 [fs.op.funcs] (what each operation does, what it reports in its error_code, and the
// not_found rules of [fs.op.status] and [fs.op.exists]), [fs.class.directory.iterator] and
// [fs.class.rec.dir.itr] (the iteration, depth, disable_recursion_pending), and Microsoft's public documentation of
// GetFileAttributesExW, CreateDirectoryW, RemoveDirectoryW, DeleteFileW, MoveFileExW, CopyFileW, GetFullPathNameW,
// GetCurrentDirectoryW, SetCurrentDirectoryW, GetTempPathW, FindFirstFileW, FindNextFileW, FindClose, CreateFileW,
// GetFileTime, SetFileTime, CloseHandle, SetFileAttributesW, CreateHardLinkW, GetDiskFreeSpaceExW, GetLastError and
// the WIN32_FIND_DATAW and FILETIME layouts (parameters, constants and error numbers). No code from any other project.
// Own simplifications:
// - The overloads without an error_code report nothing (okay-ms's <filesystem> does not throw filesystem_error).
// - Permissions are made up from the read-only attribute: 0555 for a read-only file, 0777 otherwise (Windows has no
//   POSIX permission bits); permissions() can only set or clear the read-only attribute from the write bits.
// - Symbolic links: status() reports what a link points at; is_symlink, the creation of links, canonical and
//   weakly_canonical (which follow links) are in fs_links.cpp (Round 45). directory_entry::is_symlink is always false.
//   A directory iterator that is left before its end keeps its search handle.
// - equivalent() compares the full path names, not the file identities.
#include <filesystem>
#include <string>
#include <vector>

extern "C" {
__declspec(dllimport) int GetFileAttributesExW(const wchar_t* name, int level, void* info);
__declspec(dllimport) int CreateDirectoryW(const wchar_t* path, void* security);
__declspec(dllimport) int RemoveDirectoryW(const wchar_t* path);
__declspec(dllimport) int DeleteFileW(const wchar_t* path);
__declspec(dllimport) int MoveFileExW(const wchar_t* from, const wchar_t* to, unsigned int flags);
__declspec(dllimport) int CopyFileW(const wchar_t* from, const wchar_t* to, int fail_if_exists);
__declspec(dllimport) unsigned int GetFullPathNameW(const wchar_t* name, unsigned int size, wchar_t* buffer,
                                                    wchar_t** file_part);
__declspec(dllimport) unsigned int GetCurrentDirectoryW(unsigned int size, wchar_t* buffer);
__declspec(dllimport) int SetCurrentDirectoryW(const wchar_t* path);
__declspec(dllimport) unsigned int GetTempPathW(unsigned int size, wchar_t* buffer);
__declspec(dllimport) void* FindFirstFileW(const wchar_t* pattern, void* data);
__declspec(dllimport) int FindNextFileW(void* find, void* data);
__declspec(dllimport) int FindClose(void* find);
__declspec(dllimport) void* CreateFileW(const wchar_t* name, unsigned int access, unsigned int share, void* security,
                                        unsigned int disposition, unsigned int flags, void* template_file);
__declspec(dllimport) int SetFileTime(void* file, const unsigned long long* created, const unsigned long long* accessed,
                                      const unsigned long long* written);
__declspec(dllimport) int CloseHandle(void* handle);
__declspec(dllimport) int SetFileAttributesW(const wchar_t* name, unsigned int attributes);
__declspec(dllimport) int CreateHardLinkW(const wchar_t* link, const wchar_t* target, void* security);
__declspec(dllimport) int GetDiskFreeSpaceExW(const wchar_t* dir, unsigned long long* available,
                                              unsigned long long* total, unsigned long long* free_bytes);
__declspec(dllimport) unsigned int GetLastError();
}

namespace std {
namespace filesystem {

namespace {

// Win32 numbers used here (Microsoft's "System Error Codes" and file attribute constants).
const unsigned int kAttrReadOnly = 0x1;
const unsigned int kAttrDirectory = 0x10;
const unsigned int kAttrNormal = 0x80;
const unsigned int kInvalidAttrs = 0xFFFFFFFFu;
const unsigned int kErrFileNotFound = 2;
const unsigned int kErrPathNotFound = 3;
const unsigned int kErrNoMoreFiles = 18;
const unsigned int kErrAlreadyExists = 183;
const unsigned int kErrFileExists = 80;
const unsigned int kErrInvalidName = 123;
const unsigned int kErrBadNetPath = 53;
const unsigned int kErrNotReady = 21;
void* const kInvalidHandle = (void*)~0ull;

// WIN32_FILE_ATTRIBUTE_DATA: the attributes, three FILETIMEs, the size's high and low halves (36 bytes).
struct AttrData {
    unsigned int attrs;
    unsigned int created_lo, created_hi;
    unsigned int accessed_lo, accessed_hi;
    unsigned int written_lo, written_hi;
    unsigned int size_hi, size_lo;
};

// WIN32_FIND_DATAW: as AttrData, then two reserved words, the name (MAX_PATH 260 units) and the 8.3 name (14 units).
struct FindData {
    unsigned int attrs;
    unsigned int created_lo, created_hi;
    unsigned int accessed_lo, accessed_hi;
    unsigned int written_lo, written_hi;
    unsigned int size_hi, size_lo;
    unsigned int reserved0, reserved1;
    wchar_t name[260];
    wchar_t short_name[14];
};

void set_error(error_code& ec, unsigned int code) { ec.assign((int)code, system_category()); }
void set_last_error(error_code& ec) { set_error(ec, GetLastError()); }

bool missing(unsigned int code) {
    return code == kErrFileNotFound || code == kErrPathNotFound || code == kErrInvalidName || code == kErrBadNetPath ||
           code == kErrNotReady;
}

// The attributes of p: true and *out filled, or false with the Win32 error in *code.
bool attributes(const path& p, AttrData* out, unsigned int* code) {
    if (p.empty()) {
        *code = kErrPathNotFound;
        return false;
    }
    if (GetFileAttributesExW(p.c_str(), 0, out) != 0) return true;
    *code = GetLastError();
    return false;
}

file_status status_of(const AttrData& a) {
    const perms pm = (a.attrs & kAttrReadOnly) != 0 ? static_cast<perms>(0555) : perms::all;
    return file_status((a.attrs & kAttrDirectory) != 0 ? file_type::directory : file_type::regular, pm);
}

std::wstring wide_of(const path& p) { return std::wstring(p.c_str()); }

path path_of(const wchar_t* w, size_t n) { return path(std::wstring(w, n)); }

bool is_dot_name(const wchar_t* n) { return n[0] == L'.' && (n[1] == 0 || (n[1] == L'.' && n[2] == 0)); }

}  // namespace

file_status status(const path& p, error_code& ec) {
    AttrData a;
    unsigned int code = 0;
    if (attributes(p, &a, &code)) {
        ec.clear();
        return status_of(a);
    }
    set_error(ec, code);
    // [fs.op.status] 7: a path that cannot be resolved because an element does not exist is not_found.
    if (missing(code)) return file_status(file_type::not_found);
    return file_status(file_type::none);
}
file_status status(const path& p) {
    error_code ec;
    return status(p, ec);
}

// [fs.op.exists]: the error_code is cleared whenever the status is known (also not_found).
bool exists(const path& p, error_code& ec) {
    const file_status s = status(p, ec);
    if (s.type() != file_type::none) ec.clear();
    return s.type() != file_type::none && s.type() != file_type::not_found;
}
bool exists(const path& p) {
    error_code ec;
    return exists(p, ec);
}

bool is_directory(const path& p, error_code& ec) { return status(p, ec).type() == file_type::directory; }
bool is_directory(const path& p) {
    error_code ec;
    return is_directory(p, ec);
}
bool is_regular_file(const path& p, error_code& ec) { return status(p, ec).type() == file_type::regular; }
bool is_regular_file(const path& p) {
    error_code ec;
    return is_regular_file(p, ec);
}
// is_symlink is in fs_links.cpp (Round 45).

std::uintmax_t file_size(const path& p, error_code& ec) {
    AttrData a;
    unsigned int code = 0;
    if (!attributes(p, &a, &code)) {
        set_error(ec, code);
        return static_cast<std::uintmax_t>(-1);
    }
    if ((a.attrs & kAttrDirectory) != 0) {
        set_error(ec, 5);  // ERROR_ACCESS_DENIED: [fs.op.file.size] wants an error for anything not a regular file
        return static_cast<std::uintmax_t>(-1);
    }
    ec.clear();
    return (static_cast<std::uintmax_t>(a.size_hi) << 32) | a.size_lo;
}
std::uintmax_t file_size(const path& p) {
    error_code ec;
    return file_size(p, ec);
}

// [fs.op.is.empty]: an empty directory or a file of size zero.
bool is_empty(const path& p, error_code& ec) {
    const file_status s = status(p, ec);
    if (ec) return false;
    if (s.type() == file_type::directory) {
        directory_iterator it(p, ec);
        if (ec) return false;
        return it == directory_iterator();
    }
    const std::uintmax_t n = file_size(p, ec);
    return !ec && n == 0;
}
bool is_empty(const path& p) {
    error_code ec;
    return is_empty(p, ec);
}

// [fs.op.create.directory]: true when a directory was made; an existing directory is no error.
bool create_directory(const path& p, error_code& ec) {
    if (CreateDirectoryW(p.c_str(), nullptr) != 0) {
        ec.clear();
        return true;
    }
    const unsigned int code = GetLastError();
    if (code == kErrAlreadyExists && is_directory(p, ec)) {
        ec.clear();
        return false;
    }
    set_error(ec, code);
    return false;
}
bool create_directory(const path& p) {
    error_code ec;
    return create_directory(p, ec);
}

// [fs.op.create.directories]: every missing element of p, parents first.
bool create_directories(const path& p, error_code& ec) {
    ec.clear();
    if (p.empty()) return false;
    {
        error_code probe;
        const file_status s = status(p, probe);
        if (s.type() == file_type::directory) return false;
        if (s.type() != file_type::not_found && s.type() != file_type::none) {
            set_error(ec, kErrAlreadyExists);  // something that is not a directory has that name
            return false;
        }
    }
    const path parent = p.parent_path();
    bool made = false;
    // The parents first, up to (not including) a root such as "C:\\" or "\\" (which has no relative part).
    if (!parent.empty() && parent != p && parent.has_relative_path()) {
        made = create_directories(parent, ec);
        if (ec) return false;
    }
    // A path that ends in a separator ("a/b/") names the directory its parent part made.
    if (!p.has_filename()) return made;
    return create_directory(p, ec);
}
bool create_directories(const path& p) {
    error_code ec;
    return create_directories(p, ec);
}

void create_hard_link(const path& to, const path& link, error_code& ec) {
    if (CreateHardLinkW(link.c_str(), to.c_str(), nullptr) != 0) ec.clear();
    else set_last_error(ec);
}

// [fs.op.remove]: true when something was removed; a path that does not exist is no error.
bool remove(const path& p, error_code& ec) {
    AttrData a;
    unsigned int code = 0;
    if (!attributes(p, &a, &code)) {
        if (missing(code)) {
            ec.clear();
            return false;
        }
        set_error(ec, code);
        return false;
    }
    if ((a.attrs & kAttrReadOnly) != 0) SetFileAttributesW(p.c_str(), a.attrs & ~kAttrReadOnly);
    const int done = (a.attrs & kAttrDirectory) != 0 ? RemoveDirectoryW(p.c_str()) : DeleteFileW(p.c_str());
    if (done != 0) {
        ec.clear();
        return true;
    }
    set_last_error(ec);
    return false;
}
bool remove(const path& p) {
    error_code ec;
    return remove(p, ec);
}

// [fs.op.remove.all]: p and everything below it; the count of what was removed.
std::uintmax_t remove_all(const path& p, error_code& ec) {
    const file_status s = status(p, ec);
    if (s.type() == file_type::not_found) {
        ec.clear();
        return 0;
    }
    if (ec) return static_cast<std::uintmax_t>(-1);
    std::uintmax_t count = 0;
    if (s.type() == file_type::directory) {
        std::vector<path> children;
        {
            directory_iterator it(p, ec);
            if (ec) return static_cast<std::uintmax_t>(-1);
            const directory_iterator end;
            while (it != end) {
                children.push_back(it->path());
                it.increment(ec);
                if (ec) return static_cast<std::uintmax_t>(-1);
            }
        }
        for (size_t i = 0; i < children.size(); ++i) {
            const std::uintmax_t n = remove_all(children[i], ec);
            if (ec) return static_cast<std::uintmax_t>(-1);
            count += n;
        }
    }
    if (remove(p, ec)) ++count;
    if (ec) return static_cast<std::uintmax_t>(-1);
    return count;
}
std::uintmax_t remove_all(const path& p) {
    error_code ec;
    return remove_all(p, ec);
}

// [fs.op.rename]: an existing file at `to` is replaced (MOVEFILE_REPLACE_EXISTING 1, MOVEFILE_COPY_ALLOWED 2).
void rename(const path& from, const path& to, error_code& ec) {
    if (MoveFileExW(from.c_str(), to.c_str(), 1u | 2u) != 0) ec.clear();
    else set_last_error(ec);
}
void rename(const path& from, const path& to) {
    error_code ec;
    rename(from, to, ec);
}

// [fs.op.copy.file]: with none (the default) an existing `to` is an error; skip_existing leaves it, overwrite_existing
// replaces it, update_existing replaces it only when `from` is newer.
bool copy_file(const path& from, const path& to, copy_options options, error_code& ec) {
    AttrData src;
    unsigned int code = 0;
    if (!attributes(from, &src, &code) || (src.attrs & kAttrDirectory) != 0) {
        set_error(ec, code != 0 ? code : 5);
        return false;
    }
    AttrData dst;
    if (attributes(to, &dst, &code)) {
        const unsigned int opt = static_cast<unsigned int>(options);
        if ((opt & static_cast<unsigned int>(copy_options::skip_existing)) != 0) {
            ec.clear();
            return false;
        }
        if ((opt & static_cast<unsigned int>(copy_options::update_existing)) != 0) {
            const unsigned long long a = (static_cast<unsigned long long>(src.written_hi) << 32) | src.written_lo;
            const unsigned long long b = (static_cast<unsigned long long>(dst.written_hi) << 32) | dst.written_lo;
            if (a <= b) {
                ec.clear();
                return false;
            }
        } else if ((opt & static_cast<unsigned int>(copy_options::overwrite_existing)) == 0) {
            set_error(ec, kErrFileExists);
            return false;
        }
    }
    if (CopyFileW(from.c_str(), to.c_str(), 0) != 0) {
        ec.clear();
        return true;
    }
    set_last_error(ec);
    return false;
}
bool copy_file(const path& from, const path& to, error_code& ec) { return copy_file(from, to, copy_options::none, ec); }
bool copy_file(const path& from, const path& to) {
    error_code ec;
    return copy_file(from, to, copy_options::none, ec);
}

// [fs.op.copy], the parts used here: a file is copied with copy_file; a directory's files are copied into `to`, and its
// subdirectories too with copy_options::recursive.
void copy(const path& from, const path& to, copy_options options, error_code& ec) {
    const file_status s = status(from, ec);
    if (ec) return;
    if (s.type() != file_type::directory) {
        path target = to;
        if (is_directory(to)) target = to / from.filename();
        copy_file(from, target, options, ec);
        return;
    }
    if (!exists(to)) {
        create_directory(to, ec);
        if (ec) return;
    }
    directory_iterator it(from, ec);
    if (ec) return;
    const directory_iterator end;
    const bool deep = (static_cast<unsigned int>(options) & static_cast<unsigned int>(copy_options::recursive)) != 0;
    std::vector<path> items;
    while (it != end) {
        items.push_back(it->path());
        it.increment(ec);
        if (ec) return;
    }
    for (size_t i = 0; i < items.size(); ++i) {
        const bool dir = is_directory(items[i]);
        if (dir && !deep) continue;
        copy(items[i], to / items[i].filename(), options, ec);
        if (ec) return;
    }
}

// [fs.op.absolute]: GetFullPathNameW joins a relative path to the current directory and folds "." and "..".
path absolute(const path& p, error_code& ec) {
    if (p.empty()) {
        ec.clear();
        return path();
    }
    const unsigned int need = GetFullPathNameW(p.c_str(), 0, nullptr, nullptr);
    if (need == 0) {
        set_last_error(ec);
        return path();
    }
    std::vector<wchar_t> buf(need + 1, 0);
    const unsigned int got = GetFullPathNameW(p.c_str(), need + 1, buf.data(), nullptr);
    if (got == 0 || got > need) {
        set_last_error(ec);
        return path();
    }
    ec.clear();
    return path_of(buf.data(), got);
}
path absolute(const path& p) {
    error_code ec;
    return absolute(p, ec);
}

// canonical and weakly_canonical are in fs_links.cpp (Round 45: they follow symbolic links).

// [fs.op.relative]: weakly_canonical(p).lexically_relative(weakly_canonical(base)).
path relative(const path& p, const path& base, error_code& ec) {
    const path a = weakly_canonical(p, ec);
    if (ec) return path();
    const path b = weakly_canonical(base, ec);
    if (ec) return path();
    return a.lexically_relative(b);
}
path relative(const path& p, const path& base) {
    error_code ec;
    return relative(p, base, ec);
}

path current_path(error_code& ec) {
    const unsigned int need = GetCurrentDirectoryW(0, nullptr);
    if (need == 0) {
        set_last_error(ec);
        return path();
    }
    std::vector<wchar_t> buf(need + 1, 0);
    const unsigned int got = GetCurrentDirectoryW(need + 1, buf.data());
    if (got == 0 || got > need) {
        set_last_error(ec);
        return path();
    }
    ec.clear();
    return path_of(buf.data(), got);
}
path current_path() {
    error_code ec;
    return current_path(ec);
}
void current_path(const path& p, error_code& ec) {
    if (SetCurrentDirectoryW(p.c_str()) != 0) ec.clear();
    else set_last_error(ec);
}
void current_path(const path& p) {
    error_code ec;
    current_path(p, ec);
}

// [fs.op.temp.dir.path]: GetTempPathW's folder (TMP, TEMP, USERPROFILE or the Windows folder), which must be a
// directory. GetTempPathW ends it with a backslash; the separator is kept off so that `/ "name"` adds one.
path temp_directory_path(error_code& ec) {
    wchar_t buf[262];
    const unsigned int got = GetTempPathW(262, buf);
    if (got == 0 || got > 261) {
        set_last_error(ec);
        return path();
    }
    unsigned int n = got;
    if (n > 3 && (buf[n - 1] == L'\\' || buf[n - 1] == L'/')) --n;
    const path p = path_of(buf, n);
    if (!is_directory(p, ec)) {
        if (!ec) set_error(ec, kErrPathNotFound);
        return path();
    }
    return p;
}
path temp_directory_path() {
    error_code ec;
    return temp_directory_path(ec);
}

// [fs.op.last.write.time]: the file time, which is already in the file clock's unit and epoch (100 ns since 1601).
file_time_type last_write_time(const path& p, error_code& ec) {
    AttrData a;
    unsigned int code = 0;
    if (!attributes(p, &a, &code)) {
        set_error(ec, code);
        return file_time_type::min();
    }
    ec.clear();
    const long long t = static_cast<long long>((static_cast<unsigned long long>(a.written_hi) << 32) | a.written_lo);
    return file_time_type(file_time_type::duration(t));
}
file_time_type last_write_time(const path& p) {
    error_code ec;
    return last_write_time(p, ec);
}
// Setting it opens the file (a directory with FILE_FLAG_BACKUP_SEMANTICS) for FILE_WRITE_ATTRIBUTES and calls SetFileTime.
void last_write_time(const path& p, file_time_type t, error_code& ec) {
    void* h = CreateFileW(p.c_str(), 0x100u, 1u | 2u | 4u, nullptr, 3u, 0x02000000u, nullptr);
    if (h == kInvalidHandle) {
        set_last_error(ec);
        return;
    }
    const unsigned long long ft = static_cast<unsigned long long>(t.time_since_epoch().count());
    const int ok = SetFileTime(h, nullptr, nullptr, &ft);
    if (ok != 0) ec.clear();
    else set_last_error(ec);
    CloseHandle(h);
}
void last_write_time(const path& p, file_time_type t) {
    error_code ec;
    last_write_time(p, t, ec);
}

// [fs.op.permissions], as far as Windows has it: taking away every write bit sets the read-only attribute, giving one
// clears it.
void permissions(const path& p, perms prms, perm_options opts, error_code& ec) {
    AttrData a;
    unsigned int code = 0;
    if (!attributes(p, &a, &code)) {
        set_error(ec, code);
        return;
    }
    const unsigned int writes = 0222u;
    const unsigned int have = (a.attrs & kAttrReadOnly) != 0 ? 0555u : 0777u;
    const unsigned int given = static_cast<unsigned int>(prms) & 07777u;
    const unsigned int o = static_cast<unsigned int>(opts) & 7u;
    unsigned int want = given;
    if (o == static_cast<unsigned int>(perm_options::add)) want = have | given;
    else if (o == static_cast<unsigned int>(perm_options::remove)) want = have & ~given;
    unsigned int attrs = a.attrs;
    if ((want & writes) == 0) attrs |= kAttrReadOnly;
    else attrs &= ~kAttrReadOnly;
    if (attrs == 0) attrs = kAttrNormal;
    if (attrs == a.attrs || SetFileAttributesW(p.c_str(), attrs) != 0) ec.clear();
    else set_last_error(ec);
}

space_info space(const path& p, error_code& ec) {
    space_info info;
    info.capacity = static_cast<std::uintmax_t>(-1);
    info.free = static_cast<std::uintmax_t>(-1);
    info.available = static_cast<std::uintmax_t>(-1);
    unsigned long long avail = 0, total = 0, free_bytes = 0;
    if (GetDiskFreeSpaceExW(p.c_str(), &avail, &total, &free_bytes) == 0) {
        set_last_error(ec);
        return info;
    }
    ec.clear();
    info.capacity = total;
    info.free = free_bytes;
    info.available = avail;
    return info;
}

bool equivalent(const path& a, const path& b, error_code& ec) {
    if (!exists(a, ec) || !exists(b, ec)) {
        if (!ec) set_error(ec, kErrFileNotFound);
        return false;
    }
    const path x = canonical(a, ec);
    if (ec) return false;
    const path y = canonical(b, ec);
    if (ec) return false;
    // Windows names compare without regard to ASCII case.
    const std::wstring wx = wide_of(x);
    const std::wstring wy = wide_of(y);
    if (wx.size() != wy.size()) return false;
    for (size_t i = 0; i < wx.size(); ++i) {
        wchar_t c = wx[i], d = wy[i];
        if (c >= L'A' && c <= L'Z') c = static_cast<wchar_t>(c + 32);
        if (d >= L'A' && d <= L'Z') d = static_cast<wchar_t>(d + 32);
        if (c != d) return false;
    }
    return true;
}

// directory_entry: each question asks the operating system again ([fs.dir.entry.obs]; no cached facts here).
bool directory_entry::exists() const { return filesystem::exists(path_); }
bool directory_entry::is_directory() const { return filesystem::is_directory(path_); }
bool directory_entry::is_regular_file() const { return filesystem::is_regular_file(path_); }
bool directory_entry::is_directory(error_code& ec) const { return filesystem::is_directory(path_, ec); }
bool directory_entry::is_regular_file(error_code& ec) const { return filesystem::is_regular_file(path_, ec); }
bool directory_entry::is_symlink() const { return false; }
bool directory_entry::is_symlink(error_code& ec) const {
    ec.clear();
    return false;
}
std::uintmax_t directory_entry::file_size() const { return filesystem::file_size(path_); }
std::uintmax_t directory_entry::file_size(error_code& ec) const { return filesystem::file_size(path_, ec); }
file_time_type directory_entry::last_write_time() const { return filesystem::last_write_time(path_); }
file_time_type directory_entry::last_write_time(error_code& ec) const { return filesystem::last_write_time(path_, ec); }

namespace {

// One open directory: the search handle, the directory's path and the entry the iterator is on.
struct DirFrame {
    void* find;
    path dir;
    directory_entry entry;
    bool entry_is_dir;
};

// Opens `dir` and moves to its first entry other than "." and "..". Returns false with ec clear when the directory is
// empty, false with ec set on an error.
bool open_frame(const path& dir, DirFrame* frame, error_code& ec) {
    FindData data;
    const std::wstring pattern = wide_of(dir / "*");
    void* h = FindFirstFileW(pattern.c_str(), &data);
    if (h == kInvalidHandle) {
        const unsigned int code = GetLastError();
        if (code == kErrFileNotFound || code == kErrNoMoreFiles) {
            ec.clear();
            return false;
        }
        set_error(ec, code);
        return false;
    }
    for (;;) {
        if (!is_dot_name(data.name)) {
            size_t n = 0;
            while (n < 260 && data.name[n] != 0) ++n;
            frame->find = h;
            frame->dir = dir;
            frame->entry = directory_entry(dir / path_of(data.name, n));
            frame->entry_is_dir = (data.attrs & kAttrDirectory) != 0;
            ec.clear();
            return true;
        }
        if (FindNextFileW(h, &data) == 0) {
            const unsigned int code = GetLastError();
            FindClose(h);
            if (code == kErrNoMoreFiles) {
                ec.clear();
            } else {
                set_error(ec, code);
            }
            return false;
        }
    }
}

// Moves a frame to its next entry. Returns false at its end (the handle is closed) or on an error (ec set).
bool next_in_frame(DirFrame* frame, error_code& ec) {
    FindData data;
    for (;;) {
        if (FindNextFileW(frame->find, &data) == 0) {
            const unsigned int code = GetLastError();
            FindClose(frame->find);
            frame->find = nullptr;
            if (code == kErrNoMoreFiles) {
                ec.clear();
            } else {
                set_error(ec, code);
            }
            return false;
        }
        if (is_dot_name(data.name)) continue;
        size_t n = 0;
        while (n < 260 && data.name[n] != 0) ++n;
        frame->entry = directory_entry(frame->dir / path_of(data.name, n));
        frame->entry_is_dir = (data.attrs & kAttrDirectory) != 0;
        ec.clear();
        return true;
    }
}

struct RecState {
    int refs;  // the iterators that share this state (Round 46)
    std::vector<DirFrame> frames;
    bool pending;
};

// directory_iterator's state: one open directory and the iterators that share it.
struct DirState {
    int refs;
    DirFrame frame;
};

void close_frame(DirFrame* frame) {
    if (frame->find != nullptr) {
        FindClose(frame->find);
        frame->find = nullptr;
    }
}
void release_dir(void* state) {
    DirState* ds = static_cast<DirState*>(state);
    if (ds != nullptr && --ds->refs == 0) {
        close_frame(&ds->frame);
        delete ds;
    }
}
void release_rec(void* state) {
    RecState* rs = static_cast<RecState*>(state);
    if (rs != nullptr && --rs->refs == 0) {
        for (size_t i = 0; i < rs->frames.size(); ++i) close_frame(&rs->frames[i]);
        delete rs;
    }
}
void* share_dir(void* state) {
    if (state != nullptr) ++static_cast<DirState*>(state)->refs;
    return state;
}
void* share_rec(void* state) {
    if (state != nullptr) ++static_cast<RecState*>(state)->refs;
    return state;
}

}  // namespace

// directory_iterator: state_ is a DirState, or null at the end (the end iterator compares equal to any other at its end).
namespace {
void* open_dir_state(const path& p, error_code& ec) {
    DirState* ds = new DirState();
    ds->refs = 1;
    ds->frame.find = nullptr;
    if (open_frame(p, &ds->frame, ec)) return ds;
    delete ds;
    return nullptr;
}
}  // namespace
directory_iterator::directory_iterator(const path& p, error_code& ec) : state_(open_dir_state(p, ec)) {}
directory_iterator::directory_iterator(const path& p) : state_(nullptr) {
    error_code ec;
    state_ = open_dir_state(p, ec);
}
directory_iterator::directory_iterator(const path& p, directory_options, error_code& ec) : state_(open_dir_state(p, ec)) {}
directory_iterator::directory_iterator(const directory_iterator& o) : state_(share_dir(o.state_)) {}
directory_iterator::directory_iterator(directory_iterator&& o) : state_(o.state_) { o.state_ = nullptr; }
directory_iterator& directory_iterator::operator=(const directory_iterator& o) {
    void* kept = share_dir(o.state_);
    release_dir(state_);
    state_ = kept;
    return *this;
}
directory_iterator& directory_iterator::operator=(directory_iterator&& o) {
    if (this != &o) {
        release_dir(state_);
        state_ = o.state_;
        o.state_ = nullptr;
    }
    return *this;
}
directory_iterator::~directory_iterator() { release_dir(state_); }
const directory_entry& directory_iterator::operator*() const { return static_cast<DirState*>(state_)->frame.entry; }
const directory_entry* directory_iterator::operator->() const { return &static_cast<DirState*>(state_)->frame.entry; }
directory_iterator& directory_iterator::increment(error_code& ec) {
    DirState* ds = static_cast<DirState*>(state_);
    if (ds == nullptr) {
        ec.clear();
        return *this;
    }
    if (!next_in_frame(&ds->frame, ec)) {
        release_dir(ds);
        state_ = nullptr;
    }
    return *this;
}
directory_iterator& directory_iterator::operator++() {
    error_code ec;
    return increment(ec);
}

// recursive_directory_iterator: state_ is a RecState, a stack of open directories (the innermost last), or null.
recursive_directory_iterator::recursive_directory_iterator(const path& p, error_code& ec) : state_(nullptr) {
    DirFrame frame;
    if (!open_frame(p, &frame, ec)) return;
    RecState* rs = new RecState();
    rs->refs = 1;
    rs->pending = true;
    rs->frames.push_back(frame);
    state_ = rs;
}
recursive_directory_iterator::recursive_directory_iterator(const path& p) : state_(nullptr) {
    error_code ec;
    DirFrame frame;
    if (!open_frame(p, &frame, ec)) return;
    RecState* rs = new RecState();
    rs->refs = 1;
    rs->pending = true;
    rs->frames.push_back(frame);
    state_ = rs;
}
recursive_directory_iterator::recursive_directory_iterator(const path& p, directory_options, error_code& ec)
    : state_(nullptr) {
    DirFrame frame;
    if (!open_frame(p, &frame, ec)) return;
    RecState* rs = new RecState();
    rs->refs = 1;
    rs->pending = true;
    rs->frames.push_back(frame);
    state_ = rs;
}
recursive_directory_iterator::recursive_directory_iterator(const recursive_directory_iterator& o)
    : state_(share_rec(o.state_)) {}
recursive_directory_iterator::recursive_directory_iterator(recursive_directory_iterator&& o) : state_(o.state_) {
    o.state_ = nullptr;
}
recursive_directory_iterator& recursive_directory_iterator::operator=(const recursive_directory_iterator& o) {
    void* kept = share_rec(o.state_);
    release_rec(state_);
    state_ = kept;
    return *this;
}
recursive_directory_iterator& recursive_directory_iterator::operator=(recursive_directory_iterator&& o) {
    if (this != &o) {
        release_rec(state_);
        state_ = o.state_;
        o.state_ = nullptr;
    }
    return *this;
}
recursive_directory_iterator::~recursive_directory_iterator() { release_rec(state_); }
const directory_entry& recursive_directory_iterator::operator*() const {
    return static_cast<RecState*>(state_)->frames.back().entry;
}
const directory_entry* recursive_directory_iterator::operator->() const {
    return &static_cast<RecState*>(state_)->frames.back().entry;
}
int recursive_directory_iterator::depth() const {
    return static_cast<int>(static_cast<RecState*>(state_)->frames.size()) - 1;
}
void recursive_directory_iterator::disable_recursion_pending() { static_cast<RecState*>(state_)->pending = false; }
// [fs.rec.dir.itr.members] 21: into the current entry when it is a directory and recursion is pending, else to the next
// entry of the innermost directory, going back out of every directory that has ended.
recursive_directory_iterator& recursive_directory_iterator::increment(error_code& ec) {
    RecState* rs = static_cast<RecState*>(state_);
    ec.clear();
    if (rs == nullptr) return *this;
    const bool descend = rs->pending && rs->frames.back().entry_is_dir;
    rs->pending = true;
    if (descend) {
        DirFrame inner;
        const path sub = rs->frames.back().entry.path();
        if (open_frame(sub, &inner, ec)) {
            rs->frames.push_back(inner);
            return *this;
        }
        if (ec) return *this;
    }
    while (!rs->frames.empty()) {
        if (next_in_frame(&rs->frames.back(), ec)) return *this;
        if (ec) return *this;
        rs->frames.pop_back();
    }
    release_rec(rs);
    state_ = nullptr;
    return *this;
}
recursive_directory_iterator& recursive_directory_iterator::operator++() {
    error_code ec;
    return increment(ec);
}

}  // namespace filesystem
}  // namespace std
