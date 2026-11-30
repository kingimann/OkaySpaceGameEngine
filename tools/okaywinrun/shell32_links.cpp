// okay-winrun's shell32, second part: CommandLineToArgvW, SHGetKnownFolderPath and the Shell Link object
// (CLSID_ShellLink with IShellLinkW and IPersistFile), for programs that make shortcuts (OkayInstaller's probe,
// installer/windows/probe).
//
// Written from Microsoft's documentation:
//  * CommandLineToArgvW and "Parsing C++ command-line arguments": the first argument (the program) ends at the first
//    space or tab, or is everything between the first pair of quotes, with no escapes; after it, arguments are
//    separated by spaces and tabs, double quotes group, 2n backslashes before a quote give n backslashes and a group
//    mark, 2n+1 give n and a literal quote, other backslashes are literal, and "" inside a group is a literal quote. The
//    result is one block from LocalAlloc: the pointer array, then the strings.
//  * SHGetKnownFolderPath and the KNOWNFOLDERID list (the GUID of each folder answered below). okay-winrun has no
//    Windows profile, so each folder is a Linux folder under one base: $OKAY_WINRUN_ROOT, or /tmp/okay-winrun-<uid>
//    (Users/user/... for the person's folders, ProgramData, Program Files and Windows for the machine's). The folder is
//    created when asked for, as it always exists on Windows. The path is handed back from the COM task allocator.
//  * IShellLinkW (its method order: GetPath, GetIDList, SetIDList, GetDescription, SetDescription, GetWorkingDirectory,
//    SetWorkingDirectory, GetArguments, SetArguments, GetHotkey, SetHotkey, GetShowCmd, SetShowCmd, GetIconLocation,
//    SetIconLocation, SetRelativePath, Resolve, SetPath) and IPersistFile (GetClassID, IsDirty, Load, Save,
//    SaveCompleted, GetCurFile).
//  * [MS-SHLLINK] "Shell Link (.LNK) Binary File Format" for what Save writes and Load reads: the 76-byte
//    ShellLinkHeader (HeaderSize 0x4C, LinkCLSID 00021401-0000-0000-C000-000000000046, LinkFlags, IconIndex, ShowCommand),
//    a LinkInfo with a VolumeID (DRIVE_FIXED, empty label) and the target as LocalBasePath (ANSI) and
//    LocalBasePathUnicode (LinkInfoHeaderSize 0x24), the StringData NAME_STRING (the description), WORKING_DIR,
//    COMMAND_LINE_ARGUMENTS and ICON_LOCATION as counted UTF-16 strings (IsUnicode), and the TerminalBlock. No
//    LinkTargetIDList is written (that needs the shell namespace); Load skips one if a file has it.
// Our own code.
#include "com.hpp"
#include "files.hpp"
#include "handles.hpp"
#include "paths.hpp"
#include "text.hpp"
#include "winrun.hpp"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace okaywinrun {
namespace {

using DWORD = uint32_t;

// ---- CommandLineToArgvW ----

std::vector<std::u16string> SplitCommandLine(const char16_t* s) {
    std::vector<std::u16string> out;
    size_t i = 0;
    auto at = [&](size_t k) { return s[k]; };
    std::u16string prog;
    if (at(i) == u'"') {
        ++i;
        while (at(i) && at(i) != u'"') prog += at(i++);
        if (at(i)) ++i;
    } else {
        while (at(i) && at(i) != u' ' && at(i) != u'\t') prog += at(i++);
    }
    out.push_back(prog);
    for (;;) {
        while (at(i) == u' ' || at(i) == u'\t') ++i;
        if (!at(i)) break;
        std::u16string arg;
        bool group = false;
        while (at(i)) {
            const char16_t c = at(i);
            if (!group && (c == u' ' || c == u'\t')) break;
            if (c == u'\\') {
                size_t n = 0;
                while (at(i) == u'\\') { ++n; ++i; }
                if (at(i) == u'"') {
                    arg.append(n / 2, u'\\');
                    if (n % 2) { arg += u'"'; ++i; }
                } else {
                    arg.append(n, u'\\');
                }
                continue;
            }
            if (c == u'"') {
                if (group && at(i + 1) == u'"') { arg += u'"'; i += 2; continue; }
                group = !group;
                ++i;
                continue;
            }
            arg += c;
            ++i;
        }
        out.push_back(arg);
    }
    return out;
}

char16_t** WINAPI CommandLineToArgvW(const char16_t* line, int* count) {
    if (!count) { SetLastErrorValue(kErrorInvalidParameter); return nullptr; }
    std::vector<std::u16string> args;
    if (!line || !*line) args.push_back(Utf8ToUtf16(ProgramArguments().empty() ? std::string() : ProgramArguments()[0]));
    else args = SplitCommandLine(line);
    size_t bytes = (args.size() + 1) * sizeof(char16_t*);
    for (const auto& a : args) bytes += (a.size() + 1) * sizeof(char16_t);
    auto* block = static_cast<uint8_t*>(AllocBlock(0x40, bytes));
    if (!block) { SetLastErrorValue(kErrorNotEnoughMemory); return nullptr; }
    auto** ptrs = reinterpret_cast<char16_t**>(block);
    auto* text = reinterpret_cast<char16_t*>(block + (args.size() + 1) * sizeof(char16_t*));
    for (size_t k = 0; k < args.size(); ++k) {
        ptrs[k] = text;
        std::memcpy(text, args[k].c_str(), (args[k].size() + 1) * sizeof(char16_t));
        text += args[k].size() + 1;
    }
    ptrs[args.size()] = nullptr;
    *count = int(args.size());
    return ptrs;
}

// ---- SHGetKnownFolderPath ----

struct KnownFolder {
    Guid id;
    const char* rel;   // below the base folder
};
const KnownFolder kFolders[] = {
    {{0x5E6C858F, 0x0E22, 0x4760, {0x9A, 0xFE, 0xEA, 0x33, 0x17, 0xB6, 0x71, 0x73}}, "Users/user"},                   // Profile
    {{0xF1B32785, 0x6FBA, 0x4FCF, {0x9D, 0x55, 0x7B, 0x8E, 0x7F, 0x15, 0x70, 0x91}}, "Users/user/AppData/Local"},     // LocalAppData
    {{0x3EB685DB, 0x65F9, 0x4CF6, {0xA0, 0x3A, 0xE3, 0xEF, 0x65, 0x72, 0x9F, 0x3D}}, "Users/user/AppData/Roaming"},   // RoamingAppData
    {{0x5CD7AEE2, 0x2219, 0x4A67, {0xB8, 0x5D, 0x6C, 0x9C, 0xE1, 0x56, 0x60, 0xCB}}, "Users/user/AppData/Local/Programs"},  // UserProgramFiles
    {{0xB4BFCC3A, 0xDB2C, 0x424C, {0xB0, 0x29, 0x7F, 0xE9, 0x9A, 0x87, 0xC6, 0x41}}, "Users/user/Desktop"},           // Desktop
    {{0xFDD39AD0, 0x238F, 0x46AF, {0xAD, 0xB4, 0x6C, 0x85, 0x48, 0x03, 0x69, 0xC7}}, "Users/user/Documents"},         // Documents
    {{0xA77F5D77, 0x2E2B, 0x44C3, {0xA6, 0xA2, 0xAB, 0xA6, 0x01, 0x05, 0x4A, 0x51}},
     "Users/user/AppData/Roaming/Microsoft/Windows/Start Menu/Programs"},                                            // Programs
    {{0x905E63B6, 0xC1BF, 0x494E, {0xB2, 0x9C, 0x65, 0xB7, 0x32, 0xD3, 0xD2, 0x1A}}, "Program Files"},                // ProgramFiles
    {{0x7C5A40EF, 0xA0FB, 0x4BFC, {0x87, 0x4A, 0xC0, 0xF2, 0xE0, 0xB9, 0xFA, 0x8E}}, "Program Files (x86)"},          // ProgramFilesX86
    {{0x62AB5D82, 0xFDC1, 0x4DC3, {0xA9, 0xDD, 0x07, 0x0D, 0x1D, 0x49, 0x5D, 0x97}}, "ProgramData"},                  // ProgramData
    {{0x0139D44E, 0x6AFE, 0x49F2, {0x86, 0x90, 0x3D, 0xAF, 0xCA, 0xE6, 0xFF, 0xB8}},
     "ProgramData/Microsoft/Windows/Start Menu/Programs"},                                                           // CommonPrograms
    {{0xC4AA340D, 0xF20F, 0x4863, {0xAF, 0xEF, 0xF8, 0x7E, 0xF2, 0xE6, 0xBA, 0x25}}, "Users/Public/Desktop"},         // PublicDesktop
    {{0xF38BF404, 0x1D43, 0x42F2, {0x93, 0x05, 0x67, 0xDE, 0x0B, 0x28, 0xFC, 0x23}}, "Windows"},                      // Windows
};

std::string FolderBase() {
    const char* env = std::getenv("OKAY_WINRUN_ROOT");
    if (env && *env == '/') return env;
    return "/tmp/okay-winrun-" + std::to_string(static_cast<unsigned long>(getuid()));
}

bool MakeFolders(const std::string& path) {
    for (size_t k = 1; k <= path.size(); ++k) {
        if (k != path.size() && path[k] != '/') continue;
        const std::string part = path.substr(0, k);
        if (mkdir(part.c_str(), 0700) != 0 && errno != EEXIST) return false;
    }
    return true;
}

int32_t WINAPI SHGetKnownFolderPath(const Guid* id, DWORD, void*, char16_t** out) {
    if (!out) return E_INVALIDARG_;
    *out = nullptr;
    if (!id) return E_INVALIDARG_;
    for (const KnownFolder& f : kFolders) {
        if (!(f.id == *id)) continue;
        const std::string linux = FolderBase() + "/" + f.rel;
        if (!MakeFolders(linux)) return E_FAIL_;
        const std::u16string wide = WidePathFromLinux(linux);
        auto* copy = static_cast<char16_t*>(ComTaskAlloc((wide.size() + 1) * sizeof(char16_t)));
        if (!copy) return E_OUTOFMEMORY_;
        std::memcpy(copy, wide.c_str(), (wide.size() + 1) * sizeof(char16_t));
        *out = copy;
        return S_OK_;
    }
    return E_INVALIDARG_;   // a folder okay-winrun does not know (Microsoft: E_INVALIDARG for an unknown KNOWNFOLDERID)
}

// ---- the Shell Link object ----

constexpr Guid kCLSID_ShellLink = {0x00021401, 0x0000, 0x0000, {0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}};
constexpr Guid kIID_IShellLinkW = {0x000214F9, 0x0000, 0x0000, {0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}};
constexpr Guid kIID_IPersistFile = {0x0000010B, 0x0000, 0x0000, {0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}};
constexpr Guid kIID_IPersist = {0x0000010C, 0x0000, 0x0000, {0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}};
constexpr int32_t STG_E_FILENOTFOUND_ = static_cast<int32_t>(0x80030002);
constexpr int32_t STG_E_ACCESSDENIED_ = static_cast<int32_t>(0x80030005);

struct ShellLink;
// The IPersistFile face of a ShellLink: its own table, the owner one pointer away.
struct PersistFace {
    const void* const* vtbl;
    ShellLink* owner;
};
struct ShellLink : ComObject {
    PersistFace persist;
    std::u16string path, args, workDir, icon, description;
    int iconIndex = 0;
    int showCmd = 1;   // SW_SHOWNORMAL
    uint16_t hotkey = 0;
};

int32_t WINAPI LinkQueryInterface(ShellLink* self, const Guid* iid, void** out) {
    if (!out) return E_POINTER_;
    *out = nullptr;
    if (!iid) return E_INVALIDARG_;
    if (*iid == kIID_IUnknown || *iid == kIID_IShellLinkW) *out = self;
    else if (*iid == kIID_IPersistFile || *iid == kIID_IPersist) *out = &self->persist;
    else return E_NOINTERFACE_;
    self->refs.fetch_add(1);
    return S_OK_;
}
uint32_t WINAPI LinkAddRef(ShellLink* self) { return ComAddRef(self); }
uint32_t WINAPI LinkRelease(ShellLink* self) { return ComRelease(self); }

int32_t CopyOut(const std::u16string& s, char16_t* buf, int cch) {
    if (!buf || cch <= 0) return E_INVALIDARG_;
    const size_t n = std::min(s.size(), size_t(cch - 1));
    std::memcpy(buf, s.data(), n * sizeof(char16_t));
    buf[n] = 0;
    return S_OK_;
}
std::u16string In(const char16_t* s) { return s ? std::u16string(s) : std::u16string(); }

int32_t WINAPI GetPath(ShellLink* self, char16_t* buf, int cch, void* findData, DWORD) {
    if (findData) std::memset(findData, 0, 592);   // WIN32_FIND_DATAW: nothing found (we keep no file data)
    const int32_t r = CopyOut(self->path, buf, cch);
    return r == S_OK_ && self->path.empty() ? S_FALSE_ : r;
}
int32_t WINAPI GetIDList(ShellLink*, void** out) { if (out) *out = nullptr; return E_NOTIMPL_; }
int32_t WINAPI SetIDList(ShellLink*, const void*) { return E_NOTIMPL_; }
int32_t WINAPI GetDescription(ShellLink* self, char16_t* buf, int cch) { return CopyOut(self->description, buf, cch); }
int32_t WINAPI SetDescription(ShellLink* self, const char16_t* s) { self->description = In(s); return S_OK_; }
int32_t WINAPI GetWorkingDirectory(ShellLink* self, char16_t* buf, int cch) { return CopyOut(self->workDir, buf, cch); }
int32_t WINAPI SetWorkingDirectory(ShellLink* self, const char16_t* s) { self->workDir = In(s); return S_OK_; }
int32_t WINAPI GetArguments(ShellLink* self, char16_t* buf, int cch) { return CopyOut(self->args, buf, cch); }
int32_t WINAPI SetArguments(ShellLink* self, const char16_t* s) { self->args = In(s); return S_OK_; }
int32_t WINAPI GetHotkey(ShellLink* self, uint16_t* key) { if (!key) return E_POINTER_; *key = self->hotkey; return S_OK_; }
int32_t WINAPI SetHotkey(ShellLink* self, uint16_t key) { self->hotkey = key; return S_OK_; }
int32_t WINAPI GetShowCmd(ShellLink* self, int* cmd) { if (!cmd) return E_POINTER_; *cmd = self->showCmd; return S_OK_; }
int32_t WINAPI SetShowCmd(ShellLink* self, int cmd) { self->showCmd = cmd; return S_OK_; }
int32_t WINAPI GetIconLocation(ShellLink* self, char16_t* buf, int cch, int* index) {
    if (index) *index = self->iconIndex;
    return CopyOut(self->icon, buf, cch);
}
int32_t WINAPI SetIconLocation(ShellLink* self, const char16_t* s, int index) { self->icon = In(s); self->iconIndex = index; return S_OK_; }
int32_t WINAPI SetRelativePath(ShellLink*, const char16_t*, DWORD) { return S_OK_; }
int32_t WINAPI Resolve(ShellLink*, void*, DWORD) { return S_OK_; }
int32_t WINAPI SetPath(ShellLink* self, const char16_t* s) { self->path = In(s); return S_OK_; }

const void* const kLinkVtbl[] = {
    reinterpret_cast<const void*>(&LinkQueryInterface), reinterpret_cast<const void*>(&LinkAddRef),
    reinterpret_cast<const void*>(&LinkRelease),        reinterpret_cast<const void*>(&GetPath),
    reinterpret_cast<const void*>(&GetIDList),          reinterpret_cast<const void*>(&SetIDList),
    reinterpret_cast<const void*>(&GetDescription),     reinterpret_cast<const void*>(&SetDescription),
    reinterpret_cast<const void*>(&GetWorkingDirectory), reinterpret_cast<const void*>(&SetWorkingDirectory),
    reinterpret_cast<const void*>(&GetArguments),       reinterpret_cast<const void*>(&SetArguments),
    reinterpret_cast<const void*>(&GetHotkey),          reinterpret_cast<const void*>(&SetHotkey),
    reinterpret_cast<const void*>(&GetShowCmd),         reinterpret_cast<const void*>(&SetShowCmd),
    reinterpret_cast<const void*>(&GetIconLocation),    reinterpret_cast<const void*>(&SetIconLocation),
    reinterpret_cast<const void*>(&SetRelativePath),    reinterpret_cast<const void*>(&Resolve),
    reinterpret_cast<const void*>(&SetPath),
};

// -- the .lnk bytes ([MS-SHLLINK]) --

constexpr uint32_t kHasLinkInfo = 0x2, kHasName = 0x4, kHasWorkingDir = 0x10, kHasArguments = 0x20,
                   kHasIconLocation = 0x40, kIsUnicode = 0x80, kHasLinkTargetIdList = 0x1, kHasRelativePath = 0x8;

void Put16(std::vector<uint8_t>& b, uint32_t v) { b.push_back(uint8_t(v)); b.push_back(uint8_t(v >> 8)); }
void Put32(std::vector<uint8_t>& b, uint32_t v) { for (int k = 0; k < 4; ++k) b.push_back(uint8_t(v >> (8 * k))); }
void Set32(std::vector<uint8_t>& b, size_t at, uint32_t v) { for (int k = 0; k < 4; ++k) b[at + k] = uint8_t(v >> (8 * k)); }
void PutGuid(std::vector<uint8_t>& b, const Guid& g) {
    Put32(b, g.a);
    Put16(b, g.b);
    Put16(b, g.c);
    for (uint8_t x : g.d) b.push_back(x);
}

std::vector<uint8_t> LinkBytes(const ShellLink& l) {
    std::vector<uint8_t> b;
    uint32_t flags = kHasLinkInfo | kIsUnicode;
    if (!l.description.empty()) flags |= kHasName;
    if (!l.workDir.empty()) flags |= kHasWorkingDir;
    if (!l.args.empty()) flags |= kHasArguments;
    if (!l.icon.empty()) flags |= kHasIconLocation;
    // ShellLinkHeader: 76 bytes.
    Put32(b, 0x4C);
    PutGuid(b, kCLSID_ShellLink);
    Put32(b, flags);
    Put32(b, 0);                                   // FileAttributes
    for (int k = 0; k < 6; ++k) Put32(b, 0);       // CreationTime, AccessTime, WriteTime (unknown)
    Put32(b, 0);                                   // FileSize
    Put32(b, uint32_t(l.iconIndex));
    Put32(b, uint32_t(l.showCmd));
    Put16(b, l.hotkey);
    Put16(b, 0);
    Put32(b, 0);
    Put32(b, 0);
    // LinkInfo, header 0x24: VolumeID, LocalBasePath (ANSI; '?' for what ASCII cannot hold), CommonPathSuffix,
    // LocalBasePathUnicode, CommonPathSuffixUnicode.
    const size_t li = b.size();
    for (int k = 0; k < 9; ++k) Put32(b, 0);
    const size_t volume = b.size() - li;
    Put32(b, 17);    // VolumeIDSize: 16 bytes and the empty label's zero
    Put32(b, 3);     // DRIVE_FIXED
    Put32(b, 0);     // DriveSerialNumber
    Put32(b, 0x10);  // VolumeLabelOffset
    b.push_back(0);
    const size_t base = b.size() - li;
    for (char16_t c : l.path) b.push_back(c < 0x80 ? uint8_t(c) : uint8_t('?'));
    b.push_back(0);
    const size_t suffix = b.size() - li;
    b.push_back(0);
    const size_t baseW = b.size() - li;
    for (char16_t c : l.path) Put16(b, c);
    Put16(b, 0);
    const size_t suffixW = b.size() - li;
    Put16(b, 0);
    Set32(b, li + 0, uint32_t(b.size() - li));   // LinkInfoSize
    Set32(b, li + 4, 0x24);                       // LinkInfoHeaderSize
    Set32(b, li + 8, 0x1);                        // VolumeIDAndLocalBasePath
    Set32(b, li + 12, uint32_t(volume));
    Set32(b, li + 16, uint32_t(base));
    Set32(b, li + 20, 0);                         // CommonNetworkRelativeLinkOffset
    Set32(b, li + 24, uint32_t(suffix));
    Set32(b, li + 28, uint32_t(baseW));
    Set32(b, li + 32, uint32_t(suffixW));
    // StringData, in the order the format gives.
    auto str = [&](const std::u16string& s) {
        Put16(b, uint32_t(s.size()));
        for (char16_t c : s) Put16(b, c);
    };
    if (flags & kHasName) str(l.description);
    if (flags & kHasWorkingDir) str(l.workDir);
    if (flags & kHasArguments) str(l.args);
    if (flags & kHasIconLocation) str(l.icon);
    Put32(b, 0);   // TerminalBlock
    return b;
}

struct In8 {
    const std::vector<uint8_t>& b;
    size_t at = 0;
    bool ok = true;
    uint32_t U(size_t pos, int n) {
        if (pos + size_t(n) > b.size()) { ok = false; return 0; }
        uint32_t v = 0;
        for (int k = n - 1; k >= 0; --k) v = (v << 8) | b[pos + size_t(k)];
        return v;
    }
};

bool ParseLink(const std::vector<uint8_t>& bytes, ShellLink& l) {
    In8 r{bytes};
    if (r.U(0, 4) != 0x4C || bytes.size() < 0x4C) return false;
    const Guid want = kCLSID_ShellLink;
    std::vector<uint8_t> g;
    PutGuid(g, want);
    if (std::memcmp(bytes.data() + 4, g.data(), 16) != 0) return false;
    const uint32_t flags = r.U(20, 4);
    l.iconIndex = int(r.U(56, 4));
    l.showCmd = int(r.U(60, 4));
    l.hotkey = uint16_t(r.U(64, 2));
    size_t at = 0x4C;
    if (flags & kHasLinkTargetIdList) at += 2 + r.U(at, 2);   // skipped: we keep no shell namespace
    if (flags & kHasLinkInfo) {
        const size_t li = at;
        const uint32_t size = r.U(li, 4), header = r.U(li + 4, 4), liFlags = r.U(li + 8, 4);
        if (liFlags & 1) {
            if (header >= 0x24 && r.U(li + 28, 4)) {
                for (size_t p = li + r.U(li + 28, 4); r.ok; p += 2) {
                    const char16_t c = char16_t(r.U(p, 2));
                    if (!c) break;
                    l.path += c;
                }
            } else {
                for (size_t p = li + r.U(li + 16, 4); r.ok; ++p) {
                    const uint8_t c = uint8_t(r.U(p, 1));
                    if (!c) break;
                    l.path += char16_t(c);
                }
            }
        }
        at = li + size;
    }
    const bool wide = (flags & kIsUnicode) != 0;
    auto str = [&](std::u16string& out) {
        const uint32_t n = r.U(at, 2);
        at += 2;
        out.clear();
        for (uint32_t k = 0; k < n && r.ok; ++k) {
            out += wide ? char16_t(r.U(at, 2)) : char16_t(r.U(at, 1));
            at += wide ? 2 : 1;
        }
    };
    std::u16string relative;
    if (flags & kHasName) str(l.description);
    if (flags & kHasRelativePath) str(relative);
    if (flags & kHasWorkingDir) str(l.workDir);
    if (flags & kHasArguments) str(l.args);
    if (flags & kHasIconLocation) str(l.icon);
    return r.ok;
}

int32_t WINAPI FaceQueryInterface(PersistFace* self, const Guid* iid, void** out) { return LinkQueryInterface(self->owner, iid, out); }
uint32_t WINAPI FaceAddRef(PersistFace* self) { return ComAddRef(self->owner); }
uint32_t WINAPI FaceRelease(PersistFace* self) { return ComRelease(self->owner); }
int32_t WINAPI GetClassID(PersistFace*, Guid* out) { if (!out) return E_POINTER_; *out = kCLSID_ShellLink; return S_OK_; }
int32_t WINAPI IsDirty(PersistFace*) { return S_OK_; }
int32_t WINAPI Load(PersistFace* self, const char16_t* name, DWORD) {
    if (!name) return E_INVALIDARG_;
    FILE* f = std::fopen(LinuxPathFromWide(name).c_str(), "rb");
    if (!f) return STG_E_FILENOTFOUND_;
    std::vector<uint8_t> bytes;
    uint8_t buf[4096];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof buf, f)) > 0 && bytes.size() < (1u << 20)) bytes.insert(bytes.end(), buf, buf + n);
    std::fclose(f);
    ShellLink fresh;
    if (!ParseLink(bytes, fresh)) return E_FAIL_;
    ShellLink& l = *self->owner;
    l.path = fresh.path;
    l.args = fresh.args;
    l.workDir = fresh.workDir;
    l.icon = fresh.icon;
    l.iconIndex = fresh.iconIndex;
    l.description = fresh.description;
    l.showCmd = fresh.showCmd;
    l.hotkey = fresh.hotkey;
    return S_OK_;
}
int32_t WINAPI Save(PersistFace* self, const char16_t* name, int) {
    if (!name) return E_INVALIDARG_;   // saving to the file it was loaded from is not kept: always give a name
    const std::vector<uint8_t> bytes = LinkBytes(*self->owner);
    FILE* f = std::fopen(LinuxPathFromWide(name).c_str(), "wb");
    if (!f) return STG_E_ACCESSDENIED_;
    const bool ok = std::fwrite(bytes.data(), 1, bytes.size(), f) == bytes.size();
    return std::fclose(f) == 0 && ok ? S_OK_ : E_FAIL_;
}
int32_t WINAPI SaveCompleted(PersistFace*, const char16_t*) { return S_OK_; }
int32_t WINAPI GetCurFile(PersistFace*, char16_t** out) { if (out) *out = nullptr; return E_NOTIMPL_; }

const void* const kFaceVtbl[] = {
    reinterpret_cast<const void*>(&FaceQueryInterface), reinterpret_cast<const void*>(&FaceAddRef),
    reinterpret_cast<const void*>(&FaceRelease),        reinterpret_cast<const void*>(&GetClassID),
    reinterpret_cast<const void*>(&IsDirty),            reinterpret_cast<const void*>(&Load),
    reinterpret_cast<const void*>(&Save),               reinterpret_cast<const void*>(&SaveCompleted),
    reinterpret_cast<const void*>(&GetCurFile),
};

const Guid* const kLinkIids[] = {&kIID_IShellLinkW, nullptr};

int32_t CreateShellLink(const Guid& iid, void** out) {
    ShellLink* l = NewComObject<ShellLink>(kLinkVtbl, kLinkIids);
    l->persist.vtbl = kFaceVtbl;
    l->persist.owner = l;
    const int32_t hr = LinkQueryInterface(l, &iid, out);
    ComRelease(l);   // the new object's own reference; the caller holds the one QueryInterface gave
    return hr;
}
const ComClass gShellLinkClass(&kCLSID_ShellLink, &CreateShellLink);

#define X(name) {"shell32.dll", #name, reinterpret_cast<void*>(&name)}
const Export kShellLinkExports[] = {X(CommandLineToArgvW), X(SHGetKnownFolderPath)};
#undef X
const RegisterExports<sizeof(kShellLinkExports) / sizeof(kShellLinkExports[0])> gShellLinkExports(kShellLinkExports);

}  // namespace
}  // namespace okaywinrun
