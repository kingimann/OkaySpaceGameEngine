// The installer builder for exported games (GameInstaller.hpp). Our own design and code: the manifest is the core's
// (Manifest.hpp), the container is stage 3's (Container.cpp WriteContainer), the branding is Branding.cpp's.
#include "okayinstall/app/GameInstaller.hpp"

#include <algorithm>
#include <map>
#include <set>
#include <system_error>

#include "okay/Core/FileCopy.hpp"   // okay::CopyFileOver: MinGW copy_file with overwrite_existing fails over an existing file
#include "okay/Core/Json.hpp"
#include "okay/Core/StringUtil.hpp"
#include "okay/Crypto/Sha256.hpp"
#include "okayinstall/Durable.hpp"
#include "okayinstall/LongPath.hpp"   // SysPath / MakeDirs: paths over 260 characters on Windows (stage 8)
#include "LongPathForm.hpp"   // ListDir / WalkTree / RemoveAll / IsEmptyDir: folder walks safe past MAX_PATH
#include "okayinstall/SafePath.hpp"
#include "okayinstall/win/WinHttp.hpp"   // AllowedUrl

namespace okayinstall::app {

namespace json = okay::json;

namespace {

bool Fail(std::string& err, std::string why) { err = std::move(why); return false; }

const std::string* Str(const json::Value& o, const char* key) {
    const json::Value* v = o.Get(key);
    return v && v->IsString() ? &v->string : nullptr;
}
void ReadStr(const json::Value& o, const char* key, std::string& out) { if (const std::string* s = Str(o, key)) out = *s; }
void ReadBool(const json::Value& o, const char* key, bool& out) {
    const json::Value* v = o.Get(key);
    if (v && v->IsBool()) out = v->boolean;
}

bool IdChar(char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-'; }
bool IsId(const std::string& s) {
    if (s.empty() || s.size() > 64) return false;
    for (char c : s) if (!IdChar(c)) return false;
    return true;
}
bool OneLine(const std::string& s, std::size_t max) {
    if (s.size() > max) return false;
    for (unsigned char c : s) if (c < 0x20) return false;
    return true;
}

// '*' and '?' within one folder name; "**" across folders (also none).
bool Glob(const char* p, const char* s) {
    while (*p) {
        if (p[0] == '*' && p[1] == '*') {
            p += 2;
            if (*p == '/') ++p;   // "**/x" also matches "x" at the top
            for (const char* t = s;; ++t) {
                if (Glob(p, t)) return true;
                if (!*t) return false;
            }
        }
        if (*p == '*') {
            ++p;
            for (const char* t = s;; ++t) {
                if (Glob(p, t)) return true;
                if (!*t || *t == '/') return false;
            }
        }
        if (!*s) return false;
        if (*p == '?') { if (*s == '/') return false; }
        else if (okay::str::LowerAscii(std::string(1, *p)) != okay::str::LowerAscii(std::string(1, *s))) return false;   // Windows: no case
        ++p;
        ++s;
    }
    return *s == 0;
}

fs::path InProject(const fs::path& project, const std::string& p) {
    if (p.empty()) return {};
    const fs::path f = fs::u8path(p);
    return f.is_absolute() || project.empty() ? f : project / f;
}

bool ReadBytes(const fs::path& f, std::vector<std::uint8_t>& out, std::size_t max, std::string& err) {
    std::string t;
    if (!ReadSmallFile(f, t, max, err)) return false;
    out.assign(t.begin(), t.end());
    return true;
}

std::string Sha256Text(const std::string& text) {
    std::uint8_t d[32];
    okay::crypto::Sha256Hash(d, reinterpret_cast<const std::uint8_t*>(text.data()), text.size());
    return HexOf(d, 32);
}

// The container's own names: a game file may not take one, except LICENCE.txt (it is then also the licence shown).
bool ReservedEntry(const std::string& rel) {
    const std::string l = okay::str::LowerAscii(rel);
    return l == okay::str::LowerAscii(kManifestName) || l == okay::str::LowerAscii(kBrandingName) || l.rfind("branding/", 0) == 0;
}

}  // namespace

// ---- names ----

std::string ProductIdFrom(const std::string& name) {
    std::string out;
    for (unsigned char c : name) {
        char l = char(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
        if ((l >= 'a' && l <= 'z') || (l >= '0' && l <= '9')) out += l;
        else if (!out.empty() && out.back() != '-') out += '-';
        if (out.size() >= 64) break;
    }
    while (!out.empty() && out.back() == '-') out.pop_back();
    return out.empty() ? "game" : out;
}

std::string FolderNameFrom(const std::string& name) {
    std::string out;
    for (unsigned char c : name) {
        if (c < 0x20 || std::string("<>:\"/\\|?*").find(char(c)) != std::string::npos) c = ' ';
        if (c == ' ' && (out.empty() || out.back() == ' ')) continue;
        out += char(c);
    }
    while (!out.empty() && (out.back() == ' ' || out.back() == '.')) out.pop_back();
    if (out.size() > 80) out.resize(80);
    while (!out.empty() && (out.back() == ' ' || out.back() == '.' || (static_cast<unsigned char>(out.back()) & 0xC0) == 0x80 ||
                            static_cast<unsigned char>(out.back()) >= 0xC0))
        out.pop_back();   // never end inside a UTF-8 letter, nor with a dot or space
    if (out.empty() || IsReservedDeviceName(out)) out = "Game" + std::string(out.empty() ? "" : " " + out);
    return out;
}

std::string FileStemFrom(const std::string& name) {
    std::string out;
    for (unsigned char c : name)
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_') out += char(c);
    if (out.size() > 60) out.resize(60);
    return out.empty() ? "Game" : out;
}

bool MatchGroupPattern(const std::string& pattern, const std::string& path) {
    if (pattern.empty()) return false;
    if (pattern.back() == '/') {   // a folder: everything in it
        const std::string pre = okay::str::LowerAscii(pattern), p = okay::str::LowerAscii(path);
        return p.size() > pre.size() && p.compare(0, pre.size(), pre) == 0;
    }
    return Glob(pattern.c_str(), path.c_str());
}

// ---- the settings file ----

bool ParseGameInstallerSettings(const std::string& text, GameInstallerSettings& s, std::string& err) {
    s = GameInstallerSettings();
    json::Value root;
    std::string jerr;
    if (text.size() > (1u << 20) || !json::Parse(text, root, &jerr) || !root.IsObject()) return Fail(err, "the installer settings are not valid JSON: " + jerr);
    const std::string* kind = Str(root, "kind");
    if (!kind || *kind != "okay-game-installer") return Fail(err, "not an installer settings file");
    ReadStr(root, "productName", s.productName);
    ReadStr(root, "publisher", s.publisher);
    ReadStr(root, "version", s.version);
    ReadStr(root, "description", s.description);
    ReadStr(root, "logo", s.logo);
    ReadStr(root, "background", s.background);
    ReadStr(root, "accent", s.accent);
    ReadStr(root, "header", s.header);
    ReadStr(root, "licenceText", s.licenceText);
    ReadStr(root, "licenceFile", s.licenceFile);
    ReadBool(root, "offline", s.offline);
    ReadStr(root, "productId", s.productId);
    ReadStr(root, "installFolder", s.installFolder);
    ReadBool(root, "forEveryone", s.forEveryone);
    ReadStr(root, "website", s.website);
    ReadBool(root, "desktopShortcut", s.desktopShortcut);
    ReadBool(root, "online", s.online);
    ReadStr(root, "onlineUrl", s.onlineUrl);
    ReadBool(root, "pinManifest", s.pinManifest);
    ReadBool(root, "compress", s.compress);
    ReadStr(root, "exportFolder", s.exportFolder);
    ReadStr(root, "outputFolder", s.outputFolder);
    if (const json::Value* a = root.Get("groups"); a && a->IsArray()) {
        for (const json::Value& g : a->array) {
            if (!g.IsObject()) continue;
            InstallerGroup x;
            ReadStr(g, "id", x.id);
            ReadStr(g, "name", x.name);
            ReadStr(g, "description", x.description);
            ReadBool(g, "required", x.required);
            ReadBool(g, "default", x.selectedByDefault);
            if (const json::Value* p = g.Get("patterns"); p && p->IsArray())
                for (const json::Value& pv : p->array) if (pv.IsString()) x.patterns.push_back(pv.string);
            s.groups.push_back(std::move(x));
        }
    }
    if (const json::Value* a = root.Get("shortcuts"); a && a->IsArray()) {
        for (const json::Value& g : a->array) {
            if (!g.IsObject()) continue;
            BrandShortcut x;
            ReadStr(g, "name", x.name);
            ReadStr(g, "target", x.target);
            ReadBool(g, "startMenu", x.startMenu);
            ReadBool(g, "desktop", x.desktop);
            s.shortcuts.push_back(std::move(x));
        }
    }
    return true;
}

std::string WriteGameInstallerSettings(const GameInstallerSettings& s) {
    json::Value o = json::Value::Obj();
    o.Set("kind", json::Value::Str("okay-game-installer"));
    o.Set("formatVersion", json::Value::Num(1));
    o.Set("productName", json::Value::Str(s.productName));
    o.Set("publisher", json::Value::Str(s.publisher));
    o.Set("version", json::Value::Str(s.version));
    o.Set("description", json::Value::Str(s.description));
    o.Set("logo", json::Value::Str(s.logo));
    o.Set("background", json::Value::Str(s.background));
    o.Set("accent", json::Value::Str(s.accent));
    o.Set("header", json::Value::Str(s.header));
    o.Set("licenceText", json::Value::Str(s.licenceText));
    o.Set("licenceFile", json::Value::Str(s.licenceFile));
    o.Set("offline", json::Value::Boolean(s.offline));
    o.Set("productId", json::Value::Str(s.productId));
    o.Set("installFolder", json::Value::Str(s.installFolder));
    o.Set("forEveryone", json::Value::Boolean(s.forEveryone));
    o.Set("website", json::Value::Str(s.website));
    json::Value groups = json::Value::Arr();
    for (const InstallerGroup& g : s.groups) {
        json::Value v = json::Value::Obj();
        v.Set("id", json::Value::Str(g.id));
        v.Set("name", json::Value::Str(g.name));
        v.Set("description", json::Value::Str(g.description));
        v.Set("required", json::Value::Boolean(g.required));
        v.Set("default", json::Value::Boolean(g.selectedByDefault));
        json::Value pats = json::Value::Arr();
        for (const std::string& p : g.patterns) pats.Push(json::Value::Str(p));
        v.Set("patterns", std::move(pats));
        groups.Push(std::move(v));
    }
    o.Set("groups", std::move(groups));
    json::Value sc = json::Value::Arr();
    for (const BrandShortcut& b : s.shortcuts) {
        json::Value v = json::Value::Obj();
        v.Set("name", json::Value::Str(b.name));
        v.Set("target", json::Value::Str(b.target));
        v.Set("startMenu", json::Value::Boolean(b.startMenu));
        v.Set("desktop", json::Value::Boolean(b.desktop));
        sc.Push(std::move(v));
    }
    o.Set("shortcuts", std::move(sc));
    o.Set("desktopShortcut", json::Value::Boolean(s.desktopShortcut));
    o.Set("online", json::Value::Boolean(s.online));
    o.Set("onlineUrl", json::Value::Str(s.onlineUrl));
    o.Set("pinManifest", json::Value::Boolean(s.pinManifest));
    o.Set("compress", json::Value::Boolean(s.compress));
    o.Set("exportFolder", json::Value::Str(s.exportFolder));
    o.Set("outputFolder", json::Value::Str(s.outputFolder));
    return json::Write(o, 1);
}

std::vector<std::string> CheckGameInstallerSettings(const GameInstallerSettings& s) {
    std::vector<std::string> p;
    if (s.productName.empty()) p.push_back("Give the game a name.");
    else if (!OneLine(s.productName, 100)) p.push_back("The game's name must be one line of at most 100 characters.");
    if (!OneLine(s.publisher, 100)) p.push_back("The publisher must be one line of at most 100 characters.");
    if (!IsVersionText(s.version)) p.push_back("The version must be 1 to 4 numbers with dots between them, such as 1.0.0.");
    if (s.description.size() > 2000) p.push_back("The description is longer than 2000 characters.");
    std::uint32_t rgb = 0;
    if (!ParseColour(s.accent, rgb)) p.push_back("The accent colour must look like #3a7bd5.");
    if (!ParseColour(s.header, rgb)) p.push_back("The header colour must look like #16202b.");
    if (!s.productId.empty() && !IsId(s.productId)) p.push_back("The product id may only use a-z, 0-9, '-' and '_' (at most 64).");
    if (!s.installFolder.empty() && FolderNameFrom(s.installFolder) != s.installFolder)
        p.push_back("The install folder name has characters Windows does not allow (< > : \" / \\ | ? *), or ends with a dot or space.");
    if (!s.offline && !s.online) p.push_back("Choose an offline installer, an online installer, or both.");
    if (s.online) {
        if (s.onlineUrl.empty()) p.push_back("The online installer needs the address where you will upload the online folder.");
        else {
            std::string probe = s.onlineUrl, why;
            for (std::size_t at = probe.find("{channel}"); at != std::string::npos; at = probe.find("{channel}")) probe.replace(at, 9, "latest");
            if (!win::AllowedUrl(probe, why)) p.push_back("The online address cannot be used: " + why);
        }
    }
    std::set<std::string> ids{"game"};
    for (const InstallerGroup& g : s.groups) {
        const std::string id = g.id.empty() ? ProductIdFrom(g.name) : g.id;
        if (g.name.empty()) p.push_back("Every optional part needs a name.");
        if (!IsId(id)) p.push_back("The part \"" + g.name + "\" has an id with characters other than a-z, 0-9, '-' and '_'.");
        else if (!ids.insert(id).second) p.push_back("Two parts are called \"" + id + "\" (the main game is \"game\").");
        if (g.patterns.empty()) p.push_back("The part \"" + g.name + "\" has no files: add a folder such as Movies/ or a pattern such as *.mp4.");
    }
    if (s.shortcuts.size() > kMaxShortcuts) p.push_back("At most 8 shortcuts.");
    for (const BrandShortcut& b : s.shortcuts) {
        std::string why;
        if (b.name.empty() || FolderNameFrom(b.name) != b.name) p.push_back("A shortcut's name must be a plain name Windows allows (\"" + b.name + "\").");
        if (!IsSafeRelative(b.target, &why)) p.push_back("The shortcut \"" + b.name + "\" must point to a file in the game, such as MyGame.exe.");
    }
    return p;
}

// ---- building ----

Branding BrandingFrom(const GameInstallerSettings& s, bool hasLogo, bool hasBackground) {
    Branding b;
    b.productName = s.productName;
    b.publisher = s.publisher;
    b.version = s.version;
    b.description = s.description;
    b.website = s.website;
    b.hasAccent = ParseColour(s.accent, b.accent);
    b.hasHeader = ParseColour(s.header, b.header);
    if (hasLogo) b.logo = kBrandLogoName;
    if (hasBackground) b.background = kBrandBackgroundName;
    b.scopeSet = true;
    b.scope = s.forEveryone ? Scope::AllUsers : Scope::PerUser;
    b.desktopShortcut = s.desktopShortcut;
    b.shortcuts = s.shortcuts;
    return b;
}

bool MakeGameManifest(const GameInstallerSettings& s, const fs::path& exportDir, Manifest& m, std::string& err) {
    m = Manifest();
    std::error_code ec;
    if (!fs::is_directory(SysPath(exportDir), ec)) return Fail(err, "the exported game folder " + PathText(exportDir) + " was not found (build the game first)");
    m.product = s.productId.empty() ? ProductIdFrom(s.productName) : s.productId;
    m.displayName = s.productName;
    m.version = s.version;
    m.channel = Channel::Stable;
    m.installFolder = s.installFolder.empty() ? FolderNameFrom(s.productName) : s.installFolder;
    m.components.push_back({"game", s.productName.empty() ? "The game" : s.productName, "The game itself.", true, true});
    std::vector<std::string> groupIds;
    for (const InstallerGroup& g : s.groups) {
        Component c;
        c.id = g.id.empty() ? ProductIdFrom(g.name) : g.id;
        c.name = g.name;
        c.description = g.description;
        c.required = g.required;
        c.selectedByDefault = g.required || g.selectedByDefault;
        m.components.push_back(c);
        groupIds.push_back(c.id);
    }
    std::vector<std::string> rels;
    fs::path link;
    okaylongpath::WalkTree(exportDir, [&](const okaylongpath::DirEntry& e) {   // entries are exportDir's path plus their names
        if (e.link) { link = e.path; return false; }
        std::error_code e2;
        if (e.directory || !fs::is_regular_file(SysPath(e.path), e2)) return true;
        std::string r = PathText(e.path.lexically_relative(exportDir));
        std::replace(r.begin(), r.end(), '\\', '/');
        rels.push_back(r);
        return true;
    }, ec);
    if (!link.empty()) return Fail(err, "the export has a link (" + PathText(link) + "); installers carry only plain files");
    if (ec) return Fail(err, "cannot read the exported game folder: " + ec.message());
    if (rels.empty()) return Fail(err, "the exported game folder is empty (build the game first)");
    std::sort(rels.begin(), rels.end());
    std::set<std::string> used;
    for (const std::string& r : rels) {
        std::string why;
        if (!IsSafeRelative(r, &why)) return Fail(err, "the exported file \"" + r + "\" cannot be installed: " + why);
        if (ReservedEntry(r)) return Fail(err, "the exported file \"" + r + "\" has a name the installer uses itself; rename it");
        FileEntry f;
        f.path = r;
        const fs::path abs = exportDir / RelPath(r);
        f.size = fs::file_size(SysPath(abs), ec);
        if (ec || !HashFile(abs, f.sha256)) return Fail(err, "cannot read " + PathText(abs));
        f.component = "game";
        for (std::size_t i = 0; i < s.groups.size() && f.component == "game"; ++i)
            for (const std::string& p : s.groups[i].patterns)
                if (MatchGroupPattern(p, r)) { f.component = groupIds[i]; break; }
        used.insert(f.component);
        m.files.push_back(std::move(f));
    }
    if (!used.count("game")) return Fail(err, "every exported file is in an optional part: the game itself would install nothing");
    // A part with no files would show an empty checkbox: leave it out, and say so.
    std::vector<Component> kept;
    for (const Component& c : m.components) if (used.count(c.id)) kept.push_back(c);
    m.components = kept;
    return ValidateManifest(m, err);
}

std::string QuietCommandLine(const GameBuildResult& r, const GameInstallerSettings& s) {
    const fs::path exe = !r.setupExe.empty() ? r.setupExe : r.onlineStub;
    std::string line = "\"" + PathText(exe.filename()) + "\" --install --quiet --accept-licence";
    if (s.forEveryone) line += " --scope machine";
    line += " [--dir \"<folder>\"]";
    if (r.manifest.components.size() > 1) {
        std::string ids;
        for (const Component& c : r.manifest.components) if (!c.required) ids += (ids.empty() ? "" : ",") + c.id;
        if (!ids.empty()) line += " [--components " + ids + " | none]";
    }
    return line;
}

bool BuildGameInstaller(const GameBuildInput& in, GameBuildResult& out) {
    out = GameBuildResult();
    const GameInstallerSettings& s = in.settings;
    const std::vector<std::string> problems = CheckGameInstallerSettings(s);
    if (!problems.empty()) return Fail(out.error, problems[0]);
    std::error_code ec;
    if (!fs::is_regular_file(SysPath(in.installerProgram), ec))
        return Fail(out.error, "OkayInstaller was not found at " + PathText(in.installerProgram) + " (it ships with the editor)");
    {   // the program we build on must not carry a payload of its own
        Container probe;
        std::string why;
        if (probe.Open(in.installerProgram, why) || probe.Found())
            return Fail(out.error, "the installer program at " + PathText(in.installerProgram) + " already carries files; use the plain OkayInstaller");
    }
    if (!MakeGameManifest(s, in.exportDir, out.manifest, out.error)) return false;

    // Pictures: PNG, within the size limits, and readable by the engine's decoder.
    std::vector<std::uint8_t> logo, back;
    auto picture = [&](const std::string& p, int maxSide, const std::string& what, std::vector<std::uint8_t>& bytes) {
        if (p.empty()) return true;
        const fs::path f = InProject(in.projectDir, p);
        std::string why;
        if (!fs::is_regular_file(SysPath(f), ec)) return Fail(out.error, what + " " + PathText(f) + " was not found");
        if (!ReadBytes(f, bytes, kMaxBrandPngBytes, why)) return Fail(out.error, what + " cannot be read (" + why + "); at most 8 MB");
        if (!CheckBrandPng(bytes, maxSide, what, why)) return Fail(out.error, why);
        if (in.checkImage && !in.checkImage(bytes, why)) return Fail(out.error, what + " cannot be read by the engine: " + why);
        return true;
    };
    if (!picture(s.logo, kMaxLogoSide, "The logo", logo) || !picture(s.background, kMaxBackgroundSide, "The background picture", back)) return false;

    // The licence: the file, else the text, else a game file named LICENCE.txt, else none (the program's short default).
    std::string licence = s.licenceText;
    if (!s.licenceFile.empty()) {
        std::string why;
        if (!ReadSmallFile(InProject(in.projectDir, s.licenceFile), licence, 1u << 20, why)) return Fail(out.error, "the licence file cannot be read: " + why);
    }
    bool gameHasLicence = false;
    for (const FileEntry& f : out.manifest.files)
        if (okay::str::LowerAscii(f.path) == okay::str::LowerAscii(kLicenceName)) gameHasLicence = true;
    if (gameHasLicence && !licence.empty())
        return Fail(out.error, "the game has its own LICENCE.txt and a licence is set here too: keep one of them");

    Branding brand = BrandingFrom(s, !logo.empty(), !back.empty());
    std::string why;
    if (!ValidateBranding(brand, why)) return Fail(out.error, "the branding: " + why);

    MakeDirs(in.outDir, ec);
    if (ec) return Fail(out.error, "cannot make " + PathText(in.outDir) + ": " + ec.message());
    const fs::path work = in.outDir / (".okayinstaller-build-" + RandomTag());
    MakeDirs(work / "branding", ec);
    struct Cleanup { fs::path p; ~Cleanup() { std::error_code e; okaylongpath::RemoveAll(p, e); } } cleanup{work};

    const std::string manifestText = WriteManifest(out.manifest);
    out.manifestSha256 = Sha256Text(manifestText);
    if (!WriteDurable(work / kManifestName, manifestText, why)) return Fail(out.error, why);
    if (!logo.empty() && !WriteDurable(work / RelPath(kBrandLogoName), std::string(logo.begin(), logo.end()), why)) return Fail(out.error, why);
    if (!back.empty() && !WriteDurable(work / RelPath(kBrandBackgroundName), std::string(back.begin(), back.end()), why)) return Fail(out.error, why);
    if (!licence.empty() && !WriteDurable(work / kLicenceName, licence, why)) return Fail(out.error, why);

    auto brandingEntries = [&](const Branding& b, std::vector<WriteEntry>& e) {
        const fs::path file = work / ("branding-" + RandomTag() + ".json");
        std::string w;
        if (!WriteDurable(file, WriteBranding(b), w)) return Fail(out.error, w);
        e.push_back({kBrandingName, file});
        if (!logo.empty()) e.push_back({kBrandLogoName, work / RelPath(kBrandLogoName)});
        if (!back.empty()) e.push_back({kBrandBackgroundName, work / RelPath(kBrandBackgroundName)});
        if (!licence.empty()) e.push_back({kLicenceName, work / kLicenceName});
        return true;
    };
    const std::string stem = FileStemFrom(s.productName);

    if (s.offline) {
        std::vector<WriteEntry> e;
        e.push_back({kManifestName, work / kManifestName});
        if (!brandingEntries(brand, e)) return false;
        for (const FileEntry& f : out.manifest.files) e.push_back({f.path, in.exportDir / RelPath(f.path)});
        out.setupExe = in.outDir / (stem + "-Setup.exe");
        if (!WriteContainer(out.setupExe, e, why, in.installerProgram, s.compress ? in.compress : CompressFn(), in.progress))
            return Fail(out.error, "cannot write " + PathText(out.setupExe) + ": " + why);
        out.setupBytes = fs::file_size(SysPath(out.setupExe), ec);
        out.notes.push_back("Offline installer: " + PathText(out.setupExe) + " (" + SizeText(out.setupBytes) + ").");
    }
    if (s.online) {
        // online/: the files at their install paths, the manifest and the licence, to upload to the address as they are.
        const fs::path folder = in.outDir / "online";
        const fs::path tmp = in.outDir / ("online.tmp-" + RandomTag());
        for (const FileEntry& f : out.manifest.files) {
            const fs::path to = tmp / RelPath(f.path);
            MakeDirs(to.parent_path(), ec);
            okay::CopyFileOver(SysPath(in.exportDir / RelPath(f.path)), SysPath(to), ec);
            if (ec) { okaylongpath::RemoveAll(tmp, ec); return Fail(out.error, "cannot copy " + f.path + " to the online folder: " + ec.message()); }
        }
        if (!WriteDurable(tmp / kManifestName, manifestText, why) || (!licence.empty() && !WriteDurable(tmp / kLicenceName, licence, why))) {
            okaylongpath::RemoveAll(tmp, ec);
            return Fail(out.error, why);
        }
        // Replace an earlier online/ only when it is one of ours (it has a manifest): never someone else's folder.
        if (fs::exists(SysPath(folder), ec)) {
            if (!fs::is_regular_file(SysPath(folder / kManifestName), ec)) {
                okaylongpath::RemoveAll(tmp, ec);
                return Fail(out.error, PathText(folder) + " exists and was not made by the installer builder; move it away first");
            }
            okaylongpath::RemoveAll(folder, ec);
        }
        fs::rename(SysPath(tmp), SysPath(folder), ec);
        if (ec) { okaylongpath::RemoveAll(tmp, ec); return Fail(out.error, "cannot rename the online folder: " + ec.message()); }
        out.onlineFolder = folder;

        Branding ob = brand;
        ob.onlineUrl = s.onlineUrl;
        if (s.pinManifest) ob.manifestSha256 = out.manifestSha256;
        if (!ValidateBranding(ob, why)) return Fail(out.error, "the online branding: " + why);
        std::vector<WriteEntry> e;
        if (!brandingEntries(ob, e)) return false;
        out.onlineStub = in.outDir / (stem + "-Setup-Online.exe");
        if (!WriteContainer(out.onlineStub, e, why, in.installerProgram, in.compress, {}))
            return Fail(out.error, "cannot write " + PathText(out.onlineStub) + ": " + why);
        out.notes.push_back("Online installer: " + PathText(out.onlineStub) + ". Upload everything in " + PathText(folder) + " to " +
                            s.onlineUrl + (s.pinManifest ? " (this installer only accepts this exact build; build it again after uploading a new one)." : "."));
    }
    out.notes.push_back("Install with no window: " + QuietCommandLine(out, s));
    out.ok = true;
    return true;
}

}  // namespace okayinstall::app
