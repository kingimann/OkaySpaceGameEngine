// `okayscript migrate` (okayscript/src/Migrate.cpp): the rules file, each step on its own, and the command on made-up
// projects in a temporary folder: the dry run writes nothing, --apply makes a backup that holds the old files, a second
// run finds nothing (idempotent), files it does not understand are refused and nothing is written, "\r\n" and a BOM
// stay. The step results were worked out by hand from the script's description of each step; the script itself is
// compared with the command on many more inputs by tests/scripts/test_okayscript_migrate_cmd.py.
#include "TestKit.hpp"
#include "okayscript/Migrate.hpp"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <random>

namespace fs = std::filesystem;
using namespace okayscript::migrate;

namespace {
std::string Read(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}
void Write(const fs::path& p, const std::string& text) {
    fs::create_directories(p.parent_path());
    std::ofstream f(p, std::ios::binary);
    f << text;
}
int Command(std::vector<std::string> args, std::string* out = nullptr) {
    std::string o, e;
    int code = RunCommand(args, o, e);
    if (out) *out = o + e;
    return code;
}
std::size_t CountFiles(const fs::path& dir) {
    std::size_t n = 0;
    std::error_code ec;
    if (!fs::exists(dir, ec)) return 0;
    for (auto& e : fs::recursive_directory_iterator(dir)) n += e.is_regular_file() ? 1 : 0;
    return n;
}
}  // namespace

int main() {
    TEST("the built-in rules are read");
    const Rules& r = BuiltInRules();
    CHECK_EQ(r.Pair("types", "i32"), std::string("int"));
    CHECK_EQ(r.Pair("types", "str"), std::string("string_view"));
    CHECK_EQ(r.Pair("wrapping", "Mul"), std::string("*%"));
    CHECK_EQ(r.Pair("refused", "modules"), std::string("OS2102"));
    CHECK(r.Get("library_modules").words.size() >= 20);
    CHECK_EQ(r.Get("keep").lines.size(), (std::size_t)1);
    {
        Rules bad;
        std::string err;
        CHECK(!ParseRules("i32 = int\n", bad, err));   // a rule before a section
        CHECK(!err.empty());
    }

    TEST("step 1: type names in code, comments and holes; strings and other words stay");
    CHECK_EQ(Types("i32 x = 5"), std::string("int x = 5"));
    CHECK_EQ(Types("List<u8> b"), std::string("List<unsigned char> b"));
    CHECK_EQ(Types("str s = \"i32 stays in a string\""), std::string("string_view s = \"i32 stays in a string\""));
    CHECK_EQ(Types("// an i32 that wraps; the str word stays"), std::string("// an int that wraps; the str word stays"));
    CHECK_EQ(Types("print($\"{x as i64} and i64\")"), std::string("print($\"{x as long} and i64\")"));
    CHECK_EQ(Types("s.Append($\"{{\\\"id\\\":{i as u64}\")"), std::string("s.Append($\"{{\\\"id\\\":{i as unsigned long}\")"));
    CHECK_EQ(Types("mystr i32x stringly"), std::string("mystr i32x stringly"));
    CHECK_EQ(Prose("expected f64, found i32 in `str s`"), std::string("expected double, found int in `string_view s`"));

    TEST("step 2: declarations");
    CHECK_EQ(Declarations("module m\nlong Add(long a, long b) { return a + b }\n"),
             std::string("module m\nfunction Add(long a, long b) -> long { return a + b }\n"));
    CHECK_EQ(Declarations("module m\nstruct P {\n    void Init(ref this, long h) { }\n    void Cleanup(ref this) { }\n}\n"),
             std::string("module m\nstruct P {\n    constructor(long h) { }\n    destructor() { }\n}\n"));
    CHECK_EQ(Declarations("class P {\n    public P(int h) { }\n}\nupdate(dt) {\n}\n"),
             std::string("class P {\n    public constructor(int h) { }\n}\nfunction update(dt) {\n}\n"));
    CHECK_EQ(Declarations("foreach (x in xs) { }\n"), std::string("foreach (x in xs) { }\n"));

    TEST("steps 3 to 5: modules, wrapping, maths");
    CHECK_EQ(Modules("import std.math\n// std::vector and GLSL.std.450 stay\n", FileKind::Code),
             std::string("import okay.math\n// std::vector and GLSL.std.450 stay\n"));
    CHECK_EQ(Modules("// OS2102\nimport std.math\n", FileKind::Code), std::string("// OS2102\nimport std.math\n"));
    CHECK_EQ(Wrapping("h = math.WrappingMul(h, k)\n"), std::string("h *%= k\n"));
    CHECK_EQ(Wrapping("v = math.WrappingAdd(math.WrappingMul(a, 3), b + 1) + 2\n"), std::string("v = ((a *% 3) +% (b + 1)) + 2\n"));
    CHECK_EQ(Maths("float h = math.SinF32(0.5)\nfloat u = math.PI_F32 * r\n"),
             std::string("float h = math.Sin<float>(0.5)\nfloat u = (math.PI as float) * r\n"));
    {
        std::vector<std::string> notes;
        CHECK_EQ(Maths("module m\nfunction Min(float a, float b) -> float { return if (a < b) a else b }\n", &notes),
                 std::string("module m\nfunction Min(float a, float b) -> float { return if (a < b) a else b }\n"));
        CHECK_EQ(notes.size(), (std::size_t)1);
    }

    TEST("steps 7 and 8: appends and loops");
    CHECK_EQ(TextTools("    line.Append(\"frame \")\n    line.AppendU64(i)\n    line.PushByte(10)\n"),
             std::string("    line.Append($\"frame {i}\\n\")\n"));
    CHECK_EQ(TextTools("l.Push(1)\nl.Push(2)\n"), std::string("l.Push(1)\nl.Push(2)\n"));
    CHECK_EQ(Loops("List<Unit> units = List<Unit>()\nfor (unsigned long i = 0; i < units.Length(); i++) {\n    total += units[i].hp\n}\n"),
             std::string("List<Unit> units = List<Unit>()\nforeach (unit in units) {\n    total += unit.hp\n}\n"));
    CHECK_EQ(Loops("for (int i = 0; i < 8; i++) {\n    i += 1\n}\n"), std::string("for (int i = 0; i < 8; i++) {\n    i += 1\n}\n"));

    TEST("a whole file: the passes repeat until nothing changes; loops only in module files");
    {
        const std::string old = "module m\nf32 Clamp1(f32 v) {\n    if (v < -1.0) { return -1.0 }\n    if (v > 1.0) { return 1.0 }\n"
                                "    return v\n}\nf32 F(f32 x) { return Clamp1(x) }\n";
        Converted c = Convert(old, FileKind::Code);
        CHECK_EQ(c.text, std::string("module m\nimport okay.math\nfunction F(float x) -> float { return math.Clamp(x, -1.0, 1.0) }\n"));
        CHECK(c.steps & kMaths);
        CHECK(c.steps & kDeclarations);
        CHECK_EQ(Convert(c.text, FileKind::Code).text, c.text);
        const std::string script = "for (int i = 0; i < 8; i++) {\n    print(i)\n}\n";
        CHECK_EQ(Convert(script, FileKind::Code).text, script);   // the script VM has no ranges
        Options native;
        native.native = true;
        CHECK_EQ(Convert(script, FileKind::Code, native).text, std::string("for i in 0..8 {\n    print(i)\n}\n"));
        CHECK_EQ(Convert("// okayscript-migrate: keep\ni32 x = 1\n", FileKind::Code).text, std::string("// okayscript-migrate: keep\ni32 x = 1\n"));
    }
    CHECK_EQ(Scene("script \"okayscript\" \"var n = 1\nvoid on_start() { Okay.log(\\\"hi\\\") }\"\n", true, true),
             std::string("script \"okayscript\" \"var n = 1\nfunction on_start() { Okay.log(\\\"hi\\\") }\"\n"));

    // ---- a project in a temporary folder
    std::mt19937_64 rng((unsigned long long)std::chrono::steady_clock::now().time_since_epoch().count());
    const fs::path tmp = fs::temp_directory_path() / ("okmig-test-" + std::to_string(rng()));
    fs::create_directories(tmp);
    const fs::path proj = tmp / "proj";
    const std::string player = "i32 jumps = 0\nvoid on_start() {\n    print(jumps)\n}\nupdate(dt) {\n    jumps = jumps + 1\n}\n";
    const std::string stats = "module stats\nimport std.math\ni64 Add(i64 a, i64 b) { return math.WrappingAdd(a, b) }\n";
    const std::string current = "int x = 1\nprint(x)\n";
    const std::string scene = "okayscene 3\ngameobject 0 \"A\"\n  script \"okayscript\" \"str name = \\\"a\\\"\nvoid on_start() { }\n\" \"\" 0\nend\n";
    const std::string png = std::string("\x89PNG\r\n\x1a\n\0\0", 10);
    Write(proj / "Assets/Scripts/player.okay", player);
    Write(proj / "Tools/stats.okay", stats);
    Write(proj / "Assets/Scripts/current.okay", current);
    Write(proj / "Assets/Scenes/level.okayscene", scene);
    Write(proj / "Assets/hero.png", png);                       // not OkayScript: not looked at
    Write(proj / ".hidden/old.okay", player);                   // a hidden folder: not looked at

    TEST("the dry run lists the files and writes nothing");
    {
        ProjectResult s = ScanProject(proj.string());
        CHECK(s.error.empty());
        CHECK_EQ(s.scanned, (std::size_t)4);
        CHECK_EQ(s.changes, (std::size_t)3);
        CHECK_EQ(s.refused, (std::size_t)0);
        std::string out;
        CHECK_EQ(Command({proj.string()}, &out), 0);
        CHECK(out.find("a dry run") != std::string::npos);
        CHECK_EQ(Command({proj.string(), "--check"}), 1);
        CHECK_EQ(Read(proj / "Assets/Scripts/player.okay"), player);
        CHECK(!fs::exists(proj / ".okayscript-backup"));
    }

    TEST("--apply: a backup of the old files, then the upgrade; a second run changes nothing");
    {
        std::string out;
        CHECK_EQ(Command({proj.string(), "--apply"}, &out), 0);
        CHECK(out.find("Upgraded 3 file(s)") != std::string::npos);
        CHECK_EQ(Read(proj / "Assets/Scripts/player.okay"),
                 std::string("int jumps = 0\nfunction on_start() {\n    print(jumps)\n}\nfunction update(dt) {\n    jumps = jumps + 1\n}\n"));
        CHECK_EQ(Read(proj / "Tools/stats.okay"),
                 std::string("module stats\nimport okay.math\nfunction Add(long a, long b) -> long { return a +% b }\n"));
        CHECK_EQ(Read(proj / "Assets/Scenes/level.okayscene"),
                 std::string("okayscene 3\ngameobject 0 \"A\"\n  script \"okayscript\" \"string_view name = \\\"a\\\"\nfunction on_start() { }\n\" \"\" 0\nend\n"));
        CHECK_EQ(Read(proj / "Assets/Scripts/current.okay"), current);
        CHECK_EQ(Read(proj / ".hidden/old.okay"), player);
        CHECK_EQ(Read(proj / "Assets/hero.png"), png);
        std::vector<fs::path> backups;
        for (auto& e : fs::directory_iterator(proj / ".okayscript-backup")) backups.push_back(e.path());
        CHECK_EQ(backups.size(), (std::size_t)1);
        if (!backups.empty()) {
            CHECK_EQ(Read(backups[0] / "Assets/Scripts/player.okay"), player);
            CHECK_EQ(Read(backups[0] / "Tools/stats.okay"), stats);
            CHECK_EQ(Read(backups[0] / "Assets/Scenes/level.okayscene"), scene);
            CHECK(!fs::exists(backups[0] / "Assets/Scripts/current.okay"));   // only the files that changed
            CHECK(Read(backups[0] / "MIGRATE.txt").find("Tools/stats.okay") != std::string::npos);
        }
        ProjectResult again = ScanProject(proj.string());
        CHECK_EQ(again.changes, (std::size_t)0);
        CHECK_EQ(Command({proj.string(), "--check"}), 0);
        CHECK_EQ(Command({proj.string(), "--apply"}, &out), 0);
        CHECK(out.find("Nothing to upgrade") != std::string::npos);
        std::size_t n = 0;
        for (auto& e : fs::directory_iterator(proj / ".okayscript-backup")) n += e.is_directory() ? 1 : 0;
        CHECK_EQ(n, (std::size_t)1);   // no second backup
    }

    TEST("files it does not understand are refused, and then nothing is written");
    {
        const fs::path p2 = tmp / "refuse";
        Write(p2 / "good.okay", "i32 y = 2\n");
        Write(p2 / "open.okay", "i32 x = 1\nstr s = \"never closed\n");
        Write(p2 / "bytes.okay", std::string("i32 x\n\xff\xfe\n"));
        Write(p2 / "mixed.okay", "i32 a = 1\r\ni32 b = 2\n");
        Write(p2 / "brace.okay", "void F() {\n");
        Write(p2 / "noheader.okayscene", "gameobject 0 \"A\"\n  script \"okayscript\" \"i32 x = 1\" \"\" 0\nend\n");
        Write(p2 / "openscript.okayscene", "okayscene 3\n  script \"okayscript\" \"i32 x = 1\n");
        ProjectResult s = ScanProject(p2.string());
        CHECK_EQ(s.refused, (std::size_t)6);
        CHECK_EQ(s.changes, (std::size_t)1);
        ApplyResult a = ApplyProject(s);
        CHECK(!a.ok);
        CHECK(!a.error.empty());
        CHECK_EQ(Read(p2 / "good.okay"), std::string("i32 y = 2\n"));
        CHECK(!fs::exists(p2 / ".okayscript-backup"));
        std::string out;
        CHECK_EQ(Command({p2.string(), "--apply"}, &out), 3);
        CHECK(out.find("REFUSED") != std::string::npos);
        CHECK_EQ(Read(p2 / "good.okay"), std::string("i32 y = 2\n"));
        // --skip-refused upgrades the others and leaves the refused ones
        CHECK_EQ(Command({p2.string(), "--apply", "--skip-refused"}), 3);
        CHECK_EQ(Read(p2 / "good.okay"), std::string("int y = 2\n"));
        CHECK_EQ(Read(p2 / "open.okay"), std::string("i32 x = 1\nstr s = \"never closed\n"));
    }

    TEST("an upgrade the script parser would not read is refused");
    {
        // the old form is upgraded, but the file holds another old form no rule knows: OS2101 after the upgrade
        const fs::path p3 = tmp / "parse";
        Write(p3 / "a.okay", "i32 x = 1\nint F(int a) -> int { return a }\n");
        ProjectResult s = ScanProject(p3.string());
        CHECK_EQ(s.refused, (std::size_t)1);
        CHECK(s.files.size() == 1 && s.files[0].reason.find("OS2101") != std::string::npos);
        CHECK_EQ(Read(p3 / "a.okay"), std::string("i32 x = 1\nint F(int a) -> int { return a }\n"));
    }

    TEST("\\r\\n files keep their line ends; a BOM stays");
    {
        const fs::path p4 = tmp / "ends";
        Write(p4 / "w.okay", "i32 a = 1\r\nvoid on_start() {\r\n    print(a)\r\n}\r\n");
        Write(p4 / "b.okay", "\xEF\xBB\xBFi32 a = 1\n");
        CHECK_EQ(Command({p4.string(), "--apply"}), 0);
        CHECK_EQ(Read(p4 / "w.okay"), std::string("int a = 1\r\nfunction on_start() {\r\n    print(a)\r\n}\r\n"));
        CHECK_EQ(Read(p4 / "b.okay"), std::string("\xEF\xBB\xBFint a = 1\n"));
    }

    TEST("a file changed between the scan and --apply: nothing is written");
    {
        const fs::path p5 = tmp / "race";
        Write(p5 / "a.okay", "i32 a = 1\n");
        Write(p5 / "b.okay", "i32 b = 1\n");
        ProjectResult s = ScanProject(p5.string());
        Write(p5 / "b.okay", "i32 b = 2\n");
        ApplyResult a = ApplyProject(s);
        CHECK(!a.ok);
        CHECK_EQ(Read(p5 / "a.okay"), std::string("i32 a = 1\n"));
    }

    TEST("--backup puts the backup where it is asked; usage errors");
    {
        const fs::path p6 = tmp / "elsewhere";
        Write(p6 / "a.okay", "i32 a = 1\n");
        CHECK_EQ(Command({p6.string(), "--apply", "--backup", (tmp / "bk").string()}), 0);
        CHECK_EQ(Read(tmp / "bk" / "a.okay"), std::string("i32 a = 1\n"));
        CHECK_EQ(CountFiles(tmp / "bk"), (std::size_t)2);   // the file and MIGRATE.txt
        CHECK_EQ(Command({}), 64);
        CHECK_EQ(Command({p6.string(), "--bogus"}), 64);
        CHECK_EQ(Command({(tmp / "no-such-folder").string()}), 66);
        std::string rules;
        CHECK_EQ(Command({"--rules"}, &rules), 0);
        CHECK(rules.find("i32 = int") != std::string::npos);
    }

    TEST("step 9: where the visibility word goes, and the compiler's list");
    {
        auto put = [](std::string t, int line, int col, const std::string& w) {
            PutVisibility(t, line, col, w);
            return t;
        };
        CHECK_EQ(put("struct P {\n    long x\n}\n", 2, 5, "public"), std::string("struct P {\n    public long x\n}\n"));
        CHECK_EQ(put("    @json(skip) long x", 1, 17, "public"), std::string("    @json(skip) public long x"));
        CHECK_EQ(put("    internal long x", 1, 5, "public"), std::string("    public long x"));
        CHECK_EQ(put("    private\tlong x", 1, 5, "internal"), std::string("    internal long x"));
        CHECK_EQ(put("    public long x", 1, 5, "internal"), std::string("    public long x"));   // never narrower
        CHECK_EQ(put("    public long x", 1, 5, "public"), std::string("    public long x"));     // already there
        CHECK_EQ(put("struct P { long a; long b }", 1, 20, "public"), std::string("struct P { long a; public long b }"));
        CHECK_EQ(put("long x", 3, 1, "public"), std::string("long x"));   // no such line
        CHECK_EQ(put("long x", 1, 1, "secret"), std::string("long x"));   // not a visibility word
        CHECK_EQ(r.Get("visibility").words.size(), (std::size_t)3);
        CHECK_EQ(r.Pair("refused", "visibility"), std::string("OS2190 OS2192"));
        VisibilityMark m;
        CHECK(ParseVisibilityMark("shapes.okay:4:5: public", m));
        CHECK_EQ(m.file, std::string("shapes.okay"));
        CHECK_EQ(m.line, 4);
        CHECK_EQ(m.col, 5);
        CHECK_EQ(m.word, std::string("public"));
        CHECK(ParseVisibilityMark("C:\\game\\a.okay:12:9: internal", m));
        CHECK_EQ(m.file, std::string("C:\\game\\a.okay"));
        CHECK_EQ(m.line, 12);
        CHECK(!ParseVisibilityMark("a.okay:4:5: private", m));
        CHECK(!ParseVisibilityMark("a.okay:x:5: public", m));
        CHECK(!ParseVisibilityMark("okayscript: 2 mistakes", m));
    }

    TEST("step 9 on a project: the words go where the compiler's list says, only in the project's own files");
    {
        const fs::path p7 = tmp / "vis";
        const std::string shapes = "module shapes\r\npublic struct P {\r\n    long x\r\n}\r\n";
        Write(p7 / "shapes.okay", shapes);
        Write(p7 / "app.okay", "module app\nimport shapes\nfunction main() -> int { return shapes.P().x as int }\n");
        Write(p7 / "kept.okay", "module kept   // okayscript-migrate: keep\nstruct Q {\n    long y\n}\n");
        // without the compiler the step does not run, and the report says so
        ProjectResult none = ScanProject(p7.string());
        CHECK(!none.visibility.empty());
        CHECK_EQ(none.changes, (std::size_t)0);
        std::string out;
        Command({p7.string()}, &out);
        CHECK(out.find("no native compiler") != std::string::npos);
        // a stand-in for the compiler's list (the real one: okayscript/native/tests/commands.sh)
        int calls = 0;
        SetVisibilityLister([&](const std::string& path, const std::string& source, const ReadText& read) {
            ++calls;
            std::vector<VisibilityMark> v;
            std::string other;
            if (fs::path(path).filename() == "app.okay" && read((fs::path(path).parent_path() / "shapes.okay").string(), other) &&
                other.find("\r") == std::string::npos && source.find("\r") == std::string::npos) {
                v.push_back({"shapes.okay", 3, 5, "public"});
                v.push_back({"shapes.okay", 3, 5, "internal"});
                v.push_back({"okay/core.okay", 1, 1, "public"});    // the library's: never edited here
                v.push_back({"kept.okay", 3, 5, "public"});         // a kept file: left as it is
            }
            return v;
        });
        ProjectResult s = ScanProject(p7.string());
        CHECK(s.visibility.empty());
        CHECK(calls >= 2);
        CHECK_EQ(s.changes, (std::size_t)1);
        CHECK_EQ(Command({p7.string(), "--apply"}), 0);
        CHECK_EQ(Read(p7 / "shapes.okay"), std::string("module shapes\r\npublic struct P {\r\n    public long x\r\n}\r\n"));
        CHECK_EQ(Read(p7 / "kept.okay"), std::string("module kept   // okayscript-migrate: keep\nstruct Q {\n    long y\n}\n"));
        CHECK_EQ(Command({p7.string(), "--check"}), 0);   // the word is there: nothing more to do
        Write(p7 / "shapes.okay", shapes);
        ProjectResult off = ScanProject(p7.string(), [] { Options o; o.visibility = false; return o; }());
        CHECK_EQ(off.changes, (std::size_t)0);
        SetVisibilityLister(nullptr);
    }

    std::error_code ec;
    fs::remove_all(tmp, ec);
    TEST_RESULT();
}
