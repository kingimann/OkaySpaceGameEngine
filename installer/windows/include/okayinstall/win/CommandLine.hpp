#pragma once
// Windows command lines, as text (pure code, tested on Linux).
//
// A Windows program gets its command line as one string; the C runtime and CommandLineToArgvW split it into arguments.
// The Apps & features entry (UninstallString, ModifyPath) and the elevated relaunch (ShellExecuteExW's lpParameters) are
// such strings, so every argument we put in them is quoted so that it comes back exactly. The rules, from Microsoft's
// page "Parsing C++ command-line arguments" (and CommandLineToArgvW):
//   * arguments are separated by spaces or tabs;
//   * a string in double quotes is one argument, spaces included;
//   * backslashes are literal, except right before a double quote: 2n backslashes and a quote give n backslashes and
//     start or end the quoted part; 2n+1 backslashes and a quote give n backslashes and a literal quote;
//   * the program name (the first argument) is read differently: up to the next space, or between quotes, with no
//     escapes at all (so a program path must not contain a double quote, which Windows forbids in file names anyway).
// ParseArgs reads the rules above (for every argument after the first) so the tests can check each quote comes back.
// Our own code.
#include <string>
#include <vector>

namespace okayinstall::win {

/// One argument quoted so ParseArgs (and Windows) reads it back unchanged. Plain words stay as they are.
std::string QuoteArg(const std::string& arg);
/// The program path in quotes (always quoted; refused with "" when it holds a double quote or is empty).
std::string QuoteProgram(const std::string& program);
/// `program` quoted, then each argument quoted, separated by one space.
std::string JoinCommandLine(const std::string& program, const std::vector<std::string>& args);
/// Only the arguments (for ShellExecuteExW's lpParameters, which takes the program separately).
std::string JoinArgs(const std::vector<std::string>& args);
/// Split a command line as described above. The first element is the program.
std::vector<std::string> ParseCommandLine(const std::string& line);

}  // namespace okayinstall::win
