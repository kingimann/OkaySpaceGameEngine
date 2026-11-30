// Round 42: inline static data members ([class.static.data] p4, [dcl.inline] p6) of class type with
// a constructor and destructor, in a header two files include: one object in the program, built
// once and destroyed once. Round 41 made one per file.
#pragma once
#include <string>
#include <vector>
struct Registry42 {
    static inline std::vector<std::string> names;
    static inline std::string last = "none";
    static void Add(const std::string &n) {
        names.push_back(n);
        last = n;
    }
};
struct Loud42 {
    int v;
    Loud42() : v(1) {}
    ~Loud42();
};
struct Holder42 {
    static inline Loud42 loud;
};
// A thread_local declared in the header and defined in inl42_b.cpp: one object per thread, shared
// by the files.
extern thread_local int t_shared42;
int FromB42();
