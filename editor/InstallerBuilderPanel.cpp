// File > Game Installer...: the installer builder window (InstallerBuilderPanel.hpp). Our own code on OkayUI's calls.
#include "InstallerBuilderPanel.hpp"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <map>
#include <memory>
#include <system_error>
#include <vector>

#include "FileDialog.hpp"     // Browse...: the system's dialog, or our own built-in browser
#include "OkayThreads.hpp"    // okay::thr: the build runs on a worker thread (rule 21a)
#include "OkayUIAppKit.hpp"   // okayuiapp: the design's colours
#include "okay/UI/OkayUI.hpp"
#include "okayinstall/Durable.hpp"

#ifdef OKAY_INSTBUILD_IN_EDITOR
#include "PainterBridge.hpp"
namespace oked { extern okay::pb::Renderer* g_sdlRenderer; }   // the editor's renderer (main.cpp), for the preview's pictures
namespace oked::extide { void RevealInFiles(const std::string& path); }   // the file manager at a folder (main.cpp, inside namespace oked)
#endif

namespace oked::instbuild {

namespace UI = OkayUI;
namespace fs = std::filesystem;
using namespace okayinstall;
using namespace okayinstall::app;

namespace {

bool s_open = false;
Model s_model;
bool s_loaded = false;
std::string s_loadError, s_saveError, s_status;
MakeTextureFn s_makeTex;
bool s_makeTexSet = false;
BrandRects s_rects;
BrandLook s_look;

// The preview's pictures: one texture per file, made again when the file or its time changes.
struct CachedPicture { std::string key; BrandPicture pic; };
CachedPicture s_logo, s_back;

// The build on a worker thread.
struct Job {
    GameBuildInput in;
    GameBuildResult out;
    std::atomic<bool> done{false};
    std::atomic<std::size_t> filesDone{0}, filesAll{0};
};
std::unique_ptr<Job> s_job;
okay::thr::Thread* s_thread = nullptr;

int JobThread(void* p) {
    Job* j = static_cast<Job*>(p);
    j->in.progress = [j](std::size_t done, std::size_t all, const std::string&) { j->filesDone.store(done); j->filesAll.store(all); };
    BuildGameInstaller(j->in, j->out);
    j->done.store(true);
    return 0;
}

void PollJob() {
    if (!s_thread || !s_job || !s_job->done.load()) return;
    int status = 0;
    okay::thr::WaitThread(s_thread, &status);
    s_thread = nullptr;
    s_model.Finished(s_job->out);
    s_status = s_job->out.ok ? "Built." : "Not built: " + s_job->out.error;
    std::fprintf(stderr, "[installer-builder] %s\n", s_status.c_str());
    s_job.reset();
}

bool StartBuild(const PanelFacts& f, std::string& err) {
    if (s_thread) { err = "a build is running"; return false; }
    std::string saveErr;
    s_model.Save(saveErr);
    std::unique_ptr<Job> j(new Job());
    if (!s_model.MakeBuildInput(Model::FindInstallerProgram(f.editorDir), j->in, err)) return false;
    s_job = std::move(j);
    s_thread = okay::thr::CreateThread(&JobThread, "installer-builder", s_job.get());
    if (!s_thread) {   // no thread: build here (the window waits)
        JobThread(s_job.get());
        s_model.Finished(s_job->out);
        s_status = s_job->out.ok ? "Built." : "Not built: " + s_job->out.error;
        s_job.reset();
    }
    s_status = "Building...";
    return true;
}

void Red(const std::string& s) {
    UI::PushTextWrapPos(0.0f);
    UI::TextColored(235, 110, 100, s.c_str());
    UI::PopTextWrapPos();
}
void Dim(const std::string& s) {
    UI::PushTextWrapPos(0.0f);
    UI::TextDisabled(s.c_str());
    UI::PopTextWrapPos();
}

// A text box over a std::string (`cap` bytes at most). True when it changed.
bool Field(const char* label, std::string& v, std::size_t cap = 512, float width = -1.0f) {
    std::vector<char> buf(cap + 1, '\0');
    std::snprintf(buf.data(), buf.size(), "%s", v.c_str());
    UI::SetNextItemWidth(width);
    if (!UI::InputText(label, buf.data(), int(buf.size()))) return false;
    v = buf.data();
    s_model.Touch();
    return true;
}
bool Multiline(const char* label, std::string& v, float h, std::size_t cap = 4000) {
    std::vector<char> buf(cap + 1, '\0');
    std::snprintf(buf.data(), buf.size(), "%s", v.c_str());
    if (!UI::InputTextMultiline(label, buf.data(), int(buf.size()), UI::Vec2(-1.0f, h))) return false;
    v = buf.data();
    s_model.Touch();
    return true;
}
bool Check(const char* label, bool& v) {
    if (!UI::Checkbox(label, &v)) return false;
    s_model.Touch();
    return true;
}
// "#rrggbb" through the colour editor.
bool Colour(const char* label, std::string& hex) {
    std::uint32_t rgb = 0;
    ParseColour(hex, rgb);
    float c[3] = {float((rgb >> 16) & 0xff) / 255.0f, float((rgb >> 8) & 0xff) / 255.0f, float(rgb & 0xff) / 255.0f};
    if (!UI::ColorEdit3(label, c)) return false;
    auto b = [](float x) { return std::uint32_t(std::clamp(x, 0.0f, 1.0f) * 255.0f + 0.5f); };
    hex = ColourText((b(c[0]) << 16) | (b(c[1]) << 8) | b(c[2]));
    s_model.Touch();
    return true;
}

// A picture field: the path, Browse..., Clear, and its problem in red.
void PictureField(const char* label, const char* id, std::string& path, bool background) {
    UI::Text(label);
    UI::PushID(id);
    Field("##path", path, 1024, std::max(160.0f, UI::GetContentRegionAvail().x - 170.0f));
    UI::SameLine();
    if (UI::Button("Browse...")) {
        std::string* target = &path;
        okay::filedialog::OpenOne(std::string("Choose the ") + (background ? "background picture" : "logo"), s_model.projectDir(),
                                  okay::filedialog::Filters("PNG picture", {"*.png"}),
                                  [target](const std::string& p) { *target = p; s_model.Touch(); });
    }
    UI::SameLine();
    if (UI::Button("Clear")) { path.clear(); s_model.Touch(); }
    UI::PopID();
    const std::string prob = s_model.PictureProblem(path, background);
    if (!prob.empty()) Red(prob);
    else if (path.empty()) Dim(background ? "None: the page's own colour. PNG, at most 4096 x 4096." : "None: the name only. PNG, at most 1024 x 1024.");
}

BrandPicture PictureFor(CachedPicture& c, const std::string& path, bool background) {
    if (path.empty() || !s_makeTex) { c = CachedPicture(); return BrandPicture(); }
    const fs::path f = fs::u8path(s_model.ResolvePath(path));
    std::error_code ec;
    const auto t = fs::last_write_time(f, ec);
    const std::string key = f.u8string() + "|" + std::to_string(ec ? 0 : (long long)t.time_since_epoch().count());
    if (c.key == key) return c.pic;
    c = CachedPicture();
    c.key = key;
    if (!s_model.PictureProblem(path, background).empty()) return c.pic;
    std::string text, err;
    if (!ReadSmallFile(f, text, kMaxBrandPngBytes, err)) return c.pic;
    c.pic = LoadBrandPicture(std::vector<std::uint8_t>(text.begin(), text.end()), s_makeTex);
    return c.pic;
}

void DrawPreview(float x, float y, float w, float h) {
    const Branding b = s_model.PreviewBranding();
    s_look = LookFor(&b);
    s_look.logo = PictureFor(s_logo, s_model.s.logo, false);
    s_look.background = PictureFor(s_back, s_model.s.background, true);
    WelcomePreview page;
    page.title = "Install " + b.productName + " " + b.version;
    page.productLine = b.productName + " " + b.version;
    if (!b.description.empty()) page.lines.push_back(b.description);
    if (!b.publisher.empty()) page.lines.push_back("By " + b.publisher);
    if (!b.website.empty()) page.lines.push_back(b.website);
    page.folder = s_model.PreviewFolder();
    page.forEveryone = s_model.s.forEveryone;
    page.space = s_model.s.forEveryone ? "Needs administrator rights (Windows asks once)." : "No administrator rights are needed.";
    s_rects = BrandRects();
    DrawWelcomePreview(UI::GetWindowDrawList(), x, y, w, h, page, s_look, &s_rects);
}

}  // namespace

void Open() { s_open = true; }
bool IsOpen() { return s_open; }
void SetTextureMaker(MakeTextureFn make) { s_makeTex = std::move(make); s_makeTexSet = true; s_logo = CachedPicture(); s_back = CachedPicture(); }
Model& PanelModel() { return s_model; }
const BrandRects& LastPreviewRects() { return s_rects; }
const BrandLook& LastPreviewLook() { return s_look; }
bool BuildRunning() { return s_thread != nullptr; }

bool BuildNowForTests(const PanelFacts& f, std::string& err) {
    if (!StartBuild(f, err)) return false;
    while (s_thread && s_job && !s_job->done.load()) okay::thr::SleepMs(5);
    PollJob();
    return s_model.last().ok;
}

void DrawContents(const PanelFacts& f, float W, float H) {
#ifdef OKAY_INSTBUILD_IN_EDITOR
    if (!s_makeTexSet)
        SetTextureMaker([](int w, int h, const std::uint8_t* rgba) -> UI::Tex {
            return okay::pb::CreateTexture(oked::g_sdlRenderer, w, h, okay::pb::Access::Static, true, true, rgba);
        });
#endif
    okayuiapp::FollowDesignColours();
    if (!s_loaded || s_model.projectDir() != f.projectDir) {
        s_loadError.clear();
        s_model.Load(f, s_loadError);
        s_loaded = true;
        s_status.clear();
    }
    PollJob();
    GameInstallerSettings& s = s_model.s;
    const UI::Vec2 origin = UI::GetCursorScreenPos();
    const float leftW = std::max(360.0f, W * 0.48f);
    const float previewW = W - leftW - 32.0f;   // the gap, and room for the window's own padding on the right

    // ---- the settings (left) ----
    UI::BeginChild("##instbuild_settings", leftW, H, false);
    if (f.projectDir.empty()) Red("Open a project first: the installer settings are saved with it.");
    if (!s_loadError.empty()) Red("installer.json could not be read (" + s_loadError + "); defaults are shown and the file is kept until you change something.");
    Dim("Make an installer for your exported game: a Setup.exe people run to install it, with your name, logo and colours. "
        "The settings are saved with the project.");
    UI::SeparatorText("Your game");
    UI::Text("Name");
    Field("##name", s.productName, 100);
    UI::Text("Publisher");
    Field("##publisher", s.publisher, 100);
    UI::Text("Version");
    Field("##version", s.version, 40, 160.0f);
    UI::Text("Description (shown on the first page)");
    Multiline("##description", s.description, 64.0f, 2000);
    UI::SeparatorText("Look");
    PictureField("Logo", "logo", s.logo, false);
    PictureField("Background picture", "back", s.background, true);
    Colour("Accent colour", s.accent);
    Colour("Header colour", s.header);
    UI::SeparatorText("Licence");
    Dim("Shown before installing. A file (.txt) wins over the text when both are set.");
    Multiline("##licence", s.licenceText, 90.0f, 60000);
    UI::Text("Or a file");
    Field("##licencefile", s.licenceFile, 1024);
    UI::SeparatorText("Build");
    UI::Text("Exported game");
    Dim(s_model.ExportDir().empty() ? "(the Build window's output folder)" : s_model.ExportDir());
    Field("##export", s.exportFolder, 1024, std::max(160.0f, UI::GetContentRegionAvail().x - 90.0f));
    UI::SameLine();
    if (UI::Button("Browse...##export")) {
        okay::filedialog::FolderOne("Choose the exported game's folder", s_model.ExportDir(), [](const std::string& p) { s_model.s.exportFolder = p; s_model.Touch(); });
    }
    Dim("Empty: the Build window's output folder. Build the game for Desktop first (File > Build Settings...).");
    Check("Offline installer (everything in one Setup.exe)", s.offline);

    if (UI::CollapsingHeader("Advanced", false)) {
        UI::Text("Product id (keep it the same in every version: it finds the installed game)");
        Field("##productid", s.productId, 64);
        Dim("Now: " + (s.productId.empty() ? ProductIdFrom(s.productName) : s.productId));
        UI::Text("Install folder name");
        Field("##folder", s.installFolder, 100);
        Dim("Goes to: " + s_model.PreviewFolder());
        Check("Install for everyone on the computer by default (Windows asks for administrator rights)", s.forEveryone);
        UI::Text("Website (shown as text)");
        Field("##website", s.website, 300);

        UI::SeparatorText("Optional parts");
        Dim("Groups of exported files the player can leave out, such as movies or a soundtrack. Files in no group are the game "
            "itself. Patterns: Movies/ (a folder), *.mp4 (at the top), **/*.mp4 (anywhere).");
        for (std::size_t i = 0; i < s.groups.size(); ++i) {
            InstallerGroup& g = s.groups[i];
            UI::PushID(int(i) + 1000);
            UI::Text("Name");
            UI::SameLine();
            Field("##gname", g.name, 100, 160.0f);
            UI::SameLine();
            UI::Text("id");
            UI::SameLine();
            Field("##gid", g.id, 64, 110.0f);
            Field("##gdesc", g.description, 300);
            std::string pats = s_model.PatternsText(i);
            UI::Text("Files");
            UI::SameLine();
            if (Field("##gpat", pats, 600)) s_model.SetPatternsText(i, pats);
            Check("Always installed", g.required);
            UI::SameLine();
            Check("Ticked by default", g.selectedByDefault);
            UI::SameLine();
            const bool remove = UI::SmallButton("Remove");
            UI::PopID();
            if (remove) { s_model.RemoveGroup(i); break; }
            UI::Separator();
        }
        if (UI::Button("Add an optional part")) s_model.AddGroup();

        UI::SeparatorText("Shortcuts");
        if (s.shortcuts.empty()) Dim("None listed: one shortcut named after the game, to its program at the top of the export.");
        for (std::size_t i = 0; i < s.shortcuts.size(); ++i) {
            BrandShortcut& b = s.shortcuts[i];
            UI::PushID(int(i) + 2000);
            Field("##sname", b.name, 100, 150.0f);
            UI::SameLine();
            UI::Text("->");
            UI::SameLine();
            Field("##starget", b.target, 300, 160.0f);
            Check("Start menu", b.startMenu);
            UI::SameLine();
            Check("Desktop", b.desktop);
            UI::SameLine();
            const bool remove = UI::SmallButton("Remove");
            UI::PopID();
            if (remove) { s_model.RemoveShortcut(i); break; }
        }
        if (UI::Button("Add a shortcut")) s_model.AddShortcut();
        Check("Desktop shortcut ticked by default", s.desktopShortcut);

        UI::SeparatorText("Online installer");
        Check("Also an online installer (a small Setup that downloads the files)", s.online);
        if (s.online) {
            UI::Text("Address where you will upload the online folder (https://...)");
            Field("##url", s.onlineUrl, 1000);
            Check("Accept only this exact build (safer; build again after uploading a new version)", s.pinManifest);
        }
        UI::SeparatorText("Other");
        Check("Compress the files (smaller installer, slower to build)", s.compress);
        UI::Text("Output folder");
        Field("##out", s.outputFolder, 1024);
        Dim("Goes to: " + s_model.OutputDir());
        UI::SeparatorText("Installing with no window");
        GameBuildResult sample;
        sample.setupExe = FileStemFrom(s.productName) + "-Setup.exe";
        Dim(QuietCommandLine(s_model.built() && s_model.last().ok ? s_model.last() : sample, s));
        Dim("Every OkayInstaller option works (see the documentation): --dir, --scope user|machine, --components, --log, --uninstall.");
    }
    UI::EndChild();

    // ---- the preview and the button (right) ----
    const float px = origin.x + leftW + 16.0f, py = origin.y;
    const float ph = std::min(H - 150.0f, previewW * 600.0f / 820.0f);
    UI::SetCursorScreenPos(UI::Vec2(px, py));
    UI::BeginChild("##instbuild_preview", previewW, H, false);
    UI::TextDisabled("Preview: the installer's first page");
    const UI::Vec2 at = UI::GetCursorScreenPos();
    DrawPreview(at.x, at.y, previewW, ph);
    UI::Dummy(previewW, ph + 8.0f);
    const std::vector<std::string> problems = s_model.Problems();
    for (std::size_t i = 0; i < problems.size() && i < 4; ++i) Red(problems[i]);
    UI::BeginDisabled(!problems.empty() || s_thread != nullptr || f.projectDir.empty());
    if (UI::Button("Build installer", UI::Vec2(180.0f, 34.0f))) {
        std::string err;
        if (!StartBuild(f, err)) s_status = "Not built: " + err;
    }
    UI::EndDisabled();
    if (s_thread && s_job) {
        const std::size_t done = s_job->filesDone.load(), all = s_job->filesAll.load();
        UI::SameLine();
        UI::ProgressBar(all ? float(done) / float(all) : 0.0f, UI::Vec2(-1.0f, 20.0f), "");
    }
    if (!s_status.empty()) Dim(s_status);
    for (const std::string& l : s_model.ResultLines()) Dim(l);
#ifdef OKAY_INSTBUILD_IN_EDITOR
    if (s_model.built() && s_model.last().ok && UI::Button("Open the output folder")) extide::RevealInFiles(s_model.OutputDir());
#endif
    UI::EndChild();

    // Saved as it changes (the Build Settings do the same): nothing to forget.
    if (s_model.dirty() && !f.projectDir.empty()) {
        s_saveError.clear();
        if (!s_model.Save(s_saveError)) s_status = "The settings were not saved: " + s_saveError;
    }
}

void DrawWindow(const PanelFacts& f) {
    PollJob();
    if (!s_open) return;
    UI::SetNextWindowSize(UI::Vec2(1060.0f, 720.0f), UI::Cond_FirstUseEver);
    if (UI::Begin("Game Installer", &s_open)) {
        const UI::Vec2 avail = UI::GetContentRegionAvail();
        DrawContents(f, avail.x, avail.y);
    }
    UI::End();
}

}  // namespace oked::instbuild
