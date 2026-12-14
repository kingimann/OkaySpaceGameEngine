// The play-mode test runner's text side (engine/src/Testing/TestRegistry.cpp: okay::testing) against the OkayScript port
// (okayscript/engine/debug/test_registry.okay through test_registry_c.okay, compiled with `okayscript build --emit obj`
// and linked here). Name patterns (globs with `*` and `?`, plain substrings, empty, NUL bytes) on random names; Select on
// random registries with include and exclude lists; the text report, the JUnit XML and the console's result lines of
// random results (every status, failures with and without a file, notes, control bytes for the XML's '?', odd times:
// NaN, infinity, huge); and RunMain on random command lines over registries whose test bodies pass, fail, stop, skip,
// throw or note (the C++ runs them; the port is given what each did), with the report files unwritable (a folder that
// is not there; a bare --junit or --text only as the last argument, so no argument is taken for a file name). The run's
// millisecond counts are set to 0 in the C++'s text (the port is given 0 seconds). Every answer: the same text. Our own
// code.
#include "c_abi.hpp"

#include "okay/Testing/TestRegistry.hpp"
#include "../../../engine/src/Testing/TestRegistry.cpp"

#include "compare_util.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

extern "C" {
OKAY_C bool okay_debug_tests_matches(const uint8_t* p, uint64_t np, const uint8_t* n, uint64_t nn);
OKAY_C uint64_t okay_debug_tests_select(const uint8_t* c, uint64_t nc, const uint8_t* i, uint64_t ni, const uint8_t* e,
                                        uint64_t ne, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_debug_tests_text_report(const uint8_t* r, uint64_t nr, uint64_t seconds, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_debug_tests_junit(const uint8_t* r, uint64_t nr, uint64_t seconds, const uint8_t* root, uint64_t nroot,
                                       uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_debug_tests_result_text(const uint8_t* r, uint64_t nr, bool verbose, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_debug_tests_main(const uint8_t* a, uint64_t na, const uint8_t* c, uint64_t nc, const uint8_t* o, uint64_t no,
                                      uint64_t seconds, bool junitOk, bool textOk, uint8_t* out, uint64_t room);
}

namespace {

using namespace okay::testing;

uint64_t DoubleBits(double d) {
    uint64_t u;
    std::memcpy(&u, &d, 8);
    return u;
}
std::string Pick(InputRandom& r, std::initializer_list<const char*> v) {
    const uint32_t i = r.Below((uint32_t)v.size());
    return *(v.begin() + i);
}
// A short text from `alphabet` (0..max bytes).
std::string Word(InputRandom& r, const char* alphabet, uint32_t count, uint32_t max) {
    std::string s;
    const uint32_t n = r.Below(max + 1);
    for (uint32_t i = 0; i < n; ++i) s += alphabet[r.Below(count)];
    return s;
}
std::string List(const std::vector<std::string>& v) {
    std::string s;
    for (const std::string& x : v) s += x + "\x1e";
    return s;
}
std::string CasesText(const std::vector<TestCase>& cs) {
    std::string s;
    for (const TestCase& c : cs) s += c.suite + "\x1f" + c.name + "\x1e";
    return s;
}
// A result's outcome fields, as test_registry_c.okay reads them.
void OutcomeText(std::string& s, int status, double seconds, const std::vector<Failure>& fs, const std::vector<std::string>& notes,
                 const std::string& skip, const std::string& error) {
    s += std::to_string(status) + "\x1f" + std::to_string(DoubleBits(seconds)) + "\x1f";
    for (const Failure& f : fs) s += f.message + "\x1c" + f.file + "\x1c" + std::to_string(f.line) + "\x1d";
    s += "\x1f";
    for (const std::string& n : notes) s += n + "\x1d";
    s += "\x1f" + skip + "\x1f" + error;
}
std::string ResultsText(const std::vector<TestResult>& rs) {
    std::string s;
    for (const TestResult& r : rs) {
        s += r.suite + "\x1f" + r.name + "\x1f" + r.file + "\x1f" + std::to_string(r.line) + "\x1f";
        OutcomeText(s, (int)r.status, r.seconds, r.failures, r.notes, r.skipReason, r.error);
        s += "\x1e";
    }
    return s;
}

// Text with the bytes the reports treat specially (XML entities, control bytes, UTF-8), never 0x1c..0x1f.
std::string OddText(InputRandom& r) {
    static const char alphabet[] = "ab <>&\"'\t\n\r\x01\x0b\x7f" "\xc3\xa9" "x.:|";
    return Word(r, alphabet, sizeof alphabet - 1, 12);
}
double OddSeconds(InputRandom& r) {
    switch (r.Below(16)) {
    case 0: return std::numeric_limits<double>::quiet_NaN();
    case 1: return std::numeric_limits<double>::infinity();
    case 2: return 1e30;
    case 3: return -0.0004;
    case 4: return 0.0005;
    case 5: return 0.0015;
    default: break;
    }
    const uint32_t ms = r.Below(100000);
    return ms / 1000.0;
}
TestResult RandomResult(InputRandom& r) {
    TestResult t;
    t.suite = Pick(r, {"playtest", "movement", "ui", "a<b", ""});
    t.name = OddText(r);
    if (r.Below(2) == 0) t.file = Pick(r, {"tests/a.cpp", "b&c.cpp"});
    t.line = RandInt(r, -3, 400);
    t.status = (TestStatus)r.Below(4);
    t.seconds = OddSeconds(r);
    const uint32_t nf = r.Below(3);
    for (uint32_t i = 0; i < nf; ++i) {
        Failure f;
        f.message = OddText(r);
        if (r.Below(2) == 0) f.file = Pick(r, {"x.cpp", "dir/y.cpp"});
        f.line = RandInt(r, 0, 99);
        t.failures.push_back(f);
    }
    const uint32_t nn = r.Below(3);
    for (uint32_t i = 0; i < nn; ++i) t.notes.push_back(OddText(r));
    if (r.Below(2) == 0) t.skipReason = OddText(r);
    if (r.Below(2) == 0) t.error = OddText(r);
    return t;
}

int g_expectLine = 0;   // the line of OKAY_EXPECT in Body, for kind 1's failure
// What a registered test's body does, by its kind: pass, fail and go on, fail and stop, skip, throw, note, note and fail,
// skip after a failure, throw a non-exception, skip with no reason.
void Body(int kind) {
    switch (kind) {
    case 1: OKAY_EXPECT(1 == 2); break;
    case 2: detail::Report(false, "stop here", "t.cpp", 12); throw AbortTest{};
    case 3: throw SkipTest{"not today"};
    case 4: throw std::runtime_error("bad <thing>");
    case 5: OKAY_NOTE("note " << 5); break;
    case 6: OKAY_NOTE("why"); detail::Report(false, "x & y", "", 0); break;
    case 7: detail::Report(false, "first", "f.cpp", 3); throw SkipTest{"later"};
    case 8: throw 42;
    case 9: throw SkipTest{""};
    default: break;
    }
}
// The same as data for the port.
void KindOutcome(std::string& s, int kind) {
    std::vector<Failure> fs;
    std::vector<std::string> notes;
    int status = 0;
    std::string skip, error;
    switch (kind) {
    case 1: fs.push_back({"1 == 2", __FILE__, g_expectLine}); break;
    case 2: fs.push_back({"stop here", "t.cpp", 12}); break;
    case 3: status = 3; skip = "not today"; break;
    case 4: status = 2; error = "bad <thing>"; break;
    case 5: notes.push_back("note 5"); break;
    case 6: notes.push_back("why"); fs.push_back({"x & y", "", 0}); break;
    case 7: fs.push_back({"first", "f.cpp", 3}); status = 3; skip = "later"; break;
    case 8: status = 2; error = "unknown exception"; break;
    case 9: status = 3; break;
    default: break;
    }
    OutcomeText(s, status, 0.0, fs, notes, skip, error);
    s += "\x1e";
}

// "(N ms" -> "(0 ms" (the C++ run's real milliseconds; the port is given 0 seconds).
std::string ZeroMillis(const std::string& s) {
    std::string o;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '(') {
            size_t k = i + 1;
            while (k < s.size() && s[k] >= '0' && s[k] <= '9') ++k;
            if (k > i + 1 && s.compare(k, 3, " ms") == 0) {
                o += "(0";
                i = k - 1;
                continue;
            }
        }
        o += s[i];
    }
    return o;
}

}  // namespace

int main() {
    // The line OKAY_EXPECT in Body records (kind 1): found by running it once.
    {
        TestContext ctx;
        TestContext::Scope scope(ctx);
        Body(1);
        g_expectLine = ctx.Failures()[0].line;
    }
    InputRandom rnd(0x7e57c0de);

    // ---- patterns
    int bad = 0, n = 0;
    for (int i = 0; i < 100000; ++i, ++n) {
        std::string p = Word(rnd, "ab.*?", 5, 7);
        if (rnd.Below(50) == 0) p.insert(p.begin() + rnd.Below(uint32_t(p.size() + 1)), '\0');
        std::string name = Word(rnd, "ab.c", 4, 10);
        if (rnd.Below(50) == 0) name.insert(name.begin() + rnd.Below(uint32_t(name.size() + 1)), '\0');
        const bool a = TestRegistry::Matches(p, name);
        const bool b = okay_debug_tests_matches(CBytes(p), p.size(), CBytes(name), name.size());
        if (!SameIntShown(a, b, ("match " + ShownBytes(p) + " " + ShownBytes(name)).c_str(), i)) ++bad;
    }
    ReportCount("patterns", n, bad);

    // ---- Select
    bad = 0;
    n = 0;
    long long selected = 0;
    for (int i = 0; i < 6000; ++i, ++n) {
        TestRegistry reg;
        const uint32_t count = rnd.Below(12);
        for (uint32_t k = 0; k < count; ++k) {
            TestCase tc;
            tc.suite = Pick(rnd, {"playtest", "ui", "movement", "a"});
            tc.name = Word(rnd, "abc_", 4, 4);
            reg.Add(tc);
        }
        std::vector<std::string> inc, exc;
        const uint32_t ni = rnd.Below(3);
        for (uint32_t k = 0; k < ni; ++k) inc.push_back(Word(rnd, "abc.*?_ui", 9, 4));
        const uint32_t ne = rnd.Below(3);
        for (uint32_t k = 0; k < ne; ++k) exc.push_back(Word(rnd, "abc.*?_ui", 9, 4));
        std::string want;
        for (const TestCase* tc : reg.Select(inc, exc)) want += tc->FullName() + "\n";
        selected += (long long)std::count(want.begin(), want.end(), '\n');
        const std::string cs = CasesText(reg.Cases()), is = List(inc), es = List(exc);
        const std::string got = CBufferText([&](uint8_t* o, uint64_t room) {
            return okay_debug_tests_select(CBytes(cs), cs.size(), CBytes(is), is.size(), CBytes(es), es.size(), o, room);
        });
        if (!SameTextShown(want, got, "select", i)) ++bad;
    }
    ReportCount("select", n, bad);
    std::printf("tests selected: %lld\n", selected);

    // ---- reports
    bad = 0;
    n = 0;
    for (int i = 0; i < 4000; ++i) {
        RunSummary s;
        const uint32_t count = rnd.Below(9);
        for (uint32_t k = 0; k < count; ++k) s.results.push_back(RandomResult(rnd));
        s.seconds = OddSeconds(rnd);
        const std::string rs = ResultsText(s.results);
        const uint64_t secs = DoubleBits(s.seconds);
        const std::string root = Pick(rnd, {"okay-playtest", "a&b", ""});
        ++n;
        if (!SameTextShown(RenderTextReport(s), CBufferText([&](uint8_t* o, uint64_t room) {
                return okay_debug_tests_text_report(CBytes(rs), rs.size(), secs, o, room);
            }), "text report", i)) ++bad;
        ++n;
        if (!SameTextShown(RenderJUnitXml(s, root), CBufferText([&](uint8_t* o, uint64_t room) {
                return okay_debug_tests_junit(CBytes(rs), rs.size(), secs, CBytes(root), root.size(), o, room);
            }), "junit", i)) ++bad;
        for (int verbose = 0; verbose < 2; ++verbose) {
            std::string want;
            for (const TestResult& r : s.results) {
                want += ResultLine(r);
                AppendDetails(want, r, verbose != 0);
            }
            ++n;
            if (!SameTextShown(want, CBufferText([&](uint8_t* o, uint64_t room) {
                    return okay_debug_tests_result_text(CBytes(rs), rs.size(), verbose != 0, o, room);
                }), "result lines", i)) ++bad;
        }
    }
    ReportCount("reports", n, bad);

    // ---- RunMain
    bad = 0;
    n = 0;
    int runs = 0;
    for (int i = 0; i < 3000; ++i, ++n) {
        TestRegistry reg;
        std::string outcomes;
        const uint32_t count = rnd.Below(7);
        for (uint32_t k = 0; k < count; ++k) {
            TestCase tc;
            tc.suite = Pick(rnd, {"playtest", "ui", "movement"});
            tc.name = Word(rnd, "abc", 3, 3);
            const int kind = (int)rnd.Below(10);
            tc.body = [kind] { Body(kind); };
            reg.Add(tc);
            KindOutcome(outcomes, kind);
        }
        std::vector<std::string> args;
        const uint32_t na = rnd.Below(5);
        for (uint32_t k = 0; k < na; ++k) {
            const uint32_t c = rnd.Below(20);
            if (c < 6) args.push_back(Word(rnd, "abc.*,", 6, 4));
            else if (c < 8) args.push_back("--filter=" + Word(rnd, "abc.*,", 6, 4));
            else if (c == 8) args.push_back("--exclude=" + Word(rnd, "abc.*,", 6, 3));
            else if (c == 9) args.push_back(Pick(rnd, {"--junit=/nonexistent_okay_dir/r.xml", "--junit="}));
            else args.push_back(Pick(rnd, {"--list", "--verbose", "-v", "--fail-fast", "--allow-empty", "--help", "-x",
                                           "--text=/nonexistent_okay_dir/r.txt", "--listx", ""}));
        }
        // A value-taking option with nothing after it (only last: a file name read from the next argument could be written).
        if (rnd.Below(8) == 0) args.push_back(Pick(rnd, {"--filter", "--exclude", "--junit", "--text"}));
        std::ostringstream os;
        const int code = RunMain(args, reg, &os);
        const std::string want = std::to_string(code) + "\n" + ZeroMillis(os.str());
        if (want.find("[ RUN") != std::string::npos) ++runs;
        const std::string as = List(args), cs = CasesText(reg.Cases());
        const std::string got = CBufferText([&](uint8_t* o, uint64_t room) {
            return okay_debug_tests_main(CBytes(as), as.size(), CBytes(cs), cs.size(), CBytes(outcomes), outcomes.size(), 0,
                                         false, false, o, room);
        });
        if (!SameTextShown(want, got, "main", i)) ++bad;
    }
    ReportCount("command lines", n, bad);
    std::printf("command lines that ran tests: %d\n", runs);

    if (TimingWanted()) {
        std::vector<TestResult> rs;
        for (int k = 0; k < 200; ++k) rs.push_back(RandomResult(rnd));
        RunSummary s;
        s.results = rs;
        const std::string text = ResultsText(rs);
        std::string room(1 << 20, '\0');
        const double c = BestSeconds([&] { for (int k = 0; k < 20; ++k) (void)RenderJUnitXml(s); });
        const double o = BestSeconds([&] {
            for (int k = 0; k < 20; ++k)
                okay_debug_tests_junit(CBytes(text), text.size(), 0, nullptr, 0, reinterpret_cast<uint8_t*>(&room[0]), room.size());
        });
        TimingLine("junit 200", c, o, 20, "report");
    }
    std::printf("%s\n", DifferTotal() == 0 ? "identical" : "DIFFERENT");
    return DifferTotal() == 0 ? 0 : 1;
}
