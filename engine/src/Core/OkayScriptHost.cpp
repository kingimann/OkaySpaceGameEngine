// What the engine gives the OkayScript code compiled into it (cmake/OkayScriptSystems.cmake,
// docs/status/okayscript_migration.md). Our own code.
//
// okayscript_panic: OkayScript objects are built with --panic-hook (design note 58 of
// docs/scripting/okayscript_systems_design.md), so a failed check (an index out of bounds, a division by zero) inside
// an OkayScript system calls this after writing its message to standard error. The engine's log gets the message and
// place and is flushed, so the log file and the next start's crash recovery (okay::Recovery sees the unclean
// shutdown) have it. Returning lets the OkayScript side end the process with exit code 70: the system's state cannot be
// trusted after a failed check, as with a crash in C++.
#include "okay/Core/Log.hpp"

#include <cstdint>
#include <string>

extern "C" void okayscript_panic(const char* message, std::uint64_t messageLength, const char* file,
                                 std::uint64_t fileLength, std::int64_t line, std::int64_t column) {
    const std::string what(message, static_cast<std::size_t>(messageLength));
    const std::string where(file, static_cast<std::size_t>(fileLength));
    okay::Log::Error("OkayScript panic: ", what, " at ", where, ":", line, ":", column);
    okay::Log::Flush();
}
