#pragma once

// OkayLink's machine interface: what the linker needs to know about one processor. Reading objects, resolving
// symbols and laying out sections are the same for every machine; relocations and the import call stub are not, so
// they live behind this table. AMD64 (x64) is the only machine today (link_amd64.cpp, from the AMD64 relocation list
// in Microsoft's "PE Format" document). ARM64 is planned: it adds a second table (its relocations are the ARM64 list
// in the same document) and nothing else in the linker changes. See docs/platform/okaylink.md, "Future targets".

#include <cstdint>
#include <string>

namespace okayms {

// Where a relocation's target ended up, and where the field being fixed is.
struct RelocationValue {
    uint64_t image_base = 0;
    uint64_t site_va = 0;        // the address of the field
    uint64_t target_va = 0;      // the target's address (an absolute symbol's value)
    uint64_t target_rva = 0;     // the target's address minus the image base
    uint32_t target_section_offset = 0;  // from the start of the image section that holds the target
    uint16_t target_section = 0;         // that section's 1-based number in the image
    bool absolute = false;       // the target is an absolute symbol (not in the image)
    // Write the low bits of a value that does not fit instead of failing (round 3): GNU ld does this for a weak symbol
    // nothing defines (its value is the absolute 0), e.g. libstdc++'s `if (zoneinfo_dir_override) zoneinfo_dir_override()`
    // whose call is never made.
    bool truncate = false;
};

enum class RelocationResult {
    done,           // the field is written
    done_absolute,  // written, and it holds a full address: the image needs a base relocation for it
    overflow,       // the value does not fit the field
    unsupported,    // a relocation type this machine does not handle
    bad_target,     // the type cannot be used with this target (for example an RVA of an absolute symbol)
};

struct Machine {
    uint16_t coff_machine;  // IMAGE_FILE_MACHINE_*
    const char* name;
    // The PE Format name of a relocation type ("IMAGE_REL_AMD64_REL32"), or nullptr for an unknown number.
    const char* (*relocation_name)(uint16_t type);
    // How many bytes of the section the relocation writes; 0 for one that writes nothing (ABSOLUTE) or an unknown one.
    uint32_t (*relocation_width)(uint16_t type);
    RelocationResult (*apply)(uint16_t type, uint8_t* field, const RelocationValue& value);
    // The stub a direct call to an imported function lands on: it jumps through the import address table slot.
    uint32_t import_thunk_size;
    // Writes the stub at `at` (address thunk_va) for the slot at iat_va. False when the slot is out of reach.
    bool (*write_import_thunk)(uint8_t* at, uint64_t thunk_va, uint64_t iat_va);
};

// The table for a COFF machine number, or nullptr.
const Machine* machine_for(uint16_t coff_machine);

// "IMAGE_REL_AMD64_REL32" or "relocation type 99", for messages.
std::string relocation_type_name(const Machine& machine, uint16_t type);

}  // namespace okayms
