#include "okayms/link.hpp"

#include "okayms/archive.hpp"
#include "okayms/file_io.hpp"
#include "okayms/link_delay.hpp"
#include "okayms/link_rsrc.hpp"
#include "okayms/link_target.hpp"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cctype>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <set>

namespace okayms {
namespace {

constexpr uint16_t kFileExecutable = 0x0002;
constexpr uint16_t kFileLargeAddress = 0x0020;
constexpr uint16_t kRelAbsolute = 0;
constexpr uint32_t kAlignMask = 0x00F00000u;
constexpr uint32_t kImageFlagDrop = kAlignMask | kScnLnkInfo | kScnLnkRemove | kScnLnkComdat | 0x01000000u | 0x8u;

uint32_t read_u32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}
void write_u32(uint8_t* p, uint32_t value) {
    for (int i = 0; i < 4; ++i) p[i] = static_cast<uint8_t>(value >> (8 * i));
}
void write_u64(uint8_t* p, uint64_t value) {
    for (int i = 0; i < 8; ++i) p[i] = static_cast<uint8_t>(value >> (8 * i));
}

bool power_of_two(uint32_t value) {
    return value != 0 && (value & (value - 1u)) == 0;
}

bool align_up(uint32_t value, uint32_t align, uint32_t* out, std::string* error) {
    if (!power_of_two(align)) {
        *error = "alignment is not a power of two";
        return false;
    }
    const uint32_t mask = align - 1u;
    if (value > 0xFFFFFFFFu - mask) {
        *error = "alignment overflow";
        return false;
    }
    *out = (value + mask) & ~mask;
    return true;
}

// PE Format section flags: a zero alignment nibble means 16 bytes.
bool contribution_alignment(uint32_t characteristics, uint32_t* align, std::string* error) {
    const uint32_t nibble = (characteristics >> 20) & 0xFu;
    if (nibble == 0) {
        *align = 16;
        return true;
    }
    if (nibble > 14) {
        *error = "invalid section alignment";
        return false;
    }
    *align = 1u << (nibble - 1u);
    return true;
}

struct OutSection {
    std::string name;
    bool dwarf = false;  // DWARF debug data (round 3): no base relocations, a long name through the string table
    uint32_t characteristics = 0;
    std::vector<uint8_t> bytes;
    uint32_t virtual_size = 0;
    bool any_data = false;
    uint32_t rva = 0;
    uint32_t raw_pointer = 0;
    uint32_t raw_size = 0;
    // False for a section with no bytes and no size (every contribution was empty): it gets no section header and no
    // address range of its own (see the layout in link_image).
    bool listed = true;
};

struct Placed {
    bool defined = false;
    bool absolute = false;
    // `offset` is an RVA (the symbol is not in a section: __ImageBase, the image's own start).
    bool image_relative = false;
    // The object that defines the symbol (an index into the objects), or -1 for one the linker made.
    int32_t object = -1;
    uint32_t out_section = 0;
    uint32_t offset = 0;
    uint32_t absolute_value = 0;
    uint16_t type = 0;  // the COFF symbol type (0x20: a function), for the image's symbol table
};

struct Contrib {
    bool present = false;
    uint32_t out_section = 0;
    uint32_t offset = 0;
};

struct ImportSlot {
    std::string name;
    uint16_t hint = 0;
    uint32_t hint_at = 0;
    uint32_t ilt_at = 0;
    uint32_t iat_at = 0;
    uint32_t thunk_at = 0;
    bool data = false;  // a variable: no call stub, only __imp_name
    bool by_ordinal = false;
    uint16_t ordinal = 0;
};

struct ImportGroup {
    std::string dll;
    uint32_t desc_at = 0;
    uint32_t ilt_at = 0;
    uint32_t name_at = 0;
    std::vector<ImportSlot> slots;
};

// One export, from link.exe's /EXPORT syntax (also .drectve and .def entries):
// name[=internal][,@ordinal[,NONAME]][,DATA][,PRIVATE]. An internal name with a '.' ("other.dll's func" written
// other.func) is a forwarder ("PE Format", "Export Address Table": the entry points at a string in the export section).
struct ExportEntry {
    std::string name;      // the name programs import
    std::string internal;  // the symbol it stands for (or the forwarder text)
    uint32_t ordinal = 0;  // 0 until given or assigned
    bool noname = false;
    bool data = false;
    bool forwarder = false;
};

struct ExportLayout {
    uint32_t functions_at = 0;
    uint32_t names_at = 0;
    uint32_t ordinals_at = 0;
    uint32_t dll_name_at = 0;
    uint32_t base = 1;
    uint32_t function_count = 0;
    std::vector<ExportEntry> entries;  // sorted by name
    std::vector<uint32_t> name_at;     // per entry; 0 for NONAME
    std::vector<uint32_t> forward_at;  // per entry; the forwarder string
    std::vector<size_t> named;         // the entries that have a name, in name order
    std::string dll_name;
    uint32_t size = 0;
    bool any_forwarder = false;
};

bool parse_export(const std::string& spec, ExportEntry* out, std::string* error) {
    std::vector<std::string> parts;
    size_t start = 0;
    for (;;) {
        const size_t comma = spec.find(',', start);
        parts.push_back(spec.substr(start, comma == std::string::npos ? std::string::npos : comma - start));
        if (comma == std::string::npos) break;
        start = comma + 1;
    }
    ExportEntry e;
    const std::string& head = parts[0];
    const size_t eq = head.find('=');
    e.name = head.substr(0, eq);
    e.internal = eq == std::string::npos ? e.name : head.substr(eq + 1);
    if (e.name.empty() || e.internal.empty()) {
        *error = "bad export: " + spec;
        return false;
    }
    e.forwarder = e.internal.find('.') != std::string::npos;
    for (size_t i = 1; i < parts.size(); ++i) {
        std::string word = parts[i];
        for (char& c : word) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        if (!word.empty() && word[0] == '@') {
            uint32_t ordinal = 0;
            for (size_t k = 1; k < word.size(); ++k) {
                if (word[k] < '0' || word[k] > '9' || ordinal > 65535) {
                    *error = "bad export ordinal: " + spec;
                    return false;
                }
                ordinal = ordinal * 10u + static_cast<uint32_t>(word[k] - '0');
            }
            if (ordinal == 0 || ordinal > 65535) {
                *error = "bad export ordinal: " + spec;
                return false;
            }
            e.ordinal = ordinal;
        } else if (word == "NONAME") {
            e.noname = true;
        } else if (word == "DATA") {
            e.data = true;
        } else if (word == "PRIVATE" || word.empty()) {
        } else {
            *error = "bad export option " + parts[i] + " in " + spec;
            return false;
        }
    }
    *out = e;
    return true;
}

// Where an input section goes in the image: the image section's name and the key that orders the contributions to it.
// Microsoft's rule ("PE Format", "Grouped Sections (Object Only)"): the name is the part before a '$' and the
// contributions are ordered by the text after it. GNU's tools for Windows (MinGW gcc and gas) add their own naming,
// which OkayLink reads so their objects link (written from what those objects contain, not from GNU ld):
//  - ".text.startup", ".text.unlikely", ".rdata.foo", ".data.rel.ro": the part before the second '.' is the image
//    section (gcc's -ffunction-sections style names);
//  - ".ctors" / ".dtors" and ".ctors.NNNNN" (a constructor priority): the image sections ".ctors" and ".dtors", the plain
//    ones before the numbered ones, the numbered ones by name, between the list head and end the linker adds
//    (gnu_lists below);
//  - ".gcc_except_table" (the C++ exception tables gcc's personality routine reads): read-only data, ".rdata";
//  - ".debug_*" and ".zdebug_*" (DWARF): `dwarf` is set. Round 3: kept like GNU ld keeps them (LinkOptions::keep_dwarf),
//    each in an image section of its own full name, after the others; otherwise dropped. CodeView's ".debug$S" and
//    ".debug$T" are always dropped (there is no PDB writer).
// `drop` is set for a section that is not copied into the image.
// `grouped` is set when the name has a '$': the contributions are in the order of their full names, so a plain ".tls"
// comes before ".tls$" (a '$' with nothing after it) although both keys are empty (the MSVC runtime's `_tls_start` is
// in ".tls" and cl puts thread_local variables in ".tls$").
struct Placement {
    std::string image;
    std::string key;
    bool grouped = false;
    bool drop = false;
    bool dwarf = false;
};
Placement place_section(const std::string& name) {
    Placement p;
    const size_t dollar = name.find('$');
    if (dollar != std::string::npos) {
        p.image = name.substr(0, dollar);
        p.key = name.substr(dollar + 1);
        p.grouped = true;
    } else {
        p.image = name;
    }
    if (p.image.compare(0, 7, ".debug$") == 0 || name.compare(0, 7, ".debug$") == 0) {
        p.drop = true;
        return p;
    }
    if (p.image.compare(0, 7, ".debug_") == 0 || p.image.compare(0, 8, ".zdebug_") == 0) {
        p.drop = true;  // unless DWARF is kept (link_image)
        p.dwarf = true;
        // The image section is the name before any '$' (GCC writes the DWARF of an inline function as a COMDAT
        // ".debug_frame$<function>"; all of them go into ".debug_frame"), ordered by the text after it, like any
        // grouped section. Round 3: the editor had thousands of ".debug_frame$..." image sections before this.
        p.image = dollar == std::string::npos ? name : name.substr(0, dollar);
        return p;
    }
    if (dollar == std::string::npos) {
        if (name == ".gcc_except_table" || name.compare(0, 18, ".gcc_except_table.") == 0) {
            p.image = ".rdata";
            p.key = "~gcc_except_table";
            return p;
        }
        if (name.compare(0, 6, ".ctors") == 0 || name.compare(0, 6, ".dtors") == 0) {
            p.image = name.substr(0, 6);
            p.key = name.size() == 6 ? "B" : "C" + name.substr(6);
            return p;
        }
        const size_t second = name.find('.', 1);
        if (second != std::string::npos && name[0] == '.') {
            p.image = name.substr(0, second);
            p.key = name.substr(second);
        }
    }
    return p;
}

}  // namespace

namespace {

// The file name part of a path, lower case, with ".lib" added when there is no extension: how two library names are
// compared (/DEFAULTLIB:LIBCMT and libcmt.lib are one library).
std::string library_key(const std::string& path) {
    const size_t slash = path.find_last_of("/\\");
    std::string base = lower_ascii(slash == std::string::npos ? path : path.substr(slash + 1));
    if (base.find('.') == std::string::npos) base += ".lib";
    return base;
}

// The words of a .drectve section: blanks separate them and double quotes may group one ("PE Format", ".drectve
// Section": linker options as they would be typed on the command line). A quote inside a word (-export:"name",data)
// is removed and the word goes on.
std::vector<std::string> directive_words(const Section& section) {
    std::vector<std::string> words;
    std::string word;
    bool quoted = false;
    bool any = false;
    size_t begin = 0;
    // A UTF-8 byte-order mark may start the text.
    if (section.data.size() >= 3 && section.data[0] == 0xEF && section.data[1] == 0xBB && section.data[2] == 0xBF) begin = 3;
    for (size_t i = begin; i < section.data.size(); ++i) {
        const char c = static_cast<char>(section.data[i]);
        if (c == '\0') break;
        if (c == '"') {
            quoted = !quoted;
            any = true;
            continue;
        }
        if (!quoted && (c == ' ' || c == '\t' || c == '\r' || c == '\n')) {
            if (any) words.push_back(word);
            word.clear();
            any = false;
            continue;
        }
        word.push_back(c);
        any = true;
    }
    if (any) words.push_back(word);
    return words;
}

// The alternate symbol of a weak external ("PE Format", "Auxiliary Format 3: Weak Externals"): the symbol its tag
// index names, or null. `characteristics` receives the search rule (1 no library search, 2 search libraries, 3 alias).
const Symbol* weak_alternate(const ObjectFile& object, const Symbol& weak, uint32_t* characteristics) {
    if (weak.aux.size() < 8) return nullptr;
    const uint32_t tag = read_u32(weak.aux.data());
    *characteristics = read_u32(weak.aux.data() + 4);
    uint32_t raw = 0;
    for (const Symbol& symbol : object.symbols) {
        if (raw == tag) return &symbol;
        raw += 1u + static_cast<uint32_t>(symbol.aux.size() / 18u);
        if (raw > tag) return nullptr;
    }
    return nullptr;
}

std::string relocation_place(const ObjectFile& object, const Section& section) {
    return (object.origin.empty() ? std::string("an object") : object.origin) + ", section " + section.name;
}

}  // namespace

namespace {
Result<std::vector<uint8_t>> link_image(std::vector<ObjectFile> objects_in, LinkOptions options, std::string* map_text);
}  // namespace

// Pulling archive members, like link.exe's documented library search: every symbol still undefined is looked up in
// the libraries in the order they were given (then the /DEFAULTLIB libraries in the order objects named them), and the
// first member that defines it is added, with what that member needs in turn. A short import member becomes an import
// (the linker writes the import table); GNU's long import form is ordinary objects. Each object's .drectve options are
// read as it is added: /DEFAULTLIB (a library searched after the given ones), /EXPORT, /INCLUDE, /ALTERNATENAME,
// /NODEFAULTLIB; the others are listed in the /VERBOSE trace and otherwise ignored. A reference to __imp_X that no
// library provides looks for X instead (link.exe's "locally defined symbol imported": the linker then makes the
// pointer __imp_X itself). Our own code, from the PE Format's archive and .drectve sections and Microsoft's
// documentation of the link.exe options.
namespace {
Result<std::vector<uint8_t>> link_libraries_impl(std::vector<ObjectFile> objects, const std::vector<Archive>& libraries,
                                                 bool may_move, LinkOptions options, std::string* map_text);
}  // namespace

Result<std::vector<uint8_t>> link_with_libraries(std::vector<ObjectFile> objects, const std::vector<Archive>& libraries,
                                                 LinkOptions options, std::string* map_text) {
    return link_libraries_impl(std::move(objects), libraries, false, std::move(options), map_text);
}

Result<std::vector<uint8_t>> link_with_owned_libraries(std::vector<ObjectFile> objects, std::vector<Archive>&& libraries,
                                                       LinkOptions options, std::string* map_text) {
    const std::vector<Archive> owned = std::move(libraries);
    return link_libraries_impl(std::move(objects), owned, true, std::move(options), map_text);
}

namespace {
// may_move: the libraries belong to this call, so a member that is pulled is moved into the program instead of copied.
Result<std::vector<uint8_t>> link_libraries_impl(std::vector<ObjectFile> objects, const std::vector<Archive>& libraries,
                                                 bool may_move, LinkOptions options, std::string* map_text) {
    std::vector<const Archive*> libs;
    std::vector<std::unique_ptr<Archive>> loaded;  // /DEFAULTLIB libraries read here
    std::set<std::string> lib_keys;
    std::map<std::string, std::vector<std::pair<size_t, size_t>>> providers;  // symbol -> (library, member), in order
    std::vector<std::vector<char>> taken;
    std::set<std::string> defined;
    std::map<std::string, std::string> unresolved;  // symbol -> who referenced it first
    std::vector<std::pair<std::string, std::string>> queue;  // (symbol, who references it)
    std::vector<std::string> pending_libs;  // /DEFAULTLIB names, in the order they were met
    std::set<std::string> no_default;
    for (const std::string& name : options.no_default_library) no_default.insert(library_key(name));
    auto log = [&](const std::string& line) {
        if (options.verbose != nullptr) *options.verbose += line + "\n";
    };
    std::set<std::string> delay_set;
    for (const std::string& name : options.delay_load) delay_set.insert(lower_ascii(name));
    auto is_delay_loaded = [&](const std::string& dll) { return !delay_set.empty() && delay_set.count(lower_ascii(dll)) != 0; };
    auto add_library = [&](const Archive* library) {
        const size_t li = libs.size();
        libs.push_back(library);
        taken.emplace_back(library->members.size(), 0);
        if (!library->path.empty()) lib_keys.insert(library_key(library->path));
        // What each member defines: its own symbols, or for a member not read yet (read_archive_lazy) the archive's
        // index. Each symbol's providers stay in member order (the first member that defines it is pulled).
        std::vector<std::pair<size_t, std::string>> names;
        for (size_t mi = 0; mi < library->members.size(); ++mi)
            if (!library->members[mi].pending)
                for (const std::string& name : member_symbols(library->members[mi])) names.push_back({mi, name});
        for (const auto& entry : library->index)
            if (entry.second < library->members.size() && library->members[entry.second].pending) names.push_back({entry.second, entry.first});
        std::stable_sort(names.begin(), names.end(),
                         [](const std::pair<size_t, std::string>& a, const std::pair<size_t, std::string>& b) { return a.first < b.first; });
        for (const auto& entry : names) providers[entry.second].push_back({li, entry.first});
        // Symbols that were missing may be in this library.
        for (const auto& item : unresolved) queue.push_back(item);
        unresolved.clear();
    };
    auto read_directives = [&](ObjectFile& object) {
        for (const Section& section : object.sections) {
            if (section.name != ".drectve") continue;
            for (const std::string& word : directive_words(section)) {
                if (word.size() < 2 || (word[0] != '/' && word[0] != '-')) {
                    log("  " + object.origin + ": .drectve word ignored: " + word);
                    continue;
                }
                const std::string body = word.substr(1);
                const size_t colon = body.find(':');
                const std::string key = lower_ascii(body.substr(0, colon));
                const std::string value = colon == std::string::npos ? std::string() : body.substr(colon + 1);
                if (key == "defaultlib" && !value.empty()) {
                    pending_libs.push_back(value);
                } else if (key == "nodefaultlib") {
                    if (value.empty()) options.no_default_libraries = true;
                    else no_default.insert(library_key(value));
                } else if (key == "export" && !value.empty()) {
                    if (std::find(options.exports.begin(), options.exports.end(), value) == options.exports.end())
                        options.exports.push_back(value);
                } else if (key == "delayload" && !value.empty()) {
                    delay_set.insert(lower_ascii(value));
                    options.delay_load.push_back(value);
                } else if (key == "include" && !value.empty()) {
                    queue.push_back({value, object.origin + " (.drectve /INCLUDE)"});
                } else if (key == "aligncomm" && value.find(',') != std::string::npos) {
                    // GNU's -aligncomm:name,log2: the alignment of a common symbol.
                    const unsigned shift = static_cast<unsigned>(std::atoi(value.substr(value.find(',') + 1).c_str()));
                    if (shift < 14) options.common_alignments.push_back({value.substr(0, value.find(',')), 1u << shift});
                } else if (key == "alternatename" && value.find('=') != std::string::npos) {
                    options.alternate_names.push_back({value.substr(0, value.find('=')), value.substr(value.find('=') + 1)});
                } else {
                    log("  " + object.origin + ": .drectve option ignored: " + word);
                }
            }
        }
    };
    auto add_object = [&](ObjectFile& object) {
        read_directives(object);
        for (const Symbol& symbol : object.symbols) {
            // A common symbol (undefined with a size) is given space by the linker if nothing defines it: it
            // does not pull a library member.
            if (symbol.storage == kClassExternal &&
                (symbol.section > 0 || symbol.section == kSectionAbsolute || (symbol.section == 0 && symbol.value != 0))) {
                defined.insert(symbol.name);
            } else if (symbol.storage == kClassWeakExternal) {
                uint32_t rule = 0;
                const Symbol* alt = weak_alternate(object, symbol, &rule);
                // A weak definition (its alternate is defined here) satisfies references; one whose rule asks for a
                // library search is looked up.
                if (alt != nullptr && (alt->section > 0 || alt->section == kSectionAbsolute)) defined.insert(symbol.name);
                else if (rule == 2) queue.push_back({symbol.name, object.origin});
            }
        }
        for (const Symbol& symbol : object.symbols)
            if (symbol.storage == kClassExternal && symbol.section == kSectionUndefined && !symbol.name.empty())
                queue.push_back({symbol.name, object.origin});
    };
    auto load_default_libraries = [&]() -> std::string {
        bool added = false;
        while (!pending_libs.empty()) {
            const std::string name = pending_libs.front();
            pending_libs.erase(pending_libs.begin());
            const std::string key = library_key(name);
            if (options.no_default_libraries || no_default.count(key) != 0 || lib_keys.count(key) != 0) continue;
            std::string file = name;
            if (file.find('.') == std::string::npos) file += ".lib";
            std::vector<std::string> candidates{file};
            for (const std::string& dir : options.library_paths) candidates.push_back(dir + "/" + file);
            std::string found;
            for (const std::string& path : candidates) {
                std::ifstream probe(path.c_str(), std::ios::binary);
                if (probe) {
                    found = path;
                    break;
                }
            }
            if (found.empty()) return "cannot open the default library " + file + " (named by a .drectve /DEFAULTLIB)";
            std::ifstream in(found.c_str(), std::ios::binary);
            const std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            auto archive = read_archive(bytes.data(), bytes.size());
            if (!archive.ok()) return found + ": " + archive.error;
            loaded.push_back(std::unique_ptr<Archive>(new Archive(std::move(archive.value))));
            loaded.back()->path = found;
            log("default library " + found);
            add_library(loaded.back().get());
            added = true;
        }
        (void)added;
        return std::string();
    };

    // Round 3: GNU ld's load order (LinkOptions::object_order): each object's place on the command line, an archive
    // member at its archive's place, ties in the order they were added. Only used when the driver gives the order.
    const bool gnu_order = !options.object_order.empty() && options.object_order.size() == objects.size();
    std::vector<std::pair<uint64_t, uint64_t>> load_key;
    if (gnu_order)
        for (size_t i = 0; i < objects.size(); ++i) load_key.push_back({options.object_order[i], i});
    for (const Archive& library : libraries) add_library(&library);
    for (const char* name : {"__CTOR_LIST__", "__DTOR_LIST__", "__ImageBase", "__image_base__"}) defined.insert(name);
    for (ObjectFile& object : objects) add_object(object);
    for (const ImportedSymbol& imported : options.imports) {
        if (!imported.data) defined.insert(imported.name);
        defined.insert("__imp_" + imported.name);
    }
    if (options.entry.empty() && !options.no_entry) {
        // No /ENTRY: link.exe's choice by subsystem (its documented defaults), GNU's names after Microsoft's.
        std::vector<std::string> candidates{"entry"};
        if (options.dll) candidates.insert(candidates.end(), {"_DllMainCRTStartup", "DllMainCRTStartup"});
        else if (options.subsystem == kSubsystemWindowsGui) candidates.insert(candidates.end(), {"WinMainCRTStartup", "wWinMainCRTStartup"});
        else candidates.insert(candidates.end(), {"mainCRTStartup", "wmainCRTStartup"});
        for (const std::string& name : candidates)
            if (defined.count(name) != 0 || providers.count(name) != 0) {
                options.entry = name;
                break;
            }
        if (options.entry.empty()) options.entry = candidates[1];
        log("entry point " + options.entry);
    }
    if (!options.entry.empty() && !options.no_entry) queue.push_back({options.entry, "the entry point (/ENTRY)"});
    for (const std::string& name : options.includes) queue.push_back({name, "/INCLUDE"});
    for (;;) {
        const std::string lib_error = load_default_libraries();
        if (!lib_error.empty()) return Result<std::vector<uint8_t>>::fail(lib_error);
        if (queue.empty()) break;
        const std::pair<std::string, std::string> want = queue.back();
        queue.pop_back();
        if (defined.count(want.first) != 0) continue;
        const auto found = providers.find(want.first);
        bool pulled = false;
        if (found != providers.end()) {
            for (const auto& at : found->second) {
                if (taken[at.first][at.second]) continue;
                const Archive& library = *libs[at.first];
                const ArchiveMember& member = library.members[at.second];
                if (member.pending) {
                    // Read now (read_archive_lazy). The index said it defines the symbol; a member that cannot be read
                    // or does not define it after all (an index entry for a common symbol) is not pulled for it.
                    ArchiveMember& lazy = const_cast<ArchiveMember&>(member);
                    decode_member(lazy);
                }
                if (!member.error.empty()) continue;
                if (!member.is_import) {
                    const std::vector<std::string> names = member_symbols(member);
                    if (std::find(names.begin(), names.end(), want.first) == names.end()) continue;
                }
                taken[at.first][at.second] = 1;
                const std::string lib_name = library.path.empty() ? std::string("library") : library.path;
                log("pulled " + lib_name + "(" + member.name + ") for " + want.first + ", referenced by " + want.second);
                if (member.is_import) {
                    if (member.import.machine != kMachineAmd64) {
                        return Result<std::vector<uint8_t>>::fail("archive member " + lib_name + "(" + member.name +
                                                                  ") is not for AMD64");
                    }
                    ImportedSymbol imported;
                    if (member.import.name_type == kImportByOrdinal) {
                        if (member.import.hint_or_ordinal == 0) {
                            return Result<std::vector<uint8_t>>::fail("import by ordinal 0 (" + member.import.symbol + " in " +
                                                                      member.import.dll + ")");
                        }
                        imported.by_ordinal = true;
                        imported.ordinal = member.import.hint_or_ordinal;
                    }
                    imported.dll = member.import.dll;
                    imported.name = member.import.symbol;
                    imported.hint = member.import.hint_or_ordinal;
                    imported.data = member.import.import_type != kImportCode;
                    if (is_delay_loaded(imported.dll) && imported.data) {
                        return Result<std::vector<uint8_t>>::fail("cannot delay-load " + imported.dll + ": " + imported.name +
                                                                  " is a variable (data imports cannot be delay-loaded)");
                    }
                    if (is_delay_loaded(imported.dll)) {
                        // /DELAYLOAD: the import goes into the delay-load table (link_delay.cpp), whose shared thunk
                        // calls the runtime's __delayLoadHelper2.
                        if (options.delay_imports.empty()) queue.push_back({"__delayLoadHelper2", "/DELAYLOAD:" + imported.dll});
                        options.delay_imports.push_back(std::move(imported));
                    } else {
                        options.imports.push_back(std::move(imported));
                    }
                    for (const std::string& name : member_symbols(member)) defined.insert(name);
                } else {
                    if (member.object.machine != kMachineAmd64) {
                        return Result<std::vector<uint8_t>>::fail("archive member " + lib_name + "(" + member.name +
                                                                  ") is not for AMD64");
                    }
                    // A library read here (/DEFAULTLIB) or handed over by the caller is ours: its member is moved.
                    if (may_move || at.first >= libraries.size())
                        objects.push_back(std::move(const_cast<ArchiveMember&>(member).object));
                    else
                        objects.push_back(member.object);
                    objects.back().origin = lib_name + "(" + member.name + ")";
                    if (gnu_order) {
                        // A /DEFAULTLIB library (not on the command line) counts after everything given.
                        const uint64_t place = at.first < libraries.size() && at.first < options.library_order.size()
                                                   ? options.library_order[at.first]
                                                   : 0xFFFFFFFFull;
                        load_key.push_back({place, objects.size() - 1});
                    }
                    add_object(objects.back());
                }
                pulled = true;
                break;
            }
        }
        if (pulled) continue;
        // GNU auto-import: X is defined nowhere, but an import library gives __imp_X (a variable a DLL exports, used
        // without __declspec(dllimport)). X is then reached through the import slot __imp_X, and link_executable lists
        // every place that uses X for MinGW's start-up code to patch (the runtime pseudo-relocation list).
        if (options.auto_import && want.first.compare(0, 6, "__imp_") != 0 && !want.first.empty()) {
            const std::string imp = "__imp_" + want.first;
            if (defined.count(imp) != 0 || providers.count(imp) != 0) {
                log("auto-import " + want.first + " through " + imp + ", referenced by " + want.second);
                options.auto_imports.push_back(want.first);
                defined.insert(want.first);
                queue.push_back({imp, want.second + " (auto-import of " + want.first + ")"});
                continue;
            }
        }
        for (const auto& alias : options.alternate_names)
            if (alias.first == want.first) queue.push_back({alias.second, want.second + " (as /ALTERNATENAME of " + want.first + ")"});
        if (want.first.compare(0, 6, "__imp_") == 0 && want.first.size() > 6) {
            queue.push_back({want.first.substr(6), want.second + " (as " + want.first + ")"});
        }
        unresolved.emplace(want.first, want.second);
    }
    // Members that could not be read define nothing; when symbols are still missing they may be why.
    for (const Archive* library : libs)
        for (const ArchiveMember& member : library->members) {
            if (member.error.empty()) continue;
            const std::string line = "archive member " + library->path + "(" + member.name + ") could not be read: " + member.error;
            log(line);
            if (!unresolved.empty() && options.warnings != nullptr) *options.warnings += line + "\n";
        }
    if (!options.delay_imports.empty()) {
        objects.push_back(delay_import_object(options.delay_imports));
        if (gnu_order) load_key.push_back({0x100000000ull, objects.size() - 1});
    }
    // link.exe's warning LNK4199: a /DELAYLOAD DLL that nothing imports.
    for (const std::string& name : options.delay_load) {
        bool used = false;
        for (const ImportedSymbol& imported : options.delay_imports) used = used || lower_ascii(imported.dll) == lower_ascii(name);
        if (!used && options.warnings != nullptr) *options.warnings += "/DELAYLOAD:" + name + " ignored; no imports found from " + name + "\n";
    }
    if (gnu_order && !std::is_sorted(load_key.begin(), load_key.end())) {
        std::vector<size_t> perm(objects.size());
        for (size_t i = 0; i < perm.size(); ++i) perm[i] = i;
        std::stable_sort(perm.begin(), perm.end(), [&](size_t a, size_t b) { return load_key[a] < load_key[b]; });
        std::vector<ObjectFile> sorted;
        sorted.reserve(objects.size());
        for (size_t i : perm) sorted.push_back(std::move(objects[i]));
        objects = std::move(sorted);
    }
    if (options.exports_out != nullptr) *options.exports_out = options.exports;
    return link_image(std::move(objects), std::move(options), map_text);
}
}  // namespace

namespace {
// Thread-local storage ([basic.stc.thread]; PE/COFF specification, "The .tls Section" and "The TLS Directory"). When
// an object has a .tls$ section and none defines _tls_used (an MSVC C runtime would), one object is added at the end:
// _tls_index (the loader writes this image's slot number into it), an empty callback list, and _tls_used, the
// IMAGE_TLS_DIRECTORY64 {StartAddressOfRawData, EndAddressOfRawData, AddressOfIndex, AddressOfCallBacks,
// SizeOfZeroFill, Characteristics}, whose RVA goes into data directory 9. AddressOfIndex and AddressOfCallBacks are
// ADDR64 relocations; the start and end of the .tls section are written once it is placed (with base relocations, like
// every absolute address). Own layout.
bool wants_tls_directory(const std::vector<ObjectFile>& objects) {
    bool tls = false;
    for (const ObjectFile& object : objects) {
        for (const Section& section : object.sections)
            if (section.name.compare(0, 4, ".tls") == 0 && (section.name.size() == 4 || section.name[4] == '$')) tls = true;
        for (const Symbol& symbol : object.symbols)
            if (symbol.name == "_tls_used" && symbol.section > 0) return false;
    }
    return tls;
}
// When an object defines __okay_tls_callback (okay-ms writes it into the file with main when that file names
// thread_local), or else __okay_tls_callback_rt (okay-ms's runtime, runtime/startup.c), the callback list holds its
// address, then the null end (PE/COFF "TLS Callback Functions"). The callback runs the constructors of the thread_local
// objects for each new thread and their destructors when a thread ends (Round 35). Empty when neither is defined.
std::string tls_callback_name(const std::vector<ObjectFile>& objects) {
    std::string found;
    for (const ObjectFile& object : objects)
        for (const Symbol& symbol : object.symbols) {
            if (symbol.section <= 0 || symbol.storage != kClassExternal) continue;
            if (symbol.name == "__okay_tls_callback") return symbol.name;
            if (symbol.name == "__okay_tls_callback_rt") found = symbol.name;
        }
    return found;
}
ObjectFile tls_directory(const std::string& callback) {
    ObjectFile object;
    Section dir;
    dir.name = ".rdata";
    dir.data.assign(40, 0);
    dir.characteristics = kScnCntInitData | kScnMemRead | kScnAlign8;
    Section data;
    data.name = ".data";
    data.data.assign(24, 0);  // _tls_index (4 bytes, padded to 8), then the callback list (one slot or none, null end)
    data.characteristics = kScnCntInitData | kScnMemRead | kScnMemWrite | kScnAlign8;
    object.sections.push_back(dir);   // section 1
    object.sections.push_back(data);  // section 2
    auto add = [&](const char* name, int16_t section, uint32_t value) {
        Symbol sym;
        sym.name = name;
        sym.section = section;
        sym.value = value;
        object.symbols.push_back(sym);
        return static_cast<uint32_t>(object.symbols.size() - 1);
    };
    add("_tls_used", 1, 0);
    const uint32_t index = add("_tls_index", 2, 0);
    const uint32_t callbacks = add("__okay_tls_callbacks", 2, 8);
    for (uint32_t k = 0; k < 2; ++k) {
        Relocation reloc;
        reloc.offset = 16 + k * 8;
        reloc.symbol = k == 0 ? index : callbacks;
        reloc.type = kRelAmd64Addr64;
        object.sections[0].relocations.push_back(reloc);
    }
    if (!callback.empty()) {
        Symbol sym;
        sym.name = callback;
        sym.storage = kClassExternal;  // undefined here: the object that defines it supplies it
        object.symbols.push_back(sym);
        Relocation reloc;
        reloc.offset = 8;
        reloc.symbol = static_cast<uint32_t>(object.symbols.size() - 1);
        reloc.type = kRelAmd64Addr64;
        object.sections[1].relocations.push_back(reloc);
    }
    return object;
}
}  // namespace

namespace {
bool references(const std::vector<ObjectFile>& objects, const std::string& name) {
    bool used = false;
    for (const ObjectFile& object : objects)
        for (const Symbol& symbol : object.symbols) {
            if (symbol.name != name || symbol.storage != kClassExternal) continue;
            if (symbol.section != kSectionUndefined) return false;  // an object defines it: nothing to add
            used = true;
        }
    return used;
}
// GNU's constructor and destructor lists, the interface MinGW's start-up code (__do_global_ctors in libmingw32) reads:
// __CTOR_LIST__ is an array of function pointers whose first entry is -1 ("count not given"), then the contents of
// every .ctors section, then a null pointer that ends it; __DTOR_LIST__ the same for .dtors. The head and the end are
// two small sections, ".ctors$A" and ".ctors$Z", that sort before and after the objects' ".ctors" pieces
// (place_section gives those the keys "B" and "C..."). Added only when an object uses the list and none defines it.
// Our own layout, from that documented interface; MSVC objects use .CRT$XC* instead and never need it.
ObjectFile gnu_lists(const std::vector<ObjectFile>& objects) {
    ObjectFile object;
    object.origin = "the linker (constructor lists)";
    const char* names[2][2] = {{"__CTOR_LIST__", ".ctors"}, {"__DTOR_LIST__", ".dtors"}};
    for (const auto& pair : names) {
        if (!references(objects, pair[0])) continue;
        Section head;
        head.name = std::string(pair[1]) + "$A";
        head.data.assign(8, 0xFF);
        head.characteristics = kScnCntInitData | kScnMemRead | kScnMemWrite | kScnAlign8;
        Section end = head;
        end.name = std::string(pair[1]) + "$Z";
        end.data.assign(8, 0);
        object.sections.push_back(head);
        object.sections.push_back(end);
        Symbol symbol;
        symbol.name = pair[0];
        symbol.section = static_cast<int16_t>(object.sections.size() - 1);  // the head
        object.symbols.push_back(symbol);
    }
    // The import directory ends with a descriptor of zeros ("PE Format", "Import Directory Table"). GNU's import
    // libraries write one descriptor per DLL in .idata$2 and leave the end to the linker.
    bool long_imports = false;
    for (const ObjectFile& other : objects)
        for (const Section& section : other.sections)
            if (section.name == ".idata$2") long_imports = true;
    if (long_imports) {
        Section end;
        end.name = ".idata$3";
        end.data.assign(20, 0);
        end.characteristics = kScnCntInitData | kScnMemRead | kScnMemWrite | 0x00300000u;  // 4-byte aligned
        object.sections.push_back(end);
    }
    return object;
}
}  // namespace

namespace {
bool has_section(const std::vector<ObjectFile>& objects, const std::string& name) {
    for (const ObjectFile& object : objects)
        for (const Section& section : object.sections)
            if (section.name == name) return true;
    return false;
}
std::set<std::string> defined_names(const std::vector<ObjectFile>& objects) {
    std::set<std::string> names;
    for (const ObjectFile& object : objects)
        for (const Symbol& symbol : object.symbols) {
            if (symbol.storage == kClassExternal && (symbol.section > 0 || symbol.section == kSectionAbsolute))
                names.insert(symbol.name);
            if (symbol.storage == kClassWeakExternal) names.insert(symbol.name);
        }
    return names;
}
uint32_t alignment_flag(uint32_t align) {
    uint32_t nibble = 1;
    while ((1u << (nibble - 1u)) < align && nibble < 14) ++nibble;
    return nibble << 20;
}
// Common symbols ("PE Format", "Section Number Values": an undefined external whose Value is not zero is a common
// block of that many bytes). When no object defines the name, the linker gives it zeroed space in .bss, the largest
// size any object asks for. Alignment: what a GNU .drectve "-aligncomm:name,log2" asks for, else the size's own up
// to 32 bytes.
void add_commons(const std::vector<ObjectFile>& objects, const LinkOptions& options, std::vector<ObjectFile>* extra) {
    const std::set<std::string> defined = defined_names(objects);
    std::map<std::string, uint32_t> sizes;
    for (const ObjectFile& object : objects)
        for (const Symbol& symbol : object.symbols)
            if (symbol.storage == kClassExternal && symbol.section == kSectionUndefined && symbol.value != 0 &&
                defined.count(symbol.name) == 0)
                sizes[symbol.name] = std::max(sizes[symbol.name], symbol.value);
    if (sizes.empty()) return;
    ObjectFile object;
    object.origin = "the linker (common symbols)";
    for (const auto& item : sizes) {
        uint32_t align = 1;
        while (align < item.second && align < 32) align <<= 1;
        for (const auto& asked : options.common_alignments)
            if (asked.first == item.first && asked.second > align) align = asked.second;
        Section bss;
        bss.name = ".bss";
        bss.virtual_size = item.second;
        bss.characteristics = kScnCntUninitData | kScnMemRead | kScnMemWrite | alignment_flag(align);
        object.sections.push_back(bss);
        Symbol symbol;
        symbol.name = item.first;
        symbol.section = static_cast<int16_t>(object.sections.size());
        object.symbols.push_back(symbol);
    }
    extra->push_back(std::move(object));
}
// "Locally defined symbol imported" (link.exe's warning LNK4217): code that was compiled to call X through __imp_X
// (dllimport) while X is in the program itself. The linker makes __imp_X, an 8-byte pointer to X in .rdata.
void add_local_import_pointers(const std::vector<ObjectFile>& objects, const LinkOptions& options,
                               std::vector<ObjectFile>* extra) {
    const std::set<std::string> defined = defined_names(objects);
    std::set<std::string> imported;
    for (const ImportedSymbol& symbol : options.imports) imported.insert(symbol.name);
    std::set<std::string> wanted;
    for (const ObjectFile& object : objects)
        for (const Symbol& symbol : object.symbols) {
            if (symbol.storage != kClassExternal || symbol.section != kSectionUndefined) continue;
            if (symbol.name.compare(0, 6, "__imp_") != 0 || defined.count(symbol.name) != 0) continue;
            const std::string target = symbol.name.substr(6);
            if (imported.count(target) == 0 && defined.count(target) != 0) wanted.insert(target);
        }
    if (wanted.empty()) return;
    ObjectFile object;
    object.origin = "the linker (__imp_ pointers to local definitions)";
    Section rdata;
    rdata.name = ".rdata";
    rdata.characteristics = kScnCntInitData | kScnMemRead | kScnAlign8;
    for (const std::string& name : wanted) {
        Symbol target;
        target.name = name;
        object.symbols.push_back(target);
        Relocation reloc;
        reloc.offset = static_cast<uint32_t>(rdata.data.size());
        reloc.symbol = static_cast<uint32_t>(object.symbols.size() - 1);
        reloc.type = kRelAmd64Addr64;
        rdata.relocations.push_back(reloc);
        Symbol pointer;
        pointer.name = "__imp_" + name;
        pointer.section = 1;
        pointer.value = reloc.offset;
        object.symbols.push_back(pointer);
        rdata.data.resize(rdata.data.size() + 8, 0);
        if (options.warnings != nullptr) *options.warnings += "locally defined symbol " + name + " imported (__imp_" + name + ")\n";
    }
    object.sections.push_back(rdata);
    extra->push_back(std::move(object));
}
// Imports from short import members, written in GNU's long form so they join the import directory that GNU's import
// objects build ("PE Format", "Import Directory Table", "Import Lookup Table", "Hint/Name Table"): one object per DLL
// with its descriptor (.idata$2), lookup table and address table (.idata$4, .idata$5, each ending with a null entry),
// hint/name entries (.idata$6), the DLL name (.idata$7) and a jump stub per function in .text. The pieces of one DLL
// are in one object, so they stay together whatever the order of other objects.
void add_long_imports(const std::vector<ImportedSymbol>& imports, std::vector<ObjectFile>* extra) {
    std::vector<std::string> dlls;
    for (const ImportedSymbol& symbol : imports)
        if (std::find(dlls.begin(), dlls.end(), symbol.dll) == dlls.end()) dlls.push_back(symbol.dll);
    for (const std::string& dll : dlls) {
        std::vector<const ImportedSymbol*> list;
        for (const ImportedSymbol& symbol : imports)
            if (symbol.dll == dll) list.push_back(&symbol);
        ObjectFile object;
        object.origin = "the linker (imports of " + dll + ")";
        const uint32_t data_flags = kScnCntInitData | kScnMemRead | kScnMemWrite;
        Section desc, ilt, iat, names, dll_name, text;
        desc.name = ".idata$2";
        desc.characteristics = data_flags | 0x00300000u;
        desc.data.assign(20, 0);
        ilt.name = ".idata$4";
        ilt.characteristics = data_flags | kScnAlign8;
        ilt.data.assign((list.size() + 1) * 8, 0);
        iat = ilt;
        iat.name = ".idata$5";
        names.name = ".idata$6";
        names.characteristics = data_flags | 0x00200000u;  // 2-byte aligned
        dll_name.name = ".idata$7";
        dll_name.characteristics = data_flags | kScnAlign1;
        dll_name.data.assign(dll.begin(), dll.end());
        dll_name.data.push_back(0);
        text.name = ".text";
        text.characteristics = kScnCntCode | kScnMemExecute | kScnMemRead | kScnAlign8;
        // Section symbols 0..5 (desc, ilt, iat, names, dll name, text) are statics at each section's start.
        const char* section_names[] = {".idata$2", ".idata$4", ".idata$5", ".idata$6", ".idata$7", ".text"};
        for (int k = 0; k < 6; ++k) {
            Symbol base;
            base.name = section_names[k];
            base.section = static_cast<int16_t>(k + 1);
            base.storage = kClassStatic;
            object.symbols.push_back(base);
        }
        auto rel = [](Section& section, uint32_t offset, uint32_t symbol, uint16_t type) {
            Relocation r;
            r.offset = offset;
            r.symbol = symbol;
            r.type = type;
            section.relocations.push_back(r);
        };
        rel(desc, 0, 1, kRelAmd64Addr32Nb);   // OriginalFirstThunk: the lookup table
        rel(desc, 12, 4, kRelAmd64Addr32Nb);  // Name
        rel(desc, 16, 2, kRelAmd64Addr32Nb);  // FirstThunk: the address table
        for (size_t i = 0; i < list.size(); ++i) {
            if (list[i]->by_ordinal) {
                // By ordinal: the entry is the ordinal with bit 63 set; no hint/name entry, no relocation.
                for (Section* table : {&ilt, &iat}) {
                    write_u32(table->data.data() + i * 8, list[i]->ordinal);
                    write_u32(table->data.data() + i * 8 + 4, 0x80000000u);
                }
            } else {
                const uint32_t hint_at = static_cast<uint32_t>(names.data.size());
                names.data.push_back(static_cast<uint8_t>(list[i]->hint));
                names.data.push_back(static_cast<uint8_t>(list[i]->hint >> 8));
                names.data.insert(names.data.end(), list[i]->name.begin(), list[i]->name.end());
                names.data.push_back(0);
                if (names.data.size() % 2 != 0) names.data.push_back(0);
                write_u32(ilt.data.data() + i * 8, hint_at);  // the addend: the entry's place in .idata$6
                write_u32(iat.data.data() + i * 8, hint_at);
                rel(ilt, static_cast<uint32_t>(i * 8), 3, kRelAmd64Addr32Nb);
                rel(iat, static_cast<uint32_t>(i * 8), 3, kRelAmd64Addr32Nb);
            }
            Symbol imp;
            imp.name = "__imp_" + list[i]->name;
            imp.section = 3;
            imp.value = static_cast<uint32_t>(i * 8);
            object.symbols.push_back(imp);
            const uint32_t imp_index = static_cast<uint32_t>(object.symbols.size() - 1);
            if (list[i]->data) continue;  // a variable: only __imp_name
            Symbol thunk;
            thunk.name = list[i]->name;
            thunk.section = 6;
            thunk.value = static_cast<uint32_t>(text.data.size());
            thunk.type = 0x20;
            object.symbols.push_back(thunk);
            const uint32_t at = static_cast<uint32_t>(text.data.size());
            text.data.insert(text.data.end(), {0xFF, 0x25, 0, 0, 0, 0, 0xCC, 0xCC});  // jmp [rip+__imp_name]
            rel(text, at + 2, imp_index, kRelAmd64Rel32);
        }
        object.sections = {desc, ilt, iat, names, dll_name, text};
        extra->push_back(std::move(object));
    }
}
}  // namespace

namespace {
// GNU auto-import, the list MinGW's start-up code reads (mingw-w64's crt, pseudo-reloc.c: _pei386_runtime_relocator
// walks the bytes from __RUNTIME_PSEUDO_RELOC_LIST__ to __RUNTIME_PSEUDO_RELOC_LIST_END__). Its documented layout,
// "version 2": a 12-byte header of three 32-bit words {0, 0, 1}, then one 12-byte entry per patched place: {RVA of the
// import slot __imp_X, RVA of the field to patch, size of the field in bits (8, 16, 32 or 64)}. The linker writes each
// field as if X lived at the import slot; at start-up the runtime subtracts the slot's address and adds the address the
// slot holds (X in the DLL). Our own code, from that structure.
constexpr const char* kPseudoListStart = "__RUNTIME_PSEUDO_RELOC_LIST__";
constexpr const char* kPseudoListEnd = "__RUNTIME_PSEUDO_RELOC_LIST_END__";

bool is_auto_import_use(const Symbol& symbol, const std::set<std::string>& auto_set) {
    return symbol.storage == kClassExternal && symbol.section == kSectionUndefined && symbol.value == 0 &&
           auto_set.count(symbol.name) != 0;
}

// The list's section, sized for every use there could be (an upper bound: COMDAT copies that are dropped later are
// counted too); __RUNTIME_PSEUDO_RELOC_LIST_END__ is moved to the end of the entries really written once the image is
// laid out (link_executable), so the spare room after it is never read.
ObjectFile pseudo_reloc_list(const std::vector<ObjectFile>& objects, const std::set<std::string>& auto_set) {
    size_t uses = 0;
    for (const ObjectFile& object : objects)
        for (const Section& section : object.sections)
            for (const Relocation& reloc : section.relocations)
                if (reloc.symbol < object.symbols.size() && is_auto_import_use(object.symbols[reloc.symbol], auto_set)) ++uses;
    ObjectFile object;
    object.origin = "the linker (runtime pseudo-relocation list)";
    Section list;
    list.name = ".rdata$~pseudo_reloc";
    list.data.assign(12 + 12 * uses, 0);
    list.characteristics = kScnCntInitData | kScnMemRead | 0x00300000u;  // 4-byte aligned
    object.sections.push_back(list);
    Symbol start;
    start.name = kPseudoListStart;
    start.section = 1;
    object.symbols.push_back(start);
    Symbol end = start;
    end.name = kPseudoListEnd;
    end.value = 12;  // moved once the entries are counted
    object.symbols.push_back(end);
    return object;
}
}  // namespace

Result<std::vector<uint8_t>> link_executable(const std::vector<ObjectFile>& objects_in, const LinkOptions& options_in,
                                             std::string* map_text) {
    return link_image(objects_in, options_in, map_text);
}

namespace {
// The linker proper. It owns its objects (round 3: link_with_libraries hands them over instead of the linker copying
// every object, section and symbol of the program once more), and adds its own objects to the end of them.
Result<std::vector<uint8_t>> link_image(std::vector<ObjectFile> objects_in, LinkOptions options, std::string* map_text) {
    // Objects the linker adds: the TLS directory, GNU's constructor and destructor lists and import directory end,
    // common symbols, __imp_ pointers to local definitions, and (when GNU's import objects are present) the imports
    // of short import members in the same long form.
    std::vector<ObjectFile> objects_tls;
    const bool make_tls = wants_tls_directory(objects_in);
    std::vector<ObjectFile> extra;
    {
        ObjectFile lists = gnu_lists(objects_in);
        if (!lists.sections.empty()) extra.push_back(std::move(lists));
        add_commons(objects_in, options, &extra);
        add_local_import_pointers(objects_in, options, &extra);
        if (!options.imports.empty() && has_section(objects_in, ".idata$2")) {
            add_long_imports(options.imports, &extra);
            options.imports.clear();
        }
    }
    const std::set<std::string> auto_set(options.auto_imports.begin(), options.auto_imports.end());
    if (!auto_set.empty()) extra.push_back(pseudo_reloc_list(objects_in, auto_set));
    // Resources: the leaves of every resource object (windres, cvtres) merged into one new .rsrc section
    // (link_rsrc.hpp); the objects' own resource sections are left out of the image.
    bool any_resources = false;
    {
        std::vector<ResourceLeaf> leaves;
        for (const ObjectFile& object : objects_in) {
            bool has = false;
            for (const Section& section : object.sections) has = has || is_resource_section(section.name);
            if (!has) continue;
            any_resources = true;
            auto read = read_object_resources(object);
            if (!read.ok()) return Result<std::vector<uint8_t>>::fail(read.error);
            for (ResourceLeaf& leaf : read.value) leaves.push_back(std::move(leaf));
        }
        if (any_resources) extra.push_back(build_resource_object(std::move(leaves), options.warnings));
    }
    if (make_tls || !extra.empty()) {
        objects_tls = std::move(objects_in);
        objects_in.clear();
        if (make_tls) objects_tls.push_back(tls_directory(tls_callback_name(objects_tls)));
        if (any_resources)
            for (ObjectFile& object : objects_tls)
                for (Section& section : object.sections)
                    if (is_resource_section(section.name)) section.characteristics |= kScnLnkRemove;
        // MinGW's libmingw32 defines an empty list (pseudo-reloc-list.o) for programs with no auto-imports; the
        // linker's list replaces it, so those definitions become private to their object.
        if (!auto_set.empty())
            for (ObjectFile& object : objects_tls)
                for (Symbol& symbol : object.symbols)
                    if ((symbol.name == kPseudoListStart || symbol.name == kPseudoListEnd) && symbol.section != 0 &&
                        symbol.storage == kClassExternal)
                        symbol.storage = kClassStatic;
        for (ObjectFile& object : extra) objects_tls.push_back(std::move(object));
    }
    const std::vector<ObjectFile>& objects = objects_tls.empty() ? objects_in : objects_tls;
    // One machine per image; every object must be for it (link.exe's /MACHINE check).
    const Machine* machine_ptr = machine_for(kMachineAmd64);
    for (const ObjectFile& object : objects) {
        if (object.machine != kMachineAmd64 && object.machine != 0) {
            return Result<std::vector<uint8_t>>::fail("object is not for AMD64 (machine 0x" + [&] {
                char hex[8];
                std::snprintf(hex, sizeof hex, "%04x", object.machine);
                return std::string(hex);
            }() + "): " + object.origin);
        }
    }
    const Machine& machine = *machine_ptr;
    if (!power_of_two(options.file_alignment) || options.file_alignment < 512 || options.file_alignment > 65536) {
        return Result<std::vector<uint8_t>>::fail("file alignment must be a power of two from 512 to 65536");
    }
    if (!power_of_two(options.section_alignment) || options.section_alignment < options.file_alignment) {
        return Result<std::vector<uint8_t>>::fail("section alignment must be a power of two and at least the file alignment");
    }
    if (options.image_base == 0 || (options.image_base & 0xFFFFULL) != 0) {
        return Result<std::vector<uint8_t>>::fail("image base must be a multiple of 64 KiB");
    }

    // COMDAT sections ("PE Format", "COMDAT Sections (Object Only)"): one copy of each is kept, by the selection
    // number in the section symbol's auxiliary record. 1 no duplicates (two copies are an error), 2 any (the first),
    // 3 same size (the first; another size is an error), 4 exact match (the first; other bytes are an error),
    // 5 associative (kept exactly when the section it names is kept), 6 largest (the biggest copy). The COMDAT symbol,
    // which names the copy, is the next symbol defined in the section after the section symbol, an external one when
    // there is one. GNU's assembler writes COMDAT sections with no symbol of their own (".xdata$f" and ".pdata$f" of
    // an inline function f, its old ".linkonce" form): those are named by the section name. Copies are compared in
    // the order the objects are given, so the first object wins, and all the pieces of one inline function come from
    // the same object. Our own code, from the PE Format document.
    std::vector<std::vector<char>> comdat_keep(objects.size());
    // For each COMDAT section that was dropped, the copy that was kept: (object, section) -> (object, section).
    std::map<std::pair<size_t, size_t>, std::pair<size_t, size_t>> comdat_kept_for;
    {
        struct Chosen {
            size_t oi;
            size_t si;
            uint8_t selection;
        };
        std::map<std::string, Chosen> chosen;
        struct Assoc {
            size_t oi;
            size_t si;
            size_t target;
        };
        std::vector<Assoc> associative;
        auto section_size = [](const Section& section) {
            return section.data.empty() ? section.virtual_size : static_cast<uint32_t>(section.data.size());
        };
        // Per section of one object: its section-definition symbol's selection and associated section, and the first
        // external and static names defined in it, found in one pass over the symbols (round 3: a pass over every
        // symbol for every COMDAT section was the largest cost of linking the engine, whose objects have thousands
        // of both).
        struct ComdatInfo {
            bool have_definition = false;
            uint8_t selection = 0;
            size_t assoc_with = 0;
            const std::string* key = nullptr;
            const std::string* static_key = nullptr;
        };
        std::vector<ComdatInfo> info;
        for (size_t oi = 0; oi < objects.size(); ++oi) {
            const ObjectFile& object = objects[oi];
            comdat_keep[oi].assign(object.sections.size(), 1);
            info.assign(object.sections.size(), ComdatInfo{});
            for (const Symbol& symbol : object.symbols) {
                if (symbol.section <= 0 || static_cast<size_t>(symbol.section) > object.sections.size()) continue;
                ComdatInfo& at = info[static_cast<size_t>(symbol.section) - 1];
                const bool definition = !at.have_definition && symbol.aux.size() >= 15 &&
                                        (symbol.storage == kClassStatic || symbol.storage == kClassSection);
                if (definition) {
                    at.have_definition = true;
                    at.selection = symbol.aux[14];
                    at.assoc_with = static_cast<size_t>(symbol.aux[12]) | (static_cast<size_t>(symbol.aux[13]) << 8);
                    continue;
                }
                if (at.key == nullptr && symbol.storage == kClassExternal && !symbol.name.empty()) at.key = &symbol.name;
                if (at.static_key == nullptr && symbol.storage == kClassStatic && !symbol.name.empty()) at.static_key = &symbol.name;
            }
            for (size_t si = 0; si < object.sections.size(); ++si) {
                const Section& section = object.sections[si];
                if ((section.characteristics & kScnLnkComdat) == 0) continue;
                uint8_t selection = info[si].selection;
                const size_t assoc_with = info[si].assoc_with;
                const bool have_definition = info[si].have_definition;
                std::string key = info[si].key != nullptr ? *info[si].key : std::string();
                const std::string static_key = info[si].static_key != nullptr ? *info[si].static_key : std::string();
                // GNU's libraries are often stripped of section symbols: a COMDAT section with no section symbol at
                // all (libstdc++'s ".pdata$f") is its old ".linkonce discard" form, one copy kept per name ("any").
                if (!have_definition) selection = 2;
                if (selection == 5) {
                    if (assoc_with == 0 || assoc_with > object.sections.size() || assoc_with == si + 1) {
                        return Result<std::vector<uint8_t>>::fail("associative COMDAT section " + section.name + " in " +
                                                                  object.origin + " names no other section");
                    }
                    associative.push_back({oi, si, assoc_with - 1});
                    continue;
                }
                if (selection < 1 || selection > 6) {
                    return Result<std::vector<uint8_t>>::fail("COMDAT section " + section.name + " in " + object.origin +
                                                              " has an unknown selection " + std::to_string(selection));
                }
                // A COMDAT named only by a static symbol is private to its object: never merged.
                if (key.empty()) key = static_key.empty() ? std::string("section ") + section.name
                                                          : "static " + object.origin + " " + static_key;
                const auto found = chosen.find(key);
                if (found == chosen.end()) {
                    chosen.emplace(key, Chosen{oi, si, selection});
                    continue;
                }
                Chosen& first = found->second;
                const Section& kept = objects[first.oi].sections[first.si];
                const std::string both = key + " in " + objects[first.oi].origin + " and " + object.origin;
                if (selection == 1 || first.selection == 1) {
                    return Result<std::vector<uint8_t>>::fail("duplicate symbol (COMDAT, no duplicates allowed): " + both);
                }
                if ((selection == 3 || first.selection == 3) && section_size(section) != section_size(kept)) {
                    return Result<std::vector<uint8_t>>::fail("COMDAT copies differ in size (same-size selection): " + both);
                }
                if ((selection == 4 || first.selection == 4) && section.data != kept.data) {
                    return Result<std::vector<uint8_t>>::fail("COMDAT copies differ (exact-match selection): " + both);
                }
                if (selection == 6 && first.selection == 6 && section_size(section) > section_size(kept)) {
                    comdat_keep[first.oi][first.si] = 0;
                    comdat_kept_for[{first.oi, first.si}] = {oi, si};
                    first.oi = oi;
                    first.si = si;
                    continue;
                }
                comdat_keep[oi][si] = 0;
                comdat_kept_for[{oi, si}] = {first.oi, first.si};
            }
        }
        // Associative sections follow the section they name, which may itself follow another.
        for (bool changed = true; changed;) {
            changed = false;
            for (const Assoc& a : associative) {
                const char want = comdat_keep[a.oi][a.target];
                if (comdat_keep[a.oi][a.si] != want) {
                    comdat_keep[a.oi][a.si] = want;
                    changed = true;
                }
            }
        }
    }

    struct LongImportRange {
        bool used = false;
        uint32_t out_section = 0;
        uint32_t begin = 0;
        uint32_t end = 0;
    };
    LongImportRange long_directory;
    LongImportRange long_iat;
    struct MapPiece {
        uint32_t out_section;
        uint32_t offset;
        uint32_t size;
        size_t object;
        size_t section;
    };
    std::vector<MapPiece> map_pieces;  // for /MAP: every input section and where it went
    std::vector<OutSection> outs;
    std::map<std::string, uint32_t> section_index;
    std::vector<std::vector<Contrib>> contribs(objects.size());

    // Grouped sections (PE/COFF specification, "Grouped Sections (Object Only)"): `.CRT$XCU` goes into the image section
    // `.CRT`, and the contributions to one image section are put in the order of the text after the '$' (an empty one
    // first), objects in their given order within one name (Round 35: the .CRT$XCA, .CRT$XCU and .CRT$XCZ start-up
    // tables). Before, they were put in the order the objects came.
    std::vector<std::pair<size_t, size_t>> order;
    {
        std::map<std::string, size_t> first_seen;  // image section name -> rank of its first contribution
        struct Item {
            size_t rank;
            std::string suffix;
            bool grouped;
            size_t oi;
            size_t si;
        };
        std::vector<Item> items;
        for (size_t oi = 0; oi < objects.size(); ++oi) {
            contribs[oi].resize(objects[oi].sections.size());
            for (size_t si = 0; si < objects[oi].sections.size(); ++si) {
                Placement where = place_section(objects[oi].sections[si].name);
                // DWARF sections go after all the others (GNU ld's place for them).
                const auto seen = first_seen.emplace(where.image, first_seen.size() + (where.dwarf ? 1000000000u : 0u)).first;
                // GNU import libraries (MinGW's long form, one object per function) rely on the .idata$4, $5 and $6
                // pieces of one DLL being kept together in member order: the head object, the functions, then the
                // object that ends the lists. They are ordered by where they came from (library, then member name).
                if (where.image == ".idata") where.key += std::string(1, '\0') + objects[oi].origin;
                items.push_back({seen->second, std::move(where.key), where.grouped, oi, si});
            }
        }
        std::stable_sort(items.begin(), items.end(), [](const Item& a, const Item& b) {
            if (a.rank != b.rank) return a.rank < b.rank;
            // Same text after the '$' (or none): the name with no '$' first (".tls" before ".tls$").
            if (a.suffix != b.suffix) return a.suffix < b.suffix;
            return !a.grouped && b.grouped;
        });
        for (const Item& item : items) order.push_back({item.oi, item.si});
    }
    for (const auto& place : order) {
        const size_t oi = place.first;
        const size_t si = place.second;
        const ObjectFile& object = objects[oi];
        {
            const Section& section = object.sections[si];
            // IMAGE_SCN_LNK_REMOVE: not part of the image. IMAGE_SCN_LNK_INFO: comments or other information for the
            // linker, "valid for object files only" ("PE Format", "Section Flags"; .drectve, MSVC's .voltbl and .chks64).
            if ((section.characteristics & (kScnLnkRemove | kScnLnkInfo)) != 0) continue;
            // CodeView data (.debug$S, .debug$T) is for a debugger's database, DWARF (.debug_*) for GNU's debuggers.
            // There is no PDB writer here, so these sections are not copied (place_section).
            const Placement where = place_section(section.name);
            if (where.drop && !(where.dwarf && options.keep_dwarf)) continue;
            if (!comdat_keep[oi][si]) continue;
            // A '$' in a COFF section name groups contributions. The image
            // section keeps only the part before the '$' (place_section).
            const std::string& base_name = where.image;
            if (base_name.empty() || (base_name.size() > 8 && !where.dwarf)) {
                return Result<std::vector<uint8_t>>::fail("section name is too long for an image: " + section.name +
                                                          " in " + objects[oi].origin);
            }
            uint32_t align = 0;
            std::string error;
            if (!contribution_alignment(section.characteristics, &align, &error)) {
                return Result<std::vector<uint8_t>>::fail(error);
            }
            uint32_t index = 0;
            const auto found = section_index.find(base_name);
            if (found == section_index.end()) {
                index = static_cast<uint32_t>(outs.size());
                section_index[base_name] = index;
                OutSection created;
                created.name = base_name;
                created.dwarf = where.dwarf;
                outs.push_back(std::move(created));
            } else {
                index = found->second;
            }
            OutSection& out = outs[index];
            out.characteristics |= section.characteristics;

            uint32_t at = 0;
            if (!align_up(out.virtual_size, align, &at, &error)) {
                return Result<std::vector<uint8_t>>::fail(error);
            }
            const uint32_t length = section.data.empty()
                                        ? section.virtual_size
                                        : static_cast<uint32_t>(section.data.size());
            if (section.data.size() > 0xFFFFFFFFu || at > 0xFFFFFFFFu - length) {
                return Result<std::vector<uint8_t>>::fail("section is too large");
            }
            if (!section.data.empty()) {
                if (out.bytes.size() < out.virtual_size) out.bytes.resize(out.virtual_size, 0);
                if (out.bytes.size() < at) out.bytes.resize(at, 0);
                out.bytes.insert(out.bytes.end(), section.data.begin(), section.data.end());
                out.any_data = true;
                out.virtual_size = static_cast<uint32_t>(out.bytes.size());
            } else {
                out.virtual_size = at + length;
                if (out.any_data) out.bytes.resize(out.virtual_size, 0);
            }
            contribs[oi][si].present = true;
            contribs[oi][si].out_section = index;
            contribs[oi][si].offset = at;
            if (map_text != nullptr) map_pieces.push_back({index, at, length, oi, si});
            // GNU's long import form: the import directory is the .idata$2 pieces (one descriptor per DLL) and the
            // null descriptor after them (.idata$3), the import address table the .idata$5 pieces.
            if (base_name == ".idata" && !where.key.empty() && (where.key[0] == '2' || where.key[0] == '3' || where.key[0] == '5')) {
                LongImportRange& range = where.key[0] == '5' ? long_iat : long_directory;
                if (!range.used || at < range.begin) range.begin = at;
                if (!range.used || at + length > range.end) range.end = at + length;
                range.used = true;
                range.out_section = index;
            }
        }
    }
    std::vector<ImportGroup> import_groups;
    ExportLayout exp;
    int text_section = -1;
    int idata_section = -1;
    int edata_section = -1;
    uint32_t import_iat_begin = 0;
    uint32_t import_iat_size = 0;
    std::string error;
    if (!options.imports.empty() && long_directory.used) {
        return Result<std::vector<uint8_t>>::fail(
            "short import members (Microsoft's form) and GNU's long import objects in one image are not supported yet");
    }
    if (!options.imports.empty()) {
        for (const ImportedSymbol& imported : options.imports) {
            if (imported.dll.empty() || imported.name.empty() ||
                imported.dll.find('\0') != std::string::npos ||
                imported.name.find('\0') != std::string::npos) {
                return Result<std::vector<uint8_t>>::fail("import is missing a dll or a name");
            }
            ImportGroup* group = nullptr;
            for (ImportGroup& existing : import_groups) {
                if (existing.dll == imported.dll) group = &existing;
            }
            if (group == nullptr) {
                import_groups.push_back(ImportGroup{});
                import_groups.back().dll = imported.dll;
                group = &import_groups.back();
            }
            ImportSlot slot;
            slot.name = imported.name;
            slot.hint = imported.hint;
            slot.data = imported.data;
            slot.by_ordinal = imported.by_ordinal;
            slot.ordinal = imported.ordinal;
            group->slots.push_back(std::move(slot));
        }
        uint32_t cursor = static_cast<uint32_t>(import_groups.size() + 1u) * 20u;
        for (size_t gi = 0; gi < import_groups.size(); ++gi) {
            ImportGroup& group = import_groups[gi];
            group.desc_at = static_cast<uint32_t>(gi) * 20u;
            group.ilt_at = cursor;
            if (cursor > 0xFFFFFFFFu - (static_cast<uint32_t>(group.slots.size()) + 1u) * 8u) {
                return Result<std::vector<uint8_t>>::fail("import table is too large");
            }
            for (size_t s = 0; s < group.slots.size(); ++s) {
                group.slots[s].ilt_at = cursor + static_cast<uint32_t>(s) * 8u;
            }
            cursor += (static_cast<uint32_t>(group.slots.size()) + 1u) * 8u;
            for (ImportSlot& slot : group.slots) {
                if (slot.by_ordinal) continue;  // no hint/name entry
                slot.hint_at = cursor;
                uint32_t hint_bytes = 2u + static_cast<uint32_t>(slot.name.size()) + 1u;
                if ((hint_bytes & 1u) != 0) ++hint_bytes;
                if (cursor > 0xFFFFFFFFu - hint_bytes) {
                    return Result<std::vector<uint8_t>>::fail("import table is too large");
                }
                cursor += hint_bytes;
            }
            group.name_at = cursor;
            if (cursor > 0xFFFFFFFFu - (static_cast<uint32_t>(group.dll.size()) + 1u)) {
                return Result<std::vector<uint8_t>>::fail("import table is too large");
            }
            cursor += static_cast<uint32_t>(group.dll.size()) + 1u;
        }
        if (!align_up(cursor, 8, &cursor, &error)) return Result<std::vector<uint8_t>>::fail(error);
        import_iat_begin = cursor;
        for (ImportGroup& group : import_groups) {
            for (ImportSlot& slot : group.slots) {
                slot.iat_at = cursor;
                cursor += 8u;
            }
            cursor += 8u;
        }
        import_iat_size = cursor - import_iat_begin;

        for (size_t i = 0; i < outs.size(); ++i) {
            if (outs[i].name == ".text") text_section = static_cast<int>(i);
        }
        if (text_section < 0) {
            OutSection created;
            created.name = ".text";
            created.characteristics = kScnCntCode | kScnMemExecute | kScnMemRead;
            created.any_data = true;
            outs.push_back(std::move(created));
            text_section = static_cast<int>(outs.size()) - 1;
        }
        OutSection& text = outs[static_cast<size_t>(text_section)];
        text.characteristics |= kScnCntCode | kScnMemExecute | kScnMemRead;
        if (text.bytes.size() < text.virtual_size) text.bytes.resize(text.virtual_size, 0);
        for (ImportGroup& group : import_groups) {
            for (ImportSlot& slot : group.slots) {
                if (slot.data) continue;
                slot.thunk_at = text.virtual_size;
                text.bytes.resize(static_cast<size_t>(text.virtual_size) + machine.import_thunk_size, 0);
                text.virtual_size += machine.import_thunk_size;
                text.any_data = true;
            }
        }
        OutSection idata;
        idata.name = ".idata";
        idata.bytes.assign(cursor, 0);
        idata.virtual_size = cursor;
        idata.any_data = true;
        idata.characteristics = kScnCntInitData | kScnMemRead | kScnMemWrite;
        outs.push_back(std::move(idata));
        idata_section = static_cast<int>(outs.size()) - 1;
    }
    if (!options.exports.empty()) {
        // The export table ("PE Format", "The .edata Section"): the directory, the export address table (one RVA per
        // ordinal from the base), the name pointer table sorted by name (the loader searches it by binary search), the
        // ordinal table beside it, then the names, the DLL name and forwarder strings. Ordinals: the given ones, then
        // the free numbers from 1 for the rest, in name order. The same name given twice is one export.
        std::map<std::string, ExportEntry> by_name;
        for (const std::string& spec : options.exports) {
            ExportEntry e;
            if (!parse_export(spec, &e, &error)) return Result<std::vector<uint8_t>>::fail(error);
            const auto found = by_name.find(e.name);
            if (found == by_name.end()) {
                by_name.emplace(e.name, e);
            } else if (found->second.internal != e.internal ||
                       (e.ordinal != 0 && found->second.ordinal != 0 && e.ordinal != found->second.ordinal)) {
                return Result<std::vector<uint8_t>>::fail("export " + e.name + " is given twice in different ways");
            } else if (found->second.ordinal == 0) {
                found->second.ordinal = e.ordinal;
            }
        }
        std::set<uint32_t> used;
        for (auto& item : by_name) {
            if (item.second.ordinal == 0) continue;
            if (!used.insert(item.second.ordinal).second) {
                return Result<std::vector<uint8_t>>::fail("export ordinal @" + std::to_string(item.second.ordinal) +
                                                          " is used twice");
            }
        }
        uint32_t next = 1;
        for (auto& item : by_name) {
            if (item.second.ordinal != 0) continue;
            while (used.count(next) != 0) ++next;
            item.second.ordinal = next;
            used.insert(next);
        }
        for (auto& item : by_name) {
            if (item.second.noname && item.second.ordinal == 0) {
                return Result<std::vector<uint8_t>>::fail("NONAME export " + item.first + " needs an ordinal");
            }
            exp.entries.push_back(item.second);
        }
        exp.base = *used.begin();
        exp.function_count = *used.rbegin() - exp.base + 1u;
        for (size_t i = 0; i < exp.entries.size(); ++i)
            if (!exp.entries[i].noname) exp.named.push_back(i);
        exp.dll_name = options.image_name.empty() ? std::string("output.dll") : options.image_name;
        uint32_t cursor = 40;
        exp.functions_at = cursor;
        cursor += exp.function_count * 4u;
        exp.names_at = cursor;
        cursor += static_cast<uint32_t>(exp.named.size()) * 4u;
        exp.ordinals_at = cursor;
        cursor += static_cast<uint32_t>(exp.named.size()) * 2u;
        exp.name_at.assign(exp.entries.size(), 0);
        exp.forward_at.assign(exp.entries.size(), 0);
        for (size_t i : exp.named) {
            exp.name_at[i] = cursor;
            cursor += static_cast<uint32_t>(exp.entries[i].name.size()) + 1u;
        }
        exp.dll_name_at = cursor;
        cursor += static_cast<uint32_t>(exp.dll_name.size()) + 1u;
        for (size_t i = 0; i < exp.entries.size(); ++i) {
            if (!exp.entries[i].forwarder) continue;
            exp.any_forwarder = true;
            exp.forward_at[i] = cursor;
            cursor += static_cast<uint32_t>(exp.entries[i].internal.size()) + 1u;
        }
        exp.size = cursor;
        OutSection edata;
        edata.name = ".edata";
        edata.bytes.assign(cursor, 0);
        edata.virtual_size = cursor;
        edata.any_data = true;
        edata.characteristics = kScnCntInitData | kScnMemRead;
        outs.push_back(std::move(edata));
        edata_section = static_cast<int>(outs.size()) - 1;
    }
    if (outs.empty()) return Result<std::vector<uint8_t>>::fail("image has no sections");

    // The debug directory's section comes before .reloc: .reloc is reserved at its largest and shrinks once the
    // relocations are known, so it must stay the last section, or a hole opens between it and the next one ("PE
    // Format": sections are adjacent; Windows refuses an image with a hole: "%1 is not a valid Win32 application").
    int debug_section = -1;
    if (options.debug) {
        // 28-byte IMAGE_DEBUG_DIRECTORY, then an RSDS CodeView record:
        // signature, 16-byte guid, age, and a PDB name. No PDB file is written.
        OutSection dbg;
        dbg.name = ".debug";
        const uint32_t record = 24u + static_cast<uint32_t>(options.debug_pdb_path.size()) + 1u;
        dbg.bytes.assign(28u + record, 0);
        dbg.virtual_size = 28u + record;
        dbg.any_data = true;
        dbg.characteristics = kScnCntInitData | kScnMemRead;
        outs.push_back(std::move(dbg));
        debug_section = static_cast<int>(outs.size()) - 1;
    }

    // Reserve the base-relocation section before addresses are assigned so
    // the header size includes it. The bytes are replaced once every
    // absolute address is known. IMAGE_REL_BASED_DIR64 is type 10.
    int reloc_section = -1;
    uint32_t addr64_count = 0;
    for (size_t oi = 0; oi < objects.size(); ++oi) {
        for (size_t si = 0; si < objects[oi].sections.size(); ++si) {
            if (!contribs[oi][si].present) continue;
            for (const Relocation& reloc : objects[oi].sections[si].relocations) {
                if (reloc.type == kRelAmd64Addr64) ++addr64_count;
            }
        }
    }
    if (make_tls) addr64_count += 2;  // the start and end of .tls in the TLS directory
    {
        const uint32_t reserve = addr64_count == 0 ? 12u : addr64_count * 12u;
        OutSection rel;
        rel.name = ".reloc";
        rel.bytes.assign(reserve, 0);
        rel.virtual_size = reserve;
        rel.any_data = true;
        rel.characteristics = kScnCntInitData | kScnMemRead | 0x02000000u;
        outs.push_back(std::move(rel));
        reloc_section = static_cast<int>(outs.size()) - 1;
    }
    // NumberOfSections is 16 bits ("PE Format", "COFF File Header").
    if (outs.size() > 0xFFFFu) return Result<std::vector<uint8_t>>::fail("too many image sections (" + std::to_string(outs.size()) + ")");
    // "PE Format", "Section Table (Section Headers)": in an image the sections' VirtualAddresses are "in ascending order
    // and adjacent", each section covering its VirtualSize rounded up to SectionAlignment. A section whose VirtualSize
    // and SizeOfRawData are both 0 covers nothing, so it cannot be given a page of its own (the next section would no
    // longer be adjacent, and Windows refuses such an image: "%1 is not a valid Win32 application"). Such a section
    // (only empty contributions, as MSVC objects and the MSVC runtime have) is left out of the section table; its
    // symbols get the address where it would have started. header_number is each section's 1-based place in the table
    // (an unlisted one gets the next listed section's number, for IMAGE_REL_AMD64_SECTION and the symbol table).
    std::vector<uint16_t> header_number(outs.size(), 0);
    uint32_t listed_count = 0;
    for (size_t i = 0; i < outs.size(); ++i) {
        outs[i].listed = outs[i].virtual_size != 0 || outs[i].any_data;
        if (outs[i].listed) ++listed_count;
        header_number[i] = static_cast<uint16_t>(listed_count + (outs[i].listed ? 0u : 1u));
    }
    const uint32_t header_bytes = 64u + 4u + 20u + 240u + 40u * listed_count;
    uint32_t size_of_headers = 0;
    if (!align_up(header_bytes, options.file_alignment, &size_of_headers, &error)) {
        return Result<std::vector<uint8_t>>::fail(error);
    }
    uint32_t rva = 0;
    if (!align_up(size_of_headers, options.section_alignment, &rva, &error)) {
        return Result<std::vector<uint8_t>>::fail(error);
    }
    uint32_t raw_cursor = size_of_headers;
    uint32_t size_of_code = 0;
    uint32_t size_of_init = 0;
    uint32_t size_of_uninit = 0;
    uint32_t base_of_code = 0;
    bool saw_code = false;
    for (OutSection& out : outs) {
        out.rva = rva;
        if (!out.listed) continue;
        const uint32_t span = out.virtual_size;
        if (out.rva > 0xFFFFFFFFu - span) return Result<std::vector<uint8_t>>::fail("image is too large");
        uint32_t next = 0;
        if (!align_up(out.rva + span, options.section_alignment, &next, &error)) {
            return Result<std::vector<uint8_t>>::fail(error);
        }
        rva = next;
        out.characteristics &= ~kImageFlagDrop;
        if (out.any_data) {
            if (!align_up(static_cast<uint32_t>(out.bytes.size()), options.file_alignment, &out.raw_size, &error)) {
                return Result<std::vector<uint8_t>>::fail(error);
            }
            out.raw_pointer = raw_cursor;
            if (raw_cursor > 0xFFFFFFFFu - out.raw_size) return Result<std::vector<uint8_t>>::fail("image is too large");
            raw_cursor += out.raw_size;
        }
        if ((out.characteristics & kScnCntCode) != 0) {
            size_of_code += out.raw_size;
            if (!saw_code) {
                base_of_code = out.rva;
                saw_code = true;
            }
        } else if (!out.any_data) {
            size_of_uninit += out.virtual_size;
        } else {
            size_of_init += out.raw_size;
        }
    }
    uint32_t size_of_image = rva;
    std::vector<uint32_t> fixup_rvas;

    if (idata_section >= 0) {
        OutSection& idata = outs[static_cast<size_t>(idata_section)];
        auto write32 = [&](uint32_t at, uint32_t value) {
            write_u32(idata.bytes.data() + at, value);
        };
        for (const ImportGroup& group : import_groups) {
            write32(group.desc_at, idata.rva + group.ilt_at);
            write32(group.desc_at + 12, idata.rva + group.name_at);
            write32(group.desc_at + 16, idata.rva + group.slots.front().iat_at);
            std::memcpy(idata.bytes.data() + group.name_at, group.dll.data(), group.dll.size());
            for (const ImportSlot& slot : group.slots) {
                if (slot.by_ordinal) {
                    for (uint32_t at : {slot.ilt_at, slot.iat_at}) {
                        write32(at, slot.ordinal);
                        write32(at + 4, 0x80000000u);
                    }
                    continue;
                }
                const uint32_t hint_rva = idata.rva + slot.hint_at;
                write32(slot.ilt_at, hint_rva);
                write32(slot.iat_at, hint_rva);
                idata.bytes[slot.hint_at] = static_cast<uint8_t>(slot.hint);
                idata.bytes[slot.hint_at + 1] = static_cast<uint8_t>(slot.hint >> 8);
                std::memcpy(idata.bytes.data() + slot.hint_at + 2, slot.name.data(), slot.name.size());
            }
        }
    }

    std::vector<std::vector<Placed>> placed(objects.size());
    std::map<std::string, Placed> globals;
    for (size_t oi = 0; oi < objects.size(); ++oi) {
        const ObjectFile& object = objects[oi];
        placed[oi].resize(object.symbols.size());
        for (size_t si = 0; si < object.symbols.size(); ++si) {
            const Symbol& symbol = object.symbols[si];
            if (symbol.storage == kClassWeakExternal) continue;
            Placed slot;
            if (symbol.section == kSectionAbsolute) {
                slot.defined = true;
                slot.absolute = true;
                slot.absolute_value = symbol.value;
            } else if (symbol.section > 0) {
                if (static_cast<size_t>(symbol.section) > object.sections.size()) {
                    return Result<std::vector<uint8_t>>::fail("symbol section is outside the object");
                }
                const Contrib& contrib = contribs[oi][static_cast<size_t>(symbol.section) - 1u];
                // A symbol in a section that is not in the image (a COMDAT copy that was not kept, debug data, a
                // section marked for removal) is left undefined here; a relocation that uses it is an error then.
                if (!contrib.present) continue;
                if (symbol.value > 0xFFFFFFFFu - contrib.offset) {
                    return Result<std::vector<uint8_t>>::fail("symbol offset overflows");
                }
                slot.defined = true;
                slot.out_section = contrib.out_section;
                slot.offset = contrib.offset + symbol.value;
            }
            slot.object = static_cast<int32_t>(oi);
            slot.type = symbol.type;
            placed[oi][si] = slot;
            // GNU's assembler names the default of a weak symbol ".weak.<name>.<first global of the file>" (an external
            // symbol, often absolute 0 for a weak reference with no default). Two objects can carry the same such name
            // (seen in the engine: .weak.__cxa_pure_virtual._ZSt21ios_base_library_initv in many objects); it only
            // serves the weak external of its own object, so it stays private to that object (round 2; read from what
            // the objects contain, no documentation describes it).
            const bool gnu_weak_default = symbol.name.compare(0, 6, ".weak.") == 0;
            if (slot.defined && symbol.storage == kClassExternal && !gnu_weak_default) {
                const auto already = globals.find(symbol.name);
                if (already != globals.end() && options.allow_multiple_definitions) continue;  // the first one wins
                if (already != globals.end()) {
                    const std::string first = already->second.object >= 0
                                                  ? objects[static_cast<size_t>(already->second.object)].origin
                                                  : std::string("the linker");
                    return Result<std::vector<uint8_t>>::fail("duplicate symbol " + symbol.name + ": defined in " + first +
                                                              " and in " + object.origin);
                }
                globals[symbol.name] = slot;
            }
        }
    }
    // __ImageBase (Microsoft's name) and __image_base__ (GNU's): the image's own first byte, the DOS header at RVA 0.
    for (const char* name : {"__ImageBase", "__image_base__"}) {
        if (globals.find(name) != globals.end() || !references(objects, name)) continue;
        Placed base;
        base.defined = true;
        base.image_relative = true;
        globals[name] = base;
    }
    if (idata_section >= 0) {
        for (const ImportGroup& group : import_groups) {
            for (const ImportSlot& slot : group.slots) {
                const std::string imp_name = "__imp_" + slot.name;
                const auto clash = globals.find(imp_name) != globals.end() ? globals.find(imp_name)
                                   : slot.data                               ? globals.end()
                                                                             : globals.find(slot.name);
                if (clash != globals.end()) {
                    const std::string where = clash->second.object >= 0 ? objects[static_cast<size_t>(clash->second.object)].origin
                                                                        : std::string("the linker");
                    return Result<std::vector<uint8_t>>::fail("duplicate symbol " + clash->first + ": defined in " + where +
                                                              " and imported from " + group.dll);
                }
                Placed at_iat;
                at_iat.defined = true;
                at_iat.out_section = static_cast<uint32_t>(idata_section);
                at_iat.offset = slot.iat_at;
                globals[imp_name] = at_iat;
                if (slot.data) continue;
                Placed at_thunk;
                at_thunk.defined = true;
                at_thunk.out_section = static_cast<uint32_t>(text_section);
                at_thunk.offset = slot.thunk_at;
                globals[slot.name] = at_thunk;
            }
        }
    }
    for (size_t oi = 0; oi < objects.size(); ++oi) {
        const ObjectFile& object = objects[oi];
        std::vector<int32_t> raw_to_logical;
        for (size_t si = 0; si < object.symbols.size(); ++si) {
            if (raw_to_logical.size() > 1000000u) break;
            raw_to_logical.push_back(static_cast<int32_t>(si));
            const size_t aux_records = object.symbols[si].aux.size() / 18u;
            raw_to_logical.insert(raw_to_logical.end(), aux_records, -1);
        }
        for (size_t si = 0; si < object.symbols.size(); ++si) {
            const Symbol& symbol = object.symbols[si];
            if (symbol.storage != kClassWeakExternal) continue;
            if (globals.find(symbol.name) != globals.end()) continue;
            if (symbol.aux.size() < 8) {
                return Result<std::vector<uint8_t>>::fail("weak external is missing its auxiliary record");
            }
            const uint32_t tag = static_cast<uint32_t>(symbol.aux[0]) | (static_cast<uint32_t>(symbol.aux[1]) << 8) |
                                 (static_cast<uint32_t>(symbol.aux[2]) << 16) | (static_cast<uint32_t>(symbol.aux[3]) << 24);
            if (tag >= raw_to_logical.size() || raw_to_logical[tag] < 0) {
                return Result<std::vector<uint8_t>>::fail("weak external tag is outside the symbol table");
            }
            const uint32_t logical = static_cast<uint32_t>(raw_to_logical[tag]);
            const Symbol& alt = object.symbols[logical];
            Placed target;
            if (alt.section > 0 || alt.section == kSectionAbsolute) {
                target = placed[oi][logical];
            } else if (alt.storage == kClassExternal) {
                const auto found = globals.find(alt.name);
                if (found == globals.end()) {
                    return Result<std::vector<uint8_t>>::fail("undefined symbol " + alt.name);
                }
                target = found->second;
            } else {
                return Result<std::vector<uint8_t>>::fail("weak external tag is not a symbol");
            }
            if (!target.defined) return Result<std::vector<uint8_t>>::fail("undefined symbol " + alt.name);
            globals[symbol.name] = target;
            placed[oi][si] = target;
        }
    }
    // Symbols link.exe defines for the MSVC runtime's load configuration (its Control Flow Guard, EH continuation and
    // hybrid tables). OkayLink writes none of those tables, so each is the absolute value 0 ("no table"), as link.exe
    // gives them when the feature is off. The names are the ones the MSVC runtime's load-configuration object uses;
    // they are not in the PE Format document (unverified until the link.exe comparison job runs).
    for (const ObjectFile& object : objects)
        for (const Symbol& symbol : object.symbols) {
            if (symbol.storage != kClassExternal || symbol.section != kSectionUndefined || symbol.value != 0) continue;
            if (globals.find(symbol.name) != globals.end()) continue;
            static const char* const prefixes[] = {"__guard_", "__enclave_config", "__volatile_metadata",
                                                   "__dynamic_value_reloc_table", "__hybrid_", "__chpe_metadata",
                                                   "__x64_code_ranges_to_entry_points", "__arm64x_", "__castguard_"};
            bool zero = false;
            for (const char* prefix : prefixes) zero = zero || symbol.name.compare(0, std::strlen(prefix), prefix) == 0;
            if (!zero || (symbol.name.size() > 5 && symbol.name.compare(symbol.name.size() - 5, 5, "_fptr") == 0)) continue;
            Placed nothing;
            nothing.defined = true;
            nothing.absolute = true;
            globals[symbol.name] = nothing;
        }
    // /ALTERNATENAME:from=to: a name nothing defines takes the definition of another.
    for (const auto& alias : options.alternate_names) {
        if (globals.find(alias.first) != globals.end()) continue;
        const auto to = globals.find(alias.second);
        if (to != globals.end()) globals[alias.first] = to->second;
    }
    // Auto-import: how many places really use an auto-imported symbol (in sections that are in the image), and the
    // end of the list right after their entries.
    size_t pseudo_count = 0;
    Placed pseudo_list;
    if (!auto_set.empty()) {
        for (size_t oi = 0; oi < objects.size(); ++oi)
            for (size_t si = 0; si < objects[oi].sections.size(); ++si) {
                if (!contribs[oi][si].present) continue;
                for (const Relocation& reloc : objects[oi].sections[si].relocations)
                    if (reloc.symbol < objects[oi].symbols.size() && is_auto_import_use(objects[oi].symbols[reloc.symbol], auto_set))
                        ++pseudo_count;
            }
        const auto start = globals.find(kPseudoListStart);
        if (start == globals.end() || !start->second.defined || start->second.absolute)
            return Result<std::vector<uint8_t>>::fail("the runtime pseudo-relocation list was not placed");
        pseudo_list = start->second;
        Placed end = pseudo_list;
        end.offset += 12u + 12u * static_cast<uint32_t>(pseudo_count);
        globals[kPseudoListEnd] = end;
    }
    struct PseudoEntry {
        uint32_t slot_rva;
        uint32_t field_rva;
        uint32_t bits;
    };
    std::vector<PseudoEntry> pseudo_entries;
    if (edata_section >= 0) {
        OutSection& edata = outs[static_cast<size_t>(edata_section)];
        auto write32 = [&](uint32_t at, uint32_t value) { write_u32(edata.bytes.data() + at, value); };
        auto write16 = [&](uint32_t at, uint16_t value) {
            edata.bytes[at] = static_cast<uint8_t>(value);
            edata.bytes[at + 1] = static_cast<uint8_t>(value >> 8);
        };
        write32(16, exp.base);
        write32(20, exp.function_count);
        write32(24, static_cast<uint32_t>(exp.named.size()));
        write32(28, edata.rva + exp.functions_at);
        write32(32, edata.rva + exp.names_at);
        write32(36, edata.rva + exp.ordinals_at);
        write32(12, edata.rva + exp.dll_name_at);
        std::memcpy(edata.bytes.data() + exp.dll_name_at, exp.dll_name.data(), exp.dll_name.size());
        for (size_t i = 0; i < exp.entries.size(); ++i) {
            const ExportEntry& e = exp.entries[i];
            uint32_t rva = 0;
            if (e.forwarder) {
                rva = edata.rva + exp.forward_at[i];
                std::memcpy(edata.bytes.data() + exp.forward_at[i], e.internal.data(), e.internal.size());
            } else {
                const auto found = globals.find(e.internal);
                if (found == globals.end() || !found->second.defined || found->second.absolute || found->second.image_relative) {
                    return Result<std::vector<uint8_t>>::fail("export is not defined: " + e.internal);
                }
                rva = outs[found->second.out_section].rva + found->second.offset;
            }
            write32(exp.functions_at + (e.ordinal - exp.base) * 4u, rva);
        }
        for (size_t k = 0; k < exp.named.size(); ++k) {
            const ExportEntry& e = exp.entries[exp.named[k]];
            write32(exp.names_at + static_cast<uint32_t>(k) * 4u, edata.rva + exp.name_at[exp.named[k]]);
            write16(exp.ordinals_at + static_cast<uint32_t>(k) * 2u, static_cast<uint16_t>(e.ordinal - exp.base));
            std::memcpy(edata.bytes.data() + exp.name_at[exp.named[k]], e.name.data(), e.name.size());
        }
    }

    // The entry point: an external symbol of that name, or else the one static symbol of that name. /NOENTRY (a DLL
    // with no DllMain) leaves AddressOfEntryPoint zero.
    uint32_t entry_rva = 0;
    if (!options.no_entry) {
        int entry_matches = 0;
        Placed entry;
        const auto global_entry = globals.find(options.entry);
        if (global_entry != globals.end() && global_entry->second.defined) {
            entry = global_entry->second;
            entry_matches = 1;
        } else {
            for (size_t oi = 0; oi < objects.size(); ++oi) {
                for (size_t si = 0; si < objects[oi].symbols.size(); ++si) {
                    const Symbol& symbol = objects[oi].symbols[si];
                    if (symbol.name != options.entry || symbol.section <= 0 || !placed[oi][si].defined) continue;
                    ++entry_matches;
                    entry = placed[oi][si];
                }
            }
        }
        if (entry_matches == 0) return Result<std::vector<uint8_t>>::fail("entry symbol is not defined: " + options.entry);
        if (entry_matches > 1) return Result<std::vector<uint8_t>>::fail("entry symbol is ambiguous: " + options.entry);
        if (!entry.defined || entry.absolute || entry.image_relative) {
            return Result<std::vector<uint8_t>>::fail("entry symbol is not in a section");
        }
        if (entry.offset > 0xFFFFFFFFu - outs[entry.out_section].rva) {
            return Result<std::vector<uint8_t>>::fail("entry point overflows");
        }
        entry_rva = outs[entry.out_section].rva + entry.offset;
    }

    // Which functions and data can be used (Round 35). okay-ms writes every inline function of a header into each object,
    // and many of them name functions no object defines (a <filesystem> member nothing calls, through a virtual table
    // nothing makes), so an object of the engine could not be linked alone. Like a linker that drops unreferenced
    // functions and data (MSVC's /OPT:REF on /Gy objects), a function or a piece of data that nothing reachable refers to
    // may name an undefined symbol: that address is left unfilled, as it is never used. Reachable: the entry point, the
    // exports, the TLS directory and callback, the .CRT start-up tables, and everything named from them, followed through
    // every relocation. A code section is cut into functions at its function symbols, any other section into pieces at
    // its symbols; a piece that is reached also keeps the piece before it (a virtual table's symbol is its first slot,
    // and the two slots before it, the offset and the type information, belong to the piece before). .pdata and .xdata
    // name every function: they are not followed, and an undefined symbol there is always an error.
    // Our own design, from the PE/COFF specification's symbol table and relocation records.
    std::vector<std::vector<std::vector<uint32_t>>> fn_starts(objects.size());  // [object][section] sorted starts
    std::vector<std::vector<size_t>> node_base(objects.size());                   // [object][section] first node
    size_t node_count = 0;
    // Round 2: GNU's assembler writes no relocation for a call to a function in the same section (it fills in the
    // distance itself), so the walk cannot see such calls: in an object GNU's assembler wrote (it always writes a
    // ".file" symbol, storage class FILE), a code section is one piece, never cut into functions. Before this, main of
    // a MinGW program was found unused (crt2.o's mainCRTStartup calls __tmainCRTStartup with no relocation), and an
    // undefined symbol in main was left unfilled instead of reported.
    for (size_t oi = 0; oi < objects.size(); ++oi) {
        const ObjectFile& object = objects[oi];
        fn_starts[oi].resize(object.sections.size());
        node_base[oi].resize(object.sections.size());
        bool gnu_assembled = false;
        for (const Symbol& symbol : object.symbols) gnu_assembled = gnu_assembled || symbol.storage == kClassFile;
        for (const Symbol& symbol : object.symbols) {
            if (symbol.section <= 0 || static_cast<size_t>(symbol.section) > object.sections.size()) continue;
            const bool code = (object.sections[static_cast<size_t>(symbol.section) - 1].characteristics & kScnCntCode) != 0;
            if (code && gnu_assembled) continue;
            if (!code || (symbol.type & 0x20) != 0) fn_starts[oi][static_cast<size_t>(symbol.section) - 1].push_back(symbol.value);
        }
        for (size_t si = 0; si < object.sections.size(); ++si) {
            std::vector<uint32_t>& starts = fn_starts[oi][si];
            starts.push_back(0);
            std::sort(starts.begin(), starts.end());
            starts.erase(std::unique(starts.begin(), starts.end()), starts.end());
            node_base[oi][si] = node_count;
            node_count += starts.size();
        }
    }
    std::vector<std::pair<size_t, size_t>> node_home(node_count);  // node -> (object, section)
    for (size_t oi = 0; oi < objects.size(); ++oi)
        for (size_t si = 0; si < objects[oi].sections.size(); ++si)
            for (size_t k = 0; k < fn_starts[oi][si].size(); ++k) node_home[node_base[oi][si] + k] = {oi, si};
    auto node_of = [&](size_t oi, size_t si, uint32_t offset) {
        const std::vector<uint32_t>& starts = fn_starts[oi][si];
        const size_t k = static_cast<size_t>(std::upper_bound(starts.begin(), starts.end(), offset) - starts.begin());
        return node_base[oi][si] + (k == 0 ? 0 : k - 1);
    };
    std::map<std::string, std::pair<size_t, size_t>> defined_at;  // external name -> (object, symbol)
    for (size_t oi = 0; oi < objects.size(); ++oi)
        for (size_t yi = 0; yi < objects[oi].symbols.size(); ++yi) {
            const Symbol& symbol = objects[oi].symbols[yi];
            if (symbol.storage == kClassExternal && symbol.section > 0 && contribs[oi][static_cast<size_t>(symbol.section) - 1].present)
                defined_at.emplace(symbol.name, std::make_pair(oi, yi));
        }
    // The node a symbol of object oi stands for, or none (an import, or nothing defines it).
    auto target_node = [&](size_t oi, uint32_t symbol_index, size_t* node) {
        if (symbol_index >= objects[oi].symbols.size()) return false;
        const Symbol* symbol = &objects[oi].symbols[symbol_index];
        size_t home = oi;
        // A symbol of a COMDAT section that was dropped (another object's copy was kept) stands for the kept copy
        // (PE/COFF "COMDAT Sections"; Round 36).
        const bool dropped = symbol->section > 0 && static_cast<size_t>(symbol->section) <= objects[oi].sections.size() &&
                             (!contribs[oi][static_cast<size_t>(symbol->section) - 1].present ||
                              (options.allow_multiple_definitions && symbol->name.compare(0, 6, ".weak.") != 0)) &&
                             symbol->storage == kClassExternal;
        if (symbol->section <= 0 || dropped) {
            const auto found = defined_at.find(symbol->name);
            if (found == defined_at.end()) return false;
            home = found->second.first;
            symbol = &objects[home].symbols[found->second.second];
        }
        if (symbol->section <= 0 || static_cast<size_t>(symbol->section) > objects[home].sections.size()) return false;
        *node = node_of(home, static_cast<size_t>(symbol->section) - 1, symbol->value);
        return true;
    };
    std::vector<char> live(node_count, 0);
    std::vector<size_t> work;
    auto mark = [&](size_t node) {
        for (int twice = 0; twice < 2; ++twice) {
            if (!live[node]) {
                live[node] = 1;
                work.push_back(node);
            }
            const auto home = node_home[node];
            const bool code = (objects[home.first].sections[home.second].characteristics & kScnCntCode) != 0;
            if (code || node == node_base[home.first][home.second]) break;
            --node;  // the piece before a reached piece of data
        }
    };
    {
        std::vector<std::string> roots{options.entry, "__okay_tls_callback", "__okay_tls_callback_rt", "_tls_used"};
        for (const ExportEntry& e : exp.entries) roots.push_back(e.internal);
        for (const std::string& name : roots) {
            const auto found = defined_at.find(name);
            if (found == defined_at.end()) continue;
            size_t node = 0;
            if (target_node(found->second.first, static_cast<uint32_t>(found->second.second), &node)) mark(node);
        }
        for (size_t oi = 0; oi < objects.size(); ++oi)
            for (size_t si = 0; si < objects[oi].sections.size(); ++si) {
                const Section& section = objects[oi].sections[si];
                if (!contribs[oi][si].present || section.name.compare(0, 4, ".CRT") != 0) continue;
                for (size_t k = 0; k < fn_starts[oi][si].size(); ++k) mark(node_base[oi][si] + k);
            }
        for (size_t oi = 0; oi < objects.size(); ++oi)
            for (size_t yi = 0; yi < objects[oi].symbols.size(); ++yi)
                if (objects[oi].symbols[yi].name == options.entry && objects[oi].symbols[yi].section > 0) {
                    size_t node = 0;
                    if (target_node(oi, static_cast<uint32_t>(yi), &node)) mark(node);
                }
    }
    // The relocations of each node, found by walking every section once.
    std::vector<std::vector<std::pair<size_t, uint32_t>>> node_relocs(node_count);  // (object, symbol)
    for (size_t oi = 0; oi < objects.size(); ++oi)
        for (size_t si = 0; si < objects[oi].sections.size(); ++si) {
            if (!contribs[oi][si].present) continue;
            for (const Relocation& reloc : objects[oi].sections[si].relocations)
                node_relocs[node_of(oi, si, reloc.offset)].push_back({oi, reloc.symbol});
        }
    while (!work.empty()) {
        const size_t node = work.back();
        work.pop_back();
        for (const auto& ref : node_relocs[node]) {
            size_t to = 0;
            if (target_node(ref.first, ref.second, &to)) mark(to);
        }
    }

    auto resolve = [&](size_t oi, uint32_t symbol_index, Placed* out, std::string* err) -> bool {
        const ObjectFile& object = objects[oi];
        if (symbol_index >= object.symbols.size()) {
            *err = "relocation symbol index is outside the symbol table";
            return false;
        }
        const Symbol& symbol = object.symbols[symbol_index];
        if (symbol.storage == kClassWeakExternal) {
            if (placed[oi][symbol_index].defined) {
                *out = placed[oi][symbol_index];
                return true;
            }
            const auto found = globals.find(symbol.name);
            if (found == globals.end() || !found->second.defined) {
                *err = "undefined symbol " + symbol.name;
                return false;
            }
            *out = found->second;
            return true;
        }
        if (options.allow_multiple_definitions && symbol.storage == kClassExternal && symbol.section != 0) {
            // --allow-multiple-definition: a use by name goes to the first definition, also in an object that has its
            // own copy (GNU ld keeps one symbol; the other copies stay in the image, unused by name).
            const auto first = globals.find(symbol.name);
            if (first != globals.end() && first->second.defined) {
                *out = first->second;
                return true;
            }
        }
        if (symbol.section > 0 || symbol.section == kSectionAbsolute) {
            *out = placed[oi][symbol_index];
            if (!out->defined && symbol.storage == kClassExternal) {
                // Defined in a COMDAT section of this object that was dropped: the kept copy (Round 36).
                const auto kept = globals.find(symbol.name);
                if (kept != globals.end() && kept->second.defined) {
                    *out = kept->second;
                    return true;
                }
            }
            if (!out->defined && symbol.section > 0) {
                // A local symbol (often the section symbol) of a COMDAT section that was dropped, used from a section
                // that was kept: GCC puts the jump table of an inline function's switch into the object's shared
                // .rdata, so the table stays while the function's copy goes (round 2, seen in the engine). The place
                // in the kept copy of the same COMDAT is used; the table is only reached from the dropped copy.
                auto at = comdat_kept_for.find({oi, static_cast<size_t>(symbol.section) - 1});
                for (int hops = 0; at != comdat_kept_for.end() && hops < 8; ++hops) {
                    const Contrib& kept = contribs[at->second.first][at->second.second];
                    if (kept.present) {
                        out->defined = true;
                        out->out_section = kept.out_section;
                        out->offset = kept.offset + symbol.value;
                        out->object = static_cast<int32_t>(at->second.first);
                        return true;
                    }
                    at = comdat_kept_for.find(at->second);
                }
            }
            if (!out->defined) {
                *err = "undefined symbol " + symbol.name;
                return false;
            }
            return true;
        }
        if (symbol.section == 0 && symbol.storage == kClassExternal) {
            const auto found = globals.find(symbol.name);
            if (found == globals.end()) {
                *err = "undefined symbol " + symbol.name;
                return false;
            }
            *out = found->second;
            return true;
        }
        *err = "undefined symbol " + symbol.name;
        return false;
    };

    std::vector<std::string> undefined_lines;
    std::set<std::string> undefined_seen;
    for (size_t oi = 0; oi < objects.size(); ++oi) {
        const ObjectFile& object = objects[oi];
        for (size_t si = 0; si < object.sections.size(); ++si) {
            const Section& section = object.sections[si];
            const Contrib& contrib = contribs[oi][si];
            if (!contrib.present) continue;
            if (section.relocations.empty()) continue;
            OutSection& out = outs[contrib.out_section];
            if (!out.any_data) {
                return Result<std::vector<uint8_t>>::fail("relocation in an uninitialized section");
            }
            for (const Relocation& reloc : section.relocations) {
                if (reloc.type == kRelAbsolute) continue;
                const uint32_t width = machine.relocation_width(reloc.type);
                if (width == 0) {
                    return Result<std::vector<uint8_t>>::fail("unsupported relocation " + relocation_type_name(machine, reloc.type) +
                                                              " (in " + relocation_place(object, section) + ")");
                }
                if (static_cast<uint64_t>(reloc.offset) + width > section.data.size()) {
                    return Result<std::vector<uint8_t>>::fail("relocation offset is outside the section (" +
                                                              relocation_place(object, section) + ")");
                }
                Placed target;
                const bool auto_use = reloc.symbol < object.symbols.size() && is_auto_import_use(object.symbols[reloc.symbol], auto_set);
                if (auto_use) {
                    // Auto-import: the field is written as if the symbol lived at its import slot, and the place is listed.
                    const std::string& name = object.symbols[reloc.symbol].name;
                    const auto slot = globals.find("__imp_" + name);
                    if (slot == globals.end() || !slot->second.defined || slot->second.absolute || slot->second.image_relative) {
                        return Result<std::vector<uint8_t>>::fail("auto-import of " + name + ": __imp_" + name + " is not defined (" +
                                                                  relocation_place(object, section) + ")");
                    }
                    const bool fits = reloc.type == kRelAmd64Addr64 || reloc.type == kRelAmd64Addr32 ||
                                      (reloc.type >= kRelAmd64Rel32 && reloc.type <= kRelAmd64Rel32 + 5);
                    if (!fits) {
                        return Result<std::vector<uint8_t>>::fail("cannot auto-import " + name + " through a " +
                                                                  relocation_type_name(machine, reloc.type) + " relocation (" +
                                                                  relocation_place(object, section) +
                                                                  "): declare it __declspec(dllimport)");
                    }
                    target = slot->second;
                    pseudo_entries.push_back({outs[slot->second.out_section].rva + slot->second.offset,
                                              out.rva + contrib.offset + reloc.offset, width * 8u});
                } else if (!resolve(oi, reloc.symbol, &target, &error)) {
                    // A function or data that cannot be used may name what nothing defines (see live above).
                    // Exception data (.pdata, .xdata and GCC's tables they point to) is never treated as unused:
                    // the walk does not follow it, and a zero there would break throwing, not be harmless.
                    const std::string image_name = place_section(section.name).image;
                    const bool exception_data = image_name == ".pdata" || image_name == ".xdata" ||
                                                section.name.compare(0, 17, ".gcc_except_table") == 0;
                    if (!exception_data && !live[node_of(oi, si, reloc.offset)]) {
                        if (options.verbose != nullptr && undefined_seen.insert("unused " + error).second)
                            *options.verbose += "unused code or data names " + error + " (" +
                                                relocation_place(object, section) + "): left unfilled\n";
                        continue;
                    }
                    // Every undefined symbol is listed, each with the first object and section that use it.
                    const std::string line = error + " (referenced by " + relocation_place(object, section) + ")";
                    if (undefined_seen.insert(error + "\n" + object.origin).second) undefined_lines.push_back(line);
                    continue;
                }
                const uint32_t location = contrib.offset + reloc.offset;
                if (static_cast<uint64_t>(location) + width > out.bytes.size()) {
                    return Result<std::vector<uint8_t>>::fail("relocation offset is outside the section (" +
                                                              relocation_place(object, section) + ")");
                }
                RelocationValue value;
                value.image_base = options.image_base;
                value.site_va = options.image_base + out.rva + location;
                value.absolute = target.absolute;
                // An unresolved weak symbol (its default is the absolute 0): GNU ld writes the low bits of whatever
                // does not fit, as the code only uses it after testing its address.
                value.truncate = target.absolute && reloc.symbol < object.symbols.size() &&
                                 object.symbols[reloc.symbol].storage == kClassWeakExternal;
                if (target.absolute) {
                    value.target_va = target.absolute_value;
                } else if (target.image_relative) {
                    value.target_rva = target.offset;
                    value.target_va = options.image_base + value.target_rva;
                } else {
                    value.target_rva = static_cast<uint64_t>(outs[target.out_section].rva) + target.offset;
                    value.target_va = options.image_base + value.target_rva;
                    value.target_section_offset = target.offset;
                    value.target_section = header_number[target.out_section];
                }
                const RelocationResult result = machine.apply(reloc.type, out.bytes.data() + location, value);
                if (result == RelocationResult::done_absolute) {
                    // DWARF holds addresses for debuggers, which read them with the preferred base: the loader never
                    // fixes them (GNU ld writes no base relocations for debug sections either).
                    if (!out.dwarf) fixup_rvas.push_back(out.rva + location);
                } else if (result != RelocationResult::done) {
                    const Symbol& named = object.symbols[reloc.symbol];
                    const std::string what = result == RelocationResult::overflow ? "relocation does not fit"
                                             : result == RelocationResult::bad_target ? "relocation cannot use an absolute symbol"
                                                                                       : "unsupported relocation";
                    char at[32];
                    std::snprintf(at, sizeof at, "0x%x", reloc.offset);
                    // The relocation type's short name (REL32, ADDR32, ...) leads, as older messages did.
                    std::string type_name = relocation_type_name(machine, reloc.type);
                    const size_t last = type_name.rfind("AMD64_");
                    const std::string short_name = last == std::string::npos ? type_name : type_name.substr(last + 6);
                    return Result<std::vector<uint8_t>>::fail(short_name + " " + what + ": symbol " + named.name + ", " +
                                                              type_name + " at offset " + at + " in " +
                                                              relocation_place(object, section));
                }
            }
        }
    }
    if (!undefined_lines.empty()) {
        std::string text;
        const size_t shown = undefined_lines.size() < 30 ? undefined_lines.size() : 30;
        for (size_t i = 0; i < shown; ++i) text += (i == 0 ? "" : "\n") + undefined_lines[i];
        if (shown < undefined_lines.size()) text += "\n... and " + std::to_string(undefined_lines.size() - shown) + " more";
        return Result<std::vector<uint8_t>>::fail(text);
    }
    if (!auto_set.empty()) {
        if (pseudo_entries.size() != pseudo_count) {
            return Result<std::vector<uint8_t>>::fail("internal error: runtime pseudo-relocation count changed (" +
                                                      std::to_string(pseudo_entries.size()) + " written, " +
                                                      std::to_string(pseudo_count) + " counted)");
        }
        OutSection& home = outs[pseudo_list.out_section];
        uint8_t* at = home.bytes.data() + pseudo_list.offset;
        write_u32(at, 0);
        write_u32(at + 4, 0);
        write_u32(at + 8, 1);  // version 2 of the list: entries of three 32-bit words follow
        for (size_t k = 0; k < pseudo_entries.size(); ++k) {
            write_u32(at + 12 + k * 12, pseudo_entries[k].slot_rva);
            write_u32(at + 16 + k * 12, pseudo_entries[k].field_rva);
            write_u32(at + 20 + k * 12, pseudo_entries[k].bits);
        }
        if (options.verbose != nullptr)
            *options.verbose += "runtime pseudo-relocations: " + std::to_string(pseudo_entries.size()) + "\n";
    }
    if (make_tls) {
        // StartAddressOfRawData and EndAddressOfRawData of the TLS directory: the .tls section, now placed.
        const auto tls_used = globals.find("_tls_used");
        const auto tls_out = section_index.find(".tls");
        if (tls_used != globals.end() && tls_out != section_index.end() && tls_used->second.defined) {
            OutSection& dir = outs[tls_used->second.out_section];
            const OutSection& tls = outs[tls_out->second];
            const uint32_t at = tls_used->second.offset;
            write_u64(dir.bytes.data() + at, options.image_base + tls.rva);
            write_u64(dir.bytes.data() + at + 8, options.image_base + tls.rva + static_cast<uint32_t>(tls.bytes.size()));
            fixup_rvas.push_back(dir.rva + at);
            fixup_rvas.push_back(dir.rva + at + 8);
        }
    }
    if (idata_section >= 0) {
        OutSection& text = outs[static_cast<size_t>(text_section)];
        const OutSection& idata = outs[static_cast<size_t>(idata_section)];
        for (const ImportGroup& group : import_groups) {
            for (const ImportSlot& slot : group.slots) {
                if (slot.data) continue;
                if (!machine.write_import_thunk(text.bytes.data() + slot.thunk_at, options.image_base + text.rva + slot.thunk_at,
                                                options.image_base + idata.rva + slot.iat_at)) {
                    return Result<std::vector<uint8_t>>::fail("REL32 relocation does not fit (import stub of " + slot.name + ")");
                }
            }
        }
    }
    // The x64 exception table must be sorted by function start ("PE Format", "The .pdata Section"): the loader finds a
    // function's unwind data by binary search. Objects give their entries in their own order and grouped sections
    // ("$" names) can reorder code, so the 12-byte entries {begin, end, unwind} are sorted here, after relocation
    // (their fields are RVAs, which need no base relocation, so moving them is safe).
    for (OutSection& out : outs) {
        if (out.name != ".pdata" || !out.any_data || out.bytes.size() % 12u != 0) continue;
        std::vector<std::array<uint8_t, 12>> entries(out.bytes.size() / 12u);
        for (size_t i = 0; i < entries.size(); ++i) std::memcpy(entries[i].data(), out.bytes.data() + i * 12u, 12);
        std::stable_sort(entries.begin(), entries.end(), [](const std::array<uint8_t, 12>& a, const std::array<uint8_t, 12>& b) {
            return read_u32(a.data()) < read_u32(b.data());
        });
        for (size_t i = 0; i < entries.size(); ++i) std::memcpy(out.bytes.data() + i * 12u, entries[i].data(), 12);
    }
    if (reloc_section >= 0) {
        std::sort(fixup_rvas.begin(), fixup_rvas.end());
        fixup_rvas.erase(std::unique(fixup_rvas.begin(), fixup_rvas.end()), fixup_rvas.end());
        std::vector<uint8_t> built;
        auto append32 = [&](uint32_t value) {
            for (int i = 0; i < 4; ++i) built.push_back(static_cast<uint8_t>(value >> (8 * i)));
        };
        auto append_block = [&](uint32_t page, const std::vector<uint16_t>& entries) {
            append32(page);
            append32(8u + static_cast<uint32_t>(entries.size()) * 2u);
            for (uint16_t entry : entries) {
                built.push_back(static_cast<uint8_t>(entry));
                built.push_back(static_cast<uint8_t>(entry >> 8));
            }
        };
        if (fixup_rvas.empty()) {
            append_block(0, {0, 0});
        } else {
            size_t i = 0;
            while (i < fixup_rvas.size()) {
                const uint32_t page = fixup_rvas[i] & ~0xFFFu;
                std::vector<uint16_t> entries;
                while (i < fixup_rvas.size() && (fixup_rvas[i] & ~0xFFFu) == page) {
                    entries.push_back(static_cast<uint16_t>((10u << 12) | (fixup_rvas[i] & 0xFFFu)));
                    ++i;
                }
                if ((entries.size() & 1u) != 0) entries.push_back(0);
                append_block(page, entries);
            }
        }
        OutSection& rel = outs[static_cast<size_t>(reloc_section)];
        if (built.size() > rel.bytes.size()) {
            return Result<std::vector<uint8_t>>::fail("base relocation table is larger than reserved");
        }
        const uint32_t old_raw = rel.raw_size;
        rel.bytes = std::move(built);
        rel.virtual_size = static_cast<uint32_t>(rel.bytes.size());
        uint32_t new_raw = 0;
        if (!align_up(rel.virtual_size, options.file_alignment, &new_raw, &error)) {
            return Result<std::vector<uint8_t>>::fail(error);
        }
        size_of_init = size_of_init - old_raw + new_raw;
        rel.raw_size = new_raw;
        size_of_image = 0;
        for (const OutSection& out : outs) {
            if (!out.listed) continue;
            const uint32_t span = out.virtual_size;
            uint32_t end = 0;
            if (!align_up(out.rva + span, options.section_alignment, &end, &error)) {
                return Result<std::vector<uint8_t>>::fail(error);
            }
            if (end > size_of_image) size_of_image = end;
        }
    }

    std::vector<uint8_t> image(size_of_headers, 0);
    image[0] = 'M';
    image[1] = 'Z';
    image[0x3C] = 64;
    image[0x40] = 'P';
    image[0x41] = 'E';
    auto put16 = [&](size_t at, uint16_t value) {
        image[at] = static_cast<uint8_t>(value);
        image[at + 1] = static_cast<uint8_t>(value >> 8);
    };
    auto put32 = [&](size_t at, uint32_t value) {
        for (int i = 0; i < 4; ++i) image[at + i] = static_cast<uint8_t>(value >> (8 * i));
    };
    auto put64 = [&](size_t at, uint64_t value) {
        for (int i = 0; i < 8; ++i) image[at + i] = static_cast<uint8_t>(value >> (8 * i));
    };
    put16(0x44, kMachineAmd64);
    put16(0x46, static_cast<uint16_t>(listed_count));
    put32(0x54, 240);
    put16(0x56, static_cast<uint16_t>(kFileExecutable | kFileLargeAddress | (options.dll ? 0x2000 : 0)));
    put16(0x58, 0x20B);
    image[0x5B] = 1;
    put32(0x5C, size_of_code);
    put32(0x60, size_of_init);
    put32(0x64, size_of_uninit);
    put32(0x68, entry_rva);
    put32(0x6C, base_of_code);
    put64(0x70, options.image_base);
    put32(0x78, options.section_alignment);
    put32(0x7C, options.file_alignment);
    put16(0x80, options.major_operating_system);
    put16(0x82, options.minor_operating_system);
    put16(0x84, options.major_image);
    put16(0x86, options.minor_image);
    put16(0x88, options.major_subsystem);
    put16(0x8A, options.minor_subsystem);
    put32(0x90, size_of_image);
    put32(0x94, size_of_headers);
    put16(0x9C, options.subsystem);
    put16(0x9E, static_cast<uint16_t>(options.dll_characteristics | (options.exact_dll_characteristics ? 0 : 0x0040)));
    put64(0xA0, options.stack_reserve);
    put64(0xA8, options.stack_commit);
    put64(0xB0, options.heap_reserve);
    put64(0xB8, options.heap_commit);
    put32(0xC4, 16);
    if (idata_section >= 0) {
        put32(0xC8 + 8, outs[static_cast<size_t>(idata_section)].rva);
        put32(0xC8 + 12, static_cast<uint32_t>(import_groups.size() + 1u) * 20u);
        put32(0xC8 + 96, outs[static_cast<size_t>(idata_section)].rva + import_iat_begin);
        put32(0xC8 + 100, import_iat_size);
    }
    if (long_directory.used) {
        put32(0xC8 + 8, outs[long_directory.out_section].rva + long_directory.begin);
        put32(0xC8 + 12, long_directory.end - long_directory.begin);
    }
    if (long_iat.used) {
        put32(0xC8 + 96, outs[long_iat.out_section].rva + long_iat.begin);
        put32(0xC8 + 100, long_iat.end - long_iat.begin);
    }
    for (const OutSection& out : outs) {
        if (out.listed && out.name == ".pdata") {
            put32(0xC8 + 24, out.rva);
            put32(0xC8 + 28, out.virtual_size);
        }
    }
    if (edata_section >= 0) {
        put32(0xC8, outs[static_cast<size_t>(edata_section)].rva);
        put32(0xC8 + 4, exp.any_forwarder ? exp.size : 40u);
    }
    {
        const auto tls_used = globals.find("_tls_used");
        if (tls_used != globals.end() && tls_used->second.defined && !tls_used->second.absolute) {
            put32(0xC8 + 72, outs[tls_used->second.out_section].rva + tls_used->second.offset);  // directory 9: TLS
            put32(0xC8 + 76, 40);
        }
    }
    {
        // Directory 10, the load configuration ("PE Format", "The Load Configuration Structure"): the runtime's
        // _load_config_used, whose first field is its own size.
        const auto config = globals.find("_load_config_used");
        if (config != globals.end() && config->second.defined && !config->second.absolute && !config->second.image_relative) {
            const OutSection& home = outs[config->second.out_section];
            const uint32_t at = config->second.offset;
            const uint32_t size = at + 4u <= home.bytes.size() ? read_u32(home.bytes.data() + at) : 0u;
            put32(0xC8 + 80, home.rva + at);
            put32(0xC8 + 84, size);
        }
    }
    {
        // Directory 13, the delay-load import descriptors (round 3, link_delay.cpp): the table and its null entry.
        const auto begin = globals.find("__okay_delay_import_directory");
        const auto end = globals.find("__okay_delay_import_directory_end");
        if (begin != globals.end() && end != globals.end() && begin->second.defined && end->second.defined &&
            !begin->second.absolute && begin->second.out_section == end->second.out_section) {
            put32(0xC8 + 104, outs[begin->second.out_section].rva + begin->second.offset);
            put32(0xC8 + 108, end->second.offset - begin->second.offset);
        }
    }
    {
        // Directory 2, the resource table: the .rsrc section the linker built.
        const auto rsrc = section_index.find(".rsrc");
        if (rsrc != section_index.end()) {
            put32(0xC8 + 16, outs[rsrc->second].rva);
            put32(0xC8 + 20, outs[rsrc->second].virtual_size);
        }
    }
    if (reloc_section >= 0) {
        put32(0xC8 + 40, outs[static_cast<size_t>(reloc_section)].rva);
        put32(0xC8 + 44, outs[static_cast<size_t>(reloc_section)].virtual_size);
    }
    if (debug_section >= 0) {
        OutSection& dbg = outs[static_cast<size_t>(debug_section)];
        auto store32 = [&](uint32_t at, uint32_t value) {
            for (int i = 0; i < 4; ++i) dbg.bytes[at + i] = static_cast<uint8_t>(value >> (8 * i));
        };
        const uint32_t record = static_cast<uint32_t>(dbg.bytes.size()) - 28u;
        store32(12, 2);
        store32(16, record);
        store32(20, dbg.rva + 28);
        store32(24, dbg.raw_pointer + 28);
        dbg.bytes[28] = 'R';
        dbg.bytes[29] = 'S';
        dbg.bytes[30] = 'D';
        dbg.bytes[31] = 'S';
        std::memcpy(dbg.bytes.data() + 28 + 4, options.debug_guid, 16);
        store32(28 + 20, options.debug_age);
        std::memcpy(dbg.bytes.data() + 28 + 24, options.debug_pdb_path.c_str(), options.debug_pdb_path.size() + 1);
        put32(0xC8 + 48, dbg.rva);
        put32(0xC8 + 52, 28);
    }

    // Round 3: a section name longer than 8 bytes (".debug_info") is written "/<offset>", the offset of the full name in
    // the COFF string table ("PE Format", "Section Table": "For longer names, this field contains a slash (/) that is
    // followed by an ASCII representation of a decimal number that is an offset into the string table"). The table
    // (a 4-byte size, then the names) goes at the end of the file and PointerToSymbolTable points at it, with no
    // symbols, as GNU ld's images with DWARF have it (debuggers read the names from there).
    // The COFF symbol table GNU ld writes into an image (round 3; LinkOptions::keep_symbols): one 18-byte record per
    // defined external symbol and per static function ("PE Format", "COFF Symbol Table": Name, Value (here the offset in
    // its image section), SectionNumber (1-based image section), Type, StorageClass, no auxiliary records); names longer
    // than 8 bytes are in the string table that follows. dbghelp, debuggers and GNU's tools read it; Wine's dbghelp
    // also only finds the long ".debug_*" section names when the image has symbols.
    std::string long_names;
    std::vector<uint8_t> symbol_table;
    uint32_t symbol_count = 0;
    if (options.keep_symbols) {
        auto add = [&](const std::string& name, const Placed& at, uint8_t storage) {
            if (!at.defined || at.absolute || at.image_relative || outs[at.out_section].dwarf) return;
            uint8_t record[18] = {0};
            if (name.size() <= 8) {
                std::memcpy(record, name.data(), name.size());
            } else {
                write_u32(record + 4, static_cast<uint32_t>(4 + long_names.size()));
                long_names += name;
                long_names.push_back('\0');
            }
            write_u32(record + 8, at.offset);
            const uint16_t number = header_number[at.out_section];
            record[12] = static_cast<uint8_t>(number);
            record[13] = static_cast<uint8_t>(number >> 8);
            record[14] = static_cast<uint8_t>(at.type);
            record[15] = static_cast<uint8_t>(at.type >> 8);
            record[16] = storage;
            symbol_table.insert(symbol_table.end(), record, record + 18);
            ++symbol_count;
        };
        // Section names first (their "/offset" references are made below, in the same table).
        for (const OutSection& out : outs)
            if (out.listed && out.name.size() > 8) {
                long_names += out.name;
                long_names.push_back('\0');
            }
        for (const auto& item : globals) add(item.first, item.second, kClassExternal);
        for (size_t oi = 0; oi < objects.size(); ++oi)
            for (size_t si = 0; si < objects[oi].symbols.size(); ++si) {
                const Symbol& symbol = objects[oi].symbols[si];
                if (symbol.storage == kClassStatic && (symbol.type & 0x20) != 0 && symbol.section > 0 && !symbol.name.empty())
                    add(symbol.name, placed[oi][si], kClassStatic);
            }
    }
    size_t section_name_at = 4;  // where the next long section name is in the string table
    size_t section_at = 0x148;
    for (const OutSection& out : outs) {
        if (!out.listed) continue;
        std::memset(image.data() + section_at, 0, 40);
        if (out.name.size() > 8) {
            const std::string ref = "/" + std::to_string(section_name_at);
            std::memcpy(image.data() + section_at, ref.data(), ref.size());
            if (!options.keep_symbols) {
                long_names += out.name;
                long_names.push_back('\0');
            }
            section_name_at += out.name.size() + 1;
        } else {
            std::memcpy(image.data() + section_at, out.name.data(), out.name.size());
        }
        put32(section_at + 8, out.virtual_size);
        put32(section_at + 12, out.rva);
        put32(section_at + 16, out.raw_size);
        put32(section_at + 20, out.raw_pointer);
        put32(section_at + 36, out.characteristics);
        section_at += 40;
    }

    for (const OutSection& out : outs) {
        if (!out.any_data) continue;
        const size_t end = static_cast<size_t>(out.raw_pointer) + out.raw_size;
        if (image.size() < end) image.resize(end, 0);
        std::memcpy(image.data() + out.raw_pointer, out.bytes.data(), out.bytes.size());
    }
    if (!long_names.empty() || symbol_count != 0) {
        put32(0x4C, static_cast<uint32_t>(image.size()));  // PointerToSymbolTable: the symbols, then the string table
        put32(0x50, symbol_count);                            // NumberOfSymbols
        image.insert(image.end(), symbol_table.begin(), symbol_table.end());
        const uint32_t table_size = 4u + static_cast<uint32_t>(long_names.size());
        for (int i = 0; i < 4; ++i) image.push_back(static_cast<uint8_t>(table_size >> (8 * i)));
        image.insert(image.end(), long_names.begin(), long_names.end());
    }
    if (map_text != nullptr && options.gnu_map) {
        // GNU ld's map layout (its "Linker script and memory map" listing): each output section with its address and
        // size, then every input section in it: name, address, size and the object it came from; then the public
        // symbols with their addresses. Only the shape of the listing is followed, so tools that read GNU maps work.
        std::string text = "Archive member included to satisfy reference by file (symbol)\n\n";
        text += "Linker script and memory map\n\n";
        char line[640];
        for (size_t si = 0; si < outs.size(); ++si) {
            const OutSection& out = outs[si];
            std::snprintf(line, sizeof line, "%-15s 0x%016llx 0x%-8x\n", out.name.c_str(),
                          static_cast<unsigned long long>(options.image_base + out.rva), out.virtual_size);
            text += line;
            for (const MapPiece& piece : map_pieces) {
                if (piece.out_section != si) continue;
                const std::string& name = objects[piece.object].sections[piece.section].name;
                std::snprintf(line, sizeof line, " %-14s 0x%016llx 0x%-8x ", name.c_str(),
                              static_cast<unsigned long long>(options.image_base + out.rva + piece.offset), piece.size);
                text += line;
                text += objects[piece.object].origin + "\n";
            }
            text += "\n";
        }
        for (const auto& item : globals) {
            if (!item.second.defined || item.second.absolute) continue;
            const uint32_t rva = item.second.image_relative ? item.second.offset
                                                            : outs[item.second.out_section].rva + item.second.offset;
            std::snprintf(line, sizeof line, "                0x%016llx                ",
                          static_cast<unsigned long long>(options.image_base + rva));
            text += line + item.first + "\n";
        }
        *map_text = std::move(text);
    } else if (map_text != nullptr) {
        std::string text;
        char line[512];
        std::snprintf(line, sizeof line, "base %08x%08x\n", static_cast<uint32_t>(options.image_base >> 32),
                      static_cast<uint32_t>(options.image_base));
        text += line;
        for (const OutSection& out : outs) {
            std::snprintf(line, sizeof line, "section %s %08x\n", out.name.c_str(), out.rva);
            text += line;
        }
        for (const auto& item : globals) {
            if (!item.second.defined || item.second.absolute) continue;
            const uint32_t rva = item.second.image_relative ? item.second.offset
                                                            : outs[item.second.out_section].rva + item.second.offset;
            std::snprintf(line, sizeof line, " %08x\n", rva);
            text += "public " + item.first + line;
        }
        std::snprintf(line, sizeof line, "entry %08x\n", entry_rva);
        text += line;
        // Every input section: image section, RVA, size, and the object and section it came from.
        for (const MapPiece& piece : map_pieces) {
            std::snprintf(line, sizeof line, "piece %s %08x %08x ", outs[piece.out_section].name.c_str(),
                          outs[piece.out_section].rva + piece.offset, piece.size);
            text += line;
            text += objects[piece.object].origin + " " + objects[piece.object].sections[piece.section].name + "\n";
        }
        // Which object defines each public symbol.
        for (const auto& item : globals) {
            if (!item.second.defined || item.second.object < 0) continue;
            text += "defined " + item.first + " " + objects[static_cast<size_t>(item.second.object)].origin + "\n";
        }
        for (const ImportGroup& group : import_groups)
            for (const ImportSlot& slot : group.slots) text += "import " + group.dll + " " + slot.name + "\n";
        *map_text = std::move(text);
    }
    return Result<std::vector<uint8_t>>::success(std::move(image));
}
}  // namespace

}  // namespace okayms
