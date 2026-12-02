// Symbolic links in okay-ms's std::filesystem (Round 45): creating them, telling a link from what it points at, and
// canonical and weakly_canonical, which follow them. A library member of its own (runtime/fs.cpp has the other
// operations), so only a program that uses one of these imports CreateSymbolicLinkW and GetFinalPathNameByHandleW.
// Written from ISO/IEC 14882 [fs.op.create.symlink], [fs.op.create.dir.symlk], [fs.op.is.symlink],
// [fs.op.canonical] and [fs.op.weakly.canonical] (what each reports in its error_code; a leading part that exists is
// made canonical, the rest appended and normalized), and Microsoft's public documentation of CreateSymbolicLinkW (the
// SYMBOLIC_LINK_FLAG_DIRECTORY and SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE flags), GetFileAttributesExW and
// FILE_ATTRIBUTE_REPARSE_POINT, FindFirstFileW (WIN32_FIND_DATAW's dwReserved0 holds the reparse tag;
// IO_REPARSE_TAG_SYMLINK), CreateFileW (FILE_FLAG_BACKUP_SEMANTICS opens a directory; a link is followed), and
// GetFinalPathNameByHandleW (the "\\?\" and "\\?\UNC\" forms of the name it gives). No code from any other project.
// Own simplifications:
// - A link whose creation is reported as done but is not there afterwards (Wine 9's CreateSymbolicLinkW returns TRUE
//   and makes nothing) is reported as ERROR_NOT_SUPPORTED, as on a system without links.
// - A link to a missing file counts as a part that does not exist (CreateFileW reports the file as not found), so
//   weakly_canonical appends the rest unresolved there, as [fs.op.status] has status() report not_found for it.
#include <filesystem>
#include <string>
#include <vector>

extern "C" {
__declspec(dllimport) int GetFileAttributesExW(const wchar_t* name, int level, void* info);
__declspec(dllimport) unsigned char CreateSymbolicLinkW(const wchar_t* link, const wchar_t* target, unsigned int flags);
__declspec(dllimport) void* FindFirstFileW(const wchar_t* pattern, void* data);
__declspec(dllimport) int FindClose(void* find);
__declspec(dllimport) int FindNextFileW(void* find, void* data);
__declspec(dllimport) void* CreateFileW(const wchar_t* name, unsigned int access, unsigned int share, void* security,
                                        unsigned int disposition, unsigned int flags, void* template_file);
__declspec(dllimport) unsigned int GetFinalPathNameByHandleW(void* file, wchar_t* buffer, unsigned int size,
                                                             unsigned int flags);
__declspec(dllimport) int CloseHandle(void* handle);
__declspec(dllimport) unsigned int GetLastError();
}

namespace std {
namespace filesystem {

namespace {

const unsigned int kAttrReparse = 0x400;           // FILE_ATTRIBUTE_REPARSE_POINT
const unsigned int kTagSymlink = 0xA000000Cu;      // IO_REPARSE_TAG_SYMLINK
const unsigned int kLinkDirectory = 0x1;           // SYMBOLIC_LINK_FLAG_DIRECTORY
const unsigned int kLinkUnprivileged = 0x2;        // SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE
const unsigned int kErrFileNotFound = 2;
const unsigned int kErrPathNotFound = 3;
const unsigned int kErrNotSupported = 50;
const unsigned int kErrInvalidParameter = 87;
const unsigned int kErrInvalidName = 123;
const unsigned int kErrBadNetPath = 53;
const unsigned int kErrNotReady = 21;
const unsigned int kShareAll = 0x7;                // FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE
const unsigned int kOpenExisting = 3;
const unsigned int kBackupSemantics = 0x02000000;  // FILE_FLAG_BACKUP_SEMANTICS
void* const kInvalidHandle = (void*)~0ull;

struct AttrData {  // WIN32_FILE_ATTRIBUTE_DATA (36 bytes)
    unsigned int attrs;
    unsigned int times[6];
    unsigned int size_hi, size_lo;
};
struct FindData {  // WIN32_FIND_DATAW
    unsigned int attrs;
    unsigned int times[6];
    unsigned int size_hi, size_lo;
    unsigned int reserved0, reserved1;
    wchar_t name[260];
    wchar_t short_name[14];
};

void set_error(error_code& ec, unsigned int code) { ec.assign((int)code, system_category()); }

bool missing(unsigned int code) {
    return code == kErrFileNotFound || code == kErrPathNotFound || code == kErrInvalidName || code == kErrBadNetPath ||
           code == kErrNotReady;
}

// The entry itself (a link is not followed): its attributes, or false.
bool own_attributes(const std::wstring& p, unsigned int* attrs) {
    AttrData a;
    if (GetFileAttributesExW(p.c_str(), 0, &a) == 0) return false;
    *attrs = a.attrs;
    return true;
}

// The name of the file p leads to, every link on the way followed (GetFinalPathNameByHandleW), without the "\\?\"
// prefix; false with the Win32 error in *code.
bool final_name(const std::wstring& p, std::wstring* out, unsigned int* code) {
    void* h = CreateFileW(p.c_str(), 0, kShareAll, nullptr, kOpenExisting, kBackupSemantics, nullptr);
    if (h == kInvalidHandle) {
        *code = GetLastError();
        return false;
    }
    std::vector<wchar_t> buf(300, 0);
    unsigned int n = GetFinalPathNameByHandleW(h, buf.data(), static_cast<unsigned int>(buf.size()), 0);
    if (n >= buf.size()) {
        buf.assign(n + 1, 0);
        n = GetFinalPathNameByHandleW(h, buf.data(), static_cast<unsigned int>(buf.size()), 0);
    }
    if (n == 0 || n >= buf.size()) {
        *code = GetLastError();
        CloseHandle(h);
        return false;
    }
    CloseHandle(h);
    std::wstring name(buf.data(), n);
    const std::wstring unc = L"\\\\?\\UNC\\";
    const std::wstring local = L"\\\\?\\";
    if (name.compare(0, unc.size(), unc) == 0) name = L"\\\\" + name.substr(unc.size());
    else if (name.compare(0, local.size(), local) == 0) name = name.substr(local.size());
    *out = name;
    return true;
}

bool is_separator(wchar_t c) { return c == L'\\' || c == L'/'; }

void make_link(const path& target, const path& link, error_code& ec, unsigned int flags) {
    if (CreateSymbolicLinkW(link.c_str(), target.c_str(), flags | kLinkUnprivileged) == 0) {
        unsigned int code = GetLastError();
        // A system older than the flag refuses it as an invalid parameter: once more without it.
        if (code == kErrInvalidParameter && CreateSymbolicLinkW(link.c_str(), target.c_str(), flags) != 0) code = 0;
        if (code != 0) {
            set_error(ec, code);
            return;
        }
    }
    unsigned int attrs = 0;
    if (!own_attributes(std::wstring(link.c_str()), &attrs) || (attrs & kAttrReparse) == 0) {
        set_error(ec, kErrNotSupported);  // reported as made, but not there (own simplification, see the top)
        return;
    }
    ec.clear();
}

}  // namespace

void create_symlink(const path& target, const path& link, error_code& ec) { make_link(target, link, ec, 0); }
void create_symlink(const path& target, const path& link) {
    error_code ec;
    create_symlink(target, link, ec);
}
void create_directory_symlink(const path& target, const path& link, error_code& ec) {
    make_link(target, link, ec, kLinkDirectory);
}
void create_directory_symlink(const path& target, const path& link) {
    error_code ec;
    create_directory_symlink(target, link, ec);
}

// [fs.op.is.symlink]: the entry itself is a symbolic link (a reparse point whose tag is IO_REPARSE_TAG_SYMLINK).
bool is_symlink(const path& p, error_code& ec) {
    unsigned int attrs = 0;
    if (!own_attributes(std::wstring(p.c_str()), &attrs)) {
        const unsigned int code = GetLastError();
        if (missing(code)) ec.clear();
        else set_error(ec, code);
        return false;
    }
    ec.clear();
    if ((attrs & kAttrReparse) == 0) return false;
    FindData fd;
    void* f = FindFirstFileW(p.c_str(), &fd);
    if (f == kInvalidHandle) return false;
    FindClose(f);
    return fd.reserved0 == kTagSymlink;
}
bool is_symlink(const path& p) {
    error_code ec;
    return is_symlink(p, ec);
}

// [fs.op.symlink.status] (Round 47): a symbolic link is file_type::symlink; anything else is what status() says (status
// follows only links, so for an entry that is not one the two agree).
file_status symlink_status(const path& p, error_code& ec) {
    if (is_symlink(p, ec)) return file_status(file_type::symlink);
    return status(p, ec);
}
file_status symlink_status(const path& p) {
    error_code ec;
    return symlink_status(p, ec);
}

// [fs.op.canonical]: the absolute path of an existing file with every link followed and no "." or "..".
path canonical(const path& p, error_code& ec) {
    const path a = absolute(p, ec);
    if (ec) return path();
    std::wstring name;
    unsigned int code = 0;
    if (!final_name(std::wstring(a.lexically_normal().c_str()), &name, &code)) {
        set_error(ec, code);
        return path();
    }
    ec.clear();
    return path(name).lexically_normal();
}

path canonical(const path& p) {
    error_code ec;
    return canonical(p, ec);
}

// [fs.op.weakly.canonical]: the longest leading part that exists made canonical (links followed), the rest appended,
// the whole normalized.
path weakly_canonical(const path& p, error_code& ec) {
    ec.clear();
    if (p.empty()) return path();
    const path a = absolute(p, ec);
    if (ec) return path();
    const std::wstring full(a.lexically_normal().c_str());
    // Where the root ends ("C:\", "\\server\share\"): the parts after it are tried, the longest first.
    size_t root = 0;
    if (full.size() >= 2 && full[1] == L':') root = full.size() > 2 && is_separator(full[2]) ? 3 : 2;
    else if (full.size() >= 2 && is_separator(full[0]) && is_separator(full[1])) {
        size_t seps = 0;
        root = full.size();
        for (size_t i = 2; i < full.size(); ++i)
            if (is_separator(full[i]) && ++seps == 2) {
                root = i + 1;
                break;
            }
    }
    size_t end = full.size();
    while (end > 0 && is_separator(full[end - 1]) && end > root) --end;
    for (;;) {
        std::wstring name;
        unsigned int code = 0;
        const std::wstring head = full.substr(0, end);
        if (end > 0 && final_name(head, &name, &code)) {
            path out(name);
            if (end < full.size()) {
                size_t from = end;
                while (from < full.size() && is_separator(full[from])) ++from;
                if (from < full.size()) out /= path(full.substr(from));
            }
            return out.lexically_normal();
        }
        if (end > 0 && !missing(code)) {
            // Not "does not exist" but an error (a link that leads back to itself: ERROR_CANT_RESOLVE_FILENAME):
            // [fs.op.weakly.canonical] reports it, as status() would.
            set_error(ec, code);
            return path();
        }
        if (end <= root) break;
        // Drop the last part of the head.
        size_t cut = end;
        while (cut > root && !is_separator(full[cut - 1])) --cut;
        while (cut > root && is_separator(full[cut - 1])) --cut;
        if (cut < root) cut = root;
        end = cut;
        if (end == 0) break;
    }
    return a.lexically_normal();
}
path weakly_canonical(const path& p) {
    error_code ec;
    return weakly_canonical(p, ec);
}

}  // namespace filesystem
}  // namespace std

// _wfindfirst64, _wfindnext64 and _findclose (Round 47; Microsoft's C runtime reference: the pages of these functions and
// of _wfinddata64_t; shared/LongPathForm.hpp's ListDir). Written on FindFirstFileW, FindNextFileW and FindClose: the
// handle is the search's own handle (own choice), -1 when there is none. The times are FILETIMEs (100-nanosecond steps
// since 1601-01-01 UTC) made __time64_t seconds since 1970-01-01 UTC (11,644,473,600 seconds apart); attrib keeps the
// file attributes (the _A_ values are the same bits).
namespace {
struct FindData64 {  // _wfinddata64_t, as <io.h> has it
    unsigned attrib;
    long long time_create;
    long long time_access;
    long long time_write;
    long long size;
    wchar_t name[260];
};
struct Win32Find {  // WIN32_FIND_DATAW
    unsigned int attrs;
    unsigned int times[6];
    unsigned int size_hi, size_lo;
    unsigned int reserved0, reserved1;
    wchar_t name[260];
    wchar_t short_name[14];
};
long long unix_seconds(unsigned int lo, unsigned int hi) {
    const unsigned long long ft = (static_cast<unsigned long long>(hi) << 32) | lo;
    return static_cast<long long>(ft / 10000000ULL) - 11644473600LL;
}
void fill_find(const Win32Find& w, FindData64* out) {
    out->attrib = w.attrs;
    out->time_create = unix_seconds(w.times[0], w.times[1]);
    out->time_access = unix_seconds(w.times[2], w.times[3]);
    out->time_write = unix_seconds(w.times[4], w.times[5]);
    out->size = static_cast<long long>((static_cast<unsigned long long>(w.size_hi) << 32) | w.size_lo);
    int i = 0;
    for (; i < 259 && w.name[i] != 0; ++i) out->name[i] = w.name[i];
    out->name[i] = 0;
}
}  // namespace

extern "C" long long _wfindfirst64(const wchar_t* filespec, FindData64* fileinfo) {
    Win32Find w;
    void* h = FindFirstFileW(filespec, &w);
    if (h == reinterpret_cast<void*>(static_cast<long long>(-1))) return -1;
    fill_find(w, fileinfo);
    return reinterpret_cast<long long>(h);
}
extern "C" int _wfindnext64(long long handle, FindData64* fileinfo) {
    Win32Find w;
    if (FindNextFileW(reinterpret_cast<void*>(handle), &w) == 0) return -1;
    fill_find(w, fileinfo);
    return 0;
}
extern "C" int _findclose(long long handle) { return FindClose(reinterpret_cast<void*>(handle)) != 0 ? 0 : -1; }
