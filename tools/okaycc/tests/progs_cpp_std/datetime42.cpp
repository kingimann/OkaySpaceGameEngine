// Round 42: __DATE__ and __TIME__ (C 6.10.8.1, [cpp.predefined]): "Mmm dd yyyy" and "hh:mm:ss". Round 41
// did not define them ("undeclared identifier '__TIME__'").
#include <cstdio>
#include <cstring>
int main() { const char *d = __DATE__, *t = __TIME__; std::printf("%d %d %c %c\n", (int)std::strlen(d), (int)std::strlen(t), t[2], d[3]);
#ifdef __DATE__
std::printf("defined\n");
#endif
return 0; }
