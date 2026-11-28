// A namespace-scope object initialized by a call looks the names up from its namespace (round 35;
// const Param kObject = Arg(..); in okay::automation, Automation/EngineCommands.cpp).
#include <cstdio>
#include <string>
namespace okay::automation {
enum class ParamType { Number, String };
struct Param {
  std::string name;
  ParamType type = ParamType::Number;
  bool required = false;
};
Param Arg(const char *name, ParamType type, bool required = false);
int Twice(int x);
}
namespace okay::automation {
const Param kObject = Arg("object", ParamType::String, true);
const int kTwo = Twice(21);
Param Arg(const char *name, ParamType type, bool required) {
  Param p;
  p.name = name;
  p.type = type;
  p.required = required;
  return p;
}
int Twice(int x) { return 2 * x; }
}
int main() {
  printf("%s %d %d %d\n", okay::automation::kObject.name.c_str(), (int)okay::automation::kObject.type,
         okay::automation::kObject.required, okay::automation::kTwo);
  return 0;
}
