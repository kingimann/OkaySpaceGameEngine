// okay-winrun's own kernel32: the functions okay-ms programs import, on Linux system calls and the C library.
// Each follows Microsoft's public documentation of that function (its parameters, return value and the flags named
// here); the code is our own. Every function uses the Microsoft x64 calling convention (`ms_abi`), so the program calls
// it exactly as it would call kernel32.dll on Windows.
#include "winrun.hpp"

#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <unistd.h>

#define WINAPI __attribute__((ms_abi))

namespace okaywinrun {
namespace {

using BOOL = int;
using DWORD = uint32_t;
using HANDLE = void*;

// Console handles: GetStdHandle's three ids (STD_INPUT_HANDLE = (DWORD)-10, STD_OUTPUT_HANDLE = -11,
// STD_ERROR_HANDLE = -12) become small non-null values that name file descriptors 0, 1 and 2.
constexpr uintptr_t kConsoleBase = 0x100;
constexpr DWORD kStdInput = static_cast<DWORD>(-10);
constexpr DWORD kStdError = static_cast<DWORD>(-12);
// The one heap: GetProcessHeap's handle. HeapAlloc's HEAP_ZERO_MEMORY flag is 0x00000008.
char gHeapTag;
constexpr DWORD kHeapZeroMemory = 0x00000008;

int FdOf(HANDLE h) {
    const uintptr_t v = reinterpret_cast<uintptr_t>(h);
    if (v >= kConsoleBase && v <= kConsoleBase + 2) return static_cast<int>(v - kConsoleBase);
    return -1;
}

[[noreturn]] void WINAPI ExitProcess(unsigned int code) { _exit(static_cast<int>(code)); }

HANDLE WINAPI GetStdHandle(DWORD which) {
    if (which < kStdError || which > kStdInput) return reinterpret_cast<HANDLE>(-1);  // INVALID_HANDLE_VALUE
    return reinterpret_cast<HANDLE>(kConsoleBase + (kStdInput - which));
}

BOOL WINAPI WriteFile(HANDLE h, const void* data, DWORD count, DWORD* written, void* /*overlapped*/) {
    if (written) *written = 0;
    const int fd = FdOf(h);
    if (fd < 0) return 0;
    const char* p = static_cast<const char*>(data);
    DWORD done = 0;
    while (done < count) {
        const ssize_t n = write(fd, p + done, count - done);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        done += static_cast<DWORD>(n);
    }
    if (written) *written = done;
    return done == count ? 1 : 0;
}

HANDLE WINAPI GetProcessHeap() { return &gHeapTag; }

void* WINAPI HeapAlloc(HANDLE heap, DWORD flags, uint64_t bytes) {
    if (heap != &gHeapTag) return nullptr;
    if (bytes == 0) bytes = 1;  // a zero-byte block is a valid, distinct block
    return (flags & kHeapZeroMemory) ? std::calloc(1, bytes) : std::malloc(bytes);
}

BOOL WINAPI HeapFree(HANDLE heap, DWORD /*flags*/, void* block) {
    if (heap != &gHeapTag) return 0;
    std::free(block);
    return 1;
}

// Returns the length without the terminating zero when the value fits in `size` characters, else the size needed
// including it; 0 when the variable is not set.
DWORD WINAPI GetEnvironmentVariableA(const char* name, char* buffer, DWORD size) {
    const char* value = name ? std::getenv(name) : nullptr;
    if (!value) return 0;
    const size_t len = std::strlen(value);
    if (!buffer || len + 1 > size) return static_cast<DWORD>(len + 1);
    std::memcpy(buffer, value, len + 1);
    return static_cast<DWORD>(len);
}

}  // namespace

const std::vector<Export>& BuiltinExports() {
    static const std::vector<Export> table = {
        {"kernel32.dll", "ExitProcess", reinterpret_cast<void*>(&ExitProcess)},
        {"kernel32.dll", "GetStdHandle", reinterpret_cast<void*>(&GetStdHandle)},
        {"kernel32.dll", "WriteFile", reinterpret_cast<void*>(&WriteFile)},
        {"kernel32.dll", "GetProcessHeap", reinterpret_cast<void*>(&GetProcessHeap)},
        {"kernel32.dll", "HeapAlloc", reinterpret_cast<void*>(&HeapAlloc)},
        {"kernel32.dll", "HeapFree", reinterpret_cast<void*>(&HeapFree)},
        {"kernel32.dll", "GetEnvironmentVariableA", reinterpret_cast<void*>(&GetEnvironmentVariableA)},
    };
    return table;
}

}  // namespace okaywinrun
