// OkayInstaller stage 4: installers for exported games. The branding's read / write round trip and its refusals, the PNG
// checks, the settings file, the component patterns, a fake exported game packed into <Game>-Setup (offline, deflated) and
// into an online stub plus its file tree, each read back as the installer program reads itself (FindSource), the branding
// seen by the page model, an install with components chosen, the maintenance copy keeping the look, a pinned online manifest
// refused when it changes, and a container found after a (fake) Authenticode certificate table. Written for this repository.
#include <cstring>
#include <memory>

#include "TestSupport.hpp"
#include "okay/Core/ImageDecode.hpp"
#include "okay/Core/ImageWrite.hpp"
#include "okayinstall/Durable.hpp"
#include "okayinstall/app/Branding.hpp"
#include "okayinstall/app/GameInstaller.hpp"
#include "okayinstall/app/Model.hpp"
#include "okayinstall/app/Session.hpp"
#include "okayinstall/app/Source.hpp"

using namespace okayinstall;
using namespace okayinstall::app;
using namespace okayinstall::test;

namespace {

fs::path g_base;

bool Exists(const fs::path& p) { std::error_code ec; return fs::exists(p, ec); }

std::string Png(int w, int h, std::uint8_t r, std::uint8_t g, std::uint8_t b) {
    std::vector<std::uint8_t> px(std::size_t(w) * std::size_t(h) * 4);
    for (std::size_t i = 0; i < px.size(); i += 4) { px[i] = r; px[i + 1] = g; px[i + 2] = b; px[i + 3] = 255; }
    const std::vector<std::uint8_t> png = okay::ImageWrite::EncodePNG(w, h, 4, px.data());
    return std::string(png.begin(), png.end());
}

bool EngineCheck(const std::vector<std::uint8_t>& png, std::string& err) {
    if (okay::DetectImageFormat(png.data(), png.size()) != okay::ImageFormat::PNG) { err = "not a PNG file"; return false; }
    okay::DecodedImage img;
    return okay::DecodeImage(png.data(), png.size(), img, &err);
}

std::vector<std::uint8_t> DeflateFn(const std::uint8_t* d, std::size_t n) { return okay::ImageWrite::Deflate(d, n); }

struct Machine {
    fs::path base;
    std::unique_ptr<FakePlatform> platform;
    Environment env;
    explicit Machine(const fs::path& b) : base(b) {
        platform.reset(new FakePlatform(base));
        env.platform = platform.get();
        env.logFolder = base / "logs";
        env.downloadOptions.baseDelayMs = 1;
        env.downloadOptions.maxDelayMs = 2;
        env.downloadOptions.sleep = [](int) {};
    }
};

// A fake exported game: the program, its data, movies (an optional part), a soundtrack (another).
fs::path MakeExport(const fs::path& dir) {
    Put(dir / "StarMiner.exe", std::string(20000, 'P'));
    Put(dir / "StarMiner_Data/scene.okayscene", std::string(5000, 's'));
    Put(dir / "StarMiner_Data/textures/rock.png", Png(8, 8, 90, 80, 70));
    Put(dir / "Movies/intro.mp4", std::string(30000, 'm'));
    Put(dir / "Music/theme.ogg", std::string(12000, 'o'));
    Put(dir / "Music/credits.ogg", std::string(9000, 'c'));
    return dir;
}

GameInstallerSettings MakeSettings(const fs::path& project) {
    GameInstallerSettings s;
    s.productName = "Star Miner: Deluxe";
    s.publisher = "Okay Games";
    s.version = "1.2.0";
    s.description = "Dig, build and fly.";
    s.website = "https://example.com/starminer";
    s.accent = "#e0662a";
    s.header = "#101820";
    s.logo = "Art/logo.png";
    s.background = (project / "Art/back.png").u8string();   // one absolute, one relative to the project
    s.licenceText = "Star Miner licence (test)\n\nPlay it.";
    InstallerGroup movies;
    movies.name = "Movies";
    movies.description = "The intro movie.";
    movies.patterns = {"Movies/"};
    InstallerGroup music;
    music.id = "music";
    music.name = "Soundtrack";
    music.selectedByDefault = false;
    music.patterns = {"**/*.ogg"};
    s.groups = {movies, music};
    s.shortcuts = {{"Star Miner", "StarMiner.exe", true, true}};
    return s;
}

void TestBranding() {
    std::uint32_t rgb = 0;
    CHECK(ParseColour("#3A7bd5", rgb) && rgb == 0x3a7bd5 && ColourText(rgb) == "#3a7bd5");
    CHECK(!ParseColour("3a7bd5", rgb) && !ParseColour("#3a7bd", rgb) && !ParseColour("#3a7bdg", rgb) && !ParseColour("#3a7bd55", rgb));

    Branding b;
    b.productName = "Star Miner";
    b.publisher = "Okay Games";
    b.version = "1.2.0";
    b.description = "Line one.\nLine two.";
    b.website = "https://example.com";
    b.hasAccent = true;
    b.accent = 0xe0662a;
    b.hasHeader = true;
    b.header = 0x101820;
    b.logo = kBrandLogoName;
    b.background = kBrandBackgroundName;
    b.scopeSet = true;
    b.scope = Scope::AllUsers;
    b.desktopShortcut = false;
    b.shortcuts = {{"Star Miner", "StarMiner.exe", true, false}, {"Editor", "tools/Edit.exe", false, true}};
    b.onlineUrl = "https://example.com/sm/{channel}";
    b.manifestSha256 = std::string(64, 'a');
    std::string err;
    CHECK_MSG(ValidateBranding(b, err), err);
    const std::string text = WriteBranding(b);
    Branding r;
    CHECK_MSG(ParseBranding(text, r, err), err);
    CHECK(r.productName == b.productName && r.publisher == b.publisher && r.version == b.version && r.description == b.description &&
          r.website == b.website && r.hasAccent && r.accent == b.accent && r.hasHeader && r.header == b.header && r.logo == b.logo &&
          r.background == b.background && r.scopeSet && r.scope == Scope::AllUsers && !r.desktopShortcut && r.shortcuts.size() == 2 &&
          r.shortcuts[1].target == "tools/Edit.exe" && !r.shortcuts[1].startMenu && r.shortcuts[1].desktop && r.onlineUrl == b.onlineUrl &&
          r.manifestSha256 == b.manifestSha256);
    CHECK(WriteBranding(r) == text);   // stable

    // Refusals: each one plain
    auto refused = [&](const std::string& json, const char* word) {
        Branding x;
        std::string why;
        const bool ok = ParseBranding(json, x, why);
        CHECK_MSG(!ok && why.find(word) != std::string::npos, json + " -> " + why);
    };
    const std::string head = R"({"format":"okay-installer-branding","formatVersion":1,"productName":"G")";
    refused("{}", "not an OkayInstaller branding");
    refused(R"({"format":"okay-installer-branding","formatVersion":2,"productName":"G"})", "format version");
    refused(head + R"(,"accent":"red"})", "accent colour");
    refused(head + R"(,"logo":"../logo.png"})", "logo must be named");
    refused(head + R"(,"background":"x.png"})", "background must be named");
    refused(head + R"(,"shortcuts":[{"name":"G","target":"../../evil.exe"}]})", "unsafe path");
    refused(head + R"(,"shortcuts":[{"name":"a:b","target":"G.exe"}]})", "cannot be a file name");
    refused(head + R"(,"onlineUrl":"http://example.com/g"})", "online address");
    refused(head + R"(,"manifestSha256":"abc"})", "64 hex");
    refused(head + R"(,"scope":"root"})", "scope");
    refused(head + R"(,"version":"one"})", "version");
    refused(R"({"format":"okay-installer-branding","formatVersion":1,"productName":""})", "product name");
    refused(R"({"format":"okay-installer-branding","formatVersion":1,"productName":"a\u0001b"})", "product name");   // escaped: past the JSON reader

    // PNG checks: a real PNG, a JPEG / BMP / GIF / text named .png, a truncated one, a bad IHDR, a too-large one
    const std::string png = Png(16, 8, 1, 2, 3);
    PngHeader h;
    CHECK(PngInfo(std::vector<std::uint8_t>(png.begin(), png.end()), h, err) && h.width == 16 && h.height == 8 && h.bitDepth == 8 && h.colourType == 6);
    auto pngRefused = [&](const std::string& bytes, const char* word) {
        std::string why;
        const bool ok = CheckBrandPng(std::vector<std::uint8_t>(bytes.begin(), bytes.end()), kMaxLogoSide, "The logo", why);
        CHECK_MSG(!ok && why.find(word) != std::string::npos && why.rfind("The logo", 0) == 0, why);
    };
    pngRefused(std::string("\xff\xd8\xff\xe0") + std::string(60, 'j'), "JPEG");
    pngRefused("BM" + std::string(60, 'b'), "BMP");
    pngRefused("GIF89a" + std::string(60, 'g'), "GIF");
    pngRefused(std::string(80, 't'), "not a PNG");
    pngRefused(png.substr(0, 20), "too short");
    std::string bad = png;
    bad[8 + 8 + 8] = 3;   // bit depth 3
    pngRefused(bad, "bit depth");
    pngRefused(Png(1100, 4, 0, 0, 0), "at most 1024 x 1024");
    std::string why;
    CHECK(CheckBrandPng(std::vector<std::uint8_t>(png.begin(), png.end()), kMaxLogoSide, "The logo", why));
}

void TestSettingsAndPatterns() {
    CHECK(MatchGroupPattern("Movies/", "Movies/intro.mp4") && MatchGroupPattern("movies/", "Movies/a/b.mp4") && !MatchGroupPattern("Movies/", "Movies"));
    CHECK(MatchGroupPattern("*.mp4", "intro.mp4") && !MatchGroupPattern("*.mp4", "Movies/intro.mp4"));
    CHECK(MatchGroupPattern("**/*.ogg", "theme.ogg") && MatchGroupPattern("**/*.ogg", "Music/a/theme.OGG") && !MatchGroupPattern("**/*.ogg", "theme.ogg.bak"));
    CHECK(MatchGroupPattern("Data/?.pak", "Data/a.pak") && !MatchGroupPattern("Data/?.pak", "Data/ab.pak") && !MatchGroupPattern("Data/*.pak", "Data/x/a.pak"));
    CHECK(ProductIdFrom("Star Miner: Deluxe!") == "star-miner-deluxe" && ProductIdFrom("***") == "game");
    CHECK(FolderNameFrom("Star Miner: Deluxe?") == "Star Miner Deluxe" && FolderNameFrom("CON") == "Game CON" && FolderNameFrom("a. ") == "a");
    CHECK(FileStemFrom("Star Miner: Deluxe") == "StarMinerDeluxe" && FileStemFrom("!!") == "Game");

    GameInstallerSettings s = MakeSettings(g_base);
    s.online = true;
    s.onlineUrl = "https://example.com/sm/{channel}";
    const std::string text = WriteGameInstallerSettings(s);
    GameInstallerSettings r;
    std::string err;
    CHECK_MSG(ParseGameInstallerSettings(text, r, err), err);
    CHECK(WriteGameInstallerSettings(r) == text && r.groups.size() == 2 && r.groups[1].patterns[0] == "**/*.ogg" && !r.groups[1].selectedByDefault &&
          r.shortcuts.size() == 1 && r.online && r.onlineUrl == s.onlineUrl);
    CHECK(CheckGameInstallerSettings(s).empty());
    GameInstallerSettings bad = s;
    bad.productName.clear();
    bad.version = "v1";
    bad.accent = "orange";
    bad.onlineUrl = "http://example.com";
    bad.groups[0].patterns.clear();
    bad.groups[1].id = "game";
    bad.installFolder = "a:b";
    const std::vector<std::string> p = CheckGameInstallerSettings(bad);
    CHECK_MSG(p.size() == 7, std::to_string(p.size()));
    bad = s;
    bad.offline = bad.online = false;
    CHECK(CheckGameInstallerSettings(bad).size() == 1);
}

// A container appended after a program that is then "signed": a PE header whose certificate table (data directory 4) holds the
// last bytes of the file, after 8-byte padding (Microsoft PE format). The reader must look before it.
void TestSignedContainer() {
    const fs::path d = g_base / "signed";
    // A minimal PE32+ header: "MZ", e_lfanew = 0x80, "PE\0\0", a 20-byte file header, magic 0x20b, 16 data directories.
    std::string pe(1024, '\0');
    pe[0] = 'M'; pe[1] = 'Z';
    pe[0x3c] = char(0x80);
    std::memcpy(&pe[0x80], "PE\0\0", 4);
    pe[0x80 + 24] = char(0x0b); pe[0x80 + 25] = char(0x02);
    const std::size_t dirs = 0x80 + 24 + 112;
    pe[dirs - 4] = 16;
    Put(d / "prog.exe", pe);
    Put(d / "a.txt", "hello");
    std::string err;
    CHECK_MSG(WriteContainer(d / "setup.exe", {{"a.txt", d / "a.txt"}}, err, d / "prog.exe"), err);
    std::string all = Get(d / "setup.exe");
    while (all.size() % 8) all += '\0';
    const std::uint32_t at = std::uint32_t(all.size()), len = 24;
    all += std::string(len, 'C');   // the "certificate"
    for (int i = 0; i < 4; ++i) { all[dirs + 32 + i] = char((at >> (8 * i)) & 0xff); all[dirs + 36 + i] = char((len >> (8 * i)) & 0xff); }
    Put(d / "signed.exe", all);
    Container c;
    CHECK_MSG(c.Open(d / "signed.exe", err), err);
    CHECK(c.Find("a.txt") && c.Start() == pe.size());
    std::string t;
    CHECK(c.ReadText("a.txt", t, 100, err) && t == "hello");
    // The maintenance copy of a signed program has no certificate entry left pointing past its end.
    CHECK_MSG(CopyPrefix(d / "signed.exe", c.Start(), d / "copy.exe", err), err);
    const std::string copy = Get(d / "copy.exe");
    CHECK(copy.size() == pe.size() && copy.substr(dirs + 32, 8) == std::string(8, '\0') && copy.substr(0, dirs + 32) == all.substr(0, dirs + 32));
    // Not a PE, or a certificate table that does not end the file: no container found
    Put(d / "notpe.exe", all.substr(0, all.size() - 1));
    Container n;
    CHECK(!n.Open(d / "notpe.exe", err) && !n.Found());
}

void TestBuildAndInstall() {
    const fs::path project = g_base / "project";
    const fs::path exportDir = MakeExport(project / "Builds/StarMiner");
    Put(project / "Art/logo.png", Png(64, 32, 220, 100, 40));
    Put(project / "Art/back.png", Png(320, 200, 20, 40, 80));
    const fs::path program = g_base / "bin" / "okay-installer";
    Put(program, "#!/bin/sh\necho program\n" + std::string(3000, '#'));

    GameBuildInput in;
    in.settings = MakeSettings(project);
    in.settings.online = true;
    in.settings.onlineUrl = "https://example.com/sm/{channel}";
    in.projectDir = project;
    in.exportDir = exportDir;
    in.installerProgram = program;
    in.outDir = project / "Builds/Installer";
    in.checkImage = EngineCheck;
    in.compress = DeflateFn;
    std::size_t progressCalls = 0;
    in.progress = [&](std::size_t, std::size_t, const std::string&) { ++progressCalls; };
    GameBuildResult r;
    CHECK_MSG(BuildGameInstaller(in, r), r.error);
    CHECK(r.setupExe == in.outDir / "StarMinerDeluxe-Setup.exe" && Exists(r.setupExe) && r.onlineStub == in.outDir / "StarMinerDeluxe-Setup-Online.exe");
    CHECK(progressCalls >= 7);
    CHECK(r.manifest.product == "star-miner-deluxe" && r.manifest.installFolder == "Star Miner Deluxe" && r.manifest.displayName == "Star Miner: Deluxe");
    CHECK(r.manifest.components.size() == 3 && r.manifest.components[0].id == "game" && r.manifest.components[0].required &&
          r.manifest.components[1].id == "movies" && r.manifest.components[2].id == "music" && !r.manifest.components[2].selectedByDefault);
    for (const FileEntry& f : r.manifest.files) {
        if (f.path == "Movies/intro.mp4") CHECK(f.component == "movies");
        else if (f.path.find(".ogg") != std::string::npos) CHECK(f.component == "music");
        else CHECK_MSG(f.component == "game", f.path);
    }
    CHECK(Exists(r.onlineFolder / "install-manifest.json") && Exists(r.onlineFolder / "Music/theme.ogg") && Exists(r.onlineFolder / "LICENCE.txt"));
    CHECK(QuietCommandLine(r, in.settings).find("--components movies,music") != std::string::npos);

    // The Setup as the program reads itself: an appended container with a manifest, a branding and its pictures.
    Container c;
    std::string err;
    CHECK_MSG(c.Open(r.setupExe, err), err);
    CHECK(c.Start() == fs::file_size(program));
    const ContainerEntry* movie = c.Find("Movies/intro.mp4");
    CHECK(movie && movie->method == Method::Deflate && movie->size < movie->rawSize);   // 30000 'm' deflates
    const ContainerEntry* rock = c.Find("StarMiner_Data/textures/rock.png");
    CHECK(rock != nullptr);
    FindSourceInput fi;
    fi.selfExe = r.setupExe;
    Source src;
    CHECK_MSG(FindSource(fi, src, err), err);
    CHECK(src.kind == SourceKind::Embedded && src.brand.has && src.brand.problem.empty());
    CHECK(src.brand.branding.productName == "Star Miner: Deluxe" && src.brand.branding.publisher == "Okay Games" && src.brand.branding.accent == 0xe0662a &&
          src.brand.branding.header == 0x101820 && !src.brand.logoPng.empty() && !src.brand.backgroundPng.empty() && src.licence.find("Play it.") != std::string::npos);
    {
        std::string why;
        CHECK(EngineCheck(src.brand.logoPng, why) && EngineCheck(src.brand.backgroundPng, why));
    }

    // The page model sees the branding: the product line without a channel, the description / publisher / website lines,
    // the desktop shortcut ticked by default, and the default folder named by installFolder.
    Machine mc(g_base / "machine1");
    Options o;
    Model m;
    m.Start(o, &src, *mc.platform, {}, false);
    CHECK(m.page() == Page::Welcome && m.branding() && m.ProductLine() == "Star Miner: Deluxe 1.2.0" && m.Title() == "Install Star Miner: Deluxe 1.2.0");
    const std::vector<std::string> lines = m.BrandLines();
    CHECK(lines.size() == 3 && lines[0] == "Dig, build and fly." && lines[1] == "By Okay Games" && lines[2] == "https://example.com/starminer");
    CHECK(m.desktop && m.folder == PathText(mc.base / "home/programs/Star Miner Deluxe"));
    CHECK(m.components.size() == 3 && m.components[0].required && m.components[1].on && !m.components[2].on);
    // The person ticks the soundtrack and unticks the movies: the job carries exactly that choice.
    m.components[1].on = false;
    m.components[2].on = true;
    m.licenceAccepted = true;
    std::string why;
    CHECK_MSG(m.RequestInstall(false, why), why);
    JobRequest j = m.TakeJob();
    CHECK(j.componentsGiven && j.components == std::vector<std::string>{"music"});

    // Install that through a Session: the components chosen, the files right, the maintenance copy keeps the look.
    mc.env.selfExe = r.setupExe;
    mc.env.selfBytes = src.container.Start();
    mc.env.maintenanceFiles.emplace_back(kBrandingName, WriteBranding(src.brand.branding));
    mc.env.maintenanceFiles.emplace_back(kBrandLogoName, std::string(src.brand.logoPng.begin(), src.brand.logoPng.end()));
    mc.env.maintenanceFiles.emplace_back(kBrandBackgroundName, std::string(src.brand.backgroundPng.begin(), src.brand.backgroundPng.end()));
    {
        Session s(mc.env, &src);
        const JobResult res = s.Run(j);
        CHECK_MSG(res.ok(), res.message);
        const fs::path root = mc.base / "home/programs/Star Miner Deluxe";
        CHECK(res.root == root && Get(root / "StarMiner.exe") == Get(exportDir / "StarMiner.exe") && Exists(root / "Music/theme.ogg") &&
              Exists(root / "Music/credits.ogg") && !Exists(root / "Movies/intro.mp4") && Get(root / "StarMiner_Data/textures/rock.png") == Get(exportDir / "StarMiner_Data/textures/rock.png"));
        CHECK(!Exists(root / kBrandingName) && !Exists(root / "branding") && !Exists(root / "install-manifest.json"));   // not game files
        const fs::path maint = MaintenanceProgramPath(mc.env, Scope::PerUser, "star-miner-deluxe", root);
        CHECK(Exists(maint) && fs::file_size(maint) == fs::file_size(program) && Exists(maint.parent_path() / kBrandingName) &&
              Exists(maint.parent_path() / kBrandLogoName));
        // The maintenance copy started on its own: no files, but the game's look from next to it.
        FindSourceInput mi;
        mi.selfExe = maint;
        Source ms;
        CHECK_MSG(FindSource(mi, ms, err), err);
        CHECK(ms.kind == SourceKind::None && ms.brand.has && ms.brand.branding.productName == "Star Miner: Deluxe" && !ms.brand.logoPng.empty());
        {   // ... and its window: the maintenance page in the game's look (no files, only the branding).
            Model mm;
            mm.Start(Options(), &ms, *mc.platform, DetectInstalls(mc.env), false);
            CHECK(mm.page() == Page::Maintenance && mm.branding() && mm.branding()->productName == "Star Miner: Deluxe" && !mm.source() &&
                  mm.loadedBranding() && !mm.loadedBranding()->logoPng.empty());
        }
        // Modify: add the movies, keep the soundtrack.
        JobRequest mj;
        mj.action = Action::Modify;
        mj.root = root;
        mj.componentsGiven = true;
        mj.components = {"movies", "music"};
        Session s2(mc.env, &src);
        const JobResult mr = s2.Run(mj);
        CHECK_MSG(mr.ok() && Exists(root / "Movies/intro.mp4") && Exists(root / "Music/theme.ogg"), mr.message);
        // Uninstall: everything the game put there goes, a save file the player made stays.
        Put(root / "saves/slot1.sav", "my save");
        JobRequest uj;
        uj.action = Action::Uninstall;
        uj.root = root;
        Session s3(mc.env, nullptr);
        const JobResult ur = s3.Run(uj);
        CHECK_MSG(ur.ok() && !Exists(root / "StarMiner.exe") && Get(root / "saves/slot1.sav") == "my save", ur.message);
    }

    // The online stub: a branding with the address and the pin, no files; it reads the hosted tree (here: a fake fetch).
    Container stub;
    CHECK_MSG(stub.Open(r.onlineStub, err), err);
    CHECK(!stub.Find(kManifestName) && stub.Find(kBrandingName) && !stub.Find("StarMiner.exe"));
    const fs::path tree = r.onlineFolder;
    std::vector<std::string> fetched;
    FindSourceInput oi;
    oi.selfExe = r.onlineStub;
    oi.fetchText = [&](const std::string& url, std::string& body, std::string& e) {
        fetched.push_back(url);
        const std::string base = "https://example.com/sm/latest/";
        if (url.rfind(base, 0) != 0) { e = "unknown host"; return false; }
        return ReadSmallFile(tree / RelPath(url.substr(base.size())), body, 1u << 20, e);
    };
    Source os;
    CHECK_MSG(FindSource(oi, os, err), err);
    CHECK(os.kind == SourceKind::Online && os.baseUrl == "https://example.com/sm/latest" && os.brand.has && os.brand.branding.onlineUrl.find("{channel}") != std::string::npos &&
          os.manifest.product == "star-miner-deluxe" && os.licence.find("Play it.") != std::string::npos && !os.brand.logoPng.empty());
    CHECK(!fetched.empty() && fetched[0] == "https://example.com/sm/latest/install-manifest.json");
    // The hosted manifest changed after the stub was built: the pin refuses it.
    Put(tree / "install-manifest.json", Get(tree / "install-manifest.json") + " ");
    Source os2;
    CHECK(!FindSource(oi, os2, err) && err.find("does not match the one this installer was built for") != std::string::npos);
    // --source-url on a branded stub keeps its look
    oi.options.sourceUrl = "https://example.com/sm/{channel}";
    Source os3;
    CHECK_MSG(FindSource(oi, os3, err), err);
    CHECK(os3.kind == SourceKind::Online && os3.brand.has);

    // Refusals: a JPEG as the logo, a missing export, a game file named like the installer's own, a program that already
    // carries files, a licence twice.
    {
        GameBuildInput b = in;
        Put(project / "Art/photo.png", std::string("\xff\xd8\xff\xe0", 4) + std::string(100, 'j'));
        b.settings.logo = "Art/photo.png";
        GameBuildResult br;
        CHECK(!BuildGameInstaller(b, br) && br.error.find("The logo is a JPEG file") != std::string::npos);
        b = in;
        b.exportDir = project / "Builds/Nothing";
        CHECK(!BuildGameInstaller(b, br) && br.error.find("build the game first") != std::string::npos);
        b = in;
        b.installerProgram = r.setupExe;
        CHECK(!BuildGameInstaller(b, br) && br.error.find("already carries files") != std::string::npos);
        Put(exportDir / "installer-branding.json", "{}");
        b = in;
        CHECK(!BuildGameInstaller(b, br) && br.error.find("rename it") != std::string::npos);
        fs::remove(exportDir / "installer-branding.json");
        Put(exportDir / "LICENCE.txt", "the game's own");
        CHECK(!BuildGameInstaller(b, br) && br.error.find("keep one of them") != std::string::npos);
        b.settings.licenceText.clear();
        CHECK_MSG(BuildGameInstaller(b, br), br.error);   // the game's LICENCE.txt is the licence shown
        fs::remove(exportDir / "LICENCE.txt");
        // An online/ folder the builder did not make is never removed.
        b = in;
        b.outDir = project / "Builds/Other";
        Put(b.outDir / "online/mine.txt", "not ours");
        CHECK(!BuildGameInstaller(b, br) && br.error.find("was not made by the installer builder") != std::string::npos && Exists(b.outDir / "online/mine.txt"));
    }
}

}  // namespace

int main() {
    g_base = fs::temp_directory_path() / ("okayinstall-game-test-" + RandomTag());
    TestBranding();
    TestSettingsAndPatterns();
    TestSignedContainer();
    TestBuildAndInstall();
    std::error_code ec;
    fs::remove_all(g_base, ec);
    std::printf("installer_game: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
