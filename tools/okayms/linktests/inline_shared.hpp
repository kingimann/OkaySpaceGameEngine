// Round 36: inline functions with static locals, included by two objects of one program (link_inline_static.cpp and
// inline_part.cpp). [dcl.inline] 6: a static local variable in an inline function with external linkage is one object
// in the whole program, so what one file puts there the other sees. okay-cl gives each such object (and its guard) a
// COMDAT section of its own, named the same in both objects, and the linker keeps one.
#pragma once
#include <cstdio>
#include <string>
#include <vector>

struct Registry {
    // A member function written in its class is inline: its static local is one list for the program.
    static std::vector<std::string>& Names() {
        static std::vector<std::string> names;
        return names;
    }
    static int& Made() {
        static int made = 100;  // a constant initializer: the object's bytes are the value
        return made;
    }
};

inline int& Counter() {
    static int count = 0;
    return count;
}

// A dynamic initializer under a guard: it must run once in the program, from whichever file calls first.
inline std::string& Greeting() {
    static std::string text = std::string("hello") + " there";
    return text;
}

// Round 37: inline variables ([dcl.inline] 6: one object in the program), at namespace scope and as static members
// written in the class, and a static local of a lambda written in an inline function (the lambda is the same in every
// file, [expr.prim.lambda.closure] 2 and [basic.def.odr] 13, so its operator()'s static local is one object too).
inline int g_inlineCount = 5;
namespace part {
inline float g_scale = 1.5f;
inline const char* g_label = "start";
}  // namespace part
struct Settings {
    static inline bool visible = true;
    static inline int levels[3] = {1, 2, 3};
};
inline int LambdaTicks() {
    auto tick = [] {
        static int n = 0;
        return ++n;
    };
    return tick();
}

// Round 38: inline variables with a value computed at startup or a constructor ([dcl.inline] 6, [basic.start.dynamic] 1:
// one object, initialized once), and a shared static local and inline variable with a destructor, which must run once
// when the program ends (its line is printed once; the g++ build prints it once too).
inline int StartCalls() {
    static int calls = 0;
    return ++calls;
}
inline int g_started = 40 + StartCalls();
inline std::string g_text = std::string("start") + "-up";
struct Tracked {
    int id;
    std::string name;
    explicit Tracked(int i) : id(i), name("tracked") { StartCalls(); }
    ~Tracked() { std::printf("~Tracked %d %s\n", id, name.c_str()); }
};
inline Tracked g_tracked{7};
// Static data members of a class type written inline: in the class, and outside it (Vec2.hpp's `inline const Vec2
// Vec2::Zero{0, 0};`). One object each in the program, made once.
struct Palette {
    static inline std::string name = std::string("pal") + "ette";
    static const Palette Default;
    int hue;
    explicit Palette(int h) : hue(h) { StartCalls(); }
};
inline const Palette Palette::Default{12};
// Round 41: static data members declared in the class and defined outside it with `inline` and `=` (Log.hpp's `inline
// Log::Level Log::minLevel = Log::Level::Trace;` and `inline Log::Sink Log::sink = nullptr;`): one object each in the
// program. Before, every object that included the header defined the symbol ("duplicate symbol").
struct LogLike {
    static int level;
    static std::string tag;
};
inline int LogLike::level = 3;
inline std::string LogLike::tag = "log";
// Round 42: static data members declared in the class without a definition there ([class.static.data] 3): the one
// definition is in inline_part.cpp, and this file only refers to them. Before, every object that included the class
// defined them ("duplicate symbol ?s_current@Input@@...", Input.hpp in two engine files). A class template's static
// member defined in the header is one object in the program ([temp.static] 1). An inline function whose result type is
// written through a namespace alias stays inline ("duplicate symbol ?DefaultConfigDir@account@okay@@...").
struct Declared {
    static int count;
    static int table[4];
    static std::string label;
    static const char* const kName;
};
template <class T>
struct PerType {
    static int seen;
    static int zero;
};
template <class T>
int PerType<T>::seen = 7;
template <class T>
int PerType<T>::zero;
namespace boxes {
struct Box {
    int v;
};
}  // namespace boxes
namespace bx = boxes;
inline bx::Box MakeBox(int v) {
    bx::Box b;
    b.v = v * 2;
    return b;
}
inline Tracked& SharedTracked() {
    static Tracked t(9);
    return t;
}

namespace part {
int InlineVarsFromPart();  // inline_part.cpp
int StartupFromPart();     // inline_part.cpp
int LogLikeFromPart();     // inline_part.cpp
int DeclaredFromPart();    // inline_part.cpp (Round 42)
int AddFromPart(const char* name);  // inline_part.cpp
int CounterFromPart();
std::string GreetingFromPart();
}  // namespace part
