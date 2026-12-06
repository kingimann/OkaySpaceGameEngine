// OkayInstaller stage 5 tests (Linux): every provider on a fake registry (installer/windows FakeRegistry), a fake folder tree,
// a fake PATH and fake vswhere JSON; the sdks.json reader; the registry of providers, the report text and JSON, the saved
// targets. Written for this repository.
#include <set>

#include "TestSupport.hpp"
#include "XboxSdkCheck.hpp"
#include "okay/Core/Json.hpp"
#include "okayinstall/sdk/Host.hpp"
#include "okayinstall/sdk/MobileSeam.hpp"
#include "okayinstall/sdk/Providers.hpp"
#include "okayinstall/win/Registry.hpp"

using namespace okayinstall;
using namespace okayinstall::sdk;
using namespace okayinstall::test;

namespace {

/// A folder tree in memory: Add("C:/a/b/c.txt") makes C:/a, C:/a/b and the file. Names compare without case on lookup
/// (FsView::Exists does that), and list() returns names as added.
struct FakeTree {
    std::map<std::string, std::set<std::string>> kids;   // lower-case dir -> names
    std::map<std::string, std::string> files;            // lower-case path -> bytes
    static std::string Low(std::string s) { for (char& c : s) if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a'); return s; }
    void Add(const std::string& path, const std::string& bytes = "") {
        std::string p = path;
        files[Low(p)] = bytes;
        for (;;) {
            const std::size_t cut = p.find_last_of('/');
            if (cut == std::string::npos) break;
            kids[Low(p.substr(0, cut))].insert(p.substr(cut + 1));
            p = p.substr(0, cut);
        }
    }
    void Dir(const std::string& path) { Add(path + "/.keep"); kids[Low(path)].erase(".keep"); }
    void Into(SystemView& v) {
        v.fs.list = [this](const std::string& dir) {
            auto it = kids.find(Low(dir));
            return it == kids.end() ? std::vector<std::string>() : std::vector<std::string>(it->second.begin(), it->second.end());
        };
        v.readFile = [this](const std::string& p) { auto it = files.find(Low(p)); return it == files.end() ? std::string() : it->second; };
        v.fileExists = [this](const std::string& p) { return files.count(Low(p)) > 0; };
    }
};

const std::string kKits = "C:/Program Files (x86)/Windows Kits/10";
const char* kRootsKey = "SOFTWARE\\Microsoft\\Windows Kits\\Installed Roots";

void AddSdkVersion(FakeTree& t, const std::string& root, const std::string& v, bool headers = true, bool libs = true) {
    t.Dir(root + "/Include/" + v);
    if (headers) t.Add(root + "/Include/" + v + "/um/windows.h");
    if (libs) t.Add(root + "/Lib/" + v + "/um/x64/kernel32.lib");
}

std::vector<Sdk> Run(const std::unique_ptr<Provider>& p) { return p->Detect(); }

const Sdk* FindVersion(const std::vector<Sdk>& l, const std::string& v) {
    for (const Sdk& s : l) if (s.version == v) return &s;
    return nullptr;
}

void TestBasics() {
    State s;
    CHECK(ParseState("too-old", s) && s == State::TooOld);
    CHECK(!ParseState("Found", s));
    for (State x : {State::Found, State::Missing, State::TooOld, State::Incompatible}) CHECK(ParseState(StateName(x), s) && s == x);
    CHECK(CompareVersions("10.0.19041.0", "10.0.17763.0") > 0);
    CHECK(CompareVersions("10.0.17763", "10.0.17763.0") == 0);
    CHECK(CompareVersions("14.29.30133", "14.30") < 0);
    CHECK(CompareVersions("14.100", "14.30") > 0);    // numeric, never textual
    CHECK(CompareVersions("13-win32", "13") == 0);
    CHECK(CompareVersions("12.2.0", "13") < 0);
    CHECK(LeadingVersion("\"3.1.56\"\n") == "3.1.56");
    CHECK(LeadingVersion("abc") == "");
    CHECK(LeadingVersion("1..2") == "");
    // The minimum table agrees with the Xbox check it was taken from.
    const std::vector<long> min = okay::xbox::ParseDottedVersion(MinimumOf("windows-sdk"));
    CHECK(min == okay::xbox::MinSdkVersion());
    CHECK(okay::xbox::PlatformToolsetFor(MinimumOf("msvc") + ".0") == "v143");
    CHECK(MinimumOf("gdk").empty() && MinimumOf("nothing").empty());
    unsigned t = 0;
    std::string err;
    CHECK(ParseTargets("Windows, web", t, err) && t == (kWindows | kWeb));
    CHECK(ParseTargets("all", t, err) && t == kAllTargets);
    CHECK(!ParseTargets("ios", t, err) && err.find("ios") != std::string::npos);
    CHECK(!ParseTargets(" , ", t, err));
    CHECK(TargetsText(kXbox | kWindows) == "windows,xbox");
    CHECK(IsOpenableUrl("https://visualstudio.microsoft.com/visual-cpp-build-tools/"));
    CHECK(!IsOpenableUrl("http://example.com/"));
    CHECK(!IsOpenableUrl("file:///C:/Windows/notepad.exe"));
    CHECK(!IsOpenableUrl("https://"));
    CHECK(!IsOpenableUrl("https://a b.com/"));
    CHECK(!IsOpenableUrl("https://user@evil.com/"));
    CHECK(!IsOpenableUrl("javascript:alert(1)"));
    CHECK(CleanPath("\"C:\\Program Files (x86)\\Windows Kits\\10\\\"") == "C:/Program Files (x86)/Windows Kits/10");
    CHECK(CleanPath("C:\\") == "C:/");
    // Every Microsoft page is https; the GDK's too.
    for (const char* f : {"windows-sdk", "msvc", "mingw-w64", "gdk", "emscripten"}) {
        CHECK(IsOpenableUrl(PagesOf(f).get));
        CHECK(IsOpenableUrl(PagesOf(f).licence));
        for (const char* u : {PagesOf(f).get, PagesOf(f).licence}) CHECK(std::string(u).find("github") == std::string::npos);   // rule 19b: vendor sites only
    }
    CHECK(PagesOf("android-sdk").get == nullptr);   // never ours
}

void TestWindowsSdk() {
    // Missing: no registry key, no folder.
    {
        FakeTree t;
        win::FakeRegistry reg;
        SystemView v;
        v.registry = &reg;
        t.Into(v);
        const std::vector<Sdk> l = Run(MakeWindowsSdkProvider(v));
        CHECK(l.size() == 1 && l[0].state == State::Missing && l[0].version.empty());
        CHECK(l[0].note.find("No Windows SDK") != std::string::npos);
        CHECK(l[0].getUrl.find("windows-sdk") != std::string::npos);
    }
    // Several versions from the registry (an EXPAND_SZ root, versions as subkeys): one too old, two found, one incomplete,
    // one listed but removed (broken data), and a junk subkey.
    {
        FakeTree t;
        win::FakeRegistry reg;
        std::string err;
        win::RegValue root;
        root.name = "KitsRoot10";
        root.type = win::RegType::ExpandString;
        root.text = "%ProgramFiles(x86)%\\Windows Kits\\10\\";
        CHECK(reg.Write(win::Hive::LocalMachine, kRootsKey, {root}, err));
        for (const char* ver : {"10.0.16299.0", "10.0.19041.0", "10.0.22621.0", "10.0.22000.0", "10.0.26100.0", "junk"})
            CHECK(reg.Write(win::Hive::LocalMachine, std::string(kRootsKey) + "\\" + ver, {}, err));
        AddSdkVersion(t, kKits, "10.0.16299.0");
        AddSdkVersion(t, kKits, "10.0.19041.0");
        AddSdkVersion(t, kKits, "10.0.22621.0");
        AddSdkVersion(t, kKits, "10.0.22000.0", true, false);   // the 64-bit libraries are missing
        t.Dir(kKits + "/Include/wdf");                             // not a version folder
        SystemView v;
        v.registry = &reg;
        v.env["ProgramFiles(x86)"] = "C:\\Program Files (x86)";
        t.Into(v);
        const std::vector<Sdk> l = Run(MakeWindowsSdkProvider(v));
        CHECK_MSG(l.size() == 5, std::to_string(l.size()));
        const Sdk* old = FindVersion(l, "10.0.16299.0");
        CHECK(old && old->state == State::TooOld && old->note.find("older than 10.0.17763.0") != std::string::npos);
        CHECK(FindVersion(l, "10.0.19041.0") && FindVersion(l, "10.0.19041.0")->state == State::Found);
        CHECK(FindVersion(l, "10.0.22621.0") && FindVersion(l, "10.0.22621.0")->path == kKits);
        const Sdk* half = FindVersion(l, "10.0.22000.0");
        CHECK(half && half->state == State::Incompatible && half->note.find("64-bit libraries") != std::string::npos);
        const Sdk* gone = FindVersion(l, "10.0.26100.0");
        CHECK(gone && gone->state == State::Incompatible && gone->note.find("registry") != std::string::npos);
        const Sdk best = BestOf(l, "windows-sdk", "Windows SDK");
        CHECK(best.version == "10.0.22621.0" && best.state == State::Found);
    }
    // No registry (or a key that is not there) but the default folder: found from the folder alone; the WOW6432Node key also works.
    {
        FakeTree t;
        AddSdkVersion(t, kKits, "10.0.20348.0");
        SystemView v;
        t.Into(v);
        std::vector<Sdk> l = Run(MakeWindowsSdkProvider(v));
        CHECK(l.size() == 1 && l[0].state == State::Found && l[0].version == "10.0.20348.0");
        FakeTree t2;
        AddSdkVersion(t2, "D:/Kits/10", "10.0.18362.0");
        win::FakeRegistry reg;
        std::string err;
        CHECK(reg.Write(win::Hive::LocalMachine, "SOFTWARE\\WOW6432Node\\Microsoft\\Windows Kits\\Installed Roots",
                        {win::Sz("KitsRoot10", "D:\\Kits\\10\\")}, err));
        SystemView v2;
        v2.registry = &reg;
        t2.Into(v2);
        l = Run(MakeWindowsSdkProvider(v2));
        CHECK(l.size() == 1 && l[0].state == State::Found && l[0].path == "D:/Kits/10");
    }
    // Broken registry data: KitsRoot10 is a number, not text -> ignored; only the folder counts.
    {
        FakeTree t;
        win::FakeRegistry reg;
        std::string err;
        CHECK(reg.Write(win::Hive::LocalMachine, kRootsKey, {win::Dword("KitsRoot10", 7)}, err));
        SystemView v;
        v.registry = &reg;
        t.Into(v);
        const std::vector<Sdk> l = Run(MakeWindowsSdkProvider(v));
        CHECK(l.size() == 1 && l[0].state == State::Missing);
    }
}

std::string VswhereJson(const std::vector<std::vector<std::string>>& installs) {
    std::string j = "\xEF\xBB\xBF[\n";
    for (std::size_t i = 0; i < installs.size(); ++i) {
        j += "  {\"instanceId\": \"x" + std::to_string(i) + "\", \"installationPath\": \"" + installs[i][0] +
             "\", \"installationVersion\": \"" + installs[i][1] + "\", \"displayName\": \"" + installs[i][2] +
             "\", \"catalog\": {\"productLine\": \"Dev17\", \"nested\": [1, 2]}}" + (i + 1 < installs.size() ? "," : "") + "\n";
    }
    return j + "]\n";
}

void AddToolset(FakeTree& t, const std::string& vs, const std::string& ver, bool cl = true) {
    if (cl) t.Add(vs + "/VC/Tools/MSVC/" + ver + "/bin/Hostx64/x64/cl.exe");
    else t.Dir(vs + "/VC/Tools/MSVC/" + ver + "/lib");
}

void TestMsvc() {
    // vswhere not there: missing.
    {
        SystemView v;
        FakeTree t;
        t.Into(v);
        const std::vector<Sdk> l = Run(MakeMsvcProvider(v));
        CHECK(l.size() == 1 && l[0].state == State::Missing && l[0].note.find("vswhere") != std::string::npos);
        CHECK(l[0].licenceUrl.find("license-terms") != std::string::npos);
    }
    // vswhere there but its answer is damaged: missing, and the note says so.
    {
        SystemView v;
        v.vswhereFound = true;
        SetVswhereJson(v, "[{\"installationPath\": \"C:\\\\VS\"");
        CHECK(!v.vswhereProblem.empty() && v.vsInstalls.empty());
        const std::vector<Sdk> l = Run(MakeMsvcProvider(v));
        CHECK(l.size() == 1 && l[0].state == State::Missing && l[0].note.find("usable answer") != std::string::npos);
        SetVswhereJson(v, "not json");
        CHECK(!v.vswhereProblem.empty());
        SetVswhereJson(v, "[]");
        CHECK(v.vswhereProblem.empty() && v.vsInstalls.empty());
        CHECK(Run(MakeMsvcProvider(v))[0].note.find("no Visual Studio or Build Tools is installed") != std::string::npos);
    }
    // Three installs: 2022 with two toolsets (newest wins), 2019 (too old), Build Tools without the C++ compiler (incompatible).
    {
        const std::string vs22 = "C:/Program Files/Microsoft Visual Studio/2022/Community";
        const std::string vs19 = "C:/Program Files (x86)/Microsoft Visual Studio/2019/Professional";
        const std::string bt = "C:/Program Files (x86)/Microsoft Visual Studio/2022/BuildTools";
        FakeTree t;
        AddToolset(t, vs22, "14.38.33130");
        AddToolset(t, vs22, "14.44.35207");
        AddToolset(t, vs22, "14.50.1", false);   // a folder without cl.exe does not count
        AddToolset(t, vs19, "14.29.30133");
        t.Dir(bt + "/Common7");
        SystemView v;
        v.vswhereFound = true;
        SetVswhereJson(v, VswhereJson({{"C:\\\\Program Files\\\\Microsoft Visual Studio\\\\2022\\\\Community", "17.10.35013.160", "Visual Studio Community 2022"},
                                       {"C:\\\\Program Files (x86)\\\\Microsoft Visual Studio\\\\2019\\\\Professional", "16.11.34931.43", "Visual Studio Professional 2019"},
                                       {"C:\\\\Program Files (x86)\\\\Microsoft Visual Studio\\\\2022\\\\BuildTools", "17.9.0", "Visual Studio Build Tools 2022"}}));
        CHECK(v.vswhereProblem.empty() && v.vsInstalls.size() == 3);
        t.Into(v);
        const std::vector<Sdk> l = Run(MakeMsvcProvider(v));
        CHECK(l.size() == 3);
        CHECK(l[0].state == State::Found && l[0].version == "14.44.35207" && l[0].path == vs22);
        CHECK(l[0].note.find("Community 2022") != std::string::npos);
        CHECK(l[1].state == State::TooOld && l[1].version == "14.29.30133" && l[1].note.find("2022") != std::string::npos);
        CHECK(l[2].state == State::Incompatible && l[2].note.find("Desktop development with C++") != std::string::npos);
        CHECK(BestOf(l, "msvc", "").version == "14.44.35207");
    }
}

void TestMingw() {
    // Not on PATH.
    {
        SystemView v;
        FakeTree t;
        t.Into(v);
        v.pathEnv = "C:\\Windows\\system32;C:\\Windows";
        const std::vector<Sdk> l = Run(MakeMingwProvider(v));
        CHECK(l.size() == 1 && l[0].state == State::Missing);
    }
    // Found (x86_64, GCC 14.2.0), too old (12.2.0), 32-bit only, a Cygwin g++, a g++ with no lib/gcc, duplicate PATH entries.
    {
        FakeTree t;
        t.Add("C:/msys64/ucrt64/bin/g++.exe");
        t.Dir("C:/msys64/ucrt64/lib/gcc/x86_64-w64-mingw32/14.2.0");
        t.Add("C:/old/mingw64/bin/x86_64-w64-mingw32-g++.exe");
        t.Dir("C:/old/mingw64/lib/gcc/x86_64-w64-mingw32/12.2.0");
        t.Add("C:/mingw32/bin/g++.exe");
        t.Dir("C:/mingw32/lib/gcc/i686-w64-mingw32/13.1.0");
        t.Add("C:/cygwin64/bin/g++.exe");
        t.Dir("C:/cygwin64/lib/gcc/x86_64-pc-cygwin/11.4.0");
        t.Add("C:/tools/bin/g++.exe");
        SystemView v;
        t.Into(v);
        v.pathEnv = "\"C:\\msys64\\ucrt64\\bin\";C:\\old\\mingw64\\bin\\;C:\\mingw32\\bin;;C:\\cygwin64\\bin;C:\\tools\\bin;c:\\MSYS64\\ucrt64\\bin";
        const std::vector<Sdk> l = Run(MakeMingwProvider(v));
        CHECK_MSG(l.size() == 5, std::to_string(l.size()));
        if (l.size() == 5) {
            CHECK(l[0].state == State::Found && l[0].version == "14.2.0" && l[0].path == "C:/msys64/ucrt64/bin");
            CHECK(l[1].state == State::TooOld && l[1].version == "12.2.0");
            CHECK(l[2].state == State::Incompatible && l[2].note.find("32-bit") != std::string::npos);
            CHECK(l[3].state == State::Incompatible && l[3].note.find("x86_64-pc-cygwin") != std::string::npos);
            CHECK(l[4].state == State::Incompatible && l[4].note.find("no lib/gcc") != std::string::npos);
        }
    }
    // The Linux cross compiler's layout (13-win32): read as 13, found.
    {
        FakeTree t;
        t.Add("/usr/bin/x86_64-w64-mingw32-g++");
        t.Dir("/usr/lib/gcc/x86_64-w64-mingw32/13-win32");
        t.Dir("/usr/lib/gcc/x86_64-w64-mingw32/13-posix");
        SystemView v;
        t.Into(v);
        v.pathSep = ':';
        v.pathEnv = "/usr/local/bin:/usr/bin";
        const std::vector<Sdk> l = Run(MakeMingwProvider(v));
        CHECK(l.size() == 1 && l[0].state == State::Found && l[0].version == "13");
    }
}

void TestGdkAndEmscripten() {
    {
        SystemView v;
        FakeTree t;
        t.Into(v);
        std::vector<Sdk> l = Run(MakeGdkProvider(v));
        CHECK(l.size() == 1 && l[0].state == State::Missing && l[0].note.find("Nothing to do") != std::string::npos);
        t.Dir("C:/Program Files (x86)/Microsoft GDK/240603/GRDK");
        t.Dir("C:/Program Files (x86)/Microsoft GDK/241000/GRDK");
        t.Dir("C:/Program Files (x86)/Microsoft GDK/Tools");          // not an edition
        t.Dir("C:/Program Files (x86)/Microsoft GDK/230300/Docs");    // no GRDK: not counted
        l = Run(MakeGdkProvider(v));
        CHECK(l.size() == 2);
        for (const Sdk& s : l) CHECK(s.state == State::Found || s.state == State::Missing);   // never TooOld / Incompatible
        CHECK(BestOf(l, "gdk", "").version == "241000");
        CHECK(l[0].note.find("owner's approval") != std::string::npos);
        CHECK(l[0].getUrl == "https://learn.microsoft.com/gaming/gdk/");
        // %GameDK% elsewhere.
        SystemView v2;
        FakeTree t2;
        t2.Dir("E:/GDK/250400/GRDK");
        t2.Into(v2);
        v2.env["GameDK"] = "E:\\GDK\\";
        l = Run(MakeGdkProvider(v2));
        CHECK(l.size() == 1 && l[0].version == "250400" && l[0].path == "E:/GDK/250400");
    }
    {
        SystemView v;
        FakeTree t;
        t.Into(v);
        std::vector<Sdk> l = Run(MakeEmscriptenProvider(v));
        CHECK(l.size() == 1 && l[0].state == State::Missing);
        v.env["EMSDK"] = "C:\\emsdk";
        l = Run(MakeEmscriptenProvider(v));   // EMSDK set, but nothing installed in it
        CHECK(l.size() == 1 && l[0].state == State::Incompatible && l[0].note.find("emsdk install") != std::string::npos);
        t.Add("C:/emsdk/upstream/emscripten/emcc.bat");
        t.Add("C:/emsdk/upstream/emscripten/emscripten-version.txt", "\"3.1.64\"\n");
        v.pathEnv = "C:\\emsdk\\upstream\\emscripten;C:\\Windows";
        l = Run(MakeEmscriptenProvider(v));
        CHECK(l.size() == 1 && l[0].state == State::Found && l[0].version == "3.1.64");
    }
}

std::string Seam(const std::string& sdks, int version = 1) {
    return "{\"format\": \"okayspace-sdks\", \"version\": " + std::to_string(version) + ", \"writer\": \"test\", \"extra\": {\"x\": 1}, \"sdks\": [" + sdks + "]}";
}

void TestSeam() {
    // Good: two entries, unknown fields ignored, a non-https address dropped.
    SeamRead r = ReadSdksJson(Seam("{\"id\": \"android-sdk\", \"name\": \"Android SDK\", \"version\": \"34.0.0\", \"path\": \"C:/Android/Sdk\", "
                                   "\"state\": \"found\", \"getUrl\": \"https://developer.android.com/studio\", \"licenceUrl\": \"file:///x\", \"future\": true},"
                                   "{\"id\": \"android-ndk\", \"state\": \"too-old\", \"version\": \"21.4\", \"note\": \"Update the NDK in the Android tools.\"}"),
                              true);
    CHECK(r.kind == SeamRead::Kind::Good && r.sdks.size() == 2);
    if (r.sdks.size() == 2) {
        CHECK(r.sdks[0].state == State::Found && r.sdks[0].path == "C:/Android/Sdk" && r.sdks[0].getUrl == "https://developer.android.com/studio");
        CHECK(r.sdks[0].licenceUrl.empty());
        CHECK(r.sdks[1].name == "android-ndk" && r.sdks[1].state == State::TooOld);
    }
    std::vector<Sdk> rows = SeamSdks(r);
    CHECK(rows.size() == 2 && rows[0].managedBy.empty());
    // Good but empty list.
    rows = SeamSdks(ReadSdksJson(Seam(""), true));
    CHECK(rows.size() == 1 && rows[0].state == State::Missing && rows[0].managedBy.empty());
    // No file.
    r = ReadSdksJson("", false);
    CHECK(r.kind == SeamRead::Kind::NoFile);
    rows = SeamSdks(r);
    CHECK(rows.size() == 1 && rows[0].managedBy == kManagedByAndroidTools && rows[0].note.find("not written") != std::string::npos);
    // Unknown version -> managed by the Android tools (not "damaged").
    r = ReadSdksJson(Seam("{\"whatever\": 1}", 2), true);
    CHECK(r.kind == SeamRead::Kind::UnknownVersion && r.version == 2);
    rows = SeamSdks(r);
    CHECK(rows.size() == 1 && rows[0].managedBy == kManagedByAndroidTools && rows[0].note.find("version 2") != std::string::npos);
    // Damaged in many ways.
    const std::vector<std::string> bad = {
        "",                                   // empty file
        "{\"format\": \"okayspace-sdks\"",    // cut off
        "[1, 2]",
        "{\"format\": \"other\", \"version\": 1, \"sdks\": []}",
        "{\"format\": \"okayspace-sdks\", \"version\": \"1\", \"sdks\": []}",
        "{\"format\": \"okayspace-sdks\", \"version\": 1.5, \"sdks\": []}",
        "{\"format\": \"okayspace-sdks\", \"version\": 1}",
        "{\"format\": \"okayspace-sdks\", \"version\": 1, \"sdks\": {}}",
        Seam("3"),
        Seam("{\"state\": \"found\"}"),
        Seam("{\"id\": \"Android SDK\", \"state\": \"found\"}"),
        Seam("{\"id\": \"android-sdk\", \"state\": \"ok\"}"),
        Seam("{\"id\": \"android-sdk\", \"state\": \"found\", \"path\": 5}"),
        std::string(70000, ' '),
    };
    for (std::size_t i = 0; i < bad.size(); ++i) {
        r = ReadSdksJson(bad[i], true);
        CHECK_MSG(r.kind == SeamRead::Kind::Damaged && !r.problem.empty(), "bad case " + std::to_string(i));
        rows = SeamSdks(r);
        CHECK(rows.size() == 1 && rows[0].managedBy == kManagedByAndroidTools && rows[0].note.find("could not be read") != std::string::npos);
    }
    std::string many;
    for (int i = 0; i < 65; ++i) many += std::string(i ? "," : "") + "{\"id\": \"a" + std::to_string(i) + "\", \"state\": \"found\"}";
    CHECK(ReadSdksJson(Seam(many), true).kind == SeamRead::Kind::Damaged);
    // Through the provider: the file is <user data>/OkaySpace/sdks.json and nowhere else.
    SystemView v;
    FakeTree t;
    t.Into(v);
    v.userData = "C:/Users/p/AppData/Local";
    CHECK(SdksJsonPath(v.userData) == "C:/Users/p/AppData/Local/OkaySpace/sdks.json");
    CHECK(Run(MakeAndroidSeamProvider(v))[0].managedBy == kManagedByAndroidTools);
    t.Add(SdksJsonPath(v.userData), Seam("{\"id\": \"android-sdk\", \"state\": \"missing\"}"));
    rows = Run(MakeAndroidSeamProvider(v));
    CHECK(rows.size() == 1 && rows[0].state == State::Missing && rows[0].managedBy.empty());
}

// A provider that counts its runs (each provider must run once per check, however many targets use it).
struct CountingProvider : Provider {
    mutable int runs = 0;
    std::vector<Sdk> out;
    std::vector<Sdk> Detect() const override { ++runs; return out; }
};

void TestRegistryAndReport() {
    // A whole PC: Windows SDK 10.0.22621.0, VS 2022 with MSVC 14.40, no MinGW, no Emscripten, the GDK, no sdks.json.
    FakeTree t;
    AddSdkVersion(t, kKits, "10.0.22621.0");
    const std::string vs = "C:/Program Files/Microsoft Visual Studio/2022/Community";
    AddToolset(t, vs, "14.40.33807");
    t.Dir("C:/Program Files (x86)/Microsoft GDK/241000/GRDK");
    SystemView v;
    t.Into(v);
    v.vswhereFound = true;
    SetVswhereJson(v, VswhereJson({{"C:\\\\Program Files\\\\Microsoft Visual Studio\\\\2022\\\\Community", "17.10.1", "Visual Studio Community 2022"}}));
    v.userData = "C:/Users/p/AppData/Local";
    const ProviderRegistry reg = MakeStandardRegistry(v);
    CHECK(reg.entries().size() == 6);

    Report rep = reg.Check(kAllTargets);
    CHECK(rep.perTarget.size() == 4);
    const TargetResult& win = rep.perTarget[0];
    CHECK(win.target == kWindows && win.ready && win.summary == "Ready.");   // nothing is required for Windows
    CHECK(win.rows.size() == 3);
    const TargetResult& web = rep.perTarget[1];
    CHECK(web.target == kWeb && !web.ready && web.summary == "1 thing to do.");
    CHECK(web.rows.size() == 1 && web.rows[0].best.state == State::Missing && web.rows[0].todo.find("Get it") != std::string::npos);
    const TargetResult& xb = rep.perTarget[2];
    CHECK(xb.target == kXbox && xb.ready && xb.rows.size() == 3);
    const TargetResult& an = rep.perTarget[3];
    CHECK(an.target == kAndroid && an.managed && !an.ready && an.summary == "Managed by the Android tools.");

    // Only the chosen targets are shown.
    rep = reg.Check(kWeb | kAndroid);
    CHECK(rep.perTarget.size() == 2 && rep.perTarget[0].target == kWeb && rep.perTarget[1].target == kAndroid);
    CHECK(reg.Check(0).perTarget.empty());

    // Text: the beginner lines, and details with every copy.
    rep = reg.Check(kWindows | kXbox);
    const std::string text = ReportText(rep, false);
    CHECK(text.find("Development tools for: Windows, Xbox (Developer Mode)") == 0);
    CHECK(text.find("Windows: Ready.") != std::string::npos);
    CHECK(text.find("Microsoft GDK") != std::string::npos && text.find("Detected 241000") != std::string::npos);
    CHECK(text.find("Official page: https://learn.microsoft.com/gaming/gdk/") != std::string::npos);
    CHECK(text.find("Found 241000") == std::string::npos);   // the GDK is never "found", only detected
    CHECK(text.find("MinGW-w64 GCC") != std::string::npos && text.find("Get it: https://www.mingw-w64.org/downloads/") != std::string::npos);
    CHECK(text.find("never downloads") != std::string::npos);
    CHECK(text.find("Oldest version accepted") == std::string::npos);
    const std::string det = ReportText(rep, true);
    CHECK(det.find("Oldest version accepted: 10.0.17763.0") != std::string::npos && det.find(kKits) != std::string::npos);
    CHECK(det.find("- Detected 241000") != std::string::npos && det.find("Oldest version accepted: any") == std::string::npos);

    // JSON: valid, and holds what the text holds.
    const std::string js = ReportJson(reg.Check(kAllTargets));
    okay::json::Value root;
    std::string err;
    CHECK_MSG(okay::json::Parse(js, root, &err), err);
    const okay::json::Value* ts = root.Get("targets");
    CHECK(root.Get("format") && root.Get("format")->string == "okayinstaller-sdks-report");
    CHECK(ts && ts->IsArray() && ts->array.size() == 4);
    if (ts && ts->array.size() == 4) {
        const okay::json::Value& w = ts->array[0];
        CHECK(w.Get("target")->string == "windows" && w.Get("ready")->boolean);
        const okay::json::Value* rows = w.Get("rows");
        CHECK(rows && rows->array.size() == 3);
        CHECK(rows->array[0].Get("id")->string == "msvc" && rows->array[0].Get("state")->string == "found" &&
              rows->array[0].Get("version")->string == "14.40.33807" && rows->array[0].Get("minimum")->string == "14.30");
        CHECK(ts->array[3].Get("managed")->boolean && ts->array[3].Get("rows")->array[0].Get("managedBy")->string == "android-tools");
    }

    // Each provider runs once, however many targets use it; an empty answer is a Missing row; rows group by id.
    ProviderRegistry r2;
    auto* c = new CountingProvider();
    Sdk a; a.id = "x-a"; a.name = "A"; a.state = State::Found; a.version = "1.0";
    Sdk a2 = a; a2.version = "2.0"; a2.state = State::TooOld;
    Sdk b; b.id = "x-b"; b.name = "B"; b.state = State::Incompatible;
    c->out = {a, b, a2};
    r2.Add("x", "X", std::unique_ptr<Provider>(c), {{kWindows, true, "w"}, {kWeb, false, "b"}});
    auto* e = new CountingProvider();
    r2.Add("empty", "Empty", std::unique_ptr<Provider>(e), {{kWeb, true, "e"}});
    rep = r2.Check(kWindows | kWeb);
    CHECK(c->runs == 1 && e->runs == 1);
    CHECK(rep.perTarget[0].rows.size() == 2 && rep.perTarget[0].rows[0].copies.size() == 2);
    CHECK(rep.perTarget[0].rows[0].best.version == "1.0");   // Found beats a newer TooOld
    CHECK(!rep.perTarget[0].ready && rep.perTarget[0].summary == "1 thing to do.");
    CHECK(rep.perTarget[1].rows.size() == 3 && rep.perTarget[1].rows[2].id == "empty" && rep.perTarget[1].rows[2].best.state == State::Missing);
    CHECK(rep.perTarget[1].summary == "1 thing to do.");
}

void TestTargetsFile() {
    unsigned t = 0;
    CHECK(ParseTargetsFile(WriteTargetsFile(kWeb | kAndroid), t) && t == (kWeb | kAndroid));
    CHECK(ParseTargetsFile(WriteTargetsFile(0), t) && t == 0);
    CHECK(!ParseTargetsFile("{\"format\": \"okayinstaller-dev-targets\", \"version\": 2, \"targets\": []}", t));
    CHECK(!ParseTargetsFile("{\"format\": \"okayinstaller-dev-targets\", \"version\": 1, \"targets\": [\"ios\"]}", t));
    CHECK(!ParseTargetsFile("garbage", t));
    const fs::path dir = fs::temp_directory_path() / ("okayinstall-sdk-" + RandomTag());
    CHECK(LoadTargets(dir) == kDefaultTargets);
    std::string err;
    CHECK_MSG(SaveTargets(dir, kXbox | kWindows, err), err);
    CHECK(LoadTargets(dir) == (kXbox | kWindows));
    Put(TargetsFilePath(dir), "{broken");
    CHECK(LoadTargets(dir) == kDefaultTargets);
    std::error_code ec;
    fs::remove_all(dir, ec);
    // The host view off Windows: no registry, no vswhere; the providers still answer.
    const std::unique_ptr<HostView> h = MakeHostView(dir);
    CHECK(h && h->view.registry == nullptr && !h->view.vswhereFound && h->view.pathSep == ':');
    const Report rep = MakeStandardRegistry(h->view).Check(kAllTargets);
    CHECK(rep.perTarget.size() == 4 && rep.perTarget[3].managed);
    std::string why;
    CHECK(!OpenInBrowser("file:///etc/passwd", why) && !why.empty());
}

}  // namespace

int main() {
    TestBasics();
    TestWindowsSdk();
    TestMsvc();
    TestMingw();
    TestGdkAndEmscripten();
    TestSeam();
    TestRegistryAndReport();
    TestTargetsFile();
    std::printf("installer_sdk: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
