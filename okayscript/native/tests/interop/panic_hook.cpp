// The host side of panic_hook.okay: okayscript_panic gets the failed check's message and place (an engine logs it and
// writes its crash report) and returns, so the process then ends with exit code 70. Our own code.
#include "c_abi.hpp"
#include <cstdint>
#include <cstdio>

extern "C" OKAY_C int32_t okay_index(int32_t i);

extern "C" OKAY_C void okayscript_panic(const char* message, uint64_t messageLength, const char* file,
                                        uint64_t fileLength, int64_t line, int64_t column) {
    std::fprintf(stderr, "host saw: %.*s at %.*s:%lld:%lld\n", static_cast<int>(messageLength), message,
                 static_cast<int>(fileLength), file, static_cast<long long>(line), static_cast<long long>(column));
    std::fflush(stderr);
}

int main() {
    std::printf("%d\n", okay_index(2));
    std::fflush(stdout);
    std::printf("%d\n", okay_index(7));
    std::printf("not reached\n");
    return 0;
}
