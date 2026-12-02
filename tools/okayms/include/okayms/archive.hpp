#pragma once

// COFF archive (.lib), from the archive section of Microsoft's "PE Format"
// document. Short import members use the import-library header in that
// document: signature 0xFFFF0000, then the symbol and DLL names.

#include "okayms/coff.hpp"

#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace okayms {

constexpr uint16_t kImportCode = 0;
constexpr uint16_t kImportData = 1;
constexpr uint16_t kImportConst = 2;
constexpr uint16_t kImportByOrdinal = 0;
constexpr uint16_t kImportByName = 1;

struct ImportMember {
    uint16_t machine = kMachineAmd64;
    uint16_t hint_or_ordinal = 0;
    uint16_t import_type = kImportCode;
    uint16_t name_type = kImportByName;
    std::string symbol;
    std::string dll;
};

struct ArchiveMember {
    std::string name;
    bool is_import = false;
    ObjectFile object;
    ImportMember import;
    // Set when the member could not be read as an object (read_archive keeps going); such a member defines nothing.
    std::string error;
    // read_archive_lazy (OkayLink round 3): the object is not read yet; decode_member reads it from these bytes, which
    // the archive's `storage` keeps alive.
    bool pending = false;
    const uint8_t* payload = nullptr;
    size_t payload_size = 0;
};

struct Archive {
    std::vector<ArchiveMember> members;
    // Write the first and second linker members (the "/" members that index every public symbol, "PE Format",
    // "First Linker Member" and "Second Linker Member") before the members, so other linkers (link.exe, GNU ld) can
    // find what each member defines. okay-link does not need them; read_archive skips them.
    bool symbol_index = false;
    // The file the archive was read from (set by the caller; for messages). Not written.
    std::string path;
    // read_archive_lazy: the archive's symbol index (each public symbol and the member that defines it, in the index's
    // order) and the file's bytes, which pending members are read from later.
    std::vector<std::pair<std::string, size_t>> index;
    std::shared_ptr<const std::vector<uint8_t>> storage;
};

// The public symbols of a member, as the linker members list them: __imp_name and (for code) name for an import, the
// external defined symbols of an object.
std::vector<std::string> member_symbols(const ArchiveMember& member);

Result<std::vector<uint8_t>> write_archive(const Archive& archive);
Result<Archive> read_archive(const uint8_t* data, size_t size);

// OkayLink round 3: the same, but an object member is only read when the linker needs it (decode_member), found through
// the archive's symbol index ("PE Format", "First Linker Member": big-endian count, member offsets, names; GNU ar
// writes the same "/" member, and "/SYM64/" with 8-byte offsets). A program usually uses a part of a large library, and
// reading every member's sections and symbols was most of a small program's link time. An archive without an index is
// read whole, as read_archive does.
Result<Archive> read_archive_lazy(std::shared_ptr<const std::vector<uint8_t>> bytes);

// Reads a pending member's object (sets `object`, or `error` when it cannot be read). Does nothing for other members.
void decode_member(ArchiveMember& member);

}  // namespace okayms
