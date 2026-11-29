// okay-winrun's own bcrypt, and advapi32's SystemFunction036 (RtlGenRandom): random numbers only. Written from Microsoft's documentation of BCryptGenRandom (a null
// algorithm handle needs BCRYPT_USE_SYSTEM_PREFERRED_RNG, 0x2), BCryptOpenAlgorithmProvider and
// BCryptCloseAlgorithmProvider (the "RNG" algorithm), and their NTSTATUS results. The bytes come from Linux's
// getrandom, the kernel's cryptographic random source. SystemFunction036 follows Microsoft's RtlGenRandom page (a
// BOOLEAN result, TRUE when the buffer was filled). Our own code.
#include "text.hpp"
#include "winrun.hpp"

#include <cerrno>
#include <sys/random.h>

#define WINAPI __attribute__((ms_abi))

namespace okaywinrun {
namespace {

constexpr int32_t kStatusSuccess = 0;
constexpr int32_t kStatusInvalidHandle = static_cast<int32_t>(0xC0000008);
constexpr int32_t kStatusInvalidParameter = static_cast<int32_t>(0xC000000D);
constexpr int32_t kStatusNotFound = static_cast<int32_t>(0xC0000225);
constexpr uint32_t kUseSystemPreferredRng = 0x2;

char gRngProvider;  // the one algorithm handle: "RNG"

// Fills `size` bytes from getrandom; false if the kernel refuses.
bool FillRandom(uint8_t* buffer, uint32_t size) {
    uint32_t done = 0;
    while (done < size) {
        const ssize_t n = getrandom(buffer + done, size - done, 0);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return false;
        done += static_cast<uint32_t>(n);
    }
    return true;
}

int32_t WINAPI BCryptGenRandom(void* algorithm, uint8_t* buffer, uint32_t size, uint32_t flags) {
    if (!algorithm && !(flags & kUseSystemPreferredRng)) return kStatusInvalidHandle;
    if (algorithm && algorithm != &gRngProvider) return kStatusInvalidHandle;
    if (!buffer && size) return kStatusInvalidParameter;
    return FillRandom(buffer, size) ? kStatusSuccess : kStatusInvalidParameter;
}

uint8_t WINAPI SystemFunction036(uint8_t* buffer, uint32_t size) {
    if (!buffer && size) return 0;
    return FillRandom(buffer, size) ? 1 : 0;
}

int32_t WINAPI BCryptOpenAlgorithmProvider(void** handle, const char16_t* algorithm, const char16_t* /*impl*/,
                                           uint32_t /*flags*/) {
    if (!handle || !algorithm) return kStatusInvalidParameter;
    if (Utf16ToUtf8(algorithm) != "RNG") return kStatusNotFound;
    *handle = &gRngProvider;
    return kStatusSuccess;
}

int32_t WINAPI BCryptCloseAlgorithmProvider(void* handle, uint32_t /*flags*/) {
    return handle == &gRngProvider ? kStatusSuccess : kStatusInvalidHandle;
}

const Export kBcrypt[] = {
    {"bcrypt.dll", "BCryptGenRandom", reinterpret_cast<void*>(&BCryptGenRandom)},
    {"bcrypt.dll", "BCryptOpenAlgorithmProvider", reinterpret_cast<void*>(&BCryptOpenAlgorithmProvider)},
    {"bcrypt.dll", "BCryptCloseAlgorithmProvider", reinterpret_cast<void*>(&BCryptCloseAlgorithmProvider)},
    {"advapi32.dll", "SystemFunction036", reinterpret_cast<void*>(&SystemFunction036)},
};
const RegisterExports<sizeof(kBcrypt) / sizeof(kBcrypt[0])> gBcrypt(kBcrypt);

}  // namespace
}  // namespace okaywinrun
