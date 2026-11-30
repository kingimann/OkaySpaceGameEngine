// inet_pton and inet_ntop for AF_INET6 (POSIX; RFC 4291 section 2.2 for the text read, RFC 5952
// sections 4-5 for the text written). Round 40 refused IPv6 (EAFNOSUPPORT), so the engine's
// private-address guard (Net/NetGuard) saw every IPv6 address as unparsed.
#include <arpa/inet.h>
#include <cstdio>
#include <cstring>
#include <netinet/in.h>

int main() {
    const char* texts[] = {"2606:4700::1", "::", "::1", "::ffff:10.0.0.1", "fe80::1", "fc00::1",
                           "2001:db8:0:0:1:0:0:1", "2001:0db8:0000:0000:0000:0000:0000:0001", "1::",
                           "1:2:3:4:5:6:7:8", "1:2:3:4:5:6:1.2.3.4", "1:0:0:2:0:0:0:3", "FF02::A",
                           "1:2:3:4:5:6:7:8:9", "1::2::3", ":1", "12345::", "1:2:3:4:5:6:7::8", "::g", ""};
    for (const char* t : texts) {
        in6_addr a{};
        const int r = inet_pton(AF_INET6, t, &a);
        char back[INET6_ADDRSTRLEN] = "-";
        if (r == 1) inet_ntop(AF_INET6, &a, back, sizeof back);
        std::printf("%-42s %d %s", t, r, back);
        if (r == 1)
            for (int i = 0; i < 16; ++i) std::printf("%s%02x", i ? "" : " ", a.s6_addr[i]);
        std::printf("\n");
    }
    in6_addr a{};
    inet_pton(AF_INET6, "1::2", &a);
    char small[4];
    std::printf("%d\n", inet_ntop(AF_INET6, &a, small, sizeof small) == nullptr);
    return 0;
}
