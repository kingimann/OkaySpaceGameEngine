// OkayInstaller, the program's library (installer/app): the command line and its exit codes, the payload container, the
// source, the page model of every page, and whole jobs through Session on a fake platform (install, verify, repair, modify,
// update, uninstall, pause / resume / cancel, a crash then recovery, a fetch that stopped half-way, rights, space, a busy
// install, offline and online payloads). Written for this repository.
#include <atomic>
#include <chrono>
#include <cstring>
#include <thread>

#include "TestSupport.hpp"
#include "okay/Core/Json.hpp"
#include "okay/Crypto/Sha256.hpp"
#include "okayinstall/Durable.hpp"
#include "okayinstall/Transaction.hpp"
#include "okayinstall/app/Args.hpp"
#include "okayinstall/app/Container.hpp"
#include "okayinstall/app/Model.hpp"
#include "okayinstall/app/Program.hpp"
#include "okayinstall/app/Session.hpp"
#include "okayinstall/app/Source.hpp"
#include "okayinstall/app/ToolsModel.hpp"
#include "okayinstall/sdk/Host.hpp"

using namespace okayinstall;
using namespace okayinstall::app;
using namespace okayinstall::test;

namespace {

fs::path g_base;

fs::path Fresh(const std::string& name) {
    const fs::path p = g_base / name;
    std::error_code ec;
    fs::remove_all(p, ec);
    fs::create_directories(p, ec);
    return p;
}

bool Parse(std::vector<std::string> a, Options& o, std::string* errOut = nullptr) {
    std::string err;
    const bool ok = ParseArgs(a, o, err);
    if (errOut) *errOut = err;
    return ok;
}

// ---- a fake release ---------------------------------------------------------------------------------------------------

struct Release {
    Manifest m;
    fs::path folder;   // payload folder: install-manifest.json and the files
};

void AddFile(Release& r, const std::string& path, const std::string& text, const std::string& comp) {
    Put(r.folder / RelPath(path), text);
    FileEntry f;
    f.path = path;
    f.size = text.size();
    f.sha256 = ShaOf(text);
    f.component = comp;
    r.m.files.push_back(f);
}

Release MakeRelease(const fs::path& folder, const std::string& version, const std::string& salt = "") {
    Release r;
    r.folder = folder;
    r.m.product = "okayspace";
    r.m.displayName = "OkaySpace";
    r.m.version = version;
    r.m.channel = Channel::Stable;
    r.m.components = {{"core", "Launcher and editor", "The programs.", true, true},
                      {"examples", "Example scenes", "Scenes to try.", false, true},
                      {"extras", "Extra tools", "Optional tools.", false, false}};
    AddFile(r, "OkaySpace.exe", "launcher " + version + salt, "core");
    AddFile(r, "Tools/OkayEngine.exe", "editor " + version + salt, "core");
    AddFile(r, "Tools/VERSION.txt", version + "\n", "core");
    AddFile(r, "examples/a/scene.okayscene", "scene a " + salt, "examples");
    AddFile(r, "examples/b/scene.okayscene", std::string(3000, 'b') + salt, "examples");
    AddFile(r, "extras/tool.exe", "tool " + version, "extras");
    Put(folder / kManifestName, WriteManifest(r.m));
    Put(folder / kLicenceName, "Test licence text.");
    return r;
}

Source FolderSource(const Release& r) {
    Source s;
    FindSourceInput in;
    in.options.payload = PathText(r.folder);
    std::string err;
    CHECK_MSG(FindSource(in, s, err), err);
    return s;
}

struct Machine {
    fs::path base;
    std::unique_ptr<FakePlatform> platform;
    Environment env;
    explicit Machine(const std::string& name) : base(Fresh(name)) {
        platform.reset(new FakePlatform(base));
        env.platform = platform.get();
        env.logFolder = base / "logs";
        env.selfExe = base / "bin" / "okay-installer";
        Put(env.selfExe, "#!/bin/sh\necho program\n");
        env.downloadOptions.baseDelayMs = 1;
        env.downloadOptions.maxDelayMs = 2;
        env.downloadOptions.sleep = [](int) {};
    }
    fs::path Programs() const { return base / "home" / "programs"; }
};

JobResult RunJob(Machine& mc, const Source* src, JobRequest j) {
    Session s(mc.env, src);
    return s.Run(j);
}

JobRequest Job(Action a, const fs::path& root) {
    JobRequest j;
    j.action = a;
    j.root = root;
    return j;
}

bool Exists(const fs::path& p) { std::error_code ec; return fs::exists(p, ec); }

// ---- tests ------------------------------------------------------------------------------------------------------------

void TestArgs() {
    Options o;
    std::string err;
    CHECK(Parse({}, o) && o.action == Action::None && !o.quiet && o.scope == Scope::PerUser && o.startMenu && !o.desktop);
    CHECK(Parse({"--install", "--quiet", "--accept-licence", "--dir", "/x y/z", "--scope", "machine", "--components", "examples, extras ,",
                 "--channel", "experimental", "--log", "/tmp/l.log", "--desktop-shortcut", "--no-start-menu", "--side-by-side"}, o, &err));
    CHECK(o.action == Action::Install && o.quiet && o.acceptLicence && o.dir == "/x y/z" && o.scope == Scope::AllUsers && o.scopeGiven);
    CHECK(o.componentsGiven && o.components.size() == 2 && o.components[0] == "examples" && o.components[1] == "extras");
    CHECK(o.channel == Channel::Experimental && o.channelGiven && o.log == "/tmp/l.log" && o.desktop && !o.startMenu && o.sideBySide);
    // ToArgs gives back the same options
    Options again;
    CHECK(Parse(ToArgs(o), again, &err));
    CHECK(again.action == o.action && again.dir == o.dir && again.scope == o.scope && again.components == o.components &&
          again.channel == o.channel && again.quiet && again.acceptLicence && again.log == o.log && again.desktop && !again.startMenu &&
          again.sideBySide);
    // aliases: --root (stage 2's Apps & features entry), --accept-license, system, lts / latest / dev
    CHECK(Parse({"--uninstall", "--quiet", "--root", "C:\\Apps\\OkaySpace"}, o) && o.action == Action::Uninstall && o.dir == "C:\\Apps\\OkaySpace");
    CHECK(Parse({"--install", "--accept-license", "--scope", "system"}, o) && o.acceptLicence && o.scope == Scope::AllUsers);
    CHECK(Parse({"--channel", "lts"}, o) && o.channel == Channel::Stable && o.lts);
    CHECK(Parse({"--channel", "latest"}, o) && o.channel == Channel::Stable && !o.lts);
    CHECK(Parse({"--channel", "DEV"}, o) && o.channel == Channel::Experimental);
    CHECK(Parse({"--channel", "beta"}, o) && o.channel == Channel::Beta);
    CHECK(Parse({"--recover", "finish", "--quiet"}, o) && o.action == Action::Recover && o.recover == RecoverChoice::Finish);
    CHECK(Parse({"--components", "none", "--install"}, o) && o.componentsGiven && o.components.empty());
    CHECK(Parse({"--okayinstall-elevated", "--install"}, o) && o.elevatedCopy);
    CHECK(Parse({"--manifest-sha256", std::string(64, 'A')}, o) && o.manifestSha256 == std::string(64, 'a'));
    // errors, each with a reason
    CHECK(!Parse({"--install", "--repair"}, o, &err) && !err.empty());
    CHECK(!Parse({"--dir"}, o, &err) && err.find("needs a value") != std::string::npos);
    CHECK(!Parse({"--dir", "--quiet"}, o, &err));
    CHECK(!Parse({"--quiet", "--quiet", "--install"}, o, &err) && err.find("twice") != std::string::npos);
    CHECK(!Parse({"--bogus"}, o, &err) && err.find("unknown") != std::string::npos);
    CHECK(!Parse({"install"}, o, &err));
    CHECK(!Parse({"--scope", "root"}, o, &err));
    CHECK(!Parse({"--channel", "nightly"}, o, &err));
    CHECK(!Parse({"--recover", "maybe"}, o, &err));
    CHECK(!Parse({"--recover", "finish", "--recover", "undo"}, o, &err));
    CHECK(!Parse({"--quiet"}, o, &err) && err.find("needs an action") != std::string::npos);
    CHECK(!Parse({"--repair", "--quiet"}, o, &err) && err.find("--dir") != std::string::npos);
    CHECK(!Parse({"--payload", "a", "--source-url", "https://x"}, o, &err));
    CHECK(!Parse({"--uninstall", "--components", "a"}, o, &err));
    CHECK(!Parse({"--manifest-sha256", "abc"}, o, &err));
    CHECK(Parse({"--help"}, o) && o.help);
    CHECK(Parse({"--version", "--quiet"}, o) && o.version);
    // exit codes: stable numbers and a sentence each
    CHECK(kExitOk == 0 && kExitUsage == 2 && kExitLicence == 3 && kExitSource == 4 && kExitFolder == 5 && kExitPreflight == 6 &&
          kExitRolledBack == 7 && kExitRollbackFailed == 8 && kExitBusy == 9 && kExitCancelled == 10 && kExitElevation == 11 &&
          kExitDamaged == 12);
    for (int c = 0; c <= 12; ++c) CHECK(std::string(ExitCodeText(c)) != "Unknown exit code.");
    CHECK(UsageText().find("--accept-licence") != std::string::npos && UsageText().find("12 verify") != std::string::npos);
    // channels -> the release server's folders (docs/release/release_channels.md)
    CHECK(ServerChannelFor(Channel::Stable, false).name == "latest" && ServerChannelFor(Channel::Stable, true).name == "lts");
    CHECK(ServerChannelFor(Channel::Experimental, false).name == "dev");
    CHECK(ServerChannelFor(Channel::Beta, false).name == "latest" && !ServerChannelFor(Channel::Beta, false).note.empty());
}

// A container written by hand (for the refusals the writer never makes).
std::string RawContainer(const std::string& data, const std::string& index, bool breakSha = false) {
    std::string c = std::string(kContainerStart, 8) + data;
    const std::uint64_t indexOffset = c.size();
    c += index;
    unsigned char t[kTrailerBytes] = {};
    std::memcpy(t, kContainerEnd, 8);
    auto put = [&](int at, std::uint64_t v) { for (int i = 0; i < 8; ++i) t[at + i] = (unsigned char)((v >> (8 * i)) & 0xff); };
    put(8, c.size() + kTrailerBytes);
    put(16, indexOffset);
    put(24, index.size());
    std::uint8_t d[32];
    okay::crypto::Sha256Hash(d, reinterpret_cast<const std::uint8_t*>(index.data()), index.size());
    if (breakSha) d[0] ^= 1;
    std::memcpy(t + 32, d, 32);
    return c + std::string(reinterpret_cast<const char*>(t), kTrailerBytes);
}

std::string EntryJson(const std::string& name, std::uint64_t off, std::uint64_t size, std::uint64_t raw, const std::string& method,
                      const std::string& sha) {
    return "{\"name\":\"" + name + "\",\"offset\":" + std::to_string(off) + ",\"size\":" + std::to_string(size) + ",\"rawSize\":" +
           std::to_string(raw) + ",\"method\":\"" + method + "\",\"sha256\":\"" + sha + "\"}";
}

void TestContainer() {
    const fs::path dir = Fresh("container");
    Put(dir / "in" / "a.txt", "alpha");
    Put(dir / "in" / "b.bin", std::string(3u << 20, 'x') + "end");   // 3 MB: copied in pieces
    Put(dir / "in" / "empty", "");
    std::string err;
    CHECK_MSG(WriteContainer(dir / "p.okpk", {{"a.txt", dir / "in" / "a.txt"}, {"Tools/b.bin", dir / "in" / "b.bin"}, {"empty", dir / "in" / "empty"}}, err), err);
    Container c;
    CHECK_MSG(c.Open(dir / "p.okpk", err), err);
    CHECK(c.Found() && c.Start() == 0 && c.Entries().size() == 3);
    CHECK(c.Find("TOOLS/B.BIN") != nullptr && c.Find("nope") == nullptr);
    fs::create_directories(dir / "out");
    CHECK_MSG(c.Extract(*c.Find("Tools/b.bin"), dir / "out" / "b.bin", err), err);
    CHECK(ShaOf(Get(dir / "out" / "b.bin")) == ShaOf(Get(dir / "in" / "b.bin")));
    CHECK(c.Extract(*c.Find("empty"), dir / "out" / "e", err) && Get(dir / "out" / "e").empty());
    std::string text;
    CHECK(c.ReadText("a.txt", text, 100, err) && text == "alpha");
    CHECK(!c.ReadText("Tools/b.bin", text, 100, err));   // too large for a text read
    // appended to a program: the start is after the program's bytes, and CopyPrefix gives the program back
    Put(dir / "prog", std::string(12345, 'P'));
    CHECK_MSG(WriteContainer(dir / "offline", {{"a.txt", dir / "in" / "a.txt"}}, err, dir / "prog"), err);
    Container e;
    CHECK(e.Open(dir / "offline", err) && e.Start() == 12345);
    CHECK(CopyPrefix(dir / "offline", e.Start(), dir / "prog2", err) && Get(dir / "prog2") == Get(dir / "prog"));
    // no container / not ours
    Container n;
    CHECK(!n.Open(dir / "prog", err) && !n.Found());
    CHECK(!n.Open(dir / "missing", err) && !n.Found());
    // the writer refuses unsafe and duplicate names
    CHECK(!WriteContainer(dir / "bad.okpk", {{"../x", dir / "in" / "a.txt"}}, err));
    CHECK(!WriteContainer(dir / "bad.okpk", {{"a.txt", dir / "in" / "a.txt"}, {"A.TXT", dir / "in" / "a.txt"}}, err));
    CHECK(!Exists(dir / "bad.okpk"));
    // a damaged byte in the data: the entry is refused at extraction, nothing is left at the destination
    std::string bytes = Get(dir / "p.okpk");
    bytes[8] ^= 0x20;   // the first byte of a.txt
    Put(dir / "flip.okpk", bytes);
    Container f;
    CHECK(f.Open(dir / "flip.okpk", err));
    CHECK(!f.Extract(*f.Find("a.txt"), dir / "out" / "flip", err) && err.find("SHA-256") != std::string::npos && !Exists(dir / "out" / "flip"));
    // the refusals a hostile file could try
    const std::string sha5 = ShaOf("hello");
    auto refused = [&](const std::string& raw, const char* what) {
        Put(dir / "h.okpk", raw);
        Container h;
        std::string e2;
        const bool ok = h.Open(dir / "h.okpk", e2);
        CHECK_MSG(!ok && h.Found(), what);
    };
    const std::string good = "{\"format\":\"okpk\",\"version\":1,\"entries\":[" + EntryJson("a", 8, 5, 5, "store", sha5) + "]}";
    {
        Put(dir / "h.okpk", RawContainer("hello", good));
        Container h;
        CHECK_MSG(h.Open(dir / "h.okpk", err), err);
        CHECK(h.Extract(*h.Find("a"), dir / "out" / "h", err) && Get(dir / "out" / "h") == "hello");
    }
    refused(RawContainer("hello", good, true), "index SHA-256");
    refused(RawContainer("hello", "{\"format\":\"zip\",\"version\":1,\"entries\":[]}"), "format");
    refused(RawContainer("hello", "{\"format\":\"okpk\",\"version\":2,\"entries\":[]}"), "version");
    refused(RawContainer("hello", "not json"), "json");
    refused(RawContainer("hello", "{\"format\":\"okpk\",\"version\":1,\"entries\":[" + EntryJson("a", 8, 6, 6, "store", sha5) + "]}"), "past the index");
    refused(RawContainer("hello", "{\"format\":\"okpk\",\"version\":1,\"entries\":[" + EntryJson("a", 2, 5, 5, "store", sha5) + "]}"), "inside the marker");
    refused(RawContainer("hello", "{\"format\":\"okpk\",\"version\":1,\"entries\":[" + EntryJson("../a", 8, 5, 5, "store", sha5) + "]}"), "unsafe name");
    refused(RawContainer("hello", "{\"format\":\"okpk\",\"version\":1,\"entries\":[" + EntryJson("a", 8, 5, 5, "store", sha5) + "," +
                                      EntryJson("A", 8, 5, 5, "store", sha5) + "]}"), "duplicate name");
    refused(RawContainer("hellohello", "{\"format\":\"okpk\",\"version\":1,\"entries\":[" + EntryJson("a", 8, 6, 6, "store", sha5) + "," +
                                           EntryJson("b", 12, 5, 5, "store", sha5) + "]}"), "overlap");
    refused(RawContainer("hello", "{\"format\":\"okpk\",\"version\":1,\"entries\":[" + EntryJson("a", 8, 5, 4, "store", sha5) + "]}"), "stored sizes");
    refused(RawContainer("hello", "{\"format\":\"okpk\",\"version\":1,\"entries\":[" + EntryJson("a", 8, 5, 5, "lzma", sha5) + "]}"), "method");
    refused(RawContainer("hello", "{\"format\":\"okpk\",\"version\":1,\"entries\":[" + EntryJson("a", 8, 5, 5, "store", "abc") + "]}"), "sha text");
    {   // a length that points before the file's start
        std::string raw = RawContainer("hello", good);
        raw[raw.size() - kTrailerBytes + 8] = (char)0xff;
        raw[raw.size() - kTrailerBytes + 15] = (char)0x7f;
        refused(raw, "length");
    }
    // DEFLATE (RFC 1951): one stored block (BFINAL=1, BTYPE=00, LEN, NLEN) and one fixed-Huffman block, through the engine's decoder
    {
        const std::string plain = "hello";
        std::string def = std::string("\x01\x05\x00\xfa\xff", 5) + plain;
        // "hello" with the fixed codes: literals 'h','e','l','l','o' then end of block (worked out by hand from section 3.2.6)
        std::string fixedBlock;
        {
            std::vector<int> bits;   // LSB-first bit stream
            auto pushBits = [&](unsigned v, int n, bool msbFirst) {
                for (int i = 0; i < n; ++i) bits.push_back(msbFirst ? (v >> (n - 1 - i)) & 1 : (v >> i) & 1);
            };
            pushBits(1, 1, false);   // BFINAL
            pushBits(1, 2, false);   // BTYPE = 01 (fixed)
            for (unsigned char ch : plain) pushBits(0x30 + ch, 8, true);   // literals 0..143: 8-bit codes 00110000 + value
            pushBits(0, 7, true);    // end of block (256): 7 zero bits
            unsigned char cur = 0;
            int k = 0;
            for (int b : bits) { cur |= (unsigned char)(b << k); if (++k == 8) { fixedBlock += char(cur); cur = 0; k = 0; } }
            if (k) fixedBlock += char(cur);
        }
        for (const std::string& stream : {def, fixedBlock}) {
            const std::string idx = "{\"format\":\"okpk\",\"version\":1,\"entries\":[" +
                                    EntryJson("d", 8, stream.size(), plain.size(), "deflate", ShaOf(plain)) + "]}";
            Put(dir / "d.okpk", RawContainer(stream, idx));
            Container d;
            CHECK_MSG(d.Open(dir / "d.okpk", err), err);
            CHECK_MSG(d.Extract(*d.Find("d"), dir / "out" / "d", err) && Get(dir / "out" / "d") == plain, err);
        }
        // a deflate entry that inflates to another size is refused
        const std::string idx = "{\"format\":\"okpk\",\"version\":1,\"entries\":[" + EntryJson("d", 8, def.size(), 4, "deflate", ShaOf("hell")) + "]}";
        Put(dir / "d.okpk", RawContainer(def, idx));
        Container d;
        CHECK(d.Open(dir / "d.okpk", err) && !d.Extract(*d.Find("d"), dir / "out" / "d2", err));
    }
}

void TestSource() {
    const fs::path dir = Fresh("source");
    Release r = MakeRelease(dir / "rel", "2.900.0");
    std::string err;
    // --payload folder
    Source s;
    FindSourceInput in;
    in.options.payload = PathText(r.folder);
    CHECK_MSG(FindSource(in, s, err) && s.kind == SourceKind::Folder && s.manifest.version == "2.900.0" && s.licence == "Test licence text.", err);
    // --payload container file, and the same container appended to a program
    std::vector<WriteEntry> ents{{kManifestName, r.folder / kManifestName}, {kLicenceName, r.folder / kLicenceName}};
    for (const FileEntry& f : r.m.files) ents.push_back({f.path, r.folder / RelPath(f.path)});
    CHECK(WriteContainer(dir / "rel.okpk", ents, err));
    in.options.payload = PathText(dir / "rel.okpk");
    CHECK_MSG(FindSource(in, s, err) && s.kind == SourceKind::ContainerFile && s.manifest.files.size() == r.m.files.size(), err);
    Put(dir / "app" / "okay-installer", std::string(1000, 'E'));
    CHECK(WriteContainer(dir / "off" / "okay-installer", ents, err, dir / "app" / "okay-installer"));
    in.options.payload.clear();
    in.selfExe = dir / "off" / "okay-installer";
    CHECK_MSG(FindSource(in, s, err) && s.kind == SourceKind::Embedded && s.container.Start() == 1000, err);
    // a damaged built-in payload is an error, not "none"
    std::string b = Get(in.selfExe);
    b[b.size() - 1] ^= 1;   // the index SHA-256
    Put(dir / "bad" / "okay-installer", b);
    in.selfExe = dir / "bad" / "okay-installer";
    CHECK(!FindSource(in, s, err) && err.find("damaged") != std::string::npos);
    // next to the program: payload/ or payload.okpk; nothing: no source (and no error)
    in.selfExe = dir / "app" / "okay-installer";
    CHECK(FindSource(in, s, err) && !s.Has());
    fs::copy_file(dir / "rel.okpk", dir / "app" / "payload.okpk");
    CHECK(FindSource(in, s, err) && s.kind == SourceKind::ContainerFile);
    fs::copy(r.folder, dir / "app" / "payload", fs::copy_options::recursive);
    CHECK(FindSource(in, s, err) && s.kind == SourceKind::Folder);
    // --payload that is missing or not a payload
    in.options.payload = PathText(dir / "nothing");
    CHECK(!FindSource(in, s, err));
    in.options.payload = PathText(dir / "app" / "okay-installer");
    CHECK(!FindSource(in, s, err));
    // online: the manifest through the fetch function; {channel}; https only; the pin
    in = FindSourceInput();
    const std::string manifestText = Get(r.folder / kManifestName);
    std::vector<std::string> asked;
    in.fetchText = [&](const std::string& url, std::string& body, std::string& e) {
        asked.push_back(url);
        if (url.size() > 21 && url.compare(url.size() - 21, 21, "install-manifest.json") == 0) { body = manifestText; return true; }
        e = "404";
        return false;
    };
    in.options.sourceUrl = "https://example.invalid/rel/{channel}/";
    in.options.channel = Channel::Experimental;
    CHECK_MSG(FindSource(in, s, err) && s.kind == SourceKind::Online && s.baseUrl == "https://example.invalid/rel/dev", err);
    CHECK(!asked.empty() && asked[0] == "https://example.invalid/rel/dev/install-manifest.json");
    CHECK(s.licence.empty());   // no LICENCE.txt online: the page shows the default text
    in.options.channel = Channel::Beta;
    CHECK(FindSource(in, s, err) && s.baseUrl == "https://example.invalid/rel/latest" && !s.note.empty());
    in.options.manifestSha256 = std::string(64, '0');
    CHECK(!FindSource(in, s, err) && err.find("manifest-sha256") != std::string::npos);
    std::uint8_t d[32];
    okay::crypto::Sha256Hash(d, reinterpret_cast<const std::uint8_t*>(manifestText.data()), manifestText.size());
    in.options.manifestSha256 = HexOf(d, 32);
    CHECK(FindSource(in, s, err) && s.manifestSha256 == in.options.manifestSha256);
    in.options.sourceUrl = "http://example.invalid/rel";
    CHECK(!FindSource(in, s, err));   // plain http only to this computer
    in.options.sourceUrl = "http://127.0.0.1:1/rel";
    in.options.manifestSha256.clear();
    CHECK(FindSource(in, s, err));
    CHECK(JoinUrl("https://h/a", "Tools/My File+1.exe") == "https://h/a/Tools/My%20File%2B1.exe");
    CHECK(ResolveBaseUrl("https://h/{channel}/x/", ServerChannelFor(Channel::Stable, true)) == "https://h/lts/x");
}

void TestJobs() {
    Machine mc("jobs");
    const Release r1 = MakeRelease(mc.base / "rel1", "2.900.0");
    const Release r2 = MakeRelease(mc.base / "rel2", "2.901.0", "-new");
    const Source s1 = FolderSource(r1), s2 = FolderSource(r2);
    const fs::path root = mc.Programs() / "OkaySpace";

    // Install with the defaults: required + default components, the record, the list, the maintenance program, a log
    JobRequest j = Job(Action::Install, fs::path());
    JobResult res = RunJob(mc, &s1, j);
    CHECK_MSG(res.ok(), res.message);
    CHECK(res.root == root && Exists(root / "OkaySpace.exe") && Exists(root / "examples/b/scene.okayscene") && !Exists(root / "extras/tool.exe"));
    CHECK(Exists(res.logFile) && Get(res.logFile).find("install okayspace 2.900.0") != std::string::npos);
    const fs::path maint = MaintenanceProgramPath(mc.env, Scope::PerUser, "okayspace", root);
    CHECK(Exists(maint) && Get(maint) == Get(mc.env.selfExe) && maint.string().find(root.string()) == std::string::npos);
    auto all = DetectInstalls(mc.env);
    CHECK(all.size() == 1 && all[0].state == InstallState::Installed && all[0].entry.version == "2.900.0");
    // A second install into the same folder is refused (exit 5), nothing changes
    res = RunJob(mc, &s1, Job(Action::Install, root));
    CHECK(res.exitCode == kExitFolder && res.message.find("already installed") != std::string::npos);

    // Verify: all right; then a damaged and a missing file (exit 12, nothing changed); a file the person made is not counted
    Put(root / "examples/a/mine.txt", "my notes");
    res = RunJob(mc, nullptr, Job(Action::Verify, root));
    CHECK(res.ok() && res.nothingToDo && res.bad.empty());
    Put(root / "Tools/OkayEngine.exe", "tampered");
    fs::remove(root / "examples/b/scene.okayscene");
    res = RunJob(mc, nullptr, Job(Action::Verify, root));
    CHECK(res.exitCode == kExitDamaged && res.bad.size() == 2 && Get(root / "Tools/OkayEngine.exe") == "tampered");
    // Repair without the right version's files: refused with a plain reason (exit 4), nothing changed
    res = RunJob(mc, &s2, Job(Action::Repair, root));
    CHECK(res.exitCode == kExitSource && res.message.find("2.900.0") != std::string::npos && Get(root / "Tools/OkayEngine.exe") == "tampered");
    res = RunJob(mc, nullptr, Job(Action::Repair, root));
    CHECK(res.exitCode == kExitSource);
    // Repair with them: only the two files, the person's file untouched
    res = RunJob(mc, &s1, Job(Action::Repair, root));
    CHECK_MSG(res.ok() && res.report.badFiles.size() == 2, res.message);
    CHECK(Get(root / "Tools/OkayEngine.exe") == "editor 2.900.0" && Exists(root / "examples/b/scene.okayscene") && Get(root / "examples/a/mine.txt") == "my notes");
    res = RunJob(mc, &s1, Job(Action::Repair, root));
    CHECK(res.ok() && res.nothingToDo);

    // Modify: add extras, then take examples away (its files go, the person's file and its folder stay)
    j = Job(Action::Modify, root);
    j.componentsGiven = true;
    j.components = {"examples", "extras"};
    res = RunJob(mc, &s1, j);
    CHECK_MSG(res.ok() && Exists(root / "extras/tool.exe"), res.message);
    j.components = {"extras"};
    res = RunJob(mc, &s1, j);
    CHECK(res.ok() && !Exists(root / "examples/b/scene.okayscene") && !Exists(root / "examples/b") && Get(root / "examples/a/mine.txt") == "my notes");
    // Modify keeps what is there when no components are named (nothing to do), and needs this version's installer
    res = RunJob(mc, &s1, Job(Action::Modify, root));
    CHECK(res.ok() && res.nothingToDo);
    res = RunJob(mc, &s2, Job(Action::Modify, root));
    CHECK(res.exitCode == kExitSource);
    // Unknown component: a usage error from the core's selection
    j.components = {"nope"};
    res = RunJob(mc, &s1, j);
    CHECK(!res.ok());

    // Update to 2.901.0 (asked for, never forced): changed files replaced, the choice of components kept
    res = RunJob(mc, &s2, Job(Action::Update, root));
    CHECK_MSG(res.ok() && Get(root / "OkaySpace.exe") == "launcher 2.901.0-new" && Exists(root / "extras/tool.exe") && !Exists(root / "examples/b/scene.okayscene"), res.message);
    all = DetectInstalls(mc.env);
    CHECK(all.size() == 1 && all[0].entry.version == "2.901.0");

    // Side by side: 2.900.0 in its own folder next to 2.901.0
    j = Job(Action::Install, fs::path());
    j.sideBySide = true;
    res = RunJob(mc, &s1, j);
    CHECK_MSG(res.ok() && res.root == root / "2.900.0", res.message);
    all = DetectInstalls(mc.env, "okayspace");
    CHECK(all.size() == 2);

    // Uninstall: only the install's files; the person's file and its folders stay; the maintenance copy and the entry go
    res = RunJob(mc, nullptr, Job(Action::Uninstall, root));
    CHECK_MSG(res.ok() && !Exists(root / "OkaySpace.exe") && Get(root / "examples/a/mine.txt") == "my notes", res.message);
    CHECK(res.kept.size() >= 1 && !Exists(maint) && !Exists(root / kMetaDir));
    all = DetectInstalls(mc.env);
    CHECK(all.size() == 1 && all[0].entry.root == root / "2.900.0");
    res = RunJob(mc, nullptr, Job(Action::Uninstall, root / "2.900.0"));
    CHECK(res.ok() && !Exists(root / "2.900.0"));
    CHECK(DetectInstalls(mc.env).empty());
    res = RunJob(mc, nullptr, Job(Action::Uninstall, root / "2.900.0"));
    CHECK(res.exitCode == kExitFolder);
    // A maintenance copy whose install is gone is swept (a crash between the uninstall and its clean-up)
    Put(IndexFolder(*mc.platform, Scope::PerUser) / "programs" / "OkayInstaller.okayspace.000000000000" / "okay-installer", "old");
    CHECK(SweepMaintenancePrograms(mc.env) == 1);
}

// Stage 8 (follow-up 15): the program's own file code under folders of more than 300 characters: a payload folder and an
// OKPK container there, the install folder there, and install, verify, repair, update and uninstall through the job.
void TestLongFolders() {
    Machine mc("long");
    const fs::path deep = mc.base / ("payloads " + std::string(150, 'P')) / ("release " + std::string(150, 'Q'));
    CHECK(PathText(deep).size() > 300);
    const Release r1 = MakeRelease(deep / "rel1", "2.900.0");
    const Release r2 = MakeRelease(deep / "rel2", "2.901.0", "-new");
    const Source s1 = FolderSource(r1);
    std::string err;
    std::vector<WriteEntry> ents{{kManifestName, r2.folder / kManifestName}, {kLicenceName, r2.folder / kLicenceName}};
    for (const FileEntry& f : r2.m.files) ents.push_back({f.path, r2.folder / RelPath(f.path)});
    CHECK_MSG(WriteContainer(deep / "rel2.okpk", ents, err), err);
    Source s2;
    FindSourceInput in;
    in.options.payload = PathText(deep / "rel2.okpk");
    CHECK_MSG(FindSource(in, s2, err) && s2.kind == SourceKind::ContainerFile, err);
    const fs::path root = mc.Programs() / ("Okay " + std::string(150, 'L')) / ("Space " + std::string(150, 'M'));
    CHECK(PathText(root / "examples/b/scene.okayscene").size() > 320);
    JobResult res = RunJob(mc, &s1, Job(Action::Install, root));
    CHECK_MSG(res.ok() && Get(root / "Tools/OkayEngine.exe") == "editor 2.900.0" && Exists(root / "examples/b/scene.okayscene"), res.message);
    Put(root / "Tools/OkayEngine.exe", "tampered");
    res = RunJob(mc, nullptr, Job(Action::Verify, root));
    CHECK(res.exitCode == kExitDamaged && res.bad.size() == 1);
    res = RunJob(mc, &s1, Job(Action::Repair, root));
    CHECK_MSG(res.ok() && Get(root / "Tools/OkayEngine.exe") == "editor 2.900.0", res.message);
    res = RunJob(mc, &s2, Job(Action::Update, root));   // from the container: each file extracted under the long folder
    CHECK_MSG(res.ok() && Get(root / "OkaySpace.exe") == "launcher 2.901.0-new", res.message);
    auto all = DetectInstalls(mc.env);
    CHECK(all.size() == 1 && all[0].entry.version == "2.901.0" && all[0].entry.root == root);
    res = RunJob(mc, nullptr, Job(Action::Uninstall, root));
    CHECK_MSG(res.ok() && !Exists(root), res.message);
    CHECK(DetectInstalls(mc.env).empty());
}

void TestRightsSpaceBusy() {
    Machine mc("rights");
    const Release r1 = MakeRelease(mc.base / "rel1", "2.900.0");
    const Source s1 = FolderSource(r1);
    // For everyone without the rights: exit 11, nothing made
    mc.platform->locked = {mc.base / "opt"};
    JobRequest j = Job(Action::Install, fs::path());
    j.scope = Scope::AllUsers;
    JobResult res = RunJob(mc, &s1, j);
    CHECK_MSG(res.exitCode == kExitElevation && !Exists(mc.base / "opt" / "OkaySpace"), res.message);
    // A folder the person cannot write, for a per-user install: also refused, never elevated
    j = Job(Action::Install, mc.base / "opt" / "Mine");
    res = RunJob(mc, &s1, j);
    CHECK(res.exitCode == kExitElevation || res.exitCode == kExitFolder);
    // A forbidden folder: exit 5
    res = RunJob(mc, &s1, Job(Action::Install, mc.base / "sys" / "x"));
    CHECK(res.exitCode == kExitFolder);
    // No space: exit 6, nothing made
    mc.env.freeSpace = [](const fs::path&, std::uint64_t& n) { n = 10; return true; };
    res = RunJob(mc, &s1, Job(Action::Install, fs::path()));
    CHECK(res.exitCode == kExitPreflight && !Exists(mc.Programs() / "OkaySpace" / "OkaySpace.exe"));
    mc.env.freeSpace = FreeSpace;
    // Busy: another installer holds the install's lock (exit 9)
    res = RunJob(mc, &s1, Job(Action::Install, fs::path()));
    CHECK(res.ok());
    FileLock other;
    std::string err;
    CHECK(other.Acquire(MetaFolder(mc.Programs() / "OkaySpace") / "lock", err));
    res = RunJob(mc, &s1, Job(Action::Uninstall, mc.Programs() / "OkaySpace"));
    CHECK_MSG(res.exitCode == kExitBusy && Exists(mc.Programs() / "OkaySpace" / "OkaySpace.exe"), res.message);
    other.Release();
    // No files at all: exit 4
    res = RunJob(mc, nullptr, Job(Action::Install, mc.base / "home" / "elsewhere"));
    CHECK(res.exitCode == kExitSource);
}

// Online through a fake transfer (the real one is tested by the end-to-end test against a local server): slow, so the test
// can pause, resume and cancel in the middle of the downloads.
struct FakeServer {
    std::map<std::string, std::string> files;   // url -> bytes
    std::atomic<int> requests{0};
    int delayMs = 30;
    TransferFn Transfer() {
        return [this](const TransferRequest& q) -> TransferResult {
            ++requests;
            auto it = files.find(q.url);
            if (it == files.end()) return {TransferStatus::Fatal, "404", 0};
            for (int i = 0; i < delayMs / 5; ++i) {
                if (q.cancel && q.cancel()) return {TransferStatus::Cancelled, "cancelled", 0};
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            }
            Put(q.dest, it->second);
            return {TransferStatus::Ok, "", 0};
        };
    }
};

Source OnlineSource(const Release& r, FakeServer& srv, const std::string& base) {
    for (const FileEntry& f : r.m.files) srv.files[JoinUrl(base, f.path)] = Get(r.folder / RelPath(f.path));
    FindSourceInput in;
    in.options.sourceUrl = base;
    const std::string mt = Get(r.folder / kManifestName);
    in.fetchText = [mt](const std::string&, std::string& body, std::string&) { body = mt; return true; };
    Source s;
    std::string err;
    CHECK_MSG(FindSource(in, s, err), err);
    return s;
}

void TestPauseResumeCancel() {
    Machine mc("pause");
    Release r1 = MakeRelease(mc.base / "rel1", "2.900.0");
    FakeServer srv;
    mc.env.transfer = srv.Transfer();
    const Source s = OnlineSource(r1, srv, "https://example.invalid/r");
    const fs::path root = mc.Programs() / "OkaySpace";

    // Pause half-way: nothing moves while paused; Resume finishes it
    {
        Session session(mc.env, &s);
        JobResult res;
        std::thread t([&] { res = session.Run(Job(Action::Install, root)); });
        while (session.Progress().bytesDone == 0) std::this_thread::sleep_for(std::chrono::milliseconds(2));
        session.Pause();
        std::this_thread::sleep_for(std::chrono::milliseconds(120));
        const ProgressSnapshot a = session.Progress();
        std::this_thread::sleep_for(std::chrono::milliseconds(150));
        const ProgressSnapshot b = session.Progress();
        CHECK(a.paused && b.paused && a.bytesDone == b.bytesDone && a.bytesDone < a.bytesTotal);
        CHECK(a.phase == Phase::Getting && !Exists(root / "OkaySpace.exe"));
        session.Resume();
        t.join();
        CHECK_MSG(res.ok() && Exists(root / "examples/b/scene.okayscene"), res.message);
        if (!res.ok()) for (const std::string& l : session.LogLines()) std::printf("  log: %s\n", l.c_str());
        CHECK(session.Progress().phase == Phase::Done && session.Progress().Fraction() == 1.0f);
        CHECK(RunJob(mc, nullptr, Job(Action::Uninstall, root)).ok());
    }
    // Cancel while fetching a fresh install: nothing is left (no folder, no entry in the list, no maintenance copy), exit 10
    {
        Session session(mc.env, &s);
        JobResult res;
        std::thread t([&] { res = session.Run(Job(Action::Install, root)); });
        while (session.Progress().bytesDone == 0) std::this_thread::sleep_for(std::chrono::milliseconds(2));
        session.Cancel();
        t.join();
        CHECK_MSG(res.exitCode == kExitCancelled && !Exists(root), res.message);
        CHECK(DetectInstalls(mc.env).empty() && !Exists(MaintenanceProgramPath(mc.env, Scope::PerUser, "okayspace", root)));
    }
    // Cancel while paused: also put back
    {
        Session session(mc.env, &s);
        JobResult res;
        std::thread t([&] { res = session.Run(Job(Action::Install, root)); });
        while (session.Progress().bytesDone == 0) std::this_thread::sleep_for(std::chrono::milliseconds(2));
        session.Pause();
        std::this_thread::sleep_for(std::chrono::milliseconds(60));
        session.Cancel();
        t.join();
        CHECK(res.exitCode == kExitCancelled && !Exists(root));
    }
    // Cancel while the files are being put in place (the core rolls the journal back): exit 10, nothing left
    {
        Session* sp = nullptr;
        mc.env.fault = [&sp](const std::string& point) {
            if (point == "op3:before" && sp) sp->Cancel();
            return Fault::None;
        };
        Session session(mc.env, &s);
        sp = &session;
        const JobResult res = session.Run(Job(Action::Install, root));
        CHECK_MSG(res.exitCode == kExitCancelled && !Exists(root), res.message);
        mc.env.fault = nullptr;
    }
    // Cancel an update half-way: the old version is back exactly
    {
        CHECK(RunJob(mc, &s, Job(Action::Install, root)).ok());
        Put(root / "examples/a/mine.txt", "mine");
        const auto before = TreeSnapshot(root, [](const std::string& rel) { return rel.rfind(".okayinstall", 0) == 0; }, true);
        Release r2 = MakeRelease(mc.base / "rel2", "2.901.0", "-new");
        const Source s2 = OnlineSource(r2, srv, "https://example.invalid/r2");
        Session* sp = nullptr;
        mc.env.fault = [&sp](const std::string& point) {
            if (point == "op2:after" && sp) sp->Cancel();
            return Fault::None;
        };
        Session session(mc.env, &s2);
        sp = &session;
        const JobResult res = session.Run(Job(Action::Update, root));
        mc.env.fault = nullptr;
        CHECK_MSG(res.exitCode == kExitCancelled, res.message);
        CHECK(TreeSnapshot(root, [](const std::string& rel) { return rel.rfind(".okayinstall", 0) == 0; }, true) == before);
        CHECK(DetectInstalls(mc.env)[0].entry.version == "2.900.0");
    }
}

void TestCrashRecovery() {
    Machine mc("crash");
    const Release r1 = MakeRelease(mc.base / "rel1", "2.900.0");
    const Source s1 = FolderSource(r1);
    const fs::path root = mc.Programs() / "OkaySpace";
    for (int finish = 0; finish < 2; ++finish) {
        // A crash in the middle of putting the files in place (a power cut): the journal stays
        mc.env.fault = [](const std::string& point) { return point == "op5:after" ? Fault::Crash : Fault::None; };
        JobResult res = RunJob(mc, &s1, Job(Action::Install, root));
        mc.env.fault = nullptr;
        CHECK(res.outcome == Outcome::Crashed && HasPending(root));
        auto all = DetectInstalls(mc.env);
        CHECK(all.size() == 1 && all[0].state == InstallState::Pending);
        // The window starts on the recovery page
        Model m;
        Options cli;
        m.Start(cli, &s1, *mc.platform, all, false);
        CHECK(m.page() == Page::Recovery && m.Pending().size() == 1);
        std::string why;
        CHECK(m.RequestRecover(finish ? RecoverChoice::Finish : RecoverChoice::Undo, why) && m.page() == Page::Progress);
        const JobRequest j = m.TakeJob();
        res = RunJob(mc, &s1, j);
        CHECK_MSG(res.ok() && !HasPending(root), res.message);
        all = DetectInstalls(mc.env);
        if (finish) {
            CHECK(all.size() == 1 && all[0].state == InstallState::Installed && Exists(root / "examples/b/scene.okayscene"));
            res = RunJob(mc, nullptr, Job(Action::Verify, root));
            CHECK(res.ok());
            CHECK(RunJob(mc, nullptr, Job(Action::Uninstall, root)).ok());
        } else {
            CHECK(all.empty() && !Exists(root));
        }
    }
    // A fresh install that stopped while its files were being fetched (no journal yet): the list says "unfinished";
    // Undo removes it, Finish completes it with the staged files
    FakeServer srv;
    Release r2 = MakeRelease(mc.base / "rel2", "2.900.0");
    const Source online = OnlineSource(r2, srv, "https://example.invalid/r");
    mc.env.transfer = srv.Transfer();
    for (int finish = 0; finish < 2; ++finish) {
        srv.files.erase(JoinUrl("https://example.invalid/r", "examples/b/scene.okayscene"));   // the 5th file fails
        JobResult res = RunJob(mc, &online, Job(Action::Install, root));
        CHECK(res.exitCode == kExitRolledBack && Exists(StagingFolder(root)));
        auto all = DetectInstalls(mc.env);
        CHECK(all.size() == 1 && all[0].state == InstallState::Pending && !HasPending(root));
        srv.files[JoinUrl("https://example.invalid/r", "examples/b/scene.okayscene")] = Get(r2.folder / "examples/b/scene.okayscene");
        const int before = srv.requests.load();
        JobRequest j;
        j.action = Action::Recover;
        j.recover = finish ? RecoverChoice::Finish : RecoverChoice::Undo;
        res = RunJob(mc, &online, j);
        CHECK_MSG(res.ok(), res.message);
        all = DetectInstalls(mc.env);
        if (finish) {
            CHECK(all.size() == 1 && all[0].state == InstallState::Installed);
            CHECK(srv.requests.load() - before == 1);   // the staged files were reused: only the one that failed is fetched
            CHECK(RunJob(mc, nullptr, Job(Action::Uninstall, root)).ok());
        } else {
            CHECK(all.empty() && !Exists(root));
        }
    }
}

void TestModel() {
    Machine mc("model");
    const Release r1 = MakeRelease(mc.base / "rel1", "2.900.0");
    const Release r2 = MakeRelease(mc.base / "rel2", "2.901.0", "x");
    const Source s1 = FolderSource(r1), s2 = FolderSource(r2);
    Options cli;
    Model m;
    std::string why;

    // Nothing installed: Welcome, the default per-user folder, the default components
    m.Start(cli, &s1, *mc.platform, {}, false);
    CHECK(m.page() == Page::Welcome && m.folder == PathText(mc.Programs() / "OkaySpace") && m.FolderProblem().empty());
    CHECK(m.Title() == "Install OkaySpace 2.900.0" && m.ProductLine() == "OkaySpace 2.900.0 (stable)");
    CHECK(m.components.size() == 3 && m.components[0].required && m.components[1].on && !m.components[2].on);
    CHECK(m.components[1].bytes == r1.m.BytesOf({"examples"}) && m.SelectedBytes() == r1.m.BytesOf({"core", "examples"}));
    CHECK(!m.licenceAccepted && !m.NeedsElevation());
    // Options: everyone -> the shared default folder and a note about administrator rights; back to just me
    m.Go(Page::Options);
    m.SetScope(Scope::AllUsers);
    CHECK(m.folder == PathText(mc.base / "opt" / "OkaySpace") && m.NeedsElevation() && m.ScopeNote().find("administrator") != std::string::npos);
    m.SetScope(Scope::PerUser);
    CHECK(m.folder == PathText(mc.Programs() / "OkaySpace"));
    m.SetSideBySide(true);
    CHECK(m.folder == PathText(mc.Programs() / "OkaySpace" / "2.900.0"));
    m.SetSideBySide(false);
    m.ChooseFolder(PathText(mc.base / "sys" / "x"));
    CHECK(!m.FolderProblem().empty());
    m.ChooseFolder("");
    CHECK(!m.FolderProblem().empty());
    m.UseDefaultFolder();
    // the channel note: an offline installer carries one channel
    m.channel = Channel::Experimental;
    CHECK(m.ChannelNote().find("only changes what an online install") != std::string::npos);
    m.channel = Channel::Stable;
    // the command line for the same job
    m.components[2].on = true;
    m.desktop = true;
    const std::string cl = m.CommandLine();
    CHECK(cl.find("--install") != std::string::npos && cl.find("--quiet") != std::string::npos && cl.find("--accept-licence") != std::string::npos &&
          cl.find("examples,extras") != std::string::npos && cl.find("--desktop-shortcut") != std::string::npos);
    // Options' Install needs the licence; Welcome's Install says it accepts it
    CHECK(!m.RequestInstall(false, why) && why.find("licence") != std::string::npos && m.page() == Page::Options);
    m.Go(Page::Licence);
    CHECK(m.page() == Page::Licence);
    m.licenceAccepted = true;
    m.Back();
    CHECK(m.page() == Page::Options);
    CHECK(m.RequestInstall(false, why) && m.page() == Page::Progress && m.HasJob());
    JobRequest j = m.TakeJob();
    CHECK(!m.HasJob() && j.action == Action::Install && j.componentsGiven && j.components.size() == 2 && j.desktop && j.root == mc.Programs() / "OkaySpace");
    CHECK(m.JobTitle() == "Installing" && m.Title() == "Installing");
    JobResult res = RunJob(mc, &s1, j);
    CHECK(res.ok());
    m.JobFinished(res);
    CHECK(m.page() == Page::Done);
    m.SetInstalls(DetectInstalls(mc.env));
    CHECK(m.installs().size() == 1);
    // Simple path: a fresh model, Welcome's Install
    {
        Machine mc2("model2");
        Model w;
        w.Start(cli, &s1, *mc2.platform, {}, false);
        CHECK(w.RequestInstall(true, why) && w.licenceAccepted && w.TakeJob().components == std::vector<std::string>{"examples"});
        Model none;
        none.Start(cli, nullptr, *mc2.platform, {}, false);
        CHECK(none.page() == Page::Error && none.result().exitCode == kExitSource && !none.RequestInstall(true, why));
    }

    // Installed: Maintenance. The same version's installer can modify and repair; another one offers an update (never forced)
    const auto all = DetectInstalls(mc.env);
    m.Start(cli, &s1, *mc.platform, all, false);
    CHECK(m.page() == Page::Maintenance && m.Title() == "OkaySpace is installed" && m.CanModifyOrRepairSelected() && !m.CanUpdateSelected());
    CHECK(m.FolderProblem().find("already installed") != std::string::npos);
    m.RequestModify();
    CHECK(m.page() == Page::Modify && m.components[2].on && m.components[1].on);
    m.components[1].on = false;
    CHECK(m.ApplyModify(why) && m.TakeJob().components == std::vector<std::string>{"extras"});
    m.Start(cli, &s2, *mc.platform, all, false);
    CHECK(m.page() == Page::Maintenance && !m.CanModifyOrRepairSelected() && m.CanUpdateSelected());
    m.RequestModify();
    CHECK(!m.ApplyModify(why) && why.find("2.900.0") != std::string::npos);
    m.Back();
    CHECK(m.RequestUpdate(why) && m.TakeJob().action == Action::Update);
    m.Start(cli, &s2, *mc.platform, all, false);
    CHECK(m.RequestRepair(why) && m.TakeJob().action == Action::Repair);
    m.Start(cli, &s2, *mc.platform, all, false);
    CHECK(m.RequestVerify(why) && m.TakeJob().action == Action::Verify);
    m.Start(cli, &s2, *mc.platform, all, false);
    m.RequestUninstall();
    CHECK(m.page() == Page::Uninstall && m.Title() == "Remove OkaySpace");
    CHECK(m.ConfirmUninstall(why) && m.TakeJob().root == mc.Programs() / "OkaySpace");
    m.Start(cli, &s2, *mc.platform, all, false);
    m.RequestSideBySide();
    CHECK(m.page() == Page::Options && m.sideBySide && m.folder == PathText(mc.Programs() / "OkaySpace" / "2.901.0") && m.FolderProblem().empty());
    // No files: Maintenance still offers Verify and Uninstall
    m.Start(cli, nullptr, *mc.platform, all, false);
    CHECK(m.page() == Page::Maintenance && !m.CanModifyOrRepairSelected() && !m.CanUpdateSelected());
    // Started by Apps & features: --modify / --uninstall --dir open those pages; an unknown folder is an error page
    Options a;
    CHECK(Parse({"--modify", "--dir", PathText(mc.Programs() / "OkaySpace")}, a));
    m.Start(a, &s1, *mc.platform, all, false);
    CHECK(m.page() == Page::Modify);
    CHECK(Parse({"--uninstall", "--dir", PathText(mc.Programs() / "OkaySpace")}, a));
    m.Start(a, &s1, *mc.platform, all, false);
    CHECK(m.page() == Page::Uninstall);
    CHECK(Parse({"--repair", "--dir", PathText(mc.base / "nowhere")}, a));
    m.Start(a, &s1, *mc.platform, all, false);
    CHECK(m.page() == Page::Error && m.result().exitCode == kExitFolder);
    // Results: an error page keeps the message; a damaged verify is shown as a result, not an error
    JobResult bad;
    bad.exitCode = kExitRolledBack;
    bad.message = "Nothing was changed: could not get x";
    m.JobFinished(bad);
    CHECK(m.page() == Page::Error && m.Title() == "That did not work");
    bad.exitCode = kExitDamaged;
    m.JobFinished(bad);
    CHECK(m.page() == Page::Done);
    CHECK(std::string(PageName(Page::Recovery)) == "recovery" && std::string(PhaseText(Phase::Getting)) == "Getting the files");
}

// Stage 5: --sdks on the command line, and the Development tools page's state.
void TestSdksArgsAndToolsModel() {
    Options o;
    std::string err;
    CHECK(ParseArgs({"--sdks"}, o, err) && o.action == Action::Sdks && !o.json && o.sdkTargets == 0);
    CHECK(ParseArgs({"--sdks", "--json", "--details", "--targets", "web,Android"}, o, err) && o.json && o.details &&
          o.sdkTargets == (sdk::kWeb | sdk::kAndroid));
    CHECK(ToArgs(o) == std::vector<std::string>({"--sdks", "--json", "--details", "--targets", "web,android"}));
    CHECK(ParseArgs({"--quiet", "--sdks"}, o, err));
    CHECK(!ParseArgs({"--json"}, o, err) && err.find("only for --sdks") != std::string::npos);
    CHECK(!ParseArgs({"--install", "--targets", "web"}, o, err));
    CHECK(!ParseArgs({"--sdks", "--targets", "ios"}, o, err) && err.find("ios") != std::string::npos);
    CHECK(!ParseArgs({"--sdks", "--targets"}, o, err));
    CHECK(!ParseArgs({"--sdks", "--list"}, o, err));
    CHECK(UsageText().find("--sdks") != std::string::npos);

    const fs::path dir = fs::temp_directory_path() / ("okayinstall-tools-" + RandomTag());
    ToolsModel m;
    m.Start(dir);
    CHECK(m.targets() == sdk::kWindows && m.WantsCheck() && !m.HasReport());
    CHECK(m.TakeCheck() == sdk::kWindows && !m.WantsCheck());
    std::string why;
    CHECK(m.SetTarget(sdk::kXbox, true, why) && m.WantsCheck() && m.Has(sdk::kXbox));
    CHECK(m.SetTarget(sdk::kWindows, false, why) && m.targets() == sdk::kXbox);
    ToolsModel again;
    again.Start(dir);
    CHECK(again.targets() == sdk::kXbox);   // saved in <user data>/OkayInstaller/dev_targets.json
    // A row's words and buttons.
    sdk::Row r;
    r.id = "gdk";
    r.best.state = sdk::State::Found;
    r.best.version = "241000";
    r.best.getUrl = "https://learn.microsoft.com/gaming/gdk/";
    CHECK(ToolsModel::StateText(r) == "Detected 241000" && ToolsModel::GetLabel(r) == "Official page" && ToolsModel::Tone(r) == 0);
    r.best.state = sdk::State::Missing;
    r.required = true;
    CHECK(ToolsModel::StateText(r) == "Not detected" && ToolsModel::Tone(r) == 0);   // never "something to do"
    r.id = "msvc";
    r.best.version = "";
    r.best.getUrl = "https://visualstudio.microsoft.com/visual-cpp-build-tools/";
    CHECK(ToolsModel::StateText(r) == "Missing" && ToolsModel::GetLabel(r) == "Get it" && ToolsModel::Tone(r) == 1);
    r.required = false;
    CHECK(ToolsModel::Tone(r) == 0);   // optional: not a thing to do
    r.best.state = sdk::State::TooOld;
    r.best.version = "14.29.30133";
    CHECK(ToolsModel::StateText(r) == "Too old (14.29.30133)");
    r.best.state = sdk::State::Found;
    r.best.version = "14.40.33807";
    CHECK(ToolsModel::StateText(r) == "Found 14.40.33807" && ToolsModel::GetLabel(r).empty());
    r.best.managedBy = "android-tools";
    CHECK(ToolsModel::StateText(r) == "Managed by the Android tools" && ToolsModel::Tone(r) == 2);
    sdk::TargetResult t;
    t.target = sdk::kWeb;
    t.summary = "Ready.";
    CHECK(ToolsModel::TargetLine(t) == "Web: Ready.");
    // The program's own check on this (Linux) machine answers for every target.
    const sdk::Report rep = CheckDevelopmentTools(dir, sdk::kAllTargets);
    CHECK(rep.perTarget.size() == 4);
    std::error_code ec;
    fs::remove_all(dir, ec);
}

// Stage 7, follow-up 13: an install whose journal is damaged beyond reading. --repair alone says so (exit 13, the file
// named, nothing changed); --repair --set-aside-damaged-journal (and the window's button) sets it aside (kept, renamed),
// checks every file against the record and repairs the wrong ones; a crash at each point of the set-aside is safe.
void TestDamagedJournal() {
    // The command line.
    Options o;
    std::string err;
    CHECK(Parse({"--repair", "--set-aside-damaged-journal", "--dir", "/x"}, o) && o.setAsideJournal && o.action == Action::Repair);
    CHECK(ToArgs(o) == std::vector<std::string>({"--repair", "--dir", "/x", "--set-aside-damaged-journal"}));
    CHECK(!Parse({"--verify", "--set-aside-damaged-journal"}, o, &err) && err.find("only for --repair") != std::string::npos);
    CHECK(!Parse({"--set-aside-damaged-journal"}, o, &err));
    CHECK(UsageText().find("--set-aside-damaged-journal") != std::string::npos);
    CHECK(std::string(ExitCodeText(kExitJournalDamaged)).find("damaged") != std::string::npos);
    OpReport rep;
    rep.outcome = Outcome::RollbackFailed;
    rep.journalDamaged = true;
    CHECK(ExitCodeFor(rep, false) == kExitJournalDamaged);

    const std::vector<std::string> points = {"", "set-aside:begin", "set-aside:marked", "set-aside:moved"};
    for (std::size_t k = 0; k < points.size(); ++k) {
        Machine mc("damaged-journal-" + std::to_string(k));
        const Release r1 = MakeRelease(mc.base / "rel1", "2.900.0");
        const Release r2 = MakeRelease(mc.base / "rel2", "2.901.0", "-new");
        const Source s1 = FolderSource(r1), s2 = FolderSource(r2);
        const fs::path root = mc.Programs() / "OkaySpace";
        CHECK(RunJob(mc, &s1, Job(Action::Install, root)).ok());
        Put(root / "examples/a/mine.txt", "my notes");
        // An update cut off half-way, then its journal damaged.
        mc.env.fault = [](const std::string& point) { return point == "op3:mid" ? Fault::Crash : Fault::None; };
        CHECK(RunJob(mc, &s2, Job(Action::Update, root)).outcome == Outcome::Crashed);
        mc.env.fault = nullptr;
        Put(JournalPath(root), "{\"schema\": 1, \"id\": \"cut");
        const std::string damaged = Get(JournalPath(root));
        // Detect, the window's pages and every action that would touch it.
        auto all = DetectInstalls(mc.env);
        CHECK(all.size() == 1 && all[0].state == InstallState::Pending && all[0].journalDamaged && all[0].journalFile == JournalPath(root));
        Model m;
        Options cli;
        m.Start(cli, &s1, *mc.platform, all, false);
        CHECK(m.page() == Page::Recovery && m.DamagedJournal() == &m.installs()[0]);
        JobResult res = RunJob(mc, &s1, Job(Action::Repair, root));
        CHECK(res.exitCode == kExitJournalDamaged && res.journalDamaged && res.journalFile == JournalPath(root));
        CHECK_MSG(res.message.find("plan.json") != std::string::npos && res.message.find("--set-aside-damaged-journal") != std::string::npos,
                  res.message);
        res = RunJob(mc, nullptr, Job(Action::Verify, root));
        CHECK(res.exitCode == kExitJournalDamaged);
        res = RunJob(mc, &s2, Job(Action::Update, root));
        CHECK(res.exitCode == kExitJournalDamaged && res.journalDamaged);
        JobRequest rec;
        rec.action = Action::Recover;
        rec.recover = RecoverChoice::Undo;
        res = RunJob(mc, &s1, rec);
        CHECK(res.exitCode == kExitJournalDamaged && res.message.find("--set-aside-damaged-journal") != std::string::npos);
        CHECK(Get(JournalPath(root)) == damaged && !FullCheckOwed(root));

        // The window's button queues the set-aside repair.
        std::string why;
        CHECK(m.RequestSetAsideJournal(why) && m.page() == Page::Progress);
        JobRequest j = m.TakeJob();
        CHECK(j.action == Action::Repair && j.setAsideJournal && j.root == root);
        CHECK(m.JobTitle().find("damaged journal") != std::string::npos);
        if (!points[k].empty()) {   // a crash at this point: the folder still says what is left to do
            const std::string pt = points[k];
            mc.env.fault = [pt](const std::string& point) { return point == pt ? Fault::Crash : Fault::None; };
            res = RunJob(mc, &s1, j);
            mc.env.fault = nullptr;
            CHECK_MSG(res.outcome == Outcome::Crashed, pt);
            CHECK(FullCheckOwed(root) == (pt != "set-aside:begin"));
            CHECK(HasPending(root) == (pt != "set-aside:moved"));
            CHECK(Get(root / "examples/a/mine.txt") == "my notes");
            all = DetectInstalls(mc.env);
            CHECK(all.size() == 1 && (all[0].journalDamaged || all[0].fullCheckOwed));
        }
        res = RunJob(mc, &s1, j);
        CHECK_MSG(res.ok(), res.message);
        CHECK(!HasPending(root) && !FullCheckOwed(root));
        CHECK((res.message.find("set aside") != std::string::npos) == (points[k] != "set-aside:moved"));   // (after that crash it was already aside)
        // Every file is the 2.900.0 one again (the record's version), the person's file untouched, the journal kept.
        CHECK(Get(root / "Tools/OkayEngine.exe") == "editor 2.900.0" && Get(root / "OkaySpace.exe") == "launcher 2.900.0");
        CHECK(Get(root / "examples/a/mine.txt") == "my notes");
        CHECK(RunJob(mc, nullptr, Job(Action::Verify, root)).ok());
        int kept = 0;
        std::error_code ec;
        for (fs::directory_iterator it(MetaFolder(root), ec), end; !ec && it != end; it.increment(ec))
            if (it->path().extension() == ".damaged") { ++kept; CHECK(Get(it->path() / "plan.json") == damaged); }
        CHECK(kept == 1);
        all = DetectInstalls(mc.env);
        CHECK(all.size() == 1 && all[0].state == InstallState::Installed && !all[0].fullCheckOwed);
        // The update can now run, and asking to set aside a journal that is not damaged is a plain repair.
        CHECK(RunJob(mc, &s2, Job(Action::Update, root)).ok());
        JobRequest plain = Job(Action::Repair, root);
        plain.setAsideJournal = true;
        res = RunJob(mc, &s2, plain);
        CHECK_MSG(res.ok() && res.setAsideTo.empty(), res.message);
    }
}

void TestExitCodes() {
    OpReport r;
    r.outcome = Outcome::Ok;
    CHECK(ExitCodeFor(r, false) == kExitOk);
    r.outcome = Outcome::RolledBack;
    CHECK(ExitCodeFor(r, false) == kExitRolledBack && ExitCodeFor(r, true) == kExitCancelled);
    r.outcome = Outcome::RollbackFailed;
    CHECK(ExitCodeFor(r, false) == kExitRollbackFailed);
    r.outcome = Outcome::Busy;
    CHECK(ExitCodeFor(r, false) == kExitBusy);
    r.outcome = Outcome::BadPlan;
    r.target.needsElevation = true;
    CHECK(ExitCodeFor(r, false) == kExitElevation);
    r.target.needsElevation = false;
    r.preflight.ok = false;
    CHECK(ExitCodeFor(r, false) == kExitPreflight);
    r.preflight.ok = true;
    r.error = "The manifest is not valid: x";
    CHECK(ExitCodeFor(r, false) == kExitSource);
    r.error = "no install was found in /x";
    CHECK(ExitCodeFor(r, false) == kExitFolder);
}

}  // namespace

int main() {
    g_base = fs::temp_directory_path() / ("okayinstall-app-test-" + RandomTag());
    TestArgs();
    TestContainer();
    TestSource();
    TestJobs();
    TestRightsSpaceBusy();
    TestPauseResumeCancel();
    TestCrashRecovery();
    TestModel();
    TestSdksArgsAndToolsModel();
    TestExitCodes();
    TestDamagedJournal();
    TestLongFolders();
    std::error_code ec;
    fs::remove_all(g_base, ec);
    std::printf("installer_app: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
