// Round 22: link and run. Real engine files (engine/src/Crypto/Sha512.cpp, Blake2b.cpp, ChaCha20.cpp, Util.cpp and the
// header-only math: Mathf, Vec3, Quat, Mat4, Easing) are compiled by okay-cl at /O0, /O1 and /O2 together with a test
// program (tools/okayms/linktests/), linked with okay-ms's own C runtime (tools/okayms/runtime, built here into okayrt.lib)
// and a kernel32 import library written here, and run under Wine. MinGW g++ builds the same sources with its own library
// and runs them under Wine too. The exit code must be 0 for all four builds and the printed text (digests, numbers in
// millionths) must be the same for all four.
#include "check.hpp"
#include "okayms/archive.hpp"
#include "okayms/coff.hpp"

#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

namespace {

using okayms_test::Tally;

int run(const std::string& cmd, const std::string& log, bool keep_stderr = true) {
    const int rc = std::system((cmd + " >" + log + (keep_stderr ? " 2>&1" : " 2>/dev/null")).c_str());
    if (rc == -1 || !WIFEXITED(rc)) return -1;
    return WEXITSTATUS(rc);
}

std::string slurp(const std::string& path) {
    std::ifstream in(path.c_str(), std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

bool write_bytes(const std::string& path, const std::vector<uint8_t>& bytes) {
    std::ofstream out(path.c_str(), std::ios::binary);
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    return static_cast<bool>(out);
}

// The folder for this run: its own per process (Round 31). A fixed /tmp/okayms-el was shared by every run on the machine,
// and a second run started at the same time truncated this run's output files while they were read ("output differs
// from g++" with exit code 0, found in the Round 30 full suite and reproduced with two runs started 5 seconds apart).
const std::string kDir = "/tmp/okayms-el-" + std::to_string(static_cast<long>(getpid()));

// The import libraries the programs are linked with (implib/<name>.def).
const char* const kImportLibs[] = {"kernel32", "bcrypt", "winhttp", "advapi32", "crypt32"};

// The C runtime as a static library, and the kernel32 imports it and the programs use.
bool build_runtime(Tally& tally, const std::string& cl, const std::string& root) {
    const std::string rt = root + "/tools/okayms/runtime";
    okayms::Archive archive;
    // Round 42: stdio.c (the C file streams), time.c (the C time functions), process.c (system), and in C++ compiled
    // with okay-ms's own headers fs.cpp (the std::filesystem operations) and eh_ptr.cpp (std::current_exception and
    // std::rethrow_exception).
    // Round 43: the default allocation functions (alloc_single.cpp throws std::bad_alloc; alloc_array.cpp,
    // alloc_nothrow.cpp and free_array.cpp go through it), one per member so that a program replacing one gets no second
    // definition.
    for (const char* name : {"string", "printf", "startup", "mem", "eh", "env", "file", "stdio", "time", "process", "fs",
                             "eh_ptr", "alloc_single", "alloc_array", "alloc_nothrow", "free_array", "putenv", "fs_links"}) {
        const std::string obj = std::string(kDir) + "/rt_" + name + ".obj";
        const std::string nm = name;
        const bool cxx = nm == "fs" || nm == "fs_links" || nm == "eh_ptr" || nm == "alloc_single" || nm == "alloc_array" ||
                         nm == "alloc_nothrow" || nm == "free_array";
        const int rc = run(cl + " /I" + rt + (cxx ? " /I" + root + "/tools/okayms/stdinc" : std::string()) + " /c /Fo" +
                               obj + " " + rt + "/" + name + (cxx ? ".cpp" : ".c"),
                           std::string(kDir) + "/rt.log");
        CHECK(tally, rc == 0);
        if (rc != 0) {
            std::fprintf(stderr, "%s\n", slurp(std::string(kDir) + "/rt.log").c_str());
            return false;
        }
        const std::string bytes = slurp(obj);
        const auto object = okayms::read_coff(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size());
        CHECK(tally, object.ok());
        if (!object.ok()) return false;
        okayms::ArchiveMember member;
        member.name = std::string(name) + ".obj";
        member.object = object.value;
        archive.members.push_back(member);
    }
    const auto lib = okayms::write_archive(archive);
    CHECK(tally, lib.ok() && write_bytes(std::string(kDir) + "/okayrt.lib", lib.value));
    // The import libraries (Round 46: from the module-definition files in tools/okayms/implib, made by okay-lib; before,
    // kernel32's and bcrypt's lists were written here). winhttp, advapi32 and crypt32 joined them for the engine tests that
    // reach the network client and the account code (tests/test_account_data.cpp and others).
    bool imports_ok = true;
    for (const char* dll : kImportLibs) {
        const int rc = run(root + "/tools/okayms/build/okay-lib /DEF:" + root + "/tools/okayms/implib/" + dll + ".def /OUT:" +
                               kDir + "/" + dll + ".lib",
                           kDir + "/implib.log");
        CHECK(tally, rc == 0);
        if (rc != 0) {
            std::fprintf(stderr, "%s\n", slurp(kDir + "/implib.log").c_str());
            imports_ok = false;
        }
    }
    return lib.ok() && imports_ok;
}

struct Program {
    const char* name;
    std::vector<std::string> engine_sources;  // relative to the repository root
    // g++ builds the reference with exceptions (an engine header throws in a function the program does not call;
    // okay-cl's objects then name the exception runtime only from functions that cannot run; Round 35).
    bool gpp_exceptions = false;
    // The test program, relative to the repository root: one of the engine's own unit tests (tests/test_*.cpp, with
    // tests/test_framework.hpp's CHECK and its iostream output; Round 41). Empty: tools/okayms/linktests/<name>.cpp.
    std::string test_source{};
    // Round 44: lines that hold this text are left out of both outputs before they are compared (a test that prints how
    // long something took: tests/test_physcore_tree.cpp's timing line). Empty: every line is compared.
    std::string drop_lines_with{};
    // Round 44: the command-line arguments both builds are run with, as sh words (empty: none).
    std::string run_args{};
    // Round 44: only standard output is compared (a test that writes to both streams: MinGW's library keeps std::cout's
    // text until the end and okay-ms's does not, so the two streams interleave differently when both go to one file).
    bool stdout_only = false;
    // Round 46: a line the test prints when it skips cases the system cannot run (test_path_safety's symbolic links).
    // MinGW's library never makes links; okay-ms's runtime makes them where the system does (okay-winrun from its round
    // 7; Wine 9 does not). When only the g++ build printed this line, the okay-ms build ran the extra cases: the line
    // and both "N checks, M failures" lines are left out of the comparison, and the okay-ms build must still report
    // 0 failures, so a failing extra case still fails (its FAIL line is in the compared text too).
    std::string skip_marker{};
    // Round 46: the test prints the framework's "N checks, M failures" line (tests/test_framework.hpp). False for a test
    // with its own output (test_bmp_writer prints "bmp_writer OK"): then the exit code and the equal text are the checks.
    bool summary = true;
};

// The text without the test framework's "N checks, M failures" summary line.
std::string drop_summary(const std::string& text) {
    std::string out;
    size_t from = 0;
    while (from < text.size()) {
        size_t end = text.find('\n', from);
        end = end == std::string::npos ? text.size() : end + 1;
        const std::string line = text.substr(from, end - from);
        if (!(line.find(" checks, ") != std::string::npos && line.find(" failures") != std::string::npos)) out += line;
        from = end;
    }
    return out;
}

// The text without the lines that hold `marker` (none taken out when it is empty).
std::string drop_lines(const std::string& text, const std::string& marker) {
    if (marker.empty()) return text;
    std::string out;
    size_t from = 0;
    while (from < text.size()) {
        size_t end = text.find('\n', from);
        end = end == std::string::npos ? text.size() : end + 1;
        const std::string line = text.substr(from, end - from);
        if (line.find(marker) == std::string::npos) out += line;
        from = end;
    }
    return out;
}

// The text the program printed, with the carriage returns that a MinGW text-mode stdout adds taken out.
std::string run_wine(const std::string& exe, int* code, const std::string& args = std::string(), bool keep_stderr = true) {
    const std::string out = exe + ".out";
    *code = run("WINEDEBUG=-all WINEPREFIX=$HOME/.okayms-wine timeout 120 wine " + exe + (args.empty() ? "" : " " + args), out,
                keep_stderr);
    std::string text = slurp(out);
    std::string plain;
    for (char c : text)
        if (c != '\r') plain.push_back(c);
    return plain;
}

void check_program(Tally& tally, const std::string& root, const Program& program) {
    // Round 47: OKAYMS_LINK_ONLY=text runs only the programs whose name holds that text (to look at one by hand; the
    // suite leaves it unset and runs them all).
    if (const char* only = std::getenv("OKAYMS_LINK_ONLY"))
        if (*only != 0 && std::string(program.name).find(only) == std::string::npos) return;
    std::printf("link %s\n", program.name);
    const std::string cl = root + "/tools/okayms/build/okay-cl";
    const std::string dir = kDir;
    const std::string includes = " /I" + root + "/tools/okayms/linktests /I" + root + "/engine/include /I" + root +
                                 "/engine/src /I" + root + "/shared /I" + root + "/tests /I" + root + "/tools/okayms/stdinc";
    const std::string test_src = program.test_source.empty() ? root + "/tools/okayms/linktests/" + program.name + ".cpp"
                                                             : root + "/" + program.test_source;
    std::string reference_text;
    bool have_reference = false;
    const bool mingw = run("command -v x86_64-w64-mingw32-g++", dir + "/which.log") == 0;
    if (mingw) {
        std::string sources = test_src;
        for (const std::string& s : program.engine_sources) sources += " " + root + "/" + s;
        const std::string exe = dir + "/" + program.name + "-gpp.exe";
        const int built = run(std::string("x86_64-w64-mingw32-g++ -static -O2 -w ") +
                                  (program.gpp_exceptions ? "" : "-fno-exceptions ") + "-fno-rtti -std=c++17 -I" + root +
                                  "/tools/okayms/linktests -I" + root + "/engine/include -I" + root + "/engine/src -I" + root +
                                  "/shared -I" + root + "/tests -o " + exe + " " + sources + " -lbcrypt -lwinhttp -ladvapi32 -lcrypt32",
                              dir + "/" + program.name + "-gpp.log");
        CHECK(tally, built == 0);
        if (built == 0) {
            int code = -1;
            reference_text =
                drop_lines(run_wine(exe, &code, program.run_args, !program.stdout_only), program.drop_lines_with);
            // Round 47: the reference is MinGW g++'s program, not okay-ms's. When Wine itself faults while running it
            // ("wine: Unhandled page fault ... starting debugger", in Wine's own code, seen with another Wine program
            // running in the same prefix: link_official_publish's g++ build printed it once and the comparison of all
            // three okay-ms levels failed though their text was right), that run says nothing about okay-ms: the
            // reference is run again, at most twice, and each time is reported. okay-ms's own runs are never repeated.
            for (int again = 0; again < 2 && reference_text.find("wine: Unhandled") != std::string::npos; ++again) {
                std::fprintf(stderr, "  %s: Wine faulted in the g++ reference run (not okay-ms); running the reference again\n%s\n",
                             program.name, reference_text.c_str());
                reference_text =
                    drop_lines(run_wine(exe, &code, program.run_args, !program.stdout_only), program.drop_lines_with);
            }
            CHECK(tally, code == 0);
            CHECK(tally, !program.summary || reference_text.find(" 0 failures") != std::string::npos);
            if (code != 0) std::fprintf(stderr, "  %s: g++ exit %d\n%s\n", program.name, code, reference_text.c_str());
            have_reference = true;
        } else {
            std::fprintf(stderr, "%s\n", slurp(dir + "/" + program.name + "-gpp.log").c_str());
        }
    }
    for (int level = 0; level <= 2; ++level) {
        const std::string flag = level == 0 ? "" : level == 1 ? " /O1" : " /O2";
        std::string objects;
        std::vector<std::string> sources = program.engine_sources;
        for (std::string& s : sources) s = root + "/" + s;
        sources.push_back(test_src);
        bool ok = true;
        for (size_t i = 0; i < sources.size() && ok; ++i) {
            const std::string obj = dir + "/" + program.name + "-" + std::to_string(level) + "-" + std::to_string(i) + ".obj";
            const int rc = run(cl + " /c" + flag + " /Fo" + obj + " " + sources[i] + includes,
                               dir + "/" + program.name + ".cl.log");
            CHECK(tally, rc == 0);
            if (rc != 0) {
                std::fprintf(stderr, "  %s /O%d: %s", program.name, level, slurp(dir + "/" + program.name + ".cl.log").c_str());
                ok = false;
            }
            objects += " " + obj;
        }
        if (!ok) continue;
        const std::string exe = dir + "/" + program.name + "-ok" + std::to_string(level) + ".exe";
        std::string import_libs;
        for (const char* dll : kImportLibs) import_libs += " " + dir + "/" + dll + ".lib";
        const int linked = run(cl + " /ENTRY:mainCRTStartup /Fe" + exe + objects + " " + dir + "/okayrt.lib" + import_libs,
                               dir + "/" + program.name + ".link.log");
        CHECK(tally, linked == 0);
        if (linked != 0) {
            std::fprintf(stderr, "  %s /O%d link: %s", program.name, level, slurp(dir + "/" + program.name + ".link.log").c_str());
            continue;
        }
        int code = -1;
        const std::string text =
            drop_lines(run_wine(exe, &code, program.run_args, !program.stdout_only), program.drop_lines_with);
        CHECK(tally, code == 0);
        if (code != 0) std::fprintf(stderr, "  %s /O%d: exit %d\n%s\n", program.name, level, code, text.c_str());
        if (have_reference && !program.skip_marker.empty() && reference_text.find(program.skip_marker) != std::string::npos &&
            text.find(program.skip_marker) == std::string::npos) {
            const std::string ref = drop_summary(drop_lines(reference_text, program.skip_marker));
            const std::string own = drop_summary(text);
            CHECK(tally, own == ref && text.find(" 0 failures") != std::string::npos);
            if (own != ref || text.find(" 0 failures") == std::string::npos)
                std::fprintf(stderr, "  %s /O%d: output differs from g++ (link cases run by okay-ms only)\n--- okay-cl\n%s--- g++\n%s",
                             program.name, level, text.c_str(), reference_text.c_str());
        } else if (have_reference) {
            CHECK(tally, text == reference_text);
            if (text != reference_text)
                std::fprintf(stderr, "  %s /O%d: output differs from g++\n--- okay-cl\n%s--- g++\n%s", program.name, level,
                             text.c_str(), reference_text.c_str());
        } else {
            CHECK(tally, text.find(" 0 failures") != std::string::npos);
        }
    }
}

}  // namespace

int main(int argc, char** argv) {
    const std::string root = argc > 1 ? argv[1] : ".";
    Tally tally;
    std::system((std::string("rm -rf ") + kDir + " && mkdir -p " + kDir).c_str());
    if (build_runtime(tally, root + "/tools/okayms/build/okay-cl", root)) {
        check_program(tally, root, {"link_crypto",
                                    {"engine/src/Crypto/Sha512.cpp", "engine/src/Crypto/Blake2b.cpp",
                                     "engine/src/Crypto/ChaCha20.cpp", "engine/src/Crypto/Util.cpp"}});
        check_program(tally, root, {"link_math", {}});
        // Round 35: an engine file whose namespace-scope std::string is made by the .CRT$XCU start-up table.
        check_program(tally, root, {"link_scene_lists", {"engine/src/Scene/ProjectLists.cpp"}, true});
        // Round 35: thread_local objects of class type in an object without main, made by the runtime's TLS callback.
        check_program(tally, root, {"link_thread_local", {"tools/okayms/linktests/tls_part.cpp"}});
        // Round 36: inline functions' static locals are one object in the program (COMDAT sections, [dcl.inline] 6).
        check_program(tally, root, {"link_inline_static", {"tools/okayms/linktests/inline_part.cpp"}});
        // Round 36: a bigger engine slice, the command-line parser and the interned names.
        check_program(tally, root, {"link_core_slice", {"engine/src/Core/CommandLine.cpp", "engine/src/Core/StringId.cpp"}});
        // Round 37: the editor's undo history (virtual commands, unique_ptr, deque, std::function listeners).
        check_program(tally, root, {"link_undo", {"engine/src/Core/Undo.cpp"}});
        // Round 38: the Visual Script value type (std::variant, shared lists and maps) and the variable maps.
        check_program(tally, root, {"link_vs_values", {"engine/src/VisualScript/VsVariables.cpp"}});
        // Round 39: the model readers' shared text helpers (number parsing with the exact fast decimal reader, UTF-16,
        // token splitting, bone ordering, polygon triangulation; header-only, compiled into the test's own object).
        check_program(tally, root, {"link_text_readers", {}});
        // Round 40: the image code, PNG writer and deflate compressor with the image readers (inflate, PNG, BMP, TGA, PNM,
        // the SVG rasterizer); sscanf and getenv joined okay-ms's runtime for it.
        check_program(tally, root, {"link_images",
                                    {"engine/src/Core/ImageWrite.cpp", "engine/src/Core/ImageDecode.cpp",
                                     "engine/src/Core/ImageDecodeJpeg.cpp", "engine/src/Core/ImageDecodeSvg.cpp",
                                     "engine/src/Core/ImageDecodeWebp.cpp"}});
        // Round 41: two of the engine's own unit tests, unchanged, with the files they test: the Brotli decoder (RFC 7932
        // tables, the RFC's examples, hand-built streams, 40,000 random and mutated inputs) and the random helpers
        // (shuffle bags, weighted picks, noise, the per-thread generator used from std::thread).
        check_program(tally, root, {"link_brotli", {"engine/src/Core/Brotli.cpp"}, true, "tests/test_brotli.cpp"});
        check_program(tally, root,
                      {"link_random_extras", {"engine/src/Core/RandomExtras.cpp"}, true, "tests/test_random_extras.cpp"});
        // Round 42: okay-ms's own runtime for files and time (the std::filesystem operations, the C file streams, the C
        // time functions), then two more of the engine's unit tests that need them: the backup manager with the save
        // file writer (binary content, atomic writes, folders listed and removed) and the frame pacing clock (durations
        // converted between units).
        check_program(tally, root, {"link_runtime_files", {}, true});
        check_program(tally, root,
                      {"link_backup", {"engine/src/Core/Backup.cpp", "engine/src/Core/SaveFile.cpp"}, true,
                       "tests/test_backup.cpp"});
        check_program(tally, root,
                      {"link_frame_pacing", {"engine/src/Core/FramePacing.cpp"}, true, "tests/test_frame_pacing.cpp"});
        // Round 42: the debug tools: the memory hooks (the test replaces the global operator new and delete, so every
        // allocation, the containers' too, is counted), the frame history with the job system (its exception is kept
        // with std::exception_ptr and thrown again on the waiting thread) and the console model (local times).
        check_program(tally, root,
                      {"link_memory_hooks", {"engine/src/Debug/MemoryTracker.cpp"}, true,
                       "tests/test_debug_memory_hooks.cpp"});
        check_program(tally, root,
                      {"link_frame_history", {"engine/src/Debug/FrameHistory.cpp", "engine/src/Core/Jobs.cpp"}, true,
                       "tests/test_debug_frame_history.cpp"});
        check_program(tally, root,
                      {"link_debug_console", {"engine/src/Debug/ConsoleModel.cpp"}, true, "tests/test_debug_console.cpp"});
        // Round 42: the data asset cache (a file that appears after a script filled the asset; the working folder set
        // with std::filesystem::current_path).
        check_program(tally, root,
                      {"link_dataasset", {"engine/src/Core/DataAsset.cpp", "engine/src/Core/SaveFile.cpp"}, true,
                       "tests/test_dataasset_file_appears.cpp"});
        // Round 43: the runtime gaps closed this round (operator new and std::bad_alloc, exception_ptr lifetime, buffered
        // files, CTRL+Z, strftime, printf, atexit), and eight more of the engine's unit tests, unchanged
        // (test_file_stamp found the ?: common-type bug, r43 ternary_common).
        check_program(tally, root, {"link_round43", {}, true});
        check_program(tally, root, {"link_base64", {}, true, "tests/test_base64.cpp"});
        check_program(tally, root, {"link_camera_math", {}, true, "tests/test_camera_math.cpp"});
        check_program(tally, root,
                      {"link_draw_calls", {"engine/src/Debug/DrawCallRecorder.cpp"}, true, "tests/test_debug_draw_calls.cpp"});
        check_program(tally, root,
                      {"link_debug_memory", {"engine/src/Debug/MemoryTracker.cpp"}, true, "tests/test_debug_memory.cpp"});
        check_program(tally, root, {"link_gait_continuity", {"engine/src/Animation/HumanoidMotion.cpp"}, true,
                                    "tests/test_gait_continuity.cpp"});
        check_program(tally, root, {"link_file_stamp", {}, true, "tests/test_file_stamp.cpp"});
        check_program(tally, root, {"link_math_test", {}, true, "tests/test_math.cpp"});
        check_program(tally, root, {"link_random_threads", {}, true, "tests/test_random_threads.cpp"});
        // Round 44: argc and argv (run with arguments that have spaces, quotes and backslashes), _putenv_s, std::merge
        // and filesystem::permissions / equivalent, then two more of the engine's unit tests, unchanged: the physics
        // core's dynamic tree (its line with the timings of the two broad phases is left out of the comparison) and the
        // tests' sandbox (abort joined okay-ms's runtime for it).
        {
            Program args{"link_round44", {}, true};
            args.run_args = R"('a b' 'c\"d' 'e\\\\"f g"' '"x""y"' 'tail\\' '' 'q"r s"t')";
            check_program(tally, root, args);
        }
        {
            Program tree{"link_physcore_tree", {"engine/src/Physics/Core/DynamicTree.cpp"}, true, "tests/test_physcore_tree.cpp"};
            tree.drop_lines_with = " pairs: sort-and-sweep ";
            check_program(tally, root, tree);
        }
        {
            // The tests' own sandbox (tests/test_sandbox.hpp: a temporary working and save folder, and a watch on the
            // source tree). Only its standard output is compared: on standard error it names the files it saw change,
            // and it compares file times, which okay-ms's runtime gives in 100-nanosecond steps (as Microsoft's library
            // does) and MinGW's library in whole seconds, so a file rewritten with the same size within one second is
            // "changed" for one build and not for the other (the test's checks pass either way).
            Program sandbox{"link_sandbox", {}, true, "tests/test_sandbox.cpp"};
            sandbox.stdout_only = true;
            check_program(tally, root, sandbox);
        }
        // Round 45: the C library's names at global scope, atoi with spaces and a sign, atol, canonical and
        // weakly_canonical through GetFinalPathNameByHandleW, then more of the engine's unit tests, unchanged: the path
        // rules (symbolic links: Wine 9 makes none, so both builds skip the link cases), the chat, friends and moderation
        // readers (sscanf without std::, atol; the chat test found the range-for record bug and the public-name test the
        // missing string::erase(iterator), r45 found_while_linking).
        check_program(tally, root, {"link_round45", {}, true});
        {
            Program paths{"link_path_safety", {}, true, "tests/test_path_safety.cpp"};
            paths.skip_marker = "symbolic links not available here";
            check_program(tally, root, paths);
        }
        check_program(tally, root, {"link_friends_json", {}, true, "tests/test_friends_json.cpp"});
        check_program(tally, root, {"link_member_moderation", {}, true, "tests/test_member_moderation.cpp"});
        check_program(tally, root, {"link_chat_json", {}, true, "tests/test_chat_json.cpp"});
        check_program(tally, root, {"link_public_name", {}, true, "tests/test_public_name.cpp"});
        // Round 45: twenty more of the engine's unit tests that need no engine source file, unchanged (a scan of the tests
        // that compile and that MinGW g++ links on their own; test_crash_context.cpp found the sizeof bug of a captured
        // array, r45 found_while_linking).
        for (const char* t : {"crash_context", "crash_reports", "crash_scrub", "crash_upload", "inventory_arbiter",
                              "inventory_textfit", "launch_file", "library_scan", "net_crypto", "net_packet_layout",
                              "own_switches", "platform_tray", "platform_xdnd", "reader_numparse",
                              "renderer_features", "shader_compile_cache", "triangle_span", "vehicle_controls",
                              "vehicle_seat_fit"}) {
            const std::string name = std::string("link_") + t;
            check_program(tally, root, {name.c_str(), {}, true, std::string("tests/test_") + t + ".cpp"});
        }
        // Round 46: directory iterators that close their search, string::insert(p, n, c) and strings that do not
        // allocate when empty (link_round46), then ten more of the engine's unit tests, unchanged: the four Round 45
        // found failing (wind_field at /O2: the inliner's `d += f(x)`; lightmap: namespace-scope auto lambdas;
        // project_list: a range for left by a return kept a directory search open; user_reports: its crash at exit was
        // not seen again) and six more from a scan of the tests that need no engine source (account_data needs the
        // winhttp, advapi32 and crypt32 import libraries of implib/).
        check_program(tally, root, {"link_round46", {}, true});
        for (const char* t : {"wind_field", "lightmap", "project_list", "user_reports", "account_data", "bmp_writer",
                              "platform_bmp_writer", "official_game", "official_publish", "project_delete"}) {
            const std::string name = std::string("link_") + t;
            Program p{name.c_str(), {}, true, std::string("tests/test_") + t + ".cpp"};
            p.summary = std::string(t).find("bmp_writer") == std::string::npos;
            check_program(tally, root, p);
        }
        // Round 47: test_project_context_model, which Round 46's scan found differing: `Tidy(v)` with a using-directive
        // in a block took the file's `Tidy(const std::vector<Item>&)` instead of the header's `Tidy(std::vector<Item>&)`
        // ([over.ics.rank] 3.2.6; test_round47's less_cv_ref).
        // Round 47 too: what main's shared/LongPathForm.hpp needs (std::wstring from a view, make_error_code,
        // symlink_status, _wfindfirst64), first in link_round47, then test_project_version, unchanged, which includes it.
        check_program(tally, root, {"link_round47", {}, true});
        for (const char* t : {"project_context_model", "project_version"}) {
            const std::string name = std::string("link_") + t;
            check_program(tally, root, {name.c_str(), {}, true, std::string("tests/test_") + t + ".cpp"});
        }
    }
    // The folder goes when every check passed; a failed run keeps its files for a look.
    if (tally.fail == 0) std::system(("rm -rf " + kDir).c_str());
    else std::fprintf(stderr, "files kept in %s\n", kDir.c_str());
    return tally.finish(2);
}
