// The shortcut plan and the fake shell (Shortcuts.hpp says which documentation it follows). Our own code.
#include "okayinstall/win/Shortcuts.hpp"

#include <cstdlib>
#include <sstream>

#include "okay/Core/StringUtil.hpp"
#include "okayinstall/Durable.hpp"
#include "okayinstall/LongPath.hpp"
#include "okayinstall/SafePath.hpp"

namespace okayinstall::win {

std::string SafeLinkName(const std::string& name) {
    std::string s;
    for (unsigned char c : name) {
        const bool bad = c < 32 || c == '<' || c == '>' || c == ':' || c == '"' || c == '/' || c == '\\' || c == '|' ||
                         c == '?' || c == '*';
        const char put = bad ? ' ' : char(c);
        if (put == ' ' && (s.empty() || s.back() == ' ')) continue;
        s += put;
    }
    while (!s.empty() && (s.back() == ' ' || s.back() == '.')) s.pop_back();
    if (s.size() > 120) {
        s.resize(120);
        // Do not cut a UTF-8 sequence in half.
        while (!s.empty() && (static_cast<unsigned char>(s.back()) & 0xC0) == 0x80) s.pop_back();
        if (!s.empty() && static_cast<unsigned char>(s.back()) >= 0xC0) s.pop_back();
        while (!s.empty() && (s.back() == ' ' || s.back() == '.')) s.pop_back();
    }
    return !s.empty() && IsReservedDeviceName(s) ? "_" + s : s;
}

static std::string Folded(const fs::path& p) {
    std::string s = okay::str::LowerAscii(p.generic_u8string());
    for (char& c : s) if (c == '\\') c = '/';
    while (s.size() > 1 && s.back() == '/') s.pop_back();
    return s;
}

bool PointsInside(const fs::path& target, const fs::path& root) {
    const std::string t = Folded(target), r = Folded(root);
    if (r.empty() || t.size() < r.size() || t.compare(0, r.size(), r) != 0) return false;
    return t.size() == r.size() || t[r.size()] == '/';
}

bool PlanShortcuts(const std::vector<ShortcutWish>& wishes, const Manifest& m, const std::set<std::string>& selection,
                   const fs::path& root, Scope scope, const ShellFolders& folders, const ShortcutOptions& opt,
                   std::vector<PlannedLink>& out, std::string& err) {
    out.clear();
    std::set<std::string> have;
    for (const FileEntry* f : m.FilesOf(selection)) have.insert(okay::str::LowerAscii(f->path));
    const fs::path menu = scope == Scope::AllUsers ? folders.commonPrograms : folders.userPrograms;
    const fs::path desk = scope == Scope::AllUsers ? folders.publicDesktop : folders.userDesktop;
    std::set<std::string> names;
    for (const ShortcutWish& w : wishes) {
        std::string why;
        if (!IsSafeRelative(w.target, &why)) { err = "the shortcut \"" + w.name + "\" has a bad target: " + why; return false; }
        if (!have.count(okay::str::LowerAscii(w.target))) continue;   // that program is not installed
        std::string name = SafeLinkName(opt.sideBySide && !m.version.empty() ? w.name + " " + m.version : w.name);
        if (name.empty()) { err = "a shortcut has no usable name"; return false; }
        if (!names.insert(okay::str::LowerAscii(name)).second) { err = "two shortcuts are both called \"" + name + "\""; return false; }
        LinkSpec spec;
        spec.target = PlainPath(root) / RelPath(w.target);   // kept inside the .lnk: never the "\\?\" form
        spec.args = w.args;
        spec.workDir = spec.target.parent_path();
        spec.icon = spec.target;
        spec.description = w.description;
        if (w.startMenu && opt.startMenu) {
            if (menu.empty()) { err = "the Start menu folder is not known"; return false; }
            out.push_back({menu / fs::u8path(name + ".lnk"), spec});
        }
        if (w.desktop && opt.desktop) {
            if (desk.empty()) { err = "the Desktop folder is not known"; return false; }
            out.push_back({desk / fs::u8path(name + ".lnk"), spec});
        }
    }
    return true;
}

LinkSpec StoredLinkSpec(const LinkSpec& spec) {
    LinkSpec s = spec;
    s.target = PlainPath(spec.target);
    s.workDir = PlainPath(spec.workDir);
    s.icon = PlainPath(spec.icon);
    return s;
}

std::vector<std::string> LinkFieldsPastMaxPath(const LinkSpec& spec) {
    std::vector<std::string> out;
    if (PastMaxPath(spec.target)) out.push_back("target");
    if (PastMaxPath(spec.workDir)) out.push_back("working folder");
    if (!spec.icon.empty() && PastMaxPath(spec.icon)) out.push_back("icon");
    return out;
}

std::string LongLinkNote(const LinkSpec& spec) {
    const std::vector<std::string> f = LinkFieldsPastMaxPath(spec);
    if (f.empty()) return {};
    std::string names;
    for (std::size_t i = 0; i < f.size(); ++i) names += (i ? (i + 1 == f.size() ? " and " : ", ") : "") + f[i];
    return "its " + names + " " + (f.size() == 1 ? "is" : "are") +
           " 260 characters or longer: Windows opens it only when long paths are turned on for this PC";
}

// ---- FakeShell: "okay-fake-link" then one line per field ----------------------------------------------------------

bool FakeShell::WriteLink(const fs::path& link, const LinkSpec& spec, std::string& err) {
    if (failWrites) { err = "the shell refused to save the shortcut (test)"; return false; }
    std::error_code ec;
    if (!fs::is_directory(SysPath(link.parent_path()), ec)) { err = "the folder for the shortcut does not exist"; return false; }
    std::string text = "okay-fake-link\n" + spec.target.u8string() + "\n" + spec.args + "\n" + spec.workDir.u8string() + "\n" +
                       spec.icon.u8string() + "\n" + std::to_string(spec.iconIndex) + "\n" + spec.description + "\n";
    return WriteDurable(link, text, err);
}

bool FakeShell::ReadLink(const fs::path& link, LinkSpec& out, std::string& err) {
    std::string text;
    if (!ReadSmallFile(link, text, 1u << 16, err)) return false;
    std::istringstream in(text);
    std::string magic, target, args, wd, icon, index, desc;
    std::getline(in, magic);
    if (magic != "okay-fake-link") { err = "not a shortcut"; return false; }
    std::getline(in, target);
    std::getline(in, args);
    std::getline(in, wd);
    std::getline(in, icon);
    std::getline(in, index);
    std::getline(in, desc);
    out.target = fs::u8path(target);
    out.args = args;
    out.workDir = fs::u8path(wd);
    out.icon = fs::u8path(icon);
    out.iconIndex = std::atoi(index.c_str());
    out.description = desc;
    return true;
}

#if !defined(_WIN32)
ShellFolders HostShellFolders() { return {}; }
std::unique_ptr<Shell> MakeHostShell() { return nullptr; }
#endif

}  // namespace okayinstall::win
