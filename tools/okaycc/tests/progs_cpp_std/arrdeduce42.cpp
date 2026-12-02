// Round 42: N deduced from an array argument's bound for a parameter char (&dst)[N] or const T (&)[N]
// ([temp.deduct.type] p8, the form T[i]). Round 41 said "no function template 'Put' fits these arguments"
// (tests/test_saved_secrets.cpp).
#include <cstdio>
#include <cstddef>
#include <string>
template <std::size_t N> void Put(char (&dst)[N], const char *s) { std::snprintf(dst, N, "%s", s); }
template <class T, std::size_t N> std::size_t Count(const T (&)[N]) { return N; }
struct Settings { char name[8]; char pass[32]; };
int main() {
    Settings st;
    std::string k = "secret-password";
    Put(st.pass, k.c_str());
    Put(st.name, "ArenaLongName");
    int xs[5] = {1, 2, 3, 4, 5};
    std::printf("%s %s %d\n", st.name, st.pass, (int)Count(xs));
    return 0;
}
