// okay-link (OkayLink): our own linker, with link.exe's command line. The options are the ones Microsoft documents
// for link.exe ("MSVC linker options"); docs/platform/okaylink.md lists what each does here.
//   okay-link [options] files... [@response-file]
// Files are COFF objects (.obj, .o: from cl.exe, MinGW gcc or okay-cl) and archives (.lib, .a: Microsoft's or GNU's,
// static or import libraries). Libraries named without a path are looked for in /LIBPATH: directories and then in
// the directories of the LIB environment variable, as link.exe does.

#include "okayms/archive.hpp"
#include "okayms/file_io.hpp"
#include "okayms/implib.hpp"
#include "okayms/link.hpp"
#include "okayms/link_gnu.hpp"

#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#ifndef _WIN32
#include <sys/stat.h>
#endif

namespace {

using okayms::file_exists;
using okayms::lower_ascii;
using okayms::read_file;
using okayms::write_file;

void fail(const std::string& message) {
    // Each line of a long message (the list of undefined symbols) gets the tool's name, like link.exe's LNK lines.
    std::istringstream lines(message);
    std::string line;
    while (std::getline(lines, line)) std::cerr << "okay-link: " << line << "\n";
}

// The words of a response file (@file): blanks separate them, double quotes group one.
bool read_response(const std::string& path, std::vector<std::string>* out) {
    std::string error;
    const std::vector<uint8_t> bytes = read_file(path, &error);
    if (!error.empty()) return false;
    std::string word;
    bool quoted = false;
    bool any = false;
    for (uint8_t byte : bytes) {
        const char c = static_cast<char>(byte);
        if (c == '"') {
            quoted = !quoted;
            any = true;
        } else if (!quoted && std::isspace(static_cast<unsigned char>(c))) {
            if (any) out->push_back(word);
            word.clear();
            any = false;
        } else {
            word.push_back(c);
            any = true;
        }
    }
    if (any) out->push_back(word);
    return true;
}

bool parse_number(const std::string& text, uint64_t* out) {
    char* end = nullptr;
    const unsigned long long value = std::strtoull(text.c_str(), &end, 0);
    if (end == text.c_str() || *end != '\0') return false;
    *out = value;
    return true;
}

// What both command lines produce: the link to do.
struct Job {
    okayms::LinkOptions options;
    std::vector<std::string> inputs;     // objects and libraries, in order
    std::vector<char> whole;             // per input: link every member (GNU --whole-archive)
    std::vector<std::string> libpaths;   // where a name without a folder is looked for (link.exe's command line)
    std::string out_path;
    std::string map_path;
    std::string def_path;
    std::string implib_path;
    bool want_map = false;
    bool verbose = false;
    bool gnu = false;  // GNU ld's command line: objects and archive members are loaded in command-line order
};

int run_job(Job& job);

int main_msvc(const std::vector<std::string>& raw_args) {
    Job job;
    okayms::LinkOptions& options = job.options;
    options.entry.clear();  // no /ENTRY: chosen by the linker (link.exe's defaults)
    std::vector<std::string>& inputs = job.inputs;
    std::vector<std::string>& libpaths = job.libpaths;
    std::string& out_path = job.out_path;
    std::string& map_path = job.map_path;
    std::string& def_path = job.def_path;
    std::string& implib_path = job.implib_path;
    bool& want_map = job.want_map;
    bool have_out = false;
    bool have_subsystem = false;

    std::vector<std::string> args;
    for (const std::string& arg : raw_args) {
        if (!arg.empty() && arg[0] == '@') {
            if (!read_response(arg.substr(1), &args)) {
                fail("cannot read response file " + arg.substr(1));
                return 1;
            }
        } else {
            args.push_back(arg);
        }
    }

    for (const std::string& arg : args) {
        if (arg.empty()) continue;
        // A path that exists is an input, even when it starts with '/'.
        if ((arg[0] != '/' && arg[0] != '-') || file_exists(arg)) {
            inputs.push_back(arg);
            continue;
        }
        std::string body = arg;
        while (!body.empty() && (body[0] == '/' || body[0] == '-')) body.erase(body.begin());
        const std::string flag = lower_ascii(body);
        if (flag == "dll") {
            options.dll = true;
            if (options.image_base == 0x140000000ULL) options.image_base = 0x180000000ULL;
            continue;
        }
        if (flag == "debug" || flag.compare(0, 6, "debug:") == 0) {
            options.debug = lower_ascii(body.substr(flag.size() > 5 ? 6 : 5)) != "none";
            continue;
        }
        if (flag == "verbose" || flag.compare(0, 8, "verbose:") == 0) {
            job.verbose = true;
            continue;
        }
        if (flag == "noentry") {
            options.no_entry = true;
            continue;
        }
        if (flag == "nodefaultlib") {
            options.no_default_libraries = true;
            continue;
        }
        if (flag == "map") {
            want_map = true;
            continue;
        }
        // Accepted and not needed here: OkayLink always writes what these ask for, or the setting has no effect on
        // what it writes yet (docs/platform/okaylink.md, "Command line").
        static const char* const accepted[] = {"nologo",      "incremental:no", "incremental", "opt:ref",
                                               "opt:icf",     "opt:noref",      "opt:noicf",   "dynamicbase",
                                               "nxcompat",    "largeaddressaware", "release",  "manifest:no",
                                               "manifest",    "machine:x64",    "machine:amd64", "errorreport:none",
                                               "errorreport:prompt", "errorreport:queue", "errorreport:send", "time",
                                               "highentropyva", "tsaware", "guard:no", "nocoffgrpinfo", "wx:no",
                                               "fixed:no", "allowisolation"};
        bool known = false;
        for (const char* name : accepted) known = known || flag == name;
        if (known) continue;
        const size_t colon = body.find(':');
        if (colon == std::string::npos) {
            fail("unknown flag: " + arg);
            return 1;
        }
        const std::string key = flag.substr(0, colon);
        const std::string value = body.substr(colon + 1);
        if (value.empty()) {
            fail("flag needs a value: " + arg);
            return 1;
        }
        uint64_t number = 0;
        if (key == "out") {
            out_path = value;
            have_out = true;
        } else if (key == "entry") {
            options.entry = value;
        } else if (key == "subsystem") {
            have_subsystem = true;
            const std::string sub = lower_ascii(value.substr(0, value.find(',')));
            if (sub == "console") options.subsystem = okayms::kSubsystemConsole;
            else if (sub == "windows") options.subsystem = okayms::kSubsystemWindowsGui;
            else {
                fail("subsystem must be CONSOLE or WINDOWS");
                return 1;
            }
        } else if (key == "libpath") {
            libpaths.push_back(value);
        } else if (key == "map") {
            map_path = value;
            want_map = true;
        } else if (key == "export") {
            options.exports.push_back(value);
        } else if (key == "def") {
            def_path = value;
        } else if (key == "implib") {
            implib_path = value;
        } else if (key == "include") {
            options.includes.push_back(value);
        } else if (key == "nodefaultlib") {
            options.no_default_library.push_back(value);
        } else if (key == "defaultlib") {
            inputs.push_back(value.find('.') == std::string::npos ? value + ".lib" : value);
        } else if (key == "delayload") {
            options.delay_load.push_back(value);
        } else if (key == "alternatename" && value.find('=') != std::string::npos) {
            options.alternate_names.push_back({value.substr(0, value.find('=')), value.substr(value.find('=') + 1)});
        } else if (key == "base" && parse_number(value, &number)) {
            options.image_base = number;
        } else if (key == "stack" && parse_number(value.substr(0, value.find(',')), &number)) {
            options.stack_reserve = number;
        } else if (key == "heap" && parse_number(value.substr(0, value.find(',')), &number)) {
            options.heap_reserve = number;
        } else if (key == "machine") {
            const std::string machine = lower_ascii(value);
            if (machine != "x64" && machine != "amd64") {
                fail("only /MACHINE:X64 is supported (ARM64 is planned)");
                return 1;
            }
        } else if (key == "version" || key == "pdb" || key == "pdbaltpath" || key == "manifestfile" ||
                   key == "manifestuac" || key == "ignore" || key == "natvis" || key == "ltcg" || key == "guard" ||
                   key == "opt" || key == "debugtype" || key == "filealign" || key == "merge" || key == "cetcompat" ||
                   key == "delay") {
            // Accepted; no effect yet (docs/platform/okaylink.md lists them).
        } else {
            fail("unknown flag: " + arg);
            return 1;
        }
    }
    // A DLL linked with no /SUBSYSTEM is marked WINDOWS (2), as link.exe marks it (the link.exe comparison job showed
    // its DLL with subsystem 2 where OkayLink wrote CONSOLE). The subsystem of a DLL is only a mark: the program that
    // loads it decides whether there is a console. GNU ld's command line keeps GNU's own default (link_gnu.cpp).
    if (!have_subsystem && options.dll) options.subsystem = okayms::kSubsystemWindowsGui;
    if (!have_out) {
        fail("missing /OUT:");
        return 1;
    }
    if (inputs.empty()) {
        fail("no input files");
        return 1;
    }
    // LIB, like link.exe: more directories for libraries named without a path (and for /DEFAULTLIB).
    if (const char* lib_env = std::getenv("LIB")) {
        std::string list = lib_env;
        size_t start = 0;
        while (start <= list.size()) {
            const size_t sep = list.find(';', start);
            const std::string dir = list.substr(start, sep == std::string::npos ? std::string::npos : sep - start);
            if (!dir.empty()) libpaths.push_back(dir);
            if (sep == std::string::npos) break;
            start = sep + 1;
        }
    }
    options.library_paths = libpaths;
    job.whole.assign(inputs.size(), 0);
    return run_job(job);
}

int main_gnu(const std::vector<std::string>& args) {
    const auto parsed = okayms::parse_gnu_link_args(args);
    if (!parsed.ok()) {
        fail(parsed.error);
        return 1;
    }
    const okayms::GnuLinkPlan& plan = parsed.value;
    if (plan.print_help) {
        std::cout << "okay-link (OkayLink) with GNU ld's command line: okay-link -flavor gnu [options] files...\n"
                     "The options are GNU ld's for Windows x64 (-o, -L, -l, -shared, --subsystem, --out-implib, ...);\n"
                     "docs/platform/okaylink.md lists them.\n";
        return 0;
    }
    if (plan.print_version) {
        std::cout << "OkayLink (okay-link) 2, GNU ld command line (i386pep: Windows x64 only)\n";
        if (plan.inputs.empty()) return 0;
    }
    Job job;
    job.options = plan.options;
    for (const okayms::GnuInput& input : plan.inputs) {
        job.inputs.push_back(input.path);
        job.whole.push_back(input.whole_archive ? 1 : 0);
    }
    job.out_path = plan.out_path;
    job.map_path = plan.map_path;
    job.want_map = !plan.map_path.empty();
    job.def_path = plan.def_path;
    job.implib_path = plan.implib_path;
    job.verbose = plan.verbose;
    job.gnu = true;
    if (plan.verbose)
        for (const std::string& note : plan.notes) std::cout << note << "\n";
    if (job.inputs.empty()) {
        fail("no input files");
        return 1;
    }
    return run_job(job);
}

int run_job(Job& job) {
    okayms::LinkOptions& options = job.options;
    const std::vector<std::string>& inputs = job.inputs;
    const std::vector<std::string>& libpaths = job.libpaths;
    const std::string& out_path = job.out_path;
    std::string& map_path = job.map_path;
    const std::string& def_path = job.def_path;
    std::string& implib_path = job.implib_path;
    const bool want_map = job.want_map;
    std::string verbose_text;
    std::string warning_text;
    if (job.verbose) options.verbose = &verbose_text;

    if (!def_path.empty()) {
        std::string error;
        const std::vector<uint8_t> bytes = read_file(def_path, &error);
        if (!error.empty()) {
            fail(error);
            return 1;
        }
        const auto def = okayms::parse_def(std::string(bytes.begin(), bytes.end()));
        if (!def.ok()) {
            fail(def_path + ": " + def.error);
            return 1;
        }
        if (!def.value.library.empty()) options.image_name = def.value.library;
        for (const okayms::DefExport& e : def.value.exports) {
            std::string spec = e.name;
            if (!e.internal.empty() && e.internal != e.name) spec += "=" + e.internal;
            if (e.ordinal != 0) spec += ",@" + std::to_string(e.ordinal);
            if (e.noname) spec += ",NONAME";
            if (e.data) spec += ",DATA";
            if (e.is_private) spec += ",PRIVATE";
            options.exports.push_back(spec);
        }
    }

    std::vector<okayms::ObjectFile> objects;
    std::vector<okayms::Archive> libraries;
    std::vector<std::string> seen_libraries;  // a library given twice (-lkernel32 ... -lkernel32) is read once
    std::vector<uint32_t> object_order;       // each object's and library's place on the command line
    std::vector<uint32_t> library_order;
    for (size_t index = 0; index < inputs.size(); ++index) {
        const std::string& name = inputs[index];
        std::string path = name;
        if (!file_exists(path)) {
            bool found = false;
            for (const std::string& dir : libpaths) {
                const std::string candidate = dir + "/" + name;
                if (file_exists(candidate)) {
                    path = candidate;
                    found = true;
                    break;
                }
            }
            if (!found) {
                fail("cannot find " + name);
                return 1;
            }
        }
        std::string error;
        std::vector<uint8_t> bytes = read_file(path, &error);
        if (!error.empty()) {
            fail(error);
            return 1;
        }
        if (bytes.size() >= 8 && std::memcmp(bytes.data(), "!<arch>\n", 8) == 0) {
            const bool whole = index < job.whole.size() && job.whole[index] != 0;
            bool repeated = false;
            for (const std::string& seen : seen_libraries) repeated = repeated || seen == path;
            if (repeated && !whole) continue;
            seen_libraries.push_back(path);
            // Members are read when the link needs them (round 3: a small program uses a part of the engine library).
            auto archive = okayms::read_archive_lazy(std::make_shared<const std::vector<uint8_t>>(std::move(bytes)));
            if (!archive.ok()) {
                fail(path + ": " + archive.error);
                return 1;
            }
            if (whole) {
                // GNU --whole-archive: every member that is an object is linked, needed or not.
                for (okayms::ArchiveMember& member : archive.value.members) {
                    okayms::decode_member(member);
                    if (member.is_import || !member.error.empty()) continue;
                    objects.push_back(member.object);
                    objects.back().origin = path + "(" + member.name + ")";
                    object_order.push_back(static_cast<uint32_t>(index));
                }
                if (repeated) continue;
            }
            libraries.push_back(std::move(archive.value));
            libraries.back().path = path;
            library_order.push_back(static_cast<uint32_t>(index));
        } else {
            auto object = okayms::read_coff(bytes.data(), bytes.size());
            if (!object.ok()) {
                fail(path + ": " + object.error);
                return 1;
            }
            objects.push_back(std::move(object.value));
            objects.back().origin = path;
            object_order.push_back(static_cast<uint32_t>(index));
        }
    }
    if (job.gnu) {
        options.object_order = std::move(object_order);
        options.library_order = std::move(library_order);
    }
    // Objects compiled with -flto hold GCC's own intermediate code, not machine code: OkayLink cannot link them.
    for (const okayms::ObjectFile& object : objects)
        for (const okayms::Section& section : object.sections)
            if (section.name.compare(0, 9, ".gnu.lto_") == 0) {
                fail(object.origin + " was compiled with -flto (GCC link-time optimisation): OkayLink cannot link it; build without -flto");
                return 1;
            }

    if (options.image_name.empty()) {
        const size_t slash = out_path.find_last_of("/\\");
        options.image_name = slash == std::string::npos ? out_path : out_path.substr(slash + 1);
    }
    if (want_map && map_path.empty()) {
        const size_t dot = out_path.find_last_of('.');
        map_path = (dot == std::string::npos ? out_path : out_path.substr(0, dot)) + ".map";
    }
    options.warnings = &warning_text;
    std::vector<std::string> linked_exports;
    options.exports_out = &linked_exports;
    std::string map_text;
    const auto image = okayms::link_with_owned_libraries(std::move(objects), std::move(libraries), options,
                                                   map_path.empty() ? nullptr : &map_text);
    if (!verbose_text.empty()) std::cout << verbose_text;
    if (!warning_text.empty()) {
        std::istringstream lines(warning_text);
        std::string line;
        while (std::getline(lines, line)) std::cerr << "okay-link: warning: " << line << "\n";
    }
    if (!image.ok()) {
        fail(image.error);
        return 1;
    }
    std::string error;
    if (!write_file(out_path, image.value, &error)) {
        fail(error);
        return 1;
    }
#ifndef _WIN32
    // A program, so it can be started like GNU ld's output (Wine and binfmt runners look at the mode).
    chmod(out_path.c_str(), 0755);
#endif
    if (!map_path.empty()) {
        std::ofstream map_out(map_path.c_str());
        if (!map_out) {
            fail("cannot write " + map_path);
            return 1;
        }
        map_out << map_text;
    }
    // An import library for the exports, as link.exe writes one (/IMPLIB:, or the output name with .lib for a DLL).
    if (!linked_exports.empty() && (options.dll || !implib_path.empty())) {
        if (implib_path.empty()) {
            const size_t dot = out_path.find_last_of('.');
            implib_path = (dot == std::string::npos ? out_path : out_path.substr(0, dot)) + ".lib";
        }
        okayms::DefFile def;
        def.library = options.image_name;
        for (const std::string& spec : linked_exports) {
            okayms::DefExport e;
            const std::string head = spec.substr(0, spec.find(','));
            e.name = head.substr(0, head.find('='));
            const std::string rest = lower_ascii(spec.find(',') == std::string::npos ? std::string() : spec.substr(spec.find(',')));
            e.data = rest.find(",data") != std::string::npos;
            e.noname = rest.find(",noname") != std::string::npos;
            e.is_private = rest.find(",private") != std::string::npos;
            const size_t at = rest.find(",@");
            if (at != std::string::npos) e.ordinal = static_cast<uint16_t>(std::atoi(rest.c_str() + at + 2));
            def.exports.push_back(e);
        }
        const auto lib = okayms::make_import_library(def);
        if (!lib.ok()) {
            fail("import library: " + lib.error);
            return 1;
        }
        const auto bytes = okayms::write_archive(lib.value);
        if (!bytes.ok() || !write_file(implib_path, bytes.value, &error)) {
            fail("cannot write " + implib_path);
            return 1;
        }
    }
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    std::vector<std::string> args;
    for (int i = 1; i < argc; ++i) args.push_back(argv[i]);
    const bool gnu = okayms::gnu_program_name(argc > 0 ? argv[0] : "") ||
                     (args.size() >= 2 && args[0] == "-flavor" && lower_ascii(args[1]) == "gnu");
    if (gnu) return main_gnu(args);
    if (args.size() >= 2 && args[0] == "-flavor") {
        if (lower_ascii(args[1]) != "link") {
            fail("unknown -flavor " + args[1] + " (gnu or link)");
            return 1;
        }
        args.erase(args.begin(), args.begin() + 2);
    }
    return main_msvc(args);
}
