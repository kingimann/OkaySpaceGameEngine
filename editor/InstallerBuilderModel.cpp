// File > Game Installer...: the model (InstallerBuilderModel.hpp). Our own code.
#include "InstallerBuilderModel.hpp"

#include <cstdlib>
#include <system_error>

#include "ProjectCreate.hpp"                 // okayproj::layout::SettingsFile, ResolveInProject, WriteTextAtomic, ReadText
#include "okay/Core/ImageDecode.hpp"
#include "okay/Core/ImageWrite.hpp"
#include "okayinstall/Durable.hpp"
#include "okayinstall/Platform.hpp"

namespace oked::instbuild {

namespace fs = std::filesystem;
using namespace okayinstall;
using namespace okayinstall::app;

bool EnginePngCheck(const std::vector<std::uint8_t>& png, std::string& err) {
    if (okay::DetectImageFormat(png.data(), png.size()) != okay::ImageFormat::PNG) { err = "is not a PNG file"; return false; }
    okay::DecodedImage img;
    if (!okay::DecodeImage(png.data(), png.size(), img, &err)) return false;
    return true;
}

std::string Model::SettingsPath() const {
    if (project_.empty()) return "";
    return okayproj::layout::SettingsFile(fs::path(project_), kGameInstallerSettingsName, std::string(".okay/") + kGameInstallerSettingsName).string();
}

bool Model::Load(const BuildFacts& facts, std::string& err) {
    project_ = facts.projectDir;
    facts_ = facts;
    s = GameInstallerSettings();
    dirty_ = false;
    fromFile_ = false;
    built_ = false;
    last_ = GameBuildResult();
    bool ok = true;
    const std::string path = SettingsPath();
    std::error_code ec;
    if (!path.empty() && fs::is_regular_file(path, ec)) {
        std::string text;
        if (!okayproj::ReadText(path, text) || !ParseGameInstallerSettings(text, s, err)) {
            if (err.empty()) err = "cannot read " + path;
            s = GameInstallerSettings();
            ok = false;
        } else {
            fromFile_ = true;
        }
    }
    ApplyDefaults(facts);
    dirty_ = false;   // defaults are not a change: nothing is written until the developer changes something
    return ok;
}

void Model::ApplyDefaults(const BuildFacts& f) {
    facts_ = f;
    if (s.productName.empty()) s.productName = f.gameName.empty() ? "My Game" : f.gameName;
    if (s.publisher.empty() && f.company != "OkaySpace") s.publisher = f.company;   // "OkaySpace" is the Build window's placeholder
    if ((s.version.empty() || (!fromFile_ && s.version == "1.0.0")) && IsVersionText(f.version)) s.version = f.version;
    if (s.description.empty()) s.description = "Thank you for playing " + s.productName + ".";
    if (s.licenceText.empty() && s.licenceFile.empty())
        s.licenceText = s.productName + "\n\nYou may install and play this game on your own computers. The game is provided as it is, "
                                         "without warranty of any kind.\n";
}

bool Model::Save(std::string& err) {
    if (!dirty_) return true;
    const std::string path = SettingsPath();
    if (path.empty()) { err = "open a project first"; return false; }
    std::error_code ec;
    fs::create_directories(fs::path(path).parent_path(), ec);
    if (!okayproj::WriteTextAtomic(path, WriteGameInstallerSettings(s), &err)) return false;
    dirty_ = false;
    fromFile_ = true;
    return true;
}

std::string Model::ResolvePath(const std::string& p) const { return okayproj::layout::ResolveInProject(project_, p); }

std::string Model::ExportDir() const { return ResolvePath(s.exportFolder.empty() ? facts_.outputDir : s.exportFolder); }

std::string Model::OutputDir() const { return ResolvePath(s.outputFolder.empty() ? std::string("Builds/Installer") : s.outputFolder); }

std::string Model::PictureProblem(const std::string& p, bool background) const {
    if (p.empty()) return "";
    const std::string what = background ? "The background picture" : "The logo";
    const fs::path f = fs::u8path(ResolvePath(p));
    std::error_code ec;
    if (!fs::is_regular_file(f, ec)) return what + " was not found (" + f.u8string() + ").";
    std::string text, err;
    if (!ReadSmallFile(f, text, kMaxBrandPngBytes, err)) return what + " cannot be read or is larger than 8 MB.";
    const std::vector<std::uint8_t> bytes(text.begin(), text.end());
    if (!CheckBrandPng(bytes, background ? kMaxBackgroundSide : kMaxLogoSide, what, err)) return err + ".";
    if (!EnginePngCheck(bytes, err)) return what + " cannot be read by the engine: " + err + ".";
    return "";
}

std::string Model::ExportProblem() const {
    const std::string d = ExportDir();
    std::error_code ec;
    if (d.empty()) return "Choose the exported game's folder (build the game first: File > Build Settings...).";
    if (!fs::is_directory(fs::u8path(d), ec)) return "The exported game was not found in " + d + ". Build the game first (File > Build Settings...).";
    if (fs::is_empty(fs::u8path(d), ec)) return "The exported game folder " + d + " is empty. Build the game first.";
    return "";
}

std::vector<std::string> Model::Problems() const {
    std::vector<std::string> p = CheckGameInstallerSettings(s);
    for (const std::string& x : {PictureProblem(s.logo, false), PictureProblem(s.background, true), ExportProblem()})
        if (!x.empty()) p.push_back(x);
    return p;
}

Branding Model::PreviewBranding() const {
    Branding b = BrandingFrom(s, !s.logo.empty(), !s.background.empty());
    return b;
}

std::string Model::PreviewFolder() const {
    Manifest m;
    m.product = s.productId.empty() ? ProductIdFrom(s.productName) : s.productId;
    m.displayName = s.productName;
    m.version = IsVersionText(s.version) ? s.version : "1.0.0";
    m.installFolder = s.installFolder.empty() ? FolderNameFrom(s.productName) : s.installFolder;
    const std::unique_ptr<Platform> p = MakeHostPlatform();
    if (!p) return m.installFolder;
    return PathText(DefaultRoot(*p, s.forEveryone ? Scope::AllUsers : Scope::PerUser, m, false));
}

void Model::AddGroup() {
    InstallerGroup g;
    g.name = "Extras";
    g.id = "extras";
    for (int n = 2; ; ++n) {
        bool taken = false;
        for (const InstallerGroup& o : s.groups) taken = taken || o.id == g.id;
        if (!taken) break;
        g.id = "extras-" + std::to_string(n);
        g.name = "Extras " + std::to_string(n);
    }
    g.description = "Optional files the player can leave out.";
    g.patterns = {"Extras/"};
    s.groups.push_back(g);
    dirty_ = true;
}

void Model::RemoveGroup(std::size_t i) {
    if (i < s.groups.size()) { s.groups.erase(s.groups.begin() + long(i)); dirty_ = true; }
}

std::string Model::PatternsText(std::size_t i) const {
    std::string t;
    if (i >= s.groups.size()) return t;
    for (const std::string& p : s.groups[i].patterns) t += (t.empty() ? "" : ", ") + p;
    return t;
}

void Model::SetPatternsText(std::size_t i, const std::string& text) {
    if (i >= s.groups.size()) return;
    std::vector<std::string> out;
    std::string cur;
    for (char c : text + ",") {
        if (c == ',' || c == ';') {
            while (!cur.empty() && cur.front() == ' ') cur.erase(cur.begin());
            while (!cur.empty() && cur.back() == ' ') cur.pop_back();
            if (!cur.empty()) out.push_back(cur);
            cur.clear();
        } else {
            cur += c == '\\' ? '/' : c;   // Windows folders typed with '\' match the export's '/' paths
        }
    }
    s.groups[i].patterns = out;
    dirty_ = true;
}

void Model::AddShortcut() {
    BrandShortcut b;
    b.name = FolderNameFrom(s.productName);
    b.target = FileStemFrom(facts_.gameName.empty() ? s.productName : facts_.gameName) + ".exe";
    s.shortcuts.push_back(b);
    dirty_ = true;
}

void Model::RemoveShortcut(std::size_t i) {
    if (i < s.shortcuts.size()) { s.shortcuts.erase(s.shortcuts.begin() + long(i)); dirty_ = true; }
}

std::string Model::FindInstallerProgram(const std::string& editorDir) {
    std::error_code ec;
    if (const char* e = std::getenv("OKAY_INSTALLER_PROGRAM"); e && *e && fs::is_regular_file(fs::u8path(e), ec)) return e;
    const fs::path d = fs::u8path(editorDir);
    for (const fs::path& c : {d / "OkayInstaller.exe", d / "okay-installer", d / "bin" / "okay-installer", d.parent_path() / "bin" / "okay-installer"})
        if (!editorDir.empty() && fs::is_regular_file(c, ec)) return PathText(c);
    return "";
}

bool Model::MakeBuildInput(const std::string& program, GameBuildInput& in, std::string& err) const {
    const std::vector<std::string> p = Problems();
    if (!p.empty()) { err = p[0]; return false; }
    if (program.empty()) { err = "OkayInstaller was not found beside the editor (Tools/OkayInstaller.exe ships with the release)."; return false; }
    in = GameBuildInput();
    in.settings = s;
    in.projectDir = fs::u8path(project_);
    in.exportDir = fs::u8path(ExportDir());
    in.installerProgram = fs::u8path(program);
    in.outDir = fs::u8path(OutputDir());
    in.checkImage = EnginePngCheck;
    in.compress = [](const std::uint8_t* d, std::size_t n) { return okay::ImageWrite::Deflate(d, n); };
    return true;
}

void Model::Finished(const GameBuildResult& r) {
    last_ = r;
    built_ = true;
}

std::vector<std::string> Model::ResultLines() const {
    std::vector<std::string> out;
    if (!built_) return out;
    if (!last_.ok) { out.push_back("The installer was not built: " + last_.error); return out; }
    out = last_.notes;
    out.push_back("Signing: Windows SmartScreen warns about unsigned installers. Sign " +
                  (last_.setupExe.empty() ? std::string("the installer") : last_.setupExe.filename().u8string()) +
                  " with your own code-signing certificate (signtool) before you share it.");
    return out;
}

}  // namespace oked::instbuild
