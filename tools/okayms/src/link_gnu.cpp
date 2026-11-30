// OkayLink's GNU-ld-style command line (docs/platform/okaylink.md, "GNU ld's command line"). Written from the GNU ld
// manual (the option list, "Options Specific to i386 PE Targets", and "ld and WIN32 (cygwin/mingw)" for how -l finds a
// library on Windows targets) and from the command lines MinGW's g++ driver passes (`x86_64-w64-mingw32-g++ -v`). Our
// own code: no part of GNU ld was read or followed.

#include "okayms/link_gnu.hpp"

#include "okayms/file_io.hpp"

#include <cctype>
#include <cstdlib>
#include <cstring>

namespace okayms {
namespace {

bool parse_number(const std::string& text, uint64_t* out) {
    if (text.empty()) return false;
    char* end = nullptr;
    const unsigned long long value = std::strtoull(text.c_str(), &end, 0);
    if (end == text.c_str() || *end != '\0') return false;
    *out = value;
    return true;
}

// "6", "6.2" -> major, minor.
bool parse_version(const std::string& text, uint16_t* major, uint16_t* minor) {
    const size_t dot = text.find('.');
    uint64_t a = 0, b = 0;
    if (!parse_number(text.substr(0, dot), &a) || a > 0xFFFF) return false;
    if (dot != std::string::npos && (!parse_number(text.substr(dot + 1), &b) || b > 0xFFFF)) return false;
    *major = static_cast<uint16_t>(a);
    if (dot != std::string::npos) *minor = static_cast<uint16_t>(b);
    return true;
}

void read_response_words(const std::string& text, std::vector<std::string>* out) {
    std::string word;
    bool any = false;
    char quote = 0;
    for (size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (c == '\\' && i + 1 < text.size()) {
            word.push_back(text[++i]);
            any = true;
        } else if (quote != 0) {
            if (c == quote) quote = 0;
            else word.push_back(c);
        } else if (c == '\'' || c == '"') {
            quote = c;
            any = true;
        } else if (c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v') {
            if (any) out->push_back(word);
            word.clear();
            any = false;
        } else {
            word.push_back(c);
            any = true;
        }
    }
    if (any) out->push_back(word);
}

void expand_into(const std::vector<std::string>& args, std::vector<std::string>* out, int depth) {
    for (const std::string& arg : args) {
        if (arg.size() > 1 && arg[0] == '@' && depth < 16) {
            std::string error;
            const std::vector<uint8_t> bytes = read_file(arg.substr(1), &error);
            if (error.empty()) {
                std::vector<std::string> words;
                read_response_words(std::string(bytes.begin(), bytes.end()), &words);
                expand_into(words, out, depth + 1);
                continue;
            }
        }
        out->push_back(arg);
    }
}

// Long options (written with one or two dashes) that take a value, either as "--name=value" or as the next argument.
const char* const kWithValue[] = {"out-implib",  "subsystem",          "entry",  "image-base",
                                  "major-os-version", "minor-os-version", "major-subsystem-version",
                                  "minor-subsystem-version", "major-image-version", "minor-image-version",
                                  "stack", "heap", "file-alignment", "section-alignment", "Map", "plugin",
                                  "plugin-opt", "sysroot", "undefined", "require-defined", "output", "library",
                                  "library-path", "def", "exclude-libs", "build-id", "hash-style", "dll-search-prefix",
                                  "out-def", "output-def", "emit-relocs-for"};

// Accepted with no effect: OkayLink already does what they ask, or they do not change a Windows image it writes.
const char* const kIgnored[] = {
    "start-group", "end-group", "(", ")", "no-undefined", "gc-sections", "no-gc-sections", "enable-auto-image-base", "disable-auto-image-base", "as-needed", "no-as-needed", "insert-timestamp",
    "no-insert-timestamp", "enable-stdcall-fixup", "disable-stdcall-fixup", "exclude-all-symbols", "fatal-warnings",
    "no-fatal-warnings", "trace", "t", "demangle", "no-demangle", "large-address-aware", "eh-frame-hdr", "relax",
    "no-relax", "warn-common", "no-warn-mismatch", "no-keep-memory", "reduce-memory-overheads", "sort-common",
    "enable-long-section-names", "disable-long-section-names", "no-seh", "no-copy-dt-needed-entries",
    "allow-shlib-undefined", "no-allow-shlib-undefined", "enable-reloc-section"};

// Long options without a value that do something.
const char* const kFlags[] = {
    "shared", "dll", "static", "Bstatic", "dn", "non_shared", "Bdynamic", "dy", "call_shared", "whole-archive",
    "no-whole-archive", "dynamicbase", "disable-dynamicbase", "nxcompat", "disable-nxcompat", "high-entropy-va",
    "disable-high-entropy-va", "tsaware", "disable-tsaware", "no-isolation", "no-bind", "enable-auto-import",
    "enable-runtime-pseudo-reloc", "enable-runtime-pseudo-reloc-v2", "disable-auto-import",
    "disable-runtime-pseudo-reloc", "allow-multiple-definition", "verbose", "version", "help", "nostdlib",
    "export-all-symbols", "strip-all", "strip-debug", "s", "S"};

bool in_list(const char* const* list, size_t count, const std::string& name) {
    for (size_t i = 0; i < count; ++i)
        if (name == list[i]) return true;
    return false;
}

}  // namespace

std::vector<std::string> expand_gnu_response_files(const std::vector<std::string>& args) {
    std::vector<std::string> out;
    expand_into(args, &out, 0);
    return out;
}

bool gnu_program_name(const std::string& argv0) {
    const size_t slash = argv0.find_last_of("/\\");
    std::string base = lower_ascii(slash == std::string::npos ? argv0 : argv0.substr(slash + 1));
    if (base.size() > 4 && base.compare(base.size() - 4, 4, ".exe") == 0) base.resize(base.size() - 4);
    if (base == "ld" || base == "collect2" || base == "ld.okay" || base == "ld.bfd") return true;
    return base.size() > 3 && base.compare(base.size() - 3, 3, "-ld") == 0;
}

Result<GnuLinkPlan> parse_gnu_link_args(const std::vector<std::string>& raw) {
    using R = Result<GnuLinkPlan>;
    GnuLinkPlan plan;
    LinkOptions& o = plan.options;
    o.entry.clear();
    // GNU ld's defaults for PE+ images (what `objdump -p` shows on a program it links): OS version 4.0, subsystem
    // version 5.2, 2 MiB stack reserve, and dynamic base, NX and high-entropy addresses on.
    o.major_operating_system = 4;
    o.minor_operating_system = 0;
    o.major_subsystem = 5;
    o.minor_subsystem = 2;
    o.stack_reserve = 0x200000;
    o.dll_characteristics = 0x0040 | 0x0100 | 0x0020;
    o.exact_dll_characteristics = true;
    o.gnu_map = true;
    o.keep_dwarf = true;    // GNU ld keeps DWARF debug sections unless -s / -S
    o.keep_symbols = true;  // and writes a COFF symbol table unless -s
    bool image_base_given = false;
    bool static_mode = false;
    bool whole_archive = false;
    std::vector<std::string> search_dirs;  // -L folders; -l values are resolved at the end, so a later -L counts too
    struct Pending {
        bool library = false;
        std::string name;
        bool static_mode = false;
        bool whole = false;
    };
    std::vector<Pending> pending;

    const std::vector<std::string> args = expand_gnu_response_files(raw);
    size_t i = 0;
    auto next_value = [&](const std::string&, std::string* value) -> bool {
        if (i + 1 >= args.size()) return false;
        *value = args[++i];
        return true;
    };
    if (args.size() >= 2 && args[0] == "-flavor") i = 2;  // okay-link -flavor gnu ...
    for (; i < args.size(); ++i) {
        const std::string& arg = args[i];
        if (arg.empty()) continue;
        if (arg[0] != '-' || arg == "-") {
            pending.push_back({false, arg, static_mode, whole_archive});
            continue;
        }
        // A long option may be written with one dash (-shared, -Map=x): known long names are taken first, as ld does.
        const bool two_dashes = arg.compare(0, 2, "--") == 0;
        std::string name = arg.substr(two_dashes ? 2 : 1);
        const std::string bare = name.substr(0, name.find('='));
        const bool known_long = in_list(kWithValue, sizeof kWithValue / sizeof kWithValue[0], bare) ||
                                in_list(kFlags, sizeof kFlags / sizeof kFlags[0], bare) ||
                                in_list(kIgnored, sizeof kIgnored / sizeof kIgnored[0], bare);
        // Short options that take a value, glued or as the next argument.
        const char letter = arg.size() >= 2 ? arg[1] : '\0';
        if (!two_dashes && !known_long && std::strchr("oLlemuzT", letter) != nullptr) {
            std::string value = arg.substr(2);
            if (value.empty() && !next_value(arg, &value)) return R::fail("option " + arg + " needs a value");
            switch (letter) {
                case 'o': plan.out_path = value; break;
                case 'L': search_dirs.push_back(value); break;
                case 'l': pending.push_back({true, value, static_mode, whole_archive}); break;
                case 'e': o.entry = value; break;
                case 'u': o.includes.push_back(value); break;
                case 'm':
                    if (value != "i386pep") return R::fail("only the emulation i386pep (Windows x64) is supported, not " + value);
                    break;
                case 'z':
                    if (value == "muldefs") o.allow_multiple_definitions = true;
                    else return R::fail("unknown -z keyword: " + value);
                    break;
                case 'T': return R::fail("linker scripts (-T " + value + ") are not supported");
            }
            continue;
        }
        if (!two_dashes && arg.size() >= 2 && arg[1] == 'O' && arg.find_first_not_of("0123456789", 2) == std::string::npos) continue;  // -O1
        // Long options: value after '=' or in the next argument.
        std::string value;
        bool have_value = false;
        const size_t eq = name.find('=');
        if (eq != std::string::npos) {
            value = name.substr(eq + 1);
            name = name.substr(0, eq);
            have_value = true;
        }
        if (in_list(kWithValue, sizeof kWithValue / sizeof kWithValue[0], name)) {
            if (!have_value && name != "build-id" && !next_value(arg, &value)) return R::fail("option " + arg + " needs a value");
            uint64_t number = 0;
            if (name == "out-implib") plan.implib_path = value;
            else if (name == "output") plan.out_path = value;
            else if (name == "library") pending.push_back({true, value, static_mode, whole_archive});
            else if (name == "library-path") search_dirs.push_back(value);
            else if (name == "def") plan.def_path = value;
            else if (name == "entry") o.entry = value;
            else if (name == "undefined" || name == "require-defined") o.includes.push_back(value);
            else if (name == "Map") plan.map_path = value;
            else if (name == "subsystem") {
                // windows | console [:major[.minor]]
                const size_t colon = value.find(':');
                const std::string kind = lower_ascii(value.substr(0, colon));
                if (kind == "windows") o.subsystem = kSubsystemWindowsGui;
                else if (kind == "console") o.subsystem = kSubsystemConsole;
                else return R::fail("subsystem must be windows or console, not " + value);
                if (colon != std::string::npos && !parse_version(value.substr(colon + 1), &o.major_subsystem, &o.minor_subsystem))
                    return R::fail("bad subsystem version in " + value);
            } else if (name == "image-base") {
                if (!parse_number(value, &number)) return R::fail("bad --image-base value " + value);
                o.image_base = number;
                image_base_given = true;
            } else if (name == "stack" || name == "heap") {
                const size_t comma = value.find(',');
                uint64_t commit = 0;
                if (!parse_number(value.substr(0, comma), &number) ||
                    (comma != std::string::npos && !parse_number(value.substr(comma + 1), &commit)))
                    return R::fail("bad --" + name + " value " + value);
                if (name == "stack") {
                    o.stack_reserve = number;
                    if (comma != std::string::npos) o.stack_commit = commit;
                } else {
                    o.heap_reserve = number;
                    if (comma != std::string::npos) o.heap_commit = commit;
                }
            } else if (name == "file-alignment" || name == "section-alignment") {
                if (!parse_number(value, &number) || number > 0x10000000u) return R::fail("bad --" + name + " value " + value);
                (name == "file-alignment" ? o.file_alignment : o.section_alignment) = static_cast<uint32_t>(number);
            } else if (name.compare(0, 6, "major-") == 0 || name.compare(0, 6, "minor-") == 0) {
                if (!parse_number(value, &number) || number > 0xFFFF) return R::fail("bad --" + name + " value " + value);
                const uint16_t v = static_cast<uint16_t>(number);
                if (name == "major-os-version") o.major_operating_system = v;
                else if (name == "minor-os-version") o.minor_operating_system = v;
                else if (name == "major-subsystem-version") o.major_subsystem = v;
                else if (name == "minor-subsystem-version") o.minor_subsystem = v;
                else if (name == "major-image-version") o.major_image = v;
                else o.minor_image = v;
            } else if (name == "plugin" || name == "plugin-opt" || name == "sysroot" || name == "build-id" ||
                       name == "hash-style" || name == "exclude-libs" || name == "dll-search-prefix") {
                // The LTO plugin is not used (objects with LTO data are refused when they are read); the others do
                // not change a Windows image.
                plan.notes.push_back("ignored " + arg);
            } else {
                return R::fail("option " + arg + " is not supported yet");
            }
            continue;
        }
        if (have_value) return R::fail("option " + arg + " takes no value");
        if (name == "shared" || name == "dll") {
            o.dll = true;
        } else if (name == "static" || name == "Bstatic" || name == "dn" || name == "non_shared") {
            static_mode = true;
        } else if (name == "Bdynamic" || name == "dy" || name == "call_shared") {
            static_mode = false;
        } else if (name == "whole-archive") {
            whole_archive = true;
        } else if (name == "no-whole-archive") {
            whole_archive = false;
        } else if (name == "dynamicbase") {
            o.dll_characteristics |= 0x0040;
        } else if (name == "disable-dynamicbase") {
            o.dll_characteristics &= static_cast<uint16_t>(~0x0040u & ~0x0020u);  // high entropy needs dynamic base
        } else if (name == "nxcompat") {
            o.dll_characteristics |= 0x0100;
        } else if (name == "disable-nxcompat") {
            o.dll_characteristics &= static_cast<uint16_t>(~0x0100u);
        } else if (name == "high-entropy-va") {
            o.dll_characteristics |= 0x0020;
        } else if (name == "disable-high-entropy-va") {
            o.dll_characteristics &= static_cast<uint16_t>(~0x0020u);
        } else if (name == "tsaware") {
            o.dll_characteristics |= 0x8000;
        } else if (name == "disable-tsaware") {
            o.dll_characteristics &= static_cast<uint16_t>(~0x8000u);
        } else if (name == "no-isolation") {
            o.dll_characteristics |= 0x0200;
        } else if (name == "no-bind") {
            o.dll_characteristics |= 0x0800;
        } else if (name == "enable-auto-import" || name == "enable-runtime-pseudo-reloc" ||
                   name == "enable-runtime-pseudo-reloc-v2") {
            o.auto_import = true;
        } else if (name == "disable-auto-import" || name == "disable-runtime-pseudo-reloc") {
            o.auto_import = false;
        } else if (name == "strip-all" || name == "s") {
            o.keep_dwarf = false;  // -s: no symbol table and no DWARF
            o.keep_symbols = false;
        } else if (name == "strip-debug" || name == "S") {
            o.keep_dwarf = false;  // -S: no DWARF; the symbol table stays
        } else if (name == "allow-multiple-definition") {
            o.allow_multiple_definitions = true;
        } else if (name == "verbose") {
            plan.verbose = true;
        } else if (name == "v" || name == "version" || name == "V") {
            plan.print_version = true;
        } else if (name == "help") {
            plan.print_help = true;
        } else if (name == "nostdlib") {
            // Only -L folders are searched anyway: OkayLink has no built-in library folders.
        } else if (name == "export-all-symbols") {
            return R::fail("--export-all-symbols is not supported yet: export with __declspec(dllexport) or a .def file");
        } else if (in_list(kIgnored, sizeof kIgnored / sizeof kIgnored[0], name)) {
            plan.notes.push_back("ignored " + arg);
        } else {
            return R::fail("unknown option " + arg);
        }
    }
    if (o.dll && !image_base_given) o.image_base = 0x180000000ULL;

    // -l: GNU ld's search order for Windows targets ("ld and WIN32"): every -L folder in order, and in each folder the
    // names below in order; the first that exists is used.
    for (const Pending& p : pending) {
        if (!p.library) {
            const std::string lower = lower_ascii(p.name);
            if (lower.size() > 4 && lower.compare(lower.size() - 4, 4, ".def") == 0) {
                if (!plan.def_path.empty() && plan.def_path != p.name) return R::fail("two .def files: " + plan.def_path + " and " + p.name);
                plan.def_path = p.name;
                continue;
            }
            if (!file_exists(p.name)) return R::fail("cannot find " + p.name);
            plan.inputs.push_back({p.name, p.whole});
            continue;
        }
        std::vector<std::string> names;
        if (!p.name.empty() && p.name[0] == ':') {
            names.push_back(p.name.substr(1));
        } else if (p.static_mode) {
            names = {"lib" + p.name + ".a", p.name + ".lib"};
        } else {
            names = {"lib" + p.name + ".dll.a", p.name + ".dll.a", "lib" + p.name + ".a", p.name + ".lib",
                     "lib" + p.name + ".dll", p.name + ".dll"};
        }
        std::string found;
        for (const std::string& dir : search_dirs) {
            for (const std::string& file : names) {
                const std::string candidate = dir + "/" + file;
                if (file_exists(candidate)) {
                    found = candidate;
                    break;
                }
            }
            if (!found.empty()) break;
        }
        if (found.empty()) return R::fail("cannot find -l" + p.name + " (looked for " + names[0] + " in the -L folders)");
        const std::string lower = lower_ascii(found);
        if (lower.size() > 4 && lower.compare(lower.size() - 4, 4, ".dll") == 0)
            return R::fail("-l" + p.name + " found the DLL " + found + ": linking directly to a DLL is not supported (use its import library)");
        plan.inputs.push_back({found, p.whole});
    }
    o.library_paths = search_dirs;
    return R::success(std::move(plan));
}

}  // namespace okayms
