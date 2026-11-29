#pragma once
// How the live-run trace (VsTraceLink.hpp) travels from the editor to the Visual Script program: one small file, vs-trace.txt, in the
// project's .okay folder, next to the live-sync notices (shared/ScriptLiveSync.hpp, <project>/.okay/live_sync.txt): <project>/.okay/vs_trace.txt.
// The editor rewrites it atomically about 20 times a second, only while it plays; the program reads it when it changed. Files need no connection, so either side can start first. Written for
// this project.
#include "VsTraceLink.hpp"
#include "okay/Platform/Account/AccountService.hpp"   // detail::WriteFileAtomic

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

namespace okay::vstrace {

inline std::filesystem::path TraceFile(const std::string& project) { return std::filesystem::u8path(project) / ".okay" / "vs_trace.txt"; }

/// The editor's side: write the message (false when the folder is not writable; the trace is only a view, so nothing else is affected).
inline bool Send(const std::string& project, const Frame& f) { return !project.empty() && okay::account::detail::WriteFileAtomic(TraceFile(project), Encode(f)); }

/// The program's side: the newest message, when the file changed since `lastText` (which is updated). False when there is no file, it
/// has not changed, or it is not a trace message.
inline bool Receive(const std::string& project, std::string& lastText, Frame& out) {
    if (project.empty()) return false;
    std::ifstream in(TraceFile(project), std::ios::binary);
    if (!in) return false;
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (text == lastText) return false;
    lastText = text;
    return Decode(text, out);
}

}  // namespace okay::vstrace
