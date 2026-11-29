// Raw string literals ([lex.string] p1, p4; round 35): no escapes, no splices, new-lines kept.
#include <cstdio>
#include <cstring>
#include <string>
static const char *kA = R"(a\nb "q" \\)";
static const char *kB = R"JS(line1
line2 )" still in
  tab	here \
end)JS";
#define TXT R"x(macro (kept))x"
int main() {
  printf("[%s] %d\n", kA, (int)strlen(kA));
  printf("[%s] %d\n", kB, (int)strlen(kB));
  std::string s = R"(okayinput 1
action jump)";
  printf("[%s] %d\n", s.c_str(), (int)s.size());
  printf("[%s]\n", TXT);
  const char *c = "pre" R"(+raw\t)" "post";
  printf("[%s]\n", c);
  const char *e = R"()";
  printf("%d %d\n", (int)strlen(e), (int)sizeof(u8R"(xy)"));
  return 0;
}
