// okay::hw, the OS part: CPU registers, cores, memory, OS version and restrictions, storage, and the process-wide
// snapshot. The GPU part is HardwareGpu.cpp; decoding and text are HardwareModel.cpp.
//
// Written from: Intel SDM vol. 2A (CPUID, XGETBV); Microsoft's Win32 documentation (GetActiveProcessorCount,
// GetLogicalProcessorInformationEx with RelationProcessorCore, GlobalMemoryStatusEx, RtlGetVersion, RegGetValueW on
// HKLM\SOFTWARE\Microsoft\Windows NT\CurrentVersion, IsWow64Process2, GetNativeSystemInfo, GetProcessMitigationPolicy
// with ProcessDynamicCodePolicy, GetTokenInformation with TokenIsAppContainer, GetDiskFreeSpaceExW,
// GetVolumePathNameW, GetVolumeNameForVolumeMountPointW, GetDriveTypeW, IOCTL_STORAGE_QUERY_PROPERTY with
// StorageDeviceProperty and StorageDeviceSeekPenaltyProperty); Linux: sysconf(3), uname(2), statvfs(3), proc(5)
// /proc/meminfo and /proc/cpuinfo, sysfs-devices-system-cpu (topology/core_id, physical_package_id), sysfs-block
// (queue/rotational, removable, slaves), os-release(5). No code from another project.
#include "okay/Platform/Hardware.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <set>
#include <sstream>

#if defined(_WIN32)
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <windows.h>
#  if defined(_MSC_VER) && !defined(__clang__)
#    include <intrin.h>
#  endif
#elif defined(__EMSCRIPTEN__)
#  include <unistd.h>
#else
#  include <sys/stat.h>
#  include <sys/statvfs.h>
#  if defined(__linux__)
#    include <sys/sysmacros.h>   // major()/minor(): Linux only
#  endif
#  include <sys/utsname.h>
#  include <dirent.h>
#  include <unistd.h>
#  include <climits>
#  include <cstdlib>
#endif

namespace okay::hw {

// ---- cpuid ----------------------------------------------------------------------------------------------------
#if defined(__x86_64__) || defined(__i386__) || defined(_M_X64) || defined(_M_IX86)
#  define OKAY_HW_X86 1
namespace {
// Inline assembly, not <cpuid.h>: that header's __cpuid macro clashes with MinGW's <intrin.h> (see Crypto/Sha256.hpp).
inline void Cpuid(std::uint32_t leaf, std::uint32_t sub, CpuidRegs& r) {
#  if defined(_MSC_VER) && !defined(__clang__)
    int v[4];
    __cpuidex(v, (int)leaf, (int)sub);
    r.a = (std::uint32_t)v[0]; r.b = (std::uint32_t)v[1]; r.c = (std::uint32_t)v[2]; r.d = (std::uint32_t)v[3];
#  else
    __asm__ __volatile__("cpuid" : "=a"(r.a), "=b"(r.b), "=c"(r.c), "=d"(r.d) : "0"(leaf), "2"(sub));
#  endif
}
inline std::uint64_t Xgetbv0() {
#  if defined(_MSC_VER) && !defined(__clang__)
    return (std::uint64_t)_xgetbv(0);
#  else
    std::uint32_t lo = 0, hi = 0;
    __asm__ __volatile__(".byte 0x0f, 0x01, 0xd0" : "=a"(lo), "=d"(hi) : "c"(0));   // XGETBV with ECX = 0
    return ((std::uint64_t)hi << 32) | lo;
#  endif
}
} // namespace
#endif

CpuidDump ReadCpuid() {
    CpuidDump d;
#if defined(OKAY_HW_X86)
    d.valid = true;
    Cpuid(0, 0, d.leaf0);
    if (d.leaf0.a >= 1) Cpuid(1, 0, d.leaf1);
    if (d.leaf0.a >= 7) {
        Cpuid(7, 0, d.leaf7);
        if (d.leaf7.a >= 1) Cpuid(7, 1, d.leaf7s1);
    }
    Cpuid(0x80000000u, 0, d.ext0);
    if (d.ext0.a >= 0x80000001u) Cpuid(0x80000001u, 0, d.ext1);
    if (d.ext0.a >= 0x80000004u)
        for (std::uint32_t i = 0; i < 3; ++i) Cpuid(0x80000002u + i, 0, d.brand[i]);
    if ((d.leaf1.c >> 27) & 1u) d.xcr0 = Xgetbv0();   // only when the OS set CR4.OSXSAVE, else XGETBV faults
#endif
    return d;
}

namespace {

const char* BuildArch() {
#if defined(__x86_64__) || defined(_M_X64)
    return "x86-64";
#elif defined(__i386__) || defined(_M_IX86)
    return "x86";
#elif defined(__aarch64__) || defined(_M_ARM64)
    return "arm64";
#elif defined(__arm__) || defined(_M_ARM)
    return "arm";
#elif defined(__EMSCRIPTEN__) || defined(__wasm32__)
    return "wasm32";
#else
    return "unknown";
#endif
}

#if defined(_WIN32)
std::wstring Widen(const std::string& s) {
    if (s.empty()) return std::wstring();
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    std::wstring w((std::size_t)(n > 0 ? n : 0), L'\0');
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), w.data(), n);
    return w;
}
std::string Narrow(const wchar_t* w) {
    if (!w || !*w) return std::string();
    const int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    if (n <= 1) return std::string();
    std::string s((std::size_t)n - 1, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w, -1, s.data(), n, nullptr, nullptr);
    return s;
}
template <class F> F Proc(const wchar_t* module, const char* name) {
    HMODULE m = GetModuleHandleW(module);
    return m ? reinterpret_cast<F>(reinterpret_cast<void*>(GetProcAddress(m, name))) : nullptr;
}
std::string RegString(const wchar_t* value) {
    // RegGetValueW from advapi32, looked up at run time so okay_platform needs no extra link library.
    using RegGetValueFn = LONG(WINAPI*)(HKEY, LPCWSTR, LPCWSTR, DWORD, LPDWORD, PVOID, LPDWORD);
    HMODULE adv = LoadLibraryW(L"advapi32.dll");
    if (!adv) return std::string();
    auto fn = reinterpret_cast<RegGetValueFn>(reinterpret_cast<void*>(GetProcAddress(adv, "RegGetValueW")));
    std::string out;
    if (fn) {
        wchar_t buf[256]; DWORD size = sizeof(buf);
        if (fn(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", value, 0x00000002 /*RRF_RT_REG_SZ*/,
               nullptr, buf, &size) == ERROR_SUCCESS) {
            buf[255] = 0;
            out = Narrow(buf);
        }
    }
    FreeLibrary(adv);
    return out;
}
const char* MachineName(unsigned short m) {
    switch (m) {   // IMAGE_FILE_MACHINE_*
        case 0x8664: return "x86-64";
        case 0x014c: return "x86";
        case 0xAA64: return "arm64";
        case 0x01c4: return "arm";
        default: return nullptr;
    }
}
#elif !defined(__EMSCRIPTEN__)
std::string ReadFirstLine(const std::string& path) {
    std::ifstream f(path);
    std::string line;
    if (f) std::getline(f, line);
    return line;
}
int ReadInt(const std::string& path, int fallback) {
    const std::string s = ReadFirstLine(path);
    if (s.empty()) return fallback;
    char* end = nullptr;
    const long v = std::strtol(s.c_str(), &end, 0);
    return end == s.c_str() ? fallback : (int)v;
}
#endif

void FillCores(CpuInfo& c) {
    c.logicalThreads = LogicalThreads();
#if defined(_WIN32)
    using GlpiFn = BOOL(WINAPI*)(int, void*, DWORD*);   // GetLogicalProcessorInformationEx (Windows 7+)
    if (auto fn = Proc<GlpiFn>(L"kernel32.dll", "GetLogicalProcessorInformationEx")) {
        DWORD len = 0;
        fn(0 /*RelationProcessorCore*/, nullptr, &len);
        if (len > 0 && len < (1u << 24)) {
            std::string buf(len, '\0');
            if (fn(0, buf.data(), &len)) {
                // Each record starts with { LOGICAL_PROCESSOR_RELATIONSHIP Relationship; DWORD Size; ... }.
                int cores = 0;
                for (DWORD off = 0; off + 8 <= len;) {
                    DWORD rel = 0, size = 0;
                    std::memcpy(&rel, buf.data() + off, 4);
                    std::memcpy(&size, buf.data() + off + 4, 4);
                    if (size == 0) break;
                    if (rel == 0) ++cores;
                    off += size;
                }
                c.physicalCores = cores;
            }
        }
    }
#elif !defined(__EMSCRIPTEN__)
    // One (package, core) pair per physical core.
    std::set<std::pair<int, int>> cores;
    for (int i = 0; i < 4096; ++i) {
        const std::string cpu = "/sys/devices/system/cpu/cpu" + std::to_string(i);
        struct stat st;
        if (stat(cpu.c_str(), &st) != 0) break;              // cpu0..cpuN-1 are numbered without gaps
        const int core = ReadInt(cpu + "/topology/core_id", -1);
        if (core < 0) continue;                               // an offline CPU has no topology folder
        cores.insert({ReadInt(cpu + "/topology/physical_package_id", 0), core});
    }
    c.physicalCores = (int)cores.size();
#endif
    if (c.physicalCores <= 0) c.physicalCores = c.logicalThreads;   // unknown: say one thread per core
}

void FillArch(CpuInfo& c) {
    c.arch = BuildArch();
    c.nativeArch = c.arch;
#if defined(_WIN32)
    using IsWow64Process2Fn = BOOL(WINAPI*)(HANDLE, USHORT*, USHORT*);   // Windows 10 1511+
    if (auto fn = Proc<IsWow64Process2Fn>(L"kernel32.dll", "IsWow64Process2")) {
        USHORT proc = 0, native = 0;
        if (fn(GetCurrentProcess(), &proc, &native))
            if (const char* n = MachineName(native)) c.nativeArch = n;
    } else {
        SYSTEM_INFO si; GetNativeSystemInfo(&si);
        if (si.wProcessorArchitecture == 9) c.nativeArch = "x86-64";        // PROCESSOR_ARCHITECTURE_AMD64
        else if (si.wProcessorArchitecture == 12) c.nativeArch = "arm64";   // PROCESSOR_ARCHITECTURE_ARM64
    }
#elif !defined(__EMSCRIPTEN__)
    struct utsname u;
    if (uname(&u) == 0) {
        const std::string m = u.machine;
        if (m == "x86_64" || m == "amd64") c.nativeArch = "x86-64";
        else if (m == "aarch64" || m == "arm64") c.nativeArch = "arm64";
        else if (m.rfind("arm", 0) == 0) c.nativeArch = "arm";
        else if (m.size() == 4 && m[0] == 'i' && m.substr(2) == "86") c.nativeArch = "x86";
    }
#endif
}

void FillCpuFallbackName(CpuInfo& c) {
#if !defined(_WIN32) && !defined(__EMSCRIPTEN__)
    if (!c.brand.empty()) return;   // non-x86: the kernel's "model name" / "Hardware" line
    std::ifstream f("/proc/cpuinfo");
    std::string line;
    while (std::getline(f, line)) {
        const std::size_t colon = line.find(':');
        if (colon == std::string::npos) continue;
        std::string key = line.substr(0, colon);
        while (!key.empty() && (key.back() == ' ' || key.back() == '\t')) key.pop_back();
        if (key == "model name" || key == "Hardware" || key == "Model") {
            std::string v = line.substr(colon + 1);
            while (!v.empty() && v.front() == ' ') v.erase(v.begin());
            if (!v.empty()) { c.brand = v; return; }
        }
    }
#else
    (void)c;
#endif
}

void FillOs(OsInfo& o, const CpuInfo& cpu) {
    o.is64Bit = cpu.nativeArch == "x86-64" || cpu.nativeArch == "arm64";
#if defined(OKAY_XBOX_UWP)
    o.family = "Xbox (UWP)";
    o.canGenerateCode = false;
    o.sandboxedStoreApp = true;
#elif defined(_WIN32)
    o.family = "Windows";
#elif defined(__EMSCRIPTEN__)
    o.family = "Web";
    o.canGenerateCode = false;
    o.sandboxedStoreApp = true;
#elif defined(__APPLE__)
    o.family = "macOS";
#elif defined(__linux__)
    o.family = "Linux";
#else
    o.family = "Unknown";
#endif

#if defined(_WIN32)
    struct OsVersionW {   // RTL_OSVERSIONINFOW
        ULONG size, major, minor, build, platform;
        WCHAR csd[128];
    } v{};
    v.size = sizeof(v);
    using RtlGetVersionFn = LONG(WINAPI*)(OsVersionW*);   // RtlGetVersion does not lie about the version
    if (auto fn = Proc<RtlGetVersionFn>(L"ntdll.dll", "RtlGetVersion"); fn && fn(&v) == 0) {
        o.major = (int)v.major; o.minor = (int)v.minor; o.build = (int)v.build;
    }
    char ver[48]; std::snprintf(ver, sizeof(ver), "%d.%d.%d", o.major, o.minor, o.build);
    o.version = ver;
#  if !defined(OKAY_XBOX_UWP)
    std::string product = RegString(L"ProductName");   // "Windows 10 Pro" (still "Windows 10" on Windows 11)
    if (o.major == 10 && o.build >= 22000) {           // Windows 11 is build 22000 and later
        const std::size_t p = product.find("Windows 10");
        if (p != std::string::npos) product.replace(p, 10, "Windows 11");
    }
    const std::string display = RegString(L"DisplayVersion");   // "24H2" (Windows 10 20H2 and later)
    o.name = product.empty() ? "Windows " + o.version : product;
    if (!display.empty()) o.name += " " + display;
#  else
    o.name = "Xbox / Windows " + o.version;
#  endif
    o.wine = Proc<void*>(L"ntdll.dll", "wine_get_version") != nullptr;

    std::string restr;
    // Windows' dynamic-code mitigation (set by a launcher or by policy) forbids executable memory made at run time.
    struct DynamicCodePolicy { DWORD flags; };   // PROCESS_MITIGATION_DYNAMIC_CODE_POLICY: bit 0 ProhibitDynamicCode
    using GetPolicyFn = BOOL(WINAPI*)(HANDLE, int, PVOID, SIZE_T);
    if (auto fn = Proc<GetPolicyFn>(L"kernel32.dll", "GetProcessMitigationPolicy")) {   // Windows 8+
        DynamicCodePolicy p{};
        if (fn(GetCurrentProcess(), 2 /*ProcessDynamicCodePolicy*/, &p, sizeof(p)) && (p.flags & 1u)) {
            o.canGenerateCode = false;
            restr = "dynamic code prohibited by Windows policy";
        }
    }
    // An AppContainer (store app, or a sandbox that started us) limits files, registry and processes.
    using OpenTokenFn = BOOL(WINAPI*)(HANDLE, DWORD, PHANDLE);
    using GetTokenInfoFn = BOOL(WINAPI*)(HANDLE, int, LPVOID, DWORD, PDWORD);
    if (HMODULE adv = LoadLibraryW(L"advapi32.dll")) {
        auto open = reinterpret_cast<OpenTokenFn>(reinterpret_cast<void*>(GetProcAddress(adv, "OpenProcessToken")));
        auto info = reinterpret_cast<GetTokenInfoFn>(reinterpret_cast<void*>(GetProcAddress(adv, "GetTokenInformation")));
        HANDLE tok = nullptr;
        if (open && info && open(GetCurrentProcess(), TOKEN_QUERY, &tok)) {
            DWORD isAc = 0, got = 0;
            if (info(tok, 29 /*TokenIsAppContainer*/, &isAc, sizeof(isAc), &got) && isAc) o.sandboxedStoreApp = true;
            CloseHandle(tok);
        }
        FreeLibrary(adv);
    }
    if (o.sandboxedStoreApp) restr += std::string(restr.empty() ? "" : "; ") + "store / AppContainer app: limited file and process access";
#  if defined(OKAY_XBOX_UWP)
    restr += std::string(restr.empty() ? "" : "; ") + "UWP: no run-time code generation";
#  endif
    o.restrictions = restr;
#elif defined(__EMSCRIPTEN__)
    o.name = "Web browser (WebAssembly)";
    o.restrictions = "browser: no run-time native code, no threads unless the page allows them, files only through the page";
#else
    struct utsname u;
    if (uname(&u) == 0) {
        o.version = u.release;
        std::sscanf(u.release, "%d.%d.%d", &o.major, &o.minor, &o.build);
    }
    for (const char* path : {"/etc/os-release", "/usr/lib/os-release"}) {
        std::ifstream f(path);
        std::string line;
        while (std::getline(f, line)) {
            if (line.rfind("PRETTY_NAME=", 0) != 0) continue;
            std::string v = line.substr(12);
            if (v.size() >= 2 && (v.front() == '"' || v.front() == '\'')) v = v.substr(1, v.size() - 2);
            o.name = v;
            break;
        }
        if (!o.name.empty()) break;
    }
    if (o.name.empty()) o.name = o.family;
#endif
}

#if defined(_WIN32)
// IOCTL_STORAGE_QUERY_PROPERTY and its structures, as documented in winioctl.h (spelled out so old MinGW headers work).
constexpr DWORD kIoctlStorageQueryProperty = 0x002D1400;   // CTL_CODE(IOCTL_STORAGE_BASE 0x2d, 0x500, METHOD_BUFFERED, FILE_ANY_ACCESS)
struct PropertyQuery { int propertyId; int queryType; BYTE extra[1]; };   // STORAGE_PROPERTY_QUERY
struct DeviceDescriptorHead {                                           // STORAGE_DEVICE_DESCRIPTOR, the fixed part
    DWORD version, size; BYTE deviceType, deviceTypeModifier, removableMedia, commandQueueing;
    DWORD vendorIdOffset, productIdOffset, productRevisionOffset, serialNumberOffset; int busType; DWORD rawPropertiesLength;
};
struct SeekPenaltyDescriptor { DWORD version, size; BOOLEAN incursSeekPenalty; };   // DEVICE_SEEK_PENALTY_DESCRIPTOR

DriveKind QueryWindowsDriveKind(const std::wstring& wpath) {
    wchar_t root[MAX_PATH + 1] = {0};
    if (!GetVolumePathNameW(wpath.c_str(), root, MAX_PATH)) return DriveKind::Unknown;
    switch (GetDriveTypeW(root)) {
        case DRIVE_REMOTE: return DriveKind::Network;
        case DRIVE_RAMDISK: return DriveKind::Ram;
        case DRIVE_REMOVABLE: return DriveKind::Usb;
        default: break;
    }
    wchar_t vol[MAX_PATH + 1] = {0};   // "\\?\Volume{GUID}\" -> without the last '\' it opens the volume device
    if (!GetVolumeNameForVolumeMountPointW(root, vol, MAX_PATH)) return DriveKind::Unknown;
    std::wstring dev = vol;
    if (!dev.empty() && dev.back() == L'\\') dev.pop_back();
    // Access 0: asks only for device attributes, which needs no administrator rights.
    HANDLE h = CreateFileW(dev.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return DriveKind::Unknown;
    DriveKind kind = DriveKind::Unknown;
    DWORD got = 0;
    PropertyQuery q{}; q.propertyId = 0 /*StorageDeviceProperty*/; q.queryType = 0 /*PropertyStandardQuery*/;
    DeviceDescriptorHead dd{};
    if (DeviceIoControl(h, kIoctlStorageQueryProperty, &q, sizeof(q), &dd, sizeof(dd), &got, nullptr) && got >= sizeof(dd)) {
        if (dd.busType == 17 /*BusTypeNvme*/) kind = DriveKind::Nvme;
        else if (dd.busType == 7 /*BusTypeUsb*/ || dd.busType == 12 /*BusTypeSd*/ || dd.busType == 13 /*BusTypeMmc*/) kind = DriveKind::Usb;
    }
    if (kind == DriveKind::Unknown) {
        q.propertyId = 7;   // StorageDeviceSeekPenaltyProperty (Windows 8+)
        SeekPenaltyDescriptor sp{};
        if (DeviceIoControl(h, kIoctlStorageQueryProperty, &q, sizeof(q), &sp, sizeof(sp), &got, nullptr) && got >= sizeof(sp))
            kind = sp.incursSeekPenalty ? DriveKind::Hdd : DriveKind::Ssd;
    }
    CloseHandle(h);
    return kind;
}
#elif !defined(__EMSCRIPTEN__)
// The disk under a block device: a partition's sysfs folder has a "partition" file and sits inside the disk's folder;
// a device-mapper or md device lists what it is built on under "slaves".
DriveKind QueryLinuxDriveKind(const std::string& path) {
    struct stat st;
    if (stat(path.c_str(), &st) != 0 || major(st.st_dev) == 0) return DriveKind::Unknown;   // major 0: overlay, tmpfs, ...
    char link[64];
    std::snprintf(link, sizeof(link), "/sys/dev/block/%u:%u", (unsigned)major(st.st_dev), (unsigned)minor(st.st_dev));
    char real[PATH_MAX];
    if (!realpath(link, real)) return DriveKind::Unknown;
    std::string dir = real;
    for (int depth = 0; depth < 4; ++depth) {
        std::ifstream part(dir + "/partition");
        if (part) dir = dir.substr(0, dir.rfind('/'));
        const std::string name = dir.substr(dir.rfind('/') + 1);
        if (DIR* d = opendir((dir + "/slaves").c_str())) {   // dm-0 -> nvme0n1p3 -> nvme0n1
            std::string first;
            while (dirent* e = readdir(d)) if (e->d_name[0] != '.') { first = e->d_name; break; }
            closedir(d);
            if (!first.empty()) {
                if (realpath((dir + "/slaves/" + first).c_str(), real)) { dir = real; continue; }
            }
        }
        return DriveKindFromSysfs(name, ReadInt(dir + "/queue/rotational", -1), ReadInt(dir + "/removable", -1));
    }
    return DriveKind::Unknown;
}
#endif

} // namespace

// ---- Single facts -------------------------------------------------------------------------------------------------
int LogicalThreads() {
#if defined(_WIN32)
    using CountFn = DWORD(WINAPI*)(WORD);   // GetActiveProcessorCount (Windows 7+): counts every processor group
    if (auto fn = Proc<CountFn>(L"kernel32.dll", "GetActiveProcessorCount")) {
        const DWORD n = fn(0xFFFF /*ALL_PROCESSOR_GROUPS*/);
        if (n > 0) return (int)n;
    }
    SYSTEM_INFO si; GetSystemInfo(&si);
    return (int)si.dwNumberOfProcessors;
#elif defined(__unix__) || defined(__APPLE__) || defined(__EMSCRIPTEN__)
    const long n = sysconf(_SC_NPROCESSORS_ONLN);
    return n > 0 ? (int)n : 0;
#else
    return 0;
#endif
}

std::uint64_t TotalRamBytes() {
#if defined(_WIN32)
    MEMORYSTATUSEX ms; ms.dwLength = sizeof(ms);
    return GlobalMemoryStatusEx(&ms) ? (std::uint64_t)ms.ullTotalPhys : 0;
#elif defined(_SC_PHYS_PAGES) && defined(_SC_PAGE_SIZE)
    const long pages = sysconf(_SC_PHYS_PAGES), size = sysconf(_SC_PAGE_SIZE);
    return pages > 0 && size > 0 ? (std::uint64_t)pages * (std::uint64_t)size : 0;
#else
    return 0;
#endif
}

std::uint64_t AvailableRamBytes() {
#if defined(_WIN32)
    MEMORYSTATUSEX ms; ms.dwLength = sizeof(ms);
    return GlobalMemoryStatusEx(&ms) ? (std::uint64_t)ms.ullAvailPhys : 0;
#elif defined(__linux__)
    std::ifstream f("/proc/meminfo");   // MemAvailable: the kernel's estimate of memory programs can still get
    std::string key; unsigned long long kb = 0; std::string unit;
    while (f >> key >> kb) {
        std::getline(f, unit);
        if (key == "MemAvailable:") return (std::uint64_t)kb * 1024ull;
    }
    return 0;
#elif defined(_SC_AVPHYS_PAGES) && defined(_SC_PAGE_SIZE)
    const long pages = sysconf(_SC_AVPHYS_PAGES), size = sysconf(_SC_PAGE_SIZE);
    return pages > 0 && size > 0 ? (std::uint64_t)pages * (std::uint64_t)size : 0;
#else
    return 0;
#endif
}

StorageInfo QueryStorage(const std::string& label, const std::string& path) {
    StorageInfo s;
    s.label = label;
    s.path = path;
#if defined(_WIN32)
    const std::wstring w = Widen(path);
    ULARGE_INTEGER freeToUser{}, total{}, freeAll{};
    if (!w.empty() && GetDiskFreeSpaceExW(w.c_str(), &freeToUser, &total, &freeAll)) {
        s.freeBytes = freeToUser.QuadPart;
        s.totalBytes = total.QuadPart;
        s.ok = true;
        s.kind = QueryWindowsDriveKind(w);
    }
#elif defined(__EMSCRIPTEN__)
    (void)path;
#else
    struct statvfs v;
    if (!path.empty() && statvfs(path.c_str(), &v) == 0) {
        s.freeBytes = (std::uint64_t)v.f_bavail * (std::uint64_t)v.f_frsize;
        s.totalBytes = (std::uint64_t)v.f_blocks * (std::uint64_t)v.f_frsize;
        s.ok = true;
        s.kind = QueryLinuxDriveKind(path);
    }
#endif
    return s;
}

// HardwareGpu.cpp
void DetectGpus(Snapshot& s);

namespace { PlatformProbe g_platformProbe = nullptr; }

Snapshot Detect(const DetectOptions& opt) {
    Snapshot s;
    DecodeCpuid(ReadCpuid(), s.cpu);
    FillArch(s.cpu);
    FillCores(s.cpu);
    FillCpuFallbackName(s.cpu);
    s.memory.totalBytes = TotalRamBytes();
    s.memory.availableBytes = AvailableRamBytes();
    FillOs(s.os, s.cpu);
    for (const auto& f : opt.folders) s.storage.push_back(QueryStorage(f.first, f.second));
    if (opt.gpus) { DetectGpus(s); s.gpusDetected = true; }
    if (PlatformProbe probe = g_platformProbe) probe(s);   // a phone's own facts (form, model, screen, notch, GPU class, power)
    return s;
}

void SetPlatformProbe(PlatformProbe probe) { g_platformProbe = probe; }

namespace {
struct CurrentHolder { bool ready = false; Snapshot snap; };
CurrentHolder& Holder() { static CurrentHolder h; return h; }
} // namespace

const Snapshot& Current() {
    CurrentHolder& h = Holder();
    if (!h.ready) { h.snap = Detect(); h.ready = true; }
    return h.snap;
}

void SetCurrent(const Snapshot& s) {
    CurrentHolder& h = Holder();
    h.snap = s;
    h.ready = true;
}

void NoteRenderer(const RendererInfo& r) {
    Current();
    Holder().snap.renderer = r;
}

void SetPower(const PowerInfo& p) {
    Current();
    Holder().snap.power = p;
}

bool Has(Isa i) { return Current().cpu.Has(i); }

} // namespace okay::hw
