#pragma once

#include "diag.hpp"
#include "files.hpp"
#include "token.hpp"

#include <string>
#include <utility>
#include <vector>

namespace okaycc {

// Preprocess one translation unit.
// Written from ISO/IEC 9899:2018 clause 6.10. See docs/platform/own_compiler_plan.md.
std::vector<Token> preprocessTokens(FileStore& files, const std::string& path,
                                    const std::vector<std::string>& includePaths, Diagnostics& diags);

// Object-like macros defined before the first line of every file preprocessed from now on, as
// "#define name value" would (the -D option; value "1" when none is given), and names never
// defined (-U, applied after them).
void setCommandLineMacros(const std::vector<std::pair<std::string, std::string>>& defines,
                          const std::vector<std::string>& undefines);

// Tokens separated by one space, with newlines kept and directives removed.
std::string preprocess(FileStore& files, const std::string& path,
                       const std::vector<std::string>& includePaths, Diagnostics& diags);

}  // namespace okaycc
