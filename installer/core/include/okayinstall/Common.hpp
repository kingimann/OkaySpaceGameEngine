#pragma once
// OkayInstaller's installation core: small shared pieces (docs/engine/okayinstaller_plan.md).
//
// The core is a library on its own: it depends on the C++17 standard library, the operating system, and four
// header-only files of the engine that have no engine dependency themselves (okay/Crypto/Sha256.hpp, the engine's one
// SHA-256; okay/Core/Json.hpp and okay/Core/Utf8.hpp, the strict JSON reader; okay/Core/StringUtil.hpp). It never
// links the engine, the launcher or the editor (the installer_core_no_engine test checks the includes).
//
// No <mutex>, <thread> or <condition_variable> anywhere in the core (CLAUDE.md rule 21a: it is compiled for Windows
// with MinGW's win32 thread model).
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>

namespace okayinstall {

namespace fs = std::filesystem;

/// Our own folder inside every install (the install record, the journal, staged downloads, backups during a change).
/// A manifest path may not start with it.
inline constexpr const char* kMetaDir = ".okayinstall";

/// True for exactly 64 hex digits (either case).
bool IsHex64(std::string_view s);
/// Lower-case hex of `n` bytes.
std::string HexOf(const std::uint8_t* p, std::size_t n);
/// SHA-256 of a file, as 64 lower-case hex digits, with the engine's one SHA-256 (okay/Crypto/Sha256.hpp; no new crypto).
/// `cancelled` is asked between 1 MiB pieces; `onBytes` is told how many bytes were read so far after each piece.
/// False when the file cannot be read, or on a cancel.
bool HashFile(const fs::path& file, std::string& sha256, const std::function<bool()>& cancelled = {},
              const std::function<void(std::uint64_t)>& onBytes = {});
/// A path as UTF-8 text (for logs, JSON and messages).
std::string PathText(const fs::path& p);
/// A UTF-8 relative path ("Tools/OkayEngine.exe") as a path (forward slashes become the platform's separator).
fs::path RelPath(std::string_view utf8);
/// "12.3 MB" / "512 KB" / "17 bytes" (powers of 1024).
std::string SizeText(std::uint64_t bytes);
/// The current UTC time as "2026-11-30T12:34:56Z".
std::string UtcNow();
/// Eight random hex digits for temporary names (std::random_device; not for secrets).
std::string RandomTag();

}  // namespace okayinstall
