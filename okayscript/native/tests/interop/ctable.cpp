// The C++ side of ctable.okay: a COM-style object (its first word the address of a table of methods that take the
// object first, with a count of references) and a plain table of function pointers. Our own code.
#include "c_abi.hpp"
#include <cstdint>
#include <cstdio>

struct Tally;
struct TallyTable {
    uint32_t(OKAY_C* AddRef)(Tally*);
    uint32_t(OKAY_C* Release)(Tally*);
    int64_t(OKAY_C* Add)(Tally*, int64_t);
    double(OKAY_C* Mix)(Tally*, double, int32_t, double, int64_t, double);
};
struct Tally {
    const TallyTable* table;
    uint32_t refs;
    int64_t value;
};

static int freed = 0;
static OKAY_C uint32_t counter_add_ref(Tally* c) { return ++c->refs; }
static OKAY_C uint32_t counter_release(Tally* c) {
    uint32_t left = --c->refs;
    if (left == 0) {
        delete c;
        ++freed;
    }
    return left;
}
static OKAY_C int64_t counter_add(Tally* c, int64_t n) { return c->value += n; }
// Six arguments, three of them doubles: with the Microsoft x64 convention the fifth and sixth go on the stack.
static OKAY_C double counter_mix(Tally* c, double a, int32_t n, double b, int64_t m, double d) {
    return static_cast<double>(c->value) + a * n + b * static_cast<double>(m) - d;
}
static const TallyTable kTallyTable = {counter_add_ref, counter_release, counter_add, counter_mix};

extern "C" OKAY_C Tally* host_new_counter(int64_t start) { return new Tally{&kTallyTable, 1, start}; }
extern "C" OKAY_C uint32_t host_refs(Tally* c) { return c->refs; }

static OKAY_C int64_t op_add(int64_t a, int64_t b) { return a + b; }
static OKAY_C int64_t op_mul(int64_t a, int64_t b) { return a * b; }
static OKAY_C int64_t op_sub(int64_t a, int64_t b) { return a - b; }
static void* table[3] = {reinterpret_cast<void*>(op_add), reinterpret_cast<void*>(op_mul), reinterpret_cast<void*>(op_sub)};
extern "C" OKAY_C void** host_function_table() { return table; }

extern "C" OKAY_C int64_t okay_use_counter();
extern "C" OKAY_C int64_t okay_use_table(int64_t a, int64_t b);
extern "C" OKAY_C int64_t okay_round_trip(int64_t x);

int main() {
    std::printf("counter: %lld\n", (long long)okay_use_counter());
    std::printf("freed: %d\n", freed);
    std::printf("table: %lld\n", (long long)okay_use_table(7, 5));
    std::printf("round trip: %lld\n", (long long)okay_round_trip(14));
    return 0;
}
