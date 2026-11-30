// Round 34: a type name brought in by a using-directive ([namespace.udir] p2) is found, not
// another namespace's class of the same bare name declared earlier: using namespace script_vm;
// with script_vm::Value an alias, after okay::uivars::Value (the first error of the OkayScript
// VM files, engine/src/Scripting/OkayScriptVMInternal.hpp).
#include <cstdio>

namespace okay {
class GameObject;
namespace uivars {
struct Value {
    bool found = false;
    int a = 1;
};
}  // namespace uivars
namespace vs {
struct VsValue {
    int b = 2;
    static VsValue MakeMap() {
        VsValue v;
        v.b = 7;
        return v;
    }
    float AsFloat() const { return b * 0.5f; }
};
}  // namespace vs
namespace script_vm {
using Value = vs::VsValue;
}
using namespace script_vm;
float f() {
    Value v = Value::MakeMap();
    return v.AsFloat();
}
int g() {
    uivars::Value u;
    return u.a + (int)u.found;
}
}  // namespace okay

int main() {
    okay::uivars::Value u;
    std::printf("%g %d %d\n", okay::f(), u.a, okay::g());
    return 0;
}
