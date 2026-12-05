#pragma once

// Profile-guided builds (design note P): `okayscript build --profile-generate[=<file>]` makes a program that counts how
// often each block of its code runs and writes the counts to <file> (default: the program's file name with
// ".profile" added) when main returns; `okayscript build --profile-use <file>` reads them and gives them to the
// optimizer (OkayCodegen opt/profile.hpp). Both builds must use the same source and the same options otherwise
// (`--release` with `--release`): a function whose code changed since the training run is built as if there were no
// profile. Our own code.
#include "Target.hpp"
#include "ir/ir.hpp"

#include <map>
#include <string>
#include <vector>

namespace okayscript {
namespace native {

struct ProfileOptions {
    bool generate = false;
    std::string generatePath;  // where the program writes its counts
    std::string usePath;       // the profile to read, or empty
};

// After the front end, before optimizeModule: adds the counters and the writer (generate), or reads the profile and
// gives the functions that match it their counts (use). A profile that cannot be read or does not match is reported
// on stderr and ignored. 0, or the exit code after a mistake.
int ProfileBeforeOptimize(okaycodegen::Module& m, const ProfileOptions& o, Target target);
// After optimizeModule: block and function positioning from the counts (use only).
void ProfileAfterOptimize(okaycodegen::Module& m, const ProfileOptions& o, bool executable);
// The kernel32 functions the writer of a windows-x64 program calls, added to its imports when they are missing.
void AddProfileImports(std::vector<std::string>& imports, std::map<std::string, int>& args);

}  // namespace native
}  // namespace okayscript
