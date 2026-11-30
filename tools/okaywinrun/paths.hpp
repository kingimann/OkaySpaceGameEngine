#pragma once
// okay-winrun's path rule: how a Windows program's file names become Linux file names, and back.
//
//   program -> Linux: "\\?\" in front is dropped; a drive letter with a colon ("C:\", "Z:/") is dropped, so the rest is
//                     an absolute Linux path ("C:\tmp\a.txt" is /tmp/a.txt); "C:name" (drive-relative) is relative;
//                     every backslash becomes a slash; a relative path stays relative to the current directory.
//   Linux -> program: an absolute path "/a/b" is "Z:\a\b" (Wine's drive for the whole Linux tree); slashes become
//                     backslashes; a relative path stays relative.
// Names are not case-folded: Linux file names keep their case, so a program must use a name's real case.
// Our own rule, chosen to match what programs see under Wine for absolute Linux paths (Z:) and to keep a program's
// own relative paths working unchanged.
#include <string>
#include <vector>

namespace okaywinrun {

// A program's path (UTF-16) as a Linux path (UTF-8).
std::string LinuxPathFromWide(const char16_t* path);
// A program's narrow path (its ANSI page, UTF-8 here: codepage.hpp) as a Linux path.
std::string LinuxPathFromAnsi(const char* path);
// A Linux path (UTF-8) as the program sees it (UTF-16).
std::u16string WidePathFromLinux(const std::string& path);

// An absolute Linux path for `linuxPath`: relative to the current directory, with "." and ".." resolved by name (the
// file need not exist; links are not followed), no doubled slashes, and a trailing slash kept.
std::string AbsoluteLinuxPath(const std::string& linuxPath);

// Windows wildcard matching, without regard to case: '*' any run of characters, '?' one; "*.*" matches every name.
bool WildcardMatch(const char* pattern, const char* name);
// The names in a directory that match the last part of `linuxSpec` ("dir/*.txt"), in directory order with "." and
// ".." first when they match, as FindFirstFile and _findfirst list them. `dir` receives the directory ("." when the
// spec has none). False (errno set) when the directory cannot be read.
bool MatchingNames(const std::string& linuxSpec, std::string& dir, std::vector<std::string>& names);

}  // namespace okaywinrun
