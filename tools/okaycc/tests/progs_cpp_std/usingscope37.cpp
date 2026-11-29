// A using-directive in a block holds to the end of that block ([namespace.udir] p1-p2,
// [basic.scope.block]): a later function, or code after the block, does not see the namespace's
// names. It was seen for the rest of the file, so a later f(1) took a::f(int) over ::f(long).
#include <cstdio>
#include <string>

namespace a {
inline int f(int) { return 1; }
inline std::string Tag() { return "a"; }
}  // namespace a
namespace b {
inline int f(int) { return 3; }
}  // namespace b

static int f(long) { return 2; }

static int Inside() {
    using namespace a;
    return f(1) * 10 + (int)Tag().size();
}

static int After() { return f(1); }

static int Nested() {
    int r = 0;
    {
        using namespace b;
        r += f(1);  // b::f(int)
    }
    r = r * 10 + f(1);  // ::f(long) again
    return r;
}

static int InLambda() {
    using namespace a;
    auto g = [] { return f(1); };  // the lambda body is in the block: a::f
    return g();
}

template <class T>
static int InTemplate(T) {
    using namespace b;
    return f(1);
}

// A block's using-directive is nearer than one at namespace scope: its kNone wins
// (Render/FbxLegacy.hpp's `using namespace detail;` beside FbxScene.cpp's `using namespace scene_build;`).
namespace outer {
const char* const kNone = "outer";
}
namespace inner {
namespace detail {
constexpr int kNone = 4;
}
inline int Pick() {
    using namespace detail;
    return kNone;
}
}  // namespace inner
using namespace outer;

int main() {
    std::printf("%d %s\n", inner::Pick(), kNone);
    std::printf("%d %d %d %d %d %d\n", Inside(), After(), Nested(), InLambda(), InTemplate(0), After());
    return 0;
}
