// The editor's File > Game Installer... model (editor/InstallerBuilderModel.hpp), without the editor: beginner defaults from
// the Build window, saved with the project (ProjectSettings/installer.json, or .okay/ in an older project) and read back, a
// damaged file kept until a change, picture problems, the Advanced lists, the export and output folders, the preview's folder,
// and a build through MakeBuildInput. Written for this repository.
#include <cstdlib>

#include "InstallerBuilderModel.hpp"
#include "TestSupport.hpp"
#include "okay/Core/ImageWrite.hpp"

using namespace okayinstall;
using namespace okayinstall::app;
using namespace okayinstall::test;
using oked::instbuild::BuildFacts;
using oked::instbuild::Model;

namespace {

bool Exists(const fs::path& p) { std::error_code ec; return fs::exists(p, ec); }

std::string Png(int w, int h) {
    std::vector<std::uint8_t> px(std::size_t(w) * std::size_t(h) * 4, 200);
    const std::vector<std::uint8_t> png = okay::ImageWrite::EncodePNG(w, h, 4, px.data());
    return std::string(png.begin(), png.end());
}

}  // namespace

int main() {
    const fs::path base = fs::temp_directory_path() / ("okayinstall-builder-model-" + RandomTag());
    const fs::path project = base / "MyProject";
    fs::create_directories(project / "ProjectSettings");
    BuildFacts f;
    f.projectDir = PathText(project);
    f.gameName = "Rocket Kart";
    f.version = "0.4.1";
    f.company = "Kart Co";
    f.outputDir = "Builds/RocketKart";

    // 1. A project without installer settings: beginner defaults from the Build window, nothing written yet.
    Model m;
    std::string err;
    CHECK_MSG(m.Load(f, err), err);
    CHECK(!m.loadedFromFile() && !m.dirty());
    CHECK(m.s.productName == "Rocket Kart" && m.s.publisher == "Kart Co" && m.s.version == "0.4.1" && !m.s.description.empty() &&
          !m.s.licenceText.empty() && m.s.offline && !m.s.online);
    CHECK(m.SettingsPath() == PathText(project / "ProjectSettings" / "installer.json") && !Exists(m.SettingsPath()));
    CHECK(m.ExportDir() == PathText(project / "Builds/RocketKart") && m.OutputDir() == PathText(project / "Builds/Installer"));
    // The Build window's placeholder company is not a publisher.
    {
        Model p;
        BuildFacts g = f;
        g.company = "OkaySpace";
        p.Load(g, err);
        CHECK(p.s.publisher.empty());
    }
    // 2. Problems: no export yet. Then an export: none.
    std::vector<std::string> probs = m.Problems();
    CHECK(probs.size() == 1 && probs[0].find("Build the game first") != std::string::npos);
    Put(project / "Builds/RocketKart/RocketKart.exe", "game");
    Put(project / "Builds/RocketKart/Data/level.okayscene", "level");
    CHECK(m.Problems().empty());
    // 3. Pictures: missing, not a PNG, too large, fine.
    m.s.logo = "Art/logo.png";
    CHECK(m.PictureProblem(m.s.logo, false).find("was not found") != std::string::npos);
    Put(project / "Art/logo.png", std::string("\xff\xd8\xff\xe0", 4) + std::string(64, 'x'));
    CHECK(m.PictureProblem(m.s.logo, false).find("JPEG") != std::string::npos && m.Problems().size() == 1);
    Put(project / "Art/logo.png", Png(1200, 10));
    CHECK(m.PictureProblem(m.s.logo, false).find("at most 1024") != std::string::npos);
    CHECK(m.PictureProblem(m.s.logo, true).empty());   // as a background (up to 4096) it is fine
    Put(project / "Art/logo.png", Png(64, 64));
    CHECK(m.PictureProblem(m.s.logo, false).empty());
    // 4. The Advanced lists.
    m.AddGroup();
    m.AddGroup();
    CHECK(m.s.groups.size() == 2 && m.s.groups[0].id == "extras" && m.s.groups[1].id == "extras-2" && m.dirty());
    m.SetPatternsText(0, " Movies\\ ,  *.mp4;; **/*.ogg ");
    CHECK((m.s.groups[0].patterns == std::vector<std::string>{"Movies/", "*.mp4", "**/*.ogg"}) && m.PatternsText(0) == "Movies/, *.mp4, **/*.ogg");
    m.RemoveGroup(1);
    m.AddShortcut();
    CHECK(m.s.shortcuts.size() == 1 && m.s.shortcuts[0].name == "Rocket Kart" && m.s.shortcuts[0].target == "RocketKart.exe");
    m.RemoveShortcut(0);
    CHECK(m.s.shortcuts.empty());
    // 5. The preview: the folder for the scope, the branding's colours.
    const std::string userFolder = m.PreviewFolder();
    CHECK(userFolder.find("Rocket Kart") != std::string::npos);
    m.s.forEveryone = true;
    CHECK(m.PreviewFolder() != userFolder && m.PreviewFolder().find("Rocket Kart") != std::string::npos);
    m.s.forEveryone = false;
    const Branding b = m.PreviewBranding();
    CHECK(b.productName == "Rocket Kart" && b.hasAccent && b.hasHeader && b.logo == kBrandLogoName && b.background.empty());
    // 6. Saved with the project, read back the same; a change made elsewhere (the version) survives a reload.
    m.s.version = "0.5.0";
    m.Touch();
    CHECK_MSG(m.Save(err), err);
    CHECK(!m.dirty() && Exists(m.SettingsPath()));
    Model r;
    CHECK_MSG(r.Load(f, err), err);
    CHECK(r.loadedFromFile() && WriteGameInstallerSettings(r.s) == WriteGameInstallerSettings(m.s) && r.s.version == "0.5.0");
    // 7. An older project (no ProjectSettings folder): .okay/installer.json.
    {
        const fs::path old = base / "OldProject";
        fs::create_directories(old);
        BuildFacts g = f;
        g.projectDir = PathText(old);
        Model o;
        o.Load(g, err);
        o.Touch();
        CHECK(o.Save(err) && Exists(old / ".okay" / "installer.json"));
    }
    // 8. A damaged file: defaults shown, the file kept until the developer changes something.
    Put(project / "ProjectSettings/installer.json", "{ not json");
    Model d;
    err.clear();
    CHECK(!d.Load(f, err) && !err.empty() && d.s.productName == "Rocket Kart");
    CHECK(d.Save(err) && Get(project / "ProjectSettings/installer.json") == "{ not json");   // nothing changed: not written
    // 9. Building: no program found, then a fake program; the result lines name the Setup and how to sign it.
    std::string program = Model::FindInstallerProgram(PathText(base / "nowhere"));
    CHECK(program.empty() || std::getenv("OKAY_INSTALLER_PROGRAM"));
    GameBuildInput in;
    CHECK(!m.MakeBuildInput("", in, err) && err.find("OkayInstaller was not found") != std::string::npos);
    Put(base / "editor" / "okay-installer", std::string(2048, 'p'));
    program = Model::FindInstallerProgram(PathText(base / "editor"));
    CHECK(program == PathText(base / "editor" / "okay-installer"));
    CHECK_MSG(m.MakeBuildInput(program, in, err), err);
    CHECK(in.exportDir == project / "Builds/RocketKart" && in.outDir == project / "Builds/Installer" && in.checkImage && in.compress);
    GameBuildResult res;
    CHECK_MSG(BuildGameInstaller(in, res), res.error);
    m.Finished(res);
    const std::vector<std::string> lines = m.ResultLines();
    CHECK(lines.size() >= 3 && lines[0].find("RocketKart-Setup.exe") != std::string::npos && lines.back().find("certificate") != std::string::npos);
    CHECK(Exists(project / "Builds/Installer/RocketKart-Setup.exe"));

    std::error_code ec;
    fs::remove_all(base, ec);
    std::printf("installer_builder_model: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
