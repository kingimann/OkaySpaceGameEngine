// An unscoped enumeration without a fixed underlying type ([dcl.enum] p7): its underlying type is
// an integral type that can represent all its values, not larger than int unless a value does not
// fit an int or an unsigned int; it promotes to the first of int, unsigned int, long, unsigned
// long that can represent all its values ([conv.prom] p3). It was always int: 0x80000000 was a
// negative int, and 1 << 32 lost its top bits.
#include <cstdio>

enum Small { SA = 1, SB = 2 };
enum UBig { UA = 0x80000000, UB = 1 };
enum Big { BA = 0, BB = 0x100000000, BC };
enum Neg { NA = -1, NB = 0x80000000 };
enum Mask { MLow = 1u << 31 };

struct Holder {
    enum { K = 0x200000000, J };
    enum Kind { KA = 5 };
};

static const char* F(int) { return "int"; }
static const char* F(unsigned int) { return "uint"; }
static const char* F(long) { return "long"; }
static const char* F(unsigned long) { return "ulong"; }

int main() {
    std::printf("%d %d %d %d %d\n", (int)sizeof(Small), (int)sizeof(UBig), (int)sizeof(Big), (int)sizeof(Neg),
                (int)sizeof(Mask));
    std::printf("%d %d %d\n", UA > 0 ? 1 : 0, NB > 0 ? 1 : 0, NA < 0 ? 1 : 0);
    std::printf("%ld %ld %ld\n", (long)BB, (long)BC, (long)Holder::K);
    std::printf("%s %s %s %s %s %s\n", F(SA + 0), F(UA + 0), F(BB + 0), F(NB + 0), F(+MLow), F(Holder::J + 0));
    UBig u = UA;
    Big b = BC;
    unsigned long long shifted = (unsigned long long)u << 1;
    std::printf("%llu %ld\n", shifted, (long)b - 1);
    std::printf("%d %d\n", (int)sizeof(Holder::Kind), (int)(Holder::KA * 2));
    return 0;
}
