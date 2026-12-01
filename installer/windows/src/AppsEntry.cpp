// The Apps & features entry's values (AppsEntry.hpp says which documentation it follows). Our own code.
#include "okayinstall/win/AppsEntry.hpp"

#include "okay/Core/StringUtil.hpp"
#include "okay/Crypto/Sha256.hpp"
#include "okayinstall/LongPath.hpp"
#include "okayinstall/SafePath.hpp"
#include "okayinstall/win/CommandLine.hpp"

namespace okayinstall::win {

Hive HiveFor(Scope s) { return s == Scope::AllUsers ? Hive::LocalMachine : Hive::CurrentUser; }

std::string AppsEntryKeyName(const std::string& product, const fs::path& root) {
    std::string text = okay::str::LowerAscii(root.generic_u8string());
    while (text.size() > 1 && text.back() == '/') text.pop_back();
    std::uint8_t d[32];
    okay::crypto::Sha256Hash(d, reinterpret_cast<const std::uint8_t*>(text.data()), text.size());
    return "OkayInstaller." + product + "." + HexOf(d, 6);
}

std::string AppsEntryKeyPath(const std::string& keyName) { return std::string(kUninstallRoot) + "\\" + keyName; }

bool VersionParts(const std::string& version, std::uint32_t& major, std::uint32_t& minor) {
    major = minor = 0;
    std::size_t i = 0;
    auto num = [&](std::uint32_t& out) {
        const std::size_t start = i;
        std::uint64_t v = 0;
        while (i < version.size() && version[i] >= '0' && version[i] <= '9' && i - start < 9) v = v * 10 + std::uint64_t(version[i++] - '0');
        out = std::uint32_t(v);
        return i > start;
    };
    if (!num(major)) return false;
    if (i < version.size() && version[i] == '.') { ++i; num(minor); }
    return true;
}

std::uint32_t KilobytesOf(std::uint64_t bytes) {
    const std::uint64_t kb = bytes / 1024 + (bytes % 1024 ? 1 : 0);
    return kb > 0xFFFFFFFFull ? 0xFFFFFFFFu : std::uint32_t(kb);
}

// A path as it is written in the registry: the ordinary form, never "\\?\" (Explorer and Apps & features read it as it is).
static std::string NativeText(const fs::path& p) {
    std::string s = PlainPath(p).u8string();
#if !defined(_WIN32)
    // The tests run on Linux with Windows-looking paths; on Windows u8string already uses backslashes.
    for (char& c : s) if (c == '/') c = '\\';
#endif
    return s;
}

bool BuildAppsEntry(const AppsEntryInfo& info, RegValues& out, std::string& err) {
    out.clear();
    if (info.product.empty() || info.displayName.empty()) { err = "the entry needs a product and a name"; return false; }
    if (info.root.empty() || !info.root.has_root_directory()) { err = "the install folder must be a full path"; return false; }
    if (info.installerExe.empty() || !info.installerExe.has_root_directory()) { err = "the installer program must be a full path"; return false; }
    const std::string exe = NativeText(info.installerExe);
    const std::string root = NativeText(info.root);
    if (QuoteProgram(exe).empty()) { err = "the installer program's path cannot be written in a command line"; return false; }

    const std::string shown = info.sideBySide && !info.version.empty() ? info.displayName + " " + info.version : info.displayName;
    out.push_back(Sz("DisplayName", shown));
    if (!info.version.empty()) out.push_back(Sz("DisplayVersion", info.version));
    if (!info.publisher.empty()) out.push_back(Sz("Publisher", info.publisher));
    std::uint32_t major = 0, minor = 0;
    if (VersionParts(info.version, major, minor)) {
        out.push_back(Dword("VersionMajor", major));
        out.push_back(Dword("VersionMinor", minor));
    }
    out.push_back(Sz("InstallLocation", root));
    std::string date = info.installDate;
    if (date.empty()) {
        const std::string now = UtcNow();   // "2026-11-30T12:34:56Z"
        date = now.substr(0, 4) + now.substr(5, 2) + now.substr(8, 2);
    }
    out.push_back(Sz("InstallDate", date));
    if (!info.iconRel.empty()) {
        if (!IsSafeRelative(info.iconRel)) { err = "the icon must be a file inside the install"; return false; }
        out.push_back(Sz("DisplayIcon", NativeText(info.root / RelPath(info.iconRel))));
    }
    out.push_back(Sz("UninstallString", JoinCommandLine(exe, {"--uninstall", "--root", root})));
    out.push_back(Sz("QuietUninstallString", JoinCommandLine(exe, {"--uninstall", "--quiet", "--root", root})));
    out.push_back(Sz("ModifyPath", JoinCommandLine(exe, {"--modify", "--root", root})));
    out.push_back(Dword("NoModify", 0));
    out.push_back(Dword("NoRepair", 1));
    out.push_back(Dword("EstimatedSize", KilobytesOf(info.installedBytes)));
    if (!info.helpLink.empty()) out.push_back(Sz("HelpLink", info.helpLink));
    if (!info.aboutUrl.empty()) out.push_back(Sz("URLInfoAbout", info.aboutUrl));
    return true;
}

std::vector<std::string> EntryValuesPastMaxPath(const AppsEntryInfo& info) {
    std::vector<std::string> out;
    if (PastMaxPath(info.root)) out.push_back("InstallLocation");
    if (!info.iconRel.empty() && PastMaxPath(info.root / RelPath(info.iconRel))) out.push_back("DisplayIcon");
    if (PastMaxPath(info.installerExe)) out.push_back("UninstallString");
    return out;
}

}  // namespace okayinstall::win
