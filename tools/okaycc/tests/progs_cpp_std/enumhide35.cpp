// An enumeration that takes the bare name of another namespace's class holds it only inside its
// namespace, and C::m names the class's static member there (round 35; enum class scriptbind::Result
// beside struct automation::Result, Automation/EngineCommands.cpp).
#include <cstdio>
namespace okay::automation {
struct Result {
  int code = 0;
  static Result Ok(int c = 1) { Result r; r.code = c; return r; }
};
}
namespace okay::scriptbind {
enum class Result { NotFound, Ok, Error };
inline Result Find(int k) { return k ? Result::Ok : Result::NotFound; }
}
namespace okay::automation {
Result run(int k) {
  if (scriptbind::Find(k) == scriptbind::Result::Ok) return Result::Ok(5);
  auto f = [](int z) { return Result::Ok(z); };
  return f(k + 10);
}
}
int main() {
  printf("%d %d\n", okay::automation::run(1).code, okay::automation::run(0).code);
  return 0;
}
