// T() for a class brought in by a using-declaration is a temporary, not a call of a function of that
// name in another namespace (round 35; okay::base64::Value beside json::Value, Automation/EngineCommands.cpp).
#include <cstdio>
namespace okay::json {
struct Value {
  int n = 0;
  static Value Num(int x) { Value v; v.n = x; return v; }
};
}
namespace okay {
namespace base64 {
inline int Value(char c, int a = 0) { return c - 'A' + a; }
inline int Use(char c) { return Value(c) + 1; }
}
}
namespace okay::automation {
using json::Value;
Value twice(int x) { if (x > 100) return Value(); return Value::Num(x * 2); }
int run() { Value v = twice(4); Value w = Value(); return v.n + w.n + base64::Use('C'); }
}
int main() { printf("%d\n", okay::automation::run()); return 0; }
