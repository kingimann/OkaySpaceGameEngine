// Round 42: <stddef.h> and <stdint.h> (ISO C 7.19, 7.20): size_t, offsetof, uint32_t at file scope.
// Round 41 had neither header (engine/include/okay/Input/VirtualPadProtocol.hpp).
#include <stddef.h>
#include <stdint.h>
#include <cstdio>
struct Pkt {
    uint8_t kind;
    uint16_t len;
    uint32_t seq;
    int64_t at;
};
int main() {
    size_t n = sizeof(Pkt);
    std::printf("%d %d %d %d %u\n", (int)n, (int)offsetof(Pkt, len), (int)offsetof(Pkt, seq), (int)offsetof(Pkt, at),
                (unsigned)UINT16_MAX);
    return 0;
}
