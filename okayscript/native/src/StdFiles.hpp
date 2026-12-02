#pragma once
// The standard library's module files (okayscript/std/*.okay) as text inside the compiler. build.sh writes their
// definition (build/gen/StdFiles.cpp) from the files, so the compiler needs nothing on disk at run time.
#include <vector>

namespace okayscript {
namespace native {

struct StdFile {
    const char* name;  // "core.okay"
    const char* text;
};

const std::vector<StdFile>& StdFiles();

}  // namespace native
}  // namespace okayscript
