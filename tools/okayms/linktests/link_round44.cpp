// Link-and-run test of the runtime added in Round 44, linked with okay-ms's own runtime (okayrt.lib): main receives argc
// and argv split from the command line by the rules of Microsoft's page "Parsing C command-line arguments"
// (runtime/startup.c; test_engine_link runs this program with arguments that have spaces, quotes and backslashes),
// _putenv_s and _putenv change what getenv reads (Microsoft's documentation, runtime/putenv.c), and std::merge
// ([alg.merge], stable: of equal elements those of the first range come first). Built by okay-cl (/O0 /O1 /O2) and by
// MinGW g++ (whose library is Microsoft's msvcrt), run under Wine; the printed text must agree. Written for okay-ms from
// the documents named; no code from any other project.
#include "mini.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <iterator>
#include <vector>

struct Item {
    int key;
    int from;  // 1: the first range, 2: the second
};

int main(int argc, char** argv) {
    RUN_SUITE("round44");
    // argc and argv (argv[0] is the program's own name, which differs between the builds: only checked, not printed).
    std::printf("argc %d\n", argc);
    CHECK(argc >= 1 && argv[0] != nullptr && argv[0][0] != 0);
    CHECK(argv[argc] == nullptr);
    for (int i = 1; i < argc; ++i) std::printf("argv[%d] [%s]\n", i, argv[i]);

    // _putenv_s and _putenv.
    CHECK(_putenv_s("OKAYMS_R44_VAR", "first value") == 0);
    const char* v = std::getenv("OKAYMS_R44_VAR");
    CHECK(v != nullptr && std::strcmp(v, "first value") == 0);
    std::printf("env [%s]\n", v ? v : "(null)");
    CHECK(_putenv("OKAYMS_R44_VAR=second") == 0);
    v = std::getenv("OKAYMS_R44_VAR");
    CHECK(v != nullptr && std::strcmp(v, "second") == 0);
    // An empty value removes the variable (Microsoft's documentation; okay-ms's runtime removes it). Wine's msvcrt, which
    // the g++ build uses, leaves it set to an empty text: either is accepted here.
    CHECK(_putenv_s("OKAYMS_R44_VAR", "") == 0);
    v = std::getenv("OKAYMS_R44_VAR");
    CHECK(v == nullptr || v[0] == 0);

    // std::merge, with and without a comparison.
    const int a[] = {1, 3, 3, 7, 9};
    const int b[] = {2, 3, 8, 10, 11, 12};
    std::vector<int> out;
    std::merge(a, a + 5, b, b + 6, std::back_inserter(out));
    std::printf("merge");
    for (int x : out) std::printf(" %d", x);
    std::printf("\n");
    CHECK(out.size() == 11 && std::is_sorted(out.begin(), out.end()));
    std::vector<Item> l = {{1, 1}, {4, 1}, {4, 1}, {6, 1}};
    std::vector<Item> r = {{0, 2}, {4, 2}, {6, 2}, {9, 2}};
    std::vector<Item> m(8);
    auto end = std::merge(l.begin(), l.end(), r.begin(), r.end(), m.begin(),
                          [](const Item& x, const Item& y) { return x.key < y.key; });
    CHECK(end == m.end());
    std::printf("stable");
    for (const Item& it : m) std::printf(" %d/%d", it.key, it.from);
    std::printf("\n");
    CHECK(m[2].from == 1 && m[3].from == 1 && m[4].from == 2);  // the 4s: both of the first range, then the second's
    CHECK(m[5].key == 6 && m[5].from == 1 && m[6].from == 2);
    std::vector<int> none;
    std::vector<int> only;
    std::merge(none.begin(), none.end(), a, a + 5, std::back_inserter(only));
    CHECK(only.size() == 5 && only[4] == 9);

    // std::filesystem::permissions and equivalent without an error_code (Round 44). Only that the calls are there and
    // report no error is checked: whether a read-only file can still be opened for writing depends on the user (Wine
    // run as root writes it anyway). One file named two ways is equivalent to itself, not to another file.
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "okayms_r44_perm";
    fs::create_directories(dir);
    const fs::path file = dir / "f.txt";
    const fs::path other = dir / "g.txt";
    if (FILE* f = std::fopen(file.string().c_str(), "w")) { std::fputs("x", f); std::fclose(f); }
    if (FILE* f = std::fopen(other.string().c_str(), "w")) { std::fputs("y", f); std::fclose(f); }
    fs::permissions(file, fs::perms::owner_read);
    fs::permissions(file, fs::perms::owner_all);
    CHECK(fs::equivalent(file, dir / "." / "f.txt"));
    CHECK(!fs::equivalent(file, other));
    std::error_code ec;
    fs::permissions(file, fs::perms::owner_all, ec);
    CHECK(!ec);
    fs::remove_all(dir, ec);
    TEST_MAIN_RESULT();
}
