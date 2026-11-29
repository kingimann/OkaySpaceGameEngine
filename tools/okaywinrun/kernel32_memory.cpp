// okay-winrun's own kernel32: virtual memory (VirtualAlloc, VirtualFree, VirtualProtect, VirtualQuery).
// Each follows Microsoft's public documentation of the function and of MEMORY_BASIC_INFORMATION (x64 layout) and the
// PAGE_* / MEM_* values; the code is our own, on mmap, mprotect and /proc/self/maps.
#include "handles.hpp"
#include "winrun.hpp"

#include <cstdio>
#include <cstring>
#include <map>
#include <mutex>
#include <sys/mman.h>
#include <unistd.h>

#define WINAPI __attribute__((ms_abi))

namespace okaywinrun {
namespace {

using BOOL = int;
using DWORD = uint32_t;

constexpr DWORD kPageNoAccess = 0x01, kPageReadOnly = 0x02, kPageReadWrite = 0x04, kPageWriteCopy = 0x08,
                kPageExecute = 0x10, kPageExecuteRead = 0x20, kPageExecuteReadWrite = 0x40, kPageExecuteWriteCopy = 0x80;
constexpr DWORD kMemCommit = 0x1000, kMemReserve = 0x2000, kMemDecommit = 0x4000, kMemRelease = 0x8000,
                kMemFree = 0x10000, kMemPrivate = 0x20000, kMemImage = 0x1000000;
constexpr uint64_t kPage = 4096;

int ToProt(DWORD p) {
    switch (p & 0xFF) {
        case kPageNoAccess: return PROT_NONE;
        case kPageReadOnly: return PROT_READ;
        case kPageReadWrite: case kPageWriteCopy: return PROT_READ | PROT_WRITE;
        case kPageExecute: return PROT_EXEC;
        case kPageExecuteRead: return PROT_READ | PROT_EXEC;
        case kPageExecuteReadWrite: case kPageExecuteWriteCopy: return PROT_READ | PROT_WRITE | PROT_EXEC;
        default: return -1;
    }
}
DWORD FromPerms(const char* rwx) {
    const bool r = rwx[0] == 'r', w = rwx[1] == 'w', x = rwx[2] == 'x';
    if (x) return w ? kPageExecuteReadWrite : (r ? kPageExecuteRead : kPageExecute);
    if (w) return kPageReadWrite;
    return r ? kPageReadOnly : kPageNoAccess;
}

// VirtualAlloc's regions: base -> size, so VirtualFree(MEM_RELEASE) knows how much to unmap.
std::mutex gRegionsLock;
std::map<uint64_t, uint64_t> gRegions;

// The /proc/self/maps line that holds `addr`: its range and permissions; false when the address is not mapped (then
// [start, end) is the free gap around it).
bool FindMapping(uint64_t addr, uint64_t& start, uint64_t& end, char perms[5]) {
    FILE* f = std::fopen("/proc/self/maps", "r");
    if (!f) return false;
    char line[512];
    uint64_t prevEnd = 0;
    bool found = false;
    start = 0;
    end = 0x00007FFFFFFFFFFFull;
    while (std::fgets(line, sizeof line, f)) {
        unsigned long long a = 0, b = 0;
        char p[5] = {0};
        if (std::sscanf(line, "%llx-%llx %4s", &a, &b, p) != 3) continue;
        if (addr >= a && addr < b) {
            start = a;
            end = b;
            std::memcpy(perms, p, 5);
            found = true;
            break;
        }
        if (addr < a) {  // in the gap before this mapping
            start = prevEnd;
            end = a;
            break;
        }
        prevEnd = b;
    }
    std::fclose(f);
    if (!found && start == 0) start = prevEnd;
    return found;
}

void* WINAPI VirtualAlloc(void* address, uint64_t size, DWORD type, DWORD protect) {
    const int prot = ToProt(protect);
    if (size == 0 || prot < 0) { SetLastErrorValue(kErrorInvalidParameter); return nullptr; }
    const uint64_t len = (size + kPage - 1) & ~(kPage - 1);
    // Committing pages inside a region reserved before: change their protection.
    if (address && (type & kMemCommit) && !(type & kMemReserve)) {
        const uint64_t a = reinterpret_cast<uint64_t>(address) & ~(kPage - 1);
        if (mprotect(reinterpret_cast<void*>(a), len, prot) != 0) { SetLastErrorValue(kErrorInvalidParameter); return nullptr; }
        return reinterpret_cast<void*>(a);
    }
    // A reservation without commit is inaccessible until committed (documented).
    const int mapProt = (type & kMemCommit) ? prot : PROT_NONE;
    const int fixed = address ? MAP_FIXED_NOREPLACE : 0;
    void* p = mmap(address, len, mapProt, MAP_PRIVATE | MAP_ANONYMOUS | fixed, -1, 0);
    if (p == MAP_FAILED) { SetLastErrorValue(kErrorNotEnoughMemory); return nullptr; }
    std::lock_guard<std::mutex> lock(gRegionsLock);
    gRegions[reinterpret_cast<uint64_t>(p)] = len;
    return p;
}

BOOL WINAPI VirtualFree(void* address, uint64_t size, DWORD type) {
    const uint64_t a = reinterpret_cast<uint64_t>(address);
    if (type & kMemRelease) {
        std::lock_guard<std::mutex> lock(gRegionsLock);
        auto it = gRegions.find(a);
        if (size != 0 || it == gRegions.end()) { SetLastErrorValue(kErrorInvalidParameter); return 0; }
        munmap(address, it->second);
        gRegions.erase(it);
        return 1;
    }
    if (type & kMemDecommit) {  // the pages stay reserved, their contents go
        const uint64_t start = a & ~(kPage - 1);
        const uint64_t len = (size + (a - start) + kPage - 1) & ~(kPage - 1);
        mmap(reinterpret_cast<void*>(start), len, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
        return 1;
    }
    SetLastErrorValue(kErrorInvalidParameter);
    return 0;
}

BOOL WINAPI VirtualProtect(void* address, uint64_t size, DWORD newProtect, DWORD* oldProtect) {
    const int prot = ToProt(newProtect);
    if (!oldProtect || prot < 0) { SetLastErrorValue(kErrorInvalidParameter); return 0; }
    const uint64_t a = reinterpret_cast<uint64_t>(address);
    uint64_t start, end;
    char perms[5];
    *oldProtect = FindMapping(a, start, end, perms) ? FromPerms(perms) : kPageNoAccess;
    const uint64_t first = a & ~(kPage - 1);
    const uint64_t len = ((a + (size ? size : 1) + kPage - 1) & ~(kPage - 1)) - first;
    if (mprotect(reinterpret_cast<void*>(first), len, prot) != 0) { SetLastErrorValue(kErrorInvalidParameter); return 0; }
    return 1;
}

// MEMORY_BASIC_INFORMATION (x64): BaseAddress 0x00, AllocationBase 0x08, AllocationProtect 0x10, RegionSize 0x18,
// State 0x20, Protect 0x24, Type 0x28; 0x30 bytes.
uint64_t WINAPI VirtualQuery(const void* address, uint8_t* info, uint64_t length) {
    if (!info || length < 0x30) { SetLastErrorValue(kErrorInvalidParameter); return 0; }
    std::memset(info, 0, 0x30);
    const uint64_t a = reinterpret_cast<uint64_t>(address);
    uint64_t start, end;
    char perms[5] = {0};
    const bool mapped = FindMapping(a, start, end, perms);
    const uint64_t base = a & ~(kPage - 1);
    uint64_t allocBase = mapped ? start : 0;
    DWORD state = mapped ? kMemCommit : kMemFree, protect = mapped ? FromPerms(perms) : kPageNoAccess, type = 0;
    if (mapped) {
        type = kMemPrivate;
        for (Module* m : Modules())
            if (a >= reinterpret_cast<uint64_t>(m->base) && a < reinterpret_cast<uint64_t>(m->base) + m->info.sizeOfImage) {
                type = kMemImage;
                allocBase = reinterpret_cast<uint64_t>(m->base);
            }
        if (protect == kPageNoAccess) state = kMemReserve;
    }
    const uint64_t regionSize = end - base;
    std::memcpy(info + 0x00, &base, 8);
    std::memcpy(info + 0x08, &allocBase, 8);
    std::memcpy(info + 0x10, &protect, 4);
    std::memcpy(info + 0x18, &regionSize, 8);
    std::memcpy(info + 0x20, &state, 4);
    if (state == kMemCommit) std::memcpy(info + 0x24, &protect, 4);
    std::memcpy(info + 0x28, &type, 4);
    return 0x30;
}

const Export kMemoryExports[] = {
    {"kernel32.dll", "VirtualAlloc", reinterpret_cast<void*>(&VirtualAlloc)},
    {"kernel32.dll", "VirtualFree", reinterpret_cast<void*>(&VirtualFree)},
    {"kernel32.dll", "VirtualProtect", reinterpret_cast<void*>(&VirtualProtect)},
    {"kernel32.dll", "VirtualQuery", reinterpret_cast<void*>(&VirtualQuery)},
};
const RegisterExports<sizeof(kMemoryExports) / sizeof(kMemoryExports[0])> gMemoryExports(kMemoryExports);

}  // namespace
}  // namespace okaywinrun
