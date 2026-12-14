// A PE32+ console program from COFF objects, through okay-link's linker (okayms::link_executable). The
// PE format itself (headers, sections, import table) is written there, from Microsoft's "PE Format"
// document; this file only reads the objects, lists the imports and hands both over.
#include "obj/pe.hpp"

#include "okayms/coff.hpp"
#include "okayms/link.hpp"

namespace okaycodegen {

std::vector<unsigned char> linkPe(const std::vector<std::vector<unsigned char>>& coffObjects,
                                  const std::vector<PeImport>& imports, const std::string& entry, std::string& error,
                                  std::uint64_t stackReserve, const PeDebugRecord* debug, std::string* map) {
    std::vector<okayms::ObjectFile> objects;
    for (const std::vector<unsigned char>& bytes : coffObjects) {
        okayms::Result<okayms::ObjectFile> obj = okayms::read_coff(bytes.data(), bytes.size());
        if (!obj.ok()) {
            error = "COFF object: " + obj.error;
            return {};
        }
        objects.push_back(std::move(obj.value));
    }
    okayms::LinkOptions options;
    options.entry = entry;
    options.subsystem = okayms::kSubsystemConsole;
    if (stackReserve) options.stack_reserve = stackReserve;
    if (debug) {
        options.debug = true;
        options.debug_pdb_path = debug->pdbPath;
        for (int i = 0; i < 16; ++i) options.debug_guid[i] = debug->guid[i];
        options.debug_age = debug->age;
    }
    for (const PeImport& i : imports) {
        okayms::ImportedSymbol s;
        s.dll = i.dll;
        s.name = i.name;
        options.imports.push_back(s);
    }
    okayms::Result<std::vector<std::uint8_t>> linked = okayms::link_executable(objects, options, map);
    if (!linked.ok()) {
        error = linked.error;
        return {};
    }
    return std::vector<unsigned char>(linked.value.begin(), linked.value.end());
}

}  // namespace okaycodegen
