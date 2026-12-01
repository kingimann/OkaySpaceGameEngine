// OkayInstaller core: long paths on Windows (LongPath.hpp). The one implementation is shared/LongPathForm.hpp (stage 8), so
// the Windows backend, the installer program and the launcher make exactly the same decision; these are its core names.
// Written from Microsoft's "Naming Files, Paths, and Namespaces" and "Maximum Path Length Limitation" pages; our own code.
// The Windows half is compiled with MinGW and was not run on Windows here (unverified).
#include "okayinstall/LongPath.hpp"

#include "LongPathForm.hpp"

namespace okayinstall {

static_assert(kExtendedFrom == okaylongpath::kExtendedFrom, "one threshold for the core and the shared helper");

std::wstring ToExtendedLength(std::wstring_view path, std::string* why) { return okaylongpath::ToExtendedLength(path, why); }
std::wstring FromExtendedLength(std::wstring_view path) { return okaylongpath::FromExtendedLength(path); }
fs::path SysPath(const fs::path& p) { return okaylongpath::SysPath(p); }
fs::path PlainPath(const fs::path& p) { return okaylongpath::PlainPath(p); }
bool PastMaxPath(const fs::path& p) { return okaylongpath::PastMaxPath(p); }
bool MakeDirs(const fs::path& dir, std::error_code& ec) { return okaylongpath::MakeDirs(dir, ec); }

}  // namespace okayinstall
